"""Tests for the reMarkable client's blob fetch, focused on retry/429 behavior."""

import requests

from remarkable_sync.remarkable.client import RemarkableClient


class FakeResponse:
    def __init__(self, status_code=200, content=b"", headers=None):
        self.status_code = status_code
        self.content = content
        self.headers = headers or {}

    def raise_for_status(self):
        if self.status_code >= 400:
            raise requests.HTTPError(f"status {self.status_code}")


class FakeSession:
    def __init__(self, responses):
        self._responses = list(responses)
        self.calls = 0

    def get(self, url, headers=None, timeout=None):
        self.calls += 1
        return self._responses.pop(0)


def _client(session):
    c = RemarkableClient("device-token", session=session)
    c._session_token = "session-token"  # skip network auth for the test
    return c


def test_get_blob_returns_content_on_success():
    session = FakeSession([FakeResponse(200, b"blob-data")])
    assert _client(session).get_blob("root.docSchema", "h") == b"blob-data"


def test_get_blob_backs_off_on_429_then_succeeds(monkeypatch):
    slept = []
    monkeypatch.setattr("remarkable_sync.remarkable.client.time.sleep", lambda s: slept.append(s))
    session = FakeSession([
        FakeResponse(429, headers={"Retry-After": "3"}),
        FakeResponse(200, b"after-throttle"),
    ])
    client = _client(session)
    assert client.get_blob("x", "h") == b"after-throttle"
    assert session.calls == 2
    assert slept == [3.0]  # honored the Retry-After header


def test_get_blob_retries_transient_error_then_raises(monkeypatch):
    monkeypatch.setattr("remarkable_sync.remarkable.client.time.sleep", lambda s: None)
    session = FakeSession([FakeResponse(500) for _ in range(5)])
    client = _client(session)
    try:
        client.get_blob("x", "h", retries=5)
        assert False, "expected an error after exhausting retries"
    except requests.HTTPError:
        pass
    assert session.calls == 5
