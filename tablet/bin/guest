#!/bin/sh
# Run a command (or an interactive shell) on the tablet, as root, over SSH.
exec ssh -q -i /state/ssh_key -o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null \
    -o ConnectTimeout=5 root@127.0.0.1 "$@"
