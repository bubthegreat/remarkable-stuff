# Design

## What it is for

Mark a phrase in a PDF or e-book and write about it on a page of its own, in the same document, with links both ways
that also work outside the tablet.

Not in this version: notebooks (they have no PDF to hold a link).

## How a note is added

1. The patch notes the page, the phrase and its rectangle, and closes the document.
2. It writes `/run/notelinks/request`. The helper makes a new PDF with one more page and the two links,
   checks it, and renames it over the old one.
3. The patch reopens the document, waits for the page that was not there before, puts the pages back in the
   order they had with the new one last, and shows it on the bottom third. The reader itself sorts PDF pages before notebook
   pages whenever a PDF grows, older notes included.

The panel shows "Adding a note page" on the bottom third first. Then the screen is held: the reader's own
`RenderBlocker` stops all drawing, and e-paper keeps its picture without power, so closing, changing and reopening
the document cannot be seen. It is let go once the page and the note are in place, so the page changes once. The hold
ends by itself after 8 seconds unless it is renewed, and at once when the tablet goes to sleep. A white cover lies
behind it, in case the reader draws after all; it also keeps taps and ink off the closed document. If the reopened
document lacks the new page, the patch closes and opens it once more.

A page that was added while the screen was held is only drawn after it is let go, so the screen goes on once the note
is in place, and "Adding a note page" stays over it until its grid is there. Opening a note, switching notes and
"Full page" hold the screen the same way, and there the note is drawn before the screen goes on.

Measured in the virtual tablet by sampling the reader's screen memory every 20 ms (2026-12-20): adding a note went from
15 changes, 7 of them large and the page blank for most of it, to 3: the panel, the page with its new link, the grid.
Switching notes went from 4 to 1, a page turn with a note open from 3 to 1.

**Sleep.** While the tablet sleeps, every item counts as not visible. Decisions therefore go by own flags (`on`), not
by `visible`: before that, a note opened just before sleep was left half off its strip, and a note added across a
sleep left the cover on the screen.

## The note on the bottom third

- **A second copy of the reader's page view** (`DeviceSceneView`), so pen, eraser, selection and scrolling are the
  reader's own, and so is saving. Each view has its own pen area. Both may show the same page; they share its ink.
- **The page above keeps its size.** A smaller view would change its scale, because the reader fits e-books to the
  height of the view. The reader also does not scroll a page past its edge. So the whole view moves up by a third to
  show its lower end (`lifted`), which happens by itself when the phrase would be hidden.
- **The note is always fitted to the width**, also in e-books. The pen's width depends on that scale too.
- **No swipes from the top edge in the note.** In the reader they close the document or open the settings.
- The note tool redraws the selection only when the pen reaches another word, not at every letter.
- The page number does not pop up over the note when a page is turned.
- The helper lists the notes of a document when it is opened. A tapped link to one of them opens here; all other
  links jump as before. Until the list is there, so do these.
- The squares are part of the PDF page, so they show on other devices too. 45 pixels make 5 to the inch.

Considered: making the note the real page and showing the book as a look-only view above it. That needs only one pen
area, but nothing could be selected in the book while a note is open.

## How a note is deleted

1. When the page overview opens, the patch asks the helper which pages of the PDF are notes (`list`). The
   helper knows a note by its size and by the link behind its label, so older notes count too.
2. **Delete** in the overview closes the document, has the helper remove the links and the mark (`remove`),
   reopens it, and lets the reader delete the page. The page goes last because that is the edit that makes the
   document sync. If the helper fails, nothing is deleted and the reader says so.
   **Delete** above a note on the bottom third does the same for that one note, after a second tap within 3 s (a
   resting hand is not a tap, and a dialog would be two more screen changes). It comes back to the page that was
   read, not to the overview.
3. The page stays in the PDF, unused. Taking it out would renumber the pages that the reader refers to by number.

Notes that were deleted without the patch leave a blue phrase behind. The next deleted note in that document
cleans those up.

In an e-book the reader offers no "Delete" for pages of the PDF. The patch adds it when only linked notes (and
notebook pages) are selected. The reader then deletes them like any other page, and they stay deleted.

## Marking a phrase with the pen

- **The note tool** lies over the page and takes the pen away from it, as the reader's own selection handles do
  (`PenInputBlocker`). That gives the pen's position while it moves; the reader's strokes only tell their outline, and
  only at the end. Fingers pass through. The note's own page view is not covered, so the pen writes there.
- The ends of a phrase are moved to whole words. The reader looks for text in another thread and answers with a
  signal, so the tool asks one question at a time and keeps the answers about single words off the screen.
- **Its button** stands next to the reader's list of tools, because that list is compiled in.
- **Underline and hold** starts when the reader has straightened a line and the pen rests for another second.
  Lifting earlier is a straight line, as ever; moving on takes the selection back. The line is drawn when the pen
  lifts. "Add note" undoes it, but only if it is still the last thing drawn and its words are still selected.

## E-books

The reader turns an EPUB into a PDF and shows that, so a note is added the same way. A change of text size,
font or margins makes it write a new PDF. The links and the added pages are gone then: handwriting lands on
whatever page has that number, or is no longer shown if the book got shorter. For now the reader's question
before such a change says so. Better would be to find every phrase in the new PDF and link it again.

## The look of a link

Each line of the phrase gets a link and an underline. The letters are coloured by a blue area in "screen"
blend mode, which turns black into blue and leaves white alone. It is an annotation, so the page's own content
stays as it is. Drawn the same by MuPDF, PDFium and the reader.

## Approaches considered

- **Let the reader add the page, and write the links after the document is closed.** Chosen first, then
  dropped. The running reader ignores changes to its page list (`.content`) on disk. It saw a PDF that had
  grown and added a page of its own, so every note was split into a blank linked page and an unlinked one.
- **Change the PDF while the document is open.** The reader would still be working from the old file.
- **Write the links on a computer.** Needs the computer before links are permanent.
- **Close, change, reopen.** In use. The reader does its own bookkeeping, in both `.content` formats, and
  the handwriting that follows is the edit that makes the document sync.

## Rules that must hold

- The PDF changes only while its document is closed, and only by renaming a finished, checked file.
- Any problem leaves the PDF as it was, and the reader says why.
- The change is appended, so every byte of the original stays in the file. A PDF that MuPDF has to repair
  is the exception: it is written out in full.
- No extra files in the reader's library. One in a document's folder stopped that document from syncing.
- A note page is exactly one screen (1620 x 2160 at 226 dpi), or the reader scales the handwriting.
- The tablet allows 4 reader starts in 10 minutes and treats a reader that crashes on stopping as an
  emergency. `xovi/10-planned-restart*.sh` keep our own restarts from triggering either.
- The first start on a tablet is watched by `tablet/try.sh`, which raises that limit for a minute and returns
  to the stock reader at the first crash.
