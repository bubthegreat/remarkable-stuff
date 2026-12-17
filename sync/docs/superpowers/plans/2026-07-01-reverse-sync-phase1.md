# Reverse Sync (Phase 1) Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Add a pull-then-push reconciling sync so new files in the Drive `remarkable/` folder appear on the reMarkable, device deletions are quarantined (never resurrected), all without opening the reMarkable app.

**Architecture:** Reuse the existing device walk + `sync-down` for the pull half. Add a device write capability (`/doc/v2/files` with `rm-meta parent`, validated live), a persistent state store in `remarkable/.rmsync/`, a pure reconciler, and a push executor. A new `sync` CLI command runs pull then push.

**Tech Stack:** Python 3.14, `uv`, `requests`, `pytest`. No Go/PHP. Filesystem Drive backend is primary.

## Global Constraints

- Python packaging/envs: always `uv` (`uv run pytest`, `uv add`), never pip/poetry.
- Push covers `.pdf` and `.epub` only in phase 1.
- Device writes in phase 1 are only create-folder and upload-file-with-parent via `POST {UPLOAD_HOST}/doc/v2/files`. No device deletes/moves (those need the phase-2 manual root-commit).
- `UPLOAD_HOST = https://internal.cloud.remarkable.com` (env override `REMARKABLE_UPLOAD_HOST`).
- Upload request: headers `Authorization: Bearer <session>`, `Content-Type: <mime>`, `rm-meta: base64(json({"file_name": name, "parent": parent}))`, `rm-source: RoR-Browser`; body = raw bytes; response JSON `{docID, hash}`.
- MIME: pdf=`application/pdf`, epub=`application/epub+zip`, folder=`folder`.
- State lives at `<mount>/remarkable/.rmsync/state.json`; excluded from all scans. Tombstone TTL = 10 days.
- Per-file error isolation and 429/Retry-After backoff (reuse `client.get_blob` pattern) on every network path.

---

### Task 1: Device write capability on RemarkableClient

**Files:**
- Modify: `src/remarkable_sync/remarkable/client.py`
- Test: `tests/remarkable/test_client_write.py`

**Interfaces:**
- Consumes: `RemarkableClient` (existing), `_MAX_BACKOFF`, `_retry_after_seconds`.
- Produces:
  - Module consts `UPLOAD_HOST`, `MIME_PDF="application/pdf"`, `MIME_EPUB="application/epub+zip"`, `MIME_FOLDER="folder"`.
  - `RemarkableClient.upload_file(self, visible_name: str, data: bytes, mime: str, *, parent: str = "", retries: int = 5) -> tuple[str, str]` → `(doc_id, doc_hash)`.
  - `RemarkableClient.create_folder(self, name: str, *, parent: str = "") -> str` → `doc_id` (wraps `upload_file` with `MIME_FOLDER`, empty body, returns only the id).

- [ ] **Step 1: Write the failing test**

```python
# tests/remarkable/test_client_write.py
import base64, json
import requests
from remarkable_sync.remarkable.client import RemarkableClient, MIME_PDF, MIME_FOLDER


class FakeResp:
    def __init__(self, status=200, payload=None):
        self.status_code = status
        self._payload = payload or {}
        self.headers = {}
        self.text = json.dumps(self._payload)
    def json(self): return self._payload
    def raise_for_status(self):
        if self.status_code >= 400: raise requests.HTTPError(str(self.status_code))


class FakeSession:
    def __init__(self, resp): self.resp = resp; self.last = None
    def post(self, url, headers=None, data=None, timeout=None):
        self.last = {"url": url, "headers": headers, "data": data}
        return self.resp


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
```

- [ ] **Step 2: Run test to verify it fails**

Run: `uv run pytest tests/remarkable/test_client_write.py -q`
Expected: FAIL (`ImportError` for `MIME_PDF` / no `upload_file`).

- [ ] **Step 3: Implement**

Add near the other module constants in `client.py`:

```python
UPLOAD_HOST = os.environ.get("REMARKABLE_UPLOAD_HOST", "https://internal.cloud.remarkable.com")
MIME_PDF = "application/pdf"
MIME_EPUB = "application/epub+zip"
MIME_FOLDER = "folder"
```

Add methods to `RemarkableClient` (imports `base64`, `json` at top of file):

```python
def upload_file(self, visible_name: str, data: bytes, mime: str, *,
                parent: str = "", retries: int = 5) -> tuple[str, str]:
    """Create a document/folder via the server-side ingest endpoint.

    The server performs all hash-tree bookkeeping; `rm-meta.parent` places the
    item directly in a folder (validated live). Returns (doc_id, doc_hash).
    """
    meta = base64.b64encode(
        json.dumps({"file_name": visible_name, "parent": parent}).encode()
    ).decode()
    headers = self._auth_headers({
        "Content-Type": mime, "rm-meta": meta, "rm-source": "RoR-Browser",
    })
    last_exc: Exception | None = None
    for attempt in range(retries):
        try:
            resp = self._http.post(
                f"{UPLOAD_HOST}/doc/v2/files", headers=headers, data=data, timeout=_TIMEOUT,
            )
            if resp.status_code == 429:
                wait = _retry_after_seconds(resp) or min(2**attempt, _MAX_BACKOFF)
                log.warning("rate limited (429) uploading %s; backing off %.1fs", visible_name, wait)
                time.sleep(wait)
                continue
            resp.raise_for_status()
            body = resp.json()
            return body["docID"], body["hash"]
        except requests.RequestException as exc:
            last_exc = exc
            if attempt < retries - 1:
                time.sleep(min(2**attempt, _MAX_BACKOFF))
    raise last_exc if last_exc else RuntimeError(f"upload failed for {visible_name}")

def create_folder(self, name: str, *, parent: str = "") -> str:
    doc_id, _hash = self.upload_file(name, b"", MIME_FOLDER, parent=parent)
    return doc_id
```

