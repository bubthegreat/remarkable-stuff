# notelinks: "Add note" in the reader

"Add note" for PDFs and e-books on a reMarkable Paper Pro. Mark a phrase, and a page of engineering paper opens on the bottom third of the screen, so you can write while you read on above it. The note is a page
at the end of the same document. The phrase turns into a blue, underlined link to the note, and the note links back.

Three ways to mark the phrase:

| | |
|---|---|
| The note button in the side bar | Drag the pen over the words and lift: the note opens. The button is for the book only. In the note the pen writes, so you can go back and forth without switching. Tap a pen to write in the book again |
| Any pen | Draw a line under the words and hold. The reader makes it straight; hold on for another second, and the words are selected. Then tap **Add note**. Your line goes, because the phrase gets an underline of its own. Needs "Enable shapes" in the reader's menu |
| A finger | Double tap a word, drag the ends, tap **Add note** |

Then:

| | |
|---|---|
| Open a note again | Tap its blue phrase |
| More room in the note | Swipe up or down in it, or tap **Full page** |
| The part of the book behind the note | Swipe up on the book; swipe down to get back |
| Back to the phrase, from any page | Tap the blue line at the top of the note |
| Read on | Turn pages as always. The note stays until you tap **Close**, or add or open another |
| Undo | The side bar's undo is for the half you wrote on last |

To delete a note, tap **Delete** above it, then **Tap again to delete** within 3 seconds. Holding its page in the page
overview and tapping **Delete** works too. Both take the link and the blue off the phrase as well.

The links are ordinary PDF links inside the document's own file. They work in the stock reader, on your
other devices and in any PDF viewer, with nothing installed there.

![A PDF page with a blue, underlined phrase, and the note page it links to, with a link back](docs/images/note-links.png)

*A made-up PDF after "Add note", as any PDF viewer shows it: the phrase links to the note page, which links back.*

## Status

Firmware 3.29.1.0. The first version (PDFs, with a box around the phrase) was tried on a real Paper Pro on
2026-12-16. E-books, the link style, the page order and deleting notes were tested in a virtual tablet
([`vm/`](../vm)), and so were the note on the bottom third and marking
phrases with the pen (2026-12-20).

## Use

Needs the base from [`setup/`](../setup) on the tablet; that README also says how to connect it.

    make build                      # the helper (Docker)
    tablet/tablet.sh install        # copies it to /home; loads nothing. Stops if the base is missing
    ../setup/tablet.sh start        # restarts the reader with "Add note"; goes back to stock if it crashes
    ../setup/tablet.sh stop         # stock reader again
    tablet/tablet.sh uninstall      # removes notelinks; the base stays

A restart of the tablet always brings back the stock reader; run `start` again for "Add note". Nothing is
written outside `/home`, apart from settings in memory that a restart clears.

If the tablet ever does not respond: hold the power button until it turns off, then turn it on.

`make test` runs the helper's tests. To try the kit on a virtual tablet, set `ANY_MODEL=1` and
`TABLET='docker exec -i rmspike-tablet-1 guest'`.

## Parts

| Folder | What it is |
|---|---|
| `patch/` | The reader patch: the menu entry, the note tool, the note on the screen; close, ask the helper, reopen, show the note; the same for deleting |
| `helper/` | A small C program on MuPDF that adds the page and the links, and removes the links |
| `tablet/` | Puts it on a tablet and takes it off again; starts the helper whenever the reader starts with xovi |

[How it works and why](docs/design.md)

## Undo

The first original of every changed PDF is kept in `/home/root/.local/share/notelinks/originals/`.

## Limits

- PDFs and EPUBs. Notebooks do not show "Add note"; password-protected PDFs are refused.
- **E-books: choose the text size before adding notes.** A new text size, font or margin makes the reader lay
  out the book again. That removes the links, and the notes move to other pages or disappear. The reader asks
  first, if the book has handwriting in it.
- A deleted note's empty page stays inside the PDF file, with its label. The reader does not show it, but another PDF viewer does.
- Notes from before the engineering paper stay blank. Only new ones get the squares.
- While a note is added the document closes and opens again, behind a held screen: "Adding a note page" for a few
  seconds, then the page changes once.
- Sync of an e-book with notes has not been tested yet.
- Each note makes the whole PDF sync again.
- The patch is for one firmware version. After an update, check it in the virtual tablet first. Links that
  already exist keep working either way.

The helper contains MuPDF, which is licensed under the AGPL. Keep that in mind before publishing a build.
