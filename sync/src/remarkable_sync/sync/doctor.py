"""Read-only health report for device/state drift.

The reMarkable ingest API can only *create*: there is no replace-payload, no
delete, no move. So anything the sync got wrong in the past — a duplicate doc, a
document whose payload never landed — cannot be repaired by the tool. It can only
be surfaced, for the user to clear by hand on the tablet.

This module is deliberately report-only. In particular it never prunes pairings:
pairings are the only record that stops a Drive file being pushed again as a new
document, so deleting them in bulk would *cause* the duplicate storm this report
exists to diagnose.

Duplicate detection groups on ``target_location`` (the pre-disambiguation Drive
target), not ``planned_drive_rels``. Two same-named docs with different content
get distinct hash-suffixed names from ``plan_uploads``, which would hide exactly
the case worth reporting: the same logical document present twice.
"""
from __future__ import annotations

import hashlib
from collections import defaultdict
from dataclasses import asdict, dataclass, field

from remarkable_sync.drive.filesystem import sanitize_component
from remarkable_sync.remarkable.tree import Document
from remarkable_sync.sync.state import SyncState
from remarkable_sync.sync.targets import target_location

# sha256 of b"" — what a document uploaded with an empty body hashes to.
EMPTY_PAYLOAD_HASH = hashlib.sha256(b"").hexdigest()


@dataclass
class DocRef:
    doc_id: str
    name: str
    path: str
    payload_hash: str | None
    # Drive rel whose pairing currently points at this doc, if any. In a duplicate
    # group, the one with a rel is the copy the sync considers current.
    paired_rel: str | None = None


@dataclass
class DuplicateGroup:
    key: str
    docs: list[DocRef] = field(default_factory=list)


@dataclass
class DoctorReport:
    total_device_docs: int = 0
    total_pairings: int = 0
    empty_payloads: list[DocRef] = field(default_factory=list)
    duplicate_targets: list[DuplicateGroup] = field(default_factory=list)
    duplicate_payloads: list[DuplicateGroup] = field(default_factory=list)
    orphan_pairings: list[tuple[str, str]] = field(default_factory=list)
    stale_pairings: list[tuple[str, str]] = field(default_factory=list)
    unfingerprinted_pairings: int = 0

    def is_clean(self) -> bool:
        return not (self.empty_payloads or self.duplicate_targets
                    or self.duplicate_payloads or self.orphan_pairings
                    or self.stale_pairings)


def _live_docs(device_docs: list[Document]) -> list[Document]:
    return [d for d in device_docs
            if d.doc_type == "DocumentType" and not d.is_trashed]


def _rel_for(doc: Document) -> str:
    parent, filename = target_location(doc)
    parts = [sanitize_component(p) for p in parent.split("/") if p]
    parts.append(sanitize_component(filename))
    return "/".join(parts)


def build_report(device_docs: list[Document], state: SyncState) -> DoctorReport:
    """Build the report. Pure: never mutates ``state`` or ``device_docs``."""
    docs = _live_docs(device_docs)
    doc_ids = {d.id for d in device_docs}
    device_hashes = {d.payload_hash for d in docs if d.payload_hash}
    paired_by_doc = {p.device_doc_id: rel for rel, p in state.pairings.items()}

    def ref(doc: Document) -> DocRef:
        return DocRef(doc.id, doc.name, doc.path, doc.payload_hash,
                      paired_by_doc.get(doc.id))

    report = DoctorReport(total_device_docs=len(docs), total_pairings=len(state.pairings))

    # A document whose payload is empty or absent. Native notebooks legitimately
    # have no original, so only non-notebooks count.
    for doc in docs:
        if doc.payload_hash == EMPTY_PAYLOAD_HASH or (
            doc.payload_hash is None and doc.file_type != "notebook"
        ):
            report.empty_payloads.append(ref(doc))

    by_target: dict[str, list[Document]] = defaultdict(list)
    by_payload: dict[str, list[Document]] = defaultdict(list)
    for doc in docs:
        # Native notebooks are DocumentType with no original, so payload_name is
        # None and they have no Drive target to collide on.
        if doc.payload_name:
            by_target[_rel_for(doc)].append(doc)
        if doc.payload_hash:
            by_payload[doc.payload_hash].append(doc)

    for rel, members in sorted(by_target.items()):
        if len(members) > 1:
            report.duplicate_targets.append(
                DuplicateGroup(rel, [ref(d) for d in sorted(members, key=lambda x: x.id)])
            )
    for payload, members in sorted(by_payload.items()):
        if len(members) > 1:
            report.duplicate_payloads.append(
                DuplicateGroup(payload, [ref(d) for d in sorted(members, key=lambda x: x.id)])
            )

    for rel, pairing in sorted(state.pairings.items()):
        if pairing.device_doc_id not in doc_ids:
            report.orphan_pairings.append((rel, pairing.device_doc_id))
        elif pairing.content_hash not in device_hashes:
            # The doc still exists but no longer holds the content we paired to.
            report.stale_pairings.append((rel, pairing.content_hash))
        if not pairing.payload_fp:
            report.unfingerprinted_pairings += 1

    return report


