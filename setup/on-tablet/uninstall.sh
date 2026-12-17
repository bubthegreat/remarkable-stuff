#!/bin/bash
# Runs on the tablet: back to stock, then remove what install.sh added.
X=/home/root/xovi
[ -e $X ] || { echo "there is no base on this tablet"; exit 0; }
used=$(for f in $X/exthome/qt-resource-rebuilder/*.qmd; do [ ! -e "$f" ] || basename "$f" .qmd; done)
[ -z "$used" ] || { echo "Still in use by:" $used; echo "Remove these first; their READMEs say how."; exit 1; }
if grep -q xovi.so "/proc/$(systemctl show -p MainPID --value xochitl)/maps" 2>/dev/null; then $X/stock; fi
if [ -e $X/.from-this-kit ]; then rm -rf $X
else rm -f $X/scripts/*/10-planned-restart*.sh $X/start-watched.sh $X/base; fi    # xovi was here before us
rm -rf /home/root/xovi-kit; sync
echo "removed"
