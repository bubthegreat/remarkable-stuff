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
    assert "sync " in out


def _drive_with_state(tmp_path, rel, content, tombstones):
    """Build a fake Drive mount with one file and a saved state."""
    from remarkable_sync.sync.state import SyncState, save_state, state_dir_for

    root = tmp_path / "remarkable"
    f = root / rel
    f.parent.mkdir(parents=True, exist_ok=True)
    f.write_bytes(content)
    save_state(SyncState(tombstones=tombstones), state_dir_for(root))
    return root


def test_unblock_clears_tombstone_for_file(tmp_path):
    import hashlib

    from remarkable_sync.sync.state import load_state, state_dir_for

    content = b"%PDF-week3"
    h = hashlib.sha256(content).hexdigest()
    root = _drive_with_state(tmp_path, "Week3/checklist.pdf", content,
                             {h: 123.0, "unrelated": 123.0})
    rc = main(["unblock", "Week3/checklist.pdf", "--drive-path", str(tmp_path)])
    assert rc == 0
    state = load_state(state_dir_for(root))
    assert h not in state.tombstones
    assert "unrelated" in state.tombstones


def test_unblock_clears_tombstones_under_folder(tmp_path):
    import hashlib

    from remarkable_sync.sync.state import load_state, state_dir_for

    c1, c2 = b"%PDF-a", b"%PDF-b"
    h1, h2 = (hashlib.sha256(c).hexdigest() for c in (c1, c2))
    root = _drive_with_state(tmp_path, "Week3/a.pdf", c1, {h1: 1.0, h2: 1.0})
    (root / "Week3" / "b.pdf").write_bytes(c2)
    rc = main(["unblock", "Week3", "--drive-path", str(tmp_path)])
    assert rc == 0
    state = load_state(state_dir_for(root))
    assert h1 not in state.tombstones and h2 not in state.tombstones


def test_unblock_missing_path_fails(tmp_path):
    _drive_with_state(tmp_path, "a.pdf", b"x", {})
    rc = main(["unblock", "nope.pdf", "--drive-path", str(tmp_path)])
    assert rc == 1


def _fake_sync_run(tmp_path, monkeypatch, dry_run):
    """One `sync` with a pull that records a fetch and a push that records a pairing."""
    import argparse

    from remarkable_sync import cli
    from remarkable_sync.sync.state import Pairing, SyncState, load_state, save_state, state_dir_for
    from remarkable_sync.sync.up import UpStats

    root = tmp_path / "remarkable"
    root.mkdir()
    save_state(SyncState(), state_dir_for(root))

    def pull(remarkable, drive, root_id, documents, args, state):
        state.fetched["doc-a"] = "hash-a"
        return 0

    def push(remarkable, drive, root_id, documents, drive_files, state, **kw):
        state.pairings["Made Up/plan.pdf"] = Pairing("c", "doc-b")
        state.tombstones["gone"] = 1.0
        return UpStats()

    monkeypatch.setattr(cli, "_load_documents", lambda *a: [])
    monkeypatch.setattr(cli, "_run_down", pull)
    monkeypatch.setattr(cli, "sync_up", push)
    args = argparse.Namespace(manifest=str(tmp_path / "m.json"), limit=0, workers=1,
                              dry_run=dry_run, confirm=False)
    cli._sync_once(None, cli.FilesystemDrive(root), str(root), args)
    return load_state(state_dir_for(root))


def test_dry_run_sync_keeps_what_the_pull_did(tmp_path, monkeypatch):
    state = _fake_sync_run(tmp_path, monkeypatch, dry_run=True)
    assert state.fetched == {"doc-a": "hash-a"}
    assert state.pairings == {} and "gone" not in state.tombstones


def test_sync_keeps_pull_and_push(tmp_path, monkeypatch):
    state = _fake_sync_run(tmp_path, monkeypatch, dry_run=False)
    assert state.fetched == {"doc-a": "hash-a"}
    assert "Made Up/plan.pdf" in state.pairings
