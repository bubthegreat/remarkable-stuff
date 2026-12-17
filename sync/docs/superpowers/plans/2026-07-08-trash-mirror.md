# Trash Mirror Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Mirror reMarkable device trash (docs with `parent=="trash"` or `deleted`) into a `remarkable/trash/` folder in Drive, moving each trashed doc's copy out of its active location, pruning emptied active dirs, and never resurrecting trashed content back onto the device.

**Architecture:** Classification happens on `Document` (`is_trashed`). The down-sync (`sync_down`) gains a filesystem-only `mirror_trash` pass that moves each trashed doc's Drive copy into `trash/<path>` (located via `state.pairings`, content-hash fallback, or fresh download), then prunes empty active dirs. The up-sync side excludes trashed docs from the active device sets and excludes `trash/` from the push scan so nothing is pushed back. `deleted/` is retired in favor of `trash/`.

**Tech Stack:** Python 3, uv, pytest. Filesystem Drive backend (`FilesystemDrive`).

## Global Constraints

- Package manager: `uv` only. Run tests with `uv run pytest`.
- Trash mirroring and push are **filesystem-only** (gate on `isinstance(drive, FilesystemDrive)`); the API backend path must keep working for active down-sync (it simply does not mirror trash).
- Trashed = `Document.parent == "trash"` OR `Document.deleted is True`.
- Drive path components are sanitized via `remarkable_sync.drive.filesystem.sanitize_component`.
- Pairing content hashes are Drive-side `sha256(bytes)` (as produced by `scan_drive`), NOT the device `payload_hash`. Preserve an existing pairing's `content_hash` when moving a file.
- Do not commit anything outside the listed files per task. Do not push.

---

### Task 1: `Document.is_trashed` classification

**Files:**
- Modify: `src/remarkable_sync/remarkable/tree.py` (add property near `is_folder`, ~line 42)
- Test: `tests/remarkable/test_tree.py` (create if absent)

**Interfaces:**
- Produces: `Document.is_trashed -> bool` (property)

- [ ] **Step 1: Write the failing test**

```python
# tests/remarkable/test_tree.py
from remarkable_sync.remarkable.tree import Document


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
```

- [ ] **Step 2: Run test to verify it fails**

Run: `uv run pytest tests/remarkable/test_tree.py -v`
Expected: FAIL with `AttributeError: 'Document' object has no attribute 'is_trashed'`

- [ ] **Step 3: Write minimal implementation**

In `src/remarkable_sync/remarkable/tree.py`, add directly after the `is_folder` property:

```python
    @property
    def is_trashed(self) -> bool:
        """True if the device soft-deleted this doc (trash) or flagged it deleted."""
        return self.parent == "trash" or self.deleted
```

- [ ] **Step 4: Run test to verify it passes**

Run: `uv run pytest tests/remarkable/test_tree.py -v`
Expected: PASS (3 passed)

- [ ] **Step 5: Commit**

```bash
git add src/remarkable_sync/remarkable/tree.py tests/remarkable/test_tree.py
git commit -m "Add Document.is_trashed classification"
```

---

### Task 2: Reconcile excludes trashed docs (no resurrection)

**Files:**
- Modify: `src/remarkable_sync/sync/reconcile.py` (`_uploadable_device_docs` ~line 31; push loop ~line 76)
- Test: `tests/sync/test_reconcile.py`

**Interfaces:**
- Consumes: `Document.is_trashed` (Task 1)
- Produces: `reconcile(...)` no longer pushes a Drive file whose paired device doc is trashed, and trashed docs do not count as active content.

- [ ] **Step 1: Write the failing test**

