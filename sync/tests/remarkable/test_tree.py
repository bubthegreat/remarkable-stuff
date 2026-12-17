"""Tests for walking the reMarkable document tree into a flat document model.

Uses a fake in-memory client so the walk logic is exercised with no network.
"""

import json

from remarkable_sync.remarkable.index import Entry
from remarkable_sync.remarkable.tree import Document, build_documents, resolve_paths


class FakeClient:
    """In-memory stand-in for RemarkableClient.

    `indexes` maps a blob hash -> list[Entry] (index contents).
    `jsons` maps a blob hash -> dict (metadata/content contents).
    """

    def __init__(self, root_hash, indexes, jsons):
        self._root_hash = root_hash
        self._indexes = indexes
        self._jsons = jsons

    def get_root(self):
        return self._root_hash, 1, 3

    def get_index(self, name, blob_hash):
        return self._indexes[blob_hash]

    def get_json(self, name, blob_hash):
        return self._jsons[blob_hash]


def _doc_index(doc_id, *, meta_hash, content_hash=None, files=()):
    entries = [Entry(meta_hash, "0", f"{doc_id}.metadata", 0, 1)]
    if content_hash:
        entries.append(Entry(content_hash, "0", f"{doc_id}.content", 0, 1))
    for fhash, fname in files:
        entries.append(Entry(fhash, "0", fname, 0, 1))
    return entries


def test_folder_and_document_path_resolution():
    # root -> folder "Books" -> document "Novel"
    root = [
        Entry("h-folder", "80000000", "folder-1", 1, 10),
        Entry("h-doc", "80000000", "doc-1", 3, 100),
    ]
    indexes = {
        "root-hash": root,
        "h-folder": _doc_index("folder-1", meta_hash="m-folder"),
        "h-doc": _doc_index("doc-1", meta_hash="m-doc", content_hash="c-doc",
                            files=[("p-doc", "doc-1.pdf")]),
    }
    jsons = {
        "m-folder": {"visibleName": "Books", "parent": "", "type": "CollectionType"},
        "m-doc": {"visibleName": "Novel", "parent": "folder-1", "type": "DocumentType"},
        "c-doc": {"fileType": "pdf"},
    }
    docs = build_documents(FakeClient("root-hash", indexes, jsons))
    by_id = {d.id: d for d in docs}

    assert by_id["folder-1"].path == "Books"
    assert by_id["folder-1"].is_folder
    assert by_id["doc-1"].path == "Books/Novel"
    assert by_id["doc-1"].file_type == "pdf"
    assert by_id["doc-1"].payload_name == "doc-1.pdf"
    assert by_id["doc-1"].has_original


def test_epub_prefers_epub_original_over_rendered_pdf():
    # epub imports carry BOTH {id}.epub and a rendered {id}.pdf; must pick .epub
    root = [Entry("h", "80000000", "e1", 4, 100)]
    indexes = {
        "h-root": root,
        "h": _doc_index("e1", meta_hash="m", content_hash="c",
                        files=[("p-pdf", "e1.pdf"), ("p-epub", "e1.epub")]),
    }
    jsons = {
        "m": {"visibleName": "Jumper", "parent": "", "type": "DocumentType"},
        "c": {"fileType": "epub"},
    }
    docs = build_documents(FakeClient("h-root", indexes, jsons))
    doc = docs[0]
    assert doc.file_type == "epub"
    assert doc.payload_name == "e1.epub"
    assert doc.payload_hash == "p-epub"


def test_native_notebook_has_no_original():
    root = [Entry("h", "80000000", "n1", 2, 100)]
    indexes = {
        "h-root": root,
        "h": _doc_index("n1", meta_hash="m", content_hash="c"),  # no pdf/epub file
    }
    jsons = {
        "m": {"visibleName": "Notes", "parent": "", "type": "DocumentType"},
        "c": {"fileType": "notebook"},
    }
    docs = build_documents(FakeClient("h-root", indexes, jsons))
    assert docs[0].file_type == "notebook"
    assert not docs[0].has_original
    assert docs[0].payload_hash is None


def test_deleted_flag_is_captured():
    root = [Entry("h", "80000000", "d1", 2, 100)]
    indexes = {"h-root": root,
               "h": _doc_index("d1", meta_hash="m", content_hash="c",
                               files=[("p", "d1.pdf")])}
    jsons = {
        "m": {"visibleName": "Gone", "parent": "", "type": "DocumentType", "deleted": True},
        "c": {"fileType": "pdf"},
    }
    docs = build_documents(FakeClient("h-root", indexes, jsons))
    assert docs[0].deleted is True


def test_entries_without_subfiles_are_skipped():
    # subfiles==0 means an empty/placeholder entry with no doc schema to fetch
    root = [Entry("h-empty", "0", "empty-1", 0, 0)]
    docs = build_documents(FakeClient("h-root", {"h-root": root}, {}))
    assert docs == []


def test_resolve_paths_handles_missing_parent_as_root():
    # a doc whose parent id isn't among known nodes lands at the top level
    docs = [
        Document(id="x", name="Orphan", parent="ghost", doc_type="DocumentType",
                 file_type="pdf", deleted=False, entry_hash="h",
                 payload_hash="p", payload_name="x.pdf"),
    ]
    resolve_paths(docs)
    assert docs[0].path == "Orphan"


def test_resolve_paths_guards_against_cycles():
    a = Document(id="a", name="A", parent="b", doc_type="CollectionType",
                 file_type=None, deleted=False, entry_hash="ha",
                 payload_hash=None, payload_name=None)
    b = Document(id="b", name="B", parent="a", doc_type="CollectionType",
                 file_type=None, deleted=False, entry_hash="hb",
                 payload_hash=None, payload_name=None)
    resolve_paths([a, b])  # must terminate, not infinite-loop
    assert a.path and b.path


def _doc(**kw):
    base = dict(id="x", name="n", parent=None, doc_type="DocumentType",
               file_type="pdf", deleted=False, entry_hash="e",
               payload_hash="h", payload_name="x.pdf", path="n")
    base.update(kw)
    return Document(**base)


def test_is_trashed_true_when_parent_is_trash():
    assert _doc(parent="trash").is_trashed is True


def test_is_trashed_true_when_deleted_flag_set():
    assert _doc(deleted=True).is_trashed is True


def test_is_trashed_false_for_active_doc():
    assert _doc(parent="root-folder-id").is_trashed is False
