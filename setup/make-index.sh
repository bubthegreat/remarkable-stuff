#!/bin/bash
# Makes build/hashtab: xovi's index of the names in the reader, which the patches need. It is the same for every tablet
# with the same firmware. Made in the throwaway virtual tablet, because the reader has to stop for it and be run by hand.
# Follows xovi's own "rebuild_hashtable", which asks questions and changes an installed xovi.
set -e
cd "$(dirname "$0")"
VM=${VM:-rmspike-tablet-1} KIT=${KIT:-build}            # KIT: where xovi.tar.gz is and the index goes
. ./connect.sh
guest() { docker exec -i "$VM" guest "$@"; }
v=$(guest "sed -n 's/^IMG_VERSION=\"\\(.*\\)\"/\\1/p' /etc/os-release" </dev/null)
[ "$v" = $FIRMWARE ] || fail "The virtual tablet has firmware ${v:-unknown}; the index must come from $FIRMWARE."
echo "making the index of the reader's names in $VM; this takes a few minutes"
guest 'rm -rf /tmp/index && mkdir -p /tmp/index && tar xzof - -C /tmp/index' < $KIT/xovi.tar.gz
guest 'bash -s' <<'G' || fail "The index could not be made." "Look at the reader's output: docker exec $VM guest 'tail /tmp/index/log'"
cd /tmp/index; mkdir -p root/extensions.d; cp xovi/extensions.d/qt-resource-rebuilder.so root/extensions.d/
until [ "$(systemctl is-active xochitl)" != activating ]; do sleep 1; done
systemctl stop xochitl
export LANG=C.UTF-8 SOFTHSM2_CONF=/opt/rm-vm/softhsm2.conf     # the virtual key store, as in its xochitl.service
QMLDIFF_HASHTAB_CREATE=/tmp/index/hashtab QML_DISABLE_DISK_CACHE=1 XOVI_ROOT=/tmp/index/root LD_PRELOAD=/tmp/index/xovi/xovi.so /usr/bin/xochitl > log 2>&1 &
for _ in $(seq 300); do grep -q 'Hashtab saved' log && break; kill -0 $! 2>/dev/null || break; sleep 1; done
kill $! 2>/dev/null; wait $! 2>/dev/null
systemctl reset-failed xochitl; systemctl start xochitl
[ -s hashtab ]
G
guest 'cat /tmp/index/hashtab' </dev/null > $KIT/hashtab.part
[ -s $KIT/hashtab.part ] || fail "The index came out empty."
mv $KIT/hashtab.part $KIT/hashtab
