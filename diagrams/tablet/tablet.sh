#!/bin/bash
# From this computer: tablet.sh install|start|open|status|pull|push FILE...
#   install    copies the app; changes nothing on the screen
#   start      restarts the reader, with "Diagrams" in its menu (about a minute; watched, falls back to stock)
#   open       opens the app right away
#   pull       copies all diagrams to ./diagrams here;  push copies files to the tablet
# TABLET is the command that reaches the tablet (default: ssh remarkable).
set -e
here=$PWD
cd "$(dirname "$0")/.."
TABLET=${TABLET:-ssh -o ConnectTimeout=8 remarkable}
on() { $TABLET "$@"; }
case "$1" in
    install)
        on "grep -q 'IMG_VERSION=\"3.29.1.0\"' /etc/os-release || { echo 'this was made for firmware 3.29.1.0'; exit 1; }"
        tar cf - -C build-rm diagrams -C ../tablet open.sh watch.sh install.sh -C ../patch diagrams.qmd |
            on 'mkdir -p /home/root/diagrams-app/kit && tar xof - -C /home/root/diagrams-app/kit && bash /home/root/diagrams-app/kit/install.sh' ;;
    start) on 'systemctl reset-failed notelinks-try 2>/dev/null; systemd-run --quiet --pipe --wait --collect --unit=notelinks-try /home/root/notelinks/try.sh' ;;
    open) on 'systemd-run --quiet --collect /bin/bash /home/root/diagrams-app/open.sh' ;;
    status) on 'echo "app: $(systemctl is-active diagrams)  reader: $(systemctl is-active xochitl)  menu: $(systemctl is-active diagrams-open.path)"' ;;
    pull) mkdir -p "$here/diagrams"; on 'cd /home/root/diagrams && tar cf - *.drawio' | tar xof - -C "$here/diagrams"; ls -l "$here/diagrams" ;;
    push) shift; cd "$here"; for f in "$@"; do on "cat > '/home/root/diagrams/$(basename "$f" | tr -d "'")'" < "$f"; done ;;
    *) sed -n '2,7p' "$0"; exit 2 ;;
esac
