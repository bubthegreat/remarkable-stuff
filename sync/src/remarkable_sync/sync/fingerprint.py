"""Content fingerprint that survives metadata-only rewrites.

Raw sha256 is the right identity for "are these the same bytes", but it is the
wrong identity for "is this the same document". Tools that regenerate a PDF on
every run (the live case: ReportLab stamping a fresh ``/CreationDate`` and a new
``/ID`` each time) emit new bytes for an unchanged document. Push then sees a
changed file, and because the reMarkable ingest endpoint can only *create* — no
replace-payload, no delete — every regeneration leaves an extra duplicate on the
device, unbounded.

So push compares a fingerprint of the *rendered content* instead: page geometry,
page content streams, embedded image streams, and annotations. Excluded by
construction: the ``/Info`` dictionary (dates, producer, title), the trailer
``/ID``, and xref byte offsets — everything a regeneration perturbs without
changing what the document says.

Anything that cannot be parsed with confidence falls back to the raw hash, so a
corrupt, encrypted, or non-PDF file behaves exactly as it did before this module
existed. Failing back to the raw hash is the safe direction: it can cause a
redundant push, never a silently skipped real edit.
"""
from __future__ import annotations

import hashlib
import logging
from pathlib import Path

log = logging.getLogger(__name__)

# Bump when the hashing scheme changes, so old cached fingerprints are not
# compared against new ones.
_SCHEME = b"rmsync-pdf-fp-v2"

# Above this size, skip fingerprinting rather than hold the file in memory. Such a
# file falls back to its raw hash, i.e. exactly the pre-fingerprint behaviour.
MAX_FINGERPRINT_BYTES = 128 * 1024 * 1024


def _digest_pdf(path: Path) -> str:
    import pymupdf

    size = path.stat().st_size
    if size > MAX_FINGERPRINT_BYTES:
        raise ValueError(f"{size} bytes exceeds the fingerprint size cap")
    # One sequential read, then parse from memory. Letting MuPDF read the path
    # directly costs many small random reads, which is brutal on a network or
    # drvfs-backed Drive mount.
    data = path.read_bytes()
    # MuPDF happily repairs a truncated PDF and yields pages from it.
    # Fingerprinting a partial file is unsafe: if the recovered content happened to
    # hash the same as the complete file, the complete version would then look
    # "already synced" and never push. Requiring the trailer keeps that impossible
    # rather than merely unlikely.
    if b"%%EOF" not in data[-1024:]:
        raise ValueError("no %%EOF trailer; treating as incomplete")

    h = hashlib.sha256()
    h.update(_SCHEME)
    with pymupdf.open(stream=data, filetype="pdf") as doc:
        if getattr(doc, "is_encrypted", False) or getattr(doc, "needs_pass", False):
            raise ValueError("encrypted PDF")
        if doc.page_count == 0:
            raise ValueError("no pages")

        # One object can be referenced from many pages (a shared background image,
        # a reused content stream). Hash each stream's bytes once and reuse the
        # digest per reference: same result, without re-reading the object per page.
        memo: dict[int, bytes] = {}

        def stream_digest(xref: int) -> bytes:
            digest = memo.get(xref)
            if digest is None:
                digest = hashlib.sha256(doc.xref_stream_raw(xref) or b"").digest()
                memo[xref] = digest
            return digest

        h.update(f"|pages={doc.page_count}".encode())
        for page in doc:
            # Page geometry: a reflow or resize is a real content change.
            h.update(f"|rect={page.rect}|rot={page.rotation}".encode())
            for xref in page.get_contents():
                h.update(b"|c")
                h.update(stream_digest(xref))
            for img in page.get_images(full=True):
                h.update(b"|i")
                h.update(stream_digest(img[0]))
            # Annotations live outside the content stream, so hash them too. Their
            # own /M timestamps ride along, which can only cause a redundant push —
            # never a missed edit.
            for annot_xref, *_rest in page.annot_xrefs():
                h.update(b"|a")
                h.update((doc.xref_object(annot_xref) or "").encode())
    return h.hexdigest()


def payload_fingerprint(abs_path: Path | str, raw_hash: str) -> str:
    """Return a content fingerprint for ``abs_path``, or ``raw_hash`` if unsure.

    ``raw_hash`` is the file's plain sha256, used verbatim for non-PDFs and as
    the fallback whenever the PDF cannot be parsed. Never raises.
    """
    path = Path(abs_path)
    if path.suffix.lower() != ".pdf":
        return raw_hash
    try:
        return _digest_pdf(path)
    except Exception as exc:  # noqa: BLE001 - any parse failure degrades to raw bytes
        log.debug("fingerprint fallback for %s: %s", path, exc)
        return raw_hash
