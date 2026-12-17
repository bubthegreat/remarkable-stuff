#!/bin/bash
# Runs on the tablet, from /home/root/diagrams-app/kit. Writes to /home only and loads nothing.
set -e
cd "$(dirname "$0")"
X=/home/root/xovi A=/home/root/diagrams-app
for f in start scripts/pre-start/10-planned-restart.sh scripts/post-start/10-planned-restart-done.sh; do
    [ -x $X/$f ] || { echo "install notelinks first: it sets up xovi ($X/$f is missing)"; exit 1; }
done
put() { cp "$2" "$3.new"; chmod "$1" "$3.new"; mv "$3.new" "$3"; }
mkdir -p /home/root/diagrams
put 755 diagrams $A/diagrams
put 755 open.sh $A/open.sh
put 644 diagrams.qmd $X/exthome/qt-resource-rebuilder/diagrams.qmd
put 755 watch.sh $X/scripts/post-start/60-diagrams.sh
sync
echo "installed; the menu entry appears when the reader is started again"
