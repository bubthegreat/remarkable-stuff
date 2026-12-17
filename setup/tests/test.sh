#!/bin/bash
# What the scripts say when something is missing. The "tablet" is a small program that answers like one.
cd "$(dirname "$0")/.."
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
bad=0
says() { # what, words it must say, command...: must fail, and say so
    local what=$1 words=$2 out; shift 2
    if out=$("$@" 2>&1 </dev/null); then echo "FAIL $what: did not stop"; bad=1
    elif [[ $out != *"$words"* ]]; then echo "FAIL $what: said: $out"; bad=1
    else echo "ok   $what"; fi
}
cat > "$T/tablet" <<'S'
#!/bin/bash
# $BASE_IS: what is in xovi/base. Says yes to everything else, and notes what would have been written
case "$*" in *"cat /home/root/xovi/base"*) printf '%s' "$BASE_IS" ;; *"tar xof"*) echo "$*" >> "$LOG" ;; esac
S
chmod +x "$T/tablet"; export LOG=$T/log; : > "$LOG"; mkdir -p "$T/bin"
ln -s "$(command -v bash)" "$(command -v env)" "$T/bin/"

says "no tablet"              "Cannot reach the tablet"     env TABLET=false ./tablet.sh check
says "ssh's own words"        "no route"                    env TABLET="$T/none" bash -c 'printf "#!/bin/bash\necho no route >&2; exit 255\n" > $TABLET; chmod +x $TABLET; ./tablet.sh check'
says "not a Paper Pro"        "not a Paper Pro"             env -u ANY_MODEL TABLET="bash -c" ./tablet.sh check
says "another firmware"       "has firmware"                env ANY_MODEL=1 TABLET="bash -c" ./tablet.sh check
says "start without the base" "not on the tablet yet"       env BASE_IS= TABLET="$T/tablet" ./tablet.sh start
says "start, old base"        "older than this needs"       env BASE_IS=0 TABLET="$T/tablet" ./tablet.sh start
for app in notelinks diagrams; do
    rm -rf "$T/$app"; mkdir -p "$T/$app/build" "$T/$app/build-rm"; ln -sfn "$PWD" "$T/setup"
    cp -r ../$app/tablet ../$app/patch "$T/$app/"
    says "$app: not built"    "Not built yet"               env BASE_IS=1 TABLET="$T/tablet" "$T/$app/tablet/tablet.sh" install
    echo x | tee "$T/$app/build/notelinks-arm64" > "$T/$app/build-rm/diagrams"
    says "$app: no base"      "cd setup && make"            env BASE_IS= TABLET="$T/tablet" "$T/$app/tablet/tablet.sh" install
    says "$app: old base"     "older than this needs"       env BASE_IS=0 TABLET="$T/tablet" "$T/$app/tablet/tablet.sh" install
done
[ -s "$LOG" ] && { echo "FAIL something was written to the tablet"; bad=1; }
env BASE_IS=1 TABLET="$T/tablet" "$T/notelinks/tablet/tablet.sh" install >/dev/null && [ -s "$LOG" ] && echo "ok   installs when all is there" || { echo "FAIL does not install"; bad=1; }
says "no Docker"              "Missing: Docker"             env PATH="$T/bin" ./need.sh docker sdk
says "no Node"                "nodejs.org"                  env PATH="$T/bin" ./need.sh node
says "no virtual tablet"      "throwaway virtual tablet"    env VM=there-is-none ./need.sh vm
exit $bad
