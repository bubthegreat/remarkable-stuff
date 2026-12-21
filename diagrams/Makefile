# make assets   draw.io's shape libraries (downloads them once; needs Node)
# make build    the app for the tablet (needs Docker and the SDK image: "make setup" in ../vm)
# make test     the tests, on this computer (needs Docker)
.PHONY: assets build test
SDK = remarkable-vm-sdk
RUN = docker run --rm --user $$(id -u):$$(id -g) -v "$(CURDIR)":/src -v "$(CURDIR)/../kit":/kit:ro

assets: assets/shapes.json
assets/shapes.json: tools/make-assets.mjs tools/general.json
	@../setup/need.sh node
	node tools/make-assets.mjs
build: assets
	@../setup/need.sh docker sdk
	$(RUN) $(SDK)
test: assets
	@../setup/need.sh docker
	docker build -q -t remarkable-diagrams-test tests
	$(RUN) -e HOME=/tmp -e LC_ALL=C.UTF-8 remarkable-diagrams-test sh -c 'cmake -S /src -B /src/build-test -G Ninja -DTESTS=ON > /dev/null && cmake --build /src/build-test && /src/build-test/diagrams_test'
