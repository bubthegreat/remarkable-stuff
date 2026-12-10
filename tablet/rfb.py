#!/usr/bin/env python3
"""Scripted VNC client for the tablet's screen server (fbtap). Standard library only.

usage: rfb [--host HOST] [--port PORT] COMMAND...

  ping                 succeed if the screen server answers
  drawn                succeed if the screen shows anything (it is blank while the app starts)
  check                self-test: the screen is not blank, and the compressed
                       (Hextile) and raw copies of it are the same picture
  shot                 write the screen to stdout as a PNG
  tap X Y              finger tap at tablet pixel (X, Y); the screen is 1620 x 2160
  drag X0 Y0 X1 Y1     finger drag
  pen X0 Y0 X1 Y1      pen stroke
  erase X0 Y0 X1 Y1    stroke with the pen's eraser end
  wheel X Y N          N wheel steps at (X, Y); positive scrolls down
  key KEYSYM           press and release a key (X11 keysym; 0xffc6 = F9 = power button)
  type TEXT            type ASCII text
  sleep SECONDS

Commands run in order:  rfb tap 175 450 sleep 3 shot > page.png
"""
import socket, struct, sys, time, zlib

FINGER, ERASER, PEN, WHEEL_UP, WHEEL_DOWN = 1, 2, 4, 8, 16     # VNC button mask bits, as fbtap reads them
RAW, HEXTILE = 0, 5


class Rfb:
    def __init__(self, host, port, encoding=RAW):
        self.s = socket.create_connection((host, port), timeout=20)
        if not self.read(12).startswith(b"RFB "):
            raise RuntimeError("not a VNC server")
        self.s.sendall(b"RFB 003.008\n")
        self.read(self.read(1)[0]); self.s.sendall(b"\x01")           # security type 1: none
        self.read(4); self.s.sendall(b"\x01")                         # result; ClientInit
        self.w, self.h = struct.unpack(">HH", self.read(4)); self.read(16)
        self.read(struct.unpack(">I", self.read(4))[0])               # desktop name
        # pixels as 4 bytes: red, green, blue, unused
        self.s.sendall(struct.pack(">BxxxBBBBHHHBBBxxx", 0, 32, 24, 0, 1, 255, 255, 255, 0, 8, 16))
        self.s.sendall(struct.pack(">BxHi", 2, 1, encoding))

    def read(self, n):
        buf = bytearray()
        while len(buf) < n:
            chunk = self.s.recv(min(1 << 20, n - len(buf)))
            if not chunk:
                raise EOFError("server closed the connection")
            buf += chunk
        return bytes(buf)

    # ---- screen ----
    def screen(self):
        """The whole screen as a bytearray, 4 bytes per pixel (red, green, blue, unused)."""
        fb = bytearray(self.w * self.h * 4)

        def put(x, y, w, h, pixels):
            for row in range(h):
                at = ((y + row) * self.w + x) * 4
                fb[at:at + w * 4] = pixels[row * w * 4:(row + 1) * w * 4]

        self.s.sendall(struct.pack(">BBHHHH", 3, 0, 0, 0, self.w, self.h))
        if self.read(1)[0] != 0:
            raise RuntimeError("unexpected message from the server")
        self.read(1)
        for _ in range(struct.unpack(">H", self.read(2))[0]):
            x, y, w, h, encoding = struct.unpack(">HHHHi", self.read(12))
            if encoding == RAW:
                put(x, y, w, h, self.read(w * h * 4))
            elif encoding == HEXTILE:
                self.hextile(x, y, w, h, put)
            else:
                raise RuntimeError(f"unexpected encoding {encoding}")
        return fb

    def hextile(self, x, y, w, h, put):
        background = foreground = None
        for ty in range(0, h, 16):
            th = min(16, h - ty)
            for tx in range(0, w, 16):
                tw = min(16, w - tx)
                kind = self.read(1)[0]
                if kind & 1:                                          # raw tile
                    put(x + tx, y + ty, tw, th, self.read(tw * th * 4))
                    background = None                                 # fbtap names the colour again after a raw tile
                    continue
                if kind & 2:
                    background = self.read(4)
                if background is None or kind & ~14:
                    raise RuntimeError(f"bad Hextile tile (kind {kind})")
                put(x + tx, y + ty, tw, th, background * (tw * th))
                if kind & 4:
                    foreground = self.read(4)
                if kind & 8:                                          # rectangles in the foreground colour
                    rects = self.read(self.read(1)[0] * 2)
                    for i in range(0, len(rects), 2):
                        rx, ry, rw, rh = rects[i] >> 4, rects[i] & 15, (rects[i + 1] >> 4) + 1, (rects[i + 1] & 15) + 1
                        if rx + rw > tw or ry + rh > th:
                            raise RuntimeError("Hextile rectangle outside its tile")
                        put(x + tx + rx, y + ty + ry, rw, rh, foreground * (rw * rh))

    def png(self):
        fb = self.screen()
        rgb = bytearray(self.w * self.h * 3)
        for channel in range(3):
            rgb[channel::3] = fb[channel::4]
        rows = b"".join(b"\0" + rgb[y * self.w * 3:(y + 1) * self.w * 3] for y in range(self.h))

        def chunk(kind, data):
            return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))

        return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", self.w, self.h, 8, 2, 0, 0, 0))
                + chunk(b"IDAT", zlib.compress(rows, 6)) + chunk(b"IEND", b""))

    # ---- input ----
    def pointer(self, x, y, buttons):
        self.s.sendall(struct.pack(">BBHH", 5, buttons, int(x), int(y)))

    def tap(self, x, y):
        self.pointer(x, y, 0); time.sleep(0.05)
        self.pointer(x, y, FINGER); time.sleep(0.12)
        self.pointer(x, y, 0)

    def stroke(self, x0, y0, x1, y1, button, steps=20, pause=0.02):
        self.pointer(x0, y0, 0); time.sleep(0.05)
        self.pointer(x0, y0, button)
        for i in range(1, steps + 1):
            time.sleep(pause)
            self.pointer(x0 + (x1 - x0) * i / steps, y0 + (y1 - y0) * i / steps, button)
        time.sleep(0.05)
        self.pointer(x1, y1, 0)

    def wheel(self, x, y, steps):
        for _ in range(abs(steps)):
            self.pointer(x, y, WHEEL_DOWN if steps > 0 else WHEEL_UP)
            self.pointer(x, y, 0)
            time.sleep(0.05)

    def key(self, keysym):
        self.s.sendall(struct.pack(">BBxxI", 4, 1, keysym)); time.sleep(0.05)
        self.s.sendall(struct.pack(">BBxxI", 4, 0, keysym))


