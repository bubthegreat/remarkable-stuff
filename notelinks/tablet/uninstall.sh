#!/bin/bash
# Runs on the tablet: back to stock, then remove what install.sh added. Your documents are not touched.
X=/home/root/xovi N=/home/root/notelinks
if grep -q xovi.so "/proc/$(systemctl show -p MainPID --value xochitl)/maps" 2>/dev/null; then $X/stock; fi
systemctl stop notelinks.service 2>/dev/null
if [ -e $N/installed-xovi ]; then rm -rf $X
else
    rm -f $X/exthome/qt-resource-rebuilder/notelinks.qmd $X/scripts/*/50-notelinks*.sh $X/scripts/*/10-planned-restart*.sh
fi
rm -rf $N; sync
echo "removed; original PDFs are still in /home/root/.local/share/notelinks/originals"
