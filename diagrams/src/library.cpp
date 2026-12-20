#include "library.h"
#include "bookshelf.h"
#include "document.h"
#include "epaper.h"
#include "shapes.h"
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSettings>

const QList<ShapeLibrary::Shape> &ShapeLibrary::all() {
    static const QList<Shape> shapes = [] {
        QList<Shape> out;
        QFile f(":/assets/shapes.json");
        if (f.open(QFile::ReadOnly)) for (auto v : QJsonDocument::fromJson(f.readAll()).array()) {
            auto o = v.toObject();
            out.append({o["group"].toString(), o["name"].toString(), o["style"].toString(), o["label"].toString(), o["tags"].toString(), o["w"].toDouble(100), o["h"].toDouble(100)});
        }
        return out;
    }();
    return shapes;
}
static QList<ShapeLibrary *> &libraries() { static QList<ShapeLibrary *> l; return l; }
ShapeLibrary::ShapeLibrary(QObject *parent) : QAbstractListModel(parent) { libraries().append(this); refresh(); }
ShapeLibrary::~ShapeLibrary() { libraries().removeOne(this); }

// The shapes for the side bar: the pinned ones, then those used last, then some to begin with
static QStringList quickShapes(int most) {
    QSettings s;
    QStringList out = s.value("pinnedShapes").toStringList();
    for (auto &r : s.value("recentShapes").toStringList()) if (!out.contains(r)) out << r;
    static const QStringList first = [] {
        QStringList l;
        for (const char *name : {"Rounded rectangle", "Cylinder", "VPC", "Lambda", "EC2", "Simple Storage Service (S3)", "DynamoDB", "Simple Queue Service", "API Gateway", "Person", "Cloud", "Text"})
            for (auto &s : ShapeLibrary::all()) if (s.name == QLatin1String(name) && (s.group == "General" || s.group == "AWS Groups" || s.style.contains("resourceIcon"))) { l << s.style; break; }
        return l;
    }();
    for (auto &f : first) if (!out.contains(f)) out << f;
    for (auto &h : s.value("hiddenShapes").toStringList()) out.removeAll(h);
    return out.mid(0, most);
}
QStringList ShapeLibrary::groups() const {
    QStringList g{"Recent"}, aws;
    // what architecture diagrams use most comes first
    static const QStringList first{"AWS Groups", "AWS Compute", "AWS Containers", "AWS Databases", "AWS Storage", "AWS Network & Content Delivery", "AWS Application Integration", "AWS Security & Identity", "AWS Management Tools", "AWS General Resources"};
    for (auto &s : all()) { if (s.group.startsWith("AWS")) { if (!aws.contains(s.group)) aws << s.group; } else if (!g.contains(s.group)) g << s.group; }
    for (auto &f : first) if (aws.removeOne(f)) g << f;
    aws.sort();
    return g + aws;
}
void ShapeLibrary::setGroup(const QString &g) { m_group = g; m_search.clear(); refresh(); }
void ShapeLibrary::setSearch(const QString &s) { if (s != m_search) { m_search = s; refresh(); } }
void ShapeLibrary::refresh() {
    beginResetModel();
    m_shown.clear();
    const auto &shapes = all();
    const QStringList words = m_search.toLower().split(' ', Qt::SkipEmptyParts);
    if (!words.isEmpty()) {
        QList<std::pair<int, int>> hits;                       // rank, index
        for (int i = 0; i < shapes.size(); i++) {
            const QString name = shapes[i].name.toLower(), text = name + ' ' + shapes[i].tags.toLower() + ' ' + shapes[i].group.toLower();
            if (!std::all_of(words.begin(), words.end(), [&](const QString &w) { return text.contains(w); })) continue;
            const int rank = name == words.join(' ') ? 0 : name.startsWith(words[0]) ? 1 : name.contains(words[0]) ? 2 : 3;
            hits.append({rank * 2 + (shapes[i].style.contains("resourceIcon") ? 0 : 1), i});
        }
        std::stable_sort(hits.begin(), hits.end(), [](auto &a, auto &b) { return a.first < b.first; });
        for (auto &h : hits) if (m_shown.size() < 120) m_shown.append(h.second);
    } else if (m_group == "Quick") {
        for (auto &style : quickShapes(12)) for (int i = 0; i < shapes.size(); i++) if (shapes[i].style == style) { m_shown.append(i); break; }
    } else if (m_group == "Recent") {
        for (auto &style : QSettings().value("recentShapes").toStringList()) for (int i = 0; i < shapes.size(); i++) if (shapes[i].style == style) { m_shown.append(i); break; }
    } else for (int i = 0; i < shapes.size(); i++) if (shapes[i].group == m_group) m_shown.append(i);
    endResetModel();
    emit changed();
}
void ShapeLibrary::used(const QString &style) {
    QSettings s;
    QStringList r = s.value("recentShapes").toStringList();
    r.removeAll(style); r.prepend(style);
    s.setValue("recentShapes", r.mid(0, 24));
    QStringList hidden = s.value("hiddenShapes").toStringList();
    if (hidden.removeAll(style)) s.setValue("hiddenShapes", hidden);
    for (auto l : libraries()) if ((l->m_group == "Recent" || l->m_group == "Quick") && l->m_search.isEmpty()) l->refresh();
}
void ShapeLibrary::togglePin(const QString &style) {
    QSettings s;
    QStringList p = s.value("pinnedShapes").toStringList();
    if (!p.removeOne(style)) p.append(style);
    s.setValue("pinnedShapes", p);
    for (auto l : libraries()) if (l->m_group == "Quick") l->refresh();
}
void ShapeLibrary::remove(const QString &style) {
    QSettings s;
    for (const char *key : {"pinnedShapes", "recentShapes"}) { QStringList l = s.value(key).toStringList(); l.removeAll(style); s.setValue(key, l); }
    QStringList hidden = s.value("hiddenShapes").toStringList();   // also one of those there to begin with
    if (!hidden.contains(style)) s.setValue("hiddenShapes", hidden << style);
    for (auto l : libraries()) if ((l->m_group == "Quick" || l->m_group == "Recent") && l->m_search.isEmpty()) l->refresh();
}
bool Preferences::right() const { return QSettings().value("barOnTheRight").toBool(); }
void Preferences::setRight(bool r) { if (r != right()) { QSettings().setValue("barOnTheRight", r); emit changed(); } }
QVariant ShapeLibrary::data(const QModelIndex &i, int role) const {
    if (i.row() < 0 || i.row() >= m_shown.size()) return {};
    const Shape &s = all()[m_shown[i.row()]];
    switch (role - Qt::UserRole) { case 0: return s.name; case 1: return s.style; case 2: return s.w; case 3: return s.h; case 4: return s.label; case 5: return QSettings().value("pinnedShapes").toStringList().contains(s.style); }
    return {};
}
QHash<int, QByteArray> ShapeLibrary::roleNames() const {
    return {{Qt::UserRole, "name"}, {Qt::UserRole + 1, "shapeStyle"}, {Qt::UserRole + 2, "shapeWidth"}, {Qt::UserRole + 3, "shapeHeight"}, {Qt::UserRole + 4, "label"}, {Qt::UserRole + 5, "pinned"}};
}

