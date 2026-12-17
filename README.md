# remarkable-stuff

Tools for a reMarkable Paper Pro in developer mode, made for firmware 3.29.1.0.

| Folder | What it is | State |
|---|---|---|
| [`diagrams/`](diagrams) | An endless canvas for diagrams: draw.io files, AWS icons, connectors that stay attached, handwriting on shapes | In use on a real tablet |
| [`notelinks/`](notelinks) | "Add note" in the reader: links a phrase in a PDF or e-book to a handwriting page at the end. Also sets up xovi, which `diagrams` needs | In use on a real tablet |
| [`sync/`](sync) | Two-way sync between Google Drive and the reMarkable cloud, with handwriting drawn into the PDFs | In use |
| [`vm/`](vm) | The tablet's own operating system in a virtual machine, with its screen in your browser. Everything is tried here first | In use |

Each folder works on its own and has its own README, Makefile and tests.

## Start

You need Docker and `make`; `diagrams` also needs Node, and `sync` needs [uv](https://docs.astral.sh/uv/).

    make test                      # the tests of notelinks, diagrams and sync, on this computer
    cd vm && make setup && make run        # a virtual tablet at http://localhost:6080

On a real tablet, which must be in developer mode and reachable as `ssh remarkable`:

    cd notelinks && make kit && tablet/tablet.sh install && tablet/tablet.sh start
    cd diagrams && make build && tablet/tablet.sh install && tablet/tablet.sh start

`start` restarts the reader with both additions. A restart of the tablet always brings the stock reader back.

## How it fits together

    Google Drive  <-- sync -->  reMarkable cloud  <-->  tablet: the reader + notelinks
                                                                diagrams (its own files, not in the cloud yet)
    vm: stands in for the tablet when testing

## Before changing anything

Read [AGENTS.md](AGENTS.md). It is written for coding agents, but the part about what can go wrong on a real tablet
is for everyone.

## Not in here, and why

The tablet's firmware, its reader app and anything taken out of them are reMarkable's. The VM downloads the firmware
itself. draw.io's shape libraries are downloaded by `diagrams`. Tokens, the list of your documents and test documents
stay on your computer. There is no licence for this repository yet; the helper in `notelinks` contains MuPDF, which
is AGPL, so keep that in mind before publishing a build.