def check(host, port):
    """Fetch the screen raw and as Hextile; they must be the same, non-blank picture."""
    for attempt in range(5):                # the screen may change between the two fetches; try again
        raw, packed = Rfb(host, port, RAW).screen(), Rfb(host, port, HEXTILE).screen()
        if all(raw[c::4] == packed[c::4] for c in range(3)):
            if len(set(raw[0::4])) < 2:
                sys.exit("FAILED: the screen is blank")
            print("ok: screen server answers, the screen has content, Hextile matches raw")
            return
        time.sleep(2)
    sys.exit("FAILED: the Hextile screen differs from the raw screen")


def main(args):
    host, port = "127.0.0.1", 5901
    while args[:1] in (["--host"], ["--port"]):
        if args[0] == "--host": host = args[1]
        else: port = int(args[1])
        args = args[2:]
    if not args or args[0] in ("-h", "--help"):
        sys.exit(__doc__)
    if args[0] == "ping":
        socket.setdefaulttimeout(3)
        try:
            ok = socket.create_connection((host, port)).recv(4) == b"RFB "
        except OSError:
            ok = False
        sys.exit(0 if ok else 1)
    if args[0] == "drawn":
        try:
            sys.exit(0 if len(set(Rfb(host, port, HEXTILE).screen()[0::4])) > 1 else 1)
        except (OSError, EOFError):
            sys.exit(1)
    if args[0] == "check":
        return check(host, port)

    r = Rfb(host, port)
    strokes = {"drag": FINGER, "pen": PEN, "erase": ERASER}
    i = 0
    while i < len(args):
        c, a = args[i], args[i + 1:]
        if c == "shot": sys.stdout.buffer.write(r.png()); i += 1
        elif c == "tap": r.tap(int(a[0]), int(a[1])); i += 3
        elif c in strokes: r.stroke(*(int(v) for v in a[:4]), strokes[c]); i += 5
        elif c == "wheel": r.wheel(int(a[0]), int(a[1]), int(a[2])); i += 4
        elif c == "key": r.key(int(a[0], 0)); i += 2
        elif c == "type":
            for ch in a[0]: r.key(ord(ch))
            i += 2
        elif c == "sleep": time.sleep(float(a[0])); i += 2
        else: sys.exit(f"unknown command: {c}\n{__doc__}")
    time.sleep(0.1)


if __name__ == "__main__":
    main(sys.argv[1:])
