#!/usr/bin/env bash
# Bootstrap a USB-connected reMarkable (developer mode) for remote work over Wi-Fi.
#
# One-time, over USB (asks for the tablet's root password once):
#   1. installs a dedicated SSH key in /home/root/.ssh/authorized_keys
#      (/home survives reboots and firmware updates)
#   2. runs `rm-ssh-over-wlan on` (reMarkable's own switch; it sets a flag on
#      the home partition and leaves the root filesystem read-only)
#   3. reads the tablet's Wi-Fi address
# Then, over Wi-Fi: checks that key login works and writes a `Host remarkable`
# entry to ~/.ssh/config, so `ssh remarkable` just works.
#
# Before running:
#   - Tablet in developer mode, awake, unlocked, connected to Wi-Fi in its
#     own Settings, and plugged in by USB.
#   - Root password: tablet Settings > General > Help > About >
#     Copyrights and Licenses > General Information.
#   - Run it in your own terminal: the password prompt needs a real TTY.
#
# WSL: the USB link (10.11.99.1) exists only on the Windows side, so the USB
# step uses Windows' ssh.exe when Linux ssh cannot reach the tablet.
#
# If SSH over Wi-Fi is already on, skip USB with --via <tablet-ip>.
#
# Usage: scripts/bootstrap-tablet.sh [--via HOST] [--host-alias NAME] [--key PATH] [--no-ssh-config]
set -euo pipefail

USB_IP="10.11.99.1"
VIA=""
ALIAS="remarkable"
KEY="$HOME/.ssh/remarkable_ed25519"
WRITE_CONFIG=1
SSH_CONFIG="${SSH_CONFIG:-$HOME/.ssh/config}"

while [[ $# -gt 0 ]]; do
  case "$1" in
    --via) VIA="$2"; shift 2 ;;
    --host-alias) ALIAS="$2"; shift 2 ;;
    --key) KEY="$2"; shift 2 ;;
    --no-ssh-config) WRITE_CONFIG=0; shift ;;
    -h|--help) sed -n '2,26p' "$0"; exit 0 ;;
    *) echo "unknown option: $1" >&2; exit 2 ;;
  esac
done

say() { printf '\n==> %s\n' "$*"; }
die() { printf '\nERROR: %s\n' "$*" >&2; exit 1; }

port_open() {  # host port -> 0 if a TCP connect succeeds within 3s
  timeout 3 bash -c "exec 3<>/dev/tcp/$1/$2" 2>/dev/null
}

is_wsl() { grep -qi microsoft /proc/version 2>/dev/null; }

windows_port_open() {
  powershell.exe -NoProfile -Command \
    "\$c = New-Object Net.Sockets.TcpClient; if (\$c.ConnectAsync('$1',$2).Wait(3000)) { exit 0 } else { exit 1 }" \
    >/dev/null 2>&1
}

usb_help() {
  cat >&2 <<EOF

The tablet's SSH port is not reachable over USB at $USB_IP.
Check, in order:
  1. Tablet is awake and unlocked, and the cable carries data.
  2. Developer mode is on (Settings > General > Paper Tablet > Software >
     Advanced > Developer Mode).
  3. Windows: Device Manager > Network adapters. If the reMarkable USB device
     ("IBM USB Remote NDIS Network Device" or "USB Ethernet/RNDIS Gadget")
     has a warning icon (Code 10), switch its driver:
       right-click > Update driver > Browse my computer >
       Let me pick from a list > Network adapters > Microsoft >
       "Remote NDIS Compatible Device". Then unplug and replug the tablet.
EOF
}

# --- 1. pick the SSH client that can reach the tablet ---------------------------
if [[ -n "$VIA" ]]; then
  USB_IP="$VIA"
  say "Using the tablet at $USB_IP (--via)"
  port_open "$USB_IP" 22 || die "SSH port not open at $USB_IP. Is SSH over Wi-Fi on?"
  USB_SSH=(ssh)
elif say "Looking for the tablet on USB ($USB_IP)" && port_open "$USB_IP" 22; then
  USB_SSH=(ssh)
  echo "reachable from this machine; using ssh"
elif is_wsl && command -v ssh.exe >/dev/null && windows_port_open "$USB_IP" 22; then
  USB_SSH=(ssh.exe)
  echo "reachable from Windows only; using Windows ssh.exe"
else
  usb_help
  exit 1
fi

# --- 2. dedicated key ---------------------------------------------------------
if [[ ! -f "$KEY" ]]; then
  say "Creating SSH key $KEY (a passphrase is optional)"
  mkdir -p "$(dirname "$KEY")"
  ssh-keygen -t ed25519 -f "$KEY" -C "remarkable-$(whoami)@$(hostname)"
else
  say "Using existing key $KEY"
