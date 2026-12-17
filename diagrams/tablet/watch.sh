#!/bin/bash
# xovi runs this after it has started the reader: open the app when its menu entry asks for it.
mkdir -p /run/diagrams
systemctl stop diagrams-open.path 2>/dev/null
systemctl reset-failed diagrams-open.service diagrams-open.path 2>/dev/null
systemd-run --quiet --unit=diagrams-open --path-property=PathChanged=/run/diagrams/open /bin/bash /home/root/diagrams-app/open.sh
