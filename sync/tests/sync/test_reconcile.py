from remarkable_sync.remarkable.tree import Document
from remarkable_sync.sync.drive_scan import DriveFile
from remarkable_sync.sync.reconcile import establish_pairings, reconcile
from remarkable_sync.sync.state import Pairing, SyncState


def _dev(id, h, name="D", path=None):
    return Document(id=id, name=name, parent=None, doc_type="DocumentType",
                    file_type="pdf", deleted=False, entry_hash="e",
                    payload_hash=h, payload_name=f"{id}.pdf",
                    path=path if path is not None else name)


def _df(rel, h, fp=None):
    return DriveFile(rel_path=rel, abs_path="/x/" + rel, size=1, mtime=1.0, content_hash=h,
                     payload_fp=fp if fp is not None else h)


def test_new_drive_file_is_pushed():
    res = reconcile([_dev("d1", "onDevice")], [_df("new.pdf", "brandNew")], SyncState(), now=0.0)
    assert [p.rel_path for p in res.pushes] == ["new.pdf"]


def test_file_already_on_device_is_not_pushed():
    res = reconcile([_dev("d1", "hMatch")], [_df("D.pdf", "hMatch")], SyncState(), now=0.0)
    assert res.pushes == []


def test_same_content_at_different_drive_path_is_pushed():
    # Device holds the content at root; the Drive copy lives in a subfolder.
    # Path-aware dedup: content elsewhere on the device must not block the push.
    dev = _dev("d1", "hSame", name="paper", path="paper")
    res = reconcile([dev], [_df("Study/topic/paper.pdf", "hSame")], SyncState(), now=0.0)
    assert [p.rel_path for p in res.pushes] == ["Study/topic/paper.pdf"]


def test_same_content_at_matching_drive_path_is_skipped():
    dev = _dev("d1", "hSame", name="a", path="Books/a")
    res = reconcile([dev], [_df("Books/a.pdf", "hSame")], SyncState(), now=0.0)
    assert res.pushes == []


def test_matching_path_skip_survives_sanitization():
    # Device folder name carries a Windows-illegal ':'; the Drive rel is the
    # sanitized form written by down-sync.
    dev = _dev("d1", "hSame", name="x", path="COURSE:101/x")
    res = reconcile([dev], [_df("COURSE_101/x.pdf", "hSame")], SyncState(), now=0.0)
    assert res.pushes == []


def test_suffixed_disambiguated_rel_is_skipped():
    # Two distinct-content docs sharing a name are down-synced with ` (hash8)`
    # suffixes; those rels must still count as "on device at this path".
    d1 = _dev("d1", "hAAAAAAA1", name="Book", path="Book")
    d2 = _dev("d2", "hBBBBBBB2", name="Book", path="Book")
    files = [_df("Book (hAAAAAAA).pdf", "hAAAAAAA1"), _df("Book (hBBBBBBB).pdf", "hBBBBBBB2")]
    res = reconcile([d1, d2], files, SyncState(), now=0.0)
    assert res.pushes == []


def test_unpaired_copy_at_new_path_pushes_despite_paired_copy_elsewhere():
    # The live-bug fix: the doc's own mirror (root copy) is paired; a NEW
    # unpaired copy the user placed in a subfolder must push.
    dev = _dev("d1", "hSame", name="paper", path="paper")
    st = SyncState(pairings={"paper.pdf": Pairing("hSame", "d1")})
    files = [_df("paper.pdf", "hSame"), _df("Study/topic/paper.pdf", "hSame")]
    establish_pairings(st, [dev], files)
    assert "Study/topic/paper.pdf" not in st.pairings
    res = reconcile([dev], files, st, now=0.0)
    assert [p.rel_path for p in res.pushes] == ["Study/topic/paper.pdf"]


def test_cross_path_pairing_is_kept_and_not_re_pushed():
    # A Drive copy left behind by a device-side move keeps its pairing: pushing
    # it again would duplicate the doc on the device. This guards against a
    # duplicate storm across a reorganized library.
    dev = _dev("d1", "hSame", name="paper", path="Reading/Novels/paper")
    st = SyncState(pairings={"paper.pdf": Pairing("hSame", "d1")})
    files = [_df("paper.pdf", "hSame"), _df("Reading/Novels/paper.pdf", "hSame")]
    establish_pairings(st, [dev], files)
    assert st.pairings["paper.pdf"] == Pairing("hSame", "d1")
    res = reconcile([dev], files, st, now=0.0)
    assert res.pushes == []


