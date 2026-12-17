# Annotation Render Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax.

**Goal:** When a device→Drive pull encounters a document with handwriting/highlights, render a flattened *annotated* PDF (near-perfect, matching reMarkable's own export) and write **that** to Drive in place of the raw original.

**Architecture:** Parse `.rm` v6 with `rmscene` (latest), render ink with `rmc` (git main), composite the ink onto the original PDF pages via a transform **calibrated against a real device export**, and integrate into `sync_down` — keying sync state on the document's full content hash so a new annotation triggers a re-render. Raw `.rm` is always preserved.

**Tech Stack:** Python 3.14, `uv`, `rmscene>=0.8`, `rmc` (git `main`), `pymupdf`, `pytest`.

## Global Constraints

- Upstream-first: `rmscene` latest + `rmc` git `main`. Own only the composite/transform. (Released `rmc` 0.3.0 pins stale `rmscene` 0.6.1 that fails on the current format — do not use it.)
- Fidelity bar: **near-perfect**, judged by matching a real device export. Ship only when a page matches the export within tolerance.
- **Never lose ink:** always also store the raw `.rm` (hidden) alongside output, regardless of render success.
- Output replaces the Drive copy (same filename); only for docs that actually have ink.
- Ground-truth fixture: a real reMarkable "Export → PDF" of `What Leaders Really Do` (portrait, 612×792, 19 annotated pages) currently at `My Drive/what-leaders-do-export-7-2-2026-2-52.pdf`. Copy the export PDF + the doc's raw `.rm`/`.content` into `tests/fixtures/annotation/` (git-ignored if size/privacy require; else committed small subset).
- Transform inputs from `.content`: `zoomMode`, `customZoomPageWidth/Height` (1404×1872), page `pages` order, `redirectionPageMap`; PDF page size from the original.

---

### Task 1: Annotation detection + page mapping

**Files:**
- Create: `src/remarkable_sync/annotate/__init__.py`, `src/remarkable_sync/annotate/model.py`
- Test: `tests/annotate/test_model.py`

**Interfaces:**
- Produces:
  - `@dataclass RmPage(page_id: str, rm_hash: str, pdf_page_index: int | None)`
  - `@dataclass AnnotatedDoc(doc_id: str, has_pdf: bool, pdf_hash: str | None, content: dict, rm_pages: list[RmPage])`
  - `has_annotations(files: list) -> bool` — True if any file id ends with `.rm`. (`files` are `Entry` objects with `.id`.)
  - `build_annotated_doc(doc_id: str, files: list, content: dict) -> AnnotatedDoc` — from the doc's file list + parsed `.content`, produce the `.rm` pages with their PDF-page indices via `content["pages"]` order + `content["redirectionPageMap"]`.

- [ ] **Step 1: Write the failing test**

```python
# tests/annotate/test_model.py
from types import SimpleNamespace
from remarkable_sync.annotate.model import has_annotations, build_annotated_doc, RmPage


def _f(id_, hash_="h"):
    return SimpleNamespace(id=id_, hash=hash_)


def test_has_annotations():
    assert has_annotations([_f("d/p1.rm"), _f("d.pdf")]) is True
    assert has_annotations([_f("d.pdf"), _f("d.content")]) is False


def test_build_maps_rm_pages_to_pdf_pages():
    content = {"pages": ["p1", "p2", "p3"], "redirectionPageMap": [0, 1, 2]}
    files = [_f("doc.pdf", "hpdf"), _f("doc.content"),
             _f("doc/p1.rm", "h1"), _f("doc/p3.rm", "h3")]
    doc = build_annotated_doc("doc", files, content)
    assert doc.has_pdf and doc.pdf_hash == "hpdf"
    pages = {p.page_id: p for p in doc.rm_pages}
    assert pages["p1"].pdf_page_index == 0 and pages["p1"].rm_hash == "h1"
    assert pages["p3"].pdf_page_index == 2
    assert set(pages) == {"p1", "p3"}  # only annotated pages
```

- [ ] **Step 2: Run to verify it fails** — `uv run pytest tests/annotate/test_model.py -q` → FAIL (module missing).

- [ ] **Step 3: Implement** `model.py`:

```python
from __future__ import annotations
from dataclasses import dataclass


@dataclass
class RmPage:
    page_id: str
    rm_hash: str
    pdf_page_index: int | None


@dataclass
class AnnotatedDoc:
    doc_id: str
    has_pdf: bool
    pdf_hash: str | None
    content: dict
    rm_pages: list[RmPage]


def has_annotations(files) -> bool:
    return any(f.id.endswith(".rm") for f in files)


def build_annotated_doc(doc_id, files, content) -> AnnotatedDoc:
    pdf_hash = next((f.hash for f in files if f.id.endswith(".pdf")), None)
    pages = content.get("pages", [])
    redirect = content.get("redirectionPageMap", list(range(len(pages))))
    page_index = {pid: i for i, pid in enumerate(pages)}
    rm_pages = []
    for f in files:
        if not f.id.endswith(".rm"):
            continue
        page_id = f.id.rsplit("/", 1)[-1][:-3]
        idx = page_index.get(page_id)
        pdf_idx = redirect[idx] if (idx is not None and idx < len(redirect)) else idx
        rm_pages.append(RmPage(page_id, f.hash, pdf_idx))
    return AnnotatedDoc(doc_id, pdf_hash is not None, pdf_hash, content, rm_pages)
```

- [ ] **Step 4: Run to verify it passes** — expect PASS (2 tests).
- [ ] **Step 5: Commit** — `git add ... && git commit -m "Add annotation detection + rm-page-to-pdf-page mapping"`

---

### Task 2: Calibrate the canvas→page transform against the device export (the crux)

**Files:**
- Create: `src/remarkable_sync/annotate/transform.py`, `tests/fixtures/annotation/` (export PDF + a couple `.rm` + `.content`)
- Test: `tests/annotate/test_transform.py`

**Interfaces:**
- Produces:
  - `@dataclass PageGeometry(canvas_w: int, canvas_h: int, pdf_w: float, pdf_h: float, zoom_mode: str)`
  - `rm_to_pdf(x: float, y: float, geom: PageGeometry) -> tuple[float, float]` — map an `.rm` stroke point to PDF points. Encodes the reMarkable bestFit mapping **calibrated so rendered ink bboxes match the device export**.

**Calibration method (do this to derive the formula, then encode it):** For each fixture page, parse its `.rm` (rmscene), compute the ink bounding box in `.rm` coords; open the device-export page, detect the ink region (e.g. non-text drawn strokes) or use known reference points; solve for the affine (scale sx/sy, offset ox/oy) that maps `.rm` bbox → export ink bbox. The earlier spike showed a naive `bestFit` centred-x/width-scale over-scaled ~2× — so the true scale is smaller; determine it empirically from the export. Bake the resulting closed-form (in terms of `PageGeometry`) into `rm_to_pdf`.

- [ ] **Step 1: Write the failing test** (tolerance-based, using the fixture)

```python
# tests/annotate/test_transform.py
import glob, json
from pathlib import Path
from rmscene import read_tree, scene_items as si
from remarkable_sync.annotate.transform import PageGeometry, rm_to_pdf

FIX = Path(__file__).parent.parent / "fixtures" / "annotation"


def _ink_bbox(rm_path, geom):
    xs, ys = [], []
    with open(rm_path, "rb") as fh:
        tree = read_tree(fh)
    def walk(g):
        for c in g.children.values():
            it = getattr(c, "value", c)
            if isinstance(it, si.Line):
                for p in it.points:
                    px, py = rm_to_pdf(p.x, p.y, geom)
                    xs.append(px); ys.append(py)
            if isinstance(c, si.Group): walk(c)
    walk(tree.root)
    return min(xs), min(ys), max(xs), max(ys)


def test_transform_places_ink_within_page_matching_export():
    # The pg3 note is on-page in the device export; its transformed bbox must land
    # within the 612x792 page (the naive transform put it off-page).
    content = json.loads((FIX / "doc.content").read_text())
    geom = PageGeometry(1404, 1872, 612.0, 792.0, content.get("zoomMode", "bestFit"))
    rm = glob.glob(str(FIX / "pg3.rm"))[0]
    x0, y0, x1, y1 = _ink_bbox(rm, geom)
    assert 0 <= x0 and x1 <= 612, f"x out of page: [{x0},{x1}]"
    assert 0 <= y0 and y1 <= 792, f"y out of page: [{y0},{y1}]"
```

- [ ] **Step 2: Run to verify it fails** — FAIL until the transform is calibrated.
- [ ] **Step 3: Derive + implement** `rm_to_pdf`/`PageGeometry` using the calibration method above; iterate until the fixture test passes and a rendered page visually matches the export (spot-check with a saved PNG in `scratchpad`).
- [ ] **Step 4: Run to verify it passes.**
- [ ] **Step 5: Commit** — "Calibrate rm->pdf annotation transform against device export"

---

### Task 3: Ink rendering via rmc (pens, pressure, colour, highlights)

**Files:**
- Modify: `pyproject.toml` (add `rmscene`, `rmc @ git+…`, `pymupdf`)
- Create: `src/remarkable_sync/annotate/render.py`
- Test: `tests/annotate/test_render.py`

**Interfaces:**
- Produces:
  - `render_page_ink(rm_bytes: bytes) -> InkLayer` where `@dataclass InkLayer(svg: str, rm_bbox: tuple[float,float,float,float])` — rmc-rendered SVG of one page's strokes+highlights plus its `.rm`-space bounding box (for placement). Uses `rmscene.read_tree` + `rmc.exporters.svg.tree_to_svg`.

- [ ] **Step 1: Write the failing test** (uses a fixture `.rm`)

```python
# tests/annotate/test_render.py
from pathlib import Path
from remarkable_sync.annotate.render import render_page_ink

FIX = Path(__file__).parent.parent / "fixtures" / "annotation"


def test_render_page_ink_produces_svg_and_bbox():
    ink = render_page_ink((FIX / "pg4.rm").read_bytes())
    assert "<svg" in ink.svg and "path" in ink.svg  # strokes present
    x0, y0, x1, y1 = ink.rm_bbox
    assert x1 > x0 and y1 > y0
```

- [ ] **Step 2: Run to verify it fails.**
- [ ] **Step 3: Implement** using `rmscene.read_tree` + `rmc` `tree_to_svg`; compute bbox via rmc's `get_bounding_box` (or from parsed points).
- [ ] **Step 4: Run to verify it passes.**
- [ ] **Step 5: Commit** — "Render page ink to SVG via rmc/rmscene"

---

### Task 4: Composite ink onto the PDF + multi-page assembly

**Files:**
- Create: `src/remarkable_sync/annotate/composite.py`
- Test: `tests/annotate/test_composite.py`

**Interfaces:**
- Produces:
  - `render_annotated_pdf(original_pdf: bytes, doc: AnnotatedDoc, get_rm: Callable[[str], bytes]) -> bytes` — for each `RmPage`, render its ink (Task 3), place it onto the matching PDF page (`pdf_page_index`) using the calibrated transform (Task 2), and return the flattened PDF bytes. Pages without ink are copied unchanged.

- [ ] **Step 1: Write the failing test** (fixture original PDF + `.rm`; assert output is a valid multi-page PDF with visibly more ink on the annotated page than the original)

```python
# tests/annotate/test_composite.py
import fitz
from pathlib import Path
import json
from remarkable_sync.annotate.model import build_annotated_doc
from remarkable_sync.annotate.composite import render_annotated_pdf

FIX = Path(__file__).parent.parent / "fixtures" / "annotation"


def test_render_annotated_pdf_is_valid_and_adds_ink():
    original = (FIX / "doc.pdf").read_bytes()
    content = json.loads((FIX / "doc.content").read_text())
    # minimal AnnotatedDoc for the one fixture page (pg4 -> pdf page index 4)
    from remarkable_sync.annotate.model import AnnotatedDoc, RmPage
    doc = AnnotatedDoc("doc", True, "hpdf", content, [RmPage("p4", "h4", 4)])
    rm_map = {"h4": (FIX / "pg4.rm").read_bytes()}
    out = render_annotated_pdf(original, doc, rm_map.get)
    d = fitz.open("pdf", out)
    assert d.page_count == fitz.open("pdf", original).page_count
    # annotated page has more vector/image content than the original page
    assert len(d[4].get_drawings()) > 0 or d[4].get_pixmap().samples != \
        fitz.open("pdf", original)[4].get_pixmap().samples
```

- [ ] **Step 2: Run to verify it fails.**
- [ ] **Step 3: Implement** with `pymupdf`: render ink SVG → overlay on page via the calibrated placement (convert ink SVG to a PDF/pixmap sized+positioned per Task 2). Handle portrait/landscape via `PageGeometry`.
- [ ] **Step 4: Run to verify it passes.**
- [ ] **Step 5: Commit** — "Composite ink onto PDF pages, multi-page annotated render"

---

### Task 5: Integrate into pull — render annotated docs, replace in Drive, hash-key state

**Files:**
- Modify: `src/remarkable_sync/remarkable/tree.py` (capture a doc's full content hash + a flag/detail that it has `.rm`), `src/remarkable_sync/sync/down.py` (render path)
- Test: `tests/sync/test_down_annotated.py`

**Interfaces:**
- `Document` gains `annotated: bool` and keeps `entry_hash` (already present — the full-doc content hash that changes when ink changes).
- In `sync_down`: for a document where `annotated` is true and it has a pdf original, produce the annotated PDF (Tasks 1–4) and upload **that** under the original filename; otherwise the original payload as today. Idempotency/dedup for annotated docs keys on `entry_hash` (via the pairing/existence check), so a new annotation (new `entry_hash`) re-renders, and an unchanged one is skipped.

- [ ] **Step 1: Write the failing test** — a fake client returning an annotated doc; assert `sync_down` calls the renderer and writes the rendered bytes (mock `render_annotated_pdf`), and that an unchanged `entry_hash` is skipped on re-run.
- [ ] **Step 2: Run to verify it fails.**
- [ ] **Step 3: Implement** the branch in `sync_down` (guard imports of the heavy render deps to keep non-annotated runs light); preserve the raw `.rm` (store under a hidden `.rmsync/raw/<doc_id>/…` or a sibling) so nothing is lost.
- [ ] **Step 4: Run to verify it passes** and `uv run pytest -q` green.
- [ ] **Step 5: Commit** — "Render annotated PDFs during pull; key re-render on full-doc hash"

---

### Task 6: Fidelity pass to near-perfect (calibration loop, gated)

**Files:** `src/remarkable_sync/annotate/*`, `tests/annotate/test_fidelity.py`

- [ ] **Step 1:** For each fixture page, render our annotated page and the device-export page to PNG at the same size; compute a similarity metric (e.g. structural diff of the ink regions) and assert it exceeds a threshold. Start with the threshold the current render achieves, then raise it as fidelity improves.
- [ ] **Step 2:** Iterate: fix pen widths, highlighter colour/opacity, connector lines, landscape pages, and any per-page geometry, re-checking against the export fixtures until the near-perfect bar is met.
- [ ] **Step 3:** Only after the fidelity gate passes for the fixtures, enable annotated-replace by default (until then, keep it behind a `--render-annotations` flag so pulls stay safe).
- [ ] **Step 4: Commit** — "Fidelity: match device export within tolerance; enable annotated replace"

---

## Self-Review

- **Spec coverage:** native parse (Task 1,3), transform calibrated to export (Task 2), rmc rendering/highlights (Task 3), composite+multi-page (Task 4), replace-in-Drive + hash-keyed re-render (Task 5), near-perfect gate + raw-.rm preservation (Task 6, constraints). Upstream-first + triage noted (constraints).
- **Placeholder scan:** calibration (Task 2) and fidelity (Task 6) are inherently empirical; they carry explicit acceptance criteria (fixture bbox on-page; export-similarity threshold) rather than fixed code, which is correct for a match-the-device goal.
- **Type consistency:** `AnnotatedDoc`/`RmPage` (Task 1) consumed by Tasks 4–5; `PageGeometry`/`rm_to_pdf` (Task 2) by Task 4; `InkLayer`/`render_page_ink` (Task 3) by Task 4; `render_annotated_pdf` (Task 4) by Task 5.
- **Risk:** the whole feature gates on Task 2 (transform) and Task 6 (fidelity). If upstream `rmc` can't hit near-perfect, fall back to owning the renderer (constraints) — but raw `.rm` is always preserved, so shipping is never blocked on data safety.
