"""Push executor: create device folders and upload new Drive files; quarantine
device deletions on the Drive side. Uses the pure reconciler for decisions."""
from __future__ import annotations

import logging
import posixpath
from dataclasses import dataclass, field
from pathlib import Path

from remarkable_sync.drive.filesystem import sanitize_component
from remarkable_sync.remarkable.client import MIME_EPUB, MIME_PDF
from remarkable_sync.sync.convert import convert_for_push
from remarkable_sync.sync.reconcile import establish_pairings, reconcile
from remarkable_sync.sync.state import Pairing, SyncState

log = logging.getLogger(__name__)


@dataclass
class UpStats:
    pushed: int = 0
    quarantined: int = 0
    skipped: int = 0
    failed: int = 0
    # Bytes changed but content did not: pairing re-pointed, no upload.
    refreshed: int = 0
    # Edited files whose old device doc was trashed after the replacing push.
    replaced: int = 0
    # Unchanged files whose pairing gained a fingerprint (one-time upgrade).
    fingerprinted: int = 0
    # Still being written when we got to it; retried next run.
    deferred: int = 0
    failures: dict[str, str] = field(default_factory=dict)
    needs_confirm: bool = False


def _payload_looks_complete(data: bytes, mime: str) -> bool:
    """Reject payloads that are obviously half-written.

    The device accepts whatever it is given and cannot be asked to replace a
    payload later, so a truncated upload becomes a permanent bad document plus a
    duplicate once the full file arrives. Only shapes we can check cheaply and
    without false positives are checked; anything else passes.
    """
    if mime == MIME_PDF:
        return data.startswith(b"%PDF-") and b"%%EOF" in data[-1024:]
    if mime == MIME_EPUB:
        return data.startswith(b"PK")
    return True


class _DeviceFolders:
    def __init__(self, remarkable, device_docs=()):
        self._rm = remarkable
        self._cache: dict[str, str] = {"": ""}  # rel path -> device folder id
        for d in device_docs:
            if d.is_folder and not d.is_trashed:
                key = "/".join(sanitize_component(p) for p in d.path.strip("/").split("/") if p)
                self._cache[key] = d.id

    def ensure(self, rel_path: str) -> str:
        rel_path = rel_path.strip("/")
        if rel_path in self._cache:
            return self._cache[rel_path]
        parent_rel, _, name = rel_path.rpartition("/")
        parent_id = self.ensure(parent_rel)
        folder_id = self._rm.create_folder(name, parent=parent_id)
        self._cache[rel_path] = folder_id
        return folder_id


def sync_up(remarkable, drive, root_folder_id: str, device_docs, drive_files, state: SyncState,
            *, now: float, cold: bool, confirmed: bool, dry_run: bool = False) -> UpStats:
    # Track pairings for everything currently synced (both directions), so a
    # future device deletion of a down-synced file is detectable.
    establish_pairings(state, device_docs, drive_files)
    result = reconcile(device_docs, drive_files, state, now=now)
    needs_confirm = cold and not confirmed
    stats = UpStats(needs_confirm=needs_confirm)
    # Cold-state gate: without --confirm we refuse to write, but under --dry-run
    # we still show the planned pushes/quarantines so they can be reviewed.
    if needs_confirm and not dry_run:
        log.warning(
            "cold/empty state with %d device docs and %d Drive files; refusing to "
            "auto-push. Re-run with --dry-run to review, then --confirm to proceed.",
            len(device_docs), len(drive_files),
        )
        return stats

    for rel in result.tombstone_skips:
        log.warning(
            "skipping %s: content was deleted on the device (tombstoned); "
            "run `remarkable-sync unblock '%s'` to force a re-push", rel, rel,
        )

    # Bytes changed but content did not: keep the existing device doc and re-point
    # the pairing. Pushing instead would create a duplicate, since the device API
    # has no way to replace a payload.
    prefix = "[dry-run] " if dry_run else ""
    for rel_path, pairing in result.rehashes[:20]:
        log.info("%s%s rewritten with identical content; keeping device doc %s",
                 prefix, rel_path, pairing.device_doc_id)
    if len(result.rehashes) > 20:
        log.info("... and %d more rewritten with identical content",
                 len(result.rehashes) - 20)
    if result.fingerprint_backfills:
        log.info("%srecording a content fingerprint for %d unchanged file(s) "
                 "(one-time upgrade; nothing pushed)",
                 prefix, len(result.fingerprint_backfills))
    if not dry_run:
        for rel_path, pairing in result.pairing_updates():
            state.pairings[rel_path] = pairing
    stats.refreshed = len(result.rehashes)
    stats.fingerprinted = len(result.fingerprint_backfills)

    for q in result.quarantines:
        if dry_run:
            log.info("[dry-run] would quarantine device-deleted file: %s", q.rel_path)
            continue
        moved = drive.move_to_trash(root_folder_id, q.rel_path)
        state.add_tombstone(q.content_hash, now=now)
        state.pairings.pop(q.rel_path, None)
        stats.quarantined += 1
        log.info("quarantined device deletion: %s -> %s", q.rel_path, moved or "(already gone)")

    folders = _DeviceFolders(remarkable, device_docs)
    total = len(result.pushes)
    for i, f in enumerate(result.pushes, start=1):
        parent_rel = posixpath.dirname(f.rel_path)
        filename = posixpath.basename(f.rel_path)
        old_doc_id = result.supersessions.get(f.rel_path)
        if dry_run:
            log.info("[dry-run] would push %s -> device folder '%s'", f.rel_path, parent_rel)
            if old_doc_id:
                log.info("[dry-run] would trash superseded device doc %s for %s",
                         old_doc_id, f.rel_path)
            continue
        try:
            folder_id = folders.ensure(parent_rel)
            conv = convert_for_push(Path(f.abs_path), filename)
            if not conv.data:
                raise ValueError(f"refusing to upload empty payload for {f.rel_path}")
            if not _payload_looks_complete(conv.data, conv.mime):
                raise ValueError(f"refusing to upload truncated payload for {f.rel_path}")
            # The content hash was taken during the scan; these bytes were read
            # just now. If the file moved in between, the pairing we would record
            # describes content we never sent — so defer to the next run instead.
            st = Path(f.abs_path).stat()
            if (st.st_size, st.st_mtime) != (f.size, f.mtime):
                stats.deferred += 1
                log.info("[%d/%d] deferring %s: changed while being read (still being written)",
                         i, total, f.rel_path)
                continue
            log.info("[%d/%d] pushing %s ...", i, total, f.rel_path)
            doc_id, _hash = remarkable.upload_file(conv.visible_name, conv.data, conv.mime,
                                                   parent=folder_id)
            state.pairings[f.rel_path] = Pairing(f.content_hash, doc_id, f.payload_fp)
            stats.pushed += 1
            if old_doc_id:
                # The replacing push landed; retire the superseded doc. A trash
                # failure is not a push failure — the new doc is canonical and
                # the orphan shows up in the doctor report.
                try:
                    if remarkable.trash_document(old_doc_id):
                        stats.replaced += 1
                        log.info("trashed superseded device doc %s for %s",
                                 old_doc_id, f.rel_path)
                except Exception as exc:  # noqa: BLE001 - orphan is recoverable
                    log.warning("could not trash superseded doc %s for %s: %s",
                                old_doc_id, f.rel_path, exc)
        except Exception as exc:  # noqa: BLE001 - isolate per-file failures
            stats.failed += 1
            stats.failures[f.rel_path] = str(exc)
            log.warning("[%d/%d] FAILED push %s: %s", i, total, f.rel_path, exc)

    return stats