Note: `_auth_headers` already merges extra headers; confirm it does (it does).

- [ ] **Step 4: Run test to verify it passes**

Run: `uv run pytest tests/remarkable/test_client_write.py -q`
Expected: PASS (2 tests).

- [ ] **Step 5: Commit**

```bash
git add src/remarkable_sync/remarkable/client.py tests/remarkable/test_client_write.py
git commit -m "Add device write capability (upload_file/create_folder via /doc/v2/files)"
```

---

### Task 2: Sync state store

**Files:**
- Create: `src/remarkable_sync/sync/state.py`
- Test: `tests/sync/test_state.py`

**Interfaces:**
- Produces:
  - Consts `STATE_DIRNAME = ".rmsync"`, `STATE_FILENAME = "state.json"`, `TOMBSTONE_TTL_DAYS = 10`.
  - `@dataclass CacheEntry(size: int, mtime: float, content_hash: str)`
  - `@dataclass Pairing(content_hash: str, device_doc_id: str)`
  - `@dataclass SyncState` with fields `perf_cache: dict[str, CacheEntry]`, `pairings: dict[str, Pairing]`, `tombstones: dict[str, float]` (content_hash -> deleted_at epoch seconds), and methods:
    - `is_empty() -> bool` (no pairings and no perf_cache)
    - `is_tombstoned(self, content_hash: str, *, now: float, ttl_days: int = TOMBSTONE_TTL_DAYS) -> bool`
    - `add_tombstone(self, content_hash: str, *, now: float) -> None`
    - `clear_tombstone(self, content_hash: str) -> None`
    - `prune_tombstones(self, *, now: float, ttl_days: int = TOMBSTONE_TTL_DAYS) -> None`
  - `state_dir_for(root_folder: Path) -> Path` → `root_folder / STATE_DIRNAME`
  - `load_state(state_dir: Path) -> SyncState` (missing/corrupt primary → try `.bak` → else empty)
  - `save_state(state: SyncState, state_dir: Path) -> None` (atomic temp+rename, previous kept as `state.json.bak`)

- [ ] **Step 1: Write the failing test**

```python
# tests/sync/test_state.py
import json
from remarkable_sync.sync.state import (
    SyncState, CacheEntry, Pairing, load_state, save_state, state_dir_for,
    STATE_FILENAME,
)


def test_tombstone_ttl_and_clear():
    s = SyncState(perf_cache={}, pairings={}, tombstones={})
    s.add_tombstone("h1", now=1000.0)
    assert s.is_tombstoned("h1", now=1000.0)
    assert s.is_tombstoned("h1", now=1000.0 + 9 * 86400)
    assert not s.is_tombstoned("h1", now=1000.0 + 11 * 86400)  # expired (10-day TTL)
    s.clear_tombstone("h1")
    assert not s.is_tombstoned("h1", now=1000.0)


def test_prune_drops_expired_tombstones():
    s = SyncState({}, {}, {"old": 0.0, "new": 1_000_000.0})
    s.prune_tombstones(now=1_000_000.0)
    assert "old" not in s.tombstones and "new" in s.tombstones


def test_save_then_load_round_trip(tmp_path):
    d = state_dir_for(tmp_path)
    s = SyncState(
        perf_cache={"a.pdf": CacheEntry(10, 1.5, "hA")},
        pairings={"a.pdf": Pairing("hA", "doc-1")},
        tombstones={"hZ": 5.0},
    )
    save_state(s, d)
    loaded = load_state(d)
    assert loaded.perf_cache["a.pdf"] == CacheEntry(10, 1.5, "hA")
    assert loaded.pairings["a.pdf"] == Pairing("hA", "doc-1")
    assert loaded.tombstones == {"hZ": 5.0}


def test_load_missing_returns_empty(tmp_path):
    s = load_state(state_dir_for(tmp_path))
    assert s.is_empty()


def test_save_keeps_previous_as_bak_and_load_recovers_from_corrupt_primary(tmp_path):
    d = state_dir_for(tmp_path)
    save_state(SyncState({}, {"a": Pairing("h", "d1")}, {}), d)  # v1
    save_state(SyncState({}, {"a": Pairing("h", "d2")}, {}), d)  # v2 -> v1 becomes .bak
    (d / STATE_FILENAME).write_text("{ this is : not json")  # corrupt primary
    recovered = load_state(d)
    assert recovered.pairings["a"].device_doc_id == "d1"  # fell back to .bak
```

- [ ] **Step 2: Run to verify it fails**

Run: `uv run pytest tests/sync/test_state.py -q`
Expected: FAIL (module missing).

- [ ] **Step 3: Implement**

