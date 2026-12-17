"""Reads a trace of the app (see src/trace.h) and tells how far the ink is behind the marker."""
import statistics
import sys


def percentile(values, share):
    values = sorted(values)
    return values[min(len(values) - 1, int(len(values) * share))]


def read(path):
    rows = [line.strip().split(",") for line in open(path)]
    return [(what, int(at), int(a), int(b)) for what, at, a, b in rows]


def summary(path):
    rows = read(path)
    samples = [(at, got) for what, at, got, _ in rows if what == "sample"]
    inks = sorted((at, done) for what, at, done, _ in rows if what in ("paint", "ink"))
    frames = sorted(at for what, at, _, _ in rows if what == "frame")
    out, waits, f, i = [], [], 0, 0
    for at, got in samples:                         # a sample is shown by the first painting that began after it was read
        waits.append((got - at) / 1e6)
        while i < len(inks) and inks[i][0] < got:
            i += 1
        if i == len(inks):
            break
        f = next((k for k in range(f, len(frames)) if frames[k] >= inks[i][1]), None)
        if f is None:
            break
        out.append((frames[f] - at) / 1e6)
    start, end = samples[0][0], samples[-1][0]
    busy = [x for x in frames if start <= x <= end]
    gaps = [(b - a) / 1e6 for a, b in zip(busy, busy[1:])]
    gaps = [g for g in gaps if g < 500]             # not the pauses between strokes
    paints = [(done - at) / 1e6 for at, done in inks if start <= at <= end]
    line = lambda name, v: print(f"{name:34} median {statistics.median(v):8.2f}   95% {percentile(v, .95):8.2f}   worst {max(v):8.2f} ms")
    print(f"{len(samples)} samples, {len(busy)} frames")
    ups = [(done - at) / 1e6 for what, at, done, _ in rows if what == "penup"]
    if ups:
        line("end of a stroke", ups)
    line("marker to app", waits)
    line("drawing", paints)
    line("marker to display driver", out)
    line("time between frames (choppiness)", gaps)


for path in sys.argv[1:]:
    print(f"--- {path}")
    summary(path)
