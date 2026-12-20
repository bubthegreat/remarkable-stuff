#!/bin/bash
# From this computer: tablet.sh check|install|start|stop|status|uninstall
#   check      can the tablet be reached, and is it the right one? Changes nothing
#   install    copies the base to /home: xovi and the scripts for safe restarts. Loads nothing
#   start      restarts the reader with everything that is installed (about a minute; goes back to stock if it crashes)
#   stop       the stock reader again
#   uninstall  removes the base; the add-ons have to go first
# TABLET is the command that reaches the tablet (default: ssh remarkable).
set -e
cd "$(dirname "$0")"
. ./connect.sh
case "$1" in
    check) need_right_tablet
        on 'echo "ready: $(df -h /home | awk "END{print \$(NF-2)}") free, base: $(cat /home/root/xovi/base 2>/dev/null || echo "not installed")"' ;;
    install) KIT=${KIT:-build}; MAKE_WHAT=kit need_built $KIT/xovi.tar.gz $KIT/hashtab; need_right_tablet
        tar cf - -C $KIT xovi.tar.gz hashtab -C "$PWD/on-tablet" . |
            on 'mkdir -p /home/root/xovi-kit && tar xof - -C /home/root/xovi-kit && bash /home/root/xovi-kit/install.sh'
        echo "next: install notelinks or diagrams, then setup/tablet.sh start" ;;
    # in its own unit, so that a lost connection cannot interrupt it half way
    start) need_right_tablet; need_base; echo "the reader restarts now; this takes about a minute"
        on 'systemctl reset-failed reader-start 2>/dev/null; systemd-run --quiet --pipe --wait --collect --unit=reader-start /bin/bash /home/root/xovi/start-watched.sh' ;;
    stop) need_tablet; need_base; on '/home/root/xovi/stock; echo "stock reader"' ;;
    status) need_tablet
        on 'grep -q xovi.so "/proc/$(pidof xochitl)/maps" 2>/dev/null && echo "reader: with add-ons" || echo "reader: stock, or not running"
            echo "base: $(cat /home/root/xovi/base 2>/dev/null || echo "not installed")"
            for f in /home/root/xovi/exthome/qt-resource-rebuilder/*.qmd; do [ ! -e "$f" ] || echo "installed: $(basename "$f" .qmd)"; done' ;;
    uninstall) need_tablet; on 'bash -s' < on-tablet/uninstall.sh ;;
    *) sed -n '2,8p' "$0"; exit 2 ;;
esac
