"""Live-sync watch mode: cheaply poll for changes, full-sync only when needed.

A full sync walks the whole device (~minutes), far too heavy to run every 30s.
Instead each tick does two cheap checks — the device root hash (one request; it
changes whenever anything on the device changes) and a stat-only snapshot of the
Drive folder — and only triggers a full sync when either side actually changed.
"""
from __future__ import annotations

from dataclasses import dataclass, field
from pathlib import Path

from remarkable_sync.sync.convert import PUSH_SOURCE_EXTS
from remarkable_sync.sync.state import STATE_DIRNAME

_EXCLUDED_TOP = {"deleted", "trash", STATE_DIRNAME}


@dataclass
class PollState:
    root_hash: str | None = None
    snapshot: dict[str, float] = field(default_factory=dict)


def snapshot_drive(root_folder: Path) -> dict[str, float]:
    """Cheap stat-only snapshot: {rel_path: mtime} for eligible Drive files."""
    root = Path(root_folder)
    out: dict[str, float] = {}
    for path in root.rglob("*"):
        if not path.is_file():
            continue
        rel = path.relative_to(root)
        if rel.parts and rel.parts[0] in _EXCLUDED_TOP:
            continue
        if path.suffix.lower() not in PUSH_SOURCE_EXTS:
            continue
        out[rel.as_posix()] = path.stat().st_mtime
    return out


def detect_changes(current_root_hash: str, current_snapshot: dict[str, float], prev: PollState) -> bool:
    """True if the device root hash or the Drive snapshot differs from last tick."""
    return current_root_hash != prev.root_hash or current_snapshot != prev.snapshot


# Clock skew allowance: Drive mtimes come from the Windows side of the mount, so a
# timestamp slightly ahead of ours is normal. Anything further ahead than this is
# treated as settled rather than deferring the push forever.
_MAX_FUTURE_SKEW = 60.0


def unsettled_rels(snapshot: dict[str, float], *, now: float, settle: float) -> list[str]:
    """Rels modified too recently to be considered finished being written.

    A push reads a file's bytes some time after the scan hashed it. When an
    external generator is mid-rewrite, that window can yield a partial payload —
    and since the device API cannot replace a payload, a bad upload is permanent.
    Waiting one tick for the file to go quiet costs nothing and avoids the race.

    ``settle <= 0`` disables the check.
    """
    if settle <= 0:
        return []
    return [
        rel for rel, mtime in snapshot.items()
        if now - settle < mtime <= now + _MAX_FUTURE_SKEW
    ]
