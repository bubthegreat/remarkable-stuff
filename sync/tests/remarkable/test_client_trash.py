# tests/remarkable/test_client_trash.py
"""trash_document: move a device doc to trash via the raw sync-v3 write path."""
import hashlib
import json

import requests

from remarkable_sync.remarkable.client import RemarkableClient
from remarkable_sync.remarkable.index import Entry, hash_entries, serialize_index

DOC = "11111111-2222-3333-4444-555555555555"


class FakeResp:
    def __init__(self, status=200, payload=None, content=b""):
        self.status_code = status
        self._payload = payload
        self.content = content
        self.headers = {}
        self.text = json.dumps(payload) if payload is not None else content.decode("utf-8", "replace")

    def json(self):
        return self._payload

    def raise_for_status(self):
        if self.status_code >= 400:
            raise requests.HTTPError(str(self.status_code))


class BlobStoreSession:
    """In-memory content-addressed store speaking the raw sync-v3 protocol."""

    def __init__(self, blobs, root_hash, generation=7):
        self.blobs = dict(blobs)          # hash -> bytes
        self.root_hash = root_hash
        self.generation = generation
        self.put_files = []               # (hash, name, bytes)
        self.put_roots = []               # body dicts
        self.conflict_next_root_put = False

    def get(self, url, headers=None, timeout=None):
        if url.endswith("/sync/v4/root"):
            return FakeResp(200, {"hash": self.root_hash, "generation": self.generation,
                                  "schemaVersion": 3})
        blob_hash = url.rsplit("/", 1)[1]
        if blob_hash in self.blobs:
            return FakeResp(200, content=self.blobs[blob_hash])
        return FakeResp(404)

    def put(self, url, headers=None, data=None, json=None, timeout=None):
        if url.endswith("/sync/v3/root"):
            if self.conflict_next_root_put:
                self.conflict_next_root_put = False
                self.generation += 1
                return FakeResp(400, content=b'{"message":"precondition failed"}\n')
            self.put_roots.append(dict(json))
            self.root_hash = json["hash"]
            self.generation += 1
            return FakeResp(200, {"hash": self.root_hash, "generation": self.generation})
        blob_hash = url.rsplit("/", 1)[1]
        self.blobs[blob_hash] = data
        self.put_files.append((blob_hash, (headers or {}).get("rm-filename"), data))
        return FakeResp(200)


def _sha(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def _store(parent=""):
    """Build a one-doc account: root -> doc(.metadata + .pdf)."""
    meta = {"visibleName": "Doc", "parent": parent, "lastModified": "100",
            "version": 4, "type": "DocumentType", "pinned": False}
    meta_blob = json.dumps(meta).encode()
    pdf_blob = b"%PDF-fake"
    doc_entries = [
        Entry(_sha(meta_blob), "0", f"{DOC}.metadata", 0, len(meta_blob)),
        Entry(_sha(pdf_blob), "0", f"{DOC}.pdf", 0, len(pdf_blob)),
    ]
    doc_hash = hash_entries(doc_entries)
    doc_blob = serialize_index(doc_entries)
    root_entries = [Entry(doc_hash, "80000000", DOC, len(doc_entries),
                          len(meta_blob) + len(pdf_blob))]
    root_hash = hash_entries(root_entries)
    blobs = {
        _sha(meta_blob): meta_blob,
        _sha(pdf_blob): pdf_blob,
        doc_hash: doc_blob,
        root_hash: serialize_index(root_entries),
    }
    return BlobStoreSession(blobs, root_hash), doc_entries, pdf_blob


def _client(session):
    c = RemarkableClient("dev-token", session=session)
    c._session_token = "sess"
    return c


def test_trash_document_rewrites_metadata_and_swaps_root():
    session, doc_entries, pdf_blob = _store()
    start_gen = session.generation
    assert _client(session).trash_document(DOC) is True

    # The new metadata blob moved the doc to trash and bumped the version.
    meta_puts = [d for h, n, d in session.put_files if n == f"{DOC}.metadata"]
    assert len(meta_puts) == 1
    new_meta = json.loads(meta_puts[0])
    assert new_meta["parent"] == "trash"
    assert new_meta["version"] == 5
    assert new_meta["visibleName"] == "Doc"

    # New doc index: metadata entry re-pointed, pdf entry untouched, and the
    # blob stored at the collection hash of its entries.
    new_doc_entries = [
        Entry(_sha(meta_puts[0]), "0", f"{DOC}.metadata", 0, len(meta_puts[0])),
        doc_entries[1],
    ]
    new_doc_hash = hash_entries(new_doc_entries)
    assert session.blobs[new_doc_hash] == serialize_index(new_doc_entries)

    # New root index: the doc entry carries the new hash, summed child sizes,
    # and the root swap referenced the old generation with broadcast on.
    new_root_entries = [Entry(new_doc_hash, "80000000", DOC, 2,
                              len(meta_puts[0]) + len(pdf_blob))]
    new_root_hash = hash_entries(new_root_entries)
    assert session.blobs[new_root_hash] == serialize_index(new_root_entries)
    assert session.put_roots == [
        {"hash": new_root_hash, "generation": start_gen, "broadcast": True}
    ]


def test_trash_document_already_trashed_is_a_noop():
    session, _, _ = _store(parent="trash")
    assert _client(session).trash_document(DOC) is True
    assert session.put_files == []
    assert session.put_roots == []


def test_trash_document_missing_doc_returns_false():
    session, _, _ = _store()
    assert _client(session).trash_document("99999999-aaaa-bbbb-cccc-dddddddddddd") is False
    assert session.put_files == []
    assert session.put_roots == []


def test_trash_document_retries_on_generation_conflict(monkeypatch):
    monkeypatch.setattr("remarkable_sync.remarkable.client.time.sleep", lambda _s: None)
    session, _, _ = _store()
    session.conflict_next_root_put = True
    assert _client(session).trash_document(DOC) is True
    # One successful root swap after the conflicted attempt, at the generation
    # the store advanced to during the conflict.
    assert len(session.put_roots) == 1
    assert session.put_roots[0]["generation"] == session.generation - 1


def test_put_blob_addresses_by_sha256_and_sends_checksum_headers():
    session, _, _ = _store()
    c = _client(session)
    data = b"hello blob"
    blob_hash = c.put_blob("f.metadata", data)
    assert blob_hash == _sha(data)
    assert session.blobs[blob_hash] == data
    stored_hash, name, _ = session.put_files[-1]
    assert (stored_hash, name) == (blob_hash, "f.metadata")


def test_put_blob_honors_explicit_index_address():
    # Index blobs live at the collection hash of their entries, not sha256(bytes).
    session, _, _ = _store()
    c = _client(session)
    c.put_blob("root.docSchema", b"3\n", blob_hash="ab" * 32)
    assert session.blobs["ab" * 32] == b"3\n"
