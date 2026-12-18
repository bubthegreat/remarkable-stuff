# notelinks: "Add note" in the reader

"Add note" for PDFs and e-books on a reMarkable Paper Pro. Select a phrase, tap **Add note**, and a blank page for
handwriting opens at the end of the same document. The phrase turns into a blue, underlined link to the note, and the note
links back.

To delete a note, hold its page in the page overview and tap **Delete**. That takes the link and the blue off the
phrase as well.

The links are ordinary PDF links inside the document's own file. They work in the stock reader, on your
other devices and in any PDF viewer, with nothing installed there.

![A PDF page with a blue, underlined phrase, and the note page it links to, with a link back](docs/images/note-links.png)

*A made-up PDF after "Add note", as any PDF viewer shows it: the phrase links to the note page, which links back.*

## Status

Firmware 3.29.1.0. The first version (PDFs, with a box around the phrase) was tried on a real Paper Pro on
2026-12-16. E-books, the link style, the page order and deleting notes were tested in a virtual tablet
([`vm/`](../vm)).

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
| `patch/` | The reader patch: the menu entry, then close, ask the helper, reopen, jump to the note; the same for deleting |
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
- Sync of an e-book with notes has not been tested yet.
- Each note makes the whole PDF sync again.
- The patch is for one firmware version. After an update, check it in the virtual tablet first. Links that
  already exist keep working either way.

The helper contains MuPDF, which is licensed under the AGPL. Keep that in mind before publishing a build.