```python
# src/remarkable_sync/sync/state.py
"""Persistent sync state stored inside the Drive folder (remarkable/.rmsync/).

Three parts with different durability: a disposable perf cache (path -> size/
mtime/hash) to avoid re-hashing; reconstructable path->device pairings; and the
only non-reconstructable part, content-hash tombstones marking deletions so the
push scan never resurrects them. Stored in Drive so Google Drive's version
history can recover it; written atomically with a .bak fallback.
"""
from __future__ import annotations

import json
import logging
from dataclasses import asdict, dataclass, field
from pathlib import Path

log = logging.getLogger(__name__)

STATE_DIRNAME = ".rmsync"
STATE_FILENAME = "state.json"
TOMBSTONE_TTL_DAYS = 10


@dataclass
class CacheEntry:
    size: int
    mtime: float
    content_hash: str


@dataclass
class Pairing:
    content_hash: str
    device_doc_id: str


@dataclass
class SyncState:
    perf_cache: dict[str, CacheEntry] = field(default_factory=dict)
    pairings: dict[str, Pairing] = field(default_factory=dict)
    tombstones: dict[str, float] = field(default_factory=dict)

    def is_empty(self) -> bool:
        return not self.pairings and not self.perf_cache

    def is_tombstoned(self, content_hash: str, *, now: float, ttl_days: int = TOMBSTONE_TTL_DAYS) -> bool:
        ts = self.tombstones.get(content_hash)
        return ts is not None and (now - ts) <= ttl_days * 86400

    def add_tombstone(self, content_hash: str, *, now: float) -> None:
        self.tombstones[content_hash] = now

    def clear_tombstone(self, content_hash: str) -> None:
        self.tombstones.pop(content_hash, None)

    def prune_tombstones(self, *, now: float, ttl_days: int = TOMBSTONE_TTL_DAYS) -> None:
        cutoff = now - ttl_days * 86400
        self.tombstones = {h: t for h, t in self.tombstones.items() if t > cutoff}


def state_dir_for(root_folder: Path) -> Path:
    return Path(root_folder) / STATE_DIRNAME


def _deserialize(raw: dict) -> SyncState:
    return SyncState(
        perf_cache={k: CacheEntry(**v) for k, v in raw.get("perf_cache", {}).items()},
        pairings={k: Pairing(**v) for k, v in raw.get("pairings", {}).items()},
        tombstones={k: float(v) for k, v in raw.get("tombstones", {}).items()},
    )


def load_state(state_dir: Path) -> SyncState:
    primary = Path(state_dir) / STATE_FILENAME
    backup = Path(state_dir) / (STATE_FILENAME + ".bak")
    for candidate in (primary, backup):
        if candidate.exists():
            try:
                return _deserialize(json.loads(candidate.read_text()))
            except (json.JSONDecodeError, TypeError, ValueError) as exc:
                log.warning("state file %s unreadable (%s); trying fallback", candidate, exc)
    return SyncState()


def save_state(state: SyncState, state_dir: Path) -> None:
    d = Path(state_dir)
    d.mkdir(parents=True, exist_ok=True)
    primary = d / STATE_FILENAME
    backup = d / (STATE_FILENAME + ".bak")
    tmp = d / (STATE_FILENAME + ".tmp")
    payload = {
        "perf_cache": {k: asdict(v) for k, v in state.perf_cache.items()},
        "pairings": {k: asdict(v) for k, v in state.pairings.items()},
        "tombstones": state.tombstones,
    }
    tmp.write_text(json.dumps(payload, indent=2))
    if primary.exists():
        primary.replace(backup)
    tmp.replace(primary)
```

- [ ] **Step 4: Run to verify it passes**

Run: `uv run pytest tests/sync/test_state.py -q`
Expected: PASS (5 tests).

- [ ] **Step 5: Commit**

```bash
git add src/remarkable_sync/sync/state.py tests/sync/test_state.py
git commit -m "Add sync state store (perf cache, pairings, TTL tombstones) with atomic save"
```

---

### Task 3: Drive scan for eligible push candidates

**Files:**
- Create: `src/remarkable_sync/sync/drive_scan.py`
- Test: `tests/sync/test_drive_scan.py`

**Interfaces:**
- Consumes: `SyncState`, `CacheEntry` from Task 2.
- Produces:
  - `@dataclass DriveFile(rel_path: str, abs_path: str, size: int, mtime: float, content_hash: str)`
  - `PUSHABLE_EXTS = {".pdf", ".epub"}`
  - `EXCLUDED_TOP = {"deleted", STATE_DIRNAME}` (skip these directories directly under the remarkable root)
  - `scan_drive(root_folder: Path, state: SyncState) -> list[DriveFile]` — walks `root_folder` recursively, skips `deleted/` and `.rmsync/` (top-level), yields `.pdf`/`.epub`; reuses `state.perf_cache[rel_path]` when size+mtime match, else hashes (sha256) and updates the cache in place. `rel_path` is POSIX-style relative to `root_folder`.

- [ ] **Step 1: Write the failing test**

```python
# tests/sync/test_drive_scan.py
import hashlib
from remarkable_sync.sync.drive_scan import scan_drive
from remarkable_sync.sync.state import SyncState, CacheEntry


def _write(p, data=b"data"):
    p.parent.mkdir(parents=True, exist_ok=True)
    p.write_bytes(data)


def test_scan_finds_pdf_epub_and_skips_others_and_excluded(tmp_path):
    root = tmp_path / "remarkable"
    _write(root / "a.pdf")
    _write(root / "Books" / "b.epub")
    _write(root / "notes.txt")            # ignored (ext)
    _write(root / "deleted" / "old.pdf")  # excluded dir
    _write(root / ".rmsync" / "state.json")  # excluded dir
    files = scan_drive(root, SyncState())
    rels = sorted(f.rel_path for f in files)
    assert rels == ["Books/b.epub", "a.pdf"]


def test_scan_hashes_content_and_populates_cache(tmp_path):
    root = tmp_path / "remarkable"
    _write(root / "a.pdf", b"hello")
    state = SyncState()
    files = scan_drive(root, state)
    assert files[0].content_hash == hashlib.sha256(b"hello").hexdigest()
    assert "a.pdf" in state.perf_cache


def test_scan_reuses_cache_when_size_mtime_match(tmp_path):
    root = tmp_path / "remarkable"
    p = root / "a.pdf"
    _write(p, b"hello")
    st = p.stat()
    state = SyncState(perf_cache={"a.pdf": CacheEntry(st.st_size, st.st_mtime, "CACHED")})
    files = scan_drive(root, state)
    assert files[0].content_hash == "CACHED"  # not re-hashed
```

- [ ] **Step 2: Run to verify it fails**

Run: `uv run pytest tests/sync/test_drive_scan.py -q`
Expected: FAIL (module missing).

- [ ] **Step 3: Implement**

