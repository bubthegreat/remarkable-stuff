from remarkable_sync.remarkable.tree import Document
from remarkable_sync.sync.drive_scan import DriveFile
from remarkable_sync.sync.state import Pairing, SyncState
from remarkable_sync.sync.up import sync_up


def _dev(id, h, name="D", path="D"):
    return Document(id=id, name=name, parent=None, doc_type="DocumentType",
                    file_type="pdf", deleted=False, entry_hash="e",
                    payload_hash=h, payload_name=f"{id}.pdf", path=path)


def _folder(id, name, path, parent=None, deleted=False):
    return Document(id=id, name=name, parent=parent, doc_type="CollectionType",
                    file_type=None, deleted=deleted, entry_hash="e",
                    payload_hash=None, payload_name=None, path=path)


class FakeRemarkable:
    def __init__(self):
        self.uploaded = []
        self.folders = {}
        self.trashed = []

    def create_folder(self, name, *, parent=""):
        fid = f"fold:{parent}/{name}"
        self.folders[fid] = (name, parent)
        return fid

    def upload_file(self, visible, data, mime, *, parent=""):
        self.uploaded.append((visible, mime, parent, data))
        return (f"doc:{visible}", "h")

    def trash_document(self, doc_id):
        self.trashed.append(doc_id)
        return True


class FakeDrive:
    def __init__(self):
        self.moved = []

    def move_to_trash(self, root, rel):
        self.moved.append(rel)
        return f"{root}/trash/{rel}"


def _real_pdf(tmp_path, rel, content=b"%PDF-content\n%%EOF\n"):
    """Write a real file under tmp_path and return a DriveFile pointing at it."""
    p = tmp_path / rel
    p.parent.mkdir(parents=True, exist_ok=True)
    p.write_bytes(content)
    st = p.stat()
    return DriveFile(rel, str(p), st.st_size, st.st_mtime, f"hash-{rel}", f"fp-{rel}")


def test_pushes_new_file_into_created_folder(tmp_path):
    rm = FakeRemarkable()
    drive = FakeDrive()
    state = SyncState(perf_cache={"seed": None})
    files = [_real_pdf(tmp_path, "Books/b.pdf")]
    stats = sync_up(rm, drive, "", [_dev("d1", "hOnDev")], files, state,
                    now=0.0, cold=False, confirmed=False)
    assert stats.pushed == 1
    visible, mime, parent, data = rm.uploaded[0]
    assert visible == "b" and mime == "application/pdf" and parent == "fold:/Books"
    assert data == b"%PDF-content\n%%EOF\n"
    assert state.pairings["Books/b.pdf"] == Pairing("hash-Books/b.pdf", "doc:b",
                                                    "fp-Books/b.pdf")


def test_push_reuses_existing_device_folder(tmp_path):
    rm = FakeRemarkable()
    drive = FakeDrive()
    state = SyncState(perf_cache={"seed": None})
    existing_folder = _folder("existingFolderId", "Books", "Books")
    files = [_real_pdf(tmp_path, "Books/b.pdf")]
    stats = sync_up(rm, drive, "", [_dev("d1", "hOnDev"), existing_folder], files, state,
                    now=0.0, cold=False, confirmed=False)
    assert stats.pushed == 1
    visible, mime, parent, data = rm.uploaded[0]
    assert parent == "existingFolderId"
    assert not any(name == "Books" for name, _parent in rm.folders.values())


def test_push_creates_only_missing_nested_folder_below_existing(tmp_path):
    rm = FakeRemarkable()
    drive = FakeDrive()
    state = SyncState(perf_cache={"seed": None})
    existing_folder = _folder("existingFolderId", "Books", "Books")
    files = [_real_pdf(tmp_path, "Books/New Sub/c.pdf")]
    stats = sync_up(rm, drive, "", [_dev("d1", "hOnDev"), existing_folder], files, state,
                    now=0.0, cold=False, confirmed=False)
    assert stats.pushed == 1
    visible, mime, parent, data = rm.uploaded[0]
    assert parent == "fold:existingFolderId/New Sub"
    assert not any(name == "Books" for name, _parent in rm.folders.values())
    assert any(name == "New Sub" for name, _parent in rm.folders.values())


