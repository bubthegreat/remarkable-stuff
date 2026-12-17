"""Tests for the device -> Drive sync helpers and orchestration."""

from remarkable_sync.remarkable.tree import Document
from remarkable_sync.sync.down import SyncStats, sync_down, target_location


def _doc(**kw):
    base = dict(
        id="d", name="Doc", parent=None, doc_type="DocumentType", file_type="pdf",
        deleted=False, entry_hash="h", payload_hash="p", payload_name="d.pdf", path="Doc",
    )
    base.update(kw)
    return Document(**base)


def test_target_location_top_level_appends_extension():
    doc = _doc(name="Jumper", payload_name="e1.epub", file_type="epub", path="Jumper")
    parent_path, filename = target_location(doc)
    assert parent_path == ""
    assert filename == "Jumper.epub"


def test_target_location_keeps_extension_already_in_name():
    doc = _doc(name="report.pdf", payload_name="x.pdf", path="Folder/report.pdf")
    parent_path, filename = target_location(doc)
    assert parent_path == "Folder"
    assert filename == "report.pdf"  # not report.pdf.pdf


def test_target_location_nested_parent_path():
    doc = _doc(name="Reading", payload_name="m.pdf",
               path="School/COURSE-101/Week 2/Reading")
    parent_path, filename = target_location(doc)
    assert parent_path == "School/COURSE-101/Week 2"
    assert filename == "Reading.pdf"


class FakeRemarkable:
    def download_original(self, doc):
        return b"%PDF-fake"


class FakeDrive:
    def __init__(self, existing=()):
        self.uploads = []
        self.folders = []
        self._existing = set(existing)  # (name, parent_id) pairs already present

    def ensure_folder_path(self, path, root_id):
        self.folders.append(path)
        return f"folder:{path}"

    def exists(self, name, parent_id):
        return (name, parent_id) in self._existing

    def upload_bytes(self, name, parent_id, data, mime_type, *, skip_existing=True):
        self.uploads.append((name, parent_id, mime_type))
        return "file-id", True


def test_sync_down_uploads_documents_with_originals():
    docs = [
        _doc(id="a", name="A", path="A", payload_name="a.pdf", file_type="pdf"),
        _doc(id="b", name="B", path="Books/B", payload_name="b.epub", file_type="epub"),
    ]
    drive = FakeDrive()
    stats = sync_down(FakeRemarkable(), drive, "ROOT", docs)
    assert stats.uploaded == 2
    assert ("A.pdf", "folder:", "application/pdf") in drive.uploads
    assert ("B.epub", "folder:Books", "application/epub+zip") in drive.uploads


def test_sync_down_skips_folders_deleted_and_notebooks():
    docs = [
        _doc(id="f", doc_type="CollectionType", name="Folder", path="Folder",
             payload_hash=None, payload_name=None, file_type=None),
        _doc(id="x", name="Gone", deleted=True, path="Gone"),
        _doc(id="n", name="Notes", file_type="notebook",
             payload_hash=None, payload_name=None, path="Notes"),
        _doc(id="ok", name="Keep", path="Keep"),
    ]
    drive = FakeDrive()
    stats = sync_down(FakeRemarkable(), drive, "ROOT", docs)
    assert stats.uploaded == 1
    assert stats.skipped_folders == 1
    # "Gone" (deleted=True) is now classified via is_trashed (Task 5) and routed
    # into mirror_trash rather than skipped_deleted; FakeDrive isn't a
    # FilesystemDrive so mirror_trash no-ops. Its exclusion from upload is
    # verified above (uploaded == 1, only "Keep").
    assert stats.skipped_no_original == 1


