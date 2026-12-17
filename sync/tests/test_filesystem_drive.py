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
