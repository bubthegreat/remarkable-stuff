#!/usr/bin/env bash
# Back up a reMarkable Paper Pro (developer mode) over SSH, to this computer.
#
# What is saved, and why:
#   raw  boot0, boot1         bootloader areas (4 MB each)
#   raw  data   (p1)          device data: TEE storage, boot-slot marker, config
#                             (mounted read-write: the raw copy is a live snapshot;
#                             restore from the data.tar.gz file copy)
#   raw  root_a (p2), root_b (p3)   both OS slots (A/B); fallback reference only.
#        The supported way to reinstall the OS is reMarkable's recovery tool
#        (`rm_recover restore`), which downloads an official image.
#   tree /home                documents, settings, Wi-Fi, SSH keys (file level,
#                             copied with rsync so a dropped link can resume)
#   tar  /data                same partition as above, file level
#   tar  /var/lib/remarkable  the small "persist" area
#   info manifest.txt         versions, partitions, mounts, boot args
# Not saved:
#   raw  home (p5)            encrypted with a key held in the device's secure
#                             hardware; unreadable after a factory reset. The
#                             file-level /home copy is the restorable one.
#   swap (p4)                 temporary, re-created at boot.
#
# Read-only partitions are checked against a sha256 taken on the tablet; live
# data is checked with gzip's stream CRC; /home is checked with a second rsync
# pass. Re-running the script skips pieces that already verified, so an
# interrupted run resumes. The folder name carries the date: to continue a run
# from an earlier day, pass --dest with that folder.
# Keep the tablet awake while this runs: its Wi-Fi turns off when it sleeps.
#
# The backup holds secrets (cloud tokens, Wi-Fi passwords, SSH host keys).
# It is written with owner-only permissions; keep it off shared storage.
#
# Usage: scripts/backup-tablet.sh [--host SSH_HOST] [--dest DIR]
set -euo pipefail

HOST="remarkable"
DEST_ROOT="$HOME/remarkable-backups"
DEST=""

while [[ $# -gt 0 ]]; do
  case "$1" in
    --host) HOST="$2"; shift 2 ;;
    --dest) DEST="$2"; shift 2 ;;
    -h|--help) sed -n '2,34p' "$0"; exit 0 ;;
    *) echo "unknown option: $1" >&2; exit 2 ;;
  esac
done

say() { printf '\n==> %s\n' "$*"; }
die() { printf '\nERROR: %s\n' "$*" >&2; exit 1; }
rsh() { ssh -o ConnectTimeout=10 -o ServerAliveInterval=15 "$HOST" "$@"; }

rsh true || die "cannot SSH to '$HOST'. Run scripts/bootstrap-tablet.sh first."

FW="$(rsh "grep '^IMG_VERSION=' /etc/os-release | cut -d'\"' -f2")"
[[ -n "$FW" ]] || die "could not read the firmware version"
DEST="${DEST:-$DEST_ROOT/$(date +%F)-fw$FW}"
umask 077
mkdir -p "$DEST"
chmod 700 "$DEST_ROOT" "$DEST" 2>/dev/null || true
say "Backing up $HOST (firmware $FW) to $DEST"

# --- manifest -------------------------------------------------------------------
# shellcheck disable=SC2016  # expanded on the tablet, not here
rsh 'set +e
  echo "# taken: $(date -u +%FT%TZ)"
  echo "## os-release"; cat /etc/os-release
  echo "## uname"; uname -a
  echo "## cmdline"; cat /proc/cmdline
  echo "## partitions"; cat /proc/partitions
  echo "## partlabels"; ls -l /dev/disk/by-partlabel/
  echo "## mounts"; mount
  echo "## df"; df -h
  echo "## boot slot"; cat /data/rm_last_boot_from 2>/dev/null' > "$DEST/manifest.txt"
echo "manifest.txt written"

# --- raw images -------------------------------------------------------------------
raw_image() {  # name device [live]
  # Read-only partitions: sha256 on the tablet, then compare with our copy.
  # "live" (mounted read-write) partitions change between reads, so the copy
  # is checked with gzip's built-in CRC instead and its own sha256 recorded.
  local name="$1" dev="$2" live="${3:-}" out="$DEST/$1.img.gz"
  if [[ -f "$out.verified" ]]; then echo "$name: already verified, skipping"; return; fi
  say "Raw image: $name ($dev)"
  local want got
  rsh "dd if=$dev bs=4M 2>/dev/null | gzip -1" > "$out.part"
  gzip -t "$out.part" || die "$name: compressed stream is damaged. Re-run to retry."
  got="$(gzip -dc "$out.part" | sha256sum | cut -d' ' -f1)"
  if [[ -z "$live" ]]; then
    want="$(rsh "sha256sum $dev" | cut -d' ' -f1)"
    [[ "$want" == "$got" ]] || die "$name: checksum mismatch (tablet $want, copy $got). Re-run to retry."
  fi
  mv "$out.part" "$out"
  printf '%s  %s.img\n' "$got" "$name" > "$out.verified"
  echo "$name: verified ($(du -h "$out" | cut -f1) compressed)"
}