Append to `tests/sync/test_reconcile.py` (reuse the module's existing `Document`/`DriveFile`/`SyncState` helpers; if the file builds docs inline, mirror that style):

```python
def test_trashed_device_doc_is_not_pushed_back(tmp_path):
    from remarkable_sync.remarkable.tree import Document
    from remarkable_sync.sync.drive_scan import DriveFile
    from remarkable_sync.sync.state import Pairing, SyncState
    from remarkable_sync.sync.reconcile import reconcile

    trashed = Document(id="d1", name="a", parent="trash", doc_type="DocumentType",
                       file_type="pdf", deleted=False, entry_hash="e",
                       payload_hash="pdev", payload_name="a.pdf", path="a")
    drive_file = DriveFile("a.pdf", str(tmp_path / "a.pdf"), 1, 1.0, "hDrive")
    state = SyncState(pairings={"a.pdf": Pairing("hDrive", "d1")})
    result = reconcile([trashed], [drive_file], state, now=0.0)
    # Its device doc is trashed -> must NOT be pushed up (would resurrect it).
    assert drive_file not in result.pushes
    assert result.pushes == []
```

- [ ] **Step 2: Run test to verify it fails**

Run: `uv run pytest tests/sync/test_reconcile.py::test_trashed_device_doc_is_not_pushed_back -v`
Expected: FAIL — the file is currently pushed (its hash isn't in the active device set), so `result.pushes` contains `drive_file`.

- [ ] **Step 3: Write minimal implementation**

In `src/remarkable_sync/sync/reconcile.py`:

Change `_uploadable_device_docs` to exclude trashed:

```python
def _uploadable_device_docs(device_docs: list[Document]) -> list[Document]:
    return [
        d for d in device_docs
        if d.doc_type == "DocumentType" and not d.is_trashed and d.payload_hash
    ]
```

In `reconcile`, add a trashed-id set after `device_ids` is computed:

```python
    trashed_ids = {d.id for d in device_docs if d.is_trashed}
```

In the push loop, after the `paired = state.pairings.get(f.rel_path)` line, add a guard so a Drive file paired to a trashed device doc is never pushed:

```python
        paired = state.pairings.get(f.rel_path)
        if paired is not None and paired.device_doc_id in trashed_ids:
            # Its device doc is in the trash; do not resurrect it on the device.
            continue
        if paired is not None and paired.content_hash == f.content_hash:
            continue
        pushes.append(f)
```

- [ ] **Step 4: Run tests to verify they pass**

Run: `uv run pytest tests/sync/test_reconcile.py -v`
Expected: PASS (existing tests + the new one)

- [ ] **Step 5: Commit**

```bash
git add src/remarkable_sync/sync/reconcile.py tests/sync/test_reconcile.py
git commit -m "Exclude trashed docs from reconcile to prevent resurrection"
```

---

### Task 3: Exclude `trash/` from push scan and watch snapshot

**Files:**
- Modify: `src/remarkable_sync/sync/drive_scan.py` (`EXCLUDED_TOP` ~line 11)
- Modify: `src/remarkable_sync/sync/watch.py` (`_EXCLUDED_TOP` ~line 16)
- Test: `tests/sync/test_drive_scan.py`, `tests/sync/test_watch.py`

**Interfaces:**
- Produces: files under a top-level `trash/` dir are excluded from `scan_drive` and `snapshot_drive`.

- [ ] **Step 1: Write the failing tests**

Append to `tests/sync/test_drive_scan.py`:

```python
def test_scan_excludes_trash_dir(tmp_path):
    from remarkable_sync.sync.drive_scan import scan_drive
    from remarkable_sync.sync.state import SyncState

    (tmp_path / "trash").mkdir()
    (tmp_path / "trash" / "gone.pdf").write_bytes(b"%PDF")
    (tmp_path / "keep.pdf").write_bytes(b"%PDF")
    rels = {f.rel_path for f in scan_drive(tmp_path, SyncState())}
    assert "keep.pdf" in rels
    assert "trash/gone.pdf" not in rels
```

Append to `tests/sync/test_watch.py`:

```python
def test_snapshot_excludes_trash_dir(tmp_path):
    from remarkable_sync.sync.watch import snapshot_drive

    (tmp_path / "trash").mkdir()
    (tmp_path / "trash" / "gone.pdf").write_bytes(b"%PDF")
    (tmp_path / "keep.pdf").write_bytes(b"%PDF")
    snap = snapshot_drive(tmp_path)
    assert "keep.pdf" in snap
    assert "trash/gone.pdf" not in snap
```

- [ ] **Step 2: Run tests to verify they fail**

Run: `uv run pytest tests/sync/test_drive_scan.py::test_scan_excludes_trash_dir tests/sync/test_watch.py::test_snapshot_excludes_trash_dir -v`
Expected: FAIL — `trash/gone.pdf` currently appears in both.

- [ ] **Step 3: Write minimal implementation**

In `src/remarkable_sync/sync/drive_scan.py`:

```python
EXCLUDED_TOP = {"deleted", "trash", STATE_DIRNAME}
```

In `src/remarkable_sync/sync/watch.py`:

```python
_EXCLUDED_TOP = {"deleted", "trash", STATE_DIRNAME}
```

- [ ] **Step 4: Run tests to verify they pass**

Run: `uv run pytest tests/sync/test_drive_scan.py tests/sync/test_watch.py -v`
Expected: PASS

- [ ] **Step 5: Commit**

```bash
git add src/remarkable_sync/sync/drive_scan.py src/remarkable_sync/sync/watch.py tests/sync/test_drive_scan.py tests/sync/test_watch.py
git commit -m "Exclude trash/ from push scan and watch snapshot"
```

---

### Task 4: FilesystemDrive move/write helpers + retire `deleted/`

**Files:**
- Modify: `src/remarkable_sync/drive/filesystem.py` (rename `move_to_deleted`, add helpers)
- Modify: `src/remarkable_sync/sync/up.py` (update the one `move_to_deleted` caller ~line 65)
- Test: `tests/remarkable/test_client_write.py` or `tests/sync/` — use `tests/test_filesystem_drive.py` (create)

**Interfaces:**
- Produces:
  - `FilesystemDrive.move_within(root_id: str, src_rel: str, dst_rel: str) -> str` — move `root/src_rel` to `root/dst_rel`, never overwriting; returns dest path or `""` if src missing.
  - `FilesystemDrive.move_to_trash(root_id: str, rel_path: str) -> str` — move `root/rel_path` to `root/trash/rel_path`.
  - `FilesystemDrive.exists_rel(root_id: str, rel: str) -> bool`
  - `FilesystemDrive.write_rel(root_id: str, rel: str, data: bytes) -> str`
  - `FilesystemDrive.prune_empty_dirs(root_id: str, rel_path: str) -> None`
- Consumes (up.py): renames `drive.move_to_deleted(...)` → `drive.move_to_trash(...)`.

- [ ] **Step 1: Write the failing tests**

Create `tests/test_filesystem_drive.py`:

```python
from remarkable_sync.drive.filesystem import FilesystemDrive


def test_move_to_trash_moves_under_trash(tmp_path):
    d = FilesystemDrive(tmp_path)
    root = str(tmp_path)
    (tmp_path / "Books").mkdir()
    (tmp_path / "Books" / "a.pdf").write_bytes(b"x")
    dest = d.move_to_trash(root, "Books/a.pdf")
    assert dest.endswith("trash/Books/a.pdf") or dest.endswith("trash\\Books\\a.pdf")
    assert (tmp_path / "trash" / "Books" / "a.pdf").exists()
    assert not (tmp_path / "Books" / "a.pdf").exists()


def test_move_within_no_overwrite(tmp_path):
    d = FilesystemDrive(tmp_path)
    root = str(tmp_path)
    (tmp_path / "a.pdf").write_bytes(b"src")
    (tmp_path / "trash").mkdir()
    (tmp_path / "trash" / "a.pdf").write_bytes(b"existing")
    dest = d.move_within(root, "a.pdf", "trash/a.pdf")
    assert (tmp_path / "trash" / "a-1.pdf").exists()  # disambiguated, not overwritten
    assert (tmp_path / "trash" / "a.pdf").read_bytes() == b"existing"


def test_move_within_missing_src_is_noop(tmp_path):
    d = FilesystemDrive(tmp_path)
    assert d.move_within(str(tmp_path), "nope.pdf", "trash/nope.pdf") == ""


def test_prune_empty_dirs_removes_emptied_parents(tmp_path):
    d = FilesystemDrive(tmp_path)
    root = str(tmp_path)
    (tmp_path / "A" / "B").mkdir(parents=True)
    # A/B is empty after a notional move of A/B/x.pdf
    d.prune_empty_dirs(root, "A/B/x.pdf")
    assert not (tmp_path / "A").exists()
    assert tmp_path.exists()  # root untouched


def test_prune_stops_at_nonempty(tmp_path):
    d = FilesystemDrive(tmp_path)
    root = str(tmp_path)
    (tmp_path / "A" / "B").mkdir(parents=True)
    (tmp_path / "A" / "keep.pdf").write_bytes(b"k")
    d.prune_empty_dirs(root, "A/B/x.pdf")
    assert not (tmp_path / "A" / "B").exists()  # B was empty
    assert (tmp_path / "A").exists()            # A kept (has keep.pdf)
```

- [ ] **Step 2: Run tests to verify they fail**

Run: `uv run pytest tests/test_filesystem_drive.py -v`
Expected: FAIL with `AttributeError: 'FilesystemDrive' object has no attribute 'move_to_trash'`

- [ ] **Step 3: Write minimal implementation**

In `src/remarkable_sync/drive/filesystem.py`, add `import posixpath` at the top with the other imports, then **replace** `move_to_deleted` with these methods:

```python
    def move_within(self, root_id: str, src_rel: str, dst_rel: str) -> str:
        """Move root/src_rel to root/dst_rel, never overwriting.

        Returns the destination path, or "" if the source did not exist (no-op).
        """
        src = Path(root_id) / src_rel
        if not src.exists():
            return ""
        dest = Path(root_id) / dst_rel
        dest.parent.mkdir(parents=True, exist_ok=True)
        if dest.exists():
            stem, dot, ext = dest.name.partition(".")
            n = 1
            while dest.exists():
                dest = dest.parent / (f"{stem}-{n}{dot}{ext}" if dot else f"{stem}-{n}")
                n += 1
        src.rename(dest)
        return str(dest)

    def move_to_trash(self, root_id: str, rel_path: str) -> str:
        """Move a file under root into root/trash/<rel_path>, never overwriting."""
        return self.move_within(root_id, rel_path, posixpath.join("trash", rel_path))

    def exists_rel(self, root_id: str, rel: str) -> bool:
        """True if root/rel exists."""
        return (Path(root_id) / rel).exists()

    def write_rel(self, root_id: str, rel: str, data: bytes) -> str:
        """Write bytes to root/rel, creating parent dirs. Returns the path."""
        dest = Path(root_id) / rel
        dest.parent.mkdir(parents=True, exist_ok=True)
        dest.write_bytes(data)
        return str(dest)

    def prune_empty_dirs(self, root_id: str, rel_path: str) -> None:
        """Remove parent dirs of rel_path that are now empty, up to (not incl) root."""
        root = Path(root_id)
        d = (root / rel_path).parent
        while d != root and root in d.parents:
            try:
                d.rmdir()  # raises OSError if the dir is not empty
            except OSError:
                break
            d = d.parent
```

In `src/remarkable_sync/sync/up.py`, update the quarantine caller (the line `moved = drive.move_to_deleted(root_folder_id, q.rel_path)`):

```python
        moved = drive.move_to_trash(root_folder_id, q.rel_path)
```

- [ ] **Step 4: Run tests to verify they pass**

Run: `uv run pytest tests/test_filesystem_drive.py tests/sync/test_up.py -v`
Expected: PASS (new filesystem tests; existing up tests still pass — note `test_up.py`'s `FakeDrive` uses `move_to_deleted`; update that fake in Step 4a below).

- [ ] **Step 4a: Update the up-test fake and its assertion**

In `tests/sync/test_up.py`, rename the fake's method and the moved-path in `FakeDrive` and the quarantine test:

```python
class FakeDrive:
    def __init__(self):
        self.moved = []

    def move_to_trash(self, root, rel):
        self.moved.append(rel)
        return f"{root}/trash/{rel}"
```

The existing `test_quarantines_device_deletion_and_tombstones` assertions on `drive.moved == ["a.pdf"]` stay valid. Run:

Run: `uv run pytest tests/sync/test_up.py -v`
Expected: PASS

- [ ] **Step 5: Commit**

```bash
git add src/remarkable_sync/drive/filesystem.py src/remarkable_sync/sync/up.py tests/test_filesystem_drive.py tests/sync/test_up.py
git commit -m "Retire deleted/ for trash/; add move/prune filesystem helpers"
```

---

### Task 5: `mirror_trash` down-sync pass

**Files:**
- Modify: `src/remarkable_sync/sync/down.py` (add `mirror_trash` + helpers; wire into `sync_down`; add `SyncStats` fields)
- Test: `tests/sync/test_down.py`

**Interfaces:**
- Consumes: `Document.is_trashed` (Task 1); `FilesystemDrive.move_within/move_to_trash/exists_rel/write_rel/prune_empty_dirs` (Task 4); `scan_drive` (Task 3); `target_location`; `sanitize_component`.
- Produces:
  - `SyncStats.trashed_moved: int`, `SyncStats.trashed_downloaded: int`, `SyncStats.trashed_skipped: int`
  - `mirror_trash(remarkable, drive, root_folder_id: str, trashed_docs: list[Document], state: SyncState, stats: SyncStats) -> None` — filesystem-only; routes each trashed doc's Drive copy into `trash/<path>`.
  - `sync_down` classifies trashed docs and invokes `mirror_trash`.

- [ ] **Step 1: Write the failing tests**

Append to `tests/sync/test_down.py` (reuse existing fakes if present; otherwise define these):

```python
def _pdf_doc(id, name, parent, path, payload_hash="pdev"):
    from remarkable_sync.remarkable.tree import Document
    return Document(id=id, name=name, parent=parent, doc_type="DocumentType",
                    file_type="pdf", deleted=False, entry_hash="e",
                    payload_hash=payload_hash, payload_name=f"{id}.pdf", path=path)


class _RM:
    def __init__(self, blob=b"%PDF-dl"):
        self.blob = blob
        self.downloads = []

    def download_original(self, doc):
        self.downloads.append(doc.id)
        return self.blob


def test_mirror_trash_moves_active_copy_via_pairing(tmp_path):
    import hashlib
    from remarkable_sync.drive.filesystem import FilesystemDrive
    from remarkable_sync.sync.down import SyncStats, mirror_trash
    from remarkable_sync.sync.state import Pairing, SyncState

    root = str(tmp_path)
    drive = FilesystemDrive(tmp_path)
    # An active copy already mirrored at Work/OPM/a.pdf
    (tmp_path / "Work" / "OPM").mkdir(parents=True)
    (tmp_path / "Work" / "OPM" / "a.pdf").write_bytes(b"%PDF-a")
    drive_hash = hashlib.sha256(b"%PDF-a").hexdigest()
    # Doc now trashed: parent=="trash" truncates its path to "OPM/a"
    doc = _pdf_doc("d1", "a", "trash", "OPM/a")
    state = SyncState(pairings={"Work/OPM/a.pdf": Pairing(drive_hash, "d1")})
    stats = SyncStats()
    mirror_trash(_RM(), drive, root, [doc], state, stats)

    assert (tmp_path / "trash" / "OPM" / "a.pdf").exists()
    assert not (tmp_path / "Work" / "OPM" / "a.pdf").exists()
    assert not (tmp_path / "Work").exists()  # emptied active dirs pruned
    assert "Work/OPM/a.pdf" not in state.pairings
    assert "trash/OPM/a.pdf" in state.pairings
    assert state.pairings["trash/OPM/a.pdf"].content_hash == drive_hash
    assert stats.trashed_moved == 1


def test_mirror_trash_downloads_when_no_active_copy(tmp_path):
    from remarkable_sync.drive.filesystem import FilesystemDrive
    from remarkable_sync.sync.down import SyncStats, mirror_trash
    from remarkable_sync.sync.state import SyncState

    root = str(tmp_path)
    drive = FilesystemDrive(tmp_path)
    doc = _pdf_doc("d2", "b", "trash", "b")
    state = SyncState()
    stats = SyncStats()
    rm = _RM(b"%PDF-b")
    mirror_trash(rm, drive, root, [doc], state, stats)

    assert (tmp_path / "trash" / "b.pdf").read_bytes() == b"%PDF-b"
    assert rm.downloads == ["d2"]
    assert "trash/b.pdf" in state.pairings
    assert stats.trashed_downloaded == 1


def test_mirror_trash_skips_when_already_in_trash(tmp_path):
    from remarkable_sync.drive.filesystem import FilesystemDrive
    from remarkable_sync.sync.down import SyncStats, mirror_trash
    from remarkable_sync.sync.state import SyncState

    root = str(tmp_path)
    drive = FilesystemDrive(tmp_path)
    (tmp_path / "trash").mkdir()
    (tmp_path / "trash" / "c.pdf").write_bytes(b"%PDF-c")
    doc = _pdf_doc("d3", "c", "trash", "c")
    stats = SyncStats()
    rm = _RM()
    mirror_trash(rm, drive, root, [doc], SyncState(), stats)

    assert rm.downloads == []            # not re-downloaded
    assert stats.trashed_skipped == 1
```

- [ ] **Step 2: Run tests to verify they fail**

Run: `uv run pytest tests/sync/test_down.py -k mirror_trash -v`
Expected: FAIL with `ImportError: cannot import name 'mirror_trash'`

- [ ] **Step 3: Write minimal implementation**

In `src/remarkable_sync/sync/down.py`:

Add these fields to `SyncStats`:

```python
    trashed_moved: int = 0
    trashed_downloaded: int = 0
    trashed_skipped: int = 0
```

Add imports near the top (with existing imports):

```python
import posixpath

from remarkable_sync.drive.filesystem import FilesystemDrive, sanitize_component
from remarkable_sync.sync.drive_scan import scan_drive
```

Add the helper functions and `mirror_trash` (place after `sync_down`):

```python
def _trash_rel(doc) -> str:
    """Sanitized destination rel path under trash/ for a trashed doc."""
    parent_path, filename = target_location(doc)
    parts = ["trash"]
    parts += [sanitize_component(p) for p in parent_path.split("/") if p]
    parts.append(sanitize_component(filename))
    return "/".join(parts)


def _active_hash_map(root_folder_id: str, state: SyncState) -> dict[str, str]:
    """content_hash -> rel_path for active (non-trash) Drive files."""
    from pathlib import Path as _Path
    return {f.content_hash: f.rel_path for f in scan_drive(_Path(root_folder_id), state)}


def mirror_trash(remarkable, drive, root_folder_id: str, trashed_docs, state: SyncState,
                 stats: SyncStats) -> None:
    """Move each trashed doc's Drive copy into trash/<path> (filesystem-only).

    Locates the current active copy via the doc's pairing, then a content-hash
    scan fallback, else downloads a fresh copy into trash/. Prunes emptied
    active dirs after a move.
    """
    if not isinstance(drive, FilesystemDrive):
        return  # trash mirroring is filesystem-only (parity with push)
    docid_to_rel = {p.device_doc_id: rel for rel, p in state.pairings.items()}
    hash_map: dict[str, str] | None = None

    for doc in trashed_docs:
        if doc.is_folder or not doc.has_original:
            continue
        trash_rel = _trash_rel(doc)
        if drive.exists_rel(root_folder_id, trash_rel):
            stats.trashed_skipped += 1
            continue

        # 1) locate via pairing
        active_rel = docid_to_rel.get(doc.id)
        if not (active_rel and not active_rel.startswith("trash/")
                and drive.exists_rel(root_folder_id, active_rel)):
            # 2) fallback: content-hash scan of active Drive
            if hash_map is None:
                hash_map = _active_hash_map(root_folder_id, state)
            active_rel = hash_map.get(doc.payload_hash)
            if not (active_rel and drive.exists_rel(root_folder_id, active_rel)):
                active_rel = None

        if active_rel:
            old = state.pairings.get(active_rel)
            content_hash = old.content_hash if old else doc.payload_hash
            drive.move_within(root_folder_id, active_rel, trash_rel)
            drive.prune_empty_dirs(root_folder_id, active_rel)
            state.pairings.pop(active_rel, None)
            state.pairings[trash_rel] = Pairing(content_hash, doc.id)
            stats.trashed_moved += 1
            log.info("trashed (moved): %s -> %s", active_rel, trash_rel)
            continue

        # 3) no active copy anywhere -> download into trash/
        data = remarkable.download_original(doc)
        drive.write_rel(root_folder_id, trash_rel, data)
        state.pairings[trash_rel] = Pairing(hashlib.sha256(data).hexdigest(), doc.id)
        stats.trashed_downloaded += 1
        log.info("trashed (downloaded): %s", trash_rel)
```

Wire classification into `sync_down`. In the classification loop, add a trashed branch **before** the `doc.deleted` check and collect trashed docs:

```python
    uploadable: list[Document] = []
    notebooks: list[Document] = []
    trashed: list[Document] = []
    for doc in documents:
        if doc.is_folder:
            stats.skipped_folders += 1
        elif doc.is_trashed:
            trashed.append(doc)
        elif not doc.has_original:
            if render_annotations and doc.file_type == "notebook":
                notebooks.append(doc)
            else:
                stats.skipped_no_original += 1
                log.info("skip (notebook, no original): %s", doc.path)
        else:
            uploadable.append(doc)
```

At the end of `sync_down`, just before `return stats`, add:

```python
    mirror_trash(remarkable, drive, root_folder_id, trashed, state, stats)
```

- [ ] **Step 4: Run tests to verify they pass**

Run: `uv run pytest tests/sync/test_down.py -v`
Expected: PASS (new mirror_trash tests + existing down tests)

- [ ] **Step 5: Commit**

```bash
git add src/remarkable_sync/sync/down.py tests/sync/test_down.py
git commit -m "Mirror device trash into Drive trash/ on down-sync"
```

---

### Task 6: Surface trash stats in `_run_down` logging

**Files:**
- Modify: `src/remarkable_sync/cli.py` (`_run_down` logging block ~line 110-118)
- Test: none (logging only; covered by manual verify)

**Interfaces:**
- Consumes: `SyncStats.trashed_moved/trashed_downloaded/trashed_skipped` (Task 5)

- [ ] **Step 1: Add the log lines**

In `src/remarkable_sync/cli.py`, in `_run_down`, after the `log.info("skipped (notebooks): %d", stats.skipped_no_original)` line, add:

```python
    log.info("trashed (moved):     %d", stats.trashed_moved)
    log.info("trashed (downloaded):%d", stats.trashed_downloaded)
    log.info("trashed (skipped):   %d", stats.trashed_skipped)
```

- [ ] **Step 2: Verify the module imports and the full suite passes**

Run: `uv run pytest -q`
Expected: PASS (all tests)

- [ ] **Step 3: Commit**

```bash
git add src/remarkable_sync/cli.py
git commit -m "Log trash-mirror counts in pull summary"
```

---

### Task 7: Full-suite regression + TODO update

**Files:**
- Modify: `docs/TODO.md` (mark item 0 done / move to a "Done" note)
- Test: full suite

- [ ] **Step 1: Run the full suite**

Run: `uv run pytest -q`
Expected: PASS (all green, no regressions)

- [ ] **Step 2: Update TODO**

In `docs/TODO.md`, replace the body of "### 0. Trash / deletion not mirrored" with a one-line note that device→Drive trash mirroring is implemented (spec `docs/superpowers/specs/2026-07-08-trash-mirror-design.md`), and that the reverse direction (Drive delete → device trash) remains Phase 2.

- [ ] **Step 3: Commit**

```bash
git add docs/TODO.md
git commit -m "TODO: device->Drive trash mirroring implemented"
```
