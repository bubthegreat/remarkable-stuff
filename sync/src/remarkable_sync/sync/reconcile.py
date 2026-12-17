"""Pure reconciliation: decide what to push and what to quarantine.

Pairings (Drive path -> device doc) are the record that lets us tell a
*new* Drive file from one whose device doc was *deleted*. They are
established/refreshed each run from current device<->Drive matches — same
content hash AND same mirrored path, so a pairing always means "this Drive rel
corresponds to this specific device doc", never a same-content doc living at
another path — and persisted, so a later device deletion (where the device side
is already gone) is still detectable from the prior pairing.

Push dedup is path-aware: identical content at a *different* device path does
not block a push, so a copy placed in a new Drive folder gets its own device
doc. Quarantine and tombstone checks stay global-by-hash on purpose: deleting
one of several same-content device copies must not trash the Drive sibling
(quarantine), and a tombstone is only created once the content is gone from the
entire device, at which point re-pushing it at any path within the TTL would
resurrect deliberately deleted content.
"""
from __future__ import annotations

from collections import defaultdict
from dataclasses import dataclass, field

from remarkable_sync.remarkable.tree import Document
from remarkable_sync.sync.drive_scan import DriveFile
from remarkable_sync.sync.plan import planned_drive_rels
from remarkable_sync.sync.state import Pairing, SyncState


@dataclass
class Quarantine:
    rel_path: str
    content_hash: str


@dataclass
class ReconcileResult:
    pushes: list[DriveFile] = field(default_factory=list)
    quarantines: list[Quarantine] = field(default_factory=list)
    # Drive rels whose push was blocked by a deletion tombstone, so the caller
    # can surface them instead of silently never syncing a restored file.
    tombstone_skips: list[str] = field(default_factory=list)
    # (rel_path, new_pairing) for files whose bytes changed but whose *content* did
    # not: re-point the pairing at the new byte hash and keep the existing device
    # doc. This is the arm that stops the duplicate loop.
    rehashes: list[tuple[str, Pairing]] = field(default_factory=list)
    # rel_path -> old device doc id for pushes that replace an edited file's
    # existing device doc: trash the old doc after the push succeeds.
    supersessions: dict[str, str] = field(default_factory=dict)
    # (rel_path, new_pairing) for unchanged files whose pairing predates
    # fingerprinting and is simply gaining one. Nothing was rewritten; tracked
    # separately so it is not reported as if the duplicate fix had fired.
    fingerprint_backfills: list[tuple[str, Pairing]] = field(default_factory=list)

    def pairing_updates(self) -> list[tuple[str, Pairing]]:
        """All pairing rewrites the caller should apply to state."""
        return self.rehashes + self.fingerprint_backfills


def _uploadable_device_docs(device_docs: list[Document]) -> list[Document]:
    return [
        d for d in device_docs
        if d.doc_type == "DocumentType" and not d.is_trashed and d.payload_hash
    ]


def establish_pairings(state: SyncState, device_docs: list[Document], drive_files: list[DriveFile]) -> None:
    """Refresh pairings for files present on both sides (hash AND path matched).

    Adds/updates a pairing for every Drive file whose content is on the device
    at the matching mirrored path. Existing pairings are never removed here:
    a pairing for content no longer on the device is the deletion-detection
    record, and a pairing whose doc now lives at a different device path marks
    a Drive copy that was already synced once (e.g. left behind by a device-side
    move) and must not be pushed again as a duplicate.
    """
    up_docs = _uploadable_device_docs(device_docs)
    expected_rel = planned_drive_rels(up_docs)
    hash_to_docs: dict[str, list[Document]] = defaultdict(list)
    for d in up_docs:
        hash_to_docs[d.payload_hash].append(d)

    for f in drive_files:
        candidates = hash_to_docs.get(f.content_hash, [])
        match = next((d for d in candidates if expected_rel[d.id] == f.rel_path), None)
        if match is not None:
            state.pairings[f.rel_path] = Pairing(f.content_hash, match.id, f.payload_fp)


