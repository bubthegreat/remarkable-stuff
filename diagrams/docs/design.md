# Design

## The file format

`.drawio` is the closest thing to a common format for editable diagrams. draw.io publishes a schema, and Lucidchart
and Whimsical import it. Considered and dropped: Visio's `.vsdx` (read by more programs, but far harder to write;
draw.io converts to it), and JSON Canvas (open, but has no shapes).

The app keeps the XML of the file as it is and changes only what is edited, so that anything it does not know about
survives. `src/document.cpp` reads a list of cells from the XML after every change; it never writes the list back.

## Handwriting

Ink is stored the way draw.io stores freehand lines: a cell whose shape is a small drawing, `shape=stencil(…)`. It
is a child of the shape it was written on, so it moves along in draw.io too. `part=1` makes draw.io treat it as a
part of that shape. `ink=1` is our own mark.

Who gets a stroke: the shape under its start; else the piece written last, within 3 seconds and close by; else an
icon right above it, as names go under icons; else a connector; else the group or canvas.

Resizing a shape does not stretch its handwriting. It keeps its size and its relative place, and shrinks only if it
would no longer fit.

## Connectors

They are stored with the ids of both shapes and no route of their own, so they follow. `src/route.cpp` finds the
route: all pairs of sides, the fewest corners and the shortest way, never through either shape.

Moving an end changes `source`/`target` and the side (`exitX`/`entryX`…) only. A loose end is a `sourcePoint` or
`targetPoint` in the coordinates of the connector's parent, which stays: draw.io does not need it to hold both ends.

## Groups, locks, guides

All draw.io's own, so that a file looks and behaves the same there. A group is an invisible cell with the style
`group` whose children have coordinates relative to it; connectors between them go in too. A tap takes the
outermost group that is not chosen yet, as in draw.io. `locked=1` stops moving, resizing, erasing and deleting; it
does not stop writing on the shape. Guides line up the left, middle and right (top, middle, bottom) of what is
dragged with those of the shapes on the screen, within 10 pixels; where nothing lines up, the grid.

## Templates

`assets/templates/*.drawio`, plain draw.io files with draw.io's usual styles and colours, read well in grey.
"New diagram" copies one. Check a new one with the real draw.io and `diagrams_test --files`.

## Shapes

`tools/make-assets.mjs` runs draw.io's own code to read its icon files and its AWS menu, at a fixed version with
checksums. The icons are drawn by `paintStencil` from the same instructions that draw.io uses.

## On the tablet

Qt does not handle the marker on the tablet, so `src/pen.cpp` reads it from the kernel and passes taps on buttons
on as a mouse. Touches are ignored while the marker is near, because the hand rests on the screen.

The app takes the place of the reader, which starts again when the app ends. See `tablet/open.sh` for why that
needs care.

## Speed of the ink

Measured on a Paper Pro with `tools/latency.py`, from a replay through the real marker device (`src/trace.cpp`):

| | first version | now |
|---|---|---|
| marker to the first voltage on the panel | 622 ms | 43 ms |
| each marker sample to the display driver, median | 15.2 ms | 1.0 ms |
| the app is busy after the marker lifts, median / worst | 32 / 82 ms | 0.07 / 10 ms |

What made the difference, in this order:

1. The panel's refresh mode. In the standard one (UI), a refresh waits for the one before it, about 600 ms. "Pen"
   does not wait. The library has no headers; `src/epaper.cpp` looks its functions up by name. Switching the mode
   repaints the whole canvas (100 ms), so it happens while the marker still hovers. A quick patch around the tip
   only was slower: the spot it leaves is refreshed in the slow mode.
2. Finished strokes wait in memory and go into the document in bundles of up to 24. Before, every stroke unpacked
   and packed all the handwriting on its shape again.
3. Only the newest piece of a stroke is drawn, not the stroke from its start.
4. Qt's 5 ms wait before each frame is off, and saving waits until the marker has been away for a while.

The panel shows a new frame every 11.8 ms, and takes about 330 ms to turn a spot fully black. That is the limit.

## Saving

1.5 seconds after a change, and when the app closes. The file as it was before the session goes to `.backup`. If
the file was changed by someone else meanwhile, the app saves under a new name.

## Into the reader's library

`src/bookshelf.cpp`, run by `tablet/to-library.sh` after the app has ended and before the reader starts. The reader
must be stopped: it does not expect anyone else to write in its library, and its sync service stops with it.

- A separate run of the app (`--to-library`, no screen), not part of the app's own exit, so that a crash there costs
  no diagram. Killed after 30 seconds; the reader starts after 40 at most, whatever happens.
- Which PDF belongs to which diagram is in `.library.json` next to the diagrams. The entry is written before the
  files, and the PDF's `.metadata` last: a stop halfway leaves no second document, and the reader sees nothing
  until it is complete.
- A new document gets the `.content` that the reader would write on first opening it. Without it the reader shows
  "Page 1 of 0" and no cover until it is opened.
- Changing a PDF keeps its pages' ids, so handwriting stays. `lastModified` changes, which makes the cloud take the
  new PDF.
- The reader draws a cover only where there is none, so the old cover is moved out of the library.
- Page size: as large as the diagram at 100 units to the inch, the size the app shows at 100 %, but never smaller
  than the screen. A small diagram is not blown up.
- Considered: writing the library while the reader runs (it does not notice), and a separate document per version
  (handwriting and the place in the library would be lost each time).
