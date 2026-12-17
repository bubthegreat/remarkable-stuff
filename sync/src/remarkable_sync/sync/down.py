"""Device -> Drive sync: mirror reMarkable originals into a Drive folder tree.

This is the read/export direction used for validation and backup: every
document with a downloadable original (pdf/epub) is placed into a Drive folder
tree mirroring its reMarkable path. Native notebooks (no original) are skipped
here; rendering them is a later phase.

Uploads are content-hash deduplicated and name collisions disambiguated by
``plan_uploads`` (see ``plan.py``), so identical files aren't written twice and
genuinely-different files sharing a name are never silently lost. Files already
present on disk are skipped, so runs are safe to repeat.
"""

from __future__ import annotations

import hashlib
import logging
import posixpath
import threading
from concurrent.futures import ThreadPoolExecutor
from dataclasses import dataclass, field

from remarkable_sync.drive.client import MIME_BY_EXT
from remarkable_sync.drive.filesystem import FilesystemDrive, sanitize_component
from remarkable_sync.remarkable.tree import Document
from remarkable_sync.sync.drive_scan import scan_drive
from remarkable_sync.sync.drawio import write_drawio_beside
from remarkable_sync.sync.plan import PlannedUpload, plan_uploads
from remarkable_sync.sync.state import Pairing, SyncState
from remarkable_sync.sync.targets import target_location

log = logging.getLogger(__name__)

__all__ = ["SyncStats", "sync_down", "target_location"]


@dataclass
class SyncStats:
    uploaded: int = 0
    already_present: int = 0
    duplicates: int = 0
    disambiguated: int = 0
    skipped_folders: int = 0
    skipped_deleted: int = 0
    skipped_no_original: int = 0
    failed: int = 0
    failures: dict[str, str] = field(default_factory=dict)
    duplicate_notes: list[str] = field(default_factory=list)
    cross_location_notes: list[str] = field(default_factory=list)
    trashed_moved: int = 0
    trashed_downloaded: int = 0
    trashed_skipped: int = 0
    refreshed: int = 0  # changed on the device since it was last written to Drive
    kept_drive_edit: int = 0  # changed on both sides: the Drive copy was kept
    drawio: int = 0  # diagrams written beside their PDF


