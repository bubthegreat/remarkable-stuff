# Helpers to try things in a throwaway virtual tablet. Use: . tools/tryout.sh
# It is a second VM, "rmspike", with its own data and no account; never the one that may be paired.
#   make it once:   cd vm && docker compose -p rmspike up -d
CT=${CT:-rmspike-tablet-1}
SHOTS=${SHOTS:-$(mktemp -d)}                                    # screenshots go here
export TABLET="docker exec -i $CT guest" ANY_MODEL=1            # for the tablet.sh scripts

guest() { docker exec -i $CT guest "$@" </dev/null; }           # a command on the virtual tablet
rfb() { docker exec $CT rfb "$@"; }                             # tap, drag, pen, erase, type, sleep, shot: see "rfb --help"
shot() { rfb shot > "$SHOTS/$1.png"; echo "$SHOTS/$1.png"; }
vm_start() { docker start $CT >/dev/null; until [ "$(guest 'systemctl is-active xochitl' 2>/dev/null)" = active ]; do sleep 3; done; sleep 22; }   # the reader needs its 20 seconds
vm_stop() { docker stop $CT >/dev/null; }
drawn() { for _ in $(seq 40); do sleep 2; timeout 10 docker exec $CT rfb drawn 2>/dev/null && break; done; sleep "${1:-10}"; }
hold() { docker exec -i $CT python3 -I - "$@" <<'P'            # a long press at X Y
import importlib.machinery, importlib.util, shutil, sys, time
l = importlib.machinery.SourceFileLoader("rfb", shutil.which("rfb"))
m = importlib.util.module_from_spec(importlib.util.spec_from_loader("rfb", l)); l.exec_module(m)
r = m.Rfb("127.0.0.1", 5901); x, y = int(sys.argv[1]), int(sys.argv[2])
for buttons, wait in ((0, .05), (m.FINGER, 1.5), (0, .2)):
    r.pointer(x, y, buttons); time.sleep(wait)
P
}