fi
PUBKEY="$(cat "$KEY.pub")"
[[ "$PUBKEY" =~ ^ssh-[a-z0-9-]+\ [A-Za-z0-9+/=]+(\ [^\']*)?$ ]] || die "unexpected public key format in $KEY.pub"

# --- 3. one USB session: key, Wi-Fi SSH, report -------------------------------
# Single quotes inside the key are rejected above, so it is safe to embed.
REMOTE=$(cat <<EOF
set -e
umask 077
mkdir -p /home/root/.ssh
touch /home/root/.ssh/authorized_keys
grep -qxF '$PUBKEY' /home/root/.ssh/authorized_keys || echo '$PUBKEY' >> /home/root/.ssh/authorized_keys
echo "KEY_INSTALLED"
if command -v rm-ssh-over-wlan >/dev/null 2>&1; then
  rm-ssh-over-wlan on && echo "WLAN_SSH_ON"
else
  echo "NO_RM_SSH_OVER_WLAN"
fi
WIFI_IP=\$(ip addr show wlan0 2>/dev/null | sed -n 's/.*inet \([0-9.]*\).*/\1/p' | head -n1)
echo "WIFI_IP=\$WIFI_IP"
echo "HOSTNAME=\$(hostname)"
echo "RELEASE=\$(grep -h -m1 -E '^(REMARKABLE_RELEASE_VERSION|IMG_VERSION)=' /usr/share/remarkable/update.conf /etc/os-release 2>/dev/null | head -n1 | cut -d= -f2)"
EOF
)

# Sent as one base64 line: survives Windows command-line quoting (ssh.exe) and
# leaves stdin free for the password prompt.
REMOTE_B64="$(printf '%s\n' "$REMOTE" | base64 | tr -d '\n')"

say "Connecting to $USB_IP as root (enter the tablet's root password)"
OUT="$("${USB_SSH[@]}" -o StrictHostKeyChecking=accept-new -o ConnectTimeout=10 \
        "root@$USB_IP" "echo $REMOTE_B64 | base64 -d | sh" | tr -d '\r')" \
  || die "USB SSH session failed"
printf '%s\n' "$OUT" | sed 's/^/    tablet: /'

grep -q '^KEY_INSTALLED$' <<<"$OUT" || die "key was not installed"
if grep -q '^NO_RM_SSH_OVER_WLAN$' <<<"$OUT"; then
  die "rm-ssh-over-wlan is not on this tablet (it ships with developer-mode firmware for Paper Pro devices)"
fi
grep -q '^WLAN_SSH_ON$' <<<"$OUT" || die "rm-ssh-over-wlan on did not succeed"

WIFI_IP="$(sed -n 's/^WIFI_IP=//p' <<<"$OUT")"
[[ -n "$WIFI_IP" ]] || die "SSH over Wi-Fi is on, but the tablet has no Wi-Fi address. Join Wi-Fi in the tablet's Settings and run this again."

# --- 4. prove key login over Wi-Fi --------------------------------------------
say "Checking key login over Wi-Fi ($WIFI_IP)"
ok=0
for _ in 1 2 3 4 5; do
  if ssh -i "$KEY" -o IdentitiesOnly=yes -o PreferredAuthentications=publickey -o ConnectTimeout=5 \
       -o StrictHostKeyChecking=accept-new "root@$WIFI_IP" true 2>/dev/null; then
    ok=1; break
  fi
  sleep 2
done
[[ $ok -eq 1 ]] || die "key login over Wi-Fi failed. Is this machine on the same network as the tablet? Try: ssh -v -i $KEY root@$WIFI_IP"
echo "key login over Wi-Fi works"

# --- 5. ~/.ssh/config alias ------------------------------------------------------
if [[ $WRITE_CONFIG -eq 1 ]]; then
  say "Writing 'Host $ALIAS' to $SSH_CONFIG"
  BEGIN="# >>> remarkable bootstrap ($ALIAS) >>>"
  END="# <<< remarkable bootstrap ($ALIAS) <<<"
  mkdir -p "$(dirname "$SSH_CONFIG")"
  touch "$SSH_CONFIG"
  cp "$SSH_CONFIG" "$SSH_CONFIG.bak.remarkable"
  tmp="$(mktemp)"
  awk -v b="$BEGIN" -v e="$END" '$0==b{skip=1} !skip{print} $0==e{skip=0}' "$SSH_CONFIG" > "$tmp"
  {
    cat "$tmp"
    printf '%s\n' "$BEGIN" \
      "Host $ALIAS" \
      "    HostName $WIFI_IP" \
      "    User root" \
      "    IdentityFile $KEY" \
      "    IdentitiesOnly yes" \
      "    ServerAliveInterval 30" \
      "$END"
  } > "$SSH_CONFIG"
  rm -f "$tmp"
  chmod 600 "$SSH_CONFIG"
  echo "backup: $SSH_CONFIG.bak.remarkable"
fi

say "Done"
cat <<EOF
  Connect:      ssh ${ALIAS}    (or: ssh -i $KEY root@$WIFI_IP)
  Turn it off:  ssh ${ALIAS} rm-ssh-over-wlan off
                (run rm-ssh-over-wlan with no arguments to see its usage)
  The tablet's Wi-Fi turns off while it sleeps, so SSH stops then too.
  If its address changes, reserve $WIFI_IP for it in your router (DHCP)
  or run this script again.
EOF
