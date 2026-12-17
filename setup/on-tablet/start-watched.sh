#!/bin/bash
# Runs on the tablet: load xovi and watch the reader; if it crashes, go back to the stock reader.
# The tablet answers 4 reader starts in 10 minutes with emergency mode, and a reader that crashes at once
# uses those up before this script can act. So the limit is higher while the trial lasts. The setting is
# in /run: a restart of the tablet removes it too.
X=/home/root/xovi
LIMIT=/run/systemd/system/xochitl.service.d/zzzz-start-watched.conf
mkdir -p "$(dirname $LIMIT)"
printf '[Unit]\nStartLimitBurst=100\n' > $LIMIT

get() { systemctl show -p "$1" --value xochitl; }
healthy() { [ "$(get NRestarts)" = 0 ] && [ "$(get ActiveState)" = active ]; }

/bin/bash $X/start                      # reloads systemd, so the limit is in force before the restart
ok=1
for _ in $(seq "${1:-60}"); do
    healthy || { ok=; break; }
    sleep 1
done
[ -n "$ok" ] || $X/stock
rm -f $LIMIT
systemctl reset-failed xochitl.service
systemctl daemon-reload
if [ -n "$ok" ]; then echo "OK: the reader is up with its add-ons"; exit 0; fi
sleep 5
echo "FAILED: the reader crashed; back to the stock reader ($(systemctl is-active xochitl))"
exit 1
