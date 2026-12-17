# reMarkable's SDK for the Paper Pro: their cross-compiler plus the tablet's own
# libraries (Qt 6). "make app" uses it to build your project for the tablet.
FROM ubuntu:24.04
RUN apt-get update \
 && apt-get install -y --no-install-recommends ca-certificates curl file python3 xz-utils zstd \
 && rm -rf /var/lib/apt/lists/*

# The SDK for firmware 3.29.1.0, from https://developer.remarkable.com/links
ARG SDK_URL=https://storage.googleapis.com/remarkable-codex-toolchain/3.29.1.0/remarkable-production-image-6.0.112-ferrari-public-x86_64-toolchain.sh
ARG SDK_SHA256=e517362f102f77e0b140c0ed53a74bea8a3e6fe4048199ea44df7d9af2683ebb
RUN curl -fsSL -o /tmp/sdk.sh $SDK_URL \
 && echo "$SDK_SHA256  /tmp/sdk.sh" | sha256sum -c \
 && sh /tmp/sdk.sh -y -d /opt/sdk \
 && rm /tmp/sdk.sh

COPY build-app /usr/local/bin/
ENTRYPOINT ["build-app"]
