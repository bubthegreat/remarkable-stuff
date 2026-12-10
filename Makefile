# Virtual reMarkable Paper Pro. Needs Docker (with compose) and make.
URL := http://localhost:6080
DC  := docker compose

.DEFAULT_GOAL := help
.PHONY: help setup run stop shell logs screenshot test reset clean

help:
	@echo "make setup        build everything and fetch the tablet's firmware"
	@echo "make run          start the tablet; prints the URL to open"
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
