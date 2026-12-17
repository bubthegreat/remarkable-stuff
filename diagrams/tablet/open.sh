#!/bin/bash
# Runs on the tablet: puts the app on the screen instead of the reader. The reader comes back when the app
# ends, however it ends.
#
# The tablet allows 4 reader starts in 10 minutes, and answers a fifth start or a reader that fails while it
# stops with emergency mode. Opening and closing the app are planned, so they must not count as either. The
# two "planned restart" scripts of setup/on-tablet take care of the stop (see the comments there), and the
# counter is reset before the reader comes back. All of this is in memory; a restart of the tablet undoes it.
#
# Before the reader comes back, the diagrams go into its library (to-library.sh). Whatever happens there, after 40
# seconds at most the reader starts.
systemctl is-active --quiet diagrams.service && exit 0
APP=/home/root/diagrams-app/diagrams
SAVE='timeout -s KILL 40 /bin/bash /home/root/diagrams-app/to-library.sh'
SCRIPTS=/home/root/xovi/scripts
BACK='systemctl reset-failed xochitl.service; systemctl --no-block start xochitl.service'

$SCRIPTS/pre-start/10-planned-restart.sh
systemctl daemon-reload
systemctl stop xochitl.service
$SCRIPTS/post-start/10-planned-restart-done.sh
systemctl reset-failed xochitl.service diagrams.service 2>/dev/null

systemd-run --quiet --collect --unit=diagrams --property=Conflicts=xochitl.service --property="ExecStopPost=/bin/sh -c '$SAVE; $BACK'" \
    --property=WorkingDirectory=/home/root --setenv=HOME=/home/root --setenv=LANG=C.UTF-8 --setenv=QT_QUICK_BACKEND=epaper \
    $APP -platform epaper || /bin/sh -c "$BACK"