def test_push_reuses_existing_device_folder_with_sanitized_name(tmp_path):
    # Device folder name has a Windows-illegal char (':'); ensure() is always
    # called with the sanitized Drive rel dirname, so the seed key must be
    # sanitized too or the folder gets duplicated on push.
    rm = FakeRemarkable()
    drive = FakeDrive()
    state = SyncState(perf_cache={"seed": None})
    existing_folder = _folder("existingFolderId", "COURSE:101", "COURSE:101")
    files = [_real_pdf(tmp_path, "COURSE_101/f.pdf")]
    stats = sync_up(rm, drive, "", [_dev("d1", "hOnDev"), existing_folder], files, state,
                    now=0.0, cold=False, confirmed=False)
    assert stats.pushed == 1
    visible, mime, parent, data = rm.uploaded[0]
    assert parent == "existingFolderId"
    assert not any(name == "COURSE_101" for name, _parent in rm.folders.values())


def test_markdown_is_converted_to_epub_on_push(tmp_path):
    rm = FakeRemarkable()
    drive = FakeDrive()
    p = tmp_path / "notes.md"
    p.write_text("# Hi\n\nbody")
    st = p.stat()
    files = [DriveFile("notes.md", str(p), st.st_size, st.st_mtime, "hMd", "fpMd")]
    stats = sync_up(rm, drive, "", [_dev("d1", "hDev")], files,
                    SyncState(perf_cache={"seed": None}), now=0.0, cold=False, confirmed=False)
    assert stats.pushed == 1
    visible, mime, parent, data = rm.uploaded[0]
    assert visible == "notes" and mime == "application/epub+zip"
    assert data[:2] == b"PK"  # epub zip


def test_sync_up_pushes_other_path_copy_end_to_end(tmp_path):
    # Live-bug repro through sync_up: device doc holds the content at root
    # (mirrored to the paired Drive root copy); the user placed an unpaired
    # copy in a subfolder. It must push and pair to the NEW doc.
    rm = FakeRemarkable()
    drive = FakeDrive()
    root_dev = Document(id="d-root", name="paper", parent=None, doc_type="DocumentType",
                        file_type="pdf", deleted=False, entry_hash="e",
                        payload_hash="hash-paper.pdf", payload_name="d-root.pdf", path="paper")
    root_copy = _real_pdf(tmp_path, "paper.pdf")
    sub_copy = DriveFile("Study/topic/paper.pdf", root_copy.abs_path, root_copy.size,
                         root_copy.mtime, root_copy.content_hash, root_copy.payload_fp)
    state = SyncState(
        perf_cache={"seed": None},
        pairings={"paper.pdf": Pairing(root_copy.content_hash, "d-root", root_copy.payload_fp)},
    )
    stats = sync_up(rm, drive, "", [root_dev], [root_copy, sub_copy], state,
                    now=0.0, cold=False, confirmed=False)
    assert stats.pushed == 1
    assert [v for v, *_ in rm.uploaded] == ["paper"]
    assert state.pairings["paper.pdf"] == Pairing(root_copy.content_hash, "d-root",
                                                  root_copy.payload_fp)
    assert state.pairings["Study/topic/paper.pdf"].device_doc_id == "doc:paper"


def test_sync_up_does_not_duplicate_copy_left_behind_by_device_move(tmp_path):
    # Device doc was moved into a folder on the device; Drive still holds the
    # old root copy (paired) plus the new-path copy. Neither may be re-pushed.
    rm = FakeRemarkable()
    drive = FakeDrive()
    moved_dev = Document(id="d-moved", name="paper", parent="fold1", doc_type="DocumentType",
                         file_type="pdf", deleted=False, entry_hash="e",
                         payload_hash="hash-paper.pdf", payload_name="d-moved.pdf",
                         path="Reading/Novels/paper")
    old_copy = _real_pdf(tmp_path, "paper.pdf")
    new_copy = DriveFile("Reading/Novels/paper.pdf", old_copy.abs_path, old_copy.size,
                         1.0, old_copy.content_hash)
    state = SyncState(
        perf_cache={"seed": None},
        pairings={"paper.pdf": Pairing(old_copy.content_hash, "d-moved")},
    )
    stats = sync_up(rm, drive, "", [moved_dev], [old_copy, new_copy], state,
                    now=0.0, cold=False, confirmed=False)
    assert stats.pushed == 0
    assert rm.uploaded == []


