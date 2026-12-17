# make build   the helper, for the tablet and for this computer (needs Docker)
# make test    run the helper's tests on this computer
# make kit     everything the tablet needs, in build/kit.tar (needs a hashtab, see HASHTAB)
.PHONY: build test kit
XOVI_URL = https://github.com/asivery/rm-xovi-extensions/releases/download/pre-v20-08092026/xovi-aarch64.tar.gz
XOVI_SHA = 4d74737c27ef2c0b179148bf8f963cada154c0100053c03aa47704ec8d5ac662
# xovi's index of the reader's names; the same for every tablet on one firmware. Made in the virtual tablet.
HASHTAB = docker exec -i remarkable-vm-tablet-1 guest 'cat /home/root/xovi/exthome/qt-resource-rebuilder/hashtab'

build:
	docker build -q -o build helper
test: build
	uv run -q --no-project --with pymupdf --with pytest pytest -q tests
build/xovi.tar.gz:
	mkdir -p build && curl -fsSL -o $@.part $(XOVI_URL) && echo "$(XOVI_SHA)  $@.part" | sha256sum -c --quiet && mv $@.part $@
build/hashtab:
	mkdir -p build && $(HASHTAB) > $@.part && test -s $@.part && mv $@.part $@
kit: build build/xovi.tar.gz build/hashtab
	rm -rf build/kit && mkdir build/kit
	tar xzf build/xovi.tar.gz -C build/kit --strip-components=1 xovi/xovi.so
	cp build/notelinks-arm64 build/kit/notelinks
	cp build/xovi.tar.gz build/hashtab patch/notelinks.qmd xovi/*.sh tablet/install.sh tablet/try.sh build/kit/
	tar cf build/kit.tar -C build/kit .
