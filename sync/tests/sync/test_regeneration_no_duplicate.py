"""Regression test for the live duplicate bug, end to end through real PDFs.

Reproduces the actual failure: a generator (the course site via ReportLab) rewrites a
PDF on every run with a fresh /CreationDate. The bytes change, the document does
not. Before the fix, push saw a changed file and created a *second* device doc —
every single run, unbounded, because the reMarkable ingest API can only create.

This exercises the real pipeline: scan_drive -> sync_up -> reconcile -> upload,
with real pymupdf fingerprinting. No hand-written fingerprints.
"""
from __future__ import annotations

import pymupdf

from remarkable_sync.remarkable.tree import Document
from remarkable_sync.sync.drive_scan import scan_drive
from remarkable_sync.sync.state import SyncState
from remarkable_sync.sync.up import sync_up


class FakeRemarkable:
    def __init__(self):
        self.uploaded = []
        self._n = 0

    def create_folder(self, name, *, parent=""):
        return f"fold:{parent}/{name}"

    def upload_file(self, visible, data, mime, *, parent=""):
        self._n += 1
        self.uploaded.append((visible, mime, parent, len(data)))
        return (f"doc-{self._n}", f"hash-{self._n}")


class FakeDrive:
    def move_to_trash(self, root, rel):
        return f"{root}/trash/{rel}"


def _write_canvas_pdf(path, *, date, body="Unit 7 checklist body"):
    """A PDF like the real generator emits: same content, fresh timestamps."""
    doc = pymupdf.open()
    page = doc.new_page()
    page.insert_text((72, 72), body)
    doc.set_metadata({
        "title": "COURSE-101 - Unit 7",
        "author": "Compiled from the course site",
        "producer": "ReportLab PDF Library - (opensource)",
        "creationDate": date,
        "modDate": date,
    })
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(doc.tobytes())
    doc.close()


def _device_doc_for(visible_name, doc_id, payload_hash, path):
    return Document(id=doc_id, name=visible_name, parent=None, doc_type="DocumentType",
                    file_type="pdf", deleted=False, entry_hash="e",
                    payload_hash=payload_hash, payload_name=f"{doc_id}.pdf", path=path)


def _sync(rm, root, state, device_docs):
    files = scan_drive(root, state)
    return sync_up(rm, FakeDrive(), str(root), device_docs, files, state,
                   now=0.0, cold=False, confirmed=True)


def test_regenerated_pdf_does_not_create_a_second_device_doc(tmp_path):
    root = tmp_path / "remarkable"
    pdf = root / "Unit 7" / "Unit 7 - Handout.pdf"
    rm = FakeRemarkable()
    state = SyncState()

    # Run 1: first push. The device is empty, so it uploads once.
    _write_canvas_pdf(pdf, date="D:20260729165037-06'00'")
    stats = _sync(rm, root, state, [])
    assert stats.pushed == 1, "first push should upload"
    first_doc_id = state.pairings["Unit 7/Unit 7 - Handout.pdf"].device_doc_id
    first_bytes = pdf.read_bytes()

    # The device now holds what we pushed.
    device = [_device_doc_for("Unit 7 - Handout", first_doc_id,
                              state.pairings["Unit 7/Unit 7 - Handout.pdf"].content_hash,
                              "Unit 7/Unit 7 - Handout")]

    # Run 2: the generator rewrites the file. Identical content, new timestamps.
    _write_canvas_pdf(pdf, date="D:20260729165221-06'00'")
    assert pdf.read_bytes() != first_bytes, "fixture must actually change the bytes"

    stats = _sync(rm, root, state, device)
    assert stats.pushed == 0, "a metadata-only rewrite must not push"
    assert len(rm.uploaded) == 1, "no second device document may be created"
    assert stats.refreshed == 1
    assert state.pairings["Unit 7/Unit 7 - Handout.pdf"].device_doc_id == first_doc_id


def test_repeated_regenerations_never_accumulate_duplicates(tmp_path):
    # The unbounded part of the bug: one duplicate per regeneration cycle.
    root = tmp_path / "remarkable"
    pdf = root / "a.pdf"
    rm = FakeRemarkable()
    state = SyncState()

    _write_canvas_pdf(pdf, date="D:20260101000000Z")
    assert _sync(rm, root, state, []).pushed == 1
    doc_id = state.pairings["a.pdf"].device_doc_id
    device = [_device_doc_for("a", doc_id, state.pairings["a.pdf"].content_hash, "a")]

    for minute in range(10, 20):
        _write_canvas_pdf(pdf, date=f"D:202607291652{minute}Z")
        _sync(rm, root, state, device)

    assert len(rm.uploaded) == 1, f"accumulated {len(rm.uploaded)} device docs"
    assert state.pairings["a.pdf"].device_doc_id == doc_id


def test_real_content_change_does_push_a_new_version(tmp_path):
    # The fix must not swallow genuine edits. A real change still pushes — and
    # since the API cannot replace a payload, that legitimately makes a new doc.
    root = tmp_path / "remarkable"
    pdf = root / "a.pdf"
    rm = FakeRemarkable()
    state = SyncState()

    _write_canvas_pdf(pdf, date="D:20260101000000Z", body="original body")
    assert _sync(rm, root, state, []).pushed == 1
    doc_id = state.pairings["a.pdf"].device_doc_id
    device = [_device_doc_for("a", doc_id, state.pairings["a.pdf"].content_hash, "a")]

    _write_canvas_pdf(pdf, date="D:20260202000000Z", body="body was edited")
    stats = _sync(rm, root, state, device)
    assert stats.pushed == 1, "a real content change must still push"
    assert len(rm.uploaded) == 2
    assert state.pairings["a.pdf"].device_doc_id != doc_id


def test_pairing_survives_a_restart_via_saved_state(tmp_path):
    # The skip depends on the fingerprint persisting, so verify it round-trips
    # through state.json rather than only living in memory.
    from remarkable_sync.sync.state import load_state, save_state, state_dir_for

    root = tmp_path / "remarkable"
    pdf = root / "a.pdf"
    rm = FakeRemarkable()
    state = SyncState()

    _write_canvas_pdf(pdf, date="D:20260101000000Z")
    _sync(rm, root, state, [])
    doc_id = state.pairings["a.pdf"].device_doc_id
    device = [_device_doc_for("a", doc_id, state.pairings["a.pdf"].content_hash, "a")]
    save_state(state, state_dir_for(root))

    reloaded = load_state(state_dir_for(root))
    assert reloaded.pairings["a.pdf"].payload_fp, "fingerprint must persist"

    _write_canvas_pdf(pdf, date="D:20260303000000Z")
    stats = _sync(rm, root, reloaded, device)
    assert stats.pushed == 0 and len(rm.uploaded) == 1
