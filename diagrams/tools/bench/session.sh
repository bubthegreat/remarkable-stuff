#!/bin/bash
# session.sh COMMANDS-FILE : stops the reader once, the safe way, runs the commands, starts the reader once
X=/home/root/xovi/scripts
systemctl is-active --quiet diagrams.service && { echo "the app is open; not measuring"; exit 1; }
grep -q "not been up for 20" $X/pre-start/10-planned-restart.sh || { echo "old restart script"; exit 1; }
back() { systemctl reset-failed xochitl.service; systemctl start xochitl.service; sleep 12; echo "reader: $(systemctl is-active xochitl) restarts: $(systemctl show -p NRestarts --value xochitl)"; }
$X/pre-start/10-planned-restart.sh; systemctl daemon-reload; systemctl stop xochitl.service; $X/post-start/10-planned-restart-done.sh
trap back EXIT
bash "$1"
