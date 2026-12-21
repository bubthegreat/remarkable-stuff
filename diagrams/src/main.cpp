#include "app.h"
#include "bookshelf.h"
#include "library.h"
#include "shapes.h"
#include "trace.h"
#include <QFile>
#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QtQml/qqmlextensionplugin.h>
#include <cstdio>
#include <cstring>

Q_IMPORT_QML_PLUGIN(KitPlugin)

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
    Kit::beforeApp();
    QGuiApplication app(argc, argv);
    app.setOrganizationName("remarkable-diagrams");
    app.setApplicationName("diagrams");
    Kit::setUp(app);                                           // no blinking cursor; on a stop from the system, leave in order
    if (QFile f(":/assets/stencils.json"); f.open(QFile::ReadOnly)) Stencils::load(f.readAll());

    QQmlApplicationEngine engine;
    QObject::connect(&engine, &QQmlApplicationEngine::objectCreationFailed, &app, [] { QCoreApplication::exit(1); }, Qt::QueuedConnection);
    engine.setInitialProperties({{"startWith", app.arguments().value(1)}});          // a file to open right away
    engine.loadFromModule("Diagrams", "Main");
    if (Trace::on() && qEnvironmentVariableIsSet("DIAGRAMS_REPLAY")) Trace::replayMarker();
    if (Trace::on() && qEnvironmentVariableIsSet("DIAGRAMS_PANEL")) Trace::watchPanel();
    return app.exec();
}
