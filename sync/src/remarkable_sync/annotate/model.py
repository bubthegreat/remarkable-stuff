"""Annotation detection and mapping of .rm layers to their PDF pages."""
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
    """True if a document's file list includes any per-page .rm layer."""
    return any(f.id.endswith(".rm") for f in files)


def _page_to_pdf_index(content) -> dict:
    """Map each page uuid to its PDF page index, across both content formats.

    Newer docs use ``cPages.pages`` (each page carries a ``redir.value`` = the PDF
    page it annotates); older docs use a flat ``pages`` list with a parallel
    ``redirectionPageMap``. reMarkable ships both, so we handle both.
    """
    cpages = content.get("cPages")
    if isinstance(cpages, dict) and cpages.get("pages"):
        mapping = {}
        for p in cpages["pages"]:
            redir = p.get("redir")
            mapping[p.get("id")] = redir.get("value") if isinstance(redir, dict) else None
        return mapping

    pages = content.get("pages", []) or []
    redirect = content.get("redirectionPageMap", list(range(len(pages))))
    return {pid: (redirect[i] if i < len(redirect) else i) for i, pid in enumerate(pages)}


def ordered_page_ids(content) -> list[str]:
    """Page uuids in display order, across both content formats."""
    cpages = content.get("cPages")
    if isinstance(cpages, dict) and cpages.get("pages"):
        return [p.get("id") for p in cpages["pages"] if p.get("id")]
    return list(content.get("pages", []) or [])


def build_annotated_doc(doc_id, files, content) -> AnnotatedDoc:
    """Map each `.rm` page to its PDF page (handles both content formats)."""
    pdf_hash = next((f.hash for f in files if f.id.endswith(".pdf")), None)
    page_map = _page_to_pdf_index(content)
    rm_pages = []
    for f in files:
        if not f.id.endswith(".rm"):
            continue
        page_id = f.id.rsplit("/", 1)[-1][:-3]
        rm_pages.append(RmPage(page_id, f.hash, page_map.get(page_id)))
    return AnnotatedDoc(doc_id, pdf_hash is not None, pdf_hash, content, rm_pages)