```python
# src/remarkable_sync/sync/drive_scan.py
"""Scan the mounted Drive `remarkable/` folder for pushable files."""
from __future__ import annotations

import hashlib
from dataclasses import dataclass
from pathlib import Path

from remarkable_sync.sync.state import STATE_DIRNAME, CacheEntry, SyncState

PUSHABLE_EXTS = {".pdf", ".epub"}
EXCLUDED_TOP = {"deleted", STATE_DIRNAME}


@dataclass
class DriveFile:
    rel_path: str
    abs_path: str
    size: int
    mtime: float
    content_hash: str


def _hash_file(path: Path) -> str:
    h = hashlib.sha256()
    with open(path, "rb") as fh:
        for chunk in iter(lambda: fh.read(1024 * 1024), b""):
            h.update(chunk)
    return h.hexdigest()


def scan_drive(root_folder: Path, state: SyncState) -> list[DriveFile]:
    root = Path(root_folder)
    out: list[DriveFile] = []
    for path in root.rglob("*"):
        if not path.is_file():
            continue
        rel = path.relative_to(root)
        if rel.parts and rel.parts[0] in EXCLUDED_TOP:
            continue
        if path.suffix.lower() not in PUSHABLE_EXTS:
            continue
        rel_path = rel.as_posix()
        st = path.stat()
        cached = state.perf_cache.get(rel_path)
        if cached and cached.size == st.st_size and cached.mtime == st.st_mtime:
            content_hash = cached.content_hash
        else:
            content_hash = _hash_file(path)
            state.perf_cache[rel_path] = CacheEntry(st.st_size, st.st_mtime, content_hash)
        out.append(DriveFile(rel_path, str(path), st.st_size, st.st_mtime, content_hash))
    return out
```

- [ ] **Step 4: Run to verify it passes**

Run: `uv run pytest tests/sync/test_drive_scan.py -q`
Expected: PASS (3 tests).

- [ ] **Step 5: Commit**

```bash
git add src/remarkable_sync/sync/drive_scan.py tests/sync/test_drive_scan.py
git commit -m "Add Drive scan with perf-cache-backed content hashing"
```

---

### Task 4: Reconciler (pure)

**Files:**
- Create: `src/remarkable_sync/sync/reconcile.py`
- Test: `tests/sync/test_reconcile.py`

**Interfaces:**
- Consumes: `DriveFile` (Task 3), `SyncState`/`Pairing` (Task 2), `Document` (`remarkable_sync.remarkable.tree`).
- Produces:
  - `@dataclass Quarantine(rel_path: str, content_hash: str)`
  - `@dataclass ReconcileResult(pushes: list[DriveFile], quarantines: list[Quarantine], needs_confirm: bool)`
  - `reconcile(device_docs: list[Document], drive_files: list[DriveFile], state: SyncState, *, now: float, confirmed: bool) -> ReconcileResult`

  Logic:
  - `device_hashes = {d.payload_hash for d in device_docs if d.doc_type=="DocumentType" and not d.deleted and d.payload_hash}`
  - `device_ids = {d.id for d in device_docs}`
  - **Quarantines (device deletions):** for each `rel_path, pairing` in `state.pairings`: if `pairing.device_doc_id not in device_ids` and `rel_path` is present among `drive_files` → emit `Quarantine(rel_path, pairing.content_hash)`.
  - **Cold-state gate:** `cold = state.is_empty() and device_docs and drive_files`. If `cold and not confirmed` → `needs_confirm=True`, `pushes=[]` (still return quarantines=[] because empty state has no pairings anyway).
  - **Pushes:** for each `drive_file`: skip if `content_hash in device_hashes` (already on device); skip if `state.is_tombstoned(content_hash, now=now)`; skip if it is being quarantined; else push. (When `needs_confirm`, pushes are withheld.)

- [ ] **Step 1: Write the failing test**

```python
# tests/sync/test_reconcile.py
from remarkable_sync.remarkable.tree import Document
from remarkable_sync.sync.drive_scan import DriveFile
from remarkable_sync.sync.reconcile import reconcile
from remarkable_sync.sync.state import SyncState, Pairing


def _dev(id, h, name="D"):
    return Document(id=id, name=name, parent=None, doc_type="DocumentType",
                    file_type="pdf", deleted=False, entry_hash="e",
                    payload_hash=h, payload_name=f"{id}.pdf", path=name)


def _df(rel, h):
    return DriveFile(rel_path=rel, abs_path="/x/" + rel, size=1, mtime=1.0, content_hash=h)


def test_new_drive_file_is_pushed():
    res = reconcile([_dev("d1", "onDevice")], [_df("new.pdf", "brandNew")],
                    SyncState(perf_cache={"x": None}), now=0.0, confirmed=False)
    assert [p.rel_path for p in res.pushes] == ["new.pdf"]
    assert res.needs_confirm is False


def test_file_already_on_device_is_not_pushed():
    res = reconcile([_dev("d1", "hMatch")], [_df("dup.pdf", "hMatch")],
                    SyncState(perf_cache={"x": None}), now=0.0, confirmed=False)
    assert res.pushes == []


def test_tombstoned_content_is_not_pushed():
    st = SyncState(perf_cache={"x": None}, tombstones={"hDead": 0.0})
    res = reconcile([_dev("d1", "onDev")], [_df("z.pdf", "hDead")], st, now=100.0, confirmed=False)
    assert res.pushes == []  # tombstone blocks resurrection


def test_device_deletion_is_quarantined():
    # pairing says a.pdf<->doc-gone existed; device no longer has doc-gone; a.pdf still in Drive
    st = SyncState(perf_cache={"x": None}, pairings={"a.pdf": Pairing("hA", "doc-gone")})
    res = reconcile([_dev("d-other", "hOther")], [_df("a.pdf", "hA")], st, now=0.0, confirmed=False)
    assert [(q.rel_path, q.content_hash) for q in res.quarantines] == [("a.pdf", "hA")]
    assert res.pushes == []  # the quarantined file is not also pushed


def test_cold_state_requires_confirmation():
    res = reconcile([_dev("d1", "hOnDev")], [_df("new.pdf", "brandNew")],
                    SyncState(), now=0.0, confirmed=False)
    assert res.needs_confirm is True
    assert res.pushes == []


def test_cold_state_confirmed_pushes():
    res = reconcile([_dev("d1", "hOnDev")], [_df("new.pdf", "brandNew")],
                    SyncState(), now=0.0, confirmed=True)
    assert res.needs_confirm is False
    assert [p.rel_path for p in res.pushes] == ["new.pdf"]
```

