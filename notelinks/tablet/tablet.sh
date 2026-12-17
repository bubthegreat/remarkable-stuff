#!/bin/bash
# From this computer: tablet.sh check|install|start|stop|status|uninstall
# TABLET is the command that reaches the tablet (default: ssh remarkable).
set -e
cd "$(dirname "$0")/.."
VERSION=3.29.1.0
READER=35e940d8acb3de0dfaf61f1a421d450e61dbaa915f885c818a2a3cc5c94c8ecd   # /usr/bin/xochitl of that version
TABLET=${TABLET:-ssh -o ConnectTimeout=8 remarkable}
on() { $TABLET "$@"; }

check() {   # read-only
    on "grep -aqE 'Ferrari' /proc/device-tree/model || [ -n '$ANY_MODEL' ] || { echo 'not a Paper Pro'; exit 1; }
        v=\$(sed -n 's/^IMG_VERSION=\"\\(.*\\)\"/\\1/p' /etc/os-release)
        [ \"\$v\" = $VERSION ] || { echo \"firmware is \$v; this was tested on $VERSION only\"; exit 1; }
        echo '$READER  /usr/bin/xochitl' | sha256sum -c >/dev/null 2>&1 || { echo 'the reader app differs from the tested one'; exit 1; }
        [ \$(df -k /home | awk 'END{print \$(NF-2)}') -gt 300000 ] || { echo 'less than 300 MB free'; exit 1; }
        [ \$(systemctl is-active xochitl) = active ] || { echo 'the reader is not running'; exit 1; }
        [ ! -e /home/root/xovi ] || echo 'note: xovi is already installed'
        echo \"ready: firmware \$v, \$(df -h /home | awk 'END{print \$(NF-2)}') free\""
}
case "$1" in
    check) check ;;
    install) check; on 'rm -rf /home/root/notelinks-kit; mkdir /home/root/notelinks-kit; tar xof - -C /home/root/notelinks-kit; bash /home/root/notelinks-kit/install.sh; r=$?; rm -rf /home/root/notelinks-kit; exit $r' < build/kit.tar ;;
    # in its own unit, so that a lost connection cannot interrupt it half way
    start) check; echo "the reader restarts now; this takes about a minute"
        on 'systemctl reset-failed notelinks-try 2>/dev/null; systemd-run --quiet --pipe --wait --collect --unit=notelinks-try /home/root/notelinks/try.sh' ;;
    stop) on '/home/root/xovi/stock; echo "stock reader"' ;;
    status) on 'p=$(pidof xochitl); grep -q xovi.so /proc/$p/maps && echo "loaded" || echo "stock reader"; echo "helper: $(systemctl is-active notelinks)"; journalctl -u notelinks --no-pager 2>/dev/null | grep -E " (ok|error)" | tail -n 5' ;;
    uninstall) on 'bash -s' < tablet/uninstall.sh ;;
    *) sed -n '2,3p' "$0"; exit 2 ;;
esac
