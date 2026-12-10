/* fbtap: show and drive the reMarkable reader app (xochitl) over VNC.
 *
 * Loaded into every program on the tablet through /etc/ld.so.preload, and
 * active only in Qt programs with a screen interface: the reader app, or your
 * own app while the reader app is stopped. Nothing is patched; apps draw and
 * read input exactly as on the tablet.
 *
 * Screen. The app paints every screen into an in-memory 32-bit image and then
 * turns it into e-paper drive signals. fbtap hooks the QImage constructor to
 * find that image (1620x2160, RGB32, wrapping the app's own memory) and serves
 * it with a small VNC (RFB) server on port 5901. The screen is checked every
 * SCAN_MS; changed areas go out as Hextile (solid, two-colour or raw 16x16
 * tiles) when the viewer accepts it, else raw. The tablet has no pointer, so
 * fbtap also gives the viewer a ring-shaped cursor to show.
 *
 * Input. fbtap creates virtual copies of the tablet's own input devices
 * through uinput, with the names and axis ranges from reMarkable's elants_spi
 * driver:
 *   "Elan touch input"   multitouch, X 0..2064, Y 0..2832
 *   "Elan marker input"  pen, X 0..11180, Y 0..15340, pressure 0..4096
 * and a keyboard. VNC pointer and key events are translated:
 *   left button   = one finger     right button = pen tip
 *   middle button = pen eraser     F9 or F12    = power button
 *   wheel         = two-finger scroll (bursts merged; never blocks other input)
 */
#define _GNU_SOURCE
#include <arpa/inet.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/input.h>
#include <linux/uinput.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#define TW 180 /* tile width  */
#define TH 120 /* tile height */
#define SCAN_MS 30 /* shortest time between two screen checks */
#define PORT 5901

static unsigned char *fb;     /* app framebuffer: 0xffRRGGBB per pixel, native endian */
static int fbw, fbh;
static long long fbbpl;
static pthread_once_t once = PTHREAD_ONCE_INIT;
static pthread_mutex_t fb_lock = PTHREAD_MUTEX_INITIALIZER;   /* held while reading the app's screen memory */

static void logf_(const char *fmt, ...) {
    va_list ap;
    fputs("fbtap: ", stderr);
    va_start(ap, fmt); vfprintf(stderr, fmt, ap); va_end(ap);
}

/* ---------- small socket helpers ---------- */
static int wr(int fd, const void *buf, size_t n) {
    const char *p = buf;
    while (n) {
        ssize_t k = send(fd, p, n, MSG_NOSIGNAL);
        if (k < 0) { if (errno == EINTR) continue; return -1; }
        p += k; n -= (size_t)k;
    }
    return 0;
}
static int rd(int fd, void *buf, size_t n) {
    char *p = buf;
    while (n) {
        ssize_t k = recv(fd, p, n, 0);
        if (k == 0) return -1;
        if (k < 0) { if (errno == EINTR) continue; return -1; }
        p += k; n -= (size_t)k;
    }
    return 0;
}
static void put16(unsigned char *p, unsigned v) { p[0] = v >> 8; p[1] = v; }
static void put32(unsigned char *p, uint32_t v) { p[0] = v >> 24; p[1] = v >> 16; p[2] = v >> 8; p[3] = v; }

/* ---------- input: virtual tablet devices through uinput ---------- */
#define TOUCH_XMAX 2064
#define TOUCH_YMAX 2832
#define PEN_XMAX 11180
#define PEN_YMAX 15340
static int ut = -1, up_pen = -1, uk = -1;   /* touch, marker, keyboard */

