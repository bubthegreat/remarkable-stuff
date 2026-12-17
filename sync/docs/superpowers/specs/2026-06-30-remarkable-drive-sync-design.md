# reMarkable ↔ Google Drive Two-Way Sync — Design

**Status:** approved (2026-06-30)

## Problem

reMarkable Connect (paid subscription) only offers one-way, manual "download from
Drive" — you have to open the app and pull files in yourself, and annotated PDFs
don't flow back to Drive automatically. The goal is a fully automated, bidirectional
sync between one Google Drive folder and one reMarkable device folder that requires
no interaction with the reMarkable app.

## Non-goals

- Not a general-purpose multi-cloud sync tool (Dropbox, Nextcloud, etc.) — Drive only.
- Not syncing the whole Drive root or whole device root — scoped to one mapped folder pair.
- Not reimplementing reMarkable's sync15 protocol from scratch — see Architecture.

## Architecture

New standalone repo: `remarkable-sync`, pure Python, `uv`-managed (per project
convention: `uv add`/`uv run`, never pip/poetry/pipenv).

Rather than reimplementing reMarkable's undocumented sync15 protocol (an
authenticated, content-addressable hash-tree sync protocol) or shelling out to
Go/PHP tools, the project depends on two existing, actively maintained pure-Python
libraries for the protocol layer, the same way it depends on `google-api-python-client`
for Drive rather than hand-rolling OAuth:

- **rmcl** — reMarkable Cloud Library: device/user token auth, service discovery,
  file tree, upload/download against the reMarkable cloud API.
- **rmrl** — renders a device document's `.rm` annotation layers onto the original
  PDF, producing a flattened "annotated PDF" suitable for re-upload to Drive.
- **google-api-python-client** + **google-auth** — Drive API v3 access and OAuth
  token refresh.

This project's own code owns the parts that are the actual point of the exercise:
sync orchestration, diff/conflict/delete policy, state tracking, AWS Secrets Manager
integration, the CLI entrypoint, and the test suite. The protocol libraries are
treated as vendored dependencies, not code to maintain.

Packaged as a Docker image (`bubthegreat/remarkable-sync`, Docker Hub), built and
pushed by GitHub Actions on push to `main` — same pattern as the `kbk` repo's
`build-and-deploy.yml` (Docker Buildx, tag by branch/short-sha).

Deployed as a Kubernetes **CronJob** (`*/5 * * * *`) via ArgoCD GitOps, registered
in `homelab-app-config/apps/` as an `Application` pointing at a hand-written Helm
chart (no existing scaffold fits — the repo's only current scaffold is for
Deployment+Service+Ingress Streamlit apps; this workload is CronJob+PVC+Secret).

State (per-file sync bookkeeping, see below) persists on a small Longhorn
`PersistentVolumeClaim`, since each CronJob run is a fresh pod with no in-memory
carryover between runs.

## Secrets

Per ADR 0004 (secrets-free config) in the `homelab` repo: no tokens committed
anywhere. AWS credentials (access key + secret key) flow in via the standard
boto3 credential chain, sourced from a Kubernetes `Secret` applied via `kubectl`
stdin at bootstrap time (never committed). At runtime, the pod uses those AWS
credentials to call `GetSecretValue` against AWS Secrets Manager for:

- Google Drive OAuth client + refresh token JSON
- reMarkable device/user token

This matches the existing pattern of AWS Secrets Manager + API key/secret used
elsewhere in the homelab, ahead of external-secrets/openbao being validated.

## Sync scope

One mapped folder pair: Drive `/reMarkable` ↔ device `/reMarkable`, subfolders
mirrored recursively underneath. Files outside this folder pair are never touched.

## Data flow (per CronJob run)

1. Pod starts, resolves AWS credentials from the env-injected `Secret`, calls
   `boto3` → AWS Secrets Manager for the Drive token and reMarkable token.
2. Loads sync state from the PVC: a per-file record of
   `{drive_id, drive_hash, drive_mtime, device_id, device_hash, device_mtime, last_synced_hash}`.
3. Lists the Drive folder (recursive, via Drive API) and the device folder
   (recursive, via `rmcl`).
4. Diffs each file against its last-synced state and classifies it as one of:
   `new-on-drive`, `new-on-device`, `changed-drive-only`, `changed-device-only`,
   `changed-both` (conflict), `missing-on-drive`, `missing-on-device`, `unchanged`.
5. Applies policy per classification:
   - `new-on-drive` / `changed-drive-only` → download from Drive, upload to device
     via `rmcl`.
   - `new-on-device` / `changed-device-only` → render via `rmrl` (flatten
     annotations onto the original PDF), upload to Drive.
   - `changed-both` (true conflict — content changed on both sides since last
     sync) → **device wins**. The rendered device version overwrites Drive under
     the canonical filename. Chosen for simplicity; a Drive-side edit made in the
     same 5-minute window is what gets superseded.
   - `missing-on-drive` (file gone from Drive, still on device) → move the device
     copy into a device-side `deleted/` subfolder, stop tracking it as synced.
     Never call an actual delete API on the device.
   - `missing-on-device` (file gone from device, still on Drive) → move the Drive
     copy into a Drive-side `deleted/` subfolder, stop tracking it as synced.
     Never call an actual delete API on Drive. Drive is the durable fallback —
     real, permanent deletion only ever happens by a human acting directly in
     Drive (e.g. emptying Drive trash), never by this tool.
6. Writes updated state back to the PVC.

## Error handling

- Per-file errors are isolated: a bad render, a single failed API call, etc. logs
  and skips that file without aborting the run. State for that file is left
  unchanged, so the next 5-minute run retries it automatically.
- A failure to obtain AWS/Drive/reMarkable credentials aborts the whole run early
  with a non-zero exit; the CronJob's Job shows as failed (visible via `kubectl
  get jobs` and in ArgoCD).
- Drive OAuth token refresh is handled by `google-auth`. reMarkable token refresh
  is handled internally by `rmcl`.
- No in-run retry/backoff loop — the 5-minute CronJob cadence is the retry
  mechanism. Keeps the orchestration code simple.

## Testing

- Unit tests mock the `rmcl`/`rmrl` and Drive API clients and exercise the
  diff/classify/policy logic (data flow steps 4–5) in isolation, no network calls.
- This diff-classification logic is the core value of the project and gets
  thorough, table-driven test coverage: all classification states, plus edge
  cases (empty state file / first run ever, simultaneous create on both sides,
  file moved vs. file deleted, etc.).
- A manual/optional integration test path exists for exercising real reMarkable +
  a real Drive test folder, but it is not part of CI since it needs live
  credentials.
- `pytest` via `uv run pytest`, matching the `homelab` repo's own testing
  convention.

## Deployment

- Helm chart lives inside `remarkable-sync` itself (`chart/`), matching the
  existing `streamlit-app-template` convention of keeping the chart alongside the
  app's own code rather than in `homelab-app-config`. Contains: `CronJob`,
  `PersistentVolumeClaim` (Longhorn), and the `Secret`/env wiring for AWS
  credentials.
- ArgoCD `Application` manifest added to `homelab-app-config/apps/`, following the
  existing `platform-root.yaml` / `root-app.yaml` app-of-apps convention, with
  `syncPolicy.automated` (prune + selfHeal).
- Image built and pushed by GitHub Actions on push to `main`, matching `kbk`'s
  `build-and-deploy.yml` pattern (Docker Hub, `bubthegreat/remarkable-sync`).
