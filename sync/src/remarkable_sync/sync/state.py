"""Persistent sync state stored inside the Drive folder (remarkable/.rmsync/).

Three parts with different durability: a disposable perf cache (path -> size/
mtime/hash) to avoid re-hashing; reconstructable path->device pairings; and the
only non-reconstructable part, content-hash tombstones marking deletions so the
push scan never resurrects them. Stored in Drive so Google Drive's version
history can recover it; written atomically with a .bak fallback.
"""
from __future__ import annotations

import json
import logging
from dataclasses import asdict, dataclass, field
from pathlib import Path

log = logging.getLogger(__name__)

STATE_DIRNAME = ".rmsync"
STATE_FILENAME = "state.json"
TOMBSTONE_TTL_DAYS = 10


@dataclass
class CacheEntry:
    size: int
    mtime: float
    content_hash: str
    # Content fingerprint (see sync/fingerprint.py). Empty means the entry was
    # written before fingerprints existed, which scan_drive treats as a miss.
    payload_fp: str = ""


@dataclass
class Pairing:
    content_hash: str
    device_doc_id: str
    # Fingerprint of the content that was pushed. Lets push tell a metadata-only
    # rewrite (same document, new bytes) from a real edit, so a regenerating
    # source stops creating a duplicate device doc every run. Empty on pairings
    # written before fingerprints existed; backfilled on the next run.
    payload_fp: str = ""


@dataclass
class SyncState:
    perf_cache: dict[str, CacheEntry] = field(default_factory=dict)
    pairings: dict[str, Pairing] = field(default_factory=dict)
    tombstones: dict[str, float] = field(default_factory=dict)
    # doc_id -> entry_hash last rendered as an annotated PDF (re-render on change)
    rendered: dict[str, str] = field(default_factory=dict)
    # doc_id -> payload_hash of the original last written to Drive, so a
    # document whose PDF changed on the device (a diagram, a note added) is
    # fetched again instead of being skipped as already present
    fetched: dict[str, str] = field(default_factory=dict)
    # rel path -> sha256 of the .drawio last written beside a diagram's PDF
    drawio: dict[str, str] = field(default_factory=dict)

    def is_empty(self) -> bool:
        return not self.pairings and not self.perf_cache

    def is_tombstoned(self, content_hash: str, *, now: float, ttl_days: int = TOMBSTONE_TTL_DAYS) -> bool:
        ts = self.tombstones.get(content_hash)
        return ts is not None and (now - ts) <= ttl_days * 86400

    def add_tombstone(self, content_hash: str, *, now: float) -> None:
        self.tombstones[content_hash] = now

    def clear_tombstone(self, content_hash: str) -> None:
        self.tombstones.pop(content_hash, None)

    def prune_tombstones(self, *, now: float, ttl_days: int = TOMBSTONE_TTL_DAYS) -> None:
        cutoff = now - ttl_days * 86400
        self.tombstones = {h: t for h, t in self.tombstones.items() if t > cutoff}


def state_dir_for(root_folder: Path) -> Path:
    return Path(root_folder) / STATE_DIRNAME


def _deserialize(raw: dict) -> SyncState:
    return SyncState(
        perf_cache={k: CacheEntry(**v) for k, v in raw.get("perf_cache", {}).items()},
        pairings={k: Pairing(**v) for k, v in raw.get("pairings", {}).items()},
        tombstones={k: float(v) for k, v in raw.get("tombstones", {}).items()},
        rendered={k: str(v) for k, v in raw.get("rendered", {}).items()},
        fetched={k: str(v) for k, v in raw.get("fetched", {}).items()},
        drawio={k: str(v) for k, v in raw.get("drawio", {}).items()},
    )


def load_state(state_dir: Path) -> SyncState:
    primary = Path(state_dir) / STATE_FILENAME
    backup = Path(state_dir) / (STATE_FILENAME + ".bak")
    for candidate in (primary, backup):
        if candidate.exists():
            try:
                return _deserialize(json.loads(candidate.read_text()))
            except (json.JSONDecodeError, TypeError, ValueError) as exc:
                log.warning("state file %s unreadable (%s); trying fallback", candidate, exc)
    return SyncState()


def save_state(state: SyncState, state_dir: Path) -> None:
    d = Path(state_dir)
    d.mkdir(parents=True, exist_ok=True)
    primary = d / STATE_FILENAME
    backup = d / (STATE_FILENAME + ".bak")
    tmp = d / (STATE_FILENAME + ".tmp")
    payload = {
        "perf_cache": {k: asdict(v) for k, v in state.perf_cache.items()},
        "pairings": {k: asdict(v) for k, v in state.pairings.items()},
        "tombstones": state.tombstones,
        "rendered": state.rendered,
        "fetched": state.fetched,
        "drawio": state.drawio,
    }
    tmp.write_text(json.dumps(payload, indent=2))
    if primary.exists():
        primary.replace(backup)
    tmp.replace(primary)
