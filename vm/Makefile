# Virtual reMarkable Paper Pro. Needs Docker (with compose) and make.
URL := http://localhost:6080
DC  := docker compose

.DEFAULT_GOAL := help
.PHONY: help setup run app stop shell logs screenshot test reset clean

help:
	@echo "make setup        build everything and fetch the tablet's firmware"
	@echo "make run          start the tablet; prints the URL to open"
	@echo "make app APP=dir  build the CMake project in dir with reMarkable's SDK, run it on the tablet"
	@echo "make stop         power the tablet off"
	@echo "make shell        root shell on the tablet"
	@echo "make logs         follow the tablet's console"
	@echo "make screenshot   save the tablet's screen to screenshot.png"
	@echo "make test         check a running tablet end to end"
	@echo "make reset        factory reset: erase the tablet's /home and /data"
	@echo "make clean        remove containers, images and all tablet data"
	@echo
	@echo "Other firmware sources for setup (a Paper Pro root partition image):"
	@echo "  make setup FIRMWARE=root.img    from a file (.gz is fine)"
	@echo "  make setup TABLET=root@HOST     from your own tablet, over SSH"

setup:
	$(DC) build
ifdef FIRMWARE
	gzip -dcf "$(FIRMWARE)" | $(DC) run --rm -T tablet import
else ifdef TABLET
	ssh $(TABLET) 'dd if=$$(sed -n "s/.*root=\([^ ]*\).*/\1/p" /proc/cmdline) bs=1M' | $(DC) run --rm -T tablet import
else
	$(DC) run --rm tablet download
endif

run:
	$(DC) up -d --wait
	@echo
	@echo "Tablet is up: $(URL)"
	@echo "left button = finger, right = pen, middle = eraser, wheel = scroll, F9 = power button"

# Build with the SDK (as you, so the build folder is yours), copy the program
# to the tablet, and run it in place of the reader app. Ctrl-C ends it.
app:
	@test -d "$(APP)" || { echo "usage: make app APP=path/to/cmake/project"; exit 1; }
	$(DC) run --rm --user $$(id -u):$$(id -g) -v "$(abspath $(APP))":/src sdk
	@program=$$(cat "$(APP)/build-rm/.program") && \
	  $(DC) exec -T tablet guest "cat > /home/root/$$program.new && chmod +x /home/root/$$program.new && mv -f /home/root/$$program.new /home/root/$$program" < "$(APP)/build-rm/$$program" && \
	  echo "running $$program on the tablet; Ctrl-C to stop" && \
	  $(DC) exec tablet guest /opt/rm-vm/run-app /home/root/$$program

stop:
	$(DC) down

shell:
	$(DC) exec tablet guest

logs:
	$(DC) logs -f tablet

screenshot:
	$(DC) exec -T tablet rfb shot > screenshot.png
	@echo "saved screenshot.png"

test:
	$(DC) exec -T tablet rfb check

reset: stop
	$(DC) run --rm -T tablet reset

clean:
	$(DC) down --volumes --rmi local
