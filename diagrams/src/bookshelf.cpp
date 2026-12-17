#include "bookshelf.h"
#include "document.h"
#include "picture.h"
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QUuid>

static bool write(const QString &path, const QByteArray &data) {       // all of it or nothing
    QSaveFile f(path);
    return f.open(QFile::WriteOnly) && f.write(data) == data.size() && f.commit();
}
static bool write(const QString &path, const QJsonObject &o) { return write(path, QJsonDocument(o).toJson()); }
static QJsonObject read(const QString &path) {
    QFile f(path);
    return f.open(QFile::ReadOnly) ? QJsonDocument::fromJson(f.readAll()).object() : QJsonObject();
}
static QString newId() { return QUuid::createUuid().toString(QUuid::WithoutBraces); }
static QString now() { return QString::number(QDateTime::currentMSecsSinceEpoch()); }

// {"folder": id, "diagrams": {"Name.drawio": {"id", "name", "sha"}}}. "sha" is missing until the PDF is complete.
struct Record {
    QString path; QJsonObject all;
    explicit Record(const QString &folder) : path(folder + "/.library.json"), all(read(path)) {}
    QJsonObject diagrams() const { return all["diagrams"].toObject(); }
    bool set(const QJsonObject &diagrams) { all["diagrams"] = diagrams; return write(path, all); }
    bool put(const QString &file, const QJsonObject &entry) { auto d = diagrams(); d[file] = entry; return set(d); }
};

struct Library {
    QString folder;
    QString path(const QString &id, const char *suffix) const { return folder + '/' + id + suffix; }
    QJsonObject metadata(const QString &id) const { return read(path(id, ".metadata")); }
    bool gone(QString id) const {                              // or in the trash, or in a folder that is
        for (int deep = 0; deep < 50 && !id.isEmpty(); deep++) {
            const auto m = metadata(id);
            if (id == "trash" || m.isEmpty() || m["deleted"].toBool()) return true;
            id = m["parent"].toString();
        }
        return false;
    }
    // What the reader itself writes when it first opens a PDF. Without it, a new document shows "Page 1 of 0" and no
    // cover until it is opened once.
    bool content(const QString &id, int pages, qsizetype bytes) const {
        QJsonArray ids, map;
        for (int i = 0; i < pages; i++) { ids.append(newId()); map.append(i); }
        return write(path(id, ".content"), QJsonObject{{"coverPageNumber", -1}, {"documentMetadata", QJsonObject()}, {"extraMetadata", QJsonObject()},
            {"fileType", "pdf"}, {"fontName", ""}, {"formatVersion", 1}, {"lineHeight", -1}, {"orientation", "portrait"}, {"originalPageCount", pages},
            {"pageCount", pages}, {"pages", ids}, {"redirectionPageMap", map}, {"sizeInBytes", QString::number(bytes)}, {"tags", QJsonArray()},
            {"textAlignment", "justify"}, {"textScale", 1}, {"zoomMode", "bestFit"}});
    }
    // The reader keeps the covers it has drawn, and draws one only where there is none. So the old ones go, out of the
    // library and into the diagrams' folder, ".old-covers", where only the last of each is kept.
    void oldCovers(const QString &id, const QString &keep) const {
        const QDir from(path(id, ".thumbnails")), to(keep + "/.old-covers/" + id);
        const auto covers = from.entryList({"*.png"}, QDir::Files);
        if (covers.isEmpty() || !QDir().mkpath(to.path())) return;
        for (auto &f : covers) { QFile::remove(to.filePath(f)); QFile::rename(from.filePath(f), to.filePath(f)); }
    }
    bool add(const QString &id, const char *type, const QString &name, const QString &parent) const {
        return write(path(id, ".metadata"), QJsonObject{{"createdTime", now()}, {"deleted", false}, {"lastModified", now()}, {"lastOpened", "0"}, {"lastOpenedPage", 0},
            {"metadatamodified", false}, {"modified", false}, {"new", false}, {"parent", parent}, {"pinned", false}, {"source", ""}, {"synced", false},
            {"type", type}, {"version", 0}, {"visibleName", name}});
    }
    // The folder "Diagrams": the one used before, wherever it is now, or one of that name, or a new one
    QString diagramsFolder(const QString &before) const {
        if (!before.isEmpty() && !gone(before)) return before;
        for (auto &f : QDir(folder).entryInfoList({"*.metadata"}, QDir::Files)) {
            const auto m = read(f.filePath());
            if (m["type"] == "CollectionType" && m["visibleName"] == "Diagrams" && m["parent"] == "" && !m["deleted"].toBool()) return f.completeBaseName();
        }
        const QString id = newId();
        return write(path(id, ".content"), QJsonObject{{"tags", QJsonArray()}}) && add(id, "CollectionType", "Diagrams", "") ? id : QString();
    }
};

