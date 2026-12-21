#include "app.h"
#include <QGuiApplication>
#include <QSocketNotifier>
#include <QStyleHints>
#include <csignal>
#include <sys/eventfd.h>
#include <unistd.h>

namespace Kit {
namespace { int stopEvent = -1; }

void beforeApp() {
    // Qt waits 5 ms before every frame in case more comes. Ink cannot spare them.
    if (!qEnvironmentVariableIsSet("QT_QPA_UPDATE_IDLE_TIME")) qputenv("QT_QPA_UPDATE_IDLE_TIME", "0");
}

void setUp(QGuiApplication &app) {
    // A blinking cursor is a refresh every half second, and in the panel's normal mode each one waits for the one
    // before it: the letters typed queue up behind them.
    QGuiApplication::styleHints()->setCursorFlashTime(0);

    // When the system stops the app, leave in order, so that the app can save on its way out
    stopEvent = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
    auto stop = new QSocketNotifier(stopEvent, QSocketNotifier::Read, &app);
    QObject::connect(stop, &QSocketNotifier::activated, &app, &QCoreApplication::quit);
    for (int s : {SIGTERM, SIGINT, SIGHUP}) std::signal(s, [](int) { const uint64_t one = 1; if (write(stopEvent, &one, sizeof one) < 0) _exit(1); });
}
}
