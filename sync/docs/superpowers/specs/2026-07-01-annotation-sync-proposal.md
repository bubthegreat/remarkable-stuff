# Annotation & Notes Sync — Initial Proposal

**Status:** proposal / exploration (2026-07-01). Not yet a committed design.

## The gap (confirmed on real data)

Today's device→Drive pull exports only a document's *original* payload (`.pdf`
/`.epub`). But when you write on the reMarkable, your handwriting is stored as
separate per-page `.rm` layers *beside* the original — and those never reach
Drive. A scan of 200 of your documents found handwriting on many PDFs, e.g.:

- `Document A.pdf` — **19** annotated pages
- `Document B.pdf` — **11**
- `Document C.pdf` — **10**
- plus native notebooks (`Notebook D`, chapter notes)

So the real goal is not "convert notebooks" — it is **capture the drawings and
annotations** for *both* annotated PDFs and native notebooks, and keep them in
sync. This proposal explores doing that with genuine understanding of the file
format (not a black-box converter) and with resilience to format changes.

## Understand the format natively (not blind conversion)

reMarkable's handwriting lives in the **`.rm` v6 "scene" format** (device
software v3+): a block-structured binary file describing a CRDT scene tree of
**lines** (stroke points with x/y, pressure, tilt, speed), **pen/brush type and
colour**, **layers**, **text** (typed-text glyph ranges with formatting), and
**scene info** (paper size, orientation).

We parse this with **`rmscene`** (ricklupton, actively maintained — v0.8.0 Apr
2026). It turns the binary into typed Python objects (`SceneTree`, `Line`,
`Point`, `GlyphRange`, `SceneInfo`, pen/colour enums). This is *native
understanding* — we work with the stroke/text model, choose how to render, and
can reason about every element — rather than shelling out to a converter.

`rmc` (same author) builds on `rmscene` to render a scene to SVG/PDF; we can
reuse its renderer for the stroke→vector step and add what it lacks (compositing
onto the original PDF — see below).

## Resilience to format changes (the key requirement)

reMarkable has changed this format before and will again. The design degrades
safely instead of breaking or silently losing ink:

1. **Version gate.** Every `.rm` file carries a version header. We read it first.
   Known/supported → render natively. Unknown/newer → fall to the ladder below.
2. **rmscene already tolerates the unknown.** By design, an unknown block type or
   a parse error yields an `UnreadableBlock` holding the raw bytes rather than
   crashing, and unparsed fields are preserved as raw bytes. So a *partly* changed
   format still renders the parts we understand and flags the rest.
3. **Never lose the source.** We always also store the raw `.rm` (and the device's
   own pre-rendered thumbnail/PDF if present) into Drive, so even a format we
   *cannot* render today is preserved for re-rendering later. Ink is never
   dropped just because our renderer lagged a firmware update.
4. **Loud, not silent.** An unrenderable/partial page is reported in the sync
   summary (e.g. "3 pages of X used an unsupported scene version — raw preserved")
   so you know to update the renderer, and the original PDF/notebook still syncs.
5. **Same guard covers PDFs and notebooks** — both use `.rm`, so one version-gate
   protects both, exactly as you noted.

## Two cases, one pipeline

Per document we already know its type and file list from the sync walk:

- **Native notebook** (only `.rm` pages, no base doc): render each page's scene to
  a PDF page (strokes + typed text on the correct paper size/template). Output: a
  single rendered PDF.
- **Annotated PDF / EPUB** (original payload **+** per-page `.rm` overlays):
  render each page's strokes to vector, then **composite onto the matching page of
  the original PDF**, applying the reMarkable-canvas→PDF-page coordinate transform
  (scale/offset; account for landscape and page size). Output: a flattened
  "annotated" PDF that looks like your marked-up page. This compositor is the one
  genuinely new piece (rmc renders strokes alone, not over the source).

Page↔`.rm` mapping comes from the document's `.content` page list (page order and
ids), which we already fetch during the walk.

## It rides on the sync we already have

