#include "shapes.h"
#include "trace.h"
#include <QFile>
#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QSocketNotifier>
#include <csignal>
#include <sys/eventfd.h>
#include <unistd.h>

static int stopEvent = -1;

int main(int argc, char *argv[]) {
    // Qt waits 5 ms before every frame in case more comes. Ink cannot spare them.
    if (!qEnvironmentVariableIsSet("QT_QPA_UPDATE_IDLE_TIME")) qputenv("QT_QPA_UPDATE_IDLE_TIME", "0");
    QGuiApplication app(argc, argv);
    app.setOrganizationName("remarkable-diagrams");
    app.setApplicationName("diagrams");
    if (QFile f(":/assets/stencils.json"); f.open(QFile::ReadOnly)) Stencils::load(f.readAll());

    // When the system stops the app, leave in order: that saves the diagram
    stopEvent = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
    QSocketNotifier stop(stopEvent, QSocketNotifier::Read);
    QObject::connect(&stop, &QSocketNotifier::activated, &app, &QCoreApplication::quit);
    for (int s : {SIGTERM, SIGINT, SIGHUP}) std::signal(s, [](int) { const uint64_t one = 1; if (write(stopEvent, &one, sizeof one) < 0) _exit(1); });

    QQmlApplicationEngine engine;
    QObject::connect(&engine, &QQmlApplicationEngine::objectCreationFailed, &app, [] { QCoreApplication::exit(1); }, Qt::QueuedConnection);
    engine.setInitialProperties({{"startWith", app.arguments().value(1)}});          // a file to open right away
    engine.loadFromModule("Diagrams", "Main");
    if (Trace::on() && qEnvironmentVariableIsSet("DIAGRAMS_REPLAY")) Trace::replayMarker();
    if (Trace::on() && qEnvironmentVariableIsSet("DIAGRAMS_PANEL")) Trace::watchPanel();
    return app.exec();
}