def reconcile(device_docs: list[Document], drive_files: list[DriveFile], state: SyncState,
              *, now: float) -> ReconcileResult:
    up_docs = _uploadable_device_docs(device_docs)
    expected_rel = planned_drive_rels(up_docs)
    device_hashes = {d.payload_hash for d in up_docs}
    device_hash_rels = {(d.payload_hash, expected_rel[d.id]) for d in up_docs}
    device_ids = {d.id for d in device_docs}
    trashed_ids = {d.id for d in device_docs if d.is_trashed}
    drive_by_rel = {f.rel_path: f for f in drive_files}

    # Quarantine: a paired file whose device doc is gone AND whose content is no
    # longer anywhere on the device (so a duplicate copy still on device does not
    # count as a deletion).
    quarantines: list[Quarantine] = []
    quarantined_rels: set[str] = set()
    for rel_path, pairing in state.pairings.items():
        drive_file = drive_by_rel.get(rel_path)
        if (pairing.device_doc_id not in device_ids
                and pairing.content_hash not in device_hashes
                and drive_file is not None
                and drive_file.content_hash == pairing.content_hash):
            # The device doc is gone, its content is nowhere on the device, and
            # the Drive file is still the same (unchanged) file — a real deletion.
            # A Drive-side *edit* (different hash) instead falls through to push.
            quarantines.append(Quarantine(rel_path, pairing.content_hash))
            quarantined_rels.add(rel_path)

    pushes: list[DriveFile] = []
    tombstone_skips: list[str] = []
    rehashes: list[tuple[str, Pairing]] = []
    backfills: list[tuple[str, Pairing]] = []
    supersessions: dict[str, str] = {}
    for f in drive_files:
        if f.rel_path in quarantined_rels:
            continue
        if (f.content_hash, f.rel_path) in device_hash_rels:
            # this exact content already lives on the device at this path
            continue
        if state.is_tombstoned(f.content_hash, now=now):
            tombstone_skips.append(f.rel_path)
            continue
        paired = state.pairings.get(f.rel_path)
        if paired is not None and paired.device_doc_id in trashed_ids:
            # Its device doc is in the trash; do not resurrect it on the device.
            continue
        if paired is not None and paired.content_hash == f.content_hash:
            # already synced (just pushed, or matched last run) — idempotent even
            # if the device manifest doesn't yet reflect the new doc.
            if not paired.payload_fp and f.payload_fp:
                # Pairing predates fingerprinting; record one now so the *next*
                # metadata-only rewrite is recognisable. The file itself is
                # unchanged, so this is a backfill, not a rewrite.
                backfills.append(
                    (f.rel_path, Pairing(paired.content_hash, paired.device_doc_id, f.payload_fp))
                )
            continue
        if paired is not None and paired.payload_fp and paired.payload_fp == f.payload_fp:
            # Same document, new bytes — a regenerating source (e.g. a PDF
            # rewritten with a fresh /CreationDate). The device API cannot replace
            # a payload, so pushing would create a duplicate doc forever. Keep the
            # existing device doc and just re-point the pairing at the new bytes.
            rehashes.append(
                (f.rel_path, Pairing(f.content_hash, paired.device_doc_id, f.payload_fp))
            )
            continue
        if paired is not None and paired.device_doc_id in device_ids:
            # A real Drive-side edit replacing a doc still on the device: the
            # push creates a new doc, so the old one is superseded and should
            # be trashed once the push lands.
            supersessions[f.rel_path] = paired.device_doc_id
        pushes.append(f)

    return ReconcileResult(pushes=pushes, quarantines=quarantines,
                           tombstone_skips=tombstone_skips, rehashes=rehashes,
                           fingerprint_backfills=backfills, supersessions=supersessions)
