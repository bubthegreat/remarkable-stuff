# Reverse Sync (Drive → device) + Reconciliation — Design

**Status:** approved (2026-07-01)

## Problem

The device → Drive read/export path is done (see the 2026-06-30 spec; validated
live: 903 files / 12 GB mirrored with content-hash dedup). This adds the reverse
direction — files added to the Drive `remarkable/` folder appear on the
reMarkable — turning `remarkable/` into a two-way mirror so the user never opens
the reMarkable app to upload, and never hand-creates folders on the device.

## Goal & phasing

- **Phase 1 (this spec):** a reconciling `sync` that runs **pull (device→Drive)
  then push (Drive→device)**, does **additive push** of genuinely-new Drive
  files, is **state-aware enough to never resurrect a file deleted on the
  device**, and **quarantines device-deleted files** into `deleted/` (with hash
  tombstones). Push covers `.pdf` and `.epub`.
- **Phase 2 (later):** the *reverse* deletion direction (a file removed from an
  active Drive folder → propagate to the device), move/rename handling, and
  explicit conflict resolution beyond "device wins".
- **Future:** format conversion before push — markdown→epub (very light, local),
  images→pdf, `.docx`→pdf (note: reMarkable also natively accepts `.docx`) —
  assessed per-format for conversion cost. Not in phase 1.
- **Future — annotation sync (separate proposal):** today's device→Drive pull
  exports only the *original* pdf/epub payload, so handwriting the user adds *on*
  a PDF (stored as `.rm` layers beside the original) does **not** reach Drive.
  Capturing annotations — for both annotated PDFs and native notebooks — is a
  first-class upcoming concern, designed in its own proposal (understand the
  `.rm` v6 format for native support, with resilience to format changes).

## Non-goals

- Not touching existing device documents in phase 1 except by *not* resurrecting
  deletions. No edits, moves, or deletes of device docs in phase 1.
- Not a general cloud-sync tool; Drive filesystem mount only (API backend stays
  available via `--use-api`).

## Architecture

New/changed units, each with one responsibility:

- **`remarkable/client.py` — write capability.** `upload_file(visible_name,
  data, mime) -> (doc_id, hash)` POSTing to the server-side ingest endpoint
  (below). Folder creation + parent placement resolved by the write-spike.
- **`sync/state.py` — the sync state store.** Loads/saves
  `remarkable/.rmsync/state.json` (inside the Drive mount, excluded from scans).
  Holds three parts (see State). Atomic write (temp + rename) plus a `.bak`.
- **`sync/reconcile.py` — pure reconciliation logic.** Given device docs, Drive
  files, and prior state, classify each item (new-on-Drive, new-on-device,
  unchanged, deleted-on-device, tombstoned) and emit an action plan. No I/O;
  fully unit-tested.
- **`sync/up.py` — push executor.** Ensures device folders exist and calls
  `upload_file` for each planned push, with per-file isolation and 429 backoff
  (reused from the client). Records new pairings in state.
- **`sync/drive_scan.py` — Drive reader.** Walks the `remarkable/` tree for
  eligible files (`.pdf`/`.epub`), skipping `deleted/` and `.rmsync/`; uses the
  perf cache to avoid re-hashing unchanged files.
- **`cli.py` — `sync` command** (pull then push) plus `sync-up`; existing
  `sync-down` unchanged. Flags: `--dry-run`, `--confirm`.

## Write path (server-side ingest — the safe path)

The official web app uses a server-side ingest endpoint that performs all
hash-tree/root-commit bookkeeping, avoiding the flaky manual optimistic-
concurrency root commit:

```
POST https://internal.cloud.remarkable.com/doc/v2/files
  Authorization: Bearer <session token>
  Content-Type: application/pdf | application/epub+zip | folder
  rm-meta: base64(JSON({"file_name": "<visibleName>"}))
  rm-source: RoR-Browser
  body: raw file bytes            ->  200 {docID, hash}
```

