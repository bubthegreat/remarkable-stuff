#include "canvas.h"
#include "epaper.h"
#include "library.h"
#include "picture.h"
#include "shapes.h"
#include "sketch.h"
#include "trace.h"
#include <QDateTime>
#include <array>
#include <QJsonObject>
#include <QJsonDocument>
#include <QJsonArray>
#include <QDir>
#include <QFileInfo>
#include <QGuiApplication>
#include <QMouseEvent>
#include <QQuickWindow>
#include <QSaveFile>
#include <QSettings>
#include <cmath>

static const char *plainConnector = "edgeStyle=orthogonalEdgeStyle;rounded=1;orthogonalLoop=1;jettySize=auto;html=1;endArrow=block;endFill=1;";

// What the marker drew as a sketch, and what it became: ".sketches.jsonl" in the diagrams' folder. Real drawings, to
// test the recognising of shapes with (see tests/). The newest 2 MB.
void Canvas::noteSketch(const QList<QPolygonF> &drawn, const QString &became) {
    const QString path = Files::folder() + "/.sketches.jsonl";
    if (QFileInfo(path).size() > 2'000'000) { QFile::remove(path + ".old"); QFile::rename(path, path + ".old"); }
    QJsonArray strokes;
    for (auto &line : drawn) { QJsonArray xy; for (auto &p : line) { xy.append(std::round(p.x() * 10) / 10); xy.append(std::round(p.y() * 10) / 10); } strokes.append(xy); }
    QFile f(path);
    if (f.open(QFile::Append)) f.write(QJsonDocument(QJsonObject{{"time", QDateTime::currentDateTime().toString(Qt::ISODate)}, {"tool", m_tool}, {"became", became}, {"strokes", strokes}}).toJson(QJsonDocument::Compact) + '\n');
}

QString Canvas::selectMode() const { return QSettings().value("selectMode", "box").toString(); }
void Canvas::setSelectMode(const QString &m) { if (m != selectMode()) { QSettings().setValue("selectMode", m); emit toolChanged(); } }
QString Canvas::connector() const { return QSettings().value("connector", QString(plainConnector)).toString(); }
void Canvas::setConnector(const QString &style) { if (style != connector()) { QSettings().setValue("connector", style); emit toolChanged(); } }

Canvas::Canvas(QQuickItem *parent) : QQuickPaintedItem(parent) {
    setAcceptedMouseButtons(Qt::LeftButton | Qt::RightButton | Qt::MiddleButton);
    setAcceptTouchEvents(true);
    setOpaquePainting(true);
    m_saveTimer.setSingleShot(true);
    m_saveTimer.setInterval(1500);
    connect(&m_saveTimer, &QTimer::timeout, this, [this] {     // never while the marker is in use
        if (m_act != Act::None || m_penNear || (m_penClock.isValid() && m_penClock.elapsed() < 1400)) m_saveTimer.start(1500);
        else save();
    });
    m_sketchTimer.setSingleShot(true); m_sketchTimer.setInterval(700);
    connect(&m_sketchTimer, &QTimer::timeout, this, &Canvas::finishSketch);
    m_holdTimer.setSingleShot(true); m_holdTimer.setInterval(650);
    connect(&m_holdTimer, &QTimer::timeout, this, [this] {     // the marker rests at the end of a drawing: make it a shape
        if (m_act != Act::Ink || m_tool != "write" || !m_closeUp.isEmpty() || !makeShape({m_line})) return;
        m_act = Act::None;
        m_line.clear();
    });
    m_inkTimer.setSingleShot(true);
    connect(&m_inkTimer, &QTimer::timeout, this, [this] { if (m_act == Act::Ink) m_inkTimer.start(500); else { storeInk(); emit changed(); } });
    connect(qGuiApp, &QGuiApplication::aboutToQuit, this, &Canvas::save);
    m_pen = std::make_unique<Pen>();
    if (Trace::on()) connect(this, &QQuickItem::windowChanged, this, [](QQuickWindow *w) {
        if (!w) return;
        connect(w, &QQuickWindow::beforeRendering, w, [] { Trace::add("render", Trace::now()); }, Qt::DirectConnection);
        connect(w, &QQuickWindow::frameSwapped, w, [] {
            Trace::add("frame", Trace::now());
            static const bool finish = qEnvironmentVariableIsSet("DIAGRAMS_FINISH");
            if (finish) { Epaper::finish(); Trace::add("settled", Trace::now()); }
        }, Qt::DirectConnection);
    });
    auto scene = [this](QPointF share) { return window() ? QPointF(share.x() * window()->width(), share.y() * window()->height()) : QPointF(); };
    connect(m_pen.get(), &Pen::near, this, [this](bool near) {
        m_penNear = near; m_penClock.restart();
        if (near && !m_byPen && m_act != Act::None) fingerUp(true);       // the hand came down first
        // Changing the mode repaints the whole canvas, which takes 100 ms. Done now, while the marker is still on its
        // way down, the first stroke does not have to wait for it. (A quick patch around the tip only was slower.)
        if (near && (m_tool == "write" || m_tool == "sketch") && m_selection.isEmpty() && m_liveZoom == 1 && m_livePan.isNull()) refresh("Pen");
    });
    connect(m_pen.get(), &Pen::down, this, [this, scene](QPointF s, bool eraser) {
        const QPointF at = scene(s);
        m_penOnControls = !overCanvas(at);
        if (m_penOnControls) sendMouse(QEvent::MouseButtonPress, at); else penDown(mapFromScene(at), eraser);
    });
    connect(m_pen.get(), &Pen::moved, this, [this, scene](QPointF s) {
        if (m_penOnControls) sendMouse(QEvent::MouseMove, scene(s)); else penMoved(mapFromScene(scene(s)));
    });
    connect(m_pen.get(), &Pen::up, this, [this] {
        m_penClock.restart();
        if (m_penOnControls) sendMouse(QEvent::MouseButtonRelease, m_last); else penUp();
    });
}
Canvas::~Canvas() { save(); }

// The marker also works the buttons: Qt does not know about it, so it is passed on as a mouse.
bool Canvas::overCanvas(QPointF scene) const {
    QQuickItem *item = window() ? window()->contentItem() : nullptr;
    QPointF p = scene;
    while (item) {
        if (item == this) return true;
        QQuickItem *child = item->childAt(p.x(), p.y());
        if (!child) return false;
        p = item->mapToItem(child, p);
        item = child;
    }
    return false;
}
void Canvas::sendMouse(QEvent::Type type, QPointF at) {
    m_last = at;
    QMouseEvent e(type, at, at, type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton, type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton, Qt::NoModifier);
    if (window()) QCoreApplication::sendEvent(window(), &e);
}

// ---- Files

QString Canvas::title() const { return QFileInfo(m_path).completeBaseName(); }

bool Canvas::open(const QString &path) {
    save();
    QFile f(path);
    if (!f.open(QFile::ReadOnly)) { emit notice("Cannot open the file: " + f.errorString()); return false; }
    Document doc; QString error;
    if (!doc.load(f.readAll(), &error)) { emit notice(error); return false; }
    m_doc = doc; m_path = path; m_fileTime = QFileInfo(path).lastModified();
    m_unsaved = m_backedUp = false;
    m_closeUp.clear(); forgetInk(); m_connectFrom.clear(); m_sketch.clear(); m_act = Act::None; m_tool = "write";
    select({});
    emit fileChanged(); emit toolChanged(); emit changed();
    fit(1);
    return true;
}

