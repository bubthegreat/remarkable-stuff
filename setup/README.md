# setup: the tablet, and what the add-ons share

Everything a reMarkable Paper Pro needs before [`notelinks/`](../notelinks) or [`diagrams/`](../diagrams) can go on
it: a connection from this computer, and a **base** on the tablet. The base is [xovi](https://github.com/asivery/xovi),
which loads changes into the reader, and scripts that restart the reader safely. Both add-ons check for it and stop
with a clear message if it is missing or too old.

## Connect the tablet

Once, and only the first time. reMarkable's [developer mode page](https://developer.remarkable.com/documentation/developer-mode)
is the reference for steps 1 and 2.

1. **Developer mode.** Settings → General → Paper Tablet → Software → Advanced → Developer Mode. **This resets the
   tablet to factory settings:** sync everything to the cloud first. A warning shows at every start from then on.
2. **The password.** Settings → General → Help → About → Copyrights and Licenses, under "General Information".
3. **An SSH name.** With the USB cable in, the tablet is `10.11.99.1`. Add to `~/.ssh/config`:

       Host remarkable
           HostName 10.11.99.1
           User root

   Then `ssh-copy-id remarkable`, with the password from step 2, so that nothing asks for it again.
4. **Optional: Wi-Fi.** Over USB, run `ssh remarkable rm-ssh-over-wlan on`, then put the tablet's Wi-Fi address in
   place of `10.11.99.1`.
5. **Check:** `./tablet.sh check` says `ready` and how much space is free.

If the tablet ever does not start: hold the power button until it turns off, then turn it on. If that does not help,
[recovery mode](https://developer.remarkable.com/documentation/recovery-mode).

## Install the base

    make                  # downloads xovi, and makes its index of the reader's names in the throwaway virtual tablet
    ./tablet.sh install   # copies the base to /home on the tablet; loads nothing

`make` needs Docker and the throwaway virtual tablet (`cd ../vm && make setup && docker compose -p rmspike up -d`).
It says so if either is missing.

Then install the add-ons you want, and start them all at once:

    ../notelinks/tablet/tablet.sh install
    ../diagrams/tablet/tablet.sh install
    ./tablet.sh start     # restarts the reader with everything installed; back to stock if it crashes

A restart of the tablet always brings back the stock reader; run `start` again. `./tablet.sh stop` does the same on
purpose, `status` says what is loaded, and `uninstall` removes the base once the add-ons are gone.

## Before a firmware update

The patches fit one firmware version, and the scripts refuse any other. Before the tablet updates, try the new
version in a virtual tablet of its own:

    ./check-firmware.sh 3.30.0.0         # the version the tablet offers

It copies the throwaway virtual tablet, updates the copy as the tablet would (with reMarkable's public update file),
makes the index of names for it, installs the base and both add-ons, and starts the reader with them. It lists what
works and what does not; nothing on the real tablet, nor in the other virtual tablets, changes. When everything works
it prints the four things to change to move to that version. Until then, postpone the update on the tablet, or update
and use the stock reader: the scripts say which version they fit, and `start` refuses until they fit the new one.

## What it puts where

Only `/home/root/xovi`. A restart of the reader leaves settings in `/run`, which a restart of the tablet clears; see
the comments in `on-tablet/10-planned-restart.sh` for why they are needed.

| File | What it is |
|---|---|
| `connect.sh` | How the scripts reach the tablet, and the checks they make before they change anything |
| `need.sh` | Which programs this computer needs, and where to get them |
| `make-index.sh` | xovi's index of the reader's names, made in the virtual tablet |
| `check-firmware.sh` | tries a firmware version in its own virtual tablet, `rmfw` (`fw-compose.yml`: no ports) |
| `on-tablet/` | What runs on the tablet: install, the watched start, the safe restarts, uninstall |

`make test` checks the messages for a tablet that cannot be reached, is the wrong one, or lacks the base.
