"""Walk the reMarkable document tree into a flat, path-resolved model.

The cloud stores a two-level content-addressable tree: a root index lists one
entry per document/folder, and each of those entries points at a per-document
index of leaf files (`.metadata`, `.content`, and the payload `.pdf`/`.epub`/
`.rm` files). This module flattens that into `Document` records with resolved
folder paths, so the sync layer can reason about files without re-fetching.
"""

from __future__ import annotations

import logging
from concurrent.futures import ThreadPoolExecutor, as_completed
from dataclasses import dataclass, field
from typing import Protocol

from .index import Entry

log = logging.getLogger(__name__)

DOCUMENT_TYPE = "DocumentType"
COLLECTION_TYPE = "CollectionType"


@dataclass
class Document:
    """A single reMarkable document or folder, with its blob coordinates."""

    id: str
    name: str | None
    parent: str | None
    doc_type: str
    file_type: str | None
    deleted: bool
    entry_hash: str
    payload_hash: str | None
    payload_name: str | None
    path: str = field(default="")
    annotated: bool = field(default=False)

    @property
    def is_folder(self) -> bool:
        return self.doc_type == COLLECTION_TYPE

    @property
    def is_trashed(self) -> bool:
        """True if the device soft-deleted this doc (trash) or flagged it deleted."""
        return self.parent == "trash" or self.deleted

    @property
    def has_original(self) -> bool:
        """True if a downloadable original (pdf/epub) exists for this document."""
        return self.payload_hash is not None


class _Client(Protocol):
    def get_root(self) -> tuple[str, int, int]: ...
    def get_index(self, name: str, blob_hash: str) -> list[Entry]: ...
    def get_json(self, name: str, blob_hash: str) -> dict: ...


def _choose_payload(file_type: str | None, pdf: Entry | None, epub: Entry | None) -> Entry | None:
    """Pick the leaf file that represents the document's original.

    epub imports carry both a `.epub` original and a rendered `.pdf`; prefer the
    one matching the declared content fileType, else fall back to whatever exists.
    """
    if file_type == "epub" and epub is not None:
        return epub
    if file_type == "pdf" and pdf is not None:
        return pdf
    return pdf or epub


def _build_one(client: _Client, entry: Entry) -> Document | None:
    """Fetch and flatten a single top-level entry into a Document (or None)."""
    files = client.get_index(f"{entry.id}.docSchema", entry.hash)

    meta_hash: str | None = None
    content_hash: str | None = None
    pdf_file: Entry | None = None
    epub_file: Entry | None = None
    has_rm = False
    for f in files:
        if f.id.endswith(".metadata"):
            meta_hash = f.hash
        elif f.id.endswith(".content"):
            content_hash = f.hash
        elif f.id.endswith(".pdf"):
            pdf_file = f
        elif f.id.endswith(".epub"):
            epub_file = f
        elif f.id.endswith(".rm"):
            has_rm = True
    if meta_hash is None:
        return None

    meta = client.get_json(f"{entry.id}.metadata", meta_hash)
    file_type: str | None = None
    if content_hash is not None:
        content = client.get_json(f"{entry.id}.content", content_hash)
        file_type = content.get("fileType") or None

    payload = _choose_payload(file_type, pdf_file, epub_file)
    return Document(
        id=entry.id,
        name=meta.get("visibleName"),
        parent=meta.get("parent") or None,
        doc_type=meta.get("type"),
        file_type=file_type,
        deleted=bool(meta.get("deleted", False)),
        entry_hash=entry.hash,
        payload_hash=payload.hash if payload else None,
        payload_name=payload.id if payload else None,
        annotated=has_rm,
    )


def build_documents(
    client: _Client, *, limit: int | None = None, workers: int = 8
) -> list[Document]:
    """Fetch and flatten the document tree from the cloud.

    Each top-level entry needs three serial requests; fetching entries across a
    thread pool cuts the walk time roughly ``workers``-fold. ``limit`` walks only
    the first N documents (fast validation). Output order follows the root index
    regardless of completion order.
    """
    root_hash, _generation, _schema = client.get_root()
    entries = [e for e in client.get_index("root.docSchema", root_hash) if e.subfiles > 0]
    if limit is not None:
        entries = entries[:limit]
    total = len(entries)
    log.info("walking %d entries (workers=%d) ...", total, workers)

    results: list[Document | None] = [None] * total
    done = 0
    with ThreadPoolExecutor(max_workers=workers) as pool:
        future_to_idx = {pool.submit(_build_one, client, e): i for i, e in enumerate(entries)}
        for future in as_completed(future_to_idx):
            idx = future_to_idx[future]
            results[idx] = future.result()
            done += 1
            if done % 50 == 0 or done == total:
                log.info("  walked %d/%d entries", done, total)

    documents = [d for d in results if d is not None]
    resolve_paths(documents)
    log.info("walk complete: %d documents/folders", len(documents))
    return documents


def resolve_paths(documents: list[Document]) -> None:
    """Fill each document's `path` by walking its parent chain.

    A parent id that isn't among the known documents (or an empty parent) marks
    the top level. Cycles are guarded so a corrupt tree can't loop forever.
    """
    by_id = {d.id: d for d in documents}
    for doc in documents:
        parts: list[str] = []
        seen: set[str] = set()
        cur: str | None = doc.id
        while cur and cur in by_id and cur not in seen:
            seen.add(cur)
            node = by_id[cur]
            parts.append(node.name or node.id)
            cur = node.parent
        doc.path = "/".join(reversed(parts))