def test_render_annotations_writes_rendered_and_pairs(tmp_path, monkeypatch):
    from remarkable_sync.drive.filesystem import FilesystemDrive
    from remarkable_sync.sync.state import SyncState

    monkeypatch.setattr("remarkable_sync.annotate.pull.render_document_annotations",
                        lambda rm, doc: b"%PDF-annotated")
    drive = FilesystemDrive(tmp_path)
    root = drive.resolve_root("remarkable")
    doc = _doc(id="a", name="Doc", path="Folder/Doc", payload_name="a.pdf", file_type="pdf")
    doc.annotated = True
    state = SyncState()
    stats = sync_down(FakeRemarkable(), drive, root, [doc], state=state, render_annotations=True)
    assert stats.uploaded == 1
    assert (tmp_path / "remarkable" / "Folder" / "Doc.pdf").read_bytes() == b"%PDF-annotated"
    assert state.rendered["a"] == doc.entry_hash
    # paired to the device doc so the push side won't re-upload the rendered file
    assert state.pairings["Folder/Doc.pdf"].device_doc_id == "a"


def test_sync_down_parallel_batch_counts_are_thread_safe():
    # many docs through the pool; every one must be counted exactly once
    docs = [_doc(id=f"d{i}", name=f"D{i}", path=f"D{i}") for i in range(50)]
    stats = sync_down(FakeRemarkable(), FakeDrive(), "ROOT", docs, workers=8)
    assert stats.uploaded == 50
    assert stats.failed == 0


def test_sync_down_isolates_per_document_failures():
    class Boom(FakeRemarkable):
        def download_original(self, doc):
            if doc.id == "bad":
                raise RuntimeError("network go boom")
            return b"ok"

    docs = [_doc(id="bad", name="Bad", path="Bad"),
            _doc(id="good", name="Good", path="Good")]
    stats = sync_down(Boom(), FakeDrive(), "ROOT", docs)
    assert stats.uploaded == 1
    assert stats.failed == 1
    assert "bad" in stats.failures


class CountingRemarkable(FakeRemarkable):
    def __init__(self):
        self.downloads = 0

    def download_original(self, doc):
        self.downloads += 1
        return b"%PDF"


def test_existing_files_are_not_re_downloaded():
    # a re-run must skip existing targets WITHOUT downloading them again
    docs = [_doc(id="a", name="A", path="A", payload_name="a.pdf"),
            _doc(id="b", name="B", path="B", payload_name="b.pdf")]
    drive = FakeDrive(existing=[("A.pdf", "folder:")])
    rm = CountingRemarkable()
    stats = sync_down(rm, drive, "ROOT", docs)
    assert stats.already_present == 1
    assert stats.uploaded == 1
    assert rm.downloads == 1  # only B was downloaded; A was skipped pre-download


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


def test_mirror_trash_disambiguates_same_named_docs(tmp_path):
    from remarkable_sync.drive.filesystem import FilesystemDrive
    from remarkable_sync.sync.down import SyncStats, mirror_trash
    from remarkable_sync.sync.state import Pairing, SyncState

    root = str(tmp_path)
    drive = FilesystemDrive(tmp_path)
    (tmp_path / "X").mkdir()
    (tmp_path / "X" / "a.pdf").write_bytes(b"%PDF-1")
    (tmp_path / "Y").mkdir()
    (tmp_path / "Y" / "a.pdf").write_bytes(b"%PDF-2")

    doc1 = _pdf_doc("d1", "a", "trash", "a", payload_hash="h1")
    doc2 = _pdf_doc("d2", "a", "trash", "a", payload_hash="h2")
    state = SyncState(pairings={
        "X/a.pdf": Pairing("h1", "d1"),
        "Y/a.pdf": Pairing("h2", "d2"),
    })
    stats = SyncStats()
    mirror_trash(_RM(), drive, root, [doc1, doc2], state, stats)

    assert not (tmp_path / "X" / "a.pdf").exists()
    assert not (tmp_path / "Y" / "a.pdf").exists()
    assert (tmp_path / "trash" / "a.pdf").exists()
    assert (tmp_path / "trash" / "a-1.pdf").exists()

    trashed_doc_ids = {
        p.device_doc_id for rel, p in state.pairings.items() if rel.startswith("trash/")
    }
    assert trashed_doc_ids == {"d1", "d2"}
    assert stats.trashed_moved == 2
    assert stats.trashed_skipped == 0


