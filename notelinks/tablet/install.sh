#!/bin/bash
# Runs on the tablet, from the unpacked kit. Writes to /home only. Loads nothing: see try.sh.
set -e
cd "$(dirname "$0")"
X=/home/root/xovi N=/home/root/notelinks
put() { cp "$2" "$3.new"; chmod "$1" "$3.new"; mv "$3.new" "$3"; }   # the tablet has no "install"
mkdir -p $N
if [ ! -e $X ]; then
    touch $N/installed-xovi                       # uninstall may remove xovi only if it came from here
    tar xzof xovi.tar.gz -C /home/root
    rm -rf $X/inactive-extensions
elif ! cmp -s xovi.so $X/xovi.so; then
    echo "another version of xovi is installed; stopping"; exit 1
fi
mkdir -p $X/exthome/qt-resource-rebuilder $X/scripts/{pre,post}-{start,stock}
[ -e $X/exthome/qt-resource-rebuilder/hashtab ] || put 644 hashtab $X/exthome/qt-resource-rebuilder/hashtab
systemctl stop notelinks.service 2>/dev/null || true
put 755 notelinks $N/notelinks
put 755 try.sh $N/try.sh
put 644 notelinks.qmd $X/exthome/qt-resource-rebuilder/notelinks.qmd
for d in start stock; do
    put 755 10-planned-restart.sh $X/scripts/pre-$d/10-planned-restart.sh
    put 755 10-planned-restart-done.sh $X/scripts/post-$d/10-planned-restart-done.sh
done
put 755 50-notelinks.sh $X/scripts/post-start/50-notelinks.sh
put 755 50-notelinks-stop.sh $X/scripts/pre-stock/50-notelinks-stop.sh
sync
echo "installed; nothing is loaded yet"
