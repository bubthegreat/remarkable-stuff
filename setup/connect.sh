# For the scripts that talk to the tablet: source this. It knows how to reach the tablet, and which things must be
# there before anything is installed. Every check changes nothing, and says what to do if it fails.
# TABLET is the command that reaches the tablet (default: ssh remarkable). ANY_MODEL=1 allows a virtual one.
FIRMWARE=3.29.1.0
READER=35e940d8acb3de0dfaf61f1a421d450e61dbaa915f885c818a2a3cc5c94c8ecd   # /usr/bin/xochitl of that version
[ -z "$TRY_FIRMWARE" ] || { FIRMWARE=$TRY_FIRMWARE READER=$TRY_READER; }   # only check-firmware.sh, in its own VM
BASE=1                                                                    # what on-tablet/install.sh writes to xovi/base
TABLET=${TABLET:-ssh -o ConnectTimeout=8 remarkable}

on() { $TABLET "$@"; }
fail() { echo "$1" >&2; shift; [ $# = 0 ] || printf '  %s\n' "$@" >&2; exit 1; }

need_tablet() {
    local said
    said=$(on true 2>&1 </dev/null) || fail "Cannot reach the tablet with: $TABLET" ${said:+"$said"} \
        "Is it awake, and connected by USB or on the same Wi-Fi?" "Not set up yet? See \"Connect the tablet\" in setup/README.md"
}
need_right_tablet() {
    need_tablet
    on "grep -aq Ferrari /proc/device-tree/model 2>/dev/null || [ -n '$ANY_MODEL' ] || { echo 'This is not a Paper Pro, and nothing here was tried on another model.'; exit 1; }
        v=\$(sed -n 's/^IMG_VERSION=\"\\(.*\\)\"/\\1/p' /etc/os-release)
        [ \"\$v\" = $FIRMWARE ] || { echo \"The tablet has firmware \$v. This was made for $FIRMWARE, and the changes to the reader fit that version only.\"; exit 1; }
        echo '$READER  /usr/bin/xochitl' | sha256sum -c >/dev/null 2>&1 || { echo 'The reader on this tablet is not the one this was tested with.'; exit 1; }
        [ \$(df -k /home | awk 'END{print \$(NF-2)}') -gt 300000 ] || { echo 'Less than 300 MB free on the tablet.'; exit 1; }" </dev/null >&2 || exit 1
}
need_base() {
    local have
    have=$(on 'cat /home/root/xovi/base 2>/dev/null || { [ -e /home/root/xovi ] && echo 0; } || true' </dev/null)
    case "$have" in
        '') fail "The base that this needs is not on the tablet yet (xovi and safe restarts)." "First: cd setup && make && ./tablet.sh install" ;;
        *[!0-9]*) fail "Cannot make out which version of the base is on the tablet." "Again: cd setup && make && ./tablet.sh install" ;;
    esac
    [ "$have" -ge $BASE ] || fail "The base on the tablet is older than this needs." "First: cd setup && make && ./tablet.sh install"
}
need_built() { for f; do [ -s "$f" ] || fail "Not built yet: $f is missing." "First: make ${MAKE_WHAT:-build}"; done; }
