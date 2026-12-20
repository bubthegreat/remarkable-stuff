#!/bin/bash
# From this computer: tablet.sh install|open|status|pull|push FILE...|library on [NAME...]|library off, and start|stop,
# which are those of ../setup
#   install    copies the app; changes nothing on the screen. Needs the base: see ../setup
#   start      restarts the reader with everything that is installed, "Diagrams" in its menu included
#   open       opens the app right away
#   pull       copies all diagrams to ./diagrams here;  push copies files to the tablet
#   library    every diagram that changed goes into the reader's library when the app closes, as a PDF. That is
#              the default; library on NAME... limits it to those diagrams, library on undoes that, library off stops
#              it. What is in the library stays there
# TABLET is the command that reaches the tablet (default: ssh remarkable).
set -e
here=$PWD
cd "$(dirname "$0")/.."
. ../setup/connect.sh
installed() { need_tablet; on '[ -x /home/root/diagrams-app/open.sh ]' </dev/null || fail "Diagrams is not on the tablet yet." "First: diagrams/tablet/tablet.sh install"; }
case "$1" in
    install) need_built build-rm/diagrams; need_right_tablet; need_base
        tar cf - -C build-rm diagrams -C ../tablet open.sh to-library.sh watch.sh install.sh -C ../patch diagrams.qmd |
            on 'mkdir -p /home/root/diagrams-app/kit && tar xof - -C /home/root/diagrams-app/kit && bash /home/root/diagrams-app/kit/install.sh'
        echo "next: setup/tablet.sh start" ;;
    start|stop) exec ../setup/tablet.sh "$1" ;;
    open) installed; on 'systemd-run --quiet --collect /bin/bash /home/root/diagrams-app/open.sh' ;;
    status) need_tablet; on 'echo "app: $(systemctl is-active diagrams)  reader: $(systemctl is-active xochitl)  menu: $(systemctl is-active diagrams-open.path)  library: $(sed -n 1p /home/root/diagrams-app/library 2>/dev/null || echo on)"' ;;
    pull) installed; mkdir -p "$here/diagrams"; on 'cd /home/root/diagrams && tar cf - *.drawio' | tar xof - -C "$here/diagrams"; ls -l "$here/diagrams" ;;
    push) installed; shift; cd "$here"; for f in "$@"; do on "cat > '/home/root/diagrams/$(basename "$f" | tr -d "'")'" < "$f"; done ;;
    library)
        case "$2" in on|off) ;; *) sed -n '2,11p' "$0"; exit 2 ;; esac
        installed; shift; printf '%s\n' "$@" | on 'cat > /home/root/diagrams-app/library' ;;
    *) sed -n '2,11p' "$0"; exit 2 ;;
esac
