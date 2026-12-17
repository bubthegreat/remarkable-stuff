#include "bookshelf.h"
#include "library.h"
#include "shapes.h"
#include "trace.h"
#include <QFile>
#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QSocketNotifier>
#include <csignal>
#include <cstdio>
#include <cstring>
#include <sys/eventfd.h>
#include <unistd.h>

static int stopEvent = -1;

// diagrams --to-library FOLDER [NAME...]: puts the diagrams that changed into the reader's library, without a screen
static int toLibrary(int argc, char *argv[]) {
    qputenv("QT_QPA_PLATFORM", "offscreen");                   // for the fonts
    QGuiApplication app(argc, argv);
    if (QFile f(":/assets/stencils.json"); f.open(QFile::ReadOnly)) Stencils::load(f.readAll());
    const auto r = Bookshelf::fill(Files::folder(), app.arguments().value(2), app.arguments().mid(3));
    printf("library: %d written, %d unchanged, %d left alone, %d failed\n", r.written, r.unchanged, r.leftAlone, int(r.failed.size()));
    return r.failed.isEmpty() ? 0 : 1;
}

int main(int argc, char *argv[]) {
    if (argc > 2 && !std::strcmp(argv[1], "--to-library")) return toLibrary(argc, argv);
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