def _fmt_group(group: DuplicateGroup) -> list[str]:
    lines = [f"  {group.key}"]
    for d in group.docs:
        # Name the rel, not just "paired": several docs in one group can each be
        # paired to a *different* Drive path, and a bare marker would imply
        # they all claim the same one.
        mark = f"  <- paired to {d.paired_rel}" if d.paired_rel else "  <- unpaired"
        payload = (d.payload_hash or "none")[:16]
        lines.append(f"    {d.doc_id}  payload={payload}{mark}")
    return lines


def format_report(report: DoctorReport) -> str:
    out: list[str] = [
        f"device documents: {report.total_device_docs}",
        f"state pairings:   {report.total_pairings}",
        "",
    ]
    if report.is_clean():
        out.append("No problems found.")
        if report.unfingerprinted_pairings:
            out.append(
                f"note: {report.unfingerprinted_pairings} pairing(s) have no content "
                "fingerprint yet; they gain one on the next sync."
            )
        return "\n".join(out)

    if report.empty_payloads:
        out.append(f"EMPTY OR MISSING PAYLOADS ({len(report.empty_payloads)})")
        out.append("  These documents have no readable original on the device.")
        for d in report.empty_payloads:
            out.append(f"    {d.doc_id}  {d.path}")
        out.append("")

    if report.duplicate_targets:
        out.append(f"DUPLICATE DOCUMENTS ({len(report.duplicate_targets)} name(s))")
        out.append("  Same name in the same folder. Delete the stale copy on the tablet;")
        out.append("  the API has no delete, so this cannot be done from here.")
        for group in report.duplicate_targets:
            out.extend(_fmt_group(group))
        out.append("")

    if report.duplicate_payloads:
        out.append(f"REDUNDANT COPIES ({len(report.duplicate_payloads)} content hash(es))")
        out.append("  Byte-identical content stored more than once on the device.")
        for group in report.duplicate_payloads:
            out.extend(_fmt_group(group))
        out.append("")

    if report.orphan_pairings:
        out.append(f"ORPHAN PAIRINGS ({len(report.orphan_pairings)})")
        out.append("  Pairings whose device document no longer exists. Harmless, and")
        out.append("  deliberately NOT pruned: pairings are what stop a re-push.")
        for rel, doc_id in report.orphan_pairings[:40]:
            out.append(f"    {rel}  ->  {doc_id}")
        if len(report.orphan_pairings) > 40:
            out.append(f"    ... and {len(report.orphan_pairings) - 40} more")
        out.append("")

    if report.stale_pairings:
        out.append(f"STALE PAIRING HASHES ({len(report.stale_pairings)})")
        out.append("  The paired document exists but no longer holds the paired content.")
        for rel, content_hash in report.stale_pairings[:40]:
            out.append(f"    {rel}  ->  {content_hash[:16]}")
        if len(report.stale_pairings) > 40:
            out.append(f"    ... and {len(report.stale_pairings) - 40} more")
        out.append("")

    if report.unfingerprinted_pairings:
        out.append(
            f"note: {report.unfingerprinted_pairings} pairing(s) have no content "
            "fingerprint yet; they gain one on the next sync."
        )

    return "\n".join(out)


def report_to_dict(report: DoctorReport) -> dict:
    return asdict(report)
