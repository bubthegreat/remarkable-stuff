"""Fingerprint must ignore metadata-only PDF rewrites but catch real edits.

Regenerating tools (the live case: ReportLab writing a fresh /CreationDate every
run) produce new bytes for an unchanged document. Raw sha256 sees a new file and
push creates a *duplicate* device doc, because the reMarkable API has no
replace-payload call. The fingerprint is what breaks that loop.
"""
from __future__ import annotations

import hashlib

import pymupdf
import pytest

from remarkable_sync.sync.fingerprint import payload_fingerprint

RAW = "raw-sha256-sentinel"


def _pdf(tmp_path, name, *, text="hello world", date="D:20200101000000Z"):
    doc = pymupdf.open()
    page = doc.new_page()
    page.insert_text((72, 72), text)
    doc.set_metadata({"creationDate": date, "modDate": date, "title": "t"})
    path = tmp_path / name
    path.write_bytes(doc.tobytes())
    doc.close()
    return path


def test_metadata_only_rewrite_has_same_fingerprint(tmp_path):
    a = _pdf(tmp_path, "a.pdf", date="D:20200101000000Z")
    b = _pdf(tmp_path, "b.pdf", date="D:20260729165221Z")
    assert a.read_bytes() != b.read_bytes(), "fixture must differ in raw bytes"
    assert payload_fingerprint(a, RAW) == payload_fingerprint(b, RAW)


def test_changed_text_has_different_fingerprint(tmp_path):
    a = _pdf(tmp_path, "a.pdf", text="hello world")
    b = _pdf(tmp_path, "b.pdf", text="hello worlds")
    assert payload_fingerprint(a, RAW) != payload_fingerprint(b, RAW)


def test_fingerprint_is_not_the_raw_hash_for_a_readable_pdf(tmp_path):
    assert payload_fingerprint(_pdf(tmp_path, "a.pdf"), RAW) != RAW


def test_fingerprint_is_stable_across_calls(tmp_path):
    a = _pdf(tmp_path, "a.pdf")
    assert payload_fingerprint(a, RAW) == payload_fingerprint(a, RAW)


def test_extra_page_changes_fingerprint(tmp_path):
    a = _pdf(tmp_path, "a.pdf")
    doc = pymupdf.open(a)
    doc.new_page()
    b = tmp_path / "b.pdf"
    b.write_bytes(doc.tobytes())
    doc.close()
    assert payload_fingerprint(a, RAW) != payload_fingerprint(b, RAW)


def test_embedded_image_change_is_detected(tmp_path):
    def with_image(name, colour):
        doc = pymupdf.open()
        page = doc.new_page()
        pix = pymupdf.Pixmap(pymupdf.csRGB, pymupdf.IRect(0, 0, 8, 8))
        pix.set_rect(pix.irect, colour)
        page.insert_image(pymupdf.Rect(0, 0, 40, 40), pixmap=pix)
        path = tmp_path / name
        path.write_bytes(doc.tobytes())
        doc.close()
        return path

    assert payload_fingerprint(with_image("r.pdf", (255, 0, 0)), RAW) != \
        payload_fingerprint(with_image("g.pdf", (0, 255, 0)), RAW)


@pytest.mark.parametrize("name,content", [
    ("notes.md", b"# hi"),
    ("pic.png", b"\x89PNG\r\n\x1a\n rest"),
    ("book.epub", b"PKzip"),
])
def test_non_pdf_returns_raw_hash(tmp_path, name, content):
    path = tmp_path / name
    path.write_bytes(content)
    assert payload_fingerprint(path, RAW) == RAW


def test_corrupt_pdf_falls_back_to_raw_hash(tmp_path):
    path = tmp_path / "broken.pdf"
    path.write_bytes(b"%PDF-1.4\nthis is not a real pdf")
    assert payload_fingerprint(path, RAW) == RAW


def test_truncated_pdf_falls_back_to_raw_hash(tmp_path):
    good = _pdf(tmp_path, "good.pdf")
    path = tmp_path / "cut.pdf"
    path.write_bytes(good.read_bytes()[: len(good.read_bytes()) // 2])
    assert payload_fingerprint(path, RAW) == RAW


def test_empty_pdf_falls_back_to_raw_hash(tmp_path):
    path = tmp_path / "empty.pdf"
    path.write_bytes(b"")
    assert payload_fingerprint(path, RAW) == RAW


def test_missing_file_falls_back_to_raw_hash(tmp_path):
    assert payload_fingerprint(tmp_path / "nope.pdf", RAW) == RAW


def test_encrypted_pdf_falls_back_to_raw_hash(tmp_path):
    doc = pymupdf.open()
    doc.new_page().insert_text((72, 72), "secret")
    path = tmp_path / "enc.pdf"
    path.write_bytes(doc.tobytes(encryption=pymupdf.PDF_ENCRYPT_AES_256,
                                 owner_pw="o", user_pw="u"))
    doc.close()
    assert payload_fingerprint(path, RAW) == RAW


def test_each_stream_is_read_only_once(tmp_path):
    # A shared object (background image, reused content stream) is referenced from
    # every page. Re-reading it per page made a real scan read ~25 GB off a slow
    # Drive mount, so each xref must be fetched exactly once.
    doc = pymupdf.open()
    pix = pymupdf.Pixmap(pymupdf.csRGB, pymupdf.IRect(0, 0, 16, 16))
    pix.set_rect(pix.irect, (10, 20, 30))
    xref = 0
    for _ in range(25):
        page = doc.new_page()
        # Reuse the same embedded image object across pages.
        xref = page.insert_image(pymupdf.Rect(0, 0, 50, 50), pixmap=pix, xref=xref)
    path = tmp_path / "many.pdf"
    path.write_bytes(doc.tobytes())
    doc.close()

    calls: list[int] = []
    original = pymupdf.Document.xref_stream_raw

    def counting(self, xref_num, *a, **kw):
        calls.append(xref_num)
        return original(self, xref_num, *a, **kw)

    pymupdf.Document.xref_stream_raw = counting
    try:
        assert payload_fingerprint(path, RAW) != RAW
    finally:
        pymupdf.Document.xref_stream_raw = original

    assert len(calls) == len(set(calls)), f"re-read xrefs: {calls}"


def test_oversized_pdf_falls_back_to_raw_hash(tmp_path, monkeypatch):
    monkeypatch.setattr("remarkable_sync.sync.fingerprint.MAX_FINGERPRINT_BYTES", 10)
    assert payload_fingerprint(_pdf(tmp_path, "big.pdf"), RAW) == RAW


def test_fingerprint_differs_from_sha256_of_file(tmp_path):
    # Guard against a lazy implementation that just re-hashes the bytes.
    a = _pdf(tmp_path, "a.pdf")
    assert payload_fingerprint(a, RAW) != hashlib.sha256(a.read_bytes()).hexdigest()
