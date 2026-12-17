# make build   the helper, for the tablet and for this computer (needs Docker)
# make test    run the helper's tests on this computer (needs uv too)
.PHONY: build test
build:
	@../setup/need.sh docker
	docker build -q -o build helper
test: build
	@../setup/need.sh uv
	uv run -q --no-project --with pymupdf --with pytest pytest -q tests