static void emit(int fd, int type, int code, int value) {
    struct input_event e; memset(&e, 0, sizeof e);
    e.type = type; e.code = code; e.value = value;
    if (write(fd, &e, sizeof e) < 0) { /* device gone; nothing useful to do */ }
}
static void absrange(int fd, int code, int min, int max, int res) {
    struct uinput_abs_setup a; memset(&a, 0, sizeof a);
    a.code = code; a.absinfo.minimum = min; a.absinfo.maximum = max; a.absinfo.resolution = res;
    ioctl(fd, UI_SET_ABSBIT, code); ioctl(fd, UI_ABS_SETUP, &a);
}
static int udev_create(int fd, const char *name) {
    struct uinput_setup u; memset(&u, 0, sizeof u);
    u.id.bustype = BUS_SPI; snprintf(u.name, sizeof u.name, "%s", name);
    return ioctl(fd, UI_DEV_SETUP, &u) < 0 || ioctl(fd, UI_DEV_CREATE) < 0 ? -1 : 0;
}
static const int keys_all[] = {
    KEY_ESC, KEY_1, KEY_2, KEY_3, KEY_4, KEY_5, KEY_6, KEY_7, KEY_8, KEY_9, KEY_0, KEY_MINUS, KEY_EQUAL, KEY_BACKSPACE,
    KEY_TAB, KEY_Q, KEY_W, KEY_E, KEY_R, KEY_T, KEY_Y, KEY_U, KEY_I, KEY_O, KEY_P, KEY_LEFTBRACE, KEY_RIGHTBRACE, KEY_ENTER,
    KEY_LEFTCTRL, KEY_A, KEY_S, KEY_D, KEY_F, KEY_G, KEY_H, KEY_J, KEY_K, KEY_L, KEY_SEMICOLON, KEY_APOSTROPHE, KEY_GRAVE,
    KEY_LEFTSHIFT, KEY_BACKSLASH, KEY_Z, KEY_X, KEY_C, KEY_V, KEY_B, KEY_N, KEY_M, KEY_COMMA, KEY_DOT, KEY_SLASH,
    KEY_RIGHTSHIFT, KEY_LEFTALT, KEY_SPACE, KEY_HOME, KEY_UP, KEY_PAGEUP, KEY_LEFT, KEY_RIGHT, KEY_END, KEY_DOWN,
    KEY_PAGEDOWN, KEY_DELETE, KEY_POWER, KEY_LEFTMETA, KEY_RIGHTCTRL, KEY_RIGHTALT,
};
static void uinput_setup_all(void) {
    if (ut >= 0) return;                            /* already done */
    ut = open("/dev/uinput", O_WRONLY | O_NONBLOCK);
    if (ut < 0) { logf_("no input: cannot open /dev/uinput: %s\n", strerror(errno)); return; }
    /* "Elan touch input": type-B multitouch, direct */
    ioctl(ut, UI_SET_EVBIT, EV_ABS); ioctl(ut, UI_SET_EVBIT, EV_SYN);
    ioctl(ut, UI_SET_PROPBIT, INPUT_PROP_DIRECT);
    absrange(ut, ABS_MT_SLOT, 0, 9, 0);
    absrange(ut, ABS_MT_TOUCH_MAJOR, 0, 255, 0);
    absrange(ut, ABS_MT_POSITION_X, 0, TOUCH_XMAX, TOUCH_XMAX);
    absrange(ut, ABS_MT_POSITION_Y, 0, TOUCH_YMAX, TOUCH_YMAX);
    absrange(ut, ABS_MT_TOOL_TYPE, 0, MT_TOOL_PALM, 0);
    absrange(ut, ABS_MT_TRACKING_ID, 0, 65535, 0);
    absrange(ut, ABS_MT_PRESSURE, 0, 255, 0);
    absrange(ut, ABS_MT_DISTANCE, 0, 255, 0);
    if (udev_create(ut, "Elan touch input")) { logf_("uinput touch create failed: %s\n", strerror(errno)); close(ut); ut = -1; return; }

    /* "Elan marker input": pen with pressure, tilt, distance */
    up_pen = open("/dev/uinput", O_WRONLY | O_NONBLOCK);
    ioctl(up_pen, UI_SET_EVBIT, EV_ABS); ioctl(up_pen, UI_SET_EVBIT, EV_KEY); ioctl(up_pen, UI_SET_EVBIT, EV_SYN);
    ioctl(up_pen, UI_SET_KEYBIT, BTN_TOUCH); ioctl(up_pen, UI_SET_KEYBIT, BTN_TOOL_PEN);
    ioctl(up_pen, UI_SET_KEYBIT, BTN_STYLUS); ioctl(up_pen, UI_SET_KEYBIT, BTN_STYLUS2); ioctl(up_pen, UI_SET_KEYBIT, BTN_TOOL_RUBBER);
    absrange(up_pen, ABS_X, 0, PEN_XMAX, 2832);
    absrange(up_pen, ABS_Y, 0, PEN_YMAX, 2064);
    absrange(up_pen, ABS_TILT_X, -9000, 9000, 0);
    absrange(up_pen, ABS_TILT_Y, -9000, 9000, 0);
    absrange(up_pen, ABS_PRESSURE, 0, 4096, 0);
    absrange(up_pen, ABS_DISTANCE, 0, 65535, 0);
    if (udev_create(up_pen, "Elan marker input")) { logf_("uinput marker create failed: %s\n", strerror(errno)); close(up_pen); up_pen = -1; }

    /* keyboard (also carries the power button) */
    uk = open("/dev/uinput", O_WRONLY | O_NONBLOCK);
    ioctl(uk, UI_SET_EVBIT, EV_KEY); ioctl(uk, UI_SET_EVBIT, EV_SYN);
    for (size_t i = 0; i < sizeof keys_all / sizeof keys_all[0]; i++) ioctl(uk, UI_SET_KEYBIT, keys_all[i]);
    if (udev_create(uk, "rm-vm keyboard")) { logf_("uinput keyboard create failed: %s\n", strerror(errno)); close(uk); uk = -1; }
    logf_("uinput devices created: touch=%d marker=%d keyboard=%d\n", ut, up_pen, uk);
}

static int touch_id;
static pthread_mutex_t input_lock = PTHREAD_MUTEX_INITIALIZER;

/* Mouse wheel: the app scrolls with two fingers. Wheel steps add up in
 * pan_pending, and one background thread plays them as a single two-finger
 * drag (slots 1 and 2): faster when more is waiting, fingers lifted 130 ms
 * after the last step. A pen or finger press ends the drag at once. Wheel
 * steps therefore never hold up later input or screen updates. */
#define PAN_STEP_MS 16
#define PAN_MARGIN 250     /* fingers keep this distance from the top and bottom edge */
#define PAN_IDLE_STEPS 8   /* still steps before the fingers lift */
static pthread_mutex_t pan_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t pan_cv = PTHREAD_COND_INITIALIZER, pan_done = PTHREAD_COND_INITIALIZER;
static int pan_pending, pan_x, pan_y, pan_active, pan_cancel, pan_started;