Bookshelf::Result Bookshelf::fill(const QString &diagrams, const QString &library, const QStringList &only) {
    Result result;
    const Library lib{library};
    Record record(diagrams);
    if (!QDir(library).exists()) { result.failed << library; return result; }

    auto known = record.diagrams();
    for (auto &file : known.keys()) if (!QFile::exists(diagrams + '/' + file)) known.remove(file);
    if (known != record.diagrams()) record.set(known);

    for (auto &file : QDir(diagrams).entryInfoList({"*.drawio", "*.xml", "*.dio"}, QDir::Files, QDir::Name)) {
        const QString name = file.completeBaseName();
        if (!only.isEmpty() && !only.contains(name)) continue;
        QFile f(file.filePath());
        if (!f.open(QFile::ReadOnly)) { result.failed << name; continue; }
        const QByteArray data = f.readAll();
        const QString sha = QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex();
        const auto before = known.value(file.fileName()).toObject();   // const: [] on one that is not adds what it does not find
        if (before["sha"] == sha && before["name"] == name) { result.unchanged++; continue; }
        const bool first = !before.contains("sha");
        QString id = before["id"].toString();
        if (!first && (id.isEmpty() || lib.gone(id))) { result.leftAlone++; continue; }

        Document doc; QString error;
        const QByteArray pdf = doc.load(data, &error) ? pdfOf(doc, data, name) : QByteArray();
        if (pdf.isEmpty()) { result.failed << name; continue; }
        bool ok;
        if (first) {
            const QString folder = lib.diagramsFolder(record.all.value("folder").toString());
            if (folder.isEmpty()) { result.failed << name; continue; }
            record.all["folder"] = folder;
            if (id.isEmpty()) id = newId();
            // Noted before it exists, so that a stop halfway does not leave a second one behind. The metadata comes
            // last: without it, the reader does not see the rest.
            ok = record.put(file.fileName(), {{"id", id}, {"name", name}}) && write(lib.path(id, ".pdf"), pdf) && lib.content(id, doc.pages(), pdf.size())
                && lib.add(id, "DocumentType", name, folder);
        } else {
            auto m = lib.metadata(id);
            if (m["visibleName"] == before["name"]) m["visibleName"] = name;
            m["lastModified"] = now();
            ok = write(lib.path(id, ".pdf"), pdf) && write(lib.path(id, ".metadata"), m);
            if (ok) lib.oldCovers(id, diagrams);
        }
        if (ok && record.put(file.fileName(), {{"id", id}, {"name", name}, {"sha", sha}})) result.written++; else result.failed << name;
    }
    return result;
}

void Bookshelf::renamed(const QString &from, const QString &to) {
    Record r(QFileInfo(from).path());
    auto d = r.diagrams();
    const auto entry = d.take(QFileInfo(from).fileName());
    if (entry.isUndefined()) return;
    d[QFileInfo(to).fileName()] = entry;
    r.set(d);
}
void Bookshelf::forget(const QString &path) {
    Record r(QFileInfo(path).path());
    auto d = r.diagrams();
    if (!d.take(QFileInfo(path).fileName()).isUndefined()) r.set(d);
}