void ShapeIcon::paint(QPainter *p) {
    if (m_style.isEmpty() || m_w <= 0 || m_h <= 0) return;
    p->setRenderHint(QPainter::Antialiasing);
    const double k = std::min((width() - 6) / m_w, (height() - 6) / m_h);
    p->translate((width() - m_w * k) / 2, (height() - m_h * k) / 2);
    p->scale(k, k);
    const QString thick = Style::with(m_style, "strokeWidth", numberText(std::max(1.0, 2 / k)));
    auto style = Style::of(thick, false);
    paintShape(*p, *style, {0, 0, m_w, m_h});
    if (m_style.startsWith("text;")) {                         // its frame cannot be seen
        p->scale(1 / k, 1 / k); p->translate(-(width() - m_w * k) / 2, -(height() - m_h * k) / 2);
        QFont f; f.setPixelSize(int(height() * .62)); p->setFont(f); p->drawText(QRectF(0, 0, width(), height()), Qt::AlignCenter, "T");
    }
}

void RefreshMode::setMode(const QString &m) {
    m_mode = m;
    if (!isComponentComplete()) return;
    if (!m_item && (m_item = Epaper::modeItem(this))) m_item->setSize(size());
    Epaper::setMode(m_item, m.toLatin1().constData());
}
void RefreshMode::geometryChange(const QRectF &now, const QRectF &before) {
    QQuickItem::geometryChange(now, before);
    if (m_item) m_item->setSize(now.size());
}