enum { FINGERS_DOWN, FINGERS_MOVE, FINGERS_UP };
static void two_fingers(int x, int y, int what) {
    static const int off[2] = { -110, 110 };
    pthread_mutex_lock(&input_lock);
    for (int f = 0; f < 2; f++) {
        emit(ut, EV_ABS, ABS_MT_SLOT, 1 + f);
        if (what == FINGERS_UP) { emit(ut, EV_ABS, ABS_MT_TRACKING_ID, -1); continue; }
        if (what == FINGERS_DOWN) emit(ut, EV_ABS, ABS_MT_TRACKING_ID, ++touch_id & 0x7fff);
        emit(ut, EV_ABS, ABS_MT_TOOL_TYPE, MT_TOOL_FINGER);
        emit(ut, EV_ABS, ABS_MT_POSITION_X, (int)((long)(x + off[f]) * TOUCH_XMAX / (fbw - 1)));
        emit(ut, EV_ABS, ABS_MT_POSITION_Y, (int)((long)y * TOUCH_YMAX / (fbh - 1)));
        emit(ut, EV_ABS, ABS_MT_TOUCH_MAJOR, 24); emit(ut, EV_ABS, ABS_MT_PRESSURE, 90);
    }
    emit(ut, EV_SYN, SYN_REPORT, 0);
    pthread_mutex_unlock(&input_lock);
}

static void *pan_thread(void *arg) {
    (void)arg;
    for (;;) {
        pthread_mutex_lock(&pan_lock);
        while (!pan_pending) pthread_cond_wait(&pan_cv, &pan_lock);
        pthread_mutex_unlock(&pan_lock);
        usleep(PAN_STEP_MS * 1000);                           /* let a burst collect */
        pthread_mutex_lock(&pan_lock);
        if (!pan_pending) { pthread_mutex_unlock(&pan_lock); continue; }   /* up and down cancelled out: no touch at all,
                                                                              two still fingers would be an "undo" tap */
        pan_active = 1;
        int x = pan_x, y = pan_y;
        pthread_mutex_unlock(&pan_lock);
        if (x < 110) x = 110;
        if (x > fbw - 111) x = fbw - 111;
        if (y < PAN_MARGIN) y = PAN_MARGIN;
        if (y > fbh - PAN_MARGIN) y = fbh - PAN_MARGIN;
        two_fingers(x, y, FINGERS_DOWN);
        int idle = 0, cancel = 0;
        while (!cancel && idle < PAN_IDLE_STEPS) {
            usleep(PAN_STEP_MS * 1000);
            int step = 0;
            pthread_mutex_lock(&pan_lock);
            cancel = pan_cancel;
            if (!cancel && pan_pending) {
                int left = abs(pan_pending);
                step = left / 6;                              /* catch up faster when more is waiting */
                if (step < 20) step = 20;
                if (step > 70) step = 70;
                if (step > left) step = left;
                if (pan_pending < 0) step = -step;
                pan_pending -= step;
            }
            pthread_mutex_unlock(&pan_lock);
            if (cancel) break;
            if (!step) { idle++; continue; }
            idle = 0;
            if (y + step < PAN_MARGIN || y + step > fbh - PAN_MARGIN) {   /* out of room: start again from the far side */
                two_fingers(x, y, FINGERS_UP); usleep(40000);
                y = step > 0 ? PAN_MARGIN : fbh - PAN_MARGIN;
                two_fingers(x, y, FINGERS_DOWN); usleep(PAN_STEP_MS * 1000);
            }
            y += step;
            two_fingers(x, y, FINGERS_MOVE);
        }
        two_fingers(x, y, FINGERS_UP);
        pthread_mutex_lock(&pan_lock);
        if (cancel) pan_pending = 0;
        pan_cancel = 0; pan_active = 0;
        pthread_cond_broadcast(&pan_done);
        pthread_mutex_unlock(&pan_lock);
    }
    return NULL;
}

static void pan_add(int x, int y, int dy) {                   /* never blocks */
    pthread_mutex_lock(&pan_lock);
    if (!pan_started) { pthread_t t; if (!pthread_create(&t, NULL, pan_thread, NULL)) { pthread_detach(t); pan_started = 1; } }
    if (!pan_active) { pan_x = x; pan_y = y; }
    pan_pending += dy;
    pthread_cond_signal(&pan_cv);
    pthread_mutex_unlock(&pan_lock);
}

static void pan_stop(void) {                                  /* end a running drag; waits at most a few steps */
    pthread_mutex_lock(&pan_lock);
    pan_pending = 0;
    if (pan_active) { pan_cancel = 1; while (pan_active) pthread_cond_wait(&pan_done, &pan_lock); }
    pthread_mutex_unlock(&pan_lock);
}