bool Canvas::save() {
    storeInk();
    m_saveTimer.stop();
    if (!m_unsaved || m_path.isEmpty()) return true;
    const QFileInfo now(m_path);
    if (now.exists() && now.lastModified() != m_fileTime) {     // someone else wrote it: keep both
        const QString other = now.path() + '/' + now.completeBaseName() + QDateTime::currentDateTime().toString(" (yyyy-MM-dd HH.mm.ss).") + now.suffix();
        m_path = other;
        emit fileChanged();
        emit notice("The file was changed elsewhere. Your version is now \"" + title() + "\"");
    } else if (now.exists() && !m_backedUp) {                   // how it was before this session
        const QString folder = now.path() + "/.backup", copy = folder + '/' + now.fileName();
        QDir().mkpath(folder);
        QFile::remove(copy);
        QFile::copy(m_path, copy);
    }
    m_backedUp = true;
    QSaveFile f(m_path);
    const QByteArray data = m_doc.save();
    if (!f.open(QFile::WriteOnly) || f.write(data) != data.size() || !f.commit()) {
        emit notice("Could not save: " + f.errorString());
        m_saveTimer.start(10000);
        return false;
    }
    m_fileTime = QFileInfo(m_path).lastModified();
    m_unsaved = false;
    return true;
}
void Canvas::close() { save(); leaveCloseUp(); }
void Canvas::movedTo(const QString &path) { m_path = path; m_fileTime = QFileInfo(path).lastModified(); emit fileChanged(); }

void Canvas::documentChanged() {
    m_couldUndo = canUndo();
    m_unsaved = true;
    m_saveTimer.start(1500);
    QSet<QString> still;
    for (auto &id : m_selection) if (m_doc.find(id)) still.insert(id);
    m_selection = still;
    render();
    emit changed(); emit selectionChanged();
}
void Canvas::undo() {
    if (m_pending.isEmpty() && !m_written.isEmpty() && m_written.last().step == m_doc.lastStep()) {       // handwriting: one stroke at a time
        m_doc.takeBack();
        m_pending.append(m_written.takeLast().bundle);
    }
    if (!m_pending.isEmpty()) {
        Bundle &b = m_pending.last();
        m_undone.append({{b.owner, {b.strokes.takeLast()}, {}}, m_doc.redoSteps()});
        if (b.strokes.isEmpty()) m_pending.removeLast();
        m_lastCell.clear();
        m_inkTimer.start(500);
        documentChanged();
    } else if (m_doc.canUndo()) { m_lastCell.clear(); m_doc.undo(); documentChanged(); }
}
void Canvas::redo() {
    if (!m_undone.isEmpty() && m_undone.last().redoSteps == m_doc.redoSteps()) {
        const Bundle b = m_undone.takeLast().stroke;
        addPending(b.owner, b.strokes[0]);
        documentChanged();
    } else if (m_doc.canRedo()) { storeInk(); m_lastCell.clear(); m_doc.redo(); documentChanged(); }
}
void Canvas::showPage(int i) { if (i < 0 || i >= pages()) return; leaveCloseUp(); select({}); storeInk(); m_doc.showPage(i); forgetInk(); fit(); emit changed(); }
QStringList Canvas::pageNames() const { QStringList n; for (int i = 0; i < pages(); i++) n << m_doc.pageName(i); return n; }
void Canvas::renamePage(int i, const QString &name) { m_doc.setPageName(i, name); m_unsaved = true; m_saveTimer.start(); emit changed(); }
void Canvas::addPage() { leaveCloseUp(); select({}); storeInk(); forgetInk(); m_doc.addPage(); documentChanged(); fit(); }

// ---- View

// Measured on a Paper Pro, from the marker to the first voltage on the panel: "UI" 622 ms, because it waits until the
// refresh before has finished; "Animation" 86 ms; "Pen" 31 ms.
void Canvas::refresh(const char *mode) {
    static const QByteArray always = qgetenv("DIAGRAMS_MODE");                    // for measuring
    if (m_refresh) Epaper::setMode(m_refresh, always.isEmpty() ? mode : always.constData());
}

void Canvas::geometryChange(const QRectF &now, const QRectF &before) {
    QQuickPaintedItem::geometryChange(now, before);
    if (!m_refresh && (m_refresh = Epaper::modeItem(this))) refresh("UI");
    if (m_refresh) m_refresh->setSize(now.size());
    if (now.size() != before.size()) render();
}
void Canvas::setView(double zoom, QPointF pan) {
    m_zoom = std::clamp(zoom, .1, 40.0); m_pan = pan;
    m_liveZoom = 1; m_livePan = {};
    render();
    emit viewChanged(); emit selectionChanged();
}
void Canvas::fit(double most) {
    const QRectF b = m_doc.bounds();
    if (b.isNull() || width() <= 0) { setView(defaultZoom, {width() / 2, height() / 3}); return; }
    const double z = std::min({most * defaultZoom, (width() - 200) / std::max(1.0, b.width()), (height() - 340) / std::max(1.0, b.height())});
    setView(z, QPointF(width() / 2, height() / 2 - 20) - b.center() * z);      // the bar for the selection is at the bottom
}
void Canvas::setGrid(bool on) {
    if (on == m_doc.grid()) return;
    storeInk();
    m_doc.setGrid(on);
    documentChanged();
}
// Every line is a step that shapes snap to; every fifth is stronger. Lines that would be too close are left out.
void Canvas::drawGrid(QPainter &p, const QRectF &page) const {
    const double strong = 50;
    p.setRenderHint(QPainter::Antialiasing, false);
    for (const double step : {10.0, strong, 5 * strong}) {
        if (step * m_zoom < 16) continue;
        p.setPen(QPen(step == 10 ? QColor(222, 222, 222) : QColor(176, 176, 176), 0));
        QList<QLineF> lines;
        for (double x = std::ceil(page.left() / step) * step; x <= page.right(); x += step) lines.append({x, page.top(), x, page.bottom()});
        for (double y = std::ceil(page.top() / step) * step; y <= page.bottom(); y += step) lines.append({page.left(), y, page.right(), y});
        p.drawLines(lines);
        if (step >= strong) break;
    }
    p.setRenderHint(QPainter::Antialiasing, true);
}
void Canvas::zoomBy(double factor) {
    const QPointF middle(width() / 2, height() / 2), page = toPage(middle);
    const double z = std::clamp(m_zoom * factor, .1, 40.0);
    setView(z, middle - page * z);
}
void Canvas::writeUpClose() {
    if (m_selection.size() != 1) return;
    const Cell *c = m_doc.find(*m_selection.begin());
    if (!c || !c->isShape() || c->rect.isEmpty()) return;
    m_zoomBefore = m_zoom; m_panBefore = m_pan;
    m_closeUp = c->id; m_tool = "write";
    const double z = std::min({9.0, (width() - 200) / c->rect.width(), (height() - 500) / c->rect.height()});
    const QPointF centre = c->rect.center();
    select({});
    setView(z, QPointF(width() / 2, height() / 2) - centre * z);
    emit toolChanged();
}
void Canvas::leaveCloseUp() {
    if (m_closeUp.isEmpty()) return;
    storeInk();
    m_closeUp.clear(); m_lastCell.clear();
    setView(m_zoomBefore, m_panBefore);
    emit toolChanged();
}

// ---- Drawing