def sync_down(
    remarkable, drive, root_folder_id: str, documents: list[Document], *, workers: int = 4,
    render_annotations: bool = False, state: SyncState | None = None,
) -> SyncStats:
    """Download each document's original and upload it into Drive under root.

    Downloads run across a small thread pool (``workers``) to overlap network
    latency without oversaturating the reMarkable API — kept conservative, with
    429/backoff handled in the client. Per-document errors are isolated so one
    bad blob can't abort a full run. Progress is emitted through this logger.

    When ``render_annotations`` is set, a document that carries handwriting
    (`.rm` layers) over a PDF is rendered to a flattened annotated PDF and that
    is written instead of the raw original. ``rendered_state`` maps doc id ->
    last-rendered entry hash so an unchanged annotated doc is skipped and a newly
    annotated one is re-rendered.
    """
    stats = SyncStats()
    lock = threading.Lock()
    state = state if state is not None else SyncState()
    rendered_state = state.rendered
    on_disk = isinstance(drive, FilesystemDrive)  # refresh and .drawio need a mounted Drive

    def beside(dest_path: str, data: bytes) -> None:
        """A diagram's .drawio next to its PDF (filesystem only)."""
        if not on_disk or not dest_path.endswith(".pdf"):
            return
        from pathlib import Path as _Path
        with lock:  # it reads and writes state.drawio
            if write_drawio_beside(_Path(dest_path), data, state.drawio, _Path(root_folder_id)):
                stats.drawio += 1

    def stale(doc: Document, filename: str, folder_id: str) -> bool:
        """True if the Drive copy is an older version of this document, untouched in Drive.

        Only for originals this sync wrote itself (``state.fetched``), so a file
        that is in Drive for another reason is never overwritten.
        """
        if not on_disk:
            return False
        from pathlib import Path as _Path
        rel = _Path(folder_id, sanitize_component(filename)).relative_to(_Path(root_folder_id)).as_posix()
        with lock:
            before = state.fetched.get(doc.id)
            pairing = state.pairings.get(rel)
            if before is None and pairing is not None and pairing.content_hash == doc.payload_hash:
                state.fetched[doc.id] = doc.payload_hash  # learnt from a pairing: no need to read the file
        if before is None or before == doc.payload_hash or doc.id in rendered_state:
            return False
        current = hashlib.sha256((_Path(folder_id) / sanitize_component(filename)).read_bytes()).hexdigest()
        if current != before:
            with lock:
                stats.kept_drive_edit += 1
            log.warning("changed on the device and in Drive; kept the Drive copy: %s", rel)
            return False
        return True

    # Classify first (cheap, no network); only real originals get an upload plan.
    uploadable: list[Document] = []
    notebooks: list[Document] = []
    trashed: list[Document] = []
    for doc in documents:
        if doc.is_folder:
            stats.skipped_folders += 1
        elif doc.is_trashed:
            trashed.append(doc)
        elif not doc.has_original:
            if render_annotations and doc.file_type == "notebook":
                notebooks.append(doc)
            else:
                stats.skipped_no_original += 1
                log.info("skip (notebook, no original): %s", doc.path)
        else:
            uploadable.append(doc)

    plans = plan_uploads(uploadable)
    writes = [p for p in plans if p.action == "write"]
    total = len(writes)

    # Account for pure duplicates (identical content at the same target) up front.
    for p in plans:
        if p.action == "duplicate":
            stats.duplicates += 1
            note = f"{p.doc.path}: {p.note}"
            stats.duplicate_notes.append(note)
            log.info("duplicate (skipped): %s", note)

    def worker(item: tuple[int, PlannedUpload]) -> None:
        i, plan = item
        doc = plan.doc
        base_parent, base_filename = target_location(doc)
        if plan.filename != base_filename:
            with lock:
                stats.disambiguated += 1
            log.info("[%d/%d] name collision: '%s' -> '%s'", i, total, base_filename, plan.filename)
        if plan.note:
            with lock:
                stats.cross_location_notes.append(f"{plan.parent_path}/{plan.filename}: {plan.note}")
        want_render = render_annotations and doc.annotated and doc.file_type == "pdf"
        try:
            folder_id = drive.ensure_folder_path(plan.parent_path, root_folder_id)
            if want_render:
                # Re-render only when the doc changed since we last rendered it.
                if rendered_state.get(doc.id) == doc.entry_hash and drive.exists(plan.filename, folder_id):
                    with lock:
                        stats.already_present += 1
                    log.info("[%d/%d] annotated, unchanged: %s", i, total, doc.path)
                    return
                from pathlib import Path as _Path

                from remarkable_sync.annotate.pull import render_document_annotations
                log.info("[%d/%d] rendering annotations for %s ...", i, total, doc.path)
                data = render_document_annotations(remarkable, doc)
                dest_path, _ = drive.upload_bytes(
                    plan.filename, folder_id, data, MIME_BY_EXT["pdf"], skip_existing=False
                )
                beside(dest_path, data)
                # Key the pairing on the actually-written (sanitized) path so it
                # matches what the push-side scan sees; pair to the device doc so
                # the replaced content is never pushed back as a "new" file.
                rel_path = _Path(dest_path).relative_to(_Path(root_folder_id)).as_posix()
                with lock:
                    stats.uploaded += 1
                    rendered_state[doc.id] = doc.entry_hash
                    state.pairings[rel_path] = Pairing(hashlib.sha256(data).hexdigest(), doc.id)
                log.info("[%d/%d] wrote annotated %s/%s (%d bytes)", i, total,
                         plan.parent_path, plan.filename, len(data))
                return
            # Check existence BEFORE downloading, so a re-run never re-fetches the
            # whole library (critical for the recurring CronJob).
            refresh = drive.exists(plan.filename, folder_id)
            if refresh and not stale(doc, plan.filename, folder_id):
                with lock:
                    stats.already_present += 1
                log.info("[%d/%d] already present: %s/%s", i, total, plan.parent_path, plan.filename)
                return
            ext = doc.payload_name.rsplit(".", 1)[-1]
            mime = MIME_BY_EXT.get(ext, "application/octet-stream")
            log.info("[%d/%d] downloading %s ...", i, total, doc.path)
            data = remarkable.download_original(doc)
            dest_path, _uploaded = drive.upload_bytes(
                plan.filename, folder_id, data, mime, skip_existing=False
            )
            beside(dest_path, data)
            with lock:
                if refresh:
                    stats.refreshed += 1
                else:
                    stats.uploaded += 1
                if doc.payload_hash:
                    state.fetched[doc.id] = doc.payload_hash
                if on_disk:
                    # paired to the device doc, so push never sends it back as new
                    rel_path = _to_rel(root_folder_id, dest_path)
                    state.pairings[rel_path] = Pairing(hashlib.sha256(data).hexdigest(), doc.id)
            log.info("[%d/%d] %s %s/%s (%d bytes)", i, total, "refreshed" if refresh else "wrote",
                     plan.parent_path, plan.filename, len(data))
        except Exception as exc:  # noqa: BLE001 - isolate per-document failures
            with lock:
                stats.failed += 1
                stats.failures[doc.id] = str(exc)
            log.warning("[%d/%d] FAILED %s: %s", i, total, doc.path, exc)

    with ThreadPoolExecutor(max_workers=workers) as pool:
        list(pool.map(worker, enumerate(writes, start=1)))

    def notebook_worker(item: tuple[int, Document]) -> None:
        from pathlib import Path as _Path

        j, doc = item
        parts = [p for p in doc.path.split("/") if p]
        parent_path = "/".join(parts[:-1])
        filename = f"{doc.name or doc.id}.pdf"
        try:
            folder_id = drive.ensure_folder_path(parent_path, root_folder_id)
            if rendered_state.get(doc.id) == doc.entry_hash and drive.exists(filename, folder_id):
                with lock:
                    stats.already_present += 1
                return
            from remarkable_sync.annotate.pull import render_document_notebook
            log.info("[nb %d/%d] rendering notebook %s ...", j, len(notebooks), doc.path)
            data, strokes = render_document_notebook(remarkable, doc)
            if strokes == 0:
                # nothing parseable (e.g. legacy v5 format) — don't write a
                # misleading blank PDF.
                with lock:
                    stats.skipped_no_original += 1
                log.info("[nb %d/%d] skip (unrenderable, likely legacy v5): %s",
                         j, len(notebooks), doc.path)
                return
            dest_path, _ = drive.upload_bytes(filename, folder_id, data, MIME_BY_EXT["pdf"],
                                              skip_existing=False)
            rel_path = _Path(dest_path).relative_to(_Path(root_folder_id)).as_posix()
            with lock:
                stats.uploaded += 1
                rendered_state[doc.id] = doc.entry_hash
                state.pairings[rel_path] = Pairing(hashlib.sha256(data).hexdigest(), doc.id)
            log.info("[nb %d/%d] wrote notebook %s/%s (%d bytes)", j, len(notebooks),
                     parent_path, filename, len(data))
        except Exception as exc:  # noqa: BLE001 - isolate per-notebook failures
            with lock:
                stats.failed += 1
                stats.failures[doc.id] = str(exc)
            log.warning("[nb %d/%d] FAILED notebook %s: %s", j, len(notebooks), doc.path, exc)

    if notebooks:
        with ThreadPoolExecutor(max_workers=workers) as pool:
            list(pool.map(notebook_worker, enumerate(notebooks, start=1)))

    mirror_trash(remarkable, drive, root_folder_id, trashed, state, stats)

    return stats