def test_quarantines_device_deletion_and_tombstones(tmp_path):
    rm = FakeRemarkable()
    drive = FakeDrive()
    state = SyncState(perf_cache={"seed": None}, pairings={"a.pdf": Pairing("hA", "doc-gone")})
    files = [DriveFile("a.pdf", str(tmp_path / "a.pdf"), 1, 1.0, "hA")]
    stats = sync_up(rm, drive, "", [_dev("other", "hOther")], files, state,
                    now=5.0, cold=False, confirmed=False)
    assert stats.quarantined == 1
    assert drive.moved == ["a.pdf"]
    assert state.is_tombstoned("hA", now=5.0)
    assert "a.pdf" not in state.pairings
    assert rm.uploaded == []  # not re-pushed


def test_cold_state_refuses_without_confirm(tmp_path):
    rm = FakeRemarkable()
    files = [_real_pdf(tmp_path, "new.pdf")]
    stats = sync_up(rm, FakeDrive(), "", [_dev("d1", "hDev")], files, SyncState(),
                    now=0.0, cold=True, confirmed=False)
    assert stats.needs_confirm is True
    assert rm.uploaded == [] and stats.pushed == 0


def test_cold_state_dry_run_shows_plan_without_writing(tmp_path):
    rm = FakeRemarkable()
    files = [_real_pdf(tmp_path, "new.pdf")]
    stats = sync_up(rm, FakeDrive(), "", [_dev("d1", "hDev")], files, SyncState(),
                    now=0.0, cold=True, confirmed=False, dry_run=True)
    assert stats.needs_confirm is True
    assert rm.uploaded == [] and stats.pushed == 0  # dry-run never writes


def test_cold_state_confirmed_pushes(tmp_path):
    rm = FakeRemarkable()
    files = [_real_pdf(tmp_path, "new.pdf")]
    stats = sync_up(rm, FakeDrive(), "", [_dev("d1", "hDev")], files, SyncState(),
                    now=0.0, cold=True, confirmed=True)
    assert stats.pushed == 1


def test_metadata_only_rewrite_refreshes_pairing_without_uploading(tmp_path):
    # End-to-end version of the live duplicate bug: the Drive bytes changed but the
    # document did not, so the existing device doc must be kept as-is.
    rm = FakeRemarkable()
    f = _real_pdf(tmp_path, "Unit 7/Unit 7 - Instructions.pdf")
    state = SyncState(
        perf_cache={"seed": None},
        pairings={f.rel_path: Pairing("hash-OLD-BYTES", "doc-already-on-device", f.payload_fp)},
    )
    stats = sync_up(rm, FakeDrive(), "", [_dev("d-other", "hZ")], [f], state,
                    now=0.0, cold=False, confirmed=False)
    assert rm.uploaded == []
    assert stats.pushed == 0
    assert stats.refreshed == 1
    assert stats.fingerprinted == 0
    assert state.pairings[f.rel_path] == Pairing(f.content_hash, "doc-already-on-device",
                                                 f.payload_fp)


def test_legacy_pairing_backfill_is_reported_separately(tmp_path):
    # An unchanged file whose pairing predates fingerprinting must not be reported
    # as "rewritten" — nothing was rewritten, it just gained a fingerprint.
    rm = FakeRemarkable()
    f = _real_pdf(tmp_path, "a.pdf")
    dev_elsewhere = Document(id="doc-1", name="a", parent=None, doc_type="DocumentType",
                             file_type="pdf", deleted=False, entry_hash="e",
                             payload_hash=f.content_hash, payload_name="doc-1.pdf",
                             path="Other/a")
    state = SyncState(perf_cache={"seed": None},
                      pairings={"a.pdf": Pairing(f.content_hash, "doc-1")})
    stats = sync_up(rm, FakeDrive(), "", [dev_elsewhere], [f], state,
                    now=0.0, cold=False, confirmed=False)
    assert rm.uploaded == []
    assert stats.refreshed == 0
    assert stats.fingerprinted == 1
    assert state.pairings["a.pdf"].payload_fp == f.payload_fp


def test_dry_run_does_not_apply_pairing_refresh(tmp_path):
    rm = FakeRemarkable()
    f = _real_pdf(tmp_path, "a.pdf")
    original = Pairing("hash-OLD-BYTES", "doc-1", f.payload_fp)
    state = SyncState(perf_cache={"seed": None}, pairings={"a.pdf": original})
    sync_up(rm, FakeDrive(), "", [_dev("d-other", "hZ")], [f], state,
            now=0.0, cold=False, confirmed=False, dry_run=True)
    assert state.pairings["a.pdf"] == original
    assert rm.uploaded == []