static void pointer_event_locked(int mask, int x, int y) {
    static int prev;
    int finger = mask & 1, eraser = !!(mask & 2), pen = !!(mask & 4);
    int pfinger = prev & 1, peraser = !!(prev & 2), ppen = !!(prev & 4);
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    if (x >= fbw) x = fbw - 1;
    if (y >= fbh) y = fbh - 1;
    if (ut >= 0 && !finger && !pfinger) {              /* wheel: bit 3 = up, bit 4 = down */
        if ((mask & 8) && !(prev & 8)) pan_add(x, y, 420);
        if ((mask & 16) && !(prev & 16)) pan_add(x, y, -420);
    }
    if (ut >= 0 && (finger || pfinger)) {
        int tx = (int)((long)x * TOUCH_XMAX / (fbw - 1)), ty = (int)((long)y * TOUCH_YMAX / (fbh - 1));
        emit(ut, EV_ABS, ABS_MT_SLOT, 0);
        if (finger && !pfinger) emit(ut, EV_ABS, ABS_MT_TRACKING_ID, ++touch_id & 0x7fff);
        if (finger) {
            emit(ut, EV_ABS, ABS_MT_TOOL_TYPE, MT_TOOL_FINGER);
            emit(ut, EV_ABS, ABS_MT_POSITION_X, tx); emit(ut, EV_ABS, ABS_MT_POSITION_Y, ty);
            emit(ut, EV_ABS, ABS_MT_TOUCH_MAJOR, 24); emit(ut, EV_ABS, ABS_MT_PRESSURE, 90);
        } else emit(ut, EV_ABS, ABS_MT_TRACKING_ID, -1);
        emit(ut, EV_SYN, SYN_REPORT, 0);
    }
    if (up_pen >= 0 && (pen || ppen || eraser || peraser)) {
        int tool = (eraser || peraser) && !(pen || ppen) ? BTN_TOOL_RUBBER : BTN_TOOL_PEN;
        int down = pen || eraser, pdown = ppen || peraser;
        int px = (int)((long)x * PEN_XMAX / (fbw - 1)), py = (int)((long)y * PEN_YMAX / (fbh - 1));
        if (down && !pdown) {                       /* come into range first, then touch */
            emit(up_pen, EV_KEY, tool, 1); emit(up_pen, EV_ABS, ABS_X, px); emit(up_pen, EV_ABS, ABS_Y, py);
            emit(up_pen, EV_ABS, ABS_DISTANCE, 30); emit(up_pen, EV_ABS, ABS_PRESSURE, 0); emit(up_pen, EV_SYN, SYN_REPORT, 0);
        }
        emit(up_pen, EV_ABS, ABS_X, px); emit(up_pen, EV_ABS, ABS_Y, py);
        if (down) {
            emit(up_pen, EV_ABS, ABS_DISTANCE, 0); emit(up_pen, EV_ABS, ABS_PRESSURE, 1900); emit(up_pen, EV_KEY, BTN_TOUCH, 1);
            emit(up_pen, EV_SYN, SYN_REPORT, 0);
        } else {
            emit(up_pen, EV_ABS, ABS_PRESSURE, 0); emit(up_pen, EV_KEY, BTN_TOUCH, 0); emit(up_pen, EV_SYN, SYN_REPORT, 0);
            emit(up_pen, EV_ABS, ABS_DISTANCE, 30); emit(up_pen, EV_KEY, tool, 0); emit(up_pen, EV_SYN, SYN_REPORT, 0);
        }
    }
    prev = mask;
}

static int keycode_for(uint32_t ks) {
    static const char row1[] = "1234567890", sym1[] = "!@#$%^&*()";
    static const int letters[26] = { KEY_A, KEY_B, KEY_C, KEY_D, KEY_E, KEY_F, KEY_G, KEY_H, KEY_I, KEY_J, KEY_K, KEY_L, KEY_M,
        KEY_N, KEY_O, KEY_P, KEY_Q, KEY_R, KEY_S, KEY_T, KEY_U, KEY_V, KEY_W, KEY_X, KEY_Y, KEY_Z };
    if (ks >= 'a' && ks <= 'z') return letters[ks - 'a'];
    if (ks >= 'A' && ks <= 'Z') return letters[ks - 'A'];
    for (int i = 0; i < 10; i++) if (ks == (uint32_t)row1[i] || ks == (uint32_t)sym1[i]) return KEY_1 + i;
    switch (ks) {
    case ' ': return KEY_SPACE;           case '-': case '_': return KEY_MINUS;       case '=': case '+': return KEY_EQUAL;
    case '[': case '{': return KEY_LEFTBRACE;  case ']': case '}': return KEY_RIGHTBRACE;
    case ';': case ':': return KEY_SEMICOLON;  case '\'': case '"': return KEY_APOSTROPHE;
    case '`': case '~': return KEY_GRAVE;      case '\\': case '|': return KEY_BACKSLASH;
    case ',': case '<': return KEY_COMMA;      case '.': case '>': return KEY_DOT;    case '/': case '?': return KEY_SLASH;
    case 0xff08: return KEY_BACKSPACE;    case 0xff09: return KEY_TAB;     case 0xff0d: return KEY_ENTER;  case 0xff1b: return KEY_ESC;
    case 0xffff: return KEY_DELETE;       case 0xff50: return KEY_HOME;    case 0xff51: return KEY_LEFT;   case 0xff52: return KEY_UP;
    case 0xff53: return KEY_RIGHT;        case 0xff54: return KEY_DOWN;    case 0xff55: return KEY_PAGEUP; case 0xff56: return KEY_PAGEDOWN;
    case 0xff57: return KEY_END;          case 0xffe1: return KEY_LEFTSHIFT;  case 0xffe2: return KEY_RIGHTSHIFT;
    case 0xffe3: return KEY_LEFTCTRL;     case 0xffe4: return KEY_RIGHTCTRL;  case 0xffe9: return KEY_LEFTALT; case 0xffea: return KEY_RIGHTALT;
    case 0xffeb: return KEY_LEFTMETA;
    case 0xffc6: case 0xffc9: return KEY_POWER;   /* F9 or F12 = power button */
    }
    return 0;
}
static void pointer_event(int mask, int x, int y) {
    if (mask & 7) pan_stop();                                 /* pen or finger wins over a running scroll */
    pthread_mutex_lock(&input_lock); pointer_event_locked(mask, x, y); pthread_mutex_unlock(&input_lock);
}
static void key_event(int down, uint32_t keysym) {
    int code = keycode_for(keysym);
    if (uk < 0 || !code) return;
    pthread_mutex_lock(&input_lock);
    emit(uk, EV_KEY, code, down ? 1 : 0); emit(uk, EV_SYN, SYN_REPORT, 0);
    pthread_mutex_unlock(&input_lock);
}

