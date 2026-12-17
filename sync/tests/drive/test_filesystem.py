"""Tests for the filesystem Drive backend (writes into a mounted Drive folder)."""

from remarkable_sync.drive.filesystem import FilesystemDrive, sanitize_component


def test_sanitize_replaces_windows_illegal_chars():
    assert sanitize_component('Chapter 1: The "Big" <Start>?') == "Chapter 1_ The _Big_ _Start__"


def test_sanitize_strips_trailing_dots_and_spaces():
    # Windows forbids names ending in space or dot
    assert sanitize_component("name. ") == "name"


def test_resolve_root_creates_target_folder(tmp_path):
    drive = FilesystemDrive(tmp_path)
    root = drive.resolve_root("remarkable")
    assert (tmp_path / "remarkable").is_dir()
    assert root == str(tmp_path / "remarkable")


def test_ensure_folder_path_creates_nested_dirs(tmp_path):
    drive = FilesystemDrive(tmp_path)
    root = drive.resolve_root("remarkable")
    leaf = drive.ensure_folder_path("Books/Sci-Fi", root)
    assert (tmp_path / "remarkable" / "Books" / "Sci-Fi").is_dir()
    assert leaf == str(tmp_path / "remarkable" / "Books" / "Sci-Fi")


def test_ensure_folder_path_sanitizes_parts(tmp_path):
    drive = FilesystemDrive(tmp_path)
    root = drive.resolve_root("remarkable")
    leaf = drive.ensure_folder_path("School: Year 1/Week 2", root)
    assert (tmp_path / "remarkable" / "School_ Year 1" / "Week 2").is_dir()


def test_upload_bytes_writes_file(tmp_path):
    drive = FilesystemDrive(tmp_path)
    root = drive.resolve_root("remarkable")
    path, uploaded = drive.upload_bytes("doc.pdf", root, b"%PDF-data", "application/pdf")
    assert uploaded is True
    assert (tmp_path / "remarkable" / "doc.pdf").read_bytes() == b"%PDF-data"


def test_upload_bytes_skips_existing(tmp_path):
    drive = FilesystemDrive(tmp_path)
    root = drive.resolve_root("remarkable")
    drive.upload_bytes("doc.pdf", root, b"first", "application/pdf")
    path, uploaded = drive.upload_bytes("doc.pdf", root, b"second", "application/pdf")
    assert uploaded is False
    assert (tmp_path / "remarkable" / "doc.pdf").read_bytes() == b"first"  # not overwritten


def test_upload_bytes_sanitizes_filename(tmp_path):
    drive = FilesystemDrive(tmp_path)
    root = drive.resolve_root("remarkable")
    path, uploaded = drive.upload_bytes('A: B?.pdf', root, b"x", "application/pdf")
    assert (tmp_path / "remarkable" / "A_ B_.pdf").exists()


def test_exists_reflects_written_files(tmp_path):
    drive = FilesystemDrive(tmp_path)
    root = drive.resolve_root("remarkable")
    assert drive.exists("doc.pdf", root) is False
    drive.upload_bytes("doc.pdf", root, b"x", "application/pdf")
    assert drive.exists("doc.pdf", root) is True


def test_exists_applies_same_sanitization(tmp_path):
    drive = FilesystemDrive(tmp_path)
    root = drive.resolve_root("remarkable")
    drive.upload_bytes('A: B?.pdf', root, b"x", "application/pdf")
    assert drive.exists('A: B?.pdf', root) is True  # sanitized name matches


def test_move_to_trash_relocates_file(tmp_path):
    drive = FilesystemDrive(tmp_path)
    root = drive.resolve_root("remarkable")
    leaf = drive.ensure_folder_path("Books", root)
    drive.upload_bytes("b.pdf", leaf, b"x", "application/pdf")
    dest = drive.move_to_trash(root, "Books/b.pdf")
    assert not (tmp_path / "remarkable" / "Books" / "b.pdf").exists()
    assert (tmp_path / "remarkable" / "trash" / "Books" / "b.pdf").exists()
    assert dest.endswith("trash/Books/b.pdf")


def test_move_to_trash_missing_source_is_noop(tmp_path):
    drive = FilesystemDrive(tmp_path)
    root = drive.resolve_root("remarkable")
    assert drive.move_to_trash(root, "nope.pdf") == ""


def test_move_to_trash_does_not_overwrite(tmp_path):
    drive = FilesystemDrive(tmp_path)
    root = drive.resolve_root("remarkable")
    (tmp_path / "remarkable" / "trash").mkdir(parents=True)
    (tmp_path / "remarkable" / "trash" / "a.pdf").write_bytes(b"old")
    drive.upload_bytes("a.pdf", root, b"new", "application/pdf")
    drive.move_to_trash(root, "a.pdf")
    names = sorted(p.name for p in (tmp_path / "remarkable" / "trash").iterdir())
    assert names == ["a-1.pdf", "a.pdf"]  # original preserved, new one suffixed
