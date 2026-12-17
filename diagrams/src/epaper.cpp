#include "epaper.h"
#include <QDebug>
#include <QGuiApplication>
#include <QMetaEnum>
#include <QQuickItem>
#include <dlfcn.h>

namespace Epaper {
namespace {
struct Library {
    void (*makeItem)(void *, QQuickItem *) = nullptr;
    void (*setItemMode)(void *, int) = nullptr;
    const QMetaObject *itemMeta = nullptr;
    void *(*instance)() = nullptr;
    void (*sync)(void *) = nullptr;
    Library() {
        if (QGuiApplication::platformName() != "epaper") return;
        void *l = dlopen("/usr/lib/plugins/scenegraph/libqsgepaper.so", RTLD_NOW);
        if (!l) { qWarning("no e-paper library: %s", dlerror()); return; }
        auto get = [&](auto &f, const char *name) { f = reinterpret_cast<std::remove_reference_t<decltype(f)>>(dlsym(l, name)); if (!f) qWarning("e-paper library: no %s", name); };
        get(makeItem, "_ZN16EPScreenModeItemC1EP10QQuickItem");
        get(setItemMode, "_ZN16EPScreenModeItem7setModeENS_4ModeE");
        get(itemMeta, "_ZN16EPScreenModeItem16staticMetaObjectE");
        get(instance, "_ZN13EPFramebuffer8instanceEv");
        get(sync, "_ZN19EPFramebufferSwtcon4syncEv");
    }
    bool items() const { return makeItem && setItemMode && itemMeta; }
};
const Library &library() { static const Library l; return l; }
}

bool available() { return library().items(); }

QQuickItem *modeItem(QQuickItem *parent) {
    if (!available()) return nullptr;
    void *memory = ::operator new(1024);                       // its size is not published; it is a QQuickItem and a number
    library().makeItem(memory, parent);
    auto item = static_cast<QQuickItem *>(memory);
    item->setParentItem(parent);
    return item;
}
void setMode(QQuickItem *item, const char *mode) {
    if (!item || !available()) return;
    const QMetaEnum modes = library().itemMeta->enumerator(library().itemMeta->indexOfEnumerator("Mode"));
    bool ok = false;
    const int value = modes.keyToValue(mode, &ok);
    if (!ok) { qWarning("e-paper library: no mode %s", mode); for (int i = 0; i < modes.keyCount(); i++) qInfo("  mode %s = %d", modes.key(i), modes.value(i)); return; }
    library().setItemMode(item, value);
}
void finish() { if (library().instance && library().sync) if (void *f = library().instance()) library().sync(f); }
}