def test_establish_pairings_prefers_path_matching_doc():
    root_doc = _dev("d-root", "hSame", name="a", path="a")
    sub_doc = _dev("d-sub", "hSame", name="a", path="Books/a")
    st = SyncState()
    establish_pairings(st, [root_doc, sub_doc], [_df("Books/a.pdf", "hSame")])
    assert st.pairings["Books/a.pdf"] == Pairing("hSame", "d-sub", "hSame")


def test_establish_pairings_leaves_cross_path_match_unpaired():
    dev = _dev("d1", "hSame", name="a", path="a")
    st = SyncState()
    establish_pairings(st, [dev], [_df("Books/a.pdf", "hSame")])
    assert "Books/a.pdf" not in st.pairings


def test_tombstone_blocks_other_path_copy():
    # Tombstones stay global: content deleted from the whole device must not be
    # resurrected via a same-content copy at another Drive path.
    st = SyncState(tombstones={"hDead": 0.0})
    res = reconcile([], [_df("Other/z.pdf", "hDead")], st, now=100.0)
    assert res.pushes == []


def test_tombstoned_content_is_not_pushed():
    st = SyncState(tombstones={"hDead": 0.0})
    res = reconcile([_dev("d1", "onDev")], [_df("z.pdf", "hDead")], st, now=100.0)
    assert res.pushes == []  # tombstone blocks resurrection


def test_tombstone_skip_is_reported():
    st = SyncState(tombstones={"hDead": 0.0})
    res = reconcile([_dev("d1", "onDev")], [_df("z.pdf", "hDead")], st, now=100.0)
    assert res.tombstone_skips == ["z.pdf"]


def test_no_tombstone_skips_for_normal_push():
    res = reconcile([_dev("d1", "onDevice")], [_df("new.pdf", "brandNew")], SyncState(), now=0.0)
    assert res.tombstone_skips == []


def test_device_deletion_is_quarantined():
    # pairing existed; device no longer has doc-gone NOR its content; file still in Drive
    st = SyncState(pairings={"a.pdf": Pairing("hA", "doc-gone")})
    res = reconcile([_dev("d-other", "hOther")], [_df("a.pdf", "hA")], st, now=0.0)
    assert [(q.rel_path, q.content_hash) for q in res.quarantines] == [("a.pdf", "hA")]
    assert res.pushes == []


def test_not_quarantined_when_content_still_on_device_via_duplicate():
    # doc-gone removed, but another device doc still holds the same content hA
    st = SyncState(pairings={"a.pdf": Pairing("hA", "doc-gone")})
    res = reconcile([_dev("d-dup", "hA")], [_df("a.pdf", "hA")], st, now=0.0)
    assert res.quarantines == []
    assert res.pushes == []  # content still on device -> nothing to do


def test_establish_pairings_tracks_down_synced_files():
    st = SyncState()
    establish_pairings(st, [_dev("d1", "hX", name="a", path="Books/a")], [_df("Books/a.pdf", "hX")])
    assert st.pairings["Books/a.pdf"] == Pairing("hX", "d1", "hX")


def test_already_paired_file_not_re_pushed_even_with_stale_manifest():
    # file was pushed last run (pairing recorded); device manifest here is stale
    # (doesn't list its hash) — must not be pushed again.
    st = SyncState(pairings={"new.pdf": Pairing("hNew", "doc-just-pushed")})
    res = reconcile([_dev("d1", "hOther")], [_df("new.pdf", "hNew")], st, now=0.0)
    assert res.pushes == []


def test_changed_drive_file_is_pushed_despite_old_pairing():
    # same path, new content hash AND new fingerprint -> a real Drive-side edit
    st = SyncState(pairings={"a.pdf": Pairing("hOld", "doc-1", "fpOld")})
    res = reconcile([_dev("d-other", "hZ")], [_df("a.pdf", "hNewEdit", "fpNew")], st, now=0.0)
    assert [p.rel_path for p in res.pushes] == ["a.pdf"]