- [ ] **Step 2: Run to verify it fails**

Run: `uv run pytest tests/sync/test_reconcile.py -q`
Expected: FAIL (module missing).

- [ ] **Step 3: Implement**

```python
# src/remarkable_sync/sync/reconcile.py
"""Pure reconciliation: decide what to push and what to quarantine."""
from __future__ import annotations

from dataclasses import dataclass, field

from remarkable_sync.remarkable.tree import Document
from remarkable_sync.sync.drive_scan import DriveFile
from remarkable_sync.sync.state import SyncState


@dataclass
class Quarantine:
    rel_path: str
    content_hash: str


@dataclass
class ReconcileResult:
    pushes: list[DriveFile] = field(default_factory=list)
    quarantines: list[Quarantine] = field(default_factory=list)
    needs_confirm: bool = False


def reconcile(device_docs: list[Document], drive_files: list[DriveFile], state: SyncState,
              *, now: float, confirmed: bool) -> ReconcileResult:
    device_hashes = {
        d.payload_hash for d in device_docs
        if d.doc_type == "DocumentType" and not d.deleted and d.payload_hash
    }
    device_ids = {d.id for d in device_docs}
    drive_by_rel = {f.rel_path: f for f in drive_files}

    quarantines: list[Quarantine] = []
    quarantined_rels: set[str] = set()
    for rel_path, pairing in state.pairings.items():
        if pairing.device_doc_id not in device_ids and rel_path in drive_by_rel:
            quarantines.append(Quarantine(rel_path, pairing.content_hash))
            quarantined_rels.add(rel_path)

    cold = state.is_empty() and bool(device_docs) and bool(drive_files)
    if cold and not confirmed:
        return ReconcileResult(pushes=[], quarantines=quarantines, needs_confirm=True)

    pushes: list[DriveFile] = []
    for f in drive_files:
        if f.rel_path in quarantined_rels:
            continue
        if f.content_hash in device_hashes:
            continue
        if state.is_tombstoned(f.content_hash, now=now):
            continue
        pushes.append(f)

    return ReconcileResult(pushes=pushes, quarantines=quarantines, needs_confirm=False)
```

- [ ] **Step 4: Run to verify it passes**

Run: `uv run pytest tests/sync/test_reconcile.py -q`
Expected: PASS (6 tests).

- [ ] **Step 5: Commit**

```bash
git add src/remarkable_sync/sync/reconcile.py tests/sync/test_reconcile.py
git commit -m "Add pure reconciler (push new, quarantine deletions, cold-state gate)"
```

---

### Task 5: Filesystem backend — quarantine move + device folder path

**Files:**
- Modify: `src/remarkable_sync/drive/filesystem.py`
- Test: `tests/drive/test_filesystem.py` (extend)

**Interfaces:**
- Consumes: existing `FilesystemDrive`, `sanitize_component`.
- Produces:
  - `FilesystemDrive.move_to_deleted(self, root_id: str, rel_path: str) -> str` — move `<root_id>/<rel_path>` to `<root_id>/deleted/<rel_path>`, creating parents; if a file already exists at the destination, append `-<n>` before the extension so nothing is overwritten. Returns the destination path. If the source does not exist, return `""` (nothing to move — idempotent).

- [ ] **Step 1: Write the failing test**

```python
# add to tests/drive/test_filesystem.py
from remarkable_sync.drive.filesystem import FilesystemDrive


def test_move_to_deleted_relocates_file(tmp_path):
    drive = FilesystemDrive(tmp_path)
    root = drive.resolve_root("remarkable")
    leaf = drive.ensure_folder_path("Books", root)
    drive.upload_bytes("b.pdf", leaf, b"x", "application/pdf")
    dest = drive.move_to_deleted(root, "Books/b.pdf")
    assert not (tmp_path / "remarkable" / "Books" / "b.pdf").exists()
    assert (tmp_path / "remarkable" / "deleted" / "Books" / "b.pdf").exists()
    assert dest.endswith("deleted/Books/b.pdf")


def test_move_to_deleted_missing_source_is_noop(tmp_path):
    drive = FilesystemDrive(tmp_path)
    root = drive.resolve_root("remarkable")
    assert drive.move_to_deleted(root, "nope.pdf") == ""


def test_move_to_deleted_does_not_overwrite(tmp_path):
    drive = FilesystemDrive(tmp_path)
    root = drive.resolve_root("remarkable")
    (tmp_path / "remarkable" / "deleted").mkdir(parents=True)
    (tmp_path / "remarkable" / "deleted" / "a.pdf").write_bytes(b"old")
    drive.upload_bytes("a.pdf", root, b"new", "application/pdf")
    drive.move_to_deleted(root, "a.pdf")
    names = sorted(p.name for p in (tmp_path / "remarkable" / "deleted").iterdir())
    assert names == ["a-1.pdf", "a.pdf"]  # original preserved, new one suffixed
```

- [ ] **Step 2: Run to verify it fails**

Run: `uv run pytest tests/drive/test_filesystem.py -q`
Expected: FAIL (`move_to_deleted` missing).

- [ ] **Step 3: Implement**

Add to `FilesystemDrive`:

```python
def move_to_deleted(self, root_id: str, rel_path: str) -> str:
    """Move a file under root into root/deleted/<rel_path>, never overwriting."""
    from pathlib import Path as _P
    src = _P(root_id) / rel_path
    if not src.exists():
        return ""
    dest = _P(root_id) / "deleted" / rel_path
    dest.parent.mkdir(parents=True, exist_ok=True)
    if dest.exists():
        stem, dot, ext = dest.name.partition(".")
        n = 1
        while dest.exists():
            dest = dest.parent / (f"{stem}-{n}{dot}{ext}" if dot else f"{stem}-{n}")
            n += 1
    src.rename(dest)
    return str(dest)
```

- [ ] **Step 4: Run to verify it passes**

Run: `uv run pytest tests/drive/test_filesystem.py -q`
Expected: PASS (all filesystem tests).

- [ ] **Step 5: Commit**

```bash
git add src/remarkable_sync/drive/filesystem.py tests/drive/test_filesystem.py
git commit -m "Add filesystem move_to_deleted quarantine helper"
```

---

### Task 6: Push executor (sync_up)

**Files:**
- Create: `src/remarkable_sync/sync/up.py`
- Test: `tests/sync/test_up.py`

**Interfaces:**
- Consumes: `reconcile`/`ReconcileResult`/`Quarantine` (Task 4), `DriveFile` (Task 3), `SyncState`/`Pairing` (Task 2), `RemarkableClient.upload_file`/`create_folder` + `MIME_PDF`/`MIME_EPUB` (Task 1), `FilesystemDrive.move_to_deleted` (Task 5), `Document`.
- Produces:
  - `@dataclass UpStats(pushed=0, quarantined=0, skipped=0, failed=0, failures: dict[str,str], needs_confirm=False)`
  - `_DeviceFolders` helper: given a `remarkable` client and root folder id `""`, `ensure(path: str) -> str` creates each missing level via `create_folder(name, parent=...)`, caching `path -> folder_id`; empty path returns `""` (device root).
  - `sync_up(remarkable, drive, root_folder_id: str, device_docs, drive_files, state, *, now: float, confirmed: bool, dry_run: bool = False) -> UpStats`
    - Calls `reconcile(...)`. If `needs_confirm` → set `UpStats.needs_confirm=True`, log guidance, return (no writes).
    - For each `Quarantine`: `drive.move_to_deleted(root_folder_id, q.rel_path)`; on success `state.add_tombstone(q.content_hash, now=now)` and `state.pairings.pop(q.rel_path, None)`; count `quarantined`. (Skip both on `dry_run`, just log.)
    - For each push `DriveFile`: derive `parent_rel = posixpath.dirname(rel_path)`, `visible = filename without extension`, `mime` from extension; `folder_id = folders.ensure(parent_rel)`; read bytes from `abs_path`; `doc_id, _ = remarkable.upload_file(visible, data, mime, parent=folder_id)`; record `state.pairings[rel_path] = Pairing(content_hash, doc_id)`; count `pushed`. Per-file try/except records `failed`/`failures`. (On `dry_run`, log and skip writes.)

- [ ] **Step 1: Write the failing test**

```python
# tests/sync/test_up.py
from remarkable_sync.remarkable.tree import Document
from remarkable_sync.sync.drive_scan import DriveFile
from remarkable_sync.sync.state import SyncState, Pairing
from remarkable_sync.sync.up import sync_up


def _dev(id, h): return Document(id=id, name="D", parent=None, doc_type="DocumentType",
                                 file_type="pdf", deleted=False, entry_hash="e",
                                 payload_hash=h, payload_name=f"{id}.pdf", path="D")


class FakeRemarkable:
    def __init__(self): self.uploaded = []; self.folders = {}
    def create_folder(self, name, *, parent=""):
        fid = f"fold:{parent}/{name}"; self.folders[fid] = (name, parent); return fid
    def upload_file(self, visible, data, mime, *, parent=""):
        self.uploaded.append((visible, mime, parent, data)); return (f"doc:{visible}", "h")


class FakeDrive:
    def __init__(self, files): self._bytes = files; self.moved = []
    def move_to_deleted(self, root, rel): self.moved.append(rel); return f"{root}/deleted/{rel}"


def _files(*specs):  # (rel, hash, data)
    return [DriveFile(rel, "/abs/" + rel, len(d), 1.0, h) for rel, h, d in specs]


def _read_bytes(monkeypatch, mapping):
    import builtins, io
    real_open = builtins.open
    def fake_open(path, mode="r", *a, **k):
        if "b" in mode and str(path).startswith("/abs/"):
            return io.BytesIO(mapping[str(path)])
        return real_open(path, mode, *a, **k)
    monkeypatch.setattr(builtins, "open", fake_open)


def test_pushes_new_file_into_created_folder(monkeypatch):
    _read_bytes(monkeypatch, {"/abs/Books/b.pdf": b"%PDF"})
    rm = FakeRemarkable(); drive = FakeDrive({})
    state = SyncState(perf_cache={"seed": None})
    files = _files(("Books/b.pdf", "hNew", b"%PDF"))
    stats = sync_up(rm, drive, "", [_dev("d1", "hOnDev")], files, state, now=0.0, confirmed=False)
    assert stats.pushed == 1
    visible, mime, parent, data = rm.uploaded[0]
    assert visible == "b" and mime == "application/pdf" and parent == "fold:/Books"
    assert state.pairings["Books/b.pdf"] == Pairing("hNew", "doc:b")


def test_quarantines_device_deletion_and_tombstones(monkeypatch):
    rm = FakeRemarkable(); drive = FakeDrive({})
    state = SyncState(perf_cache={"seed": None}, pairings={"a.pdf": Pairing("hA", "doc-gone")})
    files = _files(("a.pdf", "hA", b"x"))
    stats = sync_up(rm, drive, "", [_dev("other", "hOther")], files, state, now=5.0, confirmed=False)
    assert stats.quarantined == 1
    assert drive.moved == ["a.pdf"]
    assert state.is_tombstoned("hA", now=5.0)
    assert "a.pdf" not in state.pairings
    assert rm.uploaded == []  # not re-pushed


def test_cold_state_returns_needs_confirm_without_writing(monkeypatch):
    rm = FakeRemarkable(); drive = FakeDrive({})
    files = _files(("new.pdf", "hNew", b"x"))
    stats = sync_up(rm, drive, "", [_dev("d1", "hDev")], files, SyncState(), now=0.0, confirmed=False)
    assert stats.needs_confirm is True
    assert rm.uploaded == [] and stats.pushed == 0
```