Annotations changing **is already detected**: writing on a doc changes its `.rm`
content, which changes the document's content-addressable hash in the tree — the
same hash our sync compares. So we already know precisely *when* a PDF or notebook
was annotated or edited. The only new work is the **render/composite step** and
deciding **what to write to Drive**. Re-render only when the doc's hash changes
(cheap; not all 900 every run).

## Resolved decisions (2026-07-01)

1. **Replace with annotated version.** For docs that have ink, the Drive copy
   becomes the annotated/flattened render (no separate clean original in Drive).
   The raw `.rm` is still preserved (hidden) so nothing is truly lost, and the
   device retains the original. Docs with no ink stay as the plain original.
2. **Naming.** Same filename as the original (`Report.pdf`), content replaced.
3. **Fidelity bar: near-perfect required before shipping.** Rendering must closely
   match the device output (pens, pressure, highlighter, text) before we replace a
   Drive copy. The render-spike judges whether that bar is reachable with
   `rmscene`/`rmc`; if not, that gates the whole feature. Raw `.rm` preserved
   regardless.
4. **First cut: render-spike first,** then annotated-PDF compositing, then
   notebooks.

Still open: notebook output format (PDF vs also per-page PNG/SVG); how the
annotation pipeline tracks its own state so replacing the Drive copy doesn't
confuse the content-hash sync (annotated hash != original payload hash) — likely
key the pairing on the device doc's *full* content hash (which already changes
when ink changes).

## Ground-truth from a real device export (2026-07-02)

Compared a real reMarkable "Export → PDF" of the test doc against our renders:

- **Overflow question: answered — there is no overflow.** The export keeps the
  original page size (all pages exactly `612×792`) and fits *every* annotation on
  the page, including the pg3 margin note (fully readable on-page, not clipped).
  Our earlier "overflow" was purely a wrong transform. → **No page-extension
  policy needed; calibrate the transform to the export.**
- **No server-side render to reuse.** The sync cloud API returns only the *raw*
  input PDF ("not the rendered pdf with any markup"); reMarkable's export is
  rendered client-side. There is no documented cloud endpoint that returns the
  marked-up PDF, so we must render ourselves. **The manual export is our
  calibration ground truth**, not a runtime dependency.
- **Our transform over-scales (~2×) and shifts down.** On pg3 our composite spread
  the note ~2× wider and lower than the export. Fix: render ink via rmc (whose
  per-scene coordinates are correct) and apply a single canvas→page mapping
  calibrated once against the export, rather than a hand-rolled per-point
  transform.
- **Highlights + connectors are first-class.** The export shows yellow
  highlighter spans and a connector arrow that our crude renderer missed;
  rmscene 0.8.0 (`color_rgba` on GlyphRange/highlighter) + rmc render them.

**Net:** near-perfect is reachable by calibrating our compositor to the device's
own export. Save a device export per distinct page geometry as a regression
fixture; the on-page transform + highlights are the remaining fidelity work.

## Render-spike findings (2026-07-01, real data)

Ran the spike on `Document A.pdf` (19 annotated pages):

- **Native parse works.** rmscene extracts strokes cleanly (e.g. one page: 137
  strokes; another: 35 strokes / 871 points, pen/colour enums).
- **Format drift is real and already here.** rmscene **0.6.1** (the version `rmc`
  0.3.0 pins) warns *"some data has not been read… newer format than this reader
  supports"* on the user's files; rmscene **0.8.0** reads them with **zero
  warnings**. → **Depend on rmscene latest directly and own the rendering** rather
  than `rmc`; treat rmscene version as tracking device firmware.
- **Rendering is legible** when composited onto the original PDF page (parsed
  strokes drew as readable handwriting).
- **Alignment is the hard part for "near-perfect."** A naïve centred-x transform
  (`x + 1404/2`, screen-space y) put margin notes shifted right and clipped —
  because the reMarkable canvas extends beyond the PDF page and the page is
  fit/offset by values in `.content` (customZoom*, orientation) / SceneInfo
  (paper_size). Getting this exact (portrait/landscape, page-fit, margins) is the
  main engineering effort the near-perfect bar demands.
