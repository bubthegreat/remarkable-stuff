# Browser viewer: stock noVNC, bridged to the tablet's screen server.
FROM ubuntu:24.04
RUN apt-get update \
 && apt-get install -y --no-install-recommends novnc websockify \
 && rm -rf /var/lib/apt/lists/*
COPY index.html /usr/share/novnc/index.html
EXPOSE 6080
CMD ["websockify", "--web", "/usr/share/novnc", "6080", "tablet:5901"]
