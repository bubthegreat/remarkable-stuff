"""Doctor is a read-only worklist for mess the sync cannot clean up itself.

The reMarkable API has no delete, replace, or move, so duplicates and orphaned
pairings can only be reported for the user to clear by hand on the tablet.
"""
from __future__ import annotations

import hashlib

from remarkable_sync.remarkable.tree import Document
from remarkable_sync.sync.doctor import build_report, format_report, report_to_dict
from remarkable_sync.sync.state import Pairing, SyncState

EMPTY_SHA = hashlib.sha256(b"").hexdigest()


def _doc(doc_id, name, h, *, path=None, parent=None, file_type="pdf",
         doc_type="DocumentType"):
    return Document(id=doc_id, name=name, parent=parent, doc_type=doc_type,
                    file_type=file_type, deleted=False, entry_hash="e",
                    payload_hash=h, payload_name=f"{doc_id}.pdf",
                    path=path if path is not None else name)


def _folder(doc_id, name, path):
    return Document(id=doc_id, name=name, parent=None, doc_type="CollectionType",
                    file_type=None, deleted=False, entry_hash="e",
                    payload_hash=None, payload_name=None, path=path)


def test_detects_two_docs_competing_for_one_drive_path():
    # The live bug's fingerprint: a regenerated PDF pushed twice, so the folder
    # holds two docs with the same name and different content.
    old = _doc("old-id", "Unit 7 - Handout", "hOld", path="COURSE/Unit 7/Unit 7 - Handout")
    new = _doc("new-id", "Unit 7 - Handout", "hNew", path="COURSE/Unit 7/Unit 7 - Handout")
    report = build_report([old, new], SyncState())
    assert len(report.duplicate_targets) == 1
    group = report.duplicate_targets[0]
    assert group.key == "COURSE/Unit 7/Unit 7 - Handout.pdf"
    assert {d.doc_id for d in group.docs} == {"old-id", "new-id"}


def test_marks_which_duplicate_the_pairing_points_at():
    old = _doc("old-id", "a", "hOld", path="a")
    new = _doc("new-id", "a", "hNew", path="a")
    state = SyncState(pairings={"a.pdf": Pairing("hNew", "new-id", "fp")})
    group = build_report([old, new], state).duplicate_targets[0]
    paired = {d.doc_id: d.paired_rel for d in group.docs}
    assert paired == {"new-id": "a.pdf", "old-id": None}


def test_no_duplicate_reported_for_distinct_names():
    docs = [_doc("d1", "a", "h1", path="a"), _doc("d2", "b", "h2", path="b")]
    assert build_report(docs, SyncState()).duplicate_targets == []


def test_detects_redundant_copies_of_identical_content():
    docs = [_doc("d1", "a", "hSame", path="a"), _doc("d2", "b", "hSame", path="Sub/b")]
    report = build_report(docs, SyncState())
    assert len(report.duplicate_payloads) == 1
    assert report.duplicate_payloads[0].key == "hSame"
    assert {d.doc_id for d in report.duplicate_payloads[0].docs} == {"d1", "d2"}


def test_detects_empty_payload():
    docs = [_doc("d1", "broken", EMPTY_SHA, path="broken"), _doc("d2", "ok", "hOk", path="ok")]
    report = build_report(docs, SyncState())
    assert [d.doc_id for d in report.empty_payloads] == ["d1"]


def test_detects_missing_payload_on_a_pdf():
    docs = [_doc("d1", "nopayload", None, path="nopayload", file_type="pdf")]
    assert [d.doc_id for d in build_report(docs, SyncState()).empty_payloads] == ["d1"]


def test_native_notebook_without_payload_is_not_flagged():
    docs = [_doc("d1", "nb", None, path="nb", file_type="notebook")]
    assert build_report(docs, SyncState()).empty_payloads == []


def _notebook(doc_id, name):
    """A native notebook: DocumentType, but no original -> payload_name is None."""
    return Document(id=doc_id, name=name, parent=None, doc_type="DocumentType",
                    file_type="notebook", deleted=False, entry_hash="e",
                    payload_hash=None, payload_name=None, path=name)


def test_notebooks_without_a_payload_name_do_not_crash():
    # target_location() derives the extension from payload_name, which is None for
    # native notebooks. They have no Drive target, so they cannot be duplicates.
    docs = [_notebook("nb1", "Journal"), _notebook("nb2", "Journal"),
            _doc("d1", "a", "hA", path="a")]
    report = build_report(docs, SyncState())
    assert report.duplicate_targets == []
    assert report.empty_payloads == []
    assert report.total_device_docs == 3


