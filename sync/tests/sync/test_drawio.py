"""A diagram's PDF in Drive: refreshed when it changes on the device, with its .drawio beside it."""
import hashlib

import pymupdf

from remarkable_sync.drive.filesystem import FilesystemDrive
from remarkable_sync.remarkable.tree import Document
from remarkable_sync.sync.down import sync_down
from remarkable_sync.sync.drawio import drawio_inside
from remarkable_sync.sync.state import SyncState, load_state, save_state


def _pdf(text: str, diagram: bytes | None = None) -> bytes:
    doc = pymupdf.open()
    doc.new_page().insert_text((72, 72), text)
    if diagram is not None:
        doc.embfile_add("Made up.drawio", diagram)
    return doc.tobytes()


def _doc(data: bytes, id="d1", path="Diagrams/Made up") -> Document:
    return Document(id=id, name=path.rsplit("/", 1)[-1], parent="f", doc_type="DocumentType", file_type="pdf",
                    deleted=False, entry_hash=hashlib.sha256(data).hexdigest()[:8],
                    payload_hash=hashlib.sha256(data).hexdigest(), payload_name=f"{id}.pdf", path=path)


class _Device:
    def __init__(self, data):
        self.data = data
        self.downloads = 0

    def download_original(self, doc):
        self.downloads += 1
        return self.data


def _run(tmp_path, data, state, **kw):
    drive = FilesystemDrive(tmp_path)
    device = _Device(data)
    stats = sync_down(device, drive, drive.resolve_root("remarkable"), [_doc(data, **kw)], state=state)
    return stats, device, tmp_path / "remarkable" / "Diagrams"


def test_the_drawio_goes_beside_the_pdf(tmp_path):
    stats, _, folder = _run(tmp_path, _pdf("one", b"<mxfile>1</mxfile>"), SyncState())
    assert (folder / "Made up.drawio").read_bytes() == b"<mxfile>1</mxfile>"
    assert stats.drawio == 1 and stats.uploaded == 1


def test_a_pdf_without_a_diagram_gets_nothing_beside_it(tmp_path):
    stats, _, folder = _run(tmp_path, _pdf("plain"), SyncState())
    assert sorted(p.name for p in folder.iterdir()) == ["Made up.pdf"]
    assert stats.drawio == 0
    assert drawio_inside(b"%PDF-1.4 /EmbeddedFiles but broken") is None


def test_a_changed_diagram_replaces_both_files(tmp_path):
    state = SyncState()
    _run(tmp_path, _pdf("one", b"<mxfile>1</mxfile>"), state)
    stats, device, folder = _run(tmp_path, _pdf("two", b"<mxfile>2</mxfile>"), state)
    assert stats.refreshed == 1 and device.downloads == 1
    assert "two" in pymupdf.open(folder / "Made up.pdf")[0].get_text()
    assert (folder / "Made up.drawio").read_bytes() == b"<mxfile>2</mxfile>"
    stats, device, _ = _run(tmp_path, _pdf("two", b"<mxfile>2</mxfile>"), state)   # bytes differ, content the same
    assert device.downloads in (0, 1)
    again, device, _ = _run(tmp_path, (folder / "Made up.pdf").read_bytes(), state)
    assert again.already_present == 1 and device.downloads == 0


def test_the_state_remembers_across_runs(tmp_path):
    state = SyncState()
    _run(tmp_path, _pdf("one", b"<mxfile>1</mxfile>"), state)
    save_state(state, tmp_path / "state")
    state = load_state(tmp_path / "state")
    stats, _, _ = _run(tmp_path, _pdf("two", b"<mxfile>2</mxfile>"), state)
    assert stats.refreshed == 1


def test_edits_in_drive_are_kept(tmp_path):
    state = SyncState()
    _, _, folder = _run(tmp_path, _pdf("one", b"<mxfile>1</mxfile>"), state)
    (folder / "Made up.drawio").write_bytes(b"<mxfile>edited in Drive</mxfile>")
    _run(tmp_path, _pdf("two", b"<mxfile>2</mxfile>"), state)
    assert (folder / "Made up.drawio").read_bytes() == b"<mxfile>edited in Drive</mxfile>"
    assert (folder / "Made up (from tablet).drawio").read_bytes() == b"<mxfile>2</mxfile>"

    (folder / "Made up.pdf").write_bytes(_pdf("edited in Drive"))
    stats, device, _ = _run(tmp_path, _pdf("three", b"<mxfile>3</mxfile>"), state)
    assert stats.kept_drive_edit == 1 and device.downloads == 0
    assert "edited in Drive" in pymupdf.open(folder / "Made up.pdf")[0].get_text()


def test_a_file_this_sync_did_not_write_is_never_replaced(tmp_path):
    folder = tmp_path / "remarkable" / "Diagrams"
    folder.mkdir(parents=True)
    (folder / "Made up.pdf").write_bytes(b"%PDF-someone else's")
    stats, device, _ = _run(tmp_path, _pdf("one", b"<mxfile>1</mxfile>"), SyncState())
    assert stats.already_present == 1 and device.downloads == 0
    assert (folder / "Made up.pdf").read_bytes() == b"%PDF-someone else's"


def test_an_annotated_pdf_keeps_its_drawio(tmp_path):
    from remarkable_sync.annotate.composite import render_annotated_pdf
    from remarkable_sync.annotate.model import AnnotatedDoc
    rendered = render_annotated_pdf(_pdf("one", b"<mxfile>1</mxfile>"), AnnotatedDoc("d1", True, None, {}, []), lambda h: b"")
    assert drawio_inside(rendered) == b"<mxfile>1</mxfile>"
