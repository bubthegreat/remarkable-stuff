# Qt for this computer, to run the tests
FROM debian:trixie-slim
RUN apt-get update \
 && apt-get install -y --no-install-recommends ca-certificates cmake g++ make ninja-build qt6-base-dev qt6-base-private-dev qt6-declarative-dev qt6-declarative-private-dev zlib1g-dev \
    qml6-module-qtquick qml6-module-qtquick-window qml6-module-qtqml-workerscript fonts-dejavu-core fonts-liberation \
 && rm -rf /var/lib/apt/lists/*
