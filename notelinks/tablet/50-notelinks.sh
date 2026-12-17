#!/bin/bash
# xovi runs this after it has started the reader: keep the helper running until the next restart.
D=/home/root
systemctl stop notelinks.service 2>/dev/null
systemctl reset-failed notelinks.service 2>/dev/null
mkdir -p /run/notelinks
systemd-run --quiet --unit=notelinks --property=Restart=on-failure --property=Nice=5 \
    $D/notelinks/notelinks serve $D/.local/share/remarkable/xochitl $D/.local/share/notelinks /run/notelinks