def test_metadata_only_rewrite_is_not_re_pushed():
    # The live duplicate bug: a regenerating source (ReportLab stamping a fresh
    # /CreationDate) changes the bytes but not the document. Pushing would create
    # a second device doc, because the device API cannot replace a payload.
    st = SyncState(pairings={"a.pdf": Pairing("hOld", "doc-1", "fpSame")})
    res = reconcile([_dev("d-other", "hZ")], [_df("a.pdf", "hNewBytes", "fpSame")], st, now=0.0)
    assert res.pushes == []
    assert res.rehashes == [("a.pdf", Pairing("hNewBytes", "doc-1", "fpSame"))]


def test_metadata_only_rewrite_keeps_the_existing_device_doc_id():
    st = SyncState(pairings={"a.pdf": Pairing("hOld", "doc-original", "fpSame")})
    res = reconcile([_dev("d-other", "hZ")], [_df("a.pdf", "hNewBytes", "fpSame")], st, now=0.0)
    assert res.rehashes[0][1].device_doc_id == "doc-original"


def test_legacy_pairing_without_fp_is_backfilled_not_pushed():
    # Pre-upgrade state.json has no payload_fp. The unchanged file must not push;
    # it just gains a fingerprint so the next rewrite can be recognised. Device doc
    # sits at another path here, so only the pairing (not the manifest) matches.
    dev = _dev("doc-1", "hSame", name="a", path="Other/a")
    st = SyncState(pairings={"a.pdf": Pairing("hSame", "doc-1")})
    res = reconcile([dev], [_df("a.pdf", "hSame", "fpNew")], st, now=0.0)
    assert res.pushes == []
    # Nothing was rewritten, so this is a backfill, not a metadata-churn skip.
    assert res.rehashes == []
    assert res.fingerprint_backfills == [("a.pdf", Pairing("hSame", "doc-1", "fpNew"))]
    assert res.pairing_updates() == [("a.pdf", Pairing("hSame", "doc-1", "fpNew"))]


def test_common_case_gets_its_fingerprint_from_establish_pairings():
    # When the device holds the content at the mirrored path, reconcile short-
    # circuits before the pairing check — establish_pairings is what records the
    # fingerprint for those files, so the two together leave no pairing un-upgraded.
    dev = _dev("d1", "hSame", name="a", path="Books/a")
    files = [_df("Books/a.pdf", "hSame", "fpX")]
    st = SyncState(pairings={"Books/a.pdf": Pairing("hSame", "d1")})  # legacy: no fp
    establish_pairings(st, [dev], files)
    assert st.pairings["Books/a.pdf"].payload_fp == "fpX"
    assert reconcile([dev], files, st, now=0.0).pushes == []


def test_legacy_pairing_with_changed_bytes_still_pushes():
    # No stored fingerprint means we cannot tell metadata churn from a real edit.
    # Pushing is the safe direction: a redundant copy beats a silently lost edit.
    st = SyncState(pairings={"a.pdf": Pairing("hOld", "doc-1")})
    res = reconcile([_dev("d-other", "hZ")], [_df("a.pdf", "hNew", "fpNew")], st, now=0.0)
    assert [p.rel_path for p in res.pushes] == ["a.pdf"]


def test_no_rehash_when_nothing_changed():
    st = SyncState(pairings={"a.pdf": Pairing("hSame", "doc-1", "fpSame")})
    res = reconcile([_dev("d-other", "hZ")], [_df("a.pdf", "hSame", "fpSame")], st, now=0.0)
    assert res.pushes == [] and res.rehashes == []
    assert res.fingerprint_backfills == []


def test_metadata_rewrite_is_not_counted_as_a_backfill():
    st = SyncState(pairings={"a.pdf": Pairing("hOld", "doc-1", "fpSame")})
    res = reconcile([_dev("d-other", "hZ")], [_df("a.pdf", "hNewBytes", "fpSame")], st, now=0.0)
    assert len(res.rehashes) == 1
    assert res.fingerprint_backfills == []


def test_reconcile_does_not_mutate_state():
    # reconcile is pure; applying rehashes is sync_up's job.
    st = SyncState(pairings={"a.pdf": Pairing("hOld", "doc-1", "fpSame")})
    reconcile([_dev("d-other", "hZ")], [_df("a.pdf", "hNewBytes", "fpSame")], st, now=0.0)
    assert st.pairings["a.pdf"] == Pairing("hOld", "doc-1", "fpSame")