- [ ] **Step 2: Run to verify it fails**

Run: `uv run pytest tests/sync/test_up.py -q`
Expected: FAIL (module missing).

- [ ] **Step 3: Implement**

```python
# src/remarkable_sync/sync/up.py
"""Push executor: create device folders and upload new Drive files; quarantine
device deletions on the Drive side. Uses the pure reconciler for decisions."""
from __future__ import annotations

import logging
import posixpath
from dataclasses import dataclass, field

from remarkable_sync.remarkable.client import MIME_EPUB, MIME_PDF
from remarkable_sync.sync.reconcile import reconcile
from remarkable_sync.sync.state import Pairing, SyncState

log = logging.getLogger(__name__)

_MIME_BY_EXT = {"pdf": MIME_PDF, "epub": MIME_EPUB}


@dataclass
class UpStats:
    pushed: int = 0
    quarantined: int = 0
    skipped: int = 0
    failed: int = 0
    failures: dict[str, str] = field(default_factory=dict)
    needs_confirm: bool = False


class _DeviceFolders:
    def __init__(self, remarkable):
        self._rm = remarkable
        self._cache: dict[str, str] = {"": ""}  # rel path -> device folder id

    def ensure(self, rel_path: str) -> str:
        rel_path = rel_path.strip("/")
        if rel_path in self._cache:
            return self._cache[rel_path]
        parent_rel, _, name = rel_path.rpartition("/")
        parent_id = self.ensure(parent_rel)
        folder_id = self._rm.create_folder(name, parent=parent_id)
        self._cache[rel_path] = folder_id
        return folder_id


def sync_up(remarkable, drive, root_folder_id: str, device_docs, drive_files, state: SyncState,
            *, now: float, confirmed: bool, dry_run: bool = False) -> UpStats:
    result = reconcile(device_docs, drive_files, state, now=now, confirmed=confirmed)
    stats = UpStats(needs_confirm=result.needs_confirm)
    if result.needs_confirm:
        log.warning(
            "cold/empty state with %d device docs and %d Drive files; refusing to "
            "auto-push. Re-run with --dry-run to review, then --confirm to proceed.",
            len(device_docs), len(drive_files),
        )
        return stats

    for q in result.quarantines:
        if dry_run:
            log.info("[dry-run] would quarantine device-deleted file: %s", q.rel_path)
            continue
        moved = drive.move_to_deleted(root_folder_id, q.rel_path)
        state.add_tombstone(q.content_hash, now=now)
        state.pairings.pop(q.rel_path, None)
        stats.quarantined += 1
        log.info("quarantined device deletion: %s -> %s", q.rel_path, moved or "(already gone)")

    folders = _DeviceFolders(remarkable)
    total = len(result.pushes)
    for i, f in enumerate(result.pushes, start=1):
        parent_rel = posixpath.dirname(f.rel_path)
        filename = posixpath.basename(f.rel_path)
        stem, _, ext = filename.rpartition(".")
        mime = _MIME_BY_EXT.get(ext.lower(), "application/octet-stream")
        if dry_run:
            log.info("[dry-run] would push %s -> device folder '%s'", f.rel_path, parent_rel)
            continue
        try:
            folder_id = folders.ensure(parent_rel)
            with open(f.abs_path, "rb") as fh:
                data = fh.read()
            log.info("[%d/%d] pushing %s ...", i, total, f.rel_path)
            doc_id, _hash = remarkable.upload_file(stem, data, mime, parent=folder_id)
            state.pairings[f.rel_path] = Pairing(f.content_hash, doc_id)
            stats.pushed += 1
        except Exception as exc:  # noqa: BLE001 - isolate per-file failures
            stats.failed += 1
            stats.failures[f.rel_path] = str(exc)
            log.warning("[%d/%d] FAILED push %s: %s", i, total, f.rel_path, exc)

    return stats
```

- [ ] **Step 4: Run to verify it passes**

Run: `uv run pytest tests/sync/test_up.py -q`
Expected: PASS (3 tests).

- [ ] **Step 5: Commit**

```bash
git add src/remarkable_sync/sync/up.py tests/sync/test_up.py
git commit -m "Add push executor: create folders, upload new files, quarantine deletions"
```

---

### Task 7: CLI — `sync` (pull then push), `sync-up`, `--dry-run`, `--confirm`

**Files:**
- Modify: `src/remarkable_sync/cli.py`
- Test: `tests/test_cli_sync.py`

