# Builds the helper twice: for the tablet (aarch64, static) and for this computer (to run the tests).
FROM debian:trixie-slim AS build
RUN apt-get update && apt-get install -y --no-install-recommends make gcc g++ libc6-dev pkg-config python3 \
        gcc-aarch64-linux-gnu g++-aarch64-linux-gnu libc6-dev-arm64-cross curl ca-certificates && rm -rf /var/lib/apt/lists/*
ARG MUPDF=1.26.10
RUN curl -fsSL https://mupdf.com/downloads/archive/mupdf-$MUPDF-source.tar.gz | tar xz -C / && mv /mupdf-$MUPDF-source /mupdf
WORKDIR /mupdf
# no OCR, JavaScript, e-book formats or CJK fonts: the helper only edits PDFs
ENV OPTS="build=release HAVE_X11=no HAVE_GLUT=no HAVE_CURL=no HAVE_LIBCRYPTO=no tesseract=no barcode=no mujs=no html=no xps=no svg=no brotli=no extract=no"
RUN make -j$(nproc) $OPTS OUT=build/host libs
RUN make -j$(nproc) $OPTS OUT=build/arm64 OS=Linux CC=aarch64-linux-gnu-gcc CXX=aarch64-linux-gnu-g++ AR=aarch64-linux-gnu-ar LD=aarch64-linux-gnu-ld RANLIB=aarch64-linux-gnu-ranlib libs
COPY notelinks.c /src/
RUN mkdir /out \
 && gcc -O2 -Wall -Iinclude /src/notelinks.c -o /out/notelinks-host build/host/libmupdf.a build/host/libmupdf-third.a -static -lm \
 && aarch64-linux-gnu-gcc -O2 -Wall -Iinclude /src/notelinks.c -o /out/notelinks-arm64 build/arm64/libmupdf.a build/arm64/libmupdf-third.a -static -lm \
 && aarch64-linux-gnu-strip /out/notelinks-arm64
FROM scratch
COPY --from=build /out/ /
