"""Fetch a document's original PDF + .rm layers from the device and render the
flattened annotated PDF."""
from __future__ import annotations

from remarkable_sync.annotate.composite import render_annotated_pdf, render_notebook
from remarkable_sync.annotate.model import build_annotated_doc, ordered_page_ids


def render_document_annotations(remarkable, document) -> bytes:
    """Return the annotated PDF for a document that has .rm handwriting layers."""
    files = remarkable.get_index(f"{document.id}.docSchema", document.entry_hash)
    content_hash = next((f.hash for f in files if f.id.endswith(".content")), None)
    content = remarkable.get_json(f"{document.id}.content", content_hash) if content_hash else {}
    adoc = build_annotated_doc(document.id, files, content)

    pdf_file = next((f for f in files if f.id.endswith(".pdf")), None)
    if pdf_file is None:
        raise ValueError(f"document {document.id} has no PDF to annotate")
    original = remarkable.get_blob(pdf_file.id, pdf_file.hash)

    hash_to_name = {f.hash: f.id for f in files}
    def get_rm(h: str) -> bytes:
        return remarkable.get_blob(hash_to_name[h], h)

    return render_annotated_pdf(original, adoc, get_rm)


def render_document_notebook(remarkable, document) -> tuple[bytes, int]:
    """Render a native notebook (no PDF) to a PDF of its handwritten pages.

    Returns ``(pdf_bytes, strokes)``; 0 strokes means unparseable (e.g. legacy v5).
    """
    files = remarkable.get_index(f"{document.id}.docSchema", document.entry_hash)
    content_hash = next((f.hash for f in files if f.id.endswith(".content")), None)
    content = remarkable.get_json(f"{document.id}.content", content_hash) if content_hash else {}

    # map page uuid -> (blob name, hash) for pages that have ink
    rm_by_page = {}
    for f in files:
        if f.id.endswith(".rm"):
            rm_by_page[f.id.rsplit("/", 1)[-1][:-3]] = (f.id, f.hash)

    order = ordered_page_ids(content) or list(rm_by_page)
    page_rm: list[bytes | None] = []
    for pid in order:
        if pid in rm_by_page:
            name, h = rm_by_page[pid]
            page_rm.append(remarkable.get_blob(name, h))
        else:
            page_rm.append(None)
    return render_notebook(page_rm)
