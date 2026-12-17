#include "pen.h"
#include "trace.h"
#include <QDir>
#include <QDebug>
#ifdef Q_OS_LINUX
#include <fcntl.h>
#include <linux/input.h>
#include <sys/ioctl.h>
#include <unistd.h>
#endif

Pen::Pen(QObject *parent) : QObject(parent) {
    for (const QString &name : QDir("/dev/input").entryList({"event*"}, QDir::System)) {
        const int fd = open(("/dev/input/" + name).toLocal8Bit().constData(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0) continue;
        unsigned long keys[KEY_MAX / (8 * sizeof(long)) + 1] = {};
        ioctl(fd, EVIOCGBIT(EV_KEY, sizeof keys), keys);
        auto has = [&](int key) { return keys[key / (8 * sizeof(long))] >> (key % (8 * sizeof(long))) & 1; };
        input_absinfo x, y;
        if (has(BTN_TOOL_PEN) && ioctl(fd, EVIOCGABS(ABS_X), &x) == 0 && ioctl(fd, EVIOCGABS(ABS_Y), &y) == 0 && x.maximum > x.minimum && y.maximum > y.minimum) {
            int clock = CLOCK_MONOTONIC;
            ioctl(fd, EVIOCSCLOCKID, &clock);
            m_fd = fd; m_xMin = x.minimum; m_xMax = x.maximum; m_yMin = y.minimum; m_yMax = y.maximum;
            break;
        }
        close(fd);
    }
    if (m_fd < 0) { qInfo("no marker found"); return; }
    m_notifier = std::make_unique<QSocketNotifier>(m_fd, QSocketNotifier::Read);
    connect(m_notifier.get(), &QSocketNotifier::activated, this, &Pen::read);
}
Pen::~Pen() { m_notifier.reset(); if (m_fd >= 0) close(m_fd); }

void Pen::read() {
    input_event events[64];
    ssize_t n;
    while ((n = ::read(m_fd, events, sizeof events)) > 0) {
        for (size_t i = 0; i < n / sizeof *events; i++) {
            const input_event &e = events[i];
            if (e.type == EV_SYN && e.code == SYN_DROPPED) { m_dropped = true; continue; }
            if (e.type == EV_ABS && e.code == ABS_X) m_x = e.value;
            else if (e.type == EV_ABS && e.code == ABS_Y) m_y = e.value;
            else if (e.type == EV_KEY && e.code == BTN_TOUCH) m_touch = e.value;
            else if (e.type == EV_KEY && e.code == BTN_TOOL_RUBBER) { m_near = e.value; if (e.value) m_eraser = true; }
            else if (e.type == EV_KEY && e.code == BTN_TOOL_PEN) { m_near = e.value; if (e.value) m_eraser = false; }
            else if (e.type == EV_SYN && e.code == SYN_REPORT) {
                if (m_dropped) { m_dropped = false; if (!m_touch) { if (m_wasTouch) emit up(); m_wasTouch = false; } continue; }
                const QPointF at(double(m_x - m_xMin) / (m_xMax - m_xMin), double(m_y - m_yMin) / (m_yMax - m_yMin));
                if (m_near != m_wasNear) emit near(m_wasNear = m_near);
                if (m_touch) Trace::add("sample", e.input_event_sec * 1000000000LL + e.input_event_usec * 1000LL, Trace::now());
                if (m_touch && !m_wasTouch) emit down(at, m_eraser);
                else if (m_touch) emit moved(at);
                else if (m_wasTouch) emit up();
                m_wasTouch = m_touch;
            }
        }
    }
}
