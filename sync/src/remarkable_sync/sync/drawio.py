"""Diagrams from the tablet's Diagrams app: a PDF with the draw.io file inside.

The app puts each diagram into the reader's library as a PDF and attaches the
editable ``.drawio`` file to it. When such a PDF reaches Drive, the ``.drawio``
is written next to it, so it can be opened in draw.io directly.

One way only: an edit to the ``.drawio`` in Drive never goes back to the
tablet. If it was edited in Drive, it is left as it is and the tablet's version
goes beside it, so neither is lost.
"""
from __future__ import annotations

import hashlib
import logging
from pathlib import Path

log = logging.getLogger(__name__)


def drawio_inside(pdf: bytes) -> bytes | None:
    """The first attached ``.drawio`` file of a PDF, or None."""
    if b"/EmbeddedFiles" not in pdf:  # cheap: most PDFs have no attachments
        return None
    import pymupdf
    try:
        with pymupdf.open(stream=pdf, filetype="pdf") as doc:
            for name in doc.embfile_names():
                if name.lower().endswith(".drawio"):
                    return doc.embfile_get(name)
    except Exception as exc:  # noqa: BLE001 - a PDF we cannot read has no diagram for us
        log.debug("no attachment read: %s", exc)
    return None


def write_drawio_beside(pdf_path: Path, pdf: bytes, written: dict[str, str], root: Path) -> str | None:
    """Write the diagram inside ``pdf`` next to ``pdf_path``; return its rel path.

    ``written`` maps rel path -> sha256 of what was last written there, so an
    edit made in Drive since then is recognised and kept.
    """
    data = drawio_inside(pdf)
    if data is None:
        return None
    target = pdf_path.with_suffix(".drawio")
    rel = target.relative_to(root).as_posix()
    if target.exists():
        current = hashlib.sha256(target.read_bytes()).hexdigest()
        if current != written.get(rel):
            target = target.with_name(f"{target.stem} (from tablet).drawio")
            rel = target.relative_to(root).as_posix()
            log.warning("%s was changed in Drive; the tablet's version goes to %s",
                        pdf_path.with_suffix(".drawio").name, target.name)
    target.write_bytes(data)
    written[rel] = hashlib.sha256(data).hexdigest()
    return rel
