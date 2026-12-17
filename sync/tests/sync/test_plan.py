"""Tests for upload planning: content-hash dedup and name-collision suffixing."""

from remarkable_sync.remarkable.tree import Document
from remarkable_sync.sync.plan import plan_uploads, planned_drive_rels


def _doc(id, name, path, payload_hash, ext="pdf"):
    return Document(
        id=id, name=name, parent=None, doc_type="DocumentType", file_type=ext,
        deleted=False, entry_hash="e", payload_hash=payload_hash,
        payload_name=f"{id}.{ext}", path=path,
    )


def test_no_collision_keeps_clean_names():
    docs = [_doc("a", "One", "One", "h1"), _doc("b", "Two", "Two", "h2")]
    plans = plan_uploads(docs)
    assert {p.filename for p in plans} == {"One.pdf", "Two.pdf"}
    assert all(p.action == "write" for p in plans)


def test_same_content_same_target_collapses_to_one_write_and_a_duplicate():
    # identical content, identical name+folder -> write once, report the other
    docs = [_doc("a", "Dup", "F/Dup", "same"), _doc("b", "Dup", "F/Dup", "same")]
    plans = plan_uploads(docs)
    writes = [p for p in plans if p.action == "write"]
    dups = [p for p in plans if p.action == "duplicate"]
    assert len(writes) == 1
    assert len(dups) == 1
    assert writes[0].filename == "Dup.pdf"  # clean name kept, no suffix
    assert dups[0].note  # explains what it duplicates


def test_distinct_content_same_target_gets_suffixed():
    # different content sharing a name -> both written under disambiguated names
    docs = [_doc("aaaa1111", "Book", "Book", "hA", ext="epub"),
            _doc("bbbb2222", "Book", "Book", "hB", ext="epub")]
    plans = plan_uploads(docs)
    assert all(p.action == "write" for p in plans)
    names = {p.filename for p in plans}
    assert names == {"Book (hA).epub", "Book (hB).epub"}


def test_mixed_group_two_same_one_distinct():
    # hashes A, A, B at same target -> B distinct triggers suffixing of all;
    # the two A's share a suffix so collapse to one write + one duplicate
    docs = [
        _doc("a1", "X", "X", "AAAAAAAA"),
        _doc("a2", "X", "X", "AAAAAAAA"),
        _doc("b1", "X", "X", "BBBBBBBB"),
    ]
    plans = plan_uploads(docs)
    writes = [p for p in plans if p.action == "write"]
    dups = [p for p in plans if p.action == "duplicate"]
    assert len(writes) == 2  # one per distinct content
    assert len(dups) == 1
    assert {p.filename for p in writes} == {"X (AAAAAAAA).pdf", "X (BBBBBBBB).pdf"}


def test_same_content_different_folders_writes_both_and_notes_it():
    docs = [_doc("a", "Paper", "FolderA/Paper", "shared"),
            _doc("b", "Paper", "FolderB/Paper", "shared")]
    plans = plan_uploads(docs)
    assert all(p.action == "write" for p in plans)
    assert {p.parent_path for p in plans} == {"FolderA", "FolderB"}
    # the second occurrence is flagged as identical content elsewhere
    assert any("identical content" in p.note for p in plans)


def test_planned_drive_rels_matches_down_sync_naming():
    docs = [
        _doc("a", "x", "COURSE:101/x", "h1"),                    # sanitized folder
        _doc("bbbb1111", "Book", "Book", "hA", ext="epub"),      # suffixed pair
        _doc("cccc2222", "Book", "Book", "hB", ext="epub"),
        _doc("d", "Plain", "Plain", "h2"),                       # root, clean
    ]
    rels = planned_drive_rels(docs)
    assert rels["a"] == "COURSE_101/x.pdf"
    assert rels["bbbb1111"] == "Book (hA).epub"
    assert rels["cccc2222"] == "Book (hB).epub"
    assert rels["d"] == "Plain.pdf"


def test_planned_drive_rels_includes_duplicate_action_docs():
    # Identical content at the identical target: the duplicate doc still maps to
    # the (single) written rel.
    docs = [_doc("a", "Dup", "F/Dup", "same"), _doc("b", "Dup", "F/Dup", "same")]
    rels = planned_drive_rels(docs)
    assert rels["a"] == "F/Dup.pdf"
    assert rels["b"] == "F/Dup.pdf"


def test_plan_is_deterministic_regardless_of_input_order():
    a = _doc("aaaa1111", "Book", "Book", "hA", ext="epub")
    b = _doc("bbbb2222", "Book", "Book", "hB", ext="epub")
    p1 = {(p.parent_path, p.filename) for p in plan_uploads([a, b])}
    p2 = {(p.parent_path, p.filename) for p in plan_uploads([b, a])}
    assert p1 == p2
