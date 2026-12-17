"""Render a document's .rm annotations onto its original PDF pages.

Strokes are parsed with rmscene and drawn onto the PDF with pymupdf using the
calibrated transform. Rendering is defensive: a page or stroke that fails to
parse (e.g. a newer firmware format) is skipped and logged, never aborting the
whole document, and the caller preserves the raw .rm regardless.
"""
from __future__ import annotations

import io
import logging
from typing import Callable

import fitz
from rmscene import read_tree
from rmscene import scene_items as si

from remarkable_sync.annotate.model import AnnotatedDoc
from remarkable_sync.annotate.transform import RM_SCALE, PageGeometry, rm_to_pdf

log = logging.getLogger(__name__)

# A reMarkable notebook page (1404x1872 px) in PDF points.
NOTEBOOK_W = 1404 * RM_SCALE
NOTEBOOK_H = 1872 * RM_SCALE

# reMarkable pen-colour palette -> RGB (0..1). Unknown values fall back to black.
_COLOR_RGB = {
    0: (0.0, 0.0, 0.0),      # black
    1: (0.5, 0.5, 0.5),      # grey
    2: (1.0, 1.0, 1.0),      # white
    3: (0.0, 0.0, 0.0),      # black (variant)
    4: (0.9, 0.85, 0.1),     # yellow (highlight-ish)
    6: (0.1, 0.3, 0.85),     # blue
    7: (0.85, 0.1, 0.1),     # red
    8: (0.1, 0.6, 0.2),      # green
}
_HIGHLIGHT_RGB = (0.98, 0.9, 0.2)


def _is_highlighter(line) -> bool:
    tool = getattr(line, "tool", None)
    name = getattr(tool, "name", "") or ""
    return "HIGHLIGHT" in name.upper()


def _color_of(line) -> tuple[float, float, float]:
    try:
        return _COLOR_RGB.get(int(line.color), (0.0, 0.0, 0.0))
    except Exception:  # noqa: BLE001
        return (0.0, 0.0, 0.0)


def _iter_items(tree, kind):
    def walk(group):
        for child in group.children.values():
            item = getattr(child, "value", child)
            if isinstance(item, kind):
                yield item
            if isinstance(child, si.Group):
                yield from walk(child)
    yield from walk(tree.root)


def _draw_highlights(page, tree, geom) -> int:
    """Draw text-highlight annotations (stored as GlyphRange, not ink strokes)."""
    drawn = 0
    for gr in _iter_items(tree, si.GlyphRange):
        rgba = getattr(gr, "color_rgba", None) or (255, 237, 117, 255)
        fill = (rgba[0] / 255, rgba[1] / 255, rgba[2] / 255)
        for rect in getattr(gr, "rectangles", None) or []:
            try:
                x0, y0 = rm_to_pdf(rect.x, rect.y, geom)
                x1, y1 = rm_to_pdf(rect.x + rect.w, rect.y + rect.h, geom)
                page.draw_rect(fitz.Rect(x0, y0, x1, y1), color=None,
                               fill=fill, fill_opacity=0.35)
                drawn += 1
            except Exception as exc:  # noqa: BLE001 - skip a bad highlight rect
                log.debug("skipped a highlight rect: %s", exc)
    return drawn