def _trash_rel(doc) -> str:
    """Sanitized destination rel path under trash/ for a trashed doc."""
    parent_path, filename = target_location(doc)
    parts = ["trash"]
    parts += [sanitize_component(p) for p in parent_path.split("/") if p]
    parts.append(sanitize_component(filename))
    return "/".join(parts)


def _active_hash_map(root_folder_id: str, state: SyncState) -> dict[str, str]:
    """content_hash -> rel_path for active (non-trash) Drive files."""
    from pathlib import Path as _Path
    return {f.content_hash: f.rel_path for f in scan_drive(_Path(root_folder_id), state)}


def _to_rel(root_folder_id: str, abs_path: str) -> str:
    from pathlib import Path as _Path
    return _Path(abs_path).relative_to(_Path(root_folder_id)).as_posix()


def _dedupe_rel(drive, root_folder_id: str, rel: str) -> str:
    """Return rel, or a `-N`-suffixed variant, that does not yet exist in Drive."""
    if not drive.exists_rel(root_folder_id, rel):
        return rel
    from pathlib import Path as _Path
    p = _Path(rel)
    parent = p.parent.as_posix()
    n = 1
    while True:
        cand = f"{p.stem}-{n}{p.suffix}"
        cand_rel = cand if parent in ("", ".") else f"{parent}/{cand}"
        if not drive.exists_rel(root_folder_id, cand_rel):
            return cand_rel
        n += 1