def test_fingerprint_match_does_not_resurrect_a_trashed_doc():
    trashed = Document(id="d1", name="a", parent="trash", doc_type="DocumentType",
                       file_type="pdf", deleted=False, entry_hash="e",
                       payload_hash="pdev", payload_name="a.pdf", path="a")
    st = SyncState(pairings={"a.pdf": Pairing("hOld", "d1", "fpSame")})
    res = reconcile([trashed], [_df("a.pdf", "hNewBytes", "fpSame")], st, now=0.0)
    assert res.pushes == [] and res.rehashes == []


def test_tombstone_still_wins_over_fingerprint_match():
    st = SyncState(pairings={"a.pdf": Pairing("hOld", "doc-1", "fpSame")},
                   tombstones={"hNewBytes": 0.0})
    res = reconcile([_dev("d-other", "hZ")], [_df("a.pdf", "hNewBytes", "fpSame")], st, now=10.0)
    assert res.pushes == [] and res.rehashes == []
    assert res.tombstone_skips == ["a.pdf"]


def test_establish_pairings_records_the_fingerprint():
    st = SyncState()
    establish_pairings(st, [_dev("d1", "hX", name="a", path="Books/a")],
                       [_df("Books/a.pdf", "hX", "fpX")])
    assert st.pairings["Books/a.pdf"] == Pairing("hX", "d1", "fpX")


def test_trashed_device_doc_is_not_pushed_back(tmp_path):
    from remarkable_sync.remarkable.tree import Document
    from remarkable_sync.sync.drive_scan import DriveFile
    from remarkable_sync.sync.state import Pairing, SyncState
    from remarkable_sync.sync.reconcile import reconcile

    trashed = Document(id="d1", name="a", parent="trash", doc_type="DocumentType",
                       file_type="pdf", deleted=False, entry_hash="e",
                       payload_hash="pdev", payload_name="a.pdf", path="a")
    drive_file = DriveFile("a.pdf", str(tmp_path / "a.pdf"), 1, 1.0, "hDriveEdited")
    state = SyncState(pairings={"a.pdf": Pairing("hDrive", "d1")})  # stale hash, differs from drive_file
    result = reconcile([trashed], [drive_file], state, now=0.0)
    # Its device doc is trashed -> must NOT be pushed up (would resurrect it).
    assert drive_file not in result.pushes
    assert result.pushes == []


def test_changed_paired_file_pushes_and_supersedes_old_device_doc():
    # A real Drive-side edit: new hash AND new fingerprint. The push replaces the
    # doc, so the old device doc must be reported for trashing.
    st = SyncState(pairings={"a.pdf": Pairing("hOld", "d-old", "fpOld")})
    dev = _dev("d-old", "hOld", name="a", path="a")
    res = reconcile([dev], [_df("a.pdf", "hNew", "fpNew")], st, now=0.0)
    assert [p.rel_path for p in res.pushes] == ["a.pdf"]
    assert res.supersessions == {"a.pdf": "d-old"}


def test_changed_file_whose_old_doc_is_gone_pushes_without_supersession():
    st = SyncState(pairings={"a.pdf": Pairing("hOld", "d-gone", "fpOld")})
    res = reconcile([_dev("d-other", "hZ")], [_df("a.pdf", "hNew", "fpNew")], st, now=0.0)
    assert [p.rel_path for p in res.pushes] == ["a.pdf"]
    assert res.supersessions == {}


def test_new_unpaired_file_has_no_supersession():
    res = reconcile([_dev("d1", "hOnDev")], [_df("new.pdf", "hNew")], SyncState(), now=0.0)
    assert [p.rel_path for p in res.pushes] == ["new.pdf"]
    assert res.supersessions == {}


def test_fingerprint_rehash_does_not_supersede():
    # Regenerating source (same fingerprint, new bytes): the device doc is kept,
    # so nothing may be trashed.
    st = SyncState(pairings={"a.pdf": Pairing("hOld", "d-old", "fpSame")})
    dev = _dev("d-old", "hOld", name="a", path="a")
    res = reconcile([dev], [_df("a.pdf", "hNewBytes", "fpSame")], st, now=0.0)
    assert res.pushes == []
    assert res.supersessions == {}
