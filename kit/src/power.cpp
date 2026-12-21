#include "power.h"
#include "epaper.h"
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QGuiApplication>
#include <QSettings>
#include <QUrl>
#include <fcntl.h>
#include <linux/input.h>
#include <sys/ioctl.h>
#include <unistd.h>

namespace {
const char *readerSettings = "/home/root/.config/remarkable/xochitl.conf";
const char *defaultPicture = "/usr/share/remarkable/suspended.png";
const int defaultIdleDelay = 20 * 60 * 1000;                   // the reader's settings offer 5 minutes, 20 and an hour
const int checkEvery = 30 * 1000;

bool has(int fd, int type, int code, int max) {
    std::vector<unsigned long> bits(max / (8 * sizeof(long)) + 1);
    if (ioctl(fd, EVIOCGBIT(type, bits.size() * sizeof(long)), bits.data()) < 0) return false;
    return bits[code / (8 * sizeof(long))] >> (code % (8 * sizeof(long))) & 1;
}
bool drain(int fd) {                                           // true if anything happened since the last look
    input_event events[64];
    bool any = false;
    while (::read(fd, events, sizeof events) > 0) any = true;
    return any;
}
}

Power::Power(QObject *parent) : QObject(parent) {
    if (QGuiApplication::platformName() != "epaper") return;   // on a computer, never put it to sleep
    // The reader's own settings, so that the app sleeps as the owner chose there. Read, never written.
    const QSettings reader(readerSettings, QSettings::IniFormat);
    m_idleDelay = reader.value("IdleSuspendDelay", defaultIdleDelay).toInt();
    const QString picture = reader.value("SleepScreenPath", defaultPicture).toString();
    if (QFile::exists(picture)) m_picture = QUrl::fromLocalFile(picture).toString();

    for (const QString &name : QDir("/dev/input").entryList({"event*"}, QDir::System)) {
        const int fd = open(("/dev/input/" + name).toLocal8Bit().constData(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0) continue;
        if (has(fd, EV_KEY, KEY_POWER, KEY_MAX) || has(fd, EV_SW, SW_LID, SW_MAX)) {
            auto notifier = std::make_unique<QSocketNotifier>(fd, QSocketNotifier::Read);
            connect(notifier.get(), &QSocketNotifier::activated, this, &Power::readButtons);
            m_buttons.push_back({fd, std::move(notifier)});
        } else {
            // Marker and fingers are not watched as they move: that would cost the ink time. Every half minute is
            // enough to know whether they were used.
            m_others.push_back(fd);
        }
    }
    m_used.start();
    m_awake.start();
    m_idle.setInterval(checkEvery);
    connect(&m_idle, &QTimer::timeout, this, &Power::checkIdle);
    if (m_idleDelay > 0) m_idle.start();
    // systemctl returns once the tablet is awake again
    connect(&m_suspend, &QProcess::finished, this, [this] { awake(m_suspend.exitCode() == 0 ? "slept" : "could not sleep"); });
    // Should that answer not come, a press of the button still brings the app back: never stuck on the sleep picture
    m_stuck.setSingleShot(true);
    m_stuck.setInterval(3000);
    connect(&m_stuck, &QTimer::timeout, this, [this] { if (m_asleep) awake("woken by the button"); });
}

void Power::awake(const char *how) {
    if (!m_asleep) return;
    qInfo("power: awake (%s)", how);
    m_asleep = false; m_awake.restart(); m_used.restart(); m_stuck.stop();
    for (int fd : m_others) drain(fd);
    emit woke();
}

Power::~Power() {
    for (auto &d : m_buttons) { d.notifier.reset(); close(d.fd); }
    for (int fd : m_others) close(fd);
}

void Power::readButtons() {
    for (auto &d : m_buttons) {
        input_event events[16];
        ssize_t n;
        while ((n = ::read(d.fd, events, sizeof events)) > 0)
            for (size_t i = 0; i < n / sizeof *events; i++) {
                const input_event &e = events[i];
                if (e.type == EV_KEY && e.code == KEY_POWER && e.value == 1) { if (m_asleep) m_stuck.start(); else want("button"); }
                else if (e.type == EV_SW && e.code == SW_LID && e.value == 1) want("cover");
            }
    }
}

void Power::checkIdle() {
    bool used = false;
    for (int fd : m_others) used |= drain(fd);
    if (used) m_used.restart();
    if (m_idleDelay > 0 && m_used.elapsed() >= m_idleDelay) want("idle");
}

void Power::want(const char *why) {
    // The press that wakes the tablet arrives once it is awake; as in the reader, it must not put it back to sleep
    if (m_asleep || m_awake.elapsed() < 1000) return;
    m_asleep = true;
    qInfo("power: sleep (%s)", why);
    emit sleepWanted(why);
}

void Power::sleepNow() {
    Epaper::finish();                                          // the sleep picture is fully on the panel
    m_suspend.start("systemctl", {"start", "suspend.target"}); // as the reader does it
}
