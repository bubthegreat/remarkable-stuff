# diagrams: draw.io on the tablet

An endless canvas for diagrams on a reMarkable Paper Pro: real shapes, draw.io's AWS icons, connectors that stay
attached, and handwriting that belongs to the shape you write it on. It opens and saves draw.io files (`.drawio`),
and nothing else.

![A diagram of a small AWS system in the app, with "RETRY?" written by hand on a note](docs/images/diagram.png)

## Status

Firmware 3.29.1.0. Tested in a virtual tablet ([`vm/`](../vm)); installed and started on a real one on 2026-12-17. Still to be
judged there: how fast the
marker feels, how the colours and the e-paper refresh look, and pinch to zoom.

## Using it

| | |
|---|---|
| **New diagram** | blank, or from a template: flowchart, org chart, mind map, swimlanes, timeline, kanban board |
| **Finger** | tap to select, drag to move, drag a corner to resize, drag the empty canvas to pan, pinch to zoom. While moving or resizing, edges and middles that come close to those of a shape nearby line up with it, and a dashed line shows it; otherwise the grid |
| **Sleep** | as in the reader: the power button, closing the cover, or the reader's "sleep after" time without use. The diagram is saved first, and the reader's sleep picture shows (see [`kit/`](../kit)) |
| **Marker** | writes on the shape under it, on a connector, or on the canvas |
| **Sketch** | draw a rough box, circle, triangle, right triangle, diamond or parallelogram, in one or more strokes, and it becomes a neat one; a triangle keeps its tip where you drew it. A line from shape to shape becomes a connector, and so does an arrow (a line with a head) that ends in the open. A box around shapes becomes a group. While writing, hold the marker still at the end of a drawing for the same |
| **Eraser** | the marker's other end, or **Erase**: rub writing away. Cross a connector, or a shape from outside, to delete it. Who starts inside a shape erases only the writing there. Groups are never erased this way |
| **Shapes** | choose or search, then tap for the usual size or drag to draw it |
| **Side bar** | below the tools are the shapes you pinned or used last. Hold one to pin it or take it off the bar; it comes back when you use it again. The arrows at the bottom move the bar to the other side |
| **Select** | tap it to choose: a box drawn with the marker takes what is all inside it, a lasso (any loop) what has its middle inside. Tapping shapes adds them or takes them away |
| **Connect** | tap it to choose the kind of connector: arrow, straight, curved, both ends, dashed, or a line without an arrow. Sketched connectors are of that kind too |
| **Blue arrows** | drag one from a selected shape to another shape to connect them. The connector leaves from that side. Drop it near a side of the other shape to end there, or on its middle to let the app choose. Drop it in the open and a shape like this one appears there, connected |
| **Connector ends** | a selected connector shows a circle at each end: drag one onto another shape, or into the open to leave it loose |
| **Bar for what is selected** | colours, covering or see-through, **Text** (size), **Line** (width), **Copy**, **Arrange**: to the front, one step forward or backward (past the next thing that overlaps), to the back, group or ungroup, lock in place |
| **Group** | a tap takes the whole group, the next tap what is in it; dragging moves the group. The same as draw.io's group |
| **Lock** | a locked shape cannot be moved, resized, erased or deleted, and its bar shows only **Unlock**. draw.io's own `locked` |
| **Pages** | in the top bar: go to a page, add one, rename this one |
| **Grid** | shows the steps that shapes snap to; every fifth line is stronger. The file remembers it |
| **Fit** | shows everything, as large as it goes |
| **Double tap** a shape | zooms in on it; everything you write then belongs to that shape |

What the marker draws with Sketch, and what it became, is noted in `/home/root/diagrams/.sketches.jsonl` (the
newest 2 MB). `tablet/tablet.sh pull` does not copy it; it is there to make the recognising of shapes better from real
drawings.

![Rough shapes drawn by hand, and what Sketch makes of them: a box, a right triangle and an arrow](docs/images/sketch.png)

*Left, written by hand; right, the same drawn with Sketch.*

<img src="docs/images/connect-menu.png" width="260" alt="The Connect menu: arrow, straight, curved, both ends, dashed, no arrow"> <img src="docs/images/shapes.png" width="480" alt="The shapes panel with draw.io's general shapes and the AWS groups">

*The Connect menu, and the shapes to choose from.*

Shapes that you drop in a VPC, subnet or other group belong to it and move along with it. Hold a group by its
border or title. Diagrams save themselves. They are in `/home/root/diagrams` on the tablet.

## On a tablet

Needs the base from [`setup/`](../setup) on the tablet; that README also says how to connect it.

    make build                          # the app (Docker, and the SDK image: "make setup" in ../vm)
    tablet/tablet.sh install            # copies files to /home; loads nothing. Stops if the base is missing
    ../setup/tablet.sh start            # restarts the reader with "Diagrams" in its side menu
    tablet/tablet.sh push my.drawio     # copy diagrams to the tablet
    tablet/tablet.sh pull               # and back, to ./diagrams

A restart of the tablet brings back the stock reader without the menu entry; run `start` again. To remove the app,
delete `/home/root/diagrams-app`, and in `/home/root/xovi` the files `exthome/qt-resource-rebuilder/diagrams.qmd`
and `scripts/post-start/60-diagrams.sh`. The diagrams stay.

## In the reader's library, and in Google Drive

    tablet/tablet.sh library off                   # stop it
    tablet/tablet.sh library on "Some diagram"     # only these diagrams
    tablet/tablet.sh library on                    # all of them again: the default

When the app closes, each diagram that changed goes into the folder "Diagrams" of the reader's library, as a PDF
with one page per page of the diagram. The draw.io file is attached to the PDF. The tablet's cloud sync takes it from
there, and [`sync/`](../sync) puts the PDF into Google Drive with the `.drawio` beside it.

One way only. The library belongs to you: a PDF you move, rename or write on keeps all that when the diagram changes,
and one you delete is not made again. A diagram that is renamed in the app keeps its PDF; a copy gets a new one.
The covers the reader had drawn for a changed PDF go to `/home/root/diagrams/.old-covers`, so that it draws new ones.

## Same as draw.io

![The same diagram drawn by this app (left) and by draw.io (right)](docs/images/drawio.png)

*Left, drawn by this app; right, by draw.io itself (`tools/compare.sh`). Connectors may take another route; what they
are attached to is the same.*

## Limits

- Shapes from other draw.io libraries (Azure, floor plans, mock-ups, …) show as a box with their name. They are kept
  as they are in the file.
- Connectors take their route by the same rules as draw.io's, but not always the same one. What they are attached to is exact.
- No editing of a connector's corners, no new pages, portrait only, one ink colour.
- In the library: handwriting in a PDF stays on its page when the diagram changes, but not on the shape it was next
  to. If a diagram loses pages, the reader keeps the empty ones.

## Parts

`src/` is the app (C++ and Qt Quick, with `qml/`), `tools/` makes the shape library, `patch/` and `tablet/` are the
menu entry and the scripts for the tablet. [How it works and why](docs/design.md).

## Licences

`make assets` downloads draw.io's shape libraries; they are not in this repository. Their terms: Apache 2.0, except
that the icons may not be used in Atlassian products or sold through Atlassian's marketplace. The AWS icons are
Amazon's, meant for architecture diagrams.
