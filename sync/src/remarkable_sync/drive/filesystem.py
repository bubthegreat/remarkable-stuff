"""Filesystem Drive backend: write into a locally mounted Google Drive folder.

When Google Drive for Desktop mirrors the account to a local path (e.g.
``/mnt/c/Users/<user>/My Drive`` or ``G:\\My Drive``), syncing "down" is just
writing files there; Drive for Desktop uploads them. No API, OAuth, tokens, or
rate limits. Exposes the same interface as the API backend so the sync
orchestration is transport-agnostic.
"""

from __future__ import annotations

import posixpath
from pathlib import Path

# Characters Windows forbids in file/folder names (the mount is a Windows fs).
_ILLEGAL = '<>:"/\\|?*'
_TRANSLATION = {ord(c): "_" for c in _ILLEGAL}


def sanitize_component(name: str) -> str:
    """Make a single path component safe for a Windows filesystem.

    Replaces illegal characters with ``_`` and strips trailing spaces/dots,
    which Windows also forbids at the end of a name.
    """
    cleaned = name.translate(_TRANSLATION)
    cleaned = cleaned.rstrip(" .")
    return cleaned or "_"


class FilesystemDrive:
    """Drive backend that writes into a mounted directory."""

    def __init__(self, base_dir: Path | str):
        self.base_dir = Path(base_dir)

    def resolve_root(self, folder_name: str) -> str:
        """Ensure and return the target root folder inside the mount."""
        root = self.base_dir / sanitize_component(folder_name)
        root.mkdir(parents=True, exist_ok=True)
        return str(root)

    def ensure_folder_path(self, path: str, root_id: str) -> str:
        """Create a nested folder path under root; return the leaf directory."""
        target = Path(root_id)
        for part in (p for p in path.split("/") if p):
            target = target / sanitize_component(part)
        target.mkdir(parents=True, exist_ok=True)
        return str(target)

    def exists(self, name: str, parent_id: str) -> bool:
        """True if a file with this (sanitized) name already exists under parent."""
        return (Path(parent_id) / sanitize_component(name)).exists()

    def move_within(self, root_id: str, src_rel: str, dst_rel: str) -> str:
        """Move root/src_rel to root/dst_rel, never overwriting.

        Returns the destination path, or "" if the source did not exist (no-op).
        """
        src = Path(root_id) / src_rel
        if not src.exists():
            return ""
        dest = Path(root_id) / dst_rel
        dest.parent.mkdir(parents=True, exist_ok=True)
        if dest.exists():
            stem, dot, ext = dest.name.partition(".")
            n = 1
            while dest.exists():
                dest = dest.parent / (f"{stem}-{n}{dot}{ext}" if dot else f"{stem}-{n}")
                n += 1
        src.rename(dest)
        return str(dest)

    def move_to_trash(self, root_id: str, rel_path: str) -> str:
        """Move a file under root into root/trash/<rel_path>, never overwriting."""
        return self.move_within(root_id, rel_path, posixpath.join("trash", rel_path))

    def exists_rel(self, root_id: str, rel: str) -> bool:
        """True if root/rel exists."""
        return (Path(root_id) / rel).exists()

    def write_rel(self, root_id: str, rel: str, data: bytes) -> str:
        """Write bytes to root/rel, creating parent dirs. Returns the path."""
        dest = Path(root_id) / rel
        dest.parent.mkdir(parents=True, exist_ok=True)
        dest.write_bytes(data)
        return str(dest)

    def prune_empty_dirs(self, root_id: str, rel_path: str) -> None:
        """Remove parent dirs of rel_path that are now empty, up to (not incl) root."""
        root = Path(root_id)
        d = (root / rel_path).parent
        while d != root and root in d.parents:
            try:
                d.rmdir()  # raises OSError if the dir is not empty
            except OSError:
                break
            d = d.parent

    def upload_bytes(
        self, name: str, parent_id: str, data: bytes, mime_type: str, *, skip_existing: bool = True
    ) -> tuple[str, bool]:
        """Write bytes to ``parent_id/name``. mime_type is ignored (kept for parity).

        Returns ``(path, wrote)``; when ``skip_existing`` and the file already
        exists, returns its path with ``wrote=False``.
        """
        dest = Path(parent_id) / sanitize_component(name)
        if skip_existing and dest.exists():
            return str(dest), False
        dest.write_bytes(data)
        return str(dest), True
