#!/bin/sh
# Runs inside the "tablet" container.
#   (no argument)  boot the tablet
#   download       fetch the tablet's firmware (the tested version), unless one is already here
#   import         read a Paper Pro root partition image from stdin and use it as the firmware
#   update V [SHA] fetch the public update file of firmware V and use it, as an update would: /home stays
#   reset          factory reset: erase the tablet's /home and /data
set -eu

STATE=/state
FIRMWARE=$STATE/firmware.img

# The tested firmware: the public update file for the Paper Pro ("ferrari").
VERSION=3.29.1.0
UPDATE_URL=https://remarkable-software.s3.us-east-2.amazonaws.com/remarkable-production-image-$VERSION-ferrari-public.swu
UPDATE_SHA256=b94772f860ba8273a35b0dea24d1b74c28b6e8af718f7767c7417687721e2401

die() { echo "error: $*" >&2; exit 1; }

import() {
    cat > $FIRMWARE.new
    version=$(debugfs -R "cat /usr/lib/os-release" $FIRMWARE.new 2>/dev/null | sed -n 's/^IMG_VERSION="\(.*\)"/\1/p')
    [ -n "$version" ] || { rm -f $FIRMWARE.new; die "this is not a reMarkable root partition image"; }
    # keep the filesystem only; what follows it in the partition is not needed
    truncate -s "$(dumpe2fs -h $FIRMWARE.new 2>/dev/null |
        awk -F: '/^Block count/ { n = $2 } /^Block size/ { s = $2 } END { print n * s }')" $FIRMWARE.new
    mv $FIRMWARE.new $FIRMWARE
    echo "firmware $version imported"
    [ "$version" = $VERSION ] || echo "warning: only firmware $VERSION has been tested"
}

# The update file is a cpio archive; the root filesystem is its one gzip member.
download() {
    if [ -f $FIRMWARE ]; then echo "firmware already present"; return; fi
    echo "downloading firmware $VERSION (about 230 MB)"
    curl -fL --progress-bar -o $STATE/update.swu $UPDATE_URL
    echo "$UPDATE_SHA256  $STATE/update.swu" | sha256sum -c --quiet
    cpio -i --quiet --to-stdout '*.gz' < $STATE/update.swu | gunzip | import
    rm $STATE/update.swu
}

# Another version, for trying it (setup/check-firmware.sh). Without a checksum the file is taken as it comes,
# and its checksum is printed so that it can be noted.
update() {
    [ -n "${1:-}" ] || die "which version? e.g. update 3.30.0.0"
    echo "downloading firmware $1"
    curl -fL --progress-bar -o $STATE/update.swu \
        "https://remarkable-software.s3.us-east-2.amazonaws.com/remarkable-production-image-$1-ferrari-public.swu" ||
        die "no public update file for $1"
    if [ -n "${2:-}" ]; then echo "$2  $STATE/update.swu" | sha256sum -c --quiet
    else echo "sha256 of the update file: $(sha256sum < $STATE/update.swu | cut -d' ' -f1)"; fi
    cpio -i --quiet --to-stdout '*.gz' < $STATE/update.swu | gunzip | import
    rm $STATE/update.swu
}

# Copy every file under /vm/guest into the root filesystem image, same path.
add_guest_files() {
    cd /vm/guest
    {
        find . -mindepth 1 -type d | sort | sed 's|^\.|mkdir |'          # existing directories are left alone
        find . -type f | sed 's|^\.||' | while read -r f; do
            echo "rm $f"
            echo "write /vm/guest$f $f"
            if [ -x ".$f" ]; then echo "set_inode_field $f mode 0100755"; fi
        done
    } > /tmp/guest.debugfs
    debugfs -w -f /tmp/guest.debugfs "$1" >/dev/null 2>&1
    find . -type f | sed 's|^\.||' | while read -r f; do
        debugfs -R "cat $f" "$1" 2>/dev/null | cmp -s - ".$f" || die "could not add $f to the root filesystem"
    done
    cd /
}