raw_image boot0  /dev/mmcblk0boot0
raw_image boot1  /dev/mmcblk0boot1
raw_image data   /dev/mmcblk0p1 live
raw_image root_a /dev/mmcblk0p2
raw_image root_b /dev/mmcblk0p3

# --- file-level archives ------------------------------------------------------------
# Sent as a gzip stream. gzip carries a CRC of the whole stream, so `gzip -t`
# proves the copy arrived intact; the archive must also list cleanly.
file_archive() {  # name dir
  local name="$1" dir="$2" out="$DEST/$1.tar.gz"
  if [[ -f "$out.verified" ]]; then echo "$name: already verified, skipping"; return; fi
  say "Files: $name ($dir)"
  rsh "tar -C $dir -cf - . | gzip -1" > "$out.part"
  gzip -t "$out.part" || die "$name: compressed stream is damaged. Re-run to retry."
  local entries
  entries="$(tar -tzf "$out.part" | wc -l)" || die "$name: archive does not list cleanly"
  mv "$out.part" "$out"
  printf '%s  %s.tar.gz\n' "$(sha256sum "$out" | cut -d' ' -f1)" "$name" > "$out.verified"
  echo "$name: verified ($(du -h "$out" | cut -f1), $entries entries)"
}

# /home is several GB and the tablet's Wi-Fi drops, so it is copied file by
# file with rsync, which continues where it stopped. This script does not run
# as root, so owners and modes are kept in extended attributes (--fake-super).
file_tree() {  # name dir
  local name="$1" dir="$2" out="$DEST/$1" attempt left
  local via="ssh -o ConnectTimeout=10 -o ServerAliveInterval=15"
  if [[ -f "$out.verified" ]]; then echo "$name: already verified, skipping"; return; fi
  say "Files: $name ($dir), resumable"
  mkdir -p "$out"
  for attempt in 1 2 3 4 5 6; do
    if rsync -a --partial --fake-super --info=stats1 -e "$via" "$HOST:$dir/" "$out/"; then break; fi
    [[ $attempt -lt 6 ]] || die "$name: the copy kept failing. Wake the tablet and re-run to continue."
    echo "$name: connection dropped; retrying in 20 s (attempt $attempt of 6)"; sleep 20
  done
  # Second pass, dry run: files it would still send changed on the tablet meanwhile.
  left="$(rsync -a -n --fake-super --out-format='%n' -e "$via" "$HOST:$dir/" "$out/" | grep -vc '/$' || true)"
  printf 'rsync copy of %s: %s files; %s changed on the tablet during the copy\n' \
    "$dir" "$(find "$out" -type f | wc -l)" "$left" > "$out.verified"
  echo "$name: verified ($(du -sh "$out" | cut -f1), $(find "$out" -type f | wc -l) files, $left changed during the copy)"
}

file_archive data    /data
file_archive persist /var/lib/remarkable
file_tree    home    /home

# --- restore notes ----------------------------------------------------------------
cat > "$DEST/RESTORE.md" <<'EOF'
# Restoring this backup

All restores need SSH access (developer mode). Stop the reader app first so it
does not write while files change, and start it again afterwards; on the
Paper Pro it must be running for the next boot to unlock storage.

## Documents and settings (the common case)
    ssh remarkable 'systemctl stop xochitl'
    rsync -a --fake-super home/ remarkable:/home/
    ssh remarkable 'systemctl start xochitl'

## OS will not boot
Use reMarkable's recovery tool (`rm_recover restore`, or the Windows desktop
app). It reinstalls an official OS and turns developer mode off. Re-enabling
developer mode factory-resets the tablet; then restore home/ as above.

## Raw OS images (root_a / root_b / boot0 / boot1 / data)
Reference copies of the exact system as it was. Writing them back is an
advanced, untested path (for example `dd` to the inactive root slot); prefer
the recovery tool. Check images with: gzip -dc root_b.img.gz | sha256sum
and compare against root_b.img.gz.verified.
EOF

chmod -R go-rwx "$DEST"
say "Done: $DEST"
ls -lh "$DEST"
