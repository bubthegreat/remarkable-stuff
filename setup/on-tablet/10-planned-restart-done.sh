#!/bin/bash
# The reader has been restarted: from here on an abort is a real crash again.
rm -f /run/systemd/system/xochitl.service.d/zz-planned-restart.conf
[ -e /run/core_pattern.saved ] && cat /run/core_pattern.saved > /proc/sys/kernel/core_pattern && rm /run/core_pattern.saved
systemctl daemon-reload
