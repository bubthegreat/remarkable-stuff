# tests/remarkable/test_index_write.py
"""Serialization of index blobs for the raw sync-v3 write path.

The fixture entries are a real doc index captured from the live account
(doc 0ef2dc3a..., 2026-09-03); the expected collection hash is the entry the
live root index held for that doc, so these tests pin the actual wire rules:
index blobs are addressed by the collection hash of their entries, children
are sorted by id, and the schema-3 layout is one header line plus one line
per entry.
"""
from remarkable_sync.remarkable.index import Entry, hash_entries, parse_index, serialize_index

_DOC_ID = "0ef2dc3a-ace2-4b77-ba15-b8c3eb8b89bd"
_DOC_LINES = [
    f"aef8a39855e261d2b41bf28f24c837e1634e76513620242a890a9c10b563a00b:0:{_DOC_ID}.content:0:26092",
    f"5fcb0dc2a4cd091cd4c22a9abc087002410e5777d75e2d9e510f52187862ceea:0:{_DOC_ID}.epub:0:418421",
    f"86b304ae13bd4f64a70f373aa6b331f46aa9a7c14a1b037f5a799f8fb5eb6c8e:0:{_DOC_ID}.metadata:0:378",
    f"c0a2ee6a02bac912742e29ef6dbe306189c4c2acbea71a44ca0da542fecae69f:0:{_DOC_ID}.pagedata:0:2286",
    f"0f4243ee2e09b143cf9511d8924313fa9c8c47a293f7fe172616984c7e7f6b57:0:{_DOC_ID}.pdf:0:2612607",
]
_DOC_COLLECTION_HASH = "097366f84adddb94c49a9d106c718fd77de2c0885ae965e46317ff79c1c10760"


def _entries():
    return [Entry.parse(line) for line in _DOC_LINES]


def test_hash_entries_matches_live_root_entry_for_doc():
    assert hash_entries(_entries()) == _DOC_COLLECTION_HASH


def test_serialize_index_round_trips_through_parse():
    blob = serialize_index(_entries())
    assert parse_index(blob) == _entries()


def test_serialize_index_writes_schema3_layout_sorted_by_id():
    # Feed entries out of order; the blob must come out header-first, one line
    # per entry sorted by id, with a trailing newline (the live blobs end in one).
    entries = list(reversed(_entries()))
    blob = serialize_index(entries)
    text = blob.decode()
    assert text.startswith("3\n")
    assert text.endswith("\n")
    assert text == "3\n" + "\n".join(_DOC_LINES) + "\n"


def test_serialize_index_empty_collection():
    assert parse_index(serialize_index([])) == []
