# sync: Google Drive and the tablet

Automated two-way sync between a Google Drive folder and a reMarkable tablet — so
you never open the reMarkable app to move files, and your handwriting reaches
Drive automatically.

> **Status: alpha, functional.** Two-way sync + live watch + annotation rendering
> all work against the current firmware. Designs and plans live in
> [`docs/superpowers/`](docs/superpowers/).

## Why not reMarkable Connect?

The paid Connect subscription only does manual, one-way Drive → device import
(you open the app and pull files in). It never pushes annotated files back to
Drive, and it won't mirror a folder tree automatically. This tool does the whole
sync headlessly, including flattening your handwriting onto PDFs.

## What it does

- **Pull (device → Drive):** mirrors every document into a Drive folder tree
  matching its reMarkable path. Content-hash dedup (rescues distinct files that
  share a name; reports true duplicates). Rate-safe parallel downloads.
- **Render annotations:** with `--render-annotations`, a PDF you've written on is
  flattened — handwriting, highlights, and connector lines drawn onto the page,
  matching reMarkable's own export — and that replaces the raw PDF in Drive.
  Re-rendered only when the document changes. The raw layers stay on the device.
- **Push (Drive → device):** drop a `.pdf`/`.epub`/`.md`/image into the Drive
  folder and it appears on the reMarkable in the matching folder. Markdown → EPUB
  and images → PDF are converted locally first. Never resurrects a file you
  deleted on the device (content-hash tombstones); deletions are quarantined to a
  Drive-side `deleted/` folder.
- **Diagrams:** a PDF from the tablet's Diagrams app carries its draw.io file; it is
  written beside the PDF as `.drawio`. A PDF that changes on the device (a diagram,
  an added note) is fetched again, unless it was changed in Drive too: then the
  Drive copy is kept.
- **Live watch:** `watch` runs continuously, cheaply polling for changes and
  syncing only when something actually changed.

## How it works

- **reMarkable side:** a pure-Python client for reMarkable's current cloud sync
  protocol (auth → content-addressable hash tree → blobs; server-side ingest for
  uploads). No Go/PHP tools, no abandoned libraries.
- **Annotations:** parsed with `rmscene` (latest — the current firmware format)
  and composited onto the PDF with `pymupdf` using a transform calibrated against
  a real device export.
- **Drive side:** writes straight to a mounted Google Drive for Desktop folder
  (default) — no OAuth needed; a Google Drive API backend is available via
  `--use-api`.
- **State** (`.rmsync/` inside the Drive folder) keeps the sync fast and correct:
  a hash cache, path↔device pairings, and deletion tombstones.

## Setup

```bash
uv sync --dev

# Register with reMarkable (one-time 8-char code from the reMarkable desktop/mobile app)
uv run remarkable-sync register <code>        # writes device_token.secret
```

The Drive folder is auto-detected from a mounted Google Drive for Desktop
(`My Drive/remarkable/`); pass `--drive-path` to override.

## Usage

```bash
# Pull everything down (add --render-annotations to flatten handwriting onto PDFs)
uv run remarkable-sync sync-down --render-annotations

# Two-way sync once (pull, then push new Drive files to the device)
uv run remarkable-sync sync --render-annotations

# Continuous live sync, checking every 30s
uv run remarkable-sync watch --interval 30 --render-annotations

# Push only
uv run remarkable-sync sync-up            # --dry-run to preview, --confirm from a cold state
```

`--dry-run` only holds back the push. In `sync` and `watch` the pull still runs and is remembered.

Secrets (`*.secret`, OAuth JSON) and the cached `manifest.json` are gitignored.

## Development

```bash
uv run pytest
```

Layout: `remarkable/` (sync-protocol client + tree model), `drive/` (filesystem +
API backends), `sync/` (pull/push/reconcile/watch/state), `annotate/` (annotation
rendering), `cli.py` (entry point).