/* ---------- output: one thread per VNC client ---------- */
struct pixfmt { int bpp, bigendian, rs, gs, bs, native; };

static void convert_row(unsigned char *dst, const unsigned char *src, int w, const struct pixfmt *pf) {
    if (pf->native) { memcpy(dst, src, (size_t)w * 4); return; }
    const uint32_t *s = (const uint32_t *)src;
    for (int i = 0; i < w; i++) {
        uint32_t p = s[i], r = (p >> 16) & 255, g = (p >> 8) & 255, b = p & 255;
        uint32_t o = (r << pf->rs) | (g << pf->gs) | (b << pf->bs);
        if (pf->bigendian) put32(dst + 4 * i, o);
        else { dst[4 * i] = o; dst[4 * i + 1] = o >> 8; dst[4 * i + 2] = o >> 16; dst[4 * i + 3] = o >> 24; }
    }
}

static int64_t now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

/* Hextile with three tile kinds: one solid colour (1 or 5 bytes), two colours
 * (background + rectangles of the other colour), or raw pixels. Tablet screens
 * are mostly flat white with thin lines, so a full screen shrinks from 14 MB to
 * well under 1 MB. Returns the encoded length. */
static size_t hextile_rect(unsigned char *out, const unsigned char *shadow, int x0, int y0, int w, int h, const struct pixfmt *pf) {
    unsigned char *o = out;
    uint32_t bg = 0;
    int have_bg = 0;
    for (int ty = 0; ty < h; ty += 16) {
        int th = h - ty < 16 ? h - ty : 16;
        for (int tx = 0; tx < w; tx += 16) {
            int tw = w - tx < 16 ? w - tx : 16, solid = 1;
            const unsigned char *t0 = shadow + ((size_t)(y0 + ty) * fbw + x0 + tx) * 4;
            uint32_t first = *(const uint32_t *)t0;
            for (int y = 0; y < th && solid; y++) {
                const uint32_t *p = (const uint32_t *)(t0 + (size_t)y * fbw * 4);
                for (int x = 0; x < tw; x++) if (p[x] != first) { solid = 0; break; }
            }
            if (solid) {
                if (have_bg && bg == first) *o++ = 0;                     /* same colour as before   */
                else { *o++ = 2; convert_row(o, (const unsigned char *)&first, 1, pf); o += 4; bg = first; have_bg = 1; }
                continue;
            }
            /* exactly two colours (text edges aside, most of a ruled or dotted page)? */
            uint32_t c1 = 0;
            uint16_t m[16];
            int ncol = 1, n0 = 0;
            for (int y = 0; y < th && ncol < 3; y++) {
                const uint32_t *p = (const uint32_t *)(t0 + (size_t)y * fbw * 4);
                uint16_t bits = 0;
                for (int x = 0; x < tw; x++) {
                    uint32_t v = p[x];
                    if (v == first) { n0++; continue; }
                    if (ncol == 1) { c1 = v; ncol = 2; }
                    if (v != c1) { ncol = 3; break; }
                    bits |= (uint16_t)(1u << x);
                }
                m[y] = bits;
            }
            if (ncol == 2) {
                /* background = the colour already in force if it is one of the two, else the commoner one */
                int fg_is_c1 = 1;
                if (have_bg && bg == c1) fg_is_c1 = 0;
                else if (!(have_bg && bg == first) && n0 * 2 < tw * th) fg_is_c1 = 0;
                uint32_t bgc = fg_is_c1 ? first : c1, fgc = fg_is_c1 ? c1 : first;
                if (!fg_is_c1) for (int y = 0; y < th; y++) m[y] = (uint16_t)(~m[y] & ((1u << tw) - 1));
                unsigned char *hdr = o++, *cnt;
                *hdr = 4 | 8;                                             /* foreground + subrectangles */
                if (!(have_bg && bg == bgc)) { *hdr |= 2; convert_row(o, (const unsigned char *)&bgc, 1, pf); o += 4; bg = bgc; have_bg = 1; }
                convert_row(o, (const unsigned char *)&fgc, 1, pf); o += 4;
                cnt = o++;
                int n = 0;
                for (int y = 0; y < th; y++)
                    for (int x = 0; x < tw; x++) {
                        if (!(m[y] >> x & 1)) continue;
                        int w = 1, h = 1;
                        while (x + w < tw && (m[y] >> (x + w) & 1)) w++;
                        uint16_t run = (uint16_t)(((1u << w) - 1) << x);
                        while (y + h < th && (m[y + h] & run) == run) h++;
                        for (int k = 0; k < h; k++) m[y + k] &= (uint16_t)~run;
                        *o++ = (unsigned char)(x << 4 | y); *o++ = (unsigned char)((w - 1) << 4 | (h - 1));
                        n++; x += w - 1;
                    }
                *cnt = (unsigned char)n;                                  /* at most 128 (checkerboard) */
                continue;
            }
            *o++ = 1;                                                     /* raw tile                */
            for (int y = 0; y < th; y++) { convert_row(o, t0 + (size_t)y * fbw * 4, tw, pf); o += tw * 4; }
            have_bg = 0;                                                  /* viewers forget the colour after a raw tile */
        }
    }
    return (size_t)(o - out);
}

