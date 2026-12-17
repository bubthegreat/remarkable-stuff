INTERVAL ?= 30
ARGS ?=

.PHONY: sync once test

# Continuous live two-way sync (Ctrl-C to stop).
sync:
	uv run remarkable-sync watch --interval $(INTERVAL) --render-annotations $(ARGS)

# One-shot two-way sync.
once:
	uv run remarkable-sync sync --render-annotations $(ARGS)

test:
	uv run pytest