def test_real_content_change_still_pushes(tmp_path):
    rm = FakeRemarkable()
    f = _real_pdf(tmp_path, "a.pdf")
    state = SyncState(perf_cache={"seed": None},
                      pairings={"a.pdf": Pairing("hOld", "doc-1", "fp-DIFFERENT")})
    stats = sync_up(rm, FakeDrive(), "", [_dev("d-other", "hZ")], [f], state,
                    now=0.0, cold=False, confirmed=False)
    assert stats.pushed == 1
    assert state.pairings["a.pdf"].device_doc_id == "doc:a"


def test_pushed_pairing_records_the_fingerprint(tmp_path):
    rm = FakeRemarkable()
    f = _real_pdf(tmp_path, "Books/b.pdf")
    state = SyncState(perf_cache={"seed": None})
    sync_up(rm, FakeDrive(), "", [_dev("d1", "hOnDev")], [f], state,
            now=0.0, cold=False, confirmed=False)
    assert state.pairings["Books/b.pdf"] == Pairing(f.content_hash, "doc:b", f.payload_fp)


def test_empty_payload_is_not_uploaded(tmp_path):
    rm = FakeRemarkable()
    f = _real_pdf(tmp_path, "empty.pdf", content=b"")
    stats = sync_up(rm, FakeDrive(), "", [_dev("d1", "hDev")], [f],
                    SyncState(perf_cache={"seed": None}), now=0.0, cold=False, confirmed=False)
    assert rm.uploaded == []
    assert stats.pushed == 0 and stats.failed == 1
    assert "empty" in stats.failures["empty.pdf"].lower()


def test_empty_payload_records_no_pairing(tmp_path):
    rm = FakeRemarkable()
    state = SyncState(perf_cache={"seed": None})
    f = _real_pdf(tmp_path, "empty.pdf", content=b"")
    sync_up(rm, FakeDrive(), "", [_dev("d1", "hDev")], [f], state,
            now=0.0, cold=False, confirmed=False)
    assert "empty.pdf" not in state.pairings


def test_truncated_pdf_is_not_uploaded(tmp_path):
    # %PDF- header present but no %%EOF trailer: a half-written file.
    rm = FakeRemarkable()
    f = _real_pdf(tmp_path, "cut.pdf", content=b"%PDF-1.4\nstuff but no trailer")
    stats = sync_up(rm, FakeDrive(), "", [_dev("d1", "hDev")], [f],
                    SyncState(perf_cache={"seed": None}), now=0.0, cold=False, confirmed=False)
    assert rm.uploaded == []
    assert stats.failed == 1
    assert "truncated" in stats.failures["cut.pdf"].lower()


def test_truncated_epub_is_not_uploaded(tmp_path):
    rm = FakeRemarkable()
    f = _real_pdf(tmp_path, "book.epub", content=b"not a zip at all")
    stats = sync_up(rm, FakeDrive(), "", [_dev("d1", "hDev")], [f],
                    SyncState(perf_cache={"seed": None}), now=0.0, cold=False, confirmed=False)
    assert rm.uploaded == []
    assert stats.failed == 1


def test_file_changed_during_read_is_deferred(tmp_path):
    # The TOCTOU gap: the hash was taken at scan time, the bytes are read later.
    # If the file moved underneath us, defer rather than pair a hash we never sent.
    rm = FakeRemarkable()
    f = _real_pdf(tmp_path, "growing.pdf")
    stale = DriveFile(f.rel_path, f.abs_path, f.size + 999, f.mtime, f.content_hash, f.payload_fp)
    state = SyncState(perf_cache={"seed": None})
    stats = sync_up(rm, FakeDrive(), "", [_dev("d1", "hDev")], [stale], state,
                    now=0.0, cold=False, confirmed=False)
    assert rm.uploaded == []
    assert stats.pushed == 0 and stats.deferred == 1
    assert "growing.pdf" not in state.pairings


def test_mtime_change_during_read_is_deferred(tmp_path):
    rm = FakeRemarkable()
    f = _real_pdf(tmp_path, "growing.pdf")
    stale = DriveFile(f.rel_path, f.abs_path, f.size, f.mtime + 5.0, f.content_hash, f.payload_fp)
    stats = sync_up(rm, FakeDrive(), "", [_dev("d1", "hDev")], [stale],
                    SyncState(perf_cache={"seed": None}), now=0.0, cold=False, confirmed=False)
    assert rm.uploaded == []
    assert stats.deferred == 1


