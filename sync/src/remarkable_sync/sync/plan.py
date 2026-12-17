"""Plan uploads: content-hash dedup and name-collision disambiguation.

reMarkable's protocol is content-addressable, so each document's
``payload_hash`` is the sha256 of its original file — a free, exact content
fingerprint. This module uses it to decide, without downloading anything:

* identical content mapping to the same Drive path -> write once, report the rest
  as duplicates (no name change);
* different content colliding on the same Drive path -> disambiguate each with a
  short content-hash suffix so no file is lost;
* identical content living in two different folders -> write both, but note the
  duplication in the results.

``plan_uploads`` is pure and deterministic (independent of input order), so it is
easy to test and reason about.
"""

from __future__ import annotations

from collections import defaultdict
from dataclasses import dataclass

from remarkable_sync.drive.filesystem import sanitize_component
from remarkable_sync.remarkable.tree import Document
from remarkable_sync.sync.targets import target_location

_HASH_SUFFIX_LEN = 8


@dataclass
class PlannedUpload:
    doc: Document
    parent_path: str
    filename: str
    action: str  # "write" | "duplicate"
    note: str = ""


def _with_suffix(filename: str, suffix: str) -> str:
    """Insert `` (suffix)`` before the extension, e.g. ``a.pdf`` -> ``a (h).pdf``."""
    if "." in filename:
        stem, ext = filename.rsplit(".", 1)
        return f"{stem} ({suffix}).{ext}"
    return f"{filename} ({suffix})"


def planned_drive_rels(documents: list[Document]) -> dict[str, str]:
    """Map doc.id -> the Drive rel path down-sync would write for this doc.

    Mirrors the down-sync writer exactly: ``plan_uploads`` final naming (with
    hash-suffix disambiguation) plus per-component sanitization, so the result
    is comparable to rel paths produced by scanning the Drive tree. Docs whose
    plan action is "duplicate" map to the single written rel for that content.
    """
    rels: dict[str, str] = {}
    for plan in plan_uploads(documents):
        parts = [sanitize_component(p) for p in plan.parent_path.split("/") if p]
        parts.append(sanitize_component(plan.filename))
        rels[plan.doc.id] = "/".join(parts)
    return rels


def plan_uploads(documents: list[Document]) -> list[PlannedUpload]:
    """Assign each document a final Drive location and a write/duplicate action."""
    docs = sorted(documents, key=lambda d: d.id)  # deterministic ordering

    # 1. base (parent, filename) per doc, grouped to find name collisions.
    base: dict[str, tuple[str, str]] = {}
    groups: dict[tuple[str, str], list[Document]] = defaultdict(list)
    for doc in docs:
        parent, filename = target_location(doc)
        base[doc.id] = (parent, filename)
        groups[(parent, filename)].append(doc)

    # 2. resolve each group to a final filename per doc, suffixing only when
    #    genuinely distinct content shares a name.
    final: dict[str, tuple[str, str]] = {}
    for (parent, filename), members in groups.items():
        distinct = {m.payload_hash for m in members}
        if len(distinct) > 1:
            for m in members:
                final[m.id] = (parent, _with_suffix(filename, m.payload_hash[:_HASH_SUFFIX_LEN]))
        else:
            for m in members:
                final[m.id] = (parent, filename)

    # 3. walk docs once: first writer to a target wins; later docs at the same
    #    target are duplicates; identical content elsewhere is noted.
    plans: list[PlannedUpload] = []
    seen_target: dict[tuple[str, str], str] = {}
    seen_hash: dict[str, tuple[str, str]] = {}
    for doc in docs:
        target = final[doc.id]
        parent, filename = target
        if target in seen_target:
            plans.append(PlannedUpload(
                doc, parent, filename, "duplicate",
                note=f"identical to already-synced {parent}/{filename}",
            ))
            continue
        seen_target[target] = doc.id
        note = ""
        if doc.payload_hash in seen_hash and seen_hash[doc.payload_hash] != target:
            other_parent, other_name = seen_hash[doc.payload_hash]
            note = f"identical content also at {other_parent}/{other_name}"
        else:
            seen_hash.setdefault(doc.payload_hash, target)
        plans.append(PlannedUpload(doc, parent, filename, "write", note=note))

    return plans
