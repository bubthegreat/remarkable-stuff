#!/bin/bash
# Runs on the tablet: back to stock, then remove what install.sh added. Your documents are not touched, and neither is
# the base (../setup), which other add-ons may need.
X=/home/root/xovi N=/home/root/notelinks
if grep -q xovi.so "/proc/$(systemctl show -p MainPID --value xochitl)/maps" 2>/dev/null; then $X/stock; fi
systemctl stop notelinks.service 2>/dev/null
[ ! -e $N/installed-xovi ] || touch $X/.from-this-kit      # from when notelinks brought xovi along
rm -f $X/exthome/qt-resource-rebuilder/notelinks.qmd $X/scripts/*/50-notelinks*.sh
rm -rf $N; sync
echo "removed; original PDFs are still in /home/root/.local/share/notelinks/originals"
echo "the reader is the stock one now; setup/tablet.sh start brings back other add-ons"
