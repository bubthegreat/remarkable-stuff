#!/bin/sh
# The reader app keeps keys in a PKCS#11 key store backed by secure hardware
# (libckteec). In the VM that library is replaced by SoftHSM. The app expects
# two tokens, "user-token" and "device-token", both with PIN "none", and a
# device key in the second one. Create them once.
set -e
export SOFTHSM2_CONF=/opt/rm-vm/softhsm2.conf
lib=/usr/lib/libckteec.so.0.1.0
dir=/home/root/.rm-vm

rm -rf $dir/tokens
mkdir -p $dir/tokens
for token in user-token device-token; do
    /opt/rm-vm/softhsm2-util --module $lib --init-token --free --label $token --so-pin 12345678 --pin none
done
pkcs11-tool --module $lib --token-label device-token --login --pin none \
    --keypairgen --key-type EC:prime256v1 --label device-key --id 01
touch $dir/keystore-ready
