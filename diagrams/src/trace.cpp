#include "trace.h"
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QMetaObject>
#include <array>
#include <atomic>
#include <cmath>
#include <ctime>
#include <fcntl.h>
#include <drm/drm.h>
#include <drm/drm_mode.h>
#include <linux/input.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <map>
#include <thread>
#include <unistd.h>
#include <vector>

namespace Trace {
struct Line { const char *what; int64_t at, a, b; };
static std::vector<Line> &lines() { static std::vector<Line> l(400000); return l; }
static std::atomic<size_t> count{0};

bool on() { static const bool yes = qEnvironmentVariableIsSet("DIAGRAMS_TRACE"); return yes; }
int64_t now() { timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000000000LL + t.tv_nsec; }
void add(const char *what, int64_t at, int64_t a, int64_t b) {
    if (!on()) return;
    const size_t i = count++;
    if (i < lines().size()) lines()[i] = {what, at, a, b};
}
void write() {
    if (!on()) return;
    QFile f(qEnvironmentVariable("DIAGRAMS_TRACE"));
    if (!f.open(QFile::WriteOnly)) return;
    for (size_t i = 0; i < std::min<size_t>(count, lines().size()); i++) f.write(QByteArray(lines()[i].what) + ',' + QByteArray::number(qlonglong(lines()[i].at)) + ',' + QByteArray::number(qlonglong(lines()[i].a)) + ',' + QByteArray::number(qlonglong(lines()[i].b)) + '\n');
}

void watchPanel() {
    std::thread([] {
        usleep(2500000);                                       // the display is set up by then
        struct Buffer { const volatile uint64_t *at; size_t words; };
        // Which frame is on the panel now? The kernel tells, and lets us look into its memory.
        const int card = open("/dev/dri/card0", O_RDWR | O_CLOEXEC);
        drm_mode_card_res res{};
        std::vector<uint32_t> crtcs(8);
        res.crtc_id_ptr = uint64_t(crtcs.data()); res.count_crtcs = crtcs.size();
        if (card < 0 || ioctl(card, DRM_IOCTL_MODE_GETRESOURCES, &res) < 0 || !res.count_crtcs) { add("nocrtc", now()); return; }
        std::map<uint32_t, Buffer> frames; uint32_t last = 0;
        const size_t step = 7;
        for (;;) {
            drm_mode_crtc crtc{}; crtc.crtc_id = crtcs[0];
            if (ioctl(card, DRM_IOCTL_MODE_GETCRTC, &crtc) == 0 && crtc.fb_id && crtc.fb_id != last) {
                const int64_t at = now();
                last = crtc.fb_id;
                if (!frames.count(last)) {
                    drm_mode_fb_cmd fb{}; fb.fb_id = last; drm_mode_map_dumb map{};
                    if (ioctl(card, DRM_IOCTL_MODE_GETFB, &fb) < 0) { add("nofb", at, errno); continue; }
                    map.handle = fb.handle;
                    const size_t size = size_t(fb.pitch) * fb.height;
                    void *m = ioctl(card, DRM_IOCTL_MODE_MAP_DUMB, &map) < 0 ? MAP_FAILED : mmap(nullptr, size, PROT_READ, MAP_SHARED, card, map.offset);
                    if (m == MAP_FAILED) { add("nomap", at, errno); frames[last] = {nullptr, 0}; continue; }
                    frames[last] = {static_cast<const volatile uint64_t *>(m), size / 8};
                    add("buffer", at, fb.pitch, fb.height);
                }
                const Buffer b = frames[last];
                if (!b.at) continue;
                const uint64_t tries[3] = {b.at[b.words / 2], b.at[b.words / 3], b.at[b.words / 5]};
                const uint64_t idle = tries[1] == tries[2] ? tries[1] : tries[0];
                int64_t busy = 0;
                for (size_t i = 0; i < b.words; i += step) busy += b.at[i] != idle;
                add("flip", at, now() - at, busy);
            }
            usleep(200);
        }
    }).detach();
}

void replayMarker() {
    std::thread([] {
        int fd = -1; input_absinfo x{}, y{};
        for (const QString &name : QDir("/dev/input").entryList({"event*"}, QDir::System)) {
            fd = open(("/dev/input/" + name).toLocal8Bit().constData(), O_RDWR | O_CLOEXEC);
            char what[80] = {};
            if (fd >= 0 && ioctl(fd, EVIOCGNAME(sizeof what), what) > 0 && QByteArray(what) == "Elan marker input" && ioctl(fd, EVIOCGABS(ABS_X), &x) == 0 && ioctl(fd, EVIOCGABS(ABS_Y), &y) == 0) break;
            if (fd >= 0) close(fd);
            fd = -1;
        }
        const double rate = std::max(1, qEnvironmentVariableIntValue("DIAGRAMS_RATE") ?: 400);
        auto send = [&](std::initializer_list<std::array<int, 3>> events) {
            input_event e[12]{}; int n = 0;
            for (auto &v : events) { e[n].type = v[0]; e[n].code = v[1]; e[n].value = v[2]; n++; }
            e[n++].type = EV_SYN;
            if (::write(fd, e, n * sizeof *e) < 0) return;
        };
        timespec next; clock_gettime(CLOCK_MONOTONIC, &next);
        auto wait = [&](double seconds) {
            next.tv_nsec += long(seconds * 1e9); next.tv_sec += next.tv_nsec / 1000000000; next.tv_nsec %= 1000000000;
            clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &next, nullptr);
        };
        wait(3);
        if (qEnvironmentVariableIsSet("DIAGRAMS_MARKS")) {     // short marks, one at a time
            for (int i = 0; fd >= 0 && i < 12; i++) {
                const int px = (250 + 80 * i) * x.maximum / 1620, py = (i % 2 ? 1500 : 400) * y.maximum / 2160;
                send({{EV_KEY, BTN_TOOL_PEN, 1}, {EV_ABS, ABS_X, px}, {EV_ABS, ABS_Y, py}}); wait(.02);
                send({{EV_ABS, ABS_PRESSURE, 1900}, {EV_KEY, BTN_TOUCH, 1}}); wait(.01);
                send({{EV_ABS, ABS_X, px + x.maximum / 5}, {EV_ABS, ABS_Y, py + y.maximum / 5}}); wait(2);
                send({{EV_ABS, ABS_PRESSURE, 0}, {EV_KEY, BTN_TOUCH, 0}}); wait(.02);
                send({{EV_KEY, BTN_TOOL_PEN, 0}}); wait(1.5);
            }
            if (fd >= 0) { close(fd); fd = -1; }
        }
        if (fd >= 0) { send({{EV_KEY, BTN_TOOL_PEN, 1}, {EV_ABS, ABS_DISTANCE, 60}}); wait(.25); }     // the hand comes closer
        if (qEnvironmentVariableIsSet("DIAGRAMS_LETTERS")) {   // like handwriting: 300 short strokes close after each other
            for (int i = 0; fd >= 0 && i < 300; i++) {
                const double x0 = 150 + (i % 50) * 26, y0 = 500 + (i / 50) * 90;
                auto at = [&](double t) { return std::array<int, 2>{int((x0 + 10 * std::sin(2 * M_PI * t / .13)) / 1620 * x.maximum), int((y0 + 40 * t / .13) / 2160 * y.maximum)}; };
                auto p = at(0);
                send({{EV_KEY, BTN_TOOL_PEN, 1}, {EV_ABS, ABS_X, p[0]}, {EV_ABS, ABS_Y, p[1]}});
                send({{EV_ABS, ABS_PRESSURE, 1900}, {EV_KEY, BTN_TOUCH, 1}});
                for (double t = 0; t < .13; t += 1 / rate) { wait(1 / rate); p = at(t); send({{EV_ABS, ABS_X, p[0]}, {EV_ABS, ABS_Y, p[1]}}); }
                send({{EV_ABS, ABS_PRESSURE, 0}, {EV_KEY, BTN_TOUCH, 0}});
                wait(.06);
            }
            if (fd >= 0) { close(fd); fd = -1; }
        }
        for (int line = 0; fd >= 0 && line < 4; line++) {
            auto at = [&](double t) {                          // loops, as in joined-up handwriting
                const double px = 200 + 330 * t + 34 * std::cos(2 * M_PI * 2.5 * t), py = 700 + 260 * line + 50 * std::sin(2 * M_PI * 2.5 * t);
                return std::array<int, 2>{int(px / 1620 * x.maximum), int(py / 2160 * y.maximum)};
            };
            auto p = at(0);
            send({{EV_KEY, BTN_TOOL_PEN, 1}, {EV_ABS, ABS_X, p[0]}, {EV_ABS, ABS_Y, p[1]}, {EV_ABS, ABS_DISTANCE, 30}});
            wait(.05);
            send({{EV_ABS, ABS_DISTANCE, 0}, {EV_ABS, ABS_PRESSURE, 1900}, {EV_KEY, BTN_TOUCH, 1}});
            for (double t = 0; t < 3; t += 1 / rate) { wait(1 / rate); p = at(t); send({{EV_ABS, ABS_X, p[0]}, {EV_ABS, ABS_Y, p[1]}}); }
            send({{EV_ABS, ABS_PRESSURE, 0}, {EV_KEY, BTN_TOUCH, 0}});
            wait(.02);
            send({{EV_KEY, BTN_TOOL_PEN, 0}, {EV_ABS, ABS_DISTANCE, 100}});
            wait(.6);
        }
        if (fd >= 0) close(fd);
        wait(2);
        QMetaObject::invokeMethod(qApp, [] { write(); QCoreApplication::quit(); }, Qt::QueuedConnection);
    }).detach();
}
}
