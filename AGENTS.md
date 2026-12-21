# Guidance for agents

Projects for one person's reMarkable Paper Pro: `vm`, `setup`, `notelinks`, `diagrams`, `kit`, `sync`. A new app is built on
`kit`, so that it sleeps and refreshes as the others do. Read the README of the
folder you work in, and `docs/design.md` where there is one, before you change something.

## Rules for the real tablet

It is somebody's daily notebook, with documents that exist nowhere else.

1. **Try it in the VM first.** Then ask before you install something new, restart the reader or write outside
   `/home/root/{notelinks,diagrams-app,xovi}`. Never change the system partition without explicit agreement.
2. **Never stop the reader (`xochitl`) within 20 seconds of its start.** It is setting up the secure key store then.
   Stopped halfway, the key store hangs and every later start crashes with `Pkcs11(DeviceError, Initialize)` until the
   tablet reboots. This happened. The VM cannot show it, because its key store is software.
3. **The reader may start 4 times in 10 minutes** (5 with our scripts). One more, or a failure while it stops, means
   emergency mode and a reboot. Stop and start it only through `setup/on-tablet/10-planned-restart.sh` and
   `10-planned-restart-done.sh`, as `diagrams/tablet/open.sh` does. They take care of rules 2 and 3.
4. **Check that nobody is using it** before you take over the screen, and say so first.
5. Only look at what you need. Do not print names or contents of documents, tokens, Wi-Fi details or the root
   password, and never put them in the repository, a log or a message.
6. Deleting is for the owner. The scripts of the add-ons contain no `rm` on purpose; only the uninstall scripts
   remove what their own install put there.

A VM that is paired with the account is one of the owner's devices: what changes there changes everywhere.

## Rules for the repository

- Nothing of reMarkable's goes in: no firmware, no `xochitl`, no QML taken out of it, no waveforms. Patches name the
  things they change, and that is all.
- No account data: `*.secret`, `manifest.json`, `*.rm`, test documents. `.gitignore` covers them; check anyway.
- Tests use made-up names, not those of real documents.
- Commit when asked. No pushing without being told to.

## Working here

| | Build | Test | Try it |
|---|---|---|---|
| `vm` | `make setup` | `make test` (a running VM) | `make run`, screenshots with `rfb`, see its README |
| `setup` | `make` (the throwaway VM) | `make test` | `TABLET='docker exec -i CONTAINER guest' ANY_MODEL=1 ./tablet.sh …` |
| `notelinks` | `make build` | `make test` | `TABLET='docker exec -i CONTAINER guest' ANY_MODEL=1 tablet/tablet.sh …` |
| `diagrams` | `make build` | `make test` | the same `TABLET=…`, then `tablet/tablet.sh open` |
| `kit` | through an app that uses it | that app's `make test` | that app, in the VM |
| `sync` | `uv sync --dev` | `uv run pytest` | `--dry-run` first; `sync`, `sync-up` and `watch` write to the owner's account |

A new dependency on this computer goes into `setup/need.sh`; one on the tablet into `setup/connect.sh` and the base
(`BASE` there and in `on-tablet/install.sh`), so that a missing one is named instead of failing further on.

Python always through `uv`. The VM is an emulated CPU: use it for behaviour, never for speed.

`. tools/tryout.sh` gives you a throwaway VM with screenshots, taps and long presses. `diagrams/tools/compare.sh` draws a
file with our code and with the real draw.io, side by side. `diagrams/tools/bench/` measures the ink on a real tablet.

### What we know that is not obvious

- **The panel.** A refresh in the normal mode blocks for about 600 ms. Writing needs "Pen" mode, dragging "Animation".
  The display library has no headers; `diagrams/src/epaper.cpp` looks the functions up by name. Changing the mode of
  an item repaints all of it.
- **Speed is measured, not felt.** `diagrams/src/trace.cpp` replays strokes through the real marker device and notes
  when voltage reaches the panel; `tools/latency.py` reads the result. Measure before and after, one change at a time.
- **The marker.** Qt does not handle it on the tablet. Read it from the kernel (`diagrams/src/pen.cpp`).
- **QML patches** (`.qmd`) are for one firmware version. Before an update, `setup/check-firmware.sh VERSION` tries
  them all with that version in a VM of its own. A patch that does not fit is skipped with `[qmldiff]: Error` in the
  reader's log; the reader itself keeps running.
- **A PDF that grows** makes the reader sort its pages anew; changing an e-book's text size makes it a new PDF. See
  `notelinks/docs/design.md`.
- **draw.io files** are kept as they are, and only what is edited changes. Check a change with the real draw.io
  (image `rlespinasse/drawio-desktop-headless`) and with `diagrams_test --files FOLDER` on its sample files.
- **In QML**, a button in a list is destroyed when its model changes. Read what you need from it first.

## Style

Short files, few abstractions, comments that say why. Plain words in everything the owner reads, on the tablet too.
Say what was tested where: VM and real tablet are different claims.
