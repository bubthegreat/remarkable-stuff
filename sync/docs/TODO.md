# TODO / Known Issues

Prioritized backlog. The core two-way sync (pull, push, watch) and handwriting/
highlight rendering are functional; these are the next things to tackle.

## Next up

### 0. Trash / deletion not mirrored (device trash -> Drive `trash/`)
**Done.** Device->Drive trash mirroring is implemented: trashed docs
(`parent == "trash"` or `deleted`) are excluded from active sync and routed into
`remarkable/trash/<path>` instead. Design in
`docs/superpowers/specs/2026-07-08-trash-mirror-design.md`. The reverse direction
(Drive delete -> device trash) remains Phase 2 (see below).

### 1. Typed-text parser (newer RootTextBlock format)
Typed/keyboard notes (e.g. course notebooks) don't render.
The `.rm` contains a `RootTextBlock`, but the current firmware writes it in a
format newer than `rmscene` 0.8.0 (its latest release) can parse —
`TextDocument.from_scene_item` returns 0 paragraphs and rmscene warns "some data
has not been read". The drawing code (`annotate/composite.py::_draw_text`) is
already in place and will activate as soon as the text parses.

- **Option A:** wait for an `rmscene` release that supports the current firmware,
  then bump the dependency and re-render (raw `.rm` stays on the device).
- **Option B (this task):** write a custom parser for the newer `RootTextBlock`
  layout (reverse-engineer the trailing bytes rmscene leaves unread). Similar
  effort class to the sync15 client. Feed the parsed paragraphs to `_draw_text`.

### 2. Stroke rendering fidelity bugs
Reported from real output — handwriting on PDFs is drawn incorrectly:

- **(a) Line weight too heavy.** Strokes render with a fixed `width=1.4pt`
  (`annotate/composite.py::_draw_page`). Should derive width per stroke/segment
  from the pen type and per-point `width`/`pressure` (`rmscene` `Line.tool` and
  `Point.width`/`Point.pressure`), so fine pens look fine and pressure varies.
- **(b) Open shapes get closed / endpoints connected.** A bracket renders as a
  square and a curved line renders as a "bow" (a straight line joins the two
  endpoints) — the polyline is being closed. Investigate the pymupdf path
  construction in `_draw_page`: set `closePath=False` explicitly on
  `Shape.finish`, and confirm `draw_polyline`/`finish` isn't auto-closing.
  Consider drawing each stroke as an open bezier/polyline without a closing edge.

These are cosmetic/fidelity only — positioning and content are correct.

## Later / larger

- **Phase 2 reverse-deletion:** a file removed from an active Drive folder should
  propagate to the device (needs the manual sync15 root-commit / move-to-trash).
  Plus move/rename handling and richer conflict resolution. Design in
  `docs/superpowers/specs/2026-07-01-reverse-sync-and-reconciliation-design.md`.
- **Legacy v5 `.rm`:** `rmscene` is v6-only, so v5 pages render blank and are
  skipped. A v5 parser (or an old renderer) would recover ~5 legacy notebooks.
- **rmc pen-shape fidelity:** optionally render strokes via `rmc` (git main) for
  higher pen-shape fidelity instead of the direct pymupdf polylines. Note: `rmc`
  auto-crops to the ink bbox, so absolute placement needs handling.
- **Deployment:** package the local `watch` for always-on use, or the k8s CronJob
  path (needs a Drive mount or the API backend + AWS Secrets Manager).

## Triage note (format drift)
The device firmware runs ahead of `rmscene`/`rmc` releases. When annotation
rendering regresses or new content types appear blank, **first bump
`rmscene`/`rmc` to latest and re-render** — the raw `.rm` always stays on the
device, so no annotation data is ever lost.