**Placement — resolved by the write-spike (2026-07-01, live):** `rm-meta` accepts
a `parent` field and the server **honors it**. A PDF uploaded with
`rm-meta={"file_name","parent":<folderId>}` lands directly inside that folder
(verified: the new doc's `.metadata.parent` equalled the folder id). Folders are
created the same way (`mime: folder`), so a folder tree is built by creating each
level with its parent and chaining ids. **Phase-1 device writes are therefore
just "create folder" and "upload file with parent" — both this one clean
server-side call. No manual hash-tree/root-commit is needed in phase 1.**

**Deletes are the only thing needing the manual root-commit**, and phase 1 does
no device deletes (device-deletion quarantine is Drive-side only). There is no
REST delete endpoint (`DELETE /doc/v2/files/{id}` → 404); `move`/`delete`
(to `trash`) go through the manual root-commit and are deferred to **phase 2**.

## Order of operations (pull-first)

Each `sync` run:

1. **Walk the device** (existing parallel walk) → device docs with content-hashes
   and folder paths; derive the set of content-hashes currently on the device.
2. **Pull (device → Drive)** via existing `sync-down`: writes new/changed device
   docs into the Drive tree. Device-side deletions are *detected, quarantined to
   `deleted/`, and tombstoned* here (phase 1) so the push scan can't resurrect
   them and the user keeps a recovery copy.
3. **Scan Drive** (`drive_scan`) for eligible `.pdf`/`.epub` under `remarkable/`,
   excluding `deleted/` and `.rmsync/`.
4. **Reconcile + push (Drive → device)**: `reconcile` classifies each Drive file;
   `up` pushes the genuinely-new ones.

Pull-first makes "device wins" fall out naturally: a file changed on both sides
has the device version pulled down first, so the push scan then sees Drive ==
device and pushes nothing.

## Change detection, dedup, and anti-resurrection

A Drive file is **pushed** only when **all** hold:
- extension is `.pdf`/`.epub`;
- not under `deleted/` or `.rmsync/`;
- its content-hash is **not already on the device**;
- its content-hash is **not tombstoned** (deleted-from-device marker);
- (path not an active pairing whose device doc still exists).

Content-hash comes from the perf cache when size+mtime are unchanged, else the
file is hashed once and cached. The content-hash checks prevent both ping-pong
(the 900 down-synced files match device hashes → never pushed) and duplicate-
content resurrection (the user has 63 identical-content-in-two-folders cases; a
tombstone blocks a second copy from re-pushing a device-deleted file).

## Deletion semantics

- **`deleted/` is a Drive-side-only recovery graveyard**, excluded from the push
  scan and **never recreated on the device**. Deleting on the device removes it
  from the device; we keep a backup copy quarantined in `remarkable/deleted/`.
- On detecting a device deletion (active pairing whose device doc is gone): move
  the Drive copy to `deleted/`, then **remove the active pairing** (only after the
  move succeeds; on failure leave it to retry) and **add a content-hash
  tombstone**.
- **Tombstones** (`hash -> deleted_at`) make the push scan skip that content.
  **TTL: 10 days.** A tombstone also **self-clears early** if the hash reappears
  *on the device* (a deliberate re-add). Phase 1 performs the full quarantine
  (device deletion → move Drive copy to `deleted/` + tombstone); phase 2 adds the
  reverse direction (Drive-side deletion → propagate to the device).
- **`deleted/` is disposable**: it's created on demand with
  `mkdir(parents=True, exist_ok=True)` (never errors), and no state points into
  it (tombstones are keyed by hash, pairings by original path). Deleting it just
  purges backups.

## State

Stored at `remarkable/.rmsync/state.json` (inside the Drive mount → backed up and
version-historied by Google Drive, and shared by any machine syncing the folder).
Three parts with very different durability needs:

1. **Perf cache** `path -> {size, mtime, hash}` — disposable; rebuilt by
   re-hashing if lost. No correctness impact.
2. **Active pairings** `drive_path -> {hash, device_doc_id}` — reconstructable
   each run by matching device docs and Drive files on hash+path; self-heals if
   lost.
3. **Tombstones** `hash -> deleted_at` — the only non-reconstructable part.

**Recovery:** because state lives in Drive, a deleted/corrupted state file is
restorable from Google Drive version history; perf cache and pairings otherwise
self-rebuild. Writes are atomic (temp + rename) with a `.bak` copy.

**Cold-state safety mode:** if state is missing/empty but device *and* Drive are
both populated (not a genuine first run), do **not** auto-push everything that
looks new. Reconstruct pairings, then require `--dry-run` review / `--confirm`
before pushing any ambiguous "looks-new" file, so a lost state file degrades to a
one-time confirmation rather than mass resurrection.

## Error handling

- Per-file isolation on both pull and push: a failed upload/download is recorded
  and the run continues (mirrors `sync-down`).
- Reuse the client's 429 `Retry-After` + capped-backoff logic for writes.
- Uploads are conservative-concurrency (small pool), same rationale as downloads.
- A failed device-deletion quarantine leaves state untouched so the next run
  retries; no partial/torn state.

## Testing

- **`reconcile` pure logic** — table-driven: new-on-Drive, new-on-device,
  unchanged, deleted-on-device (single and duplicate-content), tombstoned,
  tombstone TTL expiry, tombstone self-clear on device reappearance, cold-state
  gate. No I/O.
- **`state`** — load/save round-trip, atomic write leaves no torn file, `.bak`
  fallback, unknown-fields tolerance.
- **`up`** — push executor against a mock writer: folder ensured, correct
  mime/name, per-file failure isolation, 429 retried.
- **`drive_scan`** — eligibility filter, `deleted/`/`.rmsync/` exclusion, perf
  cache hit/miss.
- **Live write-spike** — DONE 2026-07-01: confirmed upload, folder creation, and
  `rm-meta parent` placement against the real account. (No REST delete exists, so
  the 3 test docs are removed on-device; clean programmatic delete is phase 2.)

## CLI

- `remarkable-sync sync` — pull then push (the reconciling two-way run).
- `remarkable-sync sync-up` — push only.
- `--dry-run` — print the planned actions (pushes, quarantines, tombstones)
  without writing. Required path out of cold-state.
- `--confirm` — proceed with pushes from a cold/empty state.

## Deployment note

State-in-Drive means the future k8s CronJob should reach the same state; simplest
is to run the job where the Drive folder is mounted (or via an rclone mount in
cluster), keeping filesystem as the primary backend. The API backend + AWS
Secrets Manager path remains available if a mount is impractical.
