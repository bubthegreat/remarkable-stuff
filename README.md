# remarkable-stuff

Tools for a reMarkable Paper Pro in developer mode, made for firmware 3.29.1.0.

<img src="diagrams/docs/images/diagram.png" width="480" alt="An AWS diagram drawn in the diagrams app, with handwriting on a note">

| Folder | What it is | State |
|---|---|---|
| [`diagrams/`](diagrams) | An endless canvas for diagrams: draw.io files, AWS icons, connectors that stay attached, handwriting on shapes. Can put each diagram into the reader's library as a PDF | In use on a real tablet |
| [`setup/`](setup) | Connecting the tablet, and the base that both add-ons need: xovi and safe restarts of the reader | In use on a real tablet |
| [`notelinks/`](notelinks) | "Add note" in the reader: links a phrase in a PDF or e-book to a handwriting page at the end | In use on a real tablet |
| [`sync/`](sync) | Two-way sync between Google Drive and the reMarkable cloud, with handwriting drawn into the PDFs | In use |
| [`kit/`](kit) | What our apps are built on, so they behave alike: sleep on the power button, the cover and after a while, the panel's refresh modes, the keyboard | Used by `diagrams` |
| [`vm/`](vm) | The tablet's own operating system in a virtual machine, with its screen in your browser. Everything is tried here first | In use |

Each folder has its own README, Makefile and tests. The two add-ons need `setup` on the tablet first.

## Start

You need Docker and `make`; `diagrams` also needs Node, and `sync` needs [uv](https://docs.astral.sh/uv/). The
Makefiles check and say what is missing.

    make test                      # the tests of notelinks, diagrams and sync, on this computer
    cd vm && make setup && make run        # a virtual tablet at http://localhost:6080

On a real tablet: first [connect it](setup/README.md#connect-the-tablet), then

    cd setup && make && ./tablet.sh install                   # the base
    cd notelinks && make build && tablet/tablet.sh install
    cd diagrams && make build && tablet/tablet.sh install
    setup/tablet.sh start                                      # the reader, with both

Every step checks what it needs first, and says what to do if something is missing. A restart of the tablet always
brings the stock reader back.

## How it fits together

    Google Drive  <-- sync -->  reMarkable cloud  <-->  tablet: the reader + notelinks
                                                                diagrams --(PDFs, when switched on)--> the reader's library
    vm: stands in for the tablet when testing

## Before changing anything

Read [AGENTS.md](AGENTS.md). It is written for coding agents, but the part about what can go wrong on a real tablet
is for everyone.

## Not in here, and why

The tablet's firmware, its reader app and anything taken out of them are reMarkable's. The VM downloads the firmware
itself. draw.io's shape libraries are downloaded by `diagrams`. Tokens, the list of your documents and test documents
stay on your computer. There is no licence for this repository yet; the helper in `notelinks` contains MuPDF, which
is AGPL, so keep that in mind before publishing a build.