qemu() {    # $1: machine option suffix; rest: extra arguments
    machine=virt$1; shift
    # Services switched off: they need hardware the VM does not have (encrypted
    # /home and swap, the secure key store, the factory partition, USB, the pen
    # radio), ask first-boot questions on the console, put the whole machine to
    # sleep, or react to failures by entering emergency mode.
    masked="systemd-firstboot.service homecryptor.service swapcryptor.service dm-persist-create.service
            growpart-home.service growfs-home.service tee-supplicant.service keystore.service
            usb-ether-once.service marker-manager.service slumber-metrics.service
            remarkable-enable-slumber.service remarkable-enable-slumber.timer rm-sanity.service rm-sanity.timer
            remarkable-fail.service rm-emergency.service"
    # noload: mount root without its journal; an image copied from a tablet has
    # journal settings that this mount would otherwise reject
    cmdline="root=/dev/vda ro rootfstype=ext4 rootflags=noload console=ttyAMA0 panic=5 systemd.gpt_auto=no systemd.firstboot=off"
    for unit in $masked; do cmdline="$cmdline systemd.mask=$unit"; done

    # 4 cores and virtio devices; the 405x1084 "display" is what the app's e-paper
    # engine drives (panel signal data, not a picture). Disks are listed in reverse:
    # QEMU numbers them from the last one, so root is /dev/vda.
    qemu-system-aarch64 -machine "$machine" -cpu cortex-a53 -smp 4 -m 2048 -display none -no-reboot \
        -global virtio-mmio.force-legacy=false \
        -device virtio-gpu-device,xres=405,yres=1084 \
        -device virtio-rng-device \
        -netdev user,id=net,hostfwd=tcp::22-:22,hostfwd=tcp::5901-:5901 -device virtio-net-device,netdev=net \
        -drive if=none,id=home,file=$STATE/home.img,format=raw -device virtio-blk-device,drive=home \
        -drive if=none,id=data,file=$STATE/data.img,format=raw -device virtio-blk-device,drive=data \
        -drive if=none,id=root,file=/tmp/root.img,format=raw -device virtio-blk-device,drive=root \
        -kernel /vm/Image -append "$cmdline" -serial stdio "$@" < /dev/null
}

run() {
    [ -f $FIRMWARE ] || die "no firmware yet; run: make setup"

    # root filesystem = firmware + guest files; rebuilt on every start, never written by the tablet
    cp $FIRMWARE /tmp/root.img
    add_guest_files /tmp/root.img

    # first start: empty /home (with an SSH key for "make shell") and /data
    if [ ! -f $STATE/home.img ]; then
        rm -f $STATE/ssh_key $STATE/ssh_key.pub
        ssh-keygen -q -t ed25519 -N "" -C rm-vm -f $STATE/ssh_key
        mkdir -p -m 700 /tmp/home/root/.ssh
        cp $STATE/ssh_key.pub /tmp/home/root/.ssh/authorized_keys
        mkfs.ext4 -q -L home -d /tmp/home $STATE/home.img 8G
    fi
    [ -f $STATE/data.img ] || truncate -s 128M $STATE/data.img      # the tablet formats it itself

    # hardware description: QEMU's own for this machine, plus rm-vm.dts
    qemu ,dumpdtb=/tmp/virt.dtb >/dev/null 2>&1 || true
    dtc -q -@ -O dtb -o /tmp/rm-vm.dtbo /vm/rm-vm.dts
    fdtoverlay -i /tmp/virt.dtb -o /tmp/rm-vm.dtb /tmp/rm-vm.dtbo

    # browser viewer: noVNC on port 6080, bridged to the tablet's screen server
    websockify --web /usr/share/novnc 6080 127.0.0.1:5901 >/dev/null 2>&1 &

    rm -f /tmp/ready
    qemu "" -dtb /tmp/rm-vm.dtb &
    pid=$!
    # ready (the container's health check) = the reader app has drawn its first screen
    { until rfb drawn; do sleep 3; done; touch /tmp/ready; } &
    trap 'echo "powering off"; guest poweroff || kill $pid' TERM INT
    while kill -0 $pid 2>/dev/null; do wait $pid || true; done
}

case "${1:-run}" in
    run)      run ;;
    download) download ;;
    import)   import ;;
    update)   shift; update "$@" ;;
    reset)    rm -f $STATE/home.img $STATE/data.img $STATE/ssh_key $STATE/ssh_key.pub; echo "tablet data erased" ;;
    *)        die "unknown command: $1" ;;
esac
