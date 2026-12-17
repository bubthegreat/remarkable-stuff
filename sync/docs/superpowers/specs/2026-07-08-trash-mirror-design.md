# Design: Mirror device trash → Drive `trash/`

Date: 2026-07-08
Status: Approved (owner)
Supersedes: TODO.md item 0 (Trash / deletion not mirrored)

## Problem

Deleting a document on the reMarkable does not remove it from Drive. reMarkable
"delete" is a *soft delete*: the doc's metadata `parent` becomes `"trash"` (or its
`deleted` flag is set) and it stays in the cloud. Our walk (`build_documents`)
treats trashed docs as **active**, so they are (a) mirrored to Drive as normal
active files and (b) never detected as deletions. The account currently has ~168
such trashed docs mirrored as active. Reported symptom: a folder ("OPM") deleted
on the device still exists in the Drive `remarkable/` tree.

## Desired behavior

Mirror the device trash into `remarkable/trash/`. A doc trashed on the device has
its Drive copy moved from its active location into `remarkable/trash/<path>`, and
the now-empty active folder it leaves behind is pruned. Unify the existing
`deleted/` quarantine concept into `trash/` (one folder, matches device
terminology). Reverse deletion (delete in Drive → trash on device) is out of
scope (Phase 2, needs sync15 root-commit).

## Owner decisions

- **Folder name:** unify → `trash/`. Retire `deleted/` as the target.
- **Migration of existing ~168 trashed docs:** move them into `trash/` on first run.
- **Empty active dirs:** prune active-side folders left empty after a move.

## Design

### 1. Classification (`remarkable/tree.py`)

Add a property to `Document`:

```python
@property
def is_trashed(self) -> bool:
    return self.parent == "trash" or self.deleted
```

Single source of truth for "trashed". Device→cloud latency is unfixable (we read
the cloud); a freshly deleted doc may still look active until the device syncs its
change up. Acceptable — it corrects on the next sync.

### 2. Down direction (`sync_down`) — primary mechanism

Classify each document as active or trashed (`doc.is_trashed`).

- **Active** docs: mirror to `remarkable/<path>` exactly as today.
- **Trashed** docs *with a downloadable original* (pdf/epub): mirror to
  `remarkable/trash/<path>`. Trashed native notebooks are skipped (they are trash;
  no point rendering).

Per trashed doc, in a dedicated pass (isolated from the active `plan_uploads`
flow, like the existing notebook pass):

1. Compute `trash_target = "trash/" + <target parent path>/<filename>` from
   `target_location(doc)`.
2. If `trash_target` already exists in Drive → skip (idempotent).
3. Locate the doc's **current active Drive location**:
   - Primary: look up `state.pairings` for the pairing whose
     `device_doc_id == doc.id`; its `rel_path` is the real current location. This
     is robust to nested trashed folders — once `parent == "trash"`, the parent
     chain no longer yields the original nested path, so the recomputed path is
     unreliable, but the pairing records where the file actually is.
   - Fallback (unpaired): scan active Drive for a file whose content hash matches
     the doc's `payload_hash`.
4. If an active copy is found (and it is not already under `trash/`): **move** it
   into `trash_target`; update the pairing's `rel_path` to `trash_target`; prune
   the emptied active dirs (§3).
5. If no active copy is found: download the original and write it to
   `trash_target`; set/adjust the pairing to `trash_target`.

### 3. Empty-dir prune (`drive/filesystem.py`)

New method:

```python
def prune_empty_dirs(self, root_id: str, rel_path: str) -> None:
    """After moving/removing rel_path, remove parent dirs that are now empty,
    walking up toward root_id and stopping before root."""
```

Called after each active→trash move. Fixes the lingering-OPM-folder symptom.

### 4. Up direction (`reconcile` / `sync_up`) — no resurrection + safety net

- `_uploadable_device_docs` excludes trashed docs (`not d.is_trashed`) so trashed
  content leaves the active-device hash/id sets. Without this, a Drive active file
  whose device doc just got trashed would look "new" to reconcile and be pushed
  back up (resurrection).
- `scan_drive` (`drive_scan.py`) and `watch.snapshot_drive`: add `"trash"` to the
  excluded top-level dirs (`EXCLUDED_TOP`). Keep `"deleted"` excluded too for
  legacy Drive trees. Once a file is under `trash/`, the push scan cannot see it →
  never pushed back up.
- **Ordering:** `sync` and `watch` run down → up. The down pass moves active→trash
  *before* the up pass scans Drive, so the moved file is already excluded.
- Retire `deleted/`: rename `FilesystemDrive.move_to_deleted` → `move_to_trash`
  (writes `root/trash/<rel>` instead of `root/deleted/<rel>`). Update its one
  caller in `sync_up`. The pairing-based quarantine in `reconcile` **stays** as the
  safety net for *permanent* deletes — a doc gone from the cloud entirely, which
  the down-side cannot see because there is no doc to walk — now routing to
  `trash/` as well.

### 5. Migration (the ~168)

No special code. The first run's down pass sees the trashed docs, locates each
active Drive copy via its pairing (or content-hash fallback), moves it to
`trash/`, and prunes. It is a one-time bulk of moves; moves are cheap (renames on
the filesystem backend), not re-downloads.

### 6. Scope excluded

- Reverse deletion (remove file from active Drive folder → trash on device):
  Phase 2, needs the sync15 manual root-commit / move-to-trash.
- Move/rename propagation and richer conflict resolution: unchanged.

## Testing

- `tree`: `is_trashed` true for `parent=="trash"` and for `deleted==True`; false
  otherwise.
- `sync_down`: trashed doc with an existing active Drive copy → moved to
  `trash/<path>`, active copy gone, pairing rel_path updated. Trashed doc with no
  active copy → downloaded into `trash/<path>`. Nested trashed folder located via
  pairing, not recomputed path. Trashed doc already in `trash/` → skipped.
- `prune_empty_dirs`: emptied active dir removed, non-empty dirs and root kept.
- `reconcile`: trashed device doc excluded from active sets → its Drive active
  file is **not** pushed back up.
- `scan_drive` / `snapshot_drive`: files under `trash/` excluded.
- `filesystem`: `move_to_trash` writes under `root/trash/`, never overwrites.