void Canvas::render(const QRectF &area) {
    const QSize size(qCeil(width()), qCeil(height()));
    if (size.isEmpty()) return;
    QRectF dirty = area;
    if (m_scene.size() != size) { m_scene = QImage(size, QImage::Format_RGB32); dirty = {}; }
    if (dirty.isNull()) dirty = QRectF(QPointF(), QSizeF(size));
    QPainter p(&m_scene);
    p.setClipRect(dirty);
    p.fillRect(dirty, m_doc.background());
    p.setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing | QPainter::SmoothPixmapTransform);
    p.translate(m_pan); p.scale(m_zoom, m_zoom);
    const QRectF page(toPage(dirty.topLeft()), dirty.size() / m_zoom);
    if (m_doc.grid()) drawGrid(p, page);
    paintCells(p, m_doc, page);
    Strokes waiting;                                           // not in the document yet
    for (const Bundle &b : m_pending) waiting += b.strokes;
    for (auto &[owner, stroke] : m_sketch) waiting.append(stroke);
    for (auto &[points, width] : waiting) {
        p.setPen(QPen(Qt::black, width, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        if (points.size() == 1) p.drawPoint(points[0]); else p.drawPolyline(points);
    }
    p.end();
    if (m_act == Act::None) { refresh("UI"); }
    update(dirty.toAlignedRect());
}

static const QColor accent(0, 90, 200);

void Canvas::paint(QPainter *p) {
    struct Timed { int64_t from = Trace::now(); qsizetype points; ~Timed() { Trace::add("paint", from, Trace::now(), points); } } timed{Trace::now(), m_line.size()};
    if (m_scene.isNull()) { p->fillRect(boundingRect(), Qt::white); return; }
    if (m_liveZoom != 1 || !m_livePan.isNull()) {
        p->fillRect(boundingRect(), m_doc.background());
        p->save(); p->translate(m_livePan); p->scale(m_liveZoom, m_liveZoom); p->drawImage(0, 0, m_scene); p->restore();
        return;
    }
    const QRectF part = p->hasClipping() ? p->clipBoundingRect().intersected(boundingRect()) : boundingRect();
    Trace::add("part", Trace::now(), part.width(), part.height());
    p->drawImage(part, m_scene, part);
    p->setRenderHint(QPainter::Antialiasing);
    drawOverlay(p);
}

QRectF Canvas::selectionBox() const {
    QRectF all;
    for (auto &id : m_selection) if (auto c = m_doc.find(id)) all = all.isNull() ? c->rect : all.united(c->rect.adjusted(0, 0, .01, .01));
    return all;
}
QString Canvas::selected() const {
    if (m_selection.isEmpty()) return {};
    if (m_selection.size() > 1) return "several";
    const Cell *c = m_doc.find(*m_selection.begin());
    return !c ? "" : c->edge ? "connector" : c->ink ? "ink" : "shape";
}
QRectF Canvas::selectedArea() const { return m_selection.isEmpty() ? QRectF() : screenRect(selectionBox()); }

static QPointF handlePlace(const QRectF &r, int i) {           // clockwise from the top left
    static const double x[8] = {0, .5, 1, 1, 1, .5, 0, 0}, y[8] = {0, 0, 0, .5, 1, 1, 1, .5};
    return {r.left() + x[i] * r.width(), r.top() + y[i] * r.height()};
}
QPointF Canvas::arrowPlace(int side) const {                   // top, right, bottom, left
    const QRectF r = screenRect(selectionBox()); const double away = 62;
    const QPointF c = r.center();
    return side == 0 ? QPointF(c.x(), r.top() - away) : side == 1 ? QPointF(r.right() + away, c.y()) : side == 2 ? QPointF(c.x(), r.bottom() + away) : QPointF(r.left() - away, c.y());
}
int Canvas::sideAt(const Cell &c, QPointF at) const {
    const QRectF r = screenRect(c.rect); const QPointF m = r.center();
    const QPointF sides[4] = {{m.x(), r.top()}, {r.right(), m.y()}, {m.x(), r.bottom()}, {r.left(), m.y()}};
    int best = -1; double least = std::max(40.0, std::min({90.0, r.width() * .3, r.height() * .3}));
    for (int i = 0; i < 4; i++) if (const double d = QLineF(sides[i], at).length(); d < least) { least = d; best = i; }
    return QLineF(m, at).length() < least ? -1 : best;
}
QPointF Canvas::sideMiddle(const Cell &c, int side) const {
    const QRectF r = screenRect(c.rect); const QPointF m = r.center();
    return side == 0 ? QPointF(m.x(), r.top()) : side == 1 ? QPointF(r.right(), m.y()) : side == 2 ? QPointF(m.x(), r.bottom()) : side == 3 ? QPointF(r.left(), m.y()) : m;
}
void Canvas::drawDrop(QPainter *p, QPointF from, const Cell *except) const {
    QPointF end = m_last;
    if (auto to = m_doc.shapeAt(toPage(m_last), 12 / m_zoom); to && to != except) {      // where it can end
        p->drawRect(screenRect(to->rect).adjusted(-6, -6, 6, 6));
        const int side = sideAt(*to, m_last);
        for (int i = 0; i < 4; i++) { p->setBrush(i == side ? accent : QColor(Qt::white)); p->drawEllipse(sideMiddle(*to, i), 11, 11); }
        p->setBrush(Qt::NoBrush);
        if (side >= 0) end = sideMiddle(*to, side);
    }
    p->drawLine(from, end);
}
// As in draw.io: a connector let go in the open makes a shape like the one it comes from, there
QRectF Canvas::dropShape(QPointF at) const {
    const Cell *from = m_doc.find(m_connectFrom);
    if (!from || !from->isShape() || Document::isContainer(*from) || Document::isGroup(*from) || QLineF(m_start, at).length() <= 14) return {};
    const QPointF c = toPage(at);
    const QRectF r(snapped(c.x() - from->rect.width() / 2), snapped(c.y() - from->rect.height() / 2), from->rect.width(), from->rect.height());
    return r.intersects(from->rect) ? QRectF() : r;
}

// draw.io's guides: an edge or middle of what is dragged that comes within a few pixels of one of a shape nearby
// lines up with it, and a dashed line shows that. Where nothing lines up, the caller puts it on the grid.
Canvas::Guide Canvas::guide(const QRectF &r, int xs, int ys) {
    m_guides.clear();
    Guide g;
    const double reach = 10 / m_zoom;
    const QRectF seen = QRectF(toPage({0, 0}), toPage({width(), height()})).normalized();
    auto three = [](double a, double b) { return std::array<double, 3>{a, (a + b) / 2, b}; };
    const auto mx = three(r.left(), r.right()), my = three(r.top(), r.bottom());
    double bx = reach, by = reach; const Cell *wx = nullptr, *wy = nullptr; double lx = 0, ly = 0;
    for (auto &c : m_doc.cells()) {
        if (!c.isShape() || !c.visible || Document::isGroup(c) || m_selection.contains(c.id) || m_doc.within(c.id, m_selection) || !seen.intersects(c.rect)) continue;
        const auto tx = three(c.rect.left(), c.rect.right()), ty = three(c.rect.top(), c.rect.bottom());
        for (int i = 0; i < 3; i++) for (int j = 0; j < 3; j++) {
            if (xs >> i & 1 && std::abs(tx[j] - mx[i]) < bx) { bx = std::abs(tx[j] - mx[i]); g.shift.setX(tx[j] - mx[i]); lx = tx[j]; wx = &c; }
            if (ys >> i & 1 && std::abs(ty[j] - my[i]) < by) { by = std::abs(ty[j] - my[i]); g.shift.setY(ty[j] - my[i]); ly = ty[j]; wy = &c; }
        }
    }
    g.x = wx; g.y = wy;
    const QRectF at = r.translated(g.shift);
    if (wx) m_guides << QLineF(lx, std::min(at.top(), wx->rect.top()) - 20, lx, std::max(at.bottom(), wx->rect.bottom()) + 20);
    if (wy) m_guides << QLineF(std::min(at.left(), wy->rect.left()) - 20, ly, std::max(at.right(), wy->rect.right()) + 20, ly);
    return g;
}

int Canvas::handleAt(QPointF at, double reach) const {
    const QString kind = selected();
    if (!m_closeUp.isEmpty() || anyLocked()) return -1;
    if (kind == "connector") {                                 // its ends, to take somewhere else
        const Cell *c = m_doc.find(*m_selection.begin());
        if (!c || c->route.size() < 2) return -1;
        const double a = QLineF(toScreen(c->route.first()), at).length(), b = QLineF(toScreen(c->route.last()), at).length();
        return std::min(a, b) >= reach ? -1 : a <= b ? 20 : 21;
    }
    if ((kind != "shape" && kind != "ink") || isGroup()) return -1;
    const QRectF r = screenRect(selectionBox());
    int best = -1; double least = reach;
    for (int i = 0; i < 8; i++) {
        if (i % 2 && (i % 4 == 1 ? r.width() : r.height()) < 110) continue;   // too small for handles in the middle
        if (const double d = QLineF(handlePlace(r, i), at).length(); d < least) { least = d; best = i; }
    }
    // Inside a small shape a touch means the shape, not its corner
    if (best >= 0 && r.contains(at) && std::min(r.width(), r.height()) < 160 && least > 18) best = -1;
    if (kind == "shape") for (int i = 0; i < 4; i++) if (const double d = QLineF(arrowPlace(i), at).length(); d < std::min(least, reach)) { least = d; best = 10 + i; }
    return best;
}

void Canvas::drawOverlay(QPainter *p) {
    const QPen thin(accent, 2), dashed(accent, 2, Qt::DashLine);
    p->setBrush(Qt::NoBrush);
    if (const Cell *c = m_doc.find(m_closeUp)) {
        p->setPen(dashed); p->drawRect(screenRect(c->rect).adjusted(-12, -12, 12, 12));
    }
    if (m_act == Act::Ink) return;                             // is in m_scene already
    for (auto &id : m_doomed) if (auto c = m_doc.find(id)) {   // will be erased
        p->setPen(QPen(QColor(200, 0, 0), 5, Qt::SolidLine, Qt::RoundCap));
        if (c->edge) { QPolygonF s; for (auto &q : c->route) s << toScreen(q); p->drawPolyline(s); }
        else { const QRectF box = screenRect(c->rect); p->drawRect(box); p->drawLine(box.topLeft(), box.bottomRight()); p->drawLine(box.topRight(), box.bottomLeft()); }
    }
    if (m_act == Act::Erase) return;
    if (m_act == Act::Move || m_act == Act::Resize || m_act == Act::Place) {
        p->setPen(QPen(Qt::gray, 2));
        for (auto &r : m_routes) { QPolygonF s; for (auto &q : r) s << toScreen(q); p->drawPolyline(s); }
        p->setPen(QPen(accent, 1, Qt::DashLine));
        for (auto &g : m_guides) p->drawLine(toScreen(g.p1()), toScreen(g.p2()));
        p->setPen(dashed);
        if (m_act == Act::Move) { for (auto &id : m_selection) if (auto c = m_doc.find(id)) p->drawRect(screenRect(c->rect.translated(m_box.topLeft()))); }
        else p->drawRect(screenRect(m_box));
        return;
    }
    if (m_act == Act::Rubber) {
        p->setPen(dashed);
        if (selectMode() == "lasso") p->drawPolyline(m_lasso + QPolygonF{m_last}); else p->drawRect(QRectF(m_start, m_last).normalized());
        return;
    }
    if (m_act == Act::Reconnect) {
        if (const Cell *e = m_doc.find(*m_selection.begin()); e && e->route.size() > 1) {
            p->setPen(QPen(accent, 3));
            drawDrop(p, toScreen(m_handle == 20 ? e->route.last() : e->route.first()), nullptr);
        }
        return;
    }
    if (m_act == Act::Connect || !m_connectFrom.isEmpty()) {
        if (auto from = m_doc.find(m_connectFrom)) {
            p->setPen(QPen(accent, 3)); p->drawRect(screenRect(from->rect).adjusted(-6, -6, 6, 6));
            if (m_act == Act::Connect) {
                drawDrop(p, sideMiddle(*from, m_connectSide), from);
                if (const QRectF r = dropShape(m_last); !r.isNull() && !m_doc.shapeAt(toPage(m_last), 12 / m_zoom)) { p->setPen(dashed); p->drawRect(screenRect(r)); }
            }
        }
        return;
    }
    if (m_selection.isEmpty()) return;
    for (auto &id : m_selection) {
        const Cell *c = m_doc.find(id);
        if (!c) continue;
        if (c->edge) { p->setPen(QPen(QColor(0, 90, 200, 90), 12, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin)); QPolygonF s; for (auto &q : c->route) s << toScreen(q); p->drawPolyline(s); }
        else { p->setPen(dashed); p->drawRect(screenRect(c->rect).adjusted(-2, -2, 2, 2)); }
    }
    const QString kind = selected();
    if (anyLocked()) return;
    if (kind == "connector") {                                 // its ends can be taken elsewhere
        const Cell *c = m_doc.find(*m_selection.begin());
        p->setPen(thin); p->setBrush(Qt::white);
        if (c && c->route.size() > 1) for (QPointF q : {c->route.first(), c->route.last()}) p->drawEllipse(toScreen(q), 14, 14);
        return;
    }
    if ((kind != "shape" && kind != "ink") || isGroup()) return;
    const QRectF r = screenRect(selectionBox());
    p->setPen(thin); p->setBrush(Qt::white);
    for (int i = 0; i < 8; i++) {
        if (i % 2 && (i % 4 == 1 ? r.width() : r.height()) < 110) continue;
        p->drawRect(QRectF(handlePlace(r, i) - QPointF(9, 9), QSizeF(18, 18)));
    }
    if (kind != "shape") return;
    for (int i = 0; i < 4; i++) {                              // pull a connector out of these
        p->save(); p->translate(arrowPlace(i)); p->rotate(i * 90);
        p->setPen(thin); p->setBrush(Qt::white); p->drawEllipse(QPointF(), 22, 22);
        p->setPen(QPen(accent, 3)); p->drawLine(QPointF(0, 10), QPointF(0, -10)); p->drawLine(QPointF(-7, -3), QPointF(0, -10)); p->drawLine(QPointF(7, -3), QPointF(0, -10));
        p->restore();
    }
}

// ---- Selection and tools

void Canvas::select(const QSet<QString> &ids) {
    if (ids == m_selection) return;
    refresh("Animation");                                      // thin lines that should appear at once
    m_selection = ids;
    update();
    emit selectionChanged();
}
void Canvas::unselect() { select({}); }
void Canvas::groupSelected() {
    storeInk();
    if (m_selection.size() < 2 || anyLocked()) return;
    if (const QString id = m_doc.group(m_selection); !id.isEmpty()) { m_selection = {id}; documentChanged(); }
}
void Canvas::ungroupSelected() {
    storeInk();
    if (!isGroup() || anyLocked()) return;
    m_selection = m_doc.ungroup(*m_selection.begin());
    documentChanged();
}
bool Canvas::isGroup() const { const Cell *c = m_selection.size() == 1 ? m_doc.find(*m_selection.begin()) : nullptr; return c && Document::isGroup(*c); }
bool Canvas::anyLocked() const {
    for (auto &id : m_selection) if (const Cell *c = m_doc.find(id); c && Document::isLocked(*c)) return true;
    return false;
}
bool Canvas::locked() const { return anyLocked(); }
void Canvas::setLocked(bool on) {                              // draw.io's own "locked": it stays where it is, as it is
    storeInk();
    if (m_selection.isEmpty()) return;
    m_doc.setStyle(m_selection, "locked", on ? "1" : "");
    documentChanged();
}
void Canvas::setTool(const QString &t) {
    storeInk();
    m_connectFrom.clear(); m_act = Act::None; m_lastCell.clear();
    if (t != m_tool) { m_tool = t; emit toolChanged(); }
    if (t != "write" && t != "sketch") select({});
    update();
}
void Canvas::place(const QString &style, double w, double h, const QString &label) {
    leaveCloseUp();
    m_place = {style, label, w, h};
    setTool("place");
}
void Canvas::deleteSelected() {
    storeInk();
    QSet<QString> ids;
    for (auto &id : m_selection) if (const Cell *c = m_doc.find(id); c && !Document::isLocked(*c)) ids.insert(id);
    if (ids.isEmpty()) return;
    m_doc.remove(ids); documentChanged();
}
void Canvas::duplicateSelected() {
    storeInk();
    const auto copies = m_doc.duplicate(m_selection, {20, 20});
    if (copies.isEmpty()) return;
    m_selection = copies;
    documentChanged();
}
void Canvas::raiseSelected(bool front) { storeInk(); if (!m_selection.isEmpty()) { m_doc.raise(m_selection, front); documentChanged(); } }
void Canvas::stepSelected(bool forward) {
    storeInk();
    if (m_doc.step(m_selection, forward)) documentChanged();
    else emit notice(forward ? "Nothing overlaps it from above" : "Nothing overlaps it from below");
}
bool Canvas::seeThrough() const {
    const Cell *c = m_selection.isEmpty() ? nullptr : m_doc.find(*m_selection.begin());
    return c && Document::isSeeThrough(*c);
}
void Canvas::setSeeThrough(bool on) { storeInk(); m_doc.setSeeThrough(m_selection, on); documentChanged(); }
void Canvas::fill(const QString &colour, const QString &border) {
    if (m_selection.isEmpty()) return;
    const bool clear = seeThrough();
    storeInk();
    m_doc.begin();
    m_doc.setStyle(m_selection, "fillOpacity", {});
    m_doc.setStyle(m_selection, "fillColor", colour);
    m_doc.setStyle(m_selection, "strokeColor", border);
    m_doc.end();
    if (clear) { m_doc.setSeeThrough(m_selection, true); m_doc.mergeSteps(); }
    documentChanged();
}
QString Canvas::styleOf(const QString &key) const {
    const Cell *c = m_selection.isEmpty() ? nullptr : m_doc.find(*m_selection.begin());
    return c ? c->style->value(key) : QString();
}
void Canvas::style(const QVariantMap &values) {
    storeInk();
    if (m_selection.isEmpty()) return;
    m_doc.begin();
    for (auto it = values.begin(); it != values.end(); ++it) m_doc.setStyle(m_selection, it.key(), it.value().toString());
    m_doc.end();
    if (const Cell *c = m_doc.find(*m_selection.begin()); c && c->edge) {       // new connectors look like the last one
        QString kept = c->styleText;
        for (const char *key : {"exitX", "exitY", "exitDx", "exitDy", "exitPerimeter", "entryX", "entryY", "entryDx", "entryDy", "entryPerimeter"}) kept = Style::with(kept, key, {});
        QSettings().setValue("connector", kept);
    }
    documentChanged();
}
QString Canvas::label() const {
    const Cell *c = m_selection.size() == 1 ? m_doc.find(*m_selection.begin()) : nullptr;
    return c ? plainLabel(*c->style, c->label) : QString();
}
void Canvas::setLabel(const QString &text) {
    storeInk();
    if (m_selection.size() != 1) return;
    const auto before = m_doc.revision();
    m_doc.setLabel(*m_selection.begin(), text);
    if (m_doc.revision() != before) documentChanged();
}

// What a touch at this place means
QString Canvas::pick(QPointF p, double slack) const {
    if (auto c = m_doc.inkAt(p, slack)) {                      // handwriting on a shape is part of the shape
        auto owner = m_doc.find(c->parent);
        return grouped(owner && owner->vertex ? owner->id : c->id);
    }
    auto shape = m_doc.shapeAt(p);
    if (shape && !Document::isContainer(*shape)) return grouped(shape->id);
    if (auto e = m_doc.edgeAt(p, slack)) return grouped(e->id);
    if (!shape) shape = m_doc.shapeAt(p, slack);
    return shape ? grouped(shape->id) : QString();
}
QString Canvas::grouped(const QString &id) const {             // as in draw.io: once the group is chosen, a tap takes what is in it
    QString top = id;
    for (const Cell *c = m_doc.find(id); c && !m_selection.contains(c->id); c = m_doc.find(c->parent))
        if (Document::isGroup(*c)) top = c->id;
    return top;
}

// ---- The marker

void Canvas::startInk(QPointF p) {
    // Writing that goes on belongs where it began
    const Bundle *before = !m_pending.isEmpty() ? &m_pending.last() : !m_lastCell.isEmpty() ? &m_lastBundle : nullptr;
    const bool going = before && m_inkClock.isValid() && m_inkClock.elapsed() < 3000 && before->area.adjusted(-40, -40, 40, 40).contains(p);
    const QString last = going ? before->owner : QString();
    m_inkOwner.clear();
    if (m_doc.find(m_closeUp)) { m_inkOwner = m_closeUp; return; }
    const Cell *shape = m_doc.shapeAt(p);
    if (shape && !Document::isContainer(*shape)) { m_inkOwner = shape->id; return; }
    if (going) { m_inkOwner = last; return; }
    for (auto &c : m_doc.cells())                              // under an icon is where its name goes
        if (c.isShape() && c.visible && c.style->value("verticalLabelPosition") == "bottom" && c.rect.adjusted(-30, 0, 30, 45).contains(p)) { m_inkOwner = c.id; return; }
    if (auto e = m_doc.edgeAt(p, 14)) { m_inkOwner = e->id; return; }
    if (shape) m_inkOwner = shape->id;                         // a group
    m_lastCell.clear();                                        // a piece of its own
}

void Canvas::addPending(const QString &owner, const Stroke &stroke) {
    const QRectF area = stroke.points.boundingRect().adjusted(0, 0, .01, .01);
    const bool join = !m_pending.isEmpty() && m_pending.last().owner == owner && m_pending.last().strokes.size() < mostStrokes && m_pending.last().area.adjusted(-60, -60, 60, 60).intersects(area);
    if (!join) m_pending.append({owner, {}, area});
    m_pending.last().strokes.append(stroke);
    m_pending.last().area = m_pending.last().area.united(area);
    m_inkTimer.start(500);
}

void Canvas::storeInk() {
    if (!m_sketch.isEmpty()) {                                 // a sketch that was not finished stays a drawing
        m_sketchTimer.stop();
        for (auto &[owner, stroke] : std::exchange(m_sketch, {})) addPending(owner, stroke);
    }
    m_inkTimer.stop();
    const auto pending = std::exchange(m_pending, {});
    for (const Bundle &b : pending) {
        const bool join = !m_lastCell.isEmpty() && m_doc.find(m_lastCell) && m_lastBundle.owner == b.owner && m_lastBundle.strokes.size() + b.strokes.size() <= mostStrokes
            && m_lastBundle.area.adjusted(-60, -60, 60, 60).intersects(b.area);
        const QString cell = m_doc.write(b.strokes, b.owner, join ? m_lastCell : QString(), Qt::black);
        m_written.append({m_doc.lastStep(), b});
        if (m_written.size() > 60) m_written.removeFirst();
        if (join) { m_lastBundle.strokes += b.strokes; m_lastBundle.area = m_lastBundle.area.united(b.area); }
        else { m_lastCell = cell; m_lastBundle = b; }
    }
    if (!pending.isEmpty()) m_unsaved = true;
}
void Canvas::forgetInk() { m_inkTimer.stop(); m_pending.clear(); m_written.clear(); m_undone.clear(); m_lastCell.clear(); }

// Fewer points for the same line: drops those that are closer to it than `off`
static QPolygonF simpler(const QPolygonF &line, double off) {
    if (line.size() < 3) return line;
    QList<bool> keep(line.size(), false); keep.first() = keep.last() = true;
    QList<std::pair<qsizetype, qsizetype>> parts{{0, line.size() - 1}};
    while (!parts.isEmpty()) {
        const auto [a, b] = parts.takeLast();
        const QPointF d = line[b] - line[a]; const double l = std::hypot(d.x(), d.y());
        double most = off; qsizetype at = -1;
        for (qsizetype i = a + 1; i < b; i++) {
            const QPointF v = line[i] - line[a];
            const double far = l > 1e-9 ? std::abs(v.x() * d.y() - v.y() * d.x()) / l : std::hypot(v.x(), v.y());
            if (far > most) { most = far; at = i; }
        }
        if (at >= 0) { keep[at] = true; parts.append({a, at}); parts.append({at, b}); }
    }
    QPolygonF out;
    for (qsizetype i = 0; i < line.size(); i++) if (keep[i]) out << line[i];
    return out;
}

// Every sample costs the same, however long the stroke is: nothing that is there already is drawn again.
void Canvas::drawInk(QPointF from, QPointF to) {
    const double w = inkWidth() * m_zoom, r = w / 2 + 2;
    const QRect area = QRectF(from, to).normalized().adjusted(-r, -r, r, r).toAlignedRect();
    if (!m_scene.isNull()) {
        QPainter p(&m_scene);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(QPen(Qt::black, w, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        if (from == to) p.drawPoint(from); else p.drawLine(from, to);
    }
    update(area);
}

void Canvas::penDown(QPointF at, bool eraser) {
    if (m_act != Act::None) fingerUp(true);
    m_byPen = true; m_start = m_last = at;
    if (eraser || m_tool == "erase") { startErase(at); return; }
    if ((m_tool == "write" || m_tool == "sketch") && handleAt(at, 26) < 0) {
        m_sketchTimer.stop();
        select({});
        m_undone.clear();
        startInk(toPage(at));
        refresh("Pen");
        m_act = Act::Ink; m_line = {toPage(at)};
        drawInk(at, at);
        m_holdAt = at; m_holdTimer.start();
        return;
    }
    fingerDown(at);
    m_byPen = true;
}
void Canvas::penMoved(QPointF at) {
    if (m_act == Act::Ink || m_act == Act::Erase) {
        if (QLineF(m_last, at).length() < (m_act == Act::Ink ? 1.5 : 6)) return;
        if (m_act == Act::Erase) { eraseTo(at); return; }
        m_line << toPage(at);
        drawInk(m_last, at);
        if (QLineF(m_holdAt, at).length() > 6) { m_holdAt = at; m_holdTimer.start(); }
        m_last = at;
        return;
    }
    fingerMoved(at);
}
void Canvas::penUp() {
    struct Timed { int64_t from = Trace::now(); ~Timed() { Trace::add("penup", from, Trace::now()); } } timed;
    m_holdTimer.stop();
    if (m_act == Act::Ink && m_tool == "sketch") {
        m_act = Act::None;
        m_sketch.append({m_inkOwner, {m_line, inkWidth()}});
        m_line.clear();
        // One closed stroke is a shape at once; anything else may go on
        if (m_sketch.size() == 1 && Sketch::read({m_sketch[0].second.points}).kind > Sketch::None && Sketch::read({m_sketch[0].second.points}).kind != Sketch::Line) finishSketch();
        else m_sketchTimer.start();
    } else if (m_act == Act::Ink) {
        m_act = Act::None;
        addPending(m_inkOwner, {simpler(m_line, .3 / m_zoom), inkWidth()});
        m_inkClock.restart();
        m_line.clear();
        qsizetype waiting = 0; for (auto &b : m_pending) waiting += b.strokes.size();
        if (waiting >= mostStrokes) storeInk();
        m_unsaved = true; m_saveTimer.start(1500);
        if (!std::exchange(m_couldUndo, true)) emit changed();
    } else if (m_act == Act::Erase) finishErase();
    else fingerUp();
    m_byPen = false;
}

// ---- The eraser. Rubbing over writing takes it away at once. Crossing a connector, or getting into a shape from
// outside, marks it, and it goes when the eraser is lifted. Who starts inside a shape only means the writing there.
// Groups are never erased this way: too much would go with them.

void Canvas::startErase(QPointF at) {
    storeInk();
    m_lastCell.clear(); m_doomed.clear(); m_erased = 0;
    select({});
    const Cell *inside = m_closeUp.isEmpty() ? m_doc.shapeAt(toPage(at)) : m_doc.find(m_closeUp);
    m_eraseInside = inside && !Document::isContainer(*inside) ? inside->id : QString();
    m_act = Act::Erase; m_last = at;
    refresh("Animation");
    eraseTo(at);
}
void Canvas::eraseTo(QPointF at) {
    const QPolygonF path{toPage(m_last), toPage(at)};
    m_last = at;
    const double reach = 14 / m_zoom;
    QRectF area;
    if (m_doc.eraseInk(path, reach, &area)) {
        if (m_erased++) m_doc.mergeSteps();                    // one thing to undo
        m_unsaved = true;
        render(screenRect(area).adjusted(-10, -10, 10, 10).toAlignedRect());
    }
    if (!m_closeUp.isEmpty()) return;
    const auto before = m_doomed.size();
    for (auto &c : m_doc.cells()) {
        if (!c.visible || m_doomed.contains(c.id) || Document::isLocked(c)) continue;
        if (c.edge && c.route.size() > 1) {
            bool hit = nearestOnRoute(c.route, path[1]).distance <= reach / 2;
            for (int i = 1; i < c.route.size() && !hit; i++) hit = QLineF(c.route[i - 1], c.route[i]).intersects(QLineF(path[0], path[1]), nullptr) == QLineF::BoundedIntersection;
            if (hit) m_doomed.insert(c.id);
        }
    }
    if (auto c = m_doc.shapeAt(path[1]); c && m_eraseInside.isEmpty() && !Document::isContainer(*c) && !Document::isLocked(*c)) m_doomed.insert(c->id);
    if (m_doomed.size() != before) update();
}
void Canvas::finishErase() {
    m_act = Act::None;
    if (!m_doomed.isEmpty()) {
        m_doc.remove(m_doomed);
        if (m_erased) m_doc.mergeSteps();
        m_doomed.clear();
        documentChanged();
    } else if (m_erased) documentChanged();
    else refresh("UI");
}

// ---- Sketches

bool Canvas::makeShape(const QList<QPolygonF> &drawn) {
    const Sketch s = Sketch::read(drawn);
    const bool made = makeShape(s);
    noteSketch(drawn, !made ? "nothing" : s.kind == Sketch::Line ? (s.head ? "arrow" : "line") : s.style().section(';', 0, 0));
    return made;
}
bool Canvas::makeShape(const Sketch &s) {
    if (s.kind == Sketch::None) return false;
    if (s.kind == Sketch::Line) {
        // Between two shapes it connects them. Elsewhere, an arrow (with a head) stays loose at that end; a line
        // without a head in the open is more likely writing: a dash, an underline
        const Cell *a = m_doc.shapeAt(s.from, 30 / m_zoom), *b = m_doc.shapeAt(s.to, 30 / m_zoom);
        if (a && a == b) return false;
        if ((!a || !b) && (!s.head || QLineF(s.from, s.to).length() * m_zoom < 80)) return false;
        storeInk();
        m_doc.connect(a ? a->id : QString(), b ? b->id : QString(), connector(), a ? sideAt(*a, toScreen(s.from)) : -1, b ? sideAt(*b, toScreen(s.to)) : -1, s.from, s.to);
        documentChanged();
        return true;
    }
    if (std::min(s.box.width(), s.box.height()) < 18) return false;        // a letter, not a shape
    const QSizeF size(std::max(20.0, snapped(s.box.width())), std::max(20.0, snapped(s.box.height())));
    const QRectF box(QPointF(snapped(s.box.center().x() - size.width() / 2), snapped(s.box.center().y() - size.height() / 2)), size);
    bool around = false;                                       // drawn around other shapes: a group
    if (s.kind == Sketch::Rectangle) for (auto &c : m_doc.cells()) around |= c.isShape() && c.visible && box.contains(c.rect);
    storeInk();
    if (around) m_doc.addGroup(box); else m_doc.addShape(s.style(), box, "");
    documentChanged();
    return true;
}
void Canvas::finishSketch() {
    m_sketchTimer.stop();
    const auto drawn = std::exchange(m_sketch, {});
    if (drawn.isEmpty()) return;
    QList<QPolygonF> lines;
    for (auto &[owner, stroke] : drawn) lines.append(stroke.points);
    if (makeShape(lines)) return;
    for (auto &[owner, stroke] : drawn) addPending(owner, {simpler(stroke.points, .3 / m_zoom), stroke.width});       // nothing is lost
    m_unsaved = true; m_saveTimer.start(1500);
    emit changed();
    emit notice("Not a shape I know, so I kept your drawing");
}

// ---- Fingers, and the marker with any tool but writing

void Canvas::fingerDown(QPointF at) {
    storeInk();
    m_start = m_last = at; m_byPen = false; m_routes.clear(); m_guides.clear();
    const QPointF p = toPage(at);
    if (m_tool == "erase") { startErase(at); return; }
    if (m_tool == "place") { m_act = Act::Place; m_box = QRectF(p, QSizeF()); return; }
    if (!m_closeUp.isEmpty()) { m_act = Act::None; return; }   // the hand rests on the screen while writing
    if (m_tool == "connect") {
        auto c = m_doc.shapeAt(p, 12 / m_zoom);
        if (c && m_connectFrom.isEmpty()) { m_connectFrom = c->id; m_connectSide = sideAt(*c, at); }
        m_act = m_connectFrom.isEmpty() ? Act::Pressed : Act::Connect; m_pressedOn.clear();
        update();
        return;
    }
    m_handle = handleAt(at, 44);
    if (m_handle >= 20) { m_act = Act::Reconnect; update(); return; }
    if (m_handle >= 10) { m_act = Act::Connect; m_connectFrom = *m_selection.begin(); m_connectSide = m_handle - 10; update(); return; }
    if (m_handle >= 0) { m_act = Act::Resize; m_box = selectionBox(); return; }
    m_pressedOn = pick(p, 16 / m_zoom);
    m_act = Act::Pressed;
}

void Canvas::dragTo(QPointF at) {
    const QPointF p = toPage(at), by = p - toPage(m_start);
    if (m_act == Act::Move) {
        const QRectF box = selectionBox();
        const Guide g = guide(box.translated(by), 7, 7);
        const QPointF to(g.x ? by.x() + g.shift.x() : snapped(box.left() + by.x()) - box.left(), g.y ? by.y() + g.shift.y() : snapped(box.top() + by.y()) - box.top());
        m_box = QRectF(to, QSizeF());
        QHash<QString, QRectF> places;
        for (auto &id : m_selection) if (auto c = m_doc.find(id); c && c->vertex) places[id] = c->rect.translated(to);
        m_routes = m_doc.routesIf(places);
    } else if (m_act == Act::Resize) {
        const QRectF from = selectionBox();
        const Cell *c = m_doc.find(*m_selection.begin());
        double l = from.left(), t = from.top(), r = from.right(), b = from.bottom();
        const int h = m_handle; const bool free = c && c->ink;
        const int xs = h == 0 || h == 6 || h == 7 ? 1 : h == 2 || h == 3 || h == 4 ? 4 : 0, ys = h == 0 || h == 1 || h == 2 ? 1 : h == 4 || h == 5 || h == 6 ? 4 : 0;
        const QRectF raw(QPointF(l + (xs & 1 ? by.x() : 0), t + (ys & 1 ? by.y() : 0)), QPointF(r + (xs & 4 ? by.x() : 0), b + (ys & 4 ? by.y() : 0)));
        const Guide g = free ? Guide() : guide(raw, xs, ys);
        auto fitX = [&](double v) { return free ? v : g.x ? v + g.shift.x() : snapped(v); };
        auto fitY = [&](double v) { return free ? v : g.y ? v + g.shift.y() : snapped(v); };
        if (xs & 1) l = std::min(fitX(raw.left()), r - 10);
        if (xs & 4) r = std::max(fitX(raw.right()), l + 10);
        if (ys & 1) t = std::min(fitY(raw.top()), b - 10);
        if (ys & 4) b = std::max(fitY(raw.bottom()), t + 10);
        if (c && (c->style->value("aspect") == "fixed" || c->ink) && from.height() > 0) {     // icons and handwriting keep their proportions
            const double ratio = from.width() / from.height();
            double w = r - l, hh = b - t;
            if (h == 1 || h == 5) w = hh * ratio; else if (h == 3 || h == 7) hh = w / ratio; else if (w / hh > ratio) w = hh * ratio; else hh = w / ratio;
            if (h == 0 || h == 6 || h == 7) l = r - w; else r = l + w;
            if (h == 0 || h == 1 || h == 2) t = b - hh; else b = t + hh;
        }
        m_box = QRectF(QPointF(l, t), QPointF(r, b));
        m_routes = c ? m_doc.routesIf({{c->id, m_box}}) : QList<QPolygonF>();
    } else if (m_act == Act::Place) {
        const QPointF a = toPage(m_start);
        m_box = QRectF(QPointF(snapped(std::min(a.x(), p.x())), snapped(std::min(a.y(), p.y()))), QPointF(snapped(std::max(a.x(), p.x())), snapped(std::max(a.y(), p.y()))));
        if (m_place.style.contains("aspect=fixed")) { const double k = std::max(m_box.width() / m_place.w, m_box.height() / m_place.h); m_box.setSize({m_place.w * k, m_place.h * k}); }
    }
}

void Canvas::fingerMoved(QPointF at) {
    if (m_act == Act::Erase) { if (QLineF(m_last, at).length() >= 6) eraseTo(at); return; }
    const bool far = QLineF(m_start, at).length() > 14;
    if (m_act == Act::Pressed && far) {
        const Cell *c = m_doc.find(m_pressedOn);
        const bool chosen = m_selection.contains(m_pressedOn) || m_doc.within(m_pressedOn, m_selection);   // in a chosen group: the group
        bool hold = c && (c->vertex || chosen) && !Document::isLocked(*c) && !(chosen && anyLocked());
        if (hold && !chosen && Document::isContainer(*c)) {    // a group is held by its border or title; inside it, pan
            const QPointF p = toPage(m_start); const QRectF r = c->rect;
            hold = p.y() < r.top() + 28 || p.x() < r.left() + 12 || p.x() > r.right() - 12 || p.y() > r.bottom() - 12;
        }
        if (hold) { if (!chosen) select({m_pressedOn}); m_act = Act::Move; }
        else if (m_tool == "select" && m_byPen) { m_act = Act::Rubber; m_lasso = {m_start}; }
        else m_act = Act::Pan;
    }
    m_last = at;
    if (m_act != Act::Pressed && m_act != Act::None) refresh("Animation");
    switch (m_act) {
    case Act::Pan: m_livePan = at - m_start; break;
    case Act::Move: case Act::Resize: case Act::Place: dragTo(at); break;
    case Act::Rubber: if (QLineF(m_lasso.last(), at).length() > 6) m_lasso << at; break;
    case Act::Connect: case Act::Reconnect: break;
    default: return;
    }
    update();
}

void Canvas::fingerUp(bool cancelled) {
    const Act act = m_act;
    m_act = Act::None;
    if (cancelled) {
        m_doomed.clear();
        refresh("UI");
        m_livePan = {}; m_routes.clear();
        if (act != Act::None) { m_connectFrom.clear(); update(); }
        return;
    }
    refresh("UI");
    m_guides.clear();
    const bool tap = QLineF(m_start, m_last).length() <= 14;
    const QPointF p = toPage(m_last);
    switch (act) {
    case Act::Pan: setView(m_zoom, m_pan + m_livePan); break;
    case Act::Move: {
        const QPointF by = m_box.topLeft();
        m_routes.clear();
        if (by.isNull()) { update(); break; }
        m_doc.move(m_selection, by); documentChanged(); break;
    }
    case Act::Resize: {
        m_routes.clear();
        if (tap) { update(); break; }
        m_doc.resize(*m_selection.begin(), m_box); documentChanged(); break;
    }
    case Act::Place: {
        QRectF r = m_box;
        if (tap || r.width() < 10 || r.height() < 10) r = QRectF(snapped(p.x() - m_place.w / 2), snapped(p.y() - m_place.h / 2), m_place.w, m_place.h);
        const QString id = m_doc.addShape(m_place.style, r, m_place.label);
        m_tool = "write"; emit toolChanged();
        m_selection = {id};
        documentChanged(); break;
    }
    case Act::Connect: {
        auto to = m_doc.shapeAt(p, 12 / m_zoom);
        if (m_tool == "connect" && tap && to && to->id == m_connectFrom) { update(); break; }      // now tap the other shape
        if (to && to->id != m_connectFrom) {
            const QString id = m_doc.connect(m_connectFrom, to->id, connector(), m_connectSide, sideAt(*to, m_last));
            m_connectFrom.clear();
            if (m_tool != "connect") m_selection = {id};
            documentChanged();
        } else if (const QRectF r = dropShape(m_last); !r.isNull()) {
            const QString style = m_doc.find(m_connectFrom)->styleText;
            const QString id = m_doc.addShape(style, r, "");
            m_doc.connect(m_connectFrom, id, connector(), m_connectSide, -1);
            m_doc.mergeSteps();                                // one step to undo
            m_connectFrom.clear();
            m_selection = {id};
            documentChanged();
        } else { m_connectFrom.clear(); emit notice("Drop the connector on a shape"); update(); }
        break;
    }
    case Act::Reconnect: {
        const Cell *e = m_selection.size() == 1 ? m_doc.find(*m_selection.begin()) : nullptr;
        if (tap || !e) { update(); break; }
        auto to = m_doc.shapeAt(p, 12 / m_zoom);
        m_doc.reconnect(e->id, m_handle == 20, to ? to->id : QString(), to ? sideAt(*to, m_last) : -1, p);
        documentChanged(); break;
    }
    case Act::Rubber: {
        const QRectF area = QRectF(toPage(m_start), p).normalized();
        QPolygonF loop; for (auto &q : m_lasso + QPolygonF{m_last}) loop << toPage(q);
        const bool lasso = selectMode() == "lasso" && loop.size() > 2;
        QSet<QString> in;
        for (auto &c : m_doc.cells()) {
            if (!c.visible || !(c.vertex || c.edge)) continue;
            // In a box: all of it. In a loop drawn by hand: its middle, as a loop is seldom drawn tightly
            const QPointF middle = c.edge && !c.route.isEmpty() ? pointOnRoute(c.route, 0) : c.rect.center();
            if (lasso ? loop.containsPoint(middle, Qt::OddEvenFill) : area.contains(c.rect.adjusted(0, 0, .01, .01))) in.insert(c.id);
        }
        m_lasso.clear();
        QSet<QString> tops;
        for (auto &id : in) if (!m_doc.within(id, in)) tops.insert(id);
        select(tops); update(); break;
    }
    case Act::Erase: m_act = act; finishErase(); break;
    case Act::Pressed: {
        const bool twice = m_tapClock.isValid() && m_tapClock.elapsed() < 600 && QLineF(m_tapAt, m_last).length() < 60;
        m_tapClock.restart(); m_tapAt = m_last;
        if (m_tool == "select" && !m_pressedOn.isEmpty()) {     // adds to the selection, or takes away from it
            auto s = m_selection;
            if (!s.remove(m_pressedOn)) s.insert(m_pressedOn);
            select(s);
        } else if (twice && !m_pressedOn.isEmpty() && m_selection.contains(m_pressedOn)) writeUpClose();
        else select(m_pressedOn.isEmpty() ? QSet<QString>() : QSet<QString>{m_pressedOn});
        break;
    }
    default: break;
    }
}

// ---- Qt events

void Canvas::touchEvent(QTouchEvent *e) {
    e->accept();
    if (m_byPen || m_penNear || (m_penClock.isValid() && m_penClock.elapsed() < 400)) return;   // the hand that writes
    QList<QPointF> at;
    for (auto &p : e->points()) if (p.state() != QEventPoint::Released) at.append(p.position());
    if (e->type() == QEvent::TouchCancel) { m_pinching = false; fingerUp(true); return; }
    if (at.size() >= 2) {
        const QPointF middle = (at[0] + at[1]) / 2; const double apart = std::max(1.0, QLineF(at[0], at[1]).length());
        if (!m_pinching) { if (m_act != Act::None) fingerUp(true); m_pinching = true; m_pinchStart = apart; m_pinchMiddle = middle; return; }
        double k = apart / m_pinchStart;
        if (std::abs(k - 1) < .08) k = 1;                      // two fingers that only slide
        k = std::clamp(m_zoom * k, .1, 40.0) / m_zoom;
        refresh("Animation");
        m_liveZoom = k; m_livePan = middle - m_pinchMiddle * k;
        update();
        return;
    }
    if (m_pinching) {
        if (at.isEmpty()) m_pinching = false;                  // the last finger of a pinch does nothing else
        if (m_liveZoom != 1 || !m_livePan.isNull()) setView(m_zoom * m_liveZoom, m_pan * m_liveZoom + m_livePan);
        return;
    }
    if (e->type() == QEvent::TouchBegin && !at.isEmpty()) fingerDown(at[0]);
    else if (!at.isEmpty()) fingerMoved(at[0]);
    else if (m_act != Act::None) { m_last = e->points().first().position(); fingerUp(); }
}
// On a computer: left is a finger, right the marker, middle its eraser
void Canvas::mousePressEvent(QMouseEvent *e) { e->accept(); if (e->button() == Qt::LeftButton) fingerDown(e->position()); else penDown(e->position(), e->button() == Qt::MiddleButton); }
void Canvas::mouseMoveEvent(QMouseEvent *e) { if (m_byPen) penMoved(e->position()); else fingerMoved(e->position()); }
void Canvas::mouseReleaseEvent(QMouseEvent *) { if (m_byPen) penUp(); else fingerUp(); }
void Canvas::wheelEvent(QWheelEvent *e) {
    const double k = e->angleDelta().y() > 0 ? 1.2 : 1 / 1.2; const QPointF page = toPage(e->position());
    const double z = std::clamp(m_zoom * k, .1, 40.0);
    setView(z, e->position() - page * z);
}
