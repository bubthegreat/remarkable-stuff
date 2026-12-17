"""Scan the mounted Drive `remarkable/` folder for pushable files."""
from __future__ import annotations

import hashlib
from dataclasses import dataclass
from pathlib import Path

from remarkable_sync.sync.convert import PUSH_SOURCE_EXTS
from remarkable_sync.sync.fingerprint import payload_fingerprint
from remarkable_sync.sync.state import STATE_DIRNAME, CacheEntry, SyncState

EXCLUDED_TOP = {"deleted", "trash", STATE_DIRNAME}


@dataclass
class DriveFile:
    rel_path: str
    abs_path: str
    size: int
    mtime: float
    content_hash: str
    # Content fingerprint; equals content_hash for non-PDFs and unparseable PDFs.
    payload_fp: str = ""


def _hash_file(path: Path) -> str:
    h = hashlib.sha256()
    with open(path, "rb") as fh:
        for chunk in iter(lambda: fh.read(1024 * 1024), b""):
            h.update(chunk)
    return h.hexdigest()


def scan_drive(root_folder: Path, state: SyncState) -> list[DriveFile]:
    root = Path(root_folder)
    out: list[DriveFile] = []
    for path in root.rglob("*"):
        if not path.is_file():
            continue
        rel = path.relative_to(root)
        if rel.parts and rel.parts[0] in EXCLUDED_TOP:
            continue
        if path.suffix.lower() not in PUSH_SOURCE_EXTS:
            continue
        rel_path = rel.as_posix()
        st = path.stat()
        cached = state.perf_cache.get(rel_path)
        # A cached entry with no payload_fp predates fingerprinting; recompute so
        # the pairing can be upgraded (one-time cost per file).
        if (cached and cached.size == st.st_size and cached.mtime == st.st_mtime
                and cached.payload_fp):
            content_hash = cached.content_hash
            payload_fp = cached.payload_fp
        else:
            content_hash = _hash_file(path)
            payload_fp = payload_fingerprint(path, content_hash)
            state.perf_cache[rel_path] = CacheEntry(
                st.st_size, st.st_mtime, content_hash, payload_fp
            )
        out.append(
            DriveFile(rel_path, str(path), st.st_size, st.st_mtime, content_hash, payload_fp)
        )
    return out