def mirror_trash(remarkable, drive, root_folder_id: str, trashed_docs, state: SyncState,
                 stats: SyncStats) -> None:
    """Move each trashed doc's Drive copy into trash/<path> (filesystem-only).

    Locates the current active copy via the doc's pairing, then a content-hash
    scan fallback, else downloads a fresh copy into trash/. Prunes emptied
    active dirs after a move. Trashed docs sharing the same destination name
    (flat trash accounts can have many same-named items) are disambiguated
    with a `-N` suffix rather than the second one being silently dropped.
    """
    if not isinstance(drive, FilesystemDrive):
        return  # trash mirroring is filesystem-only (parity with push)
    # Multimap: legacy state (pre path-aware pairings) can hold several rels
    # paired to the same doc id. Prefer a trash/ rel that already exists
    # (idempotency), then an existing active rel, deterministically.
    docid_to_rels: dict[str, list[str]] = {}
    for rel, p in state.pairings.items():
        docid_to_rels.setdefault(p.device_doc_id, []).append(rel)

    def _pick_rel(doc_id: str) -> str | None:
        rels = sorted(docid_to_rels.get(doc_id, ()))
        for rel in rels:
            if rel.startswith("trash/") and drive.exists_rel(root_folder_id, rel):
                return rel
        for rel in rels:
            if drive.exists_rel(root_folder_id, rel):
                return rel
        return rels[0] if rels else None

    hash_map: dict[str, str] | None = None

    for doc in trashed_docs:
        if doc.is_folder or not doc.has_original:
            continue

        existing = _pick_rel(doc.id)
        # Already correctly in trash (idempotent across runs) -> done.
        if existing and existing.startswith("trash/") and drive.exists_rel(root_folder_id, existing):
            stats.trashed_skipped += 1
            continue

        trash_rel = _trash_rel(doc)

        # Unpaired backward-compat case: this doc has no pairing at all, but
        # its default trash destination is already occupied and nothing else
        # (live state, not the snapshot above) claims that path -> it's this
        # doc's own prior copy, not a same-named different doc. Checking the
        # live ``state.pairings`` (mutated as the loop proceeds) rather than
        # the ``docid_to_rel`` snapshot is what keeps two still-unclaimed,
        # same-named docs from colliding here: once the first one claims
        # ``trash_rel`` (in the move/download branches below), the second
        # sees it as owned and falls through to get its own path.
        if existing is None and trash_rel not in state.pairings and drive.exists_rel(root_folder_id, trash_rel):
            stats.trashed_skipped += 1
            continue

        # Locate the current active copy: pairing first, then content-hash scan.
        active_rel = None
        if existing and not existing.startswith("trash/") and drive.exists_rel(root_folder_id, existing):
            active_rel = existing
        else:
            if hash_map is None:
                hash_map = _active_hash_map(root_folder_id, state)
            cand = hash_map.get(doc.payload_hash)
            if cand and drive.exists_rel(root_folder_id, cand):
                # Don't claim a copy that belongs to a different doc.
                owner = state.pairings.get(cand)
                if owner is None or owner.device_doc_id == doc.id:
                    active_rel = cand

        if active_rel:
            old = state.pairings.get(active_rel)
            content_hash = old.content_hash if old else doc.payload_hash
            dest = drive.move_within(root_folder_id, active_rel, trash_rel)  # disambiguates dest
            drive.prune_empty_dirs(root_folder_id, active_rel)
            state.pairings.pop(active_rel, None)
            dest_rel = _to_rel(root_folder_id, dest)
            state.pairings[dest_rel] = Pairing(content_hash, doc.id)
            stats.trashed_moved += 1
            log.info("trashed (moved): %s -> %s", active_rel, dest_rel)
            continue

        # No active copy anywhere -> download into a de-duplicated trash path.
        data = remarkable.download_original(doc)
        dest_rel = _dedupe_rel(drive, root_folder_id, trash_rel)
        drive.write_rel(root_folder_id, dest_rel, data)
        state.pairings[dest_rel] = Pairing(hashlib.sha256(data).hexdigest(), doc.id)
        stats.trashed_downloaded += 1
        log.info("trashed (downloaded): %s", dest_rel)
