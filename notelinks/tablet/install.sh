#!/bin/bash
# Runs on the tablet, from the unpacked kit. Writes to /home only. Loads nothing. tablet.sh has made sure of the base.
set -e
cd "$(dirname "$0")"
X=/home/root/xovi N=/home/root/notelinks
put() { cp "$2" "$3.new"; chmod "$1" "$3.new"; mv "$3.new" "$3"; }   # the tablet has no "install"
[ -e $X/base ] || { echo "The base is missing: see setup/README.md"; exit 1; }
systemctl stop notelinks.service 2>/dev/null || true
put 755 notelinks $N/notelinks
put 644 notelinks.qmd $X/exthome/qt-resource-rebuilder/notelinks.qmd
put 755 50-notelinks.sh $X/scripts/post-start/50-notelinks.sh
put 755 50-notelinks-stop.sh $X/scripts/pre-stock/50-notelinks-stop.sh
sync
echo "notelinks is installed; \"Add note\" appears when the reader is started again"
