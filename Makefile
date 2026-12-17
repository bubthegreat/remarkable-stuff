# make test   the tests of everything that can be tested without a tablet (Docker, uv and Node)
.PHONY: test
test:
	@setup/need.sh docker node uv
	$(MAKE) -C setup test
	$(MAKE) -C notelinks test
	$(MAKE) -C diagrams test
	cd sync && uv run -q pytest -q