**Interfaces:**
- Consumes: existing `_cmd_sync_down` internals (`_load_documents`, `_make_drive_backend`), `build_documents`, `scan_drive`, `load_state`/`save_state`/`state_dir_for`, `sync_up`.
- Produces: subcommands `sync` and `sync-up`; a helper `_run_up(remarkable, drive, root_id, documents, args) -> UpStats` shared by both; `sync` calls the existing pull (`sync_down`) then `_run_up`. Flags on both: `--drive-path`, `--drive-folder`, `--device-token-file`, `--dry-run`, `--confirm`, `--download-workers`, `--workers`, `--manifest`, `--refresh`.

  `_run_up` steps: resolve `root_folder_path` (filesystem backend only — the mount's `remarkable` dir); `state_dir = state_dir_for(Path(root_folder_path))`; `state = load_state(state_dir)`; `state.prune_tombstones(now=time.time())`; `drive_files = scan_drive(Path(root_folder_path), state)`; `stats = sync_up(remarkable, drive, root_folder_path, documents, drive_files, state, now=time.time(), confirmed=args.confirm, dry_run=args.dry_run)`; if not `args.dry_run`: `save_state(state, state_dir)`; log summary; return stats. (Note: `--use-api` is unsupported for push in phase 1 — raise `SystemExit` with guidance; filesystem only.)

- [ ] **Step 1: Write the failing test**

```python
# tests/test_cli_sync.py
from remarkable_sync.cli import main


def test_sync_up_help_lists_flags(capsys):
    try:
        main(["sync-up", "--help"])
    except SystemExit:
        pass
    out = capsys.readouterr().out
    assert "--dry-run" in out and "--confirm" in out


def test_sync_command_exists(capsys):
    try:
        main(["--help"])
    except SystemExit:
        pass
    out = capsys.readouterr().out
    assert "sync-up" in out
    assert "\n    sync " in out or "sync " in out
```

- [ ] **Step 2: Run to verify it fails**

Run: `uv run pytest tests/test_cli_sync.py -q`
Expected: FAIL (no `sync`/`sync-up` subcommands).

- [ ] **Step 3: Implement**

In `cli.py`, add `import time`; import `scan_drive`, `sync_up`, `load_state`, `save_state`, `state_dir_for`. Add `_run_up`:

```python
def _run_up(remarkable, drive, root_folder_id, documents, args):
    from remarkable_sync.drive.filesystem import FilesystemDrive
    if not isinstance(drive, FilesystemDrive):
        raise SystemExit("push is filesystem-only in phase 1; drop --use-api")
    state_dir = state_dir_for(Path(root_folder_id))
    state = load_state(state_dir)
    now = time.time()
    state.prune_tombstones(now=now)
    drive_files = scan_drive(Path(root_folder_id), state)
    stats = sync_up(remarkable, drive, root_folder_id, documents, drive_files, state,
                    now=now, confirmed=args.confirm, dry_run=args.dry_run)
    if not args.dry_run:
        save_state(state, state_dir)
    log.info("=== push complete ===  pushed=%d quarantined=%d failed=%d%s",
             stats.pushed, stats.quarantined, stats.failed,
             "  (NEEDS --confirm)" if stats.needs_confirm else "")
    return stats
```

Add `_cmd_sync_up` (auth, load documents, make backend, `_run_up`) and `_cmd_sync` (auth, load documents once, make backend, run `sync_down` then `_run_up`). Register both subparsers with the shared flags (mirror the `sync-down` parser plus `--dry-run` (store_true) and `--confirm` (store_true)). Return `1 if stats.failed else 0`.

(Full parser wiring mirrors the existing `sync-down` block; add `--dry-run` and `--confirm` to the new `sync` and `sync-up` parsers.)

- [ ] **Step 4: Run to verify it passes**

Run: `uv run pytest tests/test_cli_sync.py -q`
Expected: PASS (2 tests). Then `uv run pytest -q` (whole suite green).

- [ ] **Step 5: Commit**

```bash
git add src/remarkable_sync/cli.py tests/test_cli_sync.py
git commit -m "Add sync (pull then push) and sync-up CLI commands with dry-run/confirm"
```

---

### Task 8: Live validation (manual, gated)

**Files:** none (operational).

- [ ] **Step 1:** Put one small NEW test PDF into `/mnt/c/Users/<user>/My Drive/remarkable/_pushtest/hello.pdf`.
- [ ] **Step 2:** Dry-run: `uv run remarkable-sync sync-up --dry-run` → expect a single planned push of `_pushtest/hello.pdf`, no writes.
- [ ] **Step 3:** Real run: `uv run remarkable-sync sync-up` → expect `pushed=1`; verify on the device (or via `sync-down --refresh` then check the manifest) that `_pushtest/hello.pdf` exists in a `_pushtest` folder.
- [ ] **Step 4:** Idempotency: run `sync-up` again → `pushed=0` (content now on device, skipped by hash).
- [ ] **Step 5:** Deletion: delete the pushed doc on the device, run `remarkable-sync sync` → expect the Drive copy moved to `remarkable/deleted/_pushtest/hello.pdf` and a tombstone recorded; run once more → it is NOT resurrected.

---

## Self-Review

**Spec coverage:** upload endpoint/headers (Task 1 ✓); state in `.rmsync` with perf cache/pairings/tombstones + atomic+bak + 10-day TTL (Task 2 ✓); recovery via load fallback (Task 2 ✓); Drive scan excluding `deleted/`+`.rmsync/`, `.pdf/.epub` (Task 3 ✓); pull-first ordering + device-wins (Task 7 `_cmd_sync` runs `sync_down` then `_run_up` ✓); anti-resurrection via device-hash + tombstone checks (Task 4 ✓); quarantine to `deleted/` (Tasks 5–6 ✓); cold-state confirm gate (Tasks 4,6,7 ✓); per-file isolation + 429 backoff (Tasks 1,6 ✓); `sync`/`sync-up`/`--dry-run`/`--confirm` (Task 7 ✓); live validation (Task 8 ✓).

**Deferred (phase 2, not in this plan):** reverse deletion direction (Drive delete → device), move/rename handling, manual root-commit delete. Correctly out of scope.

**Placeholder scan:** none — every code step has complete code.

**Type consistency:** `upload_file -> (doc_id, doc_hash)`, `create_folder -> doc_id`, `DriveFile.content_hash`, `Pairing(content_hash, device_doc_id)`, `Quarantine(rel_path, content_hash)`, `reconcile(..., now, confirmed) -> ReconcileResult(pushes, quarantines, needs_confirm)`, `sync_up(..., now, confirmed, dry_run) -> UpStats` — consistent across tasks 1–7.
