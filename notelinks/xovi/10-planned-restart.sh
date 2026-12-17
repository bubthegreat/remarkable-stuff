#!/bin/bash
# xovi runs this before it reloads systemd and restarts the reader.
# 1. A deliberate restart must not count towards the tablet's limit of 4 reader starts in 10 minutes.
# 2. The reader aborts when it is stopped while still starting up, and systemd answers a failed reader
#    with emergency mode. For this one stop, count an abort as clean. systemd never does that for a
#    process that dumped core, so core dumps are off until the post hook. A reboot also undoes all this.
# 3. While it starts, the reader sets up the tablet's secure key store. Stopped in the middle of that, it leaves the
#    key store stuck: every later start crashes (Pkcs11 DeviceError) until the tablet reboots. So never stop a
#    reader that has not been up for 20 seconds.
# 4. Allow 5 starts in 10 minutes instead of 4 (until the tablet restarts).
while [ "$(systemctl is-active xochitl.service)" = active ]; do
    since=$(systemctl show -p ActiveEnterTimestampMonotonic --value xochitl.service)
    up=$(( $(cut -d. -f1 /proc/uptime) - since / 1000000 ))
    [ "$up" -ge 20 ] && break
    sleep 1
done
mkdir -p /run/systemd/system/xochitl.service.d
printf '[Unit]\nStartLimitBurst=5\n' > /run/systemd/system/xochitl.service.d/zz-reader-limit.conf
systemctl reset-failed xochitl.service
[ -e /run/core_pattern.saved ] || cat /proc/sys/kernel/core_pattern > /run/core_pattern.saved
echo /dev/null/off > /proc/sys/kernel/core_pattern
mkdir -p /run/systemd/system/xochitl.service.d
printf '[Service]\nSuccessExitStatus=SIGABRT\n' > /run/systemd/system/xochitl.service.d/zz-planned-restart.conf
