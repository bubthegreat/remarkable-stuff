import hashlib

from remarkable_sync.sync.drive_scan import scan_drive
from remarkable_sync.sync.state import CacheEntry, SyncState


def _write(p, data=b"data"):
    p.parent.mkdir(parents=True, exist_ok=True)
    p.write_bytes(data)


def test_scan_finds_pdf_epub_and_skips_others_and_excluded(tmp_path):
    root = tmp_path / "remarkable"
    _write(root / "a.pdf")
    _write(root / "Books" / "b.epub")
    _write(root / "notes.txt")            # ignored (ext)
    _write(root / "deleted" / "old.pdf")  # excluded dir
    _write(root / ".rmsync" / "state.json")  # excluded dir
    files = scan_drive(root, SyncState())
    rels = sorted(f.rel_path for f in files)
    assert rels == ["Books/b.epub", "a.pdf"]


def test_scan_hashes_content_and_populates_cache(tmp_path):
    root = tmp_path / "remarkable"
    _write(root / "a.pdf", b"hello")
    state = SyncState()
    files = scan_drive(root, state)
    assert files[0].content_hash == hashlib.sha256(b"hello").hexdigest()
    assert "a.pdf" in state.perf_cache


def test_scan_reuses_cache_when_size_mtime_match(tmp_path):
    root = tmp_path / "remarkable"
    p = root / "a.pdf"
    _write(p, b"hello")
    st = p.stat()
    state = SyncState(
        perf_cache={"a.pdf": CacheEntry(st.st_size, st.st_mtime, "CACHED", "CACHED_FP")}
    )
    files = scan_drive(root, state)
    assert files[0].content_hash == "CACHED"  # not re-hashed
    assert files[0].payload_fp == "CACHED_FP"


def test_scan_recomputes_when_cached_entry_predates_fingerprints(tmp_path):
    # A state.json written before fingerprints existed has no payload_fp. Reusing
    # it would leave the pairing un-upgradable, so treat it as a cache miss.
    root = tmp_path / "remarkable"
    p = root / "a.pdf"
    _write(p, b"hello")
    st = p.stat()
    state = SyncState(perf_cache={"a.pdf": CacheEntry(st.st_size, st.st_mtime, "STALE")})
    files = scan_drive(root, state)
    assert files[0].content_hash == hashlib.sha256(b"hello").hexdigest()
    assert files[0].payload_fp
    assert state.perf_cache["a.pdf"].payload_fp == files[0].payload_fp


def test_scan_sets_payload_fp_for_non_pdf_to_raw_hash(tmp_path):
    root = tmp_path / "remarkable"
    _write(root / "b.epub", b"PKzip")
    files = scan_drive(root, SyncState())
    assert files[0].payload_fp == files[0].content_hash


def test_scan_fingerprint_ignores_pdf_metadata_rewrite(tmp_path):
    import pymupdf

    def write_pdf(root, date):
        doc = pymupdf.open()
        doc.new_page().insert_text((72, 72), "same content")
        doc.set_metadata({"creationDate": date, "modDate": date})
        (root / "doc.pdf").parent.mkdir(parents=True, exist_ok=True)
        (root / "doc.pdf").write_bytes(doc.tobytes())
        doc.close()

    a, b = tmp_path / "ra", tmp_path / "rb"
    a.mkdir()
    b.mkdir()
    write_pdf(a, "D:20200101000000Z")
    write_pdf(b, "D:20260729165221Z")
    fa = scan_drive(a, SyncState())[0]
    fb = scan_drive(b, SyncState())[0]
    assert fa.content_hash != fb.content_hash
    assert fa.payload_fp == fb.payload_fp


def test_scan_excludes_trash_dir(tmp_path):
    from remarkable_sync.sync.drive_scan import scan_drive
    from remarkable_sync.sync.state import SyncState

    (tmp_path / "trash").mkdir()
    (tmp_path / "trash" / "gone.pdf").write_bytes(b"%PDF")
    (tmp_path / "keep.pdf").write_bytes(b"%PDF")
    rels = {f.rel_path for f in scan_drive(tmp_path, SyncState())}
    assert "keep.pdf" in rels
    assert "trash/gone.pdf" not in rels
