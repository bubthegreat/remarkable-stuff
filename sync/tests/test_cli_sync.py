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
