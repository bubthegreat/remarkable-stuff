#!/bin/bash
# Runs on the tablet, after the app has ended and before the reader starts again: puts the diagrams that changed
# into the reader's library, as PDFs. See src/bookshelf.h.
# On unless "tablet.sh library off". The first line of the file "library" says on or off; names of diagrams below it
# limit this to them. No file: on, for every diagram.
A=/home/root/diagrams-app
[ "$(sed -n 1p $A/library 2>/dev/null)" = off ] && exit 0
[ "$(systemctl is-active xochitl.service)" = inactive ] || { echo "the reader is running: nothing written"; exit 1; }
mapfile -t names < <(sed 1d $A/library)
timeout -s KILL 30 $A/diagrams --to-library /home/root/.local/share/remarkable/xochitl "${names[@]}"