void Sign::paint(QPainter *p) {
    p->setRenderHint(QPainter::Antialiasing);
    const double k = std::min(width(), height()) / 40;
    p->translate(width() / 2, height() / 2); p->scale(k, k);
    p->setPen(QPen(m_color, 3.4, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    if (m_name == "redo") p->scale(-1, 1);
    if (m_name == "undo" || m_name == "redo") {               // an arrow that bends back
        QPainterPath a;
        a.moveTo(-6, -15); a.lineTo(-15, -6); a.lineTo(-6, 3);
        a.moveTo(-15, -6); a.lineTo(5, -6); a.cubicTo(18, -6, 18, 13, 5, 13); a.lineTo(-5, 13);
        p->drawPath(a);
    } else if (m_name == "forward" || m_name == "front" || m_name == "backward" || m_name == "back") {
        if (m_name.startsWith('b')) p->scale(1, -1);          // an arrow up, or down; with a bar: all the way
        p->drawLine(0, 15, 0, -9); p->drawLine(-9, 0, 0, -9); p->drawLine(9, 0, 0, -9);
        if (m_name == "front" || m_name == "back") p->drawLine(-13, -16, 13, -16);
    } else if (m_name == "pen") {
        p->drawPolygon(QPolygonF({{-13, 15}, {-10, 5}, {8, -13}, {14, -7}, {-4, 11}})); p->drawLine(3, -8, 9, -2);
    } else if (m_name == "sketch") {                           // a rough box and a neat one
        QPainterPath rough(QPointF(-15, -13)); rough.cubicTo(-6, -16, 0, -11, 6, -14); rough.cubicTo(8, -8, 4, -4, 6, 2); p->drawPath(rough);
        QPainterPath rest(QPointF(-15, -13)); rest.cubicTo(-13, -6, -17, 0, -14, 6); rest.cubicTo(-10, 4, -9, 7, -6, 6); p->drawPath(rest);
        p->setBrush(QColor(128, 128, 128, 70)); p->drawRect(QRectF(-5, -2, 20, 16));
    } else if (m_name == "select") {
        QPen dashes = p->pen(); dashes.setDashPattern({2, 2}); dashes.setWidthF(2.8); p->setPen(dashes); p->drawRect(QRectF(-15, -15, 24, 24));
        p->setPen(QPen(m_color, 2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin)); p->setBrush(m_color); p->drawPolygon(QPolygonF({{0, -1}, {16, 6}, {9, 9}, {6, 16}}));
    } else if (m_name == "connect") {
        p->drawRect(QRectF(-16, -15, 12, 10)); p->drawRect(QRectF(4, 6, 12, 10));
        p->drawPolyline(QPolygonF({{-10, -5}, {-10, 11}, {1, 11}})); p->setBrush(m_color); p->drawPolygon(QPolygonF({{3, 11}, {-3, 7.5}, {-3, 14.5}}));
    } else if (m_name == "erase") {
        p->drawPolygon(QPolygonF({{-15, 5}, {3, -13}, {13, -3}, {-3, 13}, {-8, 13}})); p->drawLine(-7, -3, 4, 7); p->drawLine(2, 14, 15, 14);
    } else if (m_name == "more") { p->drawLine(0, -13, 0, 13); p->drawLine(-13, 0, 13, 0); }
    else if (m_name == "flip") {                               // the bar goes to the other side
        p->drawLine(-14, 0, 14, 0); p->drawLine(-14, 0, -8, -6); p->drawLine(-14, 0, -8, 6); p->drawLine(14, 0, 8, -6); p->drawLine(14, 0, 8, 6);
    } else if (m_name == "grid") { for (int i : {-12, 0, 12}) { p->drawLine(i, -16, i, 16); p->drawLine(-16, i, 16, i); } }
    else if (m_name == "fit") {
        for (int x : {-1, 1}) for (int y : {-1, 1}) p->drawPolyline(QPolygonF({{x * 15., y * 7.}, {x * 15., y * 15.}, {x * 7., y * 15.}}));
        p->drawRect(QRectF(-7, -6, 14, 12));
    } else if (m_name == "solid" || m_name == "seethrough") {  // a shape that covers a line, or does not
        p->drawLine(-17, 12, 17, -12);
        QColor inside = m_name == "solid" ? QColor(Qt::white) : QColor(Qt::transparent);
        p->setBrush(inside); p->drawRoundedRect(QRectF(-11, -11, 22, 22), 3, 3);
    }
}

// ---- Files

QString Files::folder() {
    const QString set = qEnvironmentVariable("DIAGRAMS_DIR");
    const QString path = set.isEmpty() ? QDir::homePath() + "/diagrams" : set;
    QDir().mkpath(path);
    return path;
}
QVariantList Files::list() const {
    QVariantList out;
    for (auto &f : QDir(folder()).entryInfoList({"*.drawio", "*.xml", "*.dio"}, QDir::Files, QDir::Time))
        out.append(QVariantMap{{"name", f.completeBaseName()}, {"path", f.filePath()}, {"changed", f.lastModified().toString("d MMM yyyy, HH:mm")}});
    return out;
}
static QString freeName(const QString &base, const QString &suffix) {
    QString path = Files::folder() + '/' + base + '.' + suffix;
    for (int i = 2; QFile::exists(path); i++) path = QString("%1/%2 %3.%4").arg(Files::folder(), base).arg(i).arg(suffix);
    return path;
}
QString Files::create(const QString &from) {
    QByteArray start = Document::blank().save();
    if (QFile t(":/assets/templates/" + from + ".drawio"); !from.isEmpty() && t.open(QFile::ReadOnly)) start = t.readAll();
    const QString path = freeName("Diagram " + QDate::currentDate().toString("yyyy-MM-dd"), "drawio");
    QFile f(path);
    if (!f.open(QFile::WriteOnly) || f.write(start) < 0) return {};
    f.close();
    emit changed();
    return path;
}
QString Files::rename(const QString &path, const QString &name) {
    QString clean = name.trimmed();
    clean.replace('/', '-').remove(QChar(0));
    while (clean.startsWith('.')) clean.remove(0, 1);
    if (clean.isEmpty()) return {};
    QFileInfo f(path);
    if (clean == f.completeBaseName()) return path;
    const QString to = freeName(clean, f.suffix());
    if (!QFile::rename(path, to)) return {};
    Bookshelf::renamed(path, to);
    emit changed();
    return to;
}
QString Files::copy(const QString &path) {
    QFileInfo f(path);
    const QString to = freeName(f.completeBaseName() + " copy", f.suffix());
    if (!QFile::copy(path, to)) return {};
    emit changed();
    return to;
}
void Files::trash(const QString &path) {
    QDir().mkpath(folder() + "/.trash");
    if (QFile::rename(path, folder() + "/.trash/" + QDateTime::currentDateTime().toString("yyyyMMdd-HHmmss ") + QFileInfo(path).fileName()))
        Bookshelf::forget(path);                               // its PDF stays in the library
    emit changed();
}
