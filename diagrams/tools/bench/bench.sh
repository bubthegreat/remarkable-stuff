#!/bin/bash
# bench.sh NAME [VAR=VALUE...] : one measured run; the reader is stopped before and must be started by the caller
B=/home/root/diagrams-bench
name=$1; shift
env=(); for v in "$@"; do env+=("--setenv=$v"); done
timeout 90 systemd-run --quiet --wait --collect --unit=diagrams-bench --property=WorkingDirectory=/home/root --setenv=HOME=$B --setenv=DIAGRAMS_DIR=$B/files \
  --setenv=QT_QUICK_BACKEND=epaper --setenv=DIAGRAMS_TRACE=$B/$name.csv --setenv=DIAGRAMS_REPLAY=1 "${env[@]}" $B/diagrams $B/files/bench.drawio -platform epaper
journalctl -u diagrams-bench --no-pager --since "-60s" -o cat > $B/$name.log