def _draw_text(page, tree, geom) -> int:
    """Draw typed (keyboard) text stored in the page's root_text. Returns line count."""
    rt = getattr(tree, "root_text", None)
    if rt is None:
        return 0
    from rmscene.text import TextDocument

    try:
        doc = TextDocument.from_scene_item(rt)
    except Exception as exc:  # noqa: BLE001
        log.debug("could not read typed text: %s", exc)
        return 0
    x0, _y = rm_to_pdf(getattr(rt, "pos_x", 0.0) or 0.0, getattr(rt, "pos_y", 0.0) or 0.0, geom)
    right = geom.pdf_w - 18
    bottom = geom.pdf_h - 12
    y = max(24.0, _y)
    lines = 0
    for para in doc.contents:
        text = str(para).rstrip("\n")
        style = getattr(getattr(para, "style", None), "value", None)
        prefix, fs = "", 15
        sname = getattr(style, "name", "") or ""
        if "BULLET" in sname:
            prefix = "• "
        elif "HEADING" in sname or "BOLD" in sname:
            fs = 20
        content = (prefix + text) if text else ""
        if content.strip() and y < bottom:
            rect = fitz.Rect(x0, y, right, bottom)
            leftover = page.insert_textbox(rect, content, fontsize=fs, fontname="helv", align=0)
            used = (bottom - y) - leftover if leftover >= 0 else (bottom - y)
            y += max(fs + 6, used) + 4
            lines += 1
        else:
            y += fs + 10  # blank line
    return lines


def _draw_page(page, rm_bytes: bytes) -> int:
    """Draw one page's content (highlights, ink strokes, typed text). Returns count."""
    geom = PageGeometry(page.rect.width, page.rect.height)
    tree = read_tree(io.BytesIO(rm_bytes))
    drawn = 0
    # Highlights first, so ink strokes sit on top of them.
    drawn += _draw_highlights(page, tree, geom)
    drawn += _draw_text(page, tree, geom)
    for line in _iter_items(tree, si.Line):
        try:
            pts = [fitz.Point(*rm_to_pdf(p.x, p.y, geom)) for p in line.points]
            if len(pts) < 2:
                continue
            shape = page.new_shape()
            shape.draw_polyline(pts)
            if _is_highlighter(line):
                shape.finish(color=_HIGHLIGHT_RGB, width=10, stroke_opacity=0.35,
                             lineCap=1, lineJoin=1)
            else:
                shape.finish(color=_color_of(line), width=1.4, lineCap=1, lineJoin=1)
            shape.commit()
            drawn += 1
        except Exception as exc:  # noqa: BLE001 - skip a bad stroke, keep going
            log.debug("skipped a stroke: %s", exc)
    return drawn


def render_annotated_pdf(original_pdf: bytes, doc: AnnotatedDoc,
                         get_rm: Callable[[str], bytes]) -> bytes:
    """Return the original PDF with each page's .rm strokes drawn on it."""
    pdf = fitz.open("pdf", original_pdf)
    total = 0
    for rm_page in doc.rm_pages:
        if rm_page.pdf_page_index is None or not (0 <= rm_page.pdf_page_index < pdf.page_count):
            continue
        try:
            rm_bytes = get_rm(rm_page.rm_hash)
            total += _draw_page(pdf[rm_page.pdf_page_index], rm_bytes)
        except Exception as exc:  # noqa: BLE001 - skip a bad page, keep the rest
            log.warning("skipped annotation page %s: %s", rm_page.page_id, exc)
    log.info("rendered %d strokes across %d annotated pages for %s",
             total, len(doc.rm_pages), doc.doc_id)
    return pdf.tobytes()


def render_notebook(page_rm: list[bytes | None]) -> tuple[bytes, int]:
    """Render a native notebook: one blank page per entry, strokes drawn on it.

    ``page_rm`` is the per-page `.rm` bytes in page order (None for a blank page).
    Returns ``(pdf_bytes, total_strokes_drawn)`` — 0 strokes means nothing could be
    parsed (e.g. all pages in the legacy v5 format), so the caller can skip writing
    a misleadingly-blank PDF.
    """
    pdf = fitz.open()
    total = 0
    for rm_bytes in page_rm:
        page = pdf.new_page(width=NOTEBOOK_W, height=NOTEBOOK_H)
        if rm_bytes:
            try:
                total += _draw_page(page, rm_bytes)
            except Exception as exc:  # noqa: BLE001 - skip a bad page, keep the rest
                log.warning("skipped a notebook page: %s", exc)
    return pdf.tobytes(), total