/* A ring with a centre dot, black with a white edge, as the viewer's pointer:
 * CURSOR x CURSOR pixels, then a 1-bit mask (rows padded to bytes). */
#define CURSOR 21
static size_t cursor_shape(unsigned char *out, const struct pixfmt *pf) {
    uint32_t px[CURSOR * CURSOR];
    unsigned char *mask = out + sizeof px;
    const int row = (CURSOR + 7) / 8;
    memset(mask, 0, (size_t)row * CURSOR);
    for (int y = 0; y < CURSOR; y++)
        for (int x = 0; x < CURSOR; x++) {
            int dx = x - CURSOR / 2, dy = y - CURSOR / 2, d2 = dx * dx + dy * dy;
            int black = d2 <= 2 || (d2 >= 42 && d2 <= 72);       /* dot, ring of radius 6.5..8.5 */
            int white = d2 <= 6 || (d2 >= 30 && d2 <= 90);       /* one pixel wider on each side */
            px[y * CURSOR + x] = black ? 0xff000000 : 0xffffffff;
            if (black || white) mask[y * row + x / 8] |= (unsigned char)(0x80 >> (x % 8));
        }
    convert_row(out, (const unsigned char *)px, CURSOR * CURSOR, pf);
    return sizeof px + (size_t)row * CURSOR;
}

