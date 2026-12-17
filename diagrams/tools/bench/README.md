# Measuring the ink on a real tablet

The screen writes by itself for a minute or so. Ask first, and check that nobody is using the tablet.

    B=/home/root/diagrams-bench            # on the tablet: diagrams, bench.sh, session.sh and files/bench.drawio go here
    echo "bash $B/bench.sh NAME VAR=VALUE..." > commands.sh        # one line for each run; copy it there too
    bash $B/session.sh $B/commands.sh      # stops the reader once, runs them, starts the reader once

Then copy `$B/NAME.csv` here: `uv run python ../latency.py NAME.csv` and `python3 panel.py NAME.csv`.

| Variable | |
|---|---|
| (none) | four long lines of loops |
| `DIAGRAMS_LETTERS=1` | 300 short strokes close after each other, like handwriting |
| `DIAGRAMS_MARKS=1 DIAGRAMS_PANEL=1` | single marks, and when their voltage reaches the panel (for `panel.py`) |
| `DIAGRAMS_MARKS=1 DIAGRAMS_FINISH=1` | and when the panel has finished (for `settle.py`) |
| `DIAGRAMS_MODE=UI` (Content, Animation, Mono, Pen) | always this refresh mode |