def test_mirror_trash_moves_the_rel_paired_to_the_trashed_doc(tmp_path):
    # Two same-content copies paired to two distinct docs; trashing one doc must
    # move only ITS rel, never the sibling copy.
    from remarkable_sync.drive.filesystem import FilesystemDrive
    from remarkable_sync.sync.down import SyncStats, mirror_trash
    from remarkable_sync.sync.state import Pairing, SyncState

    root = str(tmp_path)
    drive = FilesystemDrive(tmp_path)
    (tmp_path / "A").mkdir()
    (tmp_path / "A" / "p.pdf").write_bytes(b"%PDF-same")
    (tmp_path / "B").mkdir()
    (tmp_path / "B" / "p.pdf").write_bytes(b"%PDF-same")

    trashed = _pdf_doc("d1", "p", "trash", "p", payload_hash="hSame")
    state = SyncState(pairings={
        "A/p.pdf": Pairing("hSame", "d1"),
        "B/p.pdf": Pairing("hSame", "d2"),  # d2 still live on device
    })
    stats = SyncStats()
    mirror_trash(_RM(), drive, root, [trashed], state, stats)

    assert not (tmp_path / "A" / "p.pdf").exists()
    assert (tmp_path / "B" / "p.pdf").exists()
    assert state.pairings["trash/p.pdf"].device_doc_id == "d1"
    assert state.pairings["B/p.pdf"].device_doc_id == "d2"
    assert stats.trashed_moved == 1


def test_mirror_trash_legacy_colliding_pairings(tmp_path):
    # Legacy state: two rels paired to the SAME doc id. Trashing that doc moves
    # exactly one existing copy (deterministically), leaves the other untouched,
    # and does not crash.
    from remarkable_sync.drive.filesystem import FilesystemDrive
    from remarkable_sync.sync.down import SyncStats, mirror_trash
    from remarkable_sync.sync.state import Pairing, SyncState

    root = str(tmp_path)
    drive = FilesystemDrive(tmp_path)
    (tmp_path / "p.pdf").write_bytes(b"%PDF-same")
    (tmp_path / "Study").mkdir()
    (tmp_path / "Study" / "p.pdf").write_bytes(b"%PDF-same")

    trashed = _pdf_doc("d1", "p", "trash", "p", payload_hash="hSame")
    state = SyncState(pairings={
        "p.pdf": Pairing("hSame", "d1"),
        "Study/p.pdf": Pairing("hSame", "d1"),
    })
    stats = SyncStats()
    mirror_trash(_RM(), drive, root, [trashed], state, stats)

    assert stats.trashed_moved == 1
    assert (tmp_path / "trash" / "p.pdf").exists()
    # exactly one active copy remains
    remaining = [(tmp_path / "p.pdf").exists(), (tmp_path / "Study" / "p.pdf").exists()]
    assert remaining.count(True) == 1


def test_mirror_trash_reprocess_is_idempotent(tmp_path):
    from remarkable_sync.drive.filesystem import FilesystemDrive
    from remarkable_sync.sync.down import SyncStats, mirror_trash
    from remarkable_sync.sync.state import Pairing, SyncState

    root = str(tmp_path)
    drive = FilesystemDrive(tmp_path)
    (tmp_path / "Z").mkdir()
    (tmp_path / "Z" / "e.pdf").write_bytes(b"%PDF-e")

    doc = _pdf_doc("d4", "e", "trash", "e")
    state = SyncState(pairings={"Z/e.pdf": Pairing("he", "d4")})

    stats1 = SyncStats()
    mirror_trash(_RM(), drive, root, [doc], state, stats1)
    assert stats1.trashed_moved == 1

    trash_files_before = sorted(p.name for p in (tmp_path / "trash").iterdir())

    stats2 = SyncStats()
    rm2 = _RM()
    mirror_trash(rm2, drive, root, [doc], state, stats2)

    assert stats2.trashed_skipped == 1
    assert rm2.downloads == []
    trash_files_after = sorted(p.name for p in (tmp_path / "trash").iterdir())
    assert trash_files_after == trash_files_before
