#!/bin/bash
# Runs on the tablet, from the unpacked kit. Writes to /home only. Loads nothing: see start-watched.sh.
set -e
cd "$(dirname "$0")"
X=/home/root/xovi
put() { cp "$2" "$3.new"; chmod "$1" "$3.new"; mv "$3.new" "$3"; }   # the tablet has no "install"
if [ ! -e $X ]; then
    tar xzof xovi.tar.gz -C /home/root
    rm -rf $X/inactive-extensions
    touch $X/.from-this-kit                       # uninstall may remove xovi only if it came from here
elif ! tar xzOf xovi.tar.gz xovi/xovi.so | cmp -s - $X/xovi.so; then
    echo "Another version of xovi is on this tablet, installed by something else. Nothing was changed."; exit 1
fi
[ ! -e /home/root/notelinks/installed-xovi ] || touch $X/.from-this-kit       # notelinks used to bring xovi along
mkdir -p $X/exthome/qt-resource-rebuilder $X/scripts/{pre,post}-{start,stock}
put 644 hashtab $X/exthome/qt-resource-rebuilder/hashtab   # always: after a firmware update the old one is wrong
for d in start stock; do
    put 755 10-planned-restart.sh $X/scripts/pre-$d/10-planned-restart.sh
    put 755 10-planned-restart-done.sh $X/scripts/post-$d/10-planned-restart-done.sh
done
put 755 start-watched.sh $X/start-watched.sh
echo 1 > $X/base                                  # last: the add-ons look for this. BASE in connect.sh
sync
echo "the base is installed; nothing is loaded yet"
