# tests/remarkable/test_client_write.py
import base64
import json

import requests

from remarkable_sync.remarkable.client import MIME_FOLDER, MIME_PDF, RemarkableClient


class FakeResp:
    def __init__(self, status=200, payload=None):
        self.status_code = status
        self._payload = payload or {}
        self.headers = {}
        self.text = json.dumps(self._payload)

    def json(self):
        return self._payload

    def raise_for_status(self):
        if self.status_code >= 400:
            raise requests.HTTPError(str(self.status_code))


class FakeSession:
    def __init__(self, resp):
        self.resp = resp
        self.last = None
        self.posts = 0

    def post(self, url, headers=None, data=None, timeout=None):
        self.posts += 1
        self.last = {"url": url, "headers": headers, "data": data}
        return self.resp


class RaisingSession:
    """Always raises the given exception; counts attempts."""

    def __init__(self, exc):
        self.exc = exc
        self.posts = 0

    def post(self, url, headers=None, data=None, timeout=None):
        self.posts += 1
        raise self.exc


def _client(session):
    c = RemarkableClient("dev-token", session=session)
    c._session_token = "sess"
    return c


def test_upload_file_posts_to_ingest_with_parent_and_returns_id_hash():
    session = FakeSession(FakeResp(200, {"docID": "doc-1", "hash": "h1"}))
    c = _client(session)
    doc_id, doc_hash = c.upload_file("My Doc", b"%PDF", MIME_PDF, parent="folder-9")
    assert (doc_id, doc_hash) == ("doc-1", "h1")
    assert session.last["url"].endswith("/doc/v2/files")
    assert session.last["data"] == b"%PDF"
    assert session.last["headers"]["Content-Type"] == MIME_PDF
    assert session.last["headers"]["rm-source"] == "RoR-Browser"
    meta = json.loads(base64.b64decode(session.last["headers"]["rm-meta"]))
    assert meta == {"file_name": "My Doc", "parent": "folder-9"}


def test_create_folder_uses_folder_mime_and_returns_id():
    session = FakeSession(FakeResp(200, {"docID": "fold-1", "hash": "h"}))
    c = _client(session)
    assert c.create_folder("Books", parent="") == "fold-1"
    assert session.last["headers"]["Content-Type"] == MIME_FOLDER
    assert session.last["data"] == b""


def test_upload_file_rejects_empty_document_body():
    # An empty body with a document mime is structurally identical to a folder
    # create, and the server accepts it — producing a payload-less document that
    # can never be repaired, only duplicated.
    session = FakeSession(FakeResp(200, {"docID": "doc-1", "hash": "h1"}))
    c = _client(session)
    try:
        c.upload_file("My Doc", b"", MIME_PDF, parent="f")
    except ValueError as exc:
        assert "empty" in str(exc).lower()
    else:
        raise AssertionError("expected ValueError for an empty document body")
    assert session.posts == 0


def test_read_timeout_is_not_retried():
    # The POST creates a document and is not idempotent. A read timeout may arrive
    # after the server already ingested the body, so retrying duplicates the doc.
    session = RaisingSession(requests.ReadTimeout("timed out"))
    c = _client(session)
    try:
        c.upload_file("Doc", b"%PDF", MIME_PDF)
    except requests.ReadTimeout:
        pass
    else:
        raise AssertionError("expected the ReadTimeout to propagate")
    assert session.posts == 1


def test_server_error_is_not_retried():
    session = FakeSession(FakeResp(502, {}))
    c = _client(session)
    try:
        c.upload_file("Doc", b"%PDF", MIME_PDF)
    except requests.HTTPError:
        pass
    else:
        raise AssertionError("expected the HTTPError to propagate")
    assert session.posts == 1


def test_client_error_is_not_retried():
    session = FakeSession(FakeResp(400, {}))
    c = _client(session)
    try:
        c.upload_file("Doc", b"%PDF", MIME_PDF)
    except requests.HTTPError:
        pass
    else:
        raise AssertionError("expected the HTTPError to propagate")
    assert session.posts == 1


def test_connection_error_is_retried(monkeypatch):
    monkeypatch.setattr("remarkable_sync.remarkable.client.time.sleep", lambda _s: None)
    # Nothing reached the server, so re-sending cannot duplicate anything.
    session = RaisingSession(requests.ConnectionError("refused"))
    c = _client(session)
    try:
        c.upload_file("Doc", b"%PDF", MIME_PDF, retries=3)
    except requests.ConnectionError:
        pass
    else:
        raise AssertionError("expected the ConnectionError to propagate")
    assert session.posts == 3


def test_rate_limit_is_retried(monkeypatch):
    monkeypatch.setattr("remarkable_sync.remarkable.client.time.sleep", lambda _s: None)

    class Throttled:
        def __init__(self):
            self.posts = 0

        def post(self, url, headers=None, data=None, timeout=None):
            self.posts += 1
            if self.posts == 1:
                resp = FakeResp(429, {})
                resp.headers = {"Retry-After": "0"}
                return resp
            return FakeResp(200, {"docID": "doc-1", "hash": "h1"})

    session = Throttled()
    c = _client(session)
    assert c.upload_file("Doc", b"%PDF", MIME_PDF) == ("doc-1", "h1")
    assert session.posts == 2
