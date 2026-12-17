# make kit     what the base needs, in build/: xovi (downloaded) and its index (made in the throwaway virtual tablet)
# make test    the checks, with tablets that are missing or wrong
.PHONY: kit test
XOVI_URL = https://github.com/asivery/rm-xovi-extensions/releases/download/pre-v20-08092026/xovi-aarch64.tar.gz
XOVI_SHA = 4d74737c27ef2c0b179148bf8f963cada154c0100053c03aa47704ec8d5ac662

kit: build/xovi.tar.gz build/hashtab
	@echo "ready: ./tablet.sh install"
build/xovi.tar.gz:
	mkdir -p build
	curl -fsSL -o $@.part $(XOVI_URL) || { echo "Could not download xovi from $(XOVI_URL)"; exit 1; }
	echo "$(XOVI_SHA)  $@.part" | sha256sum -c --quiet || { echo "The download is not the version of xovi that was tested"; exit 1; }
	mv $@.part $@
build/hashtab: build/xovi.tar.gz
	./need.sh docker vm
	./make-index.sh
test:
	bash tests/test.sh
