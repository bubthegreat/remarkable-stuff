from remarkable_sync.sync.watch import (
    PollState,
    detect_changes,
    snapshot_drive,
    unsettled_rels,
)


def _write(p, data=b"x"):
    p.parent.mkdir(parents=True, exist_ok=True)
    p.write_bytes(data)


def test_snapshot_includes_eligible_skips_excluded(tmp_path):
    root = tmp_path / "remarkable"
    _write(root / "a.pdf")
    _write(root / "Notes" / "b.md")
    _write(root / "img.png")
    _write(root / "skip.txt")               # wrong ext
    _write(root / "deleted" / "old.pdf")     # excluded
    _write(root / ".rmsync" / "state.json")  # excluded
    snap = snapshot_drive(root)
    assert set(snap) == {"a.pdf", "Notes/b.md", "img.png"}


def test_detect_changes_device_root_hash():
    prev = PollState(root_hash="h1", snapshot={"a.pdf": 1.0})
    assert detect_changes("h2", {"a.pdf": 1.0}, prev) is True
    assert detect_changes("h1", {"a.pdf": 1.0}, prev) is False


def test_detect_changes_drive_snapshot():
    prev = PollState(root_hash="h1", snapshot={"a.pdf": 1.0})
    assert detect_changes("h1", {"a.pdf": 2.0}, prev) is True   # mtime changed
    assert detect_changes("h1", {"a.pdf": 1.0, "new.pdf": 3.0}, prev) is True  # added
    assert detect_changes("h1", {}, prev) is True               # removed
    assert detect_changes("h1", {"a.pdf": 1.0}, prev) is False  # unchanged


def test_first_tick_always_syncs():
    # empty PollState (root_hash=None) differs from any real hash -> sync
    assert detect_changes("h1", {}, PollState()) is True


def test_unsettled_rels_flags_recently_written_file():
    # Pushing a file an external generator is still writing can upload a partial
    # payload, so a just-touched file waits for the next tick.
    assert unsettled_rels({"a.pdf": 995.0}, now=1000.0, settle=10.0) == ["a.pdf"]


def test_unsettled_rels_ignores_old_file():
    assert unsettled_rels({"a.pdf": 900.0}, now=1000.0, settle=10.0) == []


def test_unsettled_rels_reports_only_the_recent_ones():
    snap = {"old.pdf": 500.0, "fresh.pdf": 999.0, "older.pdf": 100.0}
    assert unsettled_rels(snap, now=1000.0, settle=10.0) == ["fresh.pdf"]


def test_unsettled_rels_treats_far_future_mtime_as_settled():
    # Drive mtimes come from the Windows side of the mount; a clock-skewed future
    # timestamp must not wedge the watcher into deferring forever.
    assert unsettled_rels({"a.pdf": 99999.0}, now=1000.0, settle=10.0) == []


def test_unsettled_rels_zero_settle_disables_the_check():
    assert unsettled_rels({"a.pdf": 1000.0}, now=1000.0, settle=0.0) == []


def test_unsettled_rels_empty_snapshot():
    assert unsettled_rels({}, now=1000.0, settle=10.0) == []


def test_snapshot_excludes_trash_dir(tmp_path):
    from remarkable_sync.sync.watch import snapshot_drive

    (tmp_path / "trash").mkdir()
    (tmp_path / "trash" / "gone.pdf").write_bytes(b"%PDF")
    (tmp_path / "keep.pdf").write_bytes(b"%PDF")
    snap = snapshot_drive(tmp_path)
    assert "keep.pdf" in snap
    assert "trash/gone.pdf" not in snap
