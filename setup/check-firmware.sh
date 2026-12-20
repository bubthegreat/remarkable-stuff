#!/bin/bash
# ./check-firmware.sh VERSION [SHA256]: does everything here still work with that firmware? Run it before the real
# tablet updates. It works in a virtual tablet of its own, "rmfw", and changes nothing on the real tablet, in the
# throwaway VM or in the VM that is paired with the account:
#   1. copies the throwaway VM (rmspike: set up, with the add-ons) and updates the copy to VERSION; /home stays
#   2. makes the index of the reader's names for VERSION, in build/firmware-VERSION
#   3. installs the base, notelinks and diagrams there, with their patches marked for VERSION
#   4. starts the reader with them, reads what the patch loader says, and starts the diagrams app without a screen
# At the end it says what to change to move to VERSION. SHA256 is that of the update file, if known.
set -e
cd "$(dirname "$0")"
. ./connect.sh
V=$1 SHA=$2
[ -n "$V" ] || { sed -n '2,9p' "$0"; exit 2; }
./need.sh docker
FROM=${VM:-rmspike-tablet-1} CT=rmfw-tablet-1 KIT=build/firmware-$V
DC="docker compose -p rmfw -f ../vm/docker-compose.yml -f fw-compose.yml"
MAKE_WHAT=kit need_built build/xovi.tar.gz
[ -s ../notelinks/build/notelinks-arm64 ] || fail "notelinks is not built." "First: cd notelinks && make build"
[ -s ../diagrams/build-rm/diagrams ] || fail "diagrams is not built." "First: cd diagrams && make build"
from_volume=$(docker inspect -f '{{range .Mounts}}{{.Name}}{{end}}' "$FROM" 2>/dev/null) ||
    fail "There is no throwaway VM ($FROM) to start from." "cd vm && make setup && docker compose -p rmspike up -d --wait"
step() { echo "== $*"; }

step "copying $FROM to $CT"
was_running=$(docker inspect -f '{{.State.Running}}' "$FROM")
docker stop "$FROM" >/dev/null                                  # a running disk does not copy well
docker rm -f -v "$CT" >/dev/null 2>&1 || true
docker volume rm rmfw_state >/dev/null 2>&1 || true             # our own copy from the last run
$DC build -q tablet
$DC run --rm -T --no-deps -v "$from_volume:/from:ro" --entrypoint cp tablet -a /from/. /state/
[ "$was_running" != true ] || docker start "$FROM" >/dev/null

have=$($DC run --rm -T --no-deps --entrypoint debugfs tablet -R 'cat /usr/lib/os-release' /state/firmware.img 2>/dev/null |
    sed -n 's/^IMG_VERSION="\(.*\)"/\1/p')
if [ "$have" = "$V" ]; then step "the copy has $V already"
else step "updating the copy from $have to $V"; $DC run --rm -T --no-deps tablet update "$V" $SHA; fi
step "starting $CT (a few minutes)"
$DC up -d --wait --wait-timeout 600 tablet >/dev/null

export TABLET="docker exec -i $CT guest" ANY_MODEL=1 VM=$CT KIT
export TRY_FIRMWARE=$V TRY_READER=$(on 'sha256sum /usr/bin/xochitl' </dev/null | cut -d' ' -f1)
[ "$(on "sed -n 's/^IMG_VERSION=\"\\(.*\\)\"/\\1/p' /etc/os-release" </dev/null)" = "$V" ] || fail "$CT did not come up with $V."

step "the index of the reader's names"
mkdir -p "$KIT"; cp build/xovi.tar.gz "$KIT/"
[ -s "$KIT/hashtab" ] || ./make-index.sh

step "installing the base and the add-ons"
./tablet.sh install
../notelinks/tablet/tablet.sh install
../diagrams/tablet/tablet.sh install
on "sed -i 's/^VERSION .*/VERSION $V/' /home/root/xovi/exthome/qt-resource-rebuilder/*.qmd" </dev/null

step "starting the reader with everything"
on 'up() { echo $(( $(cut -d. -f1 /proc/uptime) - $(systemctl show -p ActiveEnterTimestampMonotonic --value xochitl) / 1000000 )); }
    until [ "$(systemctl is-active xochitl)" = active ] && [ "$(up)" -ge 25 ]; do sleep 2; done' </dev/null   # rule 2, as on the tablet
since=$(on 'date "+%F %T"' </dev/null)
started=ok; ./tablet.sh start || started=
sleep 30                                                        # the loader goes over the patched files again later
on "journalctl -u xochitl --since '$since' --no-pager" </dev/null > "$KIT/reader.log"
docker exec "$CT" rfb shot > "$KIT/screen.png" 2>/dev/null || true

step "results for $V"
bad=
check() { if eval "$2"; then echo "  ok    $1"; else echo "  FAIL  $1"; bad=1; fi; }
check "the reader runs with the add-ons" '[ -n "$started" ]'
for q in ../notelinks/patch/notelinks.qmd ../diagrams/patch/diagrams.qmd; do
    n=$(basename "$q")
    check "$n is loaded" "grep -q 'Loading file $n' '$KIT/reader.log'"
    check "$n applies" "! grep -q '$n.*\\(Error\\|Warning\\)\\|\\(Error\\|Warning\\).*$n' '$KIT/reader.log'"
done
check "no other complaint from the patch loader" "! grep -q '\\[qmldiff\\]: \\(Error\\|Warning\\)' '$KIT/reader.log'"
check "the notelinks helper runs" '[ "$(on "systemctl is-active notelinks" </dev/null)" = active ]'
check "the diagrams app starts" '[ "$(on "cd /tmp && QT_QPA_PLATFORM=offscreen timeout -s KILL 15 /home/root/diagrams-app/diagrams >/dev/null 2>&1; echo \$?" </dev/null)" = 137 ]'
grep '\[qmldiff\]: \(Error\|Warning\)' "$KIT/reader.log" | sed 's/^[^[]*\[qmldiff\]: /  /' | sort -u | head -20
echo "the reader's log: $KIT/reader.log, its screen: $KIT/screen.png. $CT keeps running: docker stop $CT"
if [ -n "$bad" ]; then echo "Not ready for $V: the patches that fail have to be changed, and this run again."; exit 1; fi
cat <<EOF
Ready for $V. Try the menus by hand in $CT (CT=$CT . tools/tryout.sh), then move to it:
  setup/connect.sh          FIRMWARE=$V  READER=$TRY_READER
  setup/build/hashtab       cp $KIT/hashtab build/hashtab
  the patches               VERSION $V in notelinks/patch/notelinks.qmd and diagrams/patch/diagrams.qmd
  vm/tablet/entrypoint.sh   VERSION=$V and UPDATE_SHA256 (printed above when it was downloaded)
EOF
