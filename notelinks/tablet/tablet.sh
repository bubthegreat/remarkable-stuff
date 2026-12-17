#!/bin/bash
# From this computer: tablet.sh install|status|uninstall, and start|stop, which are those of ../setup
#   install    copies the helper and the patch to /home. Loads nothing. Needs the base: see ../setup
#   start      restarts the reader with everything that is installed;  stop brings back the stock reader
# TABLET is the command that reaches the tablet (default: ssh remarkable).
set -e
cd "$(dirname "$0")/.."
. ../setup/connect.sh
case "$1" in
    install) need_built build/notelinks-arm64; need_right_tablet; need_base
        tar cf - --transform 's/^notelinks-arm64$/notelinks/' -C build notelinks-arm64 -C ../patch notelinks.qmd -C ../tablet install.sh 50-notelinks.sh 50-notelinks-stop.sh |
            on 'mkdir -p /home/root/notelinks/kit && tar xof - -C /home/root/notelinks/kit && bash /home/root/notelinks/kit/install.sh'
        echo "next: setup/tablet.sh start" ;;
    start|stop) exec ../setup/tablet.sh "$1" ;;
    status) need_tablet; ../setup/tablet.sh status
        on 'echo "helper: $(systemctl is-active notelinks)"; journalctl -u notelinks --no-pager 2>/dev/null | grep -E " (ok|error)" | tail -n 5' ;;
    uninstall) need_tablet; on 'bash -s' < tablet/uninstall.sh ;;
    *) sed -n '2,5p' "$0"; exit 2 ;;
esac