def test_settled_file_is_not_deferred(tmp_path):
    rm = FakeRemarkable()
    f = _real_pdf(tmp_path, "steady.pdf")
    stats = sync_up(rm, FakeDrive(), "", [_dev("d1", "hDev")], [f],
                    SyncState(perf_cache={"seed": None}), now=0.0, cold=False, confirmed=False)
    assert stats.pushed == 1 and stats.deferred == 0


def test_tombstone_skip_logged_with_unblock_hint(tmp_path, caplog):
    import logging

    rm = FakeRemarkable()
    drive = FakeDrive()
    state = SyncState(perf_cache={"seed": None})
    f = _real_pdf(tmp_path, "Week3/checklist.pdf")
    state.add_tombstone(f.content_hash, now=0.0)
    with caplog.at_level(logging.WARNING, logger="remarkable_sync.sync.up"):
        stats = sync_up(rm, drive, "", [], [f], state,
                        now=0.0, cold=False, confirmed=False)
    assert stats.pushed == 0 and stats.failed == 0
    messages = [r.getMessage() for r in caplog.records]
    assert any("Week3/checklist.pdf" in m and "unblock" in m for m in messages), messages


def test_changed_file_pushes_then_trashes_superseded_device_doc(tmp_path):
    rm = FakeRemarkable()
    drive = FakeDrive()
    state = SyncState(perf_cache={"seed": None},
                      pairings={"a.pdf": Pairing("hOld", "d-old", "fpOld")})
    old_doc = _dev("d-old", "hOld", name="a", path="a")
    files = [_real_pdf(tmp_path, "a.pdf")]
    stats = sync_up(rm, drive, "", [old_doc], files, state,
                    now=0.0, cold=False, confirmed=False)
    assert stats.pushed == 1
    assert stats.replaced == 1
    assert rm.trashed == ["d-old"]
    assert state.pairings["a.pdf"] == Pairing("hash-a.pdf", "doc:a", "fp-a.pdf")


def test_trash_failure_keeps_the_new_pairing(tmp_path):
    class TrashlessRemarkable(FakeRemarkable):
        def trash_document(self, doc_id):
            raise RuntimeError("root swap failed")

    rm = TrashlessRemarkable()
    drive = FakeDrive()
    state = SyncState(perf_cache={"seed": None},
                      pairings={"a.pdf": Pairing("hOld", "d-old", "fpOld")})
    old_doc = _dev("d-old", "hOld", name="a", path="a")
    files = [_real_pdf(tmp_path, "a.pdf")]
    stats = sync_up(rm, drive, "", [old_doc], files, state,
                    now=0.0, cold=False, confirmed=False)
    # The push succeeded; the orphaned old doc is doctor's problem, not a failure.
    assert stats.pushed == 1
    assert stats.replaced == 0
    assert stats.failed == 0
    assert state.pairings["a.pdf"] == Pairing("hash-a.pdf", "doc:a", "fp-a.pdf")


def test_dry_run_does_not_trash_superseded_doc(tmp_path):
    rm = FakeRemarkable()
    drive = FakeDrive()
    state = SyncState(perf_cache={"seed": None},
                      pairings={"a.pdf": Pairing("hOld", "d-old", "fpOld")})
    old_doc = _dev("d-old", "hOld", name="a", path="a")
    files = [_real_pdf(tmp_path, "a.pdf")]
    stats = sync_up(rm, drive, "", [old_doc], files, state,
                    now=0.0, cold=False, confirmed=False, dry_run=True)
    assert stats.pushed == 0
    assert rm.trashed == []
    assert state.pairings["a.pdf"] == Pairing("hOld", "d-old", "fpOld")


def test_trash_miss_is_not_counted_as_replaced(tmp_path):
    class MissingDocRemarkable(FakeRemarkable):
        def trash_document(self, doc_id):
            self.trashed.append(doc_id)
            return False  # doc no longer in the root index

    rm = MissingDocRemarkable()
    drive = FakeDrive()
    state = SyncState(perf_cache={"seed": None},
                      pairings={"a.pdf": Pairing("hOld", "d-old", "fpOld")})
    old_doc = _dev("d-old", "hOld", name="a", path="a")
    stats = sync_up(rm, drive, "", [old_doc], [_real_pdf(tmp_path, "a.pdf")], state,
                    now=0.0, cold=False, confirmed=False)
    assert stats.pushed == 1
    assert stats.replaced == 0
    assert rm.trashed == ["d-old"]