def test_folders_are_ignored():
    docs = [_folder("f1", "Books", "Books"), _folder("f2", "Books", "Books")]
    report = build_report(docs, SyncState())
    assert report.duplicate_targets == [] and report.empty_payloads == []


def test_detects_orphan_pairing():
    state = SyncState(pairings={"gone.pdf": Pairing("hX", "no-such-doc", "fp")})
    report = build_report([_doc("d1", "a", "hA", path="a")], state)
    assert report.orphan_pairings == [("gone.pdf", "no-such-doc")]


def test_paired_doc_still_present_is_not_an_orphan():
    state = SyncState(pairings={"a.pdf": Pairing("hA", "d1", "fp")})
    report = build_report([_doc("d1", "a", "hA", path="a")], state)
    assert report.orphan_pairings == []


def test_detects_stale_pairing_hash():
    # Pairing content_hash matches nothing on the device: the pushed bytes are gone.
    state = SyncState(pairings={"a.pdf": Pairing("hVanished", "d1", "fp")})
    report = build_report([_doc("d1", "a", "hCurrent", path="a")], state)
    assert report.stale_pairings == [("a.pdf", "hVanished")]


def test_counts_pairings_still_missing_a_fingerprint():
    state = SyncState(pairings={
        "a.pdf": Pairing("hA", "d1", "fpA"),
        "b.pdf": Pairing("hB", "d1", ""),
    })
    report = build_report([_doc("d1", "a", "hA", path="a")], state)
    assert report.unfingerprinted_pairings == 1


def test_report_totals():
    docs = [_doc("d1", "a", "hA", path="a"), _folder("f1", "F", "F")]
    state = SyncState(pairings={"a.pdf": Pairing("hA", "d1", "fp")})
    report = build_report(docs, state)
    assert report.total_device_docs == 1  # folders excluded
    assert report.total_pairings == 1


def test_build_report_does_not_mutate_state():
    state = SyncState(pairings={"a.pdf": Pairing("hA", "gone", "fp")},
                      perf_cache={}, tombstones={"t": 1.0})
    before = (dict(state.pairings), dict(state.tombstones))
    build_report([_doc("d1", "a", "hA", path="a")], state)
    assert (state.pairings, state.tombstones) == before


def test_format_report_names_the_rel_each_duplicate_is_paired_to():
    # Two docs in one group can be paired to different rels; a bare "paired" marker
    # would wrongly imply both claim the group's path.
    a = _doc("a-id", "x", "hA", path="x")
    b = _doc("b-id", "x", "hB", path="x")
    state = SyncState(pairings={"one.pdf": Pairing("hA", "a-id", "f"),
                                "two.pdf": Pairing("hB", "b-id", "f")})
    text = format_report(build_report([a, b], state))
    assert "paired to one.pdf" in text and "paired to two.pdf" in text


def test_format_report_marks_unpaired_duplicate():
    a = _doc("a-id", "x", "hA", path="x")
    b = _doc("b-id", "x", "hB", path="x")
    state = SyncState(pairings={"x.pdf": Pairing("hB", "b-id", "f")})
    assert "unpaired" in format_report(build_report([a, b], state))


def test_format_report_is_readable_and_mentions_findings():
    old = _doc("old-id", "Unit 7 - Handout", "hOld", path="COURSE/Unit 7 - Handout")
    new = _doc("new-id", "Unit 7 - Handout", "hNew", path="COURSE/Unit 7 - Handout")
    state = SyncState(pairings={"gone.pdf": Pairing("hX", "missing", "fp")})
    text = format_report(build_report([old, new], state))
    assert "Unit 7 - Handout" in text
    assert "old-id" in text and "new-id" in text
    assert "gone.pdf" in text


def test_format_report_clean_state_says_so():
    text = format_report(build_report([_doc("d1", "a", "hA", path="a")], SyncState()))
    assert "no problems" in text.lower()


def test_report_to_dict_is_json_serialisable():
    import json

    docs = [_doc("d1", "a", "hSame", path="a"), _doc("d2", "b", "hSame", path="b")]
    state = SyncState(pairings={"gone.pdf": Pairing("hX", "missing", "")})
    payload = report_to_dict(build_report(docs, state))
    assert json.loads(json.dumps(payload))["duplicate_payloads"][0]["key"] == "hSame"


def test_trashed_docs_are_excluded():
    trashed = _doc("d1", "a", "hA", path="a", parent="trash")
    live = _doc("d2", "a", "hB", path="a")
    report = build_report([trashed, live], SyncState())
    assert report.duplicate_targets == []
    assert report.total_device_docs == 1
