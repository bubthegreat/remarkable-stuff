"""Local format conversion before pushing to the reMarkable.

The device ingest endpoint accepts pdf and epub. To make more of the user's
files pushable, a few light source formats are converted locally first:
Markdown -> EPUB and images -> PDF. pdf/epub pass through unchanged. The device
stores the *converted* output, so idempotency rides on the sync pairing
(source-path + source-hash), not on the device's content hash.
"""
from __future__ import annotations

import io
from dataclasses import dataclass
from pathlib import Path

from remarkable_sync.remarkable.client import MIME_EPUB, MIME_PDF

# Source extensions eligible to push (converted where needed).
PUSH_SOURCE_EXTS = {".pdf", ".epub", ".md", ".markdown", ".png", ".jpg", ".jpeg"}


@dataclass
class Conversion:
    data: bytes
    mime: str
    visible_name: str


def image_to_pdf(data: bytes) -> bytes:
    """Wrap a single raster image into a one-page PDF."""
    from PIL import Image

    img = Image.open(io.BytesIO(data))
    if img.mode not in ("RGB", "L"):
        img = img.convert("RGB")
    out = io.BytesIO()
    img.save(out, "PDF")
    return out.getvalue()


def markdown_to_epub(text: str, *, title: str) -> bytes:
    """Render Markdown to a minimal single-chapter EPUB."""
    import markdown as md
    from ebooklib import epub

    html_body = md.markdown(text, extensions=["extra", "sane_lists"])
    book = epub.EpubBook()
    book.set_identifier(f"rmsync-{title}")
    book.set_title(title)
    book.set_language("en")
    chapter = epub.EpubHtml(title=title, file_name="chapter.xhtml", lang="en")
    chapter.content = f"<html><body><h1>{title}</h1>{html_body}</body></html>"
    book.add_item(chapter)
    book.toc = (chapter,)
    book.add_item(epub.EpubNcx())
    book.add_item(epub.EpubNav())
    book.spine = ["nav", chapter]
    out = io.BytesIO()
    epub.write_epub(out, book)
    return out.getvalue()


def convert_for_push(abs_path: Path, rel_filename: str) -> Conversion:
    """Return the bytes/mime/name to upload for a source file.

    `rel_filename` is just the file's own name (used to derive the visible name).
    """
    path = Path(abs_path)
    ext = path.suffix.lower()
    stem = Path(rel_filename).stem
    if ext == ".pdf":
        return Conversion(path.read_bytes(), MIME_PDF, stem)
    if ext == ".epub":
        return Conversion(path.read_bytes(), MIME_EPUB, stem)
    if ext in (".md", ".markdown"):
        return Conversion(markdown_to_epub(path.read_text(), title=stem), MIME_EPUB, stem)
    if ext in (".png", ".jpg", ".jpeg"):
        return Conversion(image_to_pdf(path.read_bytes()), MIME_PDF, stem)
    raise ValueError(f"unsupported push source extension: {ext}")
