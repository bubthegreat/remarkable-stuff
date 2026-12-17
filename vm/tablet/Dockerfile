# The tablet: QEMU running reMarkable's own kernel and the Paper Pro's root
# filesystem (fetched at setup, never part of this image), plus a few stand-ins
# for hardware.

FROM ubuntu:24.04 AS build
RUN apt-get update \
 && apt-get install -y --no-install-recommends \
        bc bison build-essential ca-certificates curl flex git git-lfs libssl-dev python3 \
        gcc-aarch64-linux-gnu libc6-dev-arm64-cross \
 && rm -rf /var/lib/apt/lists/*

# Kernel: reMarkable's published source for the Paper Pro, their configuration
# plus kernel/rm-vm.config, plus a stand-in for the orientation sensor.
ARG KERNEL_BRANCH=rmpp_6.12.49_v3.29.x
RUN git lfs install --skip-repo \
 && git clone --depth 1 --branch $KERNEL_BRANCH https://github.com/reMarkable/linux-imx-rm /tmp/src \
 && mkdir /linux && tar -xzf /tmp/src/*.tar.gz -C /linux --strip-components=1 \
 && rm -rf /tmp/src
COPY kernel/ /tmp/kernel/
RUN cd /linux \
 && cp /tmp/kernel/rm-vm.config arch/arm64/configs/ \
 && cp /tmp/kernel/virt_orientation.c drivers/platform/remarkable/ \
 && echo 'obj-y += virt_orientation.o' >> drivers/platform/remarkable/Makefile \
 && make ARCH=arm64 CROSS_COMPILE=aarch64-linux-gnu- ferrari_defconfig rm-vm.config \
 && make ARCH=arm64 CROSS_COMPILE=aarch64-linux-gnu- -j"$(nproc)" Image

# SoftHSM for the tablet's CPU: a software key store that replaces the
# secure-hardware one.
ARG SOFTHSM_URL=http://ports.ubuntu.com/pool/universe/s/softhsm2
RUN cd /tmp \
 && curl -fsSLO $SOFTHSM_URL/libsofthsm2_2.6.1-2.2ubuntu3_arm64.deb \
 && curl -fsSLO $SOFTHSM_URL/softhsm2_2.6.1-2.2ubuntu3_arm64.deb \
 && echo "8a1ae89446421cfae5b97e78601438edd6fb3b80df113356c156e8f7d58eaf6e  libsofthsm2_2.6.1-2.2ubuntu3_arm64.deb" | sha256sum -c \
 && echo "eba3913aab54f55c0e3760dc61fac4e8251b1794b0169a3dae26aad89d991325  softhsm2_2.6.1-2.2ubuntu3_arm64.deb" | sha256sum -c \
 && for deb in *softhsm2_*.deb; do dpkg-deb -x $deb /softhsm; done

# fbtap: screen server and virtual input devices, loaded into the reader app.
COPY fbtap.c /tmp/
RUN aarch64-linux-gnu-gcc -shared -fPIC -O2 -Wall -Werror -pthread -o /fbtap.so /tmp/fbtap.c


FROM ubuntu:24.04
RUN apt-get update \
 && apt-get install -y --no-install-recommends \
        qemu-system-arm device-tree-compiler e2fsprogs openssh-client python3 \
        ca-certificates cpio curl \
        novnc websockify \
 && rm -rf /var/lib/apt/lists/*

COPY --from=build /linux/arch/arm64/boot/Image /vm/Image
COPY rm-vm.dts /vm/
# guest/ is laid over the tablet's root filesystem at start (see entrypoint.sh)
COPY guest/ /vm/guest/
COPY --from=build /fbtap.so /vm/guest/opt/rm-vm/fbtap.so
COPY --from=build /softhsm/usr/bin/softhsm2-util /vm/guest/opt/rm-vm/softhsm2-util
COPY --from=build /softhsm/usr/lib/softhsm/libsofthsm2.so /vm/guest/usr/lib/libckteec.so.0.1.0
COPY entrypoint.sh /vm/entrypoint.sh
# the page at http://localhost:6080: stock noVNC, opened straight on the tablet's screen
COPY index.html /usr/share/novnc/index.html
# guest: run a command on the tablet; rfb: scripted input, screenshots, self-test
COPY bin/ /usr/local/bin/

EXPOSE 22 6080
ENTRYPOINT ["/vm/entrypoint.sh"]
