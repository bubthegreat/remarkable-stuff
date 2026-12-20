# vm: a virtual reMarkable

A virtual reMarkable Paper Pro. It runs the tablet's real operating system and
reader app in QEMU and shows the screen in your browser. You can tap, swipe,
write with the pen, type, and log in over SSH.

```
cd vm
make setup      # about 5 minutes the first time
make run        # about 2 minutes; prints the URL
```

Then open <http://localhost:6080>. A new tablet starts in its setup wizard.
The page shows the tablet's screen, with the controls listed beside it.

Needs Docker (with `docker compose`), `make` and a web browser. Nothing else
is installed on your machine. Tested on x86-64 Linux and WSL2, with firmware
3.29.1.0. Nothing else has been tried.

## Running your own app

`make app` builds a CMake project with reMarkable's SDK and runs it on the
tablet in place of the reader app. The SDK lives in its own container; your
project folder is mounted into it. For example, with reMarkable's examples:

```
git clone https://github.com/reMarkable/remarkable-developer-examples
make app APP=remarkable-developer-examples/hello_remarkable
```

The first run downloads the SDK (about 400 MB). The build goes to a
`build-rm` folder in your project. Ctrl-C ends the app and the reader app
returns. Edit your code and run `make app` again to see the change.

On the tablet, the app runs the way reMarkable's developer docs describe
(`QT_QUICK_BACKEND=epaper ./app -platform epaper`, reader app stopped).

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
| `make run`        | start the tablet; wait until it is ready               |
| `make app APP=dir`| build the project in `dir` with the SDK and run it     |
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

**Running something at boot.** If `/home/root/boot.sh` exists and is
executable, the tablet runs it once per boot, after the reader app's service
has started. A real tablet has no such file: there, boot additions are systemd
units in `/etc` on the root partition. The VM builds its root filesystem anew
at every start, so `/home` is the only place that lasts.

**Scripting.** `rfb` inside the tablet container sends input and takes
screenshots, for automated tests:

```
docker compose exec -T tablet rfb tap 810 1915 sleep 2 shot > after.png
docker compose exec -T tablet rfb --help
```

## Wi-Fi and the cloud

The reader app only goes online over Wi-Fi, so the VM simulates one: the
tablet is connected to a network called "reMarkable-VM" (Settings > Wi-Fi
shows it). Traffic reaches the internet through Docker. With that, Settings >
General > Account offers pairing with a reMarkable account, and the tablet's
cloud-sync service runs. Pairing works: the account lists the VM as an
"Unknown Device", and the tablet downloads the account's documents. From then
on the VM is one of your devices: what you change in it syncs to your account
and your other tablets.

## Firmware

The tablet's root filesystem holds reMarkable's proprietary software. It is
not in this repository and not in the container images. `make setup` fetches
the public update file for version 3.29.1.0, checks its SHA-256, and stores the
root filesystem from it in a Docker volume on your machine. Another version,
as an update would bring it (`/home` stays): `docker compose run --rm tablet
update VERSION [SHA256]`; `setup/check-firmware.sh` uses it on a VM of its own.

Two other sources, both a raw image of a Paper Pro root partition:

```
make setup FIRMWARE=root.img.gz      # a file (gzip or plain)
make setup TABLET=root@10.11.99.1    # your own tablet over SSH (developer mode); not tested yet
```

Other firmware versions print a warning and may not work: the kernel is built
from reMarkable's source for 3.29.

## How it works

One container (`docker-compose.yml`) runs QEMU. It boots reMarkable's own
kernel, built from their published source with their Paper Pro configuration,
on the firmware's root filesystem. The tablet's own systemd starts the reader
app (`xochitl`). The page at port 6080 (`tablet/index.html`) uses stock
noVNC's library, connected to the tablet's screen server. A second image,
`sdk/`, holds reMarkable's SDK and is used only by `make app`.

The reader app is not patched. Everything the VM changes is in these places:

| Where | What |
|---|---|
| `tablet/kernel/rm-vm.config` | kernel options for QEMU's virtual hardware and the simulated Wi-Fi radios |
| `tablet/kernel/virt_orientation.c` | stand-in for the orientation sensor; the app will not start without one |
| `tablet/rm-vm.dts` | two device-tree nodes the app expects |
| `tablet/guest/` | files laid over the root filesystem, same paths: `fstab`, a login shell without the developer-mode check, the app's service additions, an SSH service, the key-store setup, the Wi-Fi access point, the `run-app` helper |
| `tablet/fbtap.c` | loaded into whichever Qt app owns the screen: serves the screen over VNC and creates the virtual touch screen, pen and keyboard |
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
- No battery (shows 0%) or front light. Wi-Fi is one simulated network; the
  tablet's list of other networks stays empty.
- Pen pressure and tilt are fixed values. Touch is one finger, plus the
  wheel's two-finger scroll.
- The VM has no factory identity. A reMarkable account shows it as an
  "Unknown Device" with a made-up serial number.
- The viewer and SSH are reachable from your own machine only (`127.0.0.1`).
  The viewer has no password.