- **Page mapping is available.** `.content.pages` (ordered uuids) +
  `redirectionPageMap` map each `.rm` to its PDF page; per-page `.rm` blobs are
  fetchable via the normal sync path.

**Feasibility: yes.** "Near-perfect" is reachable but is real iterative work on
(1) the exact coordinate transform, (2) pen/pressure/highlighter/colour fidelity,
(3) typed-text rendering. Raw `.rm` is preserved throughout, so shipping can be
gated on hitting the fidelity bar without risking data.

## Spike v2 — transform validated + upstream renderer works (2026-07-01)

- **Coordinate transform SOLVED for on-page ink.** The `.content` fields give the
  exact fit: `zoomMode=bestFit`, canvas `1404×1872`, so for a `612×792` PDF page
  `scale = min(1404/612, 1872/792) = 2.294` (width-bound), x is centred
  (`x + 702`), y has a letterbox offset `(1872 − 792·scale)/2 ≈ 27.5`. Rendered
  page 4's note ("it's not coping with, it's driving and controlling it") — it
  lands **on the correct text line**, reads naturally. Confirmed correct.
- **Overflow is a real, separate concern.** Per-page ink bboxes show many notes
  in the right/bottom/left margins, extending past the page (x>612, y>792, x<0) —
  genuine margin writing. Near-perfect needs an overflow policy (extend the output
  page vs clip); pending decision.
- **Upstream renderer is high fidelity.** `rmc` (git `main`, `0.3.1-dev`) rendered
  page 4's strokes with clean pressure-sensitive pens — near device quality. Use
  it for the ink; we own only the composite (place rmc's ink, which is auto-
  cropped to its bbox, onto the PDF page via the validated transform).

## Upstream dependency plan + triage awareness

Per the owner's preference: **rely on upstream latest, own only what's forced.**
- **Parser:** `rmscene` **0.8.0** (latest) — reads the user's current format with
  zero warnings. Own nothing here.
- **Renderer:** `rmc` **git `main` (0.3.1-dev)** — high-fidelity strokes. Use it.
- **We own:** the reMarkable→PDF **composite transform** (no upstream composites
  ink onto the source PDF) + overflow policy + multi-page assembly.

**⚠️ Triage awareness (check first when annotation rendering misbehaves):**
- The **released** `rmc` 0.3.0 pins `rmscene >=0.6,<0.7` (0.6.1), which **fails on
  the current firmware format** ("some data has not been read"). We depend on
  `rmc` **git main** (requires `rmscene >=0.8,<0.9`) instead. When `rmc` cuts a
  release ≥0.3.1 pin to a released `rmscene`.
- **Format drift is the #1 suspect** for any fidelity regression: newer device
  firmware may emit `.rm` blocks that the pinned `rmscene` doesn't fully parse
  (it degrades to `UnreadableBlock`). First triage step: bump `rmscene`/`rmc` to
  latest and re-render a known file; the raw `.rm` is preserved so re-render is
  always possible.
- If upstream stalls behind firmware, only then fork/own the renderer.

## Suggested phasing

1. **Render spike** (like the read/write spikes): pull one real annotated PDF
   (e.g. `Document A.pdf`, 19 pages), parse its `.rm` with rmscene,
   render + composite onto the original, eyeball fidelity. Confirms feasibility
   and the coordinate transform before committing to a design.
2. Version-gate + raw-preservation harness (resilience first).
3. Annotated-PDF compositor → integrate into pull (render on hash-change).
4. Notebook renderer.
5. Fidelity iteration.

## Risks

- **Fidelity / firmware drift** — mitigated by the version gate + always
  preserving raw `.rm` + loud reporting.
- **Performance** — rendering is heavier than a byte copy; bounded by only
  re-rendering changed docs.
- **Dependency health** — `rmscene`/`rmc` are maintained but community projects;
  because we keep the raw `.rm`, we're never locked out if they stall.
