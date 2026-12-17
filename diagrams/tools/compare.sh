#!/bin/bash
# compare.sh FILE.drawio... : draws them with our code and with the real draw.io, side by side, into compare/NAME.png
# Needs "make test" to have been run. Left is ours.
set -e
here=$(cd "$(dirname "$0")/.." && pwd); out=$PWD/compare; mkdir -p "$out/in"
cp "$@" "$out/in/"
docker run --rm --user "$(id -u):$(id -g)" -e HOME=/tmp -v "$here":/src -v "$out":/out remarkable-diagrams-test /src/build-test/diagrams_test --files /out/in /out | grep "files fine"
for f in "$out"/in/*.drawio; do
    n=$(basename "$f" .drawio)
    docker run --rm -u 0 -v "$out":/data -w /data rlespinasse/drawio-desktop-headless:latest -x -f png -s 1 -o "/data/$n.drawio.png" "/data/in/$n.drawio" >/dev/null 2>&1 || { echo "draw.io could not draw $n"; continue; }
    uv run -q --no-project --with pillow python - "$out/$n.ours.png" "$out/$n.drawio.png" "$out/$n.png" <<'P'
import sys
from PIL import Image, ImageChops
def fitted(path):
    i = Image.open(path).convert("RGB")
    i = i.crop(ImageChops.difference(i, Image.new("RGB", i.size, "white")).getbbox())
    k = 1000 / max(i.size)
    return i.resize((int(i.width * k), int(i.height * k)))
a, b = fitted(sys.argv[1]), fitted(sys.argv[2])
o = Image.new("RGB", (2010, 1000), "white"); o.paste(a, (0, 0)); o.paste(b, (1010, 0)); o.save(sys.argv[3])
P
    echo "$out/$n.png"
done
