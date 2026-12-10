# remarkable-vm

A virtual reMarkable Paper Pro. It runs the tablet's real operating system and
reader app in QEMU and shows the screen in your browser. You can tap, swipe,
write with the pen, type, and log in over SSH.

```
git clone <this repo> && cd remarkable-vm
make setup      # about 10 minutes the first time
make run        # about 2 minutes; prints the URL
```

Then open <http://localhost:6080>. A new tablet starts in its setup wizard.

Needs Docker (with `docker compose`) and `make`. Tested on x86-64 Linux and
WSL2, with firmware 3.29.1.0. Nothing else has been tried.

## Using it

| Mouse / key  | Tablet input                         |
|--------------|--------------------------------------|
| left button  | finger: tap, swipe, drag             |
| right button | pen tip: write                       |
| middle button| pen eraser                           |
| wheel        | two-finger scroll                    |
| keyboard     | typing                               |
| F9           | power button: sleep and wake         |

The tablet sleeps after 20 minutes without input, as the real one does. Press
F9 to wake it. After about 12 hours without use it powers off; `make run`
starts it again.

| Command           | What it does                                           |
|-------------------|--------------------------------------------------------|
| `make run`        | start the tablet and the viewer; wait until it is ready |
| `make stop`       | power the tablet off cleanly                           |
| `make shell`      | root shell on the tablet                               |
| `make logs`       | follow the tablet's console                            |
| `make screenshot` | save the screen to `screenshot.png`                    |
| `make test`       | check a running tablet end to end                      |
| `make reset`      | factory reset: erase the tablet's `/home` and `/data`  |
| `make clean`      | remove the containers, images and all tablet data      |

`make run` is `docker compose up -d --wait`; plain `docker compose` commands
work too.

**SSH from your machine.** The tablet's SSH server is on `localhost:2222`.
Add your public key once, then use `ssh` and `scp` as usual:

```
docker compose exec -T tablet guest 'cat >> ~/.ssh/authorized_keys' < ~/.ssh/id_ed25519.pub
ssh -p 2222 root@localhost
```

**Scripting.** `rfb` inside the tablet container sends input and takes
screenshots, for automated tests:

```
docker compose exec -T tablet rfb tap 810 1915 sleep 2 shot > after.png
docker compose exec -T tablet rfb --help
```

## Firmware

The tablet's root filesystem holds reMarkable's proprietary software. It is
not in this repository and not in the container images. `make setup` fetches
the public update file for version 3.29.1.0, checks its SHA-256, and stores the
root filesystem from it in a Docker volume on your machine.

Two other sources, both a raw image of a Paper Pro root partition:

```
make setup FIRMWARE=root.img.gz      # a file (gzip or plain)
make setup TABLET=root@10.11.99.1    # your own tablet over SSH (developer mode); not tested yet
```

Other firmware versions print a warning and may not work: the kernel is built
from reMarkable's source for 3.29.

## How it works

Two containers, defined in `docker-compose.yml`:

- **tablet** runs QEMU. It boots reMarkable's own kernel, built from their
  published source with their Paper Pro configuration, on the firmware's root
  filesystem. The tablet's own systemd starts the reader app (`xochitl`).
- **viewer** is stock noVNC. It connects to the tablet's screen server.

The reader app is not patched. Everything the VM changes is in these places:

| Where | What |
|---|---|
| `tablet/kernel/rm-vm.config` | kernel options for QEMU's virtual hardware |
| `tablet/kernel/virt_orientation.c` | stand-in for the orientation sensor; the app will not start without one |
| `tablet/rm-vm.dts` | two device-tree nodes the app expects |
| `tablet/guest/` | files laid over the root filesystem, same paths: `fstab`, a login shell without the developer-mode check, the app's service additions, an SSH service, the key-store setup |
| `tablet/fbtap.c` | loaded into the app: serves its screen over VNC and creates the virtual touch screen, pen and keyboard |
| `tablet/entrypoint.sh` | puts the root filesystem together and starts QEMU; lists the tablet services that are switched off, and why |

Two stand-ins deserve a note:

- **Screen.** The app paints into an in-memory image and then drives the
  e-paper panel. `fbtap` serves that image. You see what the app drew at once;
  the slow refresh of real e-paper is not shown.
- **Key store.** The tablet keeps keys in secure hardware. In the VM, SoftHSM
  (a software key store) takes the place of that library.

## Limits

- The CPU is emulated in software: an x86 host cannot run ARM code natively.
  The VM has 4 cores like the tablet, but timing is not the tablet's.
- No battery (shows 0%), front light or Wi-Fi hardware. The tablet does have a
  wired network connection with internet access through Docker.
- Pen pressure and tilt are fixed values. Touch is one finger, plus the
  wheel's two-finger scroll.
- Signing in to a reMarkable account has not been tried.
- The viewer and SSH are reachable from your own machine only (`127.0.0.1`).
  The viewer has no password.