static void serve(int c) {
    unsigned char b[256];
    int one = 1; setsockopt(c, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
    if (wr(c, "RFB 003.008\n", 12) || rd(c, b, 12)) return;
    int minor = (b[8] - '0') * 100 + (b[9] - '0') * 10 + (b[10] - '0');
    if (minor < 7) { put32(b, 1); if (wr(c, b, 4)) return; }           /* 3.3: server picks "None" */
    else {
        if (wr(c, "\1\1", 2) || rd(c, b, 1)) return;                      /* one type offered: None   */
        if (minor >= 8) { put32(b, 0); if (wr(c, b, 4)) return; }       /* SecurityResult OK        */
    }
    if (rd(c, b, 1)) return;                                              /* ClientInit */
    static const char name[] = "reMarkable VM (fbtap)";
    memset(b, 0, 24);
    put16(b, fbw); put16(b + 2, fbh);
    b[4] = 32; b[5] = 24; b[6] = 0; b[7] = 1;                             /* bpp, depth, LE, truecolour */
    put16(b + 8, 255); put16(b + 10, 255); put16(b + 12, 255);
    b[14] = 16; b[15] = 8; b[16] = 0;                                     /* shifts R,G,B */
    put32(b + 20, sizeof name - 1);
    if (wr(c, b, 24) || wr(c, name, sizeof name - 1)) return;

    struct pixfmt pf = { 32, 0, 16, 8, 0, 1 };
    int tx = (fbw + TW - 1) / TW, ty = (fbh + TH - 1) / TH;
    unsigned char *shadow = malloc((size_t)fbw * fbh * 4);
    unsigned char *dirty = malloc((size_t)tx * ty);
    unsigned char *out = malloc((size_t)fbw * TH * 4 + 4096);       /* + one byte per 16x16 tile */
    if (!shadow || !dirty || !out) goto done;
    int want = 0, force = 0, hextile = 0, cursor = 0;                 /* cursor: 1 = viewer wants a shape, 2 = sent */
    int64_t next_scan = 0;
    logf_("client connected (rfb 3.%d)\n", minor);

    for (;;) {
        struct pollfd p = { c, POLLIN, 0 };
        int64_t now = now_ms();
        int r = poll(&p, 1, !want ? 200 : next_scan > now ? (int)(next_scan - now) : 0);
        if (r < 0 && errno != EINTR) break;
        if (r > 0) {
            if (p.revents & (POLLHUP | POLLERR)) break;
            unsigned char t;
            if (rd(c, &t, 1)) break;
            if (t == 0) {                                                 /* SetPixelFormat */
                if (rd(c, b, 19)) break;
                pf.bpp = b[3]; pf.bigendian = b[5]; pf.rs = b[13]; pf.gs = b[14]; pf.bs = b[15];
                pf.native = (pf.bpp == 32 && !pf.bigendian && pf.rs == 16 && pf.gs == 8 && pf.bs == 0);
                if (pf.bpp != 32) { logf_("client wants %d bpp; only 32 supported\n", pf.bpp); break; }
                force = 1;
            } else if (t == 2) {                                          /* SetEncodings */
                if (rd(c, b, 3)) break;
                unsigned n = (b[1] << 8) | b[2];
                hextile = 0;
                while (n) {
                    unsigned k = n > 32 ? 32 : n;
                    if (rd(c, b, k * 4)) goto done;
                    for (unsigned q = 0; q < k; q++) {
                        int32_t enc = (int32_t)(((uint32_t)b[q * 4] << 24) | (b[q * 4 + 1] << 16) | (b[q * 4 + 2] << 8) | b[q * 4 + 3]);
                        if (enc == 5) hextile = 1;
                        if (enc == -239 && !cursor) cursor = 1;                /* "Cursor" pseudo-encoding */
                    }
                    n -= k;
                }
            } else if (t == 3) {                                          /* FramebufferUpdateRequest */
                if (rd(c, b, 9)) break;
                want = 1; if (!b[0]) force = 1;
            } else if (t == 4) {                                          /* KeyEvent */
                if (rd(c, b + 1, 7)) break;
                key_event(b[1], ((uint32_t)b[4] << 24) | (b[5] << 16) | (b[6] << 8) | b[7]);
            } else if (t == 5) {                                          /* PointerEvent */
                if (rd(c, b + 1, 5)) break;
                pointer_event(b[1], (b[2] << 8) | b[3], (b[4] << 8) | b[5]);
            } else if (t == 6) {                                          /* ClientCutText */
                if (rd(c, b, 7)) break;
                uint32_t n = ((uint32_t)b[3] << 24) | (b[4] << 16) | (b[5] << 8) | b[6];
                while (n) { uint32_t k = n > sizeof b ? sizeof b : n; if (rd(c, b, k)) goto done; n -= k; }
            } else { logf_("unknown client message %d\n", t); break; }
            if (!want || now_ms() < next_scan) continue;                  /* input first; screen on its own clock */
        }
        if (!want) continue;
        next_scan = now_ms() + SCAN_MS;

        /* find changed tiles, refresh the shadow copy */
        int nd = 0;
        pthread_mutex_lock(&fb_lock);
        if (!fb) { pthread_mutex_unlock(&fb_lock); break; }               /* the app is closing its screen */
        for (int j = 0; j < ty; j++)
            for (int i = 0; i < tx; i++) {
                int x0 = i * TW, y0 = j * TH, w = (x0 + TW > fbw) ? fbw - x0 : TW, h = (y0 + TH > fbh) ? fbh - y0 : TH, d = force;
                for (int y = y0; y < y0 + h; y++) {
                    const unsigned char *src = fb + (size_t)y * fbbpl + (size_t)x0 * 4;
                    unsigned char *sh = shadow + ((size_t)y * fbw + x0) * 4;
                    if (d || memcmp(sh, src, (size_t)w * 4)) { d = 1; memcpy(sh, src, (size_t)w * 4); }
                }
                dirty[j * tx + i] = d; nd += d;
            }
        pthread_mutex_unlock(&fb_lock);
        if (!nd) continue;
        force = 0; want = 0;

        /* merge horizontal runs of dirty tiles into rectangles */
        int nrect = 0;
        for (int j = 0; j < ty; j++)
            for (int i = 0; i < tx; i++)
                if (dirty[j * tx + i] && (i == 0 || !dirty[j * tx + i - 1])) nrect++;
        b[0] = 0; b[1] = 0; put16(b + 2, nrect + (cursor == 1));
        if (wr(c, b, 4)) break;
        int fail = 0;
        if (cursor == 1) {                                                /* pointer shape, once per client */
            put16(b, CURSOR / 2); put16(b + 2, CURSOR / 2); put16(b + 4, CURSOR); put16(b + 6, CURSOR); put32(b + 8, (uint32_t)-239);
            if (wr(c, b, 12) || wr(c, out, cursor_shape(out, &pf))) break;
            cursor = 2;
        }
        for (int j = 0; j < ty && !fail; j++)
            for (int i = 0; i < tx && !fail; i++) {
                if (!dirty[j * tx + i] || (i > 0 && dirty[j * tx + i - 1])) continue;
                int e = i; while (e + 1 < tx && dirty[j * tx + e + 1]) e++;
                int x0 = i * TW, y0 = j * TH, x1 = (e + 1) * TW > fbw ? fbw : (e + 1) * TW, w = x1 - x0, h = (y0 + TH > fbh) ? fbh - y0 : TH;
                put16(b, x0); put16(b + 2, y0); put16(b + 4, w); put16(b + 6, h); put32(b + 8, hextile ? 5 : 0);
                if (wr(c, b, 12)) { fail = 1; break; }
                size_t len = (size_t)w * h * 4;
                if (hextile) len = hextile_rect(out, shadow, x0, y0, w, h, &pf);
                else
                    for (int y = 0; y < h; y++)
                        convert_row(out + (size_t)y * w * 4, shadow + ((size_t)(y0 + y) * fbw + x0) * 4, w, &pf);
                if (wr(c, out, len)) fail = 1;
            }
        if (fail) break;
    }
done:
    logf_("client disconnected\n");
    free(shadow); free(dirty); free(out);
}

static void *client_thread(void *arg) {
    int c = (int)(intptr_t)arg;
    serve(c);
    close(c);
    return 0;
}

static void *server(void *arg) {
    (void)arg;
    int one = 1;
    int l = socket(AF_INET, SOCK_STREAM, 0);
    setsockopt(l, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    struct sockaddr_in a = { .sin_family = AF_INET, .sin_port = htons(PORT) };
    a.sin_addr.s_addr = htonl(INADDR_ANY);
    if (bind(l, (struct sockaddr *)&a, sizeof a) < 0 || listen(l, 2) < 0) { logf_("cannot listen on %d: %s\n", PORT, strerror(errno)); return 0; }
    logf_("serving the %dx%d screen on port %d\n", fbw, fbh, PORT);
    for (;;) {
        int c = accept(l, 0, 0);
        if (c < 0) { if (errno == EINTR) continue; break; }
        pthread_t t; pthread_attr_t at;
        pthread_attr_init(&at); pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
        if (pthread_create(&t, &at, client_thread, (void *)(intptr_t)c)) close(c);
    }
    return 0;
}

static void start(void) {
    /* fbtap's threads (this one and all it starts) take no signals: the app's
     * handlers must run on the app's own threads */
    sigset_t all, old;
    sigfillset(&all); pthread_sigmask(SIG_BLOCK, &all, &old);
    pthread_t t; pthread_attr_t at;
    pthread_attr_init(&at); pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
    pthread_create(&t, &at, server, 0);
    pthread_sigmask(SIG_SETMASK, &old, NULL);
}

/* Create the virtual input devices when a program constructs its
 * QGuiApplication: just before Qt looks for input hardware (it looks once),
 * and only in programs that have a screen interface at all. (Both forms of
 * the constructor are hooked; a program calls one or the other.) */
void _ZN15QGuiApplicationC1ERiPPci(void *self, int *argc, char **argv, int flags) {
    static void (*real)(void *, int *, char **, int);
    if (!real) real = dlsym(RTLD_NEXT, "_ZN15QGuiApplicationC1ERiPPci");
    uinput_setup_all(); real(self, argc, argv, flags);
}
void _ZN15QGuiApplicationC2ERiPPci(void *self, int *argc, char **argv, int flags) {
    static void (*real)(void *, int *, char **, int);
    if (!real) real = dlsym(RTLD_NEXT, "_ZN15QGuiApplicationC2ERiPPci");
    uinput_setup_all(); real(self, argc, argv, flags);
}

/* QImage::QImage(uchar *data, int w, int h, qsizetype bytesPerLine, Format, cleanup, cleanupInfo) */
void _ZN6QImageC1EPhiixNS_6FormatEPFvPvES2_(void *self, unsigned char *data, int w, int h, long long bpl, int fmt, void *cf, void *ci) {
    static void (*real)(void *, unsigned char *, int, int, long long, int, void *, void *);
    if (!real) real = dlsym(RTLD_NEXT, "_ZN6QImageC1EPhiixNS_6FormatEPFvPvES2_");
    real(self, data, w, h, bpl, fmt, cf, ci);
    /* Format 4 = QImage::Format_RGB32. The e-paper screen is the one large image
     * of that format that wraps existing memory; an app creates it once. */
    if (!fb && data && fmt == 4 && w >= 1000 && h >= 1000 && bpl >= (long long)w * 4) {
        fb = data; fbw = w; fbh = h; fbbpl = bpl;
        logf_("framebuffer found: %dx%d stride %lld at %p\n", w, h, bpl, (void *)data);
        pthread_once(&once, start);
    }
}

/* An app frees its screen memory when it ends. fbtap must stop reading that
 * memory first, or the app crashes on the way out. There are two ways out:
 *
 * 1. The app quits by itself: its QGuiApplication is destroyed. (Both forms
 *    of the destructor are hooked; an app calls one or the other.)
 * 2. SIGTERM or SIGINT ("systemctl stop", Ctrl-C): the e-paper library
 *    installs handlers for these with signal() and frees the screen inside
 *    them. signal() is hooked to run screen_closing() before such a handler. */
static void screen_closing(void) {
    pthread_mutex_lock(&fb_lock); fb = NULL; pthread_mutex_unlock(&fb_lock);
}

void _ZN15QGuiApplicationD1Ev(void *self) {
    static void (*real)(void *);
    if (!real) real = dlsym(RTLD_NEXT, "_ZN15QGuiApplicationD1Ev");
    screen_closing(); real(self);
}
void _ZN15QGuiApplicationD2Ev(void *self) {
    static void (*real)(void *);
    if (!real) real = dlsym(RTLD_NEXT, "_ZN15QGuiApplicationD2Ev");
    screen_closing(); real(self);
}

static void (*app_handler[2])(int);                    /* the app's handlers for SIGTERM, SIGINT */
static void before_app_handler(int sig) {
    if (fb) screen_closing();
    app_handler[sig == SIGINT](sig);
}
void (*signal(int sig, void (*handler)(int)))(int) {
    static void (*(*real)(int, void (*)(int)))(int);
    if (!real) real = dlsym(RTLD_NEXT, "signal");
    if ((sig != SIGTERM && sig != SIGINT) || handler == SIG_DFL || handler == SIG_IGN) return real(sig, handler);
    void (*previous)(int) = real(sig, before_app_handler);
    if (previous == before_app_handler) previous = app_handler[sig == SIGINT];
    app_handler[sig == SIGINT] = handler;
    return previous;
}
