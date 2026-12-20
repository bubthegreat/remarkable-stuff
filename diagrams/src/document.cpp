#include "document.h"
#include "shapes.h"
#include <QRandomGenerator>
#include <QUuid>
#include <cmath>

// ---- File

static const char *emptyModel =
    "<mxGraphModel dx=\"800\" dy=\"1000\" grid=\"1\" gridSize=\"10\" guides=\"1\" tooltips=\"1\" connect=\"1\" arrows=\"1\" fold=\"1\" "
    "page=\"0\" pageScale=\"1\" pageWidth=\"850\" pageHeight=\"1100\" math=\"0\" shadow=\"0\">"
    "<root><mxCell id=\"0\"/><mxCell id=\"1\" parent=\"0\"/></root></mxGraphModel>";

static Node::Ptr newDiagram(const QString &name) {
    auto d = std::make_shared<Node>();
    d->name = "diagram";
    d->set("id", QUuid::createUuid().toString(QUuid::Id128).left(20));
    d->set("name", name);
    d->children.append(Node::parse(emptyModel));
    return d;
}

Document Document::blank() {
    Document d;
    d.m_file = std::make_shared<Node>();
    d.m_file->name = "mxfile";
    d.m_file->set("host", QString("remarkable-diagrams"));
    d.m_file->children.append(newDiagram("Page-1"));
    d.m_pages.append(d.m_file->children[0]->children[0]);
    d.rebuild();
    return d;
}

bool Document::load(const QByteArray &data, QString *error) {
    QString why;
    auto file = Node::parse(data, &why);
    if (!file) { if (error) *error = "This is not a draw.io file (" + why + ")"; return false; }
    if (file->name == u"mxGraphModel") {                       // a bare page
        auto wrapped = blank().m_file;
        wrapped->children[0]->children = {file};
        file = wrapped;
    }
    if (file->name != u"mxfile") { if (error) *error = "This is not a draw.io file"; return false; }
    QList<Node::Ptr> pages;
    for (auto &d : file->children) {
        if (d->name != u"diagram") continue;
        auto model = d->child(u"mxGraphModel");
        if (!model && !d->text.trimmed().isEmpty()) {          // packed
            QString xml = unpack(d->text);
            if (xml.isEmpty() && d->text.trimmed().startsWith('<')) xml = d->text;
            model = Node::parse(xml.toUtf8());
            if (model && model->name == u"mxGraphModel") { d->text.clear(); d->children = {model}; }
        }
        if (!model && d->text.trimmed().isEmpty() && d->children.isEmpty()) d->children = {model = Node::parse(emptyModel)};
        if (!model || model->name != u"mxGraphModel" || !model->child(u"root")) { if (error) *error = "Page \"" + d->attr(u"name") + "\" cannot be read"; return false; }
        pages.append(model);
    }
    if (pages.isEmpty()) { if (error) *error = "The file has no pages"; return false; }
    file->remove(u"compressed");                               // it is written unpacked
    m_file = file; m_pages = pages; m_page = 0; m_undo.clear(); m_redo.clear();
    rebuild();
    return true;
}

QByteArray Document::save() const { return m_file->toXml() + "\n"; }

static Node::Ptr diagramOf(const Node::Ptr &file, const Node::Ptr &model) {
    for (auto &d : file->children) if (d->children.contains(model)) return d;
    return {};
}
QString Document::pageName(int i) const {
    auto d = m_pages.value(i) ? diagramOf(m_file, m_pages[i]) : Node::Ptr();
    return d ? d->attr(u"name", QString("Page %1").arg(i + 1)) : QString();
}
void Document::setPageName(int i, const QString &name) {
    if (auto d = m_pages.value(i) ? diagramOf(m_file, m_pages[i]) : Node::Ptr(); d && !name.trimmed().isEmpty()) d->set("name", name.trimmed());
}
void Document::showPage(int i) { if (i >= 0 && i < m_pages.size()) { m_page = i; rebuild(); } }
void Document::addPage() {
    m_file->children.append(newDiagram(QString("Page-%1").arg(m_pages.size() + 1)));
    m_pages.append(m_file->children.last()->children[0]);
    showPage(m_pages.size() - 1);
}

// ---- From XML to cells

static QPointF point(const Node::Ptr &n) { return n ? QPointF(n->number(u"x"), n->number(u"y")) : QPointF(); }
static Node::Ptr geometry(const Cell &c) { return c.node->child(u"mxGeometry"); }
static Node::Ptr named(const Node::Ptr &geometry, QStringView as) {
    if (geometry) for (auto &c : geometry->children) if (c->attr(u"as") == as) return c;
    return {};
}

static QRectF rotatedBox(const Cell &c) {
    const double turn = c.style->number("rotation", 0);
    if (!turn) return c.rect;
    QTransform t; t.translate(c.rect.center().x(), c.rect.center().y()); t.rotate(turn); t.translate(-c.rect.center().x(), -c.rect.center().y());
    return t.mapRect(c.rect);
}
static bool contains(const Cell &c, QPointF p, double slack) {
    const QPointF m = c.rect.center();
    QTransform t; t.translate(m.x(), m.y()); t.rotate(-c.style->number("rotation", 0)); t.translate(-m.x(), -m.y());
    return c.rect.adjusted(-slack, -slack, slack, slack).contains(t.map(p));
}

void Document::rebuild() {
    m_cells.clear(); m_index.clear(); m_revision++;
    auto r = root();
    if (!r) return;
    QHash<QString, QList<Cell>> children;
    QList<QString> tops;
    QSet<QString> ids;
    for (auto &n : r->children) {
        Cell c;
        c.holder = n;
        c.node = n->name == u"mxCell" ? n : n->child(u"mxCell");
        if (!c.node) continue;
        c.id = n->attr(u"id");
        if (ids.contains(c.id)) continue;
        ids.insert(c.id);
        c.parent = c.node->attr(u"parent");
        c.label = n == c.node ? n->attr(u"value") : n->attr(u"label");
        c.vertex = c.node->attr(u"vertex") == u"1"; c.edge = c.node->attr(u"edge") == u"1";
        c.source = c.node->attr(u"source"); c.target = c.node->attr(u"target");
        c.styleText = c.node->attr(u"style");
        c.style = Style::of(c.styleText, c.edge);
        c.visible = c.node->attr(u"visible") != u"0";
        c.ink = c.vertex && c.style->flag("ink") && c.style->shape.startsWith("stencil(");
        if (!c.node->has(u"parent")) tops.append(c.id);
        children[c.parent].append(c);
    }
    // parents before their children, children in file order; a loop in the parents is simply never reached
    QList<QString> stack;
    std::function<void(const QString &, int, int)> add = [&](const QString &id, int parentIndex, int depth) {
        if (depth > 100) return;
        auto list = children.take(id);
        for (Cell &c : list) {
            if (parentIndex < 0 && c.node->has(u"parent")) continue;
            c.parentIndex = parentIndex;
            if (parentIndex >= 0) {
                const Cell &p = m_cells[parentIndex];
                c.visible = c.visible && p.visible && p.node->attr(u"collapsed") != u"1";
            }
            const int at = m_cells.size();
            m_index.insert(c.id, at);
            m_cells.append(c);
            add(c.id, at, depth + 1);
        }
    };
    add(QString(), -1, 0);

    // Shapes first, then connectors between them, then what hangs on connectors
    auto place = [&](Cell &c) {
        auto g = geometry(c);
        if (!g) return;
        const QSizeF size(std::max(0.0, g->number(u"width")), std::max(0.0, g->number(u"height")));
        const QPointF at = point(g);
        const Cell *p = c.parentIndex >= 0 ? &m_cells[c.parentIndex] : nullptr;
        if (g->attr(u"relative") == u"1" && p && (p->vertex || p->edge)) {
            const QPointF offset = point(named(g, u"offset"));
            if (p->edge) c.rect = QRectF(pointOnRoute(p->route, at.x(), at.y()) + offset, size);
            else c.rect = QRectF(p->rect.topLeft() + QPointF(at.x() * p->rect.width(), at.y() * p->rect.height()) + offset, size);
        } else c.rect = QRectF((p ? p->rect.topLeft() : QPointF()) + at, size);
    };
    auto onEdge = [&](const Cell &c) { for (int i = c.parentIndex; i >= 0; i = m_cells[i].parentIndex) if (m_cells[i].edge) return true; return false; };
    for (Cell &c : m_cells) if (c.vertex && !onEdge(c)) place(c);
    for (Cell &c : m_cells) if (c.edge) routeEdge(c);
    for (Cell &c : m_cells) if (c.vertex && onEdge(c)) place(c);
}

void Document::routeEdge(Cell &c) const {
    auto g = geometry(c);
    const QPointF from0 = origin(c.parent);
    auto end = [&](const QString &id, const char *side, QStringView loose) {
        End e;
        const Cell *s = find(id);
        for (int hops = 0; s && !s->visible && s->parentIndex >= 0 && hops < 100; hops++) s = &m_cells[s->parentIndex];   // inside a folded group
        if (s && s->vertex) {
            e.rect = rotatedBox(*s); e.outline = shapeOutline(*s->style, s->rect);
            for (const char *d : {"north", "south", "east", "west"}) if (s->style->value("portConstraint").contains(d)) e.only += d;
            const QString x = QString(side) + "X", y = QString(side) + "Y";
            if (c.style->has(x) && c.style->has(y)) {
                QPointF p(s->rect.left() + c.style->number(x, .5) * s->rect.width(), s->rect.top() + c.style->number(y, .5) * s->rect.height());
                p += QPointF(c.style->number(QString(side) + "Dx", 0), c.style->number(QString(side) + "Dy", 0));
                const QPointF m = s->rect.center();
                if (c.style->flag(QString(side) + "Perimeter", true) && !QLineF(m, p).isNull() && s->style->shape != "rectangle" && !s->style->shape.startsWith("mxgraph."))
                    p = leave(e.outline, m, m + (p - m) * 100);     // on the border, in that direction
                if (const double turn = s->style->number("rotation", 0)) { QLineF l(s->rect.center(), p); l.setAngle(l.angle() - turn); p = l.p2(); }
                e.fixed = p;
            }
        } else if (s && s->edge && s != &c && !s->route.isEmpty()) e.point = pointOnRoute(s->route, 0);
        else e.point = from0 + point(named(g, loose));
        return e;
    };
    QList<QPointF> via;
    if (auto a = named(g, u"points")) for (auto &p : a->children) if (p->name == u"mxPoint") via.append(from0 + point(p));
    c.route = route(*c.style, end(c.source, "exit", u"sourcePoint"), end(c.target, "entry", u"targetPoint"), via);
    if (!c.route.isEmpty()) c.rect = c.route.boundingRect();
}

QList<QPolygonF> Document::routesIf(const QHash<QString, QRectF> &places) {
    const auto kept = m_cells;
    QSet<QString> moved;
    for (auto it = places.begin(); it != places.end(); ++it) {
        auto at = m_index.find(it.key());
        if (at == m_index.end()) continue;
        moved.insert(it.key());
        const QRectF from = kept[*at].rect;
        m_cells[*at].rect = *it;
        if (from.size() == it->size())                         // what is inside moves along
            for (auto &c : m_cells) if (c.vertex && within(c.id, {it.key()})) { c.rect.translate(it->topLeft() - from.topLeft()); moved.insert(c.id); }
    }
    QList<QPolygonF> out;
    for (auto &c : m_cells) if (c.edge && c.visible && (moved.contains(c.source) || moved.contains(c.target))) { routeEdge(c); out.append(c.route); }
    m_cells = kept;
    return out;
}

const Cell *Document::find(const QString &id) const {
    auto it = m_index.find(id);
    return it == m_index.end() ? nullptr : &m_cells[*it];
}
QPointF Document::origin(const QString &parent) const {
    const Cell *p = find(parent);
    return p && p->vertex ? p->rect.topLeft() : QPointF();
}

QRectF Document::bounds() const {
    QRectF all;
    for (auto &c : m_cells) {
        if (!c.visible || !(c.vertex || c.edge)) continue;
        QRectF r = c.vertex ? rotatedBox(c) : c.rect;
        if (c.vertex && c.style->value("verticalLabelPosition") == "bottom" && !c.label.isEmpty()) r.adjust(0, 0, 0, 20);
        all = all.isNull() ? r : QRectF(QPointF(std::min(all.left(), r.left()), std::min(all.top(), r.top())), QPointF(std::max(all.right(), r.right()), std::max(all.bottom(), r.bottom())));
    }
    return all;
}
QColor Document::background() const { return model() ? Style::parseColor(model()->attr(u"background"), Qt::white) : QColor(Qt::white); }

// ---- What is where

static bool isLabel(const Cell &c) { return c.style->shape == "edgeLabel" || c.styleText.startsWith("edgeLabel"); }

const Cell *Document::shapeAt(QPointF p, double slack, const QSet<QString> &except) const {
    for (int pass = 0; pass < (slack > 0 ? 2 : 1); pass++)     // an exact hit wins over a near one
        for (int i = m_cells.size() - 1; i >= 0; i--) {
            const Cell *c = &m_cells[i];
            if (!c->isShape() || !c->visible || isLabel(*c) || except.contains(c->id) || within(c->id, except)) continue;
            double grow = pass ? slack : 0;
            if (pass && isContainer(*c)) continue;
            if (!contains(*c, p, grow)) continue;
            while (c->style->flag("part") && c->parentIndex >= 0 && m_cells[c->parentIndex].vertex) c = &m_cells[c->parentIndex];
            return c;
        }
    return nullptr;
}
const Cell *Document::edgeAt(QPointF p, double slack) const {
    const Cell *best = nullptr; double least = slack;
    for (auto &c : m_cells) {
        if (!c.edge || !c.visible || c.route.size() < 2) continue;
        const double d = nearestOnRoute(c.route, p).distance;
        if (d <= least) { best = &c; least = d; }
    }
    return best;
}
const Cell *Document::inkAt(QPointF p, double slack) const {
    for (int i = m_cells.size() - 1; i >= 0; i--) {
        const Cell &c = m_cells[i];
        if (!c.ink || !c.visible || !c.rect.adjusted(-slack, -slack, slack, slack).contains(p)) continue;
        for (auto &s : strokes(c)) if (nearestOnRoute(s.points, p).distance <= slack) return &c;
    }
    return nullptr;
}
bool Document::isContainer(const Cell &c) {
    return c.isShape() && (c.style->flag("container", c.style->shape == "swimlane") || c.style->shape.startsWith("mxgraph.aws4.group"));
}
bool Document::within(const QString &id, const QSet<QString> &ancestors) const {
    if (ancestors.isEmpty()) return false;
    const Cell *c = find(id);
    for (int i = c ? c->parentIndex : -1; i >= 0; i = m_cells[i].parentIndex) if (ancestors.contains(m_cells[i].id)) return true;
    return false;
}
QString Document::firstLayer() const {
    for (auto &c : m_cells) if (c.parentIndex >= 0 && m_cells[c.parentIndex].parentIndex < 0 && !c.vertex && !c.edge && c.visible) return c.id;
    return m_cells.isEmpty() ? "1" : m_cells.first().id;
}
QString Document::containerAt(QPointF p, const QSet<QString> &except) const {
    for (int i = m_cells.size() - 1; i >= 0; i--) {
        const Cell &c = m_cells[i];
        if (isContainer(c) && c.visible && c.node->attr(u"collapsed") != u"1" && contains(c, p, 0) && !except.contains(c.id) && !within(c.id, except)) return c.id;
    }
    return firstLayer();
}

// ---- Changes

void Document::addStep(Step s) {
    s.id = ++m_steps; s.page = m_page;
    m_undo.append(s);
    if (m_undo.size() > 60) m_undo.removeFirst();
    m_redo.clear();
}
void Document::begin() { if (m_depth++ == 0) addStep({0, 0, model()->copy(), {}, {}, {}}); }
void Document::end() { if (--m_depth == 0) rebuild(); }

Document::Step Document::goBack(Step s, bool forward) {
    auto page = m_pages[s.page];
    if (s.cell.isEmpty()) {
        auto now = page->copy();
        page->attrs = s.model->attrs; page->children = s.model->children;
        s.model = now;
    } else if (auto r = page->child(u"root")) {
        const Node::Ptr &wanted = forward ? s.after : s.before;
        qsizetype at = 0;
        while (at < r->children.size() && r->children[at]->attr(u"id") != s.cell) at++;
        if (at < r->children.size()) { if (wanted) r->children[at] = wanted->copy(); else r->children.removeAt(at); }
        else if (wanted) r->children.append(wanted->copy());
    }
    showPage(s.page);
    return s;
}
void Document::undo() { if (!m_undo.isEmpty()) m_redo.append(goBack(m_undo.takeLast(), false)); }
void Document::redo() { if (!m_redo.isEmpty()) m_undo.append(goBack(m_redo.takeLast(), true)); }
void Document::takeBack() { if (!m_undo.isEmpty()) goBack(m_undo.takeLast(), false); }

QString Document::newId() const {
    static const char letters[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789";
    QString id = "rm-";
    for (int i = 0; i < 16; i++) id += QLatin1Char(letters[QRandomGenerator::global()->bounded(62)]);
    return id;
}
Node::Ptr Document::newCell(const QString &parent) {
    auto n = root()->add("mxCell");
    n->set("id", newId());
    n->set("parent", parent);
    return n;
}

static Node::Ptr makeGeometry(const Node::Ptr &cell) {
    auto g = cell->child(u"mxGeometry");
    if (!g) { g = cell->add("mxGeometry"); g->set("as", QString("geometry")); }
    return g;
}
static void setPoint(const Node::Ptr &g, const QString &as, QPointF p) {
    auto n = named(g, as);
    if (!n) { n = g->add("mxPoint"); n->set("as", as); }
    n->set("x", p.x()); n->set("y", p.y());
}

// Writes a place on the page into the geometry, whatever its coordinates are relative to
void Document::setRect(Cell &c, const QRectF &r) {
    auto g = makeGeometry(c.node);
    const Cell *p = find(c.parent);
    if (g->attr(u"relative") == u"1" && p && (p->vertex || p->edge)) {
        const QPointF at = point(g);
        const QPointF base = p->edge ? pointOnRoute(p->route, at.x(), at.y()) : p->rect.topLeft() + QPointF(at.x() * p->rect.width(), at.y() * p->rect.height());
        setPoint(g, "offset", r.topLeft() - base);
    } else {
        const QPointF at = r.topLeft() - origin(c.parent);
        g->set("x", at.x()); g->set("y", at.y());
    }
    g->set("width", r.width()); g->set("height", r.height());
    c.rect = r;
}

void Document::setParent(Cell &c, const QString &parent) {
    if (c.parent == parent) return;
    c.node->set("parent", parent);
    c.parent = parent;
    auto r = root();                                           // in front of its new siblings
    r->children.removeOne(c.holder);
    r->children.append(c.holder);
}

QString Document::commonParent(const QString &a, const QString &b) const {
    QSet<QString> up;
    const Cell *c = find(a);
    for (int i = c ? c->parentIndex : -1; i >= 0; i = m_cells[i].parentIndex) up.insert(m_cells[i].id);
    c = find(b);
    for (int i = c ? c->parentIndex : -1; i >= 0; i = m_cells[i].parentIndex)
        if (up.contains(m_cells[i].id) && m_cells[i].parentIndex >= 0) return m_cells[i].id;
    return firstLayer();
}

QString Document::addShape(const QString &style, const QRectF &rect, const QString &label) {
    const QString parent = containerAt(rect.center());
    begin();
    auto n = newCell(parent);
    n->set("value", label); n->set("style", style); n->set("vertex", QString("1"));
    const QPointF at = rect.topLeft() - origin(parent);
    auto g = makeGeometry(n);
    g->attrs.prepend({"height", numberText(rect.height())}); g->attrs.prepend({"width", numberText(rect.width())});
    g->attrs.prepend({"y", numberText(at.y())}); g->attrs.prepend({"x", numberText(at.x())});
    const QString id = n->attr(u"id");
    end();
    return id;
}

// Bends and loose ends of a connector are in the coordinates of its parent
static void shiftPoints(const Node::Ptr &geometry, QPointF by) {
    if (!geometry) return;
    for (auto &n : geometry->children) {
        if (n->name == u"mxPoint" && n->attr(u"as") != u"offset") { n->set("x", n->number(u"x") + by.x()); n->set("y", n->number(u"y") + by.y()); }
        if (n->attr(u"as") == u"points") for (auto &p : n->children) { p->set("x", p->number(u"x") + by.x()); p->set("y", p->number(u"y") + by.y()); }
    }
}

QString Document::group(const QSet<QString> &ids) {
    const Cell *first = nullptr;
    for (auto &c : m_cells) if (ids.contains(c.id) && c.vertex) { first = &c; break; }
    if (!first) return {};
    const QString parent = first->parent;
    QSet<QString> in;                                          // the shapes with that parent, and connectors between them
    QRectF box;
    for (auto &c : m_cells) if (ids.contains(c.id) && c.vertex && c.parent == parent) { in.insert(c.id); box = box.isNull() ? c.rect : box.united(c.rect); }
    for (auto &c : m_cells) if (c.edge && c.parent == parent && (ids.contains(c.id) || (in.contains(c.source) && in.contains(c.target)))) in.insert(c.id);
    const QString id = addShape("group;", box, "");
    begin();
    Cell &g = m_cells[m_index[id]];
    setParent(g, parent);
    setRect(g, box);
    for (auto &m : m_cells) {                                  // in their order, in front of the group
        if (!in.contains(m.id)) continue;
        const QRectF at = m.rect;
        setParent(m, id);
        if (m.vertex) setRect(m, at); else shiftPoints(m.node->child(u"mxGeometry"), origin(parent) - box.topLeft());
    }
    end();
    mergeSteps();
    return id;
}

QSet<QString> Document::ungroup(const QString &id) {
    const Cell *g = find(id);
    if (!g || !isGroup(*g)) return {};
    const QString parent = g->parent;
    const QPointF from = g->rect.topLeft() - origin(parent);
    QSet<QString> out;
    begin();
    for (auto &c : m_cells) if (c.parent == id) {
        Cell &m = m_cells[m_index[c.id]];
        const QRectF at = m.rect;
        setParent(m, parent);
        if (m.vertex) setRect(m, at); else shiftPoints(m.node->child(u"mxGeometry"), from);
        out.insert(c.id);
    }
    root()->children.removeIf([&](const Node::Ptr &n) { return n->attr(u"id") == id; });
    end();
    return out;
}

QString Document::addGroup(const QRectF &rect) {
    const QString parent = containerAt(rect.center());
    QList<QString> inside;
    for (auto &c : m_cells) if (c.vertex && c.visible && c.parent == parent && rect.contains(c.rect)) inside.append(c.id);
    const QString id = addShape("rounded=1;arcSize=4;whiteSpace=wrap;html=1;container=1;collapsible=0;recursiveResize=0;fillColor=none;verticalAlign=top;", rect, "");
    raise({id}, false);
    begin();
    for (auto &i : inside) {
        Cell &c = m_cells[m_index[i]];
        const QRectF at = c.rect;
        setParent(c, id);
        setRect(c, at);
    }
    end();
    mergeSteps(); mergeSteps();
    return id;
}

// Which side of the shape an end is on, the way draw.io stores it: exitX/Y for the source, entryX/Y for the target
static QString withSide(QString text, const QString &end, int side) {
    for (const char *k : {"X", "Y", "Dx", "Dy", "Perimeter"}) text = Style::with(text, end + k, {});
    if (side < 0 || side > 3) return text;
    static const char *x[4] = {"0.5", "1", "0.5", "0"}, *y[4] = {"0", "0.5", "1", "0.5"};
    text = Style::with(text, end + "X", x[side]); text = Style::with(text, end + "Y", y[side]);
    text = Style::with(text, end + "Dx", "0"); return Style::with(text, end + "Dy", "0");
}

QString Document::connect(const QString &from, const QString &to, const QString &style, int fromSide, int toSide, QPointF fromPoint, QPointF toPoint) {
    if ((!from.isEmpty() && !find(from)) || (!to.isEmpty() && !find(to)) || (from.isEmpty() && to.isEmpty() && QLineF(fromPoint, toPoint).length() < 1)) return {};
    const QString parent = !from.isEmpty() && !to.isEmpty() ? commonParent(from, to) : firstLayer();
    QString text = style;
    if (fromSide >= 0) text = withSide(text, "exit", fromSide);
    if (toSide >= 0) text = withSide(text, "entry", toSide);
    begin();
    auto n = newCell(parent);
    n->set("value", QString()); n->set("style", text); n->set("edge", QString("1"));
    if (!from.isEmpty()) n->set("source", from);
    if (!to.isEmpty()) n->set("target", to);
    auto g = makeGeometry(n);
    g->attrs.prepend({"relative", "1"});
    if (from.isEmpty()) setPoint(g, "sourcePoint", fromPoint - origin(parent));
    if (to.isEmpty()) setPoint(g, "targetPoint", toPoint - origin(parent));
    const QString id = n->attr(u"id");
    end();
    return id;
}

void Document::reconnect(const QString &edge, bool sourceEnd, const QString &to, int side, QPointF point) {
    const Cell *e = find(edge);
    if (!e || !e->edge || (!to.isEmpty() && (!find(to) || to == edge))) return;
    begin();
    Cell &c = m_cells[m_index[edge]];
    const QString which = sourceEnd ? "source" : "target";
    c.styleText = withSide(c.styleText, sourceEnd ? "exit" : "entry", to.isEmpty() ? -1 : side);
    c.node->set("style", c.styleText);
    // The parent stays: draw.io does not need it to hold both ends, and the bends are in its coordinates
    if (to.isEmpty()) { c.node->remove(which); setPoint(makeGeometry(c.node), which + "Point", point - origin(c.parent)); }
    else c.node->set(which, to);
    end();
}

void Document::move(const QSet<QString> &ids, QPointF by) {
    if (ids.isEmpty() || (std::abs(by.x()) < .001 && std::abs(by.y()) < .001)) return;
    begin();
    QSet<QString> moved;                                       // everything that ends up elsewhere
    for (auto &c : m_cells) if (ids.contains(c.id) || within(c.id, ids)) moved.insert(c.id);
    // Corners and loose ends of connectors that move along
    for (auto &c : m_cells) {
        if (!c.edge || within(c.id, ids)) continue;
        const bool whole = (c.source.isEmpty() ? ids.contains(c.id) : moved.contains(c.source)) && (c.target.isEmpty() ? ids.contains(c.id) : moved.contains(c.target));
        if (auto g = geometry(c)) for (auto &n : g->children) {
            const QString as = n->attr(u"as");
            const bool loose = ids.contains(c.id) && ((as == "sourcePoint" && c.source.isEmpty()) || (as == "targetPoint" && c.target.isEmpty()));
            if (loose) { n->set("x", n->number(u"x") + by.x()); n->set("y", n->number(u"y") + by.y()); }
            if (as == "points" && whole) for (auto &p : n->children) { p->set("x", p->number(u"x") + by.x()); p->set("y", p->number(u"y") + by.y()); }
        }
    }
    QList<std::pair<QString, QString>> joins;
    for (auto &c : m_cells) {
        if (!c.vertex || !ids.contains(c.id) || within(c.id, ids)) continue;
        const QRectF to = c.rect.translated(by);
        const Cell *p = find(c.parent);
        const bool free = !p || !(p->vertex || p->edge) || isContainer(*p);   // not a part of another shape
        if (free && !isLabel(c)) joins.append({c.id, containerAt(to.center(), ids)});
        setRect(c, to);
    }
    for (auto &[id, parent] : joins) {
        Cell &c = m_cells[m_index[id]];
        if (c.parent == parent) continue;
        const QRectF at = c.rect;
        setParent(c, parent);
        if (auto g = geometry(c)) g->remove(u"relative");
        setRect(c, at);
    }
    end();
}

// Handwriting keeps its size when its shape is resized, and its place in proportion. It shrinks only as much
// as it must to stay inside.
void Document::fitInk(const QString &owner, const QRectF &a, const QRectF &b) {
    if (a.isEmpty()) return;
    QList<Cell *> sorted[2];                                   // beside the shape, inside it
    for (auto &c : m_cells) if (c.ink && c.parent == owner) sorted[a.adjusted(-1, -1, 1, 1).contains(c.rect)].append(&c);
    for (const bool inside : {true, false}) {                  // each as one piece, however many cells it is in
        const auto &cells = sorted[inside];
        if (cells.isEmpty()) continue;
        QRectF all = cells[0]->rect;
        for (Cell *c : cells) all = all.united(c->rect);
        double k = 1;
        if (inside) k = std::min({1.0, b.width() / std::max(1.0, all.width()), b.height() / std::max(1.0, all.height())});
        const QPointF m((all.center().x() - a.left()) / a.width(), (all.center().y() - a.top()) / a.height());
        QRectF r(0, 0, all.width() * k, all.height() * k);
        // what was written beside or below the shape keeps its distance to that side
        auto along = [](double share, double from, double size, double oldSize) {
            return share > 1 ? from + size + (share - 1) * oldSize : share < 0 ? from + share * oldSize : from + share * size;
        };
        r.moveCenter({along(m.x(), b.left(), b.width(), a.width()), along(m.y(), b.top(), b.height(), a.height())});
        if (inside) {
            r.moveLeft(std::clamp(r.left(), b.left(), std::max(b.left(), b.right() - r.width())));
            r.moveTop(std::clamp(r.top(), b.top(), std::max(b.top(), b.bottom() - r.height())));
        }
        for (Cell *c : cells) setRect(*c, QRectF(r.topLeft() + (c->rect.topLeft() - all.topLeft()) * k, c->rect.size() * k));
    }
}

void Document::resize(const QString &id, const QRectF &to) {
    auto it = m_index.find(id);
    if (it == m_index.end()) return;
    begin();
    Cell &c = m_cells[*it];
    const QRectF from = c.rect;
    QList<std::pair<int, QRectF>> kept;                        // the contents of a group stay where they are
    const bool group = isContainer(c) || !c.style->flag("recursiveResize", true);
    for (int i = 0; i < m_cells.size(); i++) if (m_cells[i].vertex && m_cells[i].parentIndex == *it && !m_cells[i].ink) kept.append({i, m_cells[i].rect});
    const QRectF target = to.normalized();
    auto g = makeGeometry(c.node);
    setRect(c, target);
    for (auto &[i, r] : kept) {
        Cell &k = m_cells[i];
        auto kg = geometry(k);
        if (kg && kg->attr(u"relative") == u"1") continue;
        if (group) setRect(k, r);
        else if (!from.isEmpty()) setRect(k, QRectF(target.left() + (r.left() - from.left()) / from.width() * target.width(), target.top() + (r.top() - from.top()) / from.height() * target.height(),
                                                    r.width() / from.width() * target.width(), r.height() / from.height() * target.height()));
    }
    fitInk(id, from, target);
    end();
}

void Document::remove(const QSet<QString> &ids) {
    QSet<QString> gone;
    for (auto &c : m_cells) if ((c.vertex || c.edge) && (ids.contains(c.id) || within(c.id, ids))) gone.insert(c.id);
    if (gone.isEmpty()) return;
    for (auto &c : m_cells) if (c.edge && (gone.contains(c.source) || gone.contains(c.target))) gone.insert(c.id);   // no loose ends
    for (auto &c : m_cells) if (within(c.id, gone)) gone.insert(c.id);
    begin();
    root()->children.removeIf([&](const Node::Ptr &n) { return gone.contains(n->attr(u"id")); });
    end();
}

QSet<QString> Document::duplicate(const QSet<QString> &ids, QPointF by) {
    QHash<QString, QString> names;
    QList<const Cell *> all;
    for (auto &c : m_cells) if ((c.vertex || c.edge) && (ids.contains(c.id) || within(c.id, ids))) all.append(&c);
    // connectors between copied shapes are copied too
    for (auto &c : m_cells) {
        auto in = [&](const QString &id) { return ids.contains(id) || within(id, ids); };
        if (c.edge && !all.contains(&c) && in(c.source) && in(c.target)) all.append(&c);
    }
    if (all.isEmpty()) return {};
    begin();
    for (auto c : all) names.insert(c->id, newId());
    QSet<QString> tops;
    for (auto c : all) {
        auto n = c->holder->copy();
        auto cell = n->name == u"mxCell" ? n : n->child(u"mxCell");
        n->set("id", names[c->id]);
        for (const QString &k : {QString("parent"), QString("source"), QString("target")})
            if (names.contains(cell->attr(k))) cell->set(k, names[cell->attr(k)]);
        if (!names.contains(c->parent)) {
            tops.insert(names[c->id]);
            if (auto g = cell->child(u"mxGeometry")) {
                if (c->vertex && g->attr(u"relative") != u"1") { g->set("x", g->number(u"x") + by.x()); g->set("y", g->number(u"y") + by.y()); }
                if (c->edge) for (auto &p : g->children) {
                    if (p->name == u"mxPoint") { p->set("x", p->number(u"x") + by.x()); p->set("y", p->number(u"y") + by.y()); }
                    for (auto &q : p->children) { q->set("x", q->number(u"x") + by.x()); q->set("y", q->number(u"y") + by.y()); }
                }
            }
        }
        root()->children.append(n);
    }
    end();
    return tops;
}

void Document::setLabel(const QString &id, const QString &plain) {
    const Cell *c = find(id);
    if (!c || plainLabel(*c->style, c->label) == plain) return;
    begin();
    c->holder->set(c->holder == c->node ? "value" : "label", labelFromPlain(*c->style, plain));
    end();
}
void Document::setStyle(const QSet<QString> &ids, const QString &key, const QString &value) {
    begin();
    for (auto &c : m_cells) if (ids.contains(c.id)) { c.styleText = Style::with(c.styleText, key, value); c.node->set("style", c.styleText); }
    end();
}
void Document::raise(const QSet<QString> &ids, bool front) {
    begin();
    auto r = root();
    QList<Node::Ptr> picked;
    for (auto &n : r->children) if (ids.contains(n->attr(u"id"))) picked.append(n);
    r->children.removeIf([&](const Node::Ptr &n) { return picked.contains(n); });
    if (front) r->children.append(picked);
    else {                                                     // behind every shape, but after the layers
        int at = 0;
        for (int i = 0; i < r->children.size(); i++) {
            auto n = r->children[i]; auto cell = n->name == u"mxCell" ? n : n->child(u"mxCell");
            if (cell && cell->attr(u"vertex") != u"1" && cell->attr(u"edge") != u"1") at = i + 1; else break;
        }
        for (int i = 0; i < picked.size(); i++) r->children.insert(at + i, picked[i]);
    }
    end();
}

bool Document::step(const QSet<QString> &ids, bool forward) {
    // Only things with the same parent have an order between them
    auto r = root();
    QList<std::pair<Node::Ptr, Node::Ptr>> moves;              // this one, to the other side of that one
    QList<const Cell *> picked;
    for (auto &c : m_cells) if (ids.contains(c.id) && (c.vertex || c.edge)) picked.append(&c);
    if (forward) std::reverse(picked.begin(), picked.end());   // the one that leads goes first
    for (const Cell *c : picked) {
        const Cell *next = nullptr;
        for (auto &k : m_cells) {
            if (k.parentIndex != c->parentIndex || !(k.vertex || k.edge) || !k.visible || ids.contains(k.id)) continue;
            const bool after = &k > c;
            const QRectF a = c->vertex ? rotatedBox(*c) : c->rect.adjusted(-1, -1, 1, 1), b = k.vertex ? rotatedBox(k) : k.rect.adjusted(-1, -1, 1, 1);
            if (after != forward || !a.intersects(b)) continue;
            next = &k;
            if (forward) break;                                // the nearest: the first after it, or the last before it
        }
        if (next) moves.append({c->holder, next->holder});
    }
    if (moves.isEmpty()) return false;
    begin();
    for (auto &[one, other] : moves) {
        r->children.removeOne(one);
        const qsizetype at = r->children.indexOf(other);
        r->children.insert(forward ? at + 1 : at, one);
    }
    end();
    return true;
}

static constexpr double seeThroughShare = .4;
bool Document::isSeeThrough(const Cell &c) {
    return c.isShape() && (!c.style->color("fillColor", Qt::white).isValid() || c.style->number("fillOpacity", 100) < 100);
}
void Document::setSeeThrough(const QSet<QString> &ids, bool on) {
    begin();
    for (auto &c : m_cells) {
        if (!ids.contains(c.id) || !c.isShape() || isSeeThrough(c) == on) continue;
        const QColor fill = c.style->color("fillColor", Qt::white);
        QString s = c.styleText;
        if (on && fill.rgb() == QColor(Qt::white).rgb()) s = Style::with(s, "fillColor", "none");
        else if (on) {                                         // a stronger colour that looks the same on white at 40 %
            auto strong = [](int v) { return std::clamp(int(std::lround(255 - (255 - v) / seeThroughShare)), 0, 255); };
            s = Style::with(s, "fillColor", QColor(strong(fill.red()), strong(fill.green()), strong(fill.blue())).name());
            s = Style::with(s, "fillOpacity", numberText(seeThroughShare * 100));
        } else if (!fill.isValid()) s = Style::with(s, "fillColor", "#ffffff");
        else {
            const double k = std::clamp(c.style->number("fillOpacity", 100) / 100, 0.0, 1.0);
            auto soft = [k](int v) { return int(std::lround(255 - (255 - v) * k)); };
            s = Style::with(s, "fillColor", QColor(soft(fill.red()), soft(fill.green()), soft(fill.blue())).name());
            s = Style::with(s, "fillOpacity", {});
        }
        c.styleText = s; c.node->set("style", s);
    }
    end();
}

// ---- Handwriting: a cell whose shape is a small drawing, the way draw.io stores freehand lines

Strokes Document::strokes(const Cell &c) {
    Strokes out;
    auto shape = Stencils::inlined(c.style->shape);
    auto layer = shape ? shape->child(u"foreground") : Node::Ptr();
    if (!layer) return out;
    const double sx = c.rect.width() / std::max(1e-6, shape->number(u"w", 100)), sy = c.rect.height() / std::max(1e-6, shape->number(u"h", 100));
    double width = c.style->number("strokeWidth", 1);
    for (auto &n : layer->children) {
        if (n->name == u"strokewidth") width = n->number(u"width", 1) * std::min(sx, sy);
        if (n->name != u"path") continue;
        Stroke s{{}, width};
        for (auto &p : n->children) if (p->name == u"move" || p->name == u"line") s.points << c.rect.topLeft() + QPointF(p->number(u"x") * sx, p->number(u"y") * sy);
        if (!s.points.isEmpty()) out.append(s);
    }
    return out;
}

void Document::setInk(Cell &c, const Strokes &strokes) {
    QRectF box;
    for (auto &s : strokes) {
        const QRectF b = s.points.boundingRect();
        box = box.isNull() && box.topLeft().isNull() ? b : QRectF(QPointF(std::min(box.left(), b.left()), std::min(box.top(), b.top())), QPointF(std::max(box.right(), b.right()), std::max(box.bottom(), b.bottom())));
    }
    box.setWidth(std::max(1.0, box.width())); box.setHeight(std::max(1.0, box.height()));
    box = QRectF(QPointF(std::floor(box.left() * 100) / 100, std::floor(box.top() * 100) / 100), box.size());
    // Written by hand: this runs while the marker is in use, and a stroke has many points
    QByteArray xml = "<shape w=\"" + numberText(box.width()).toLatin1() + "\" h=\"" + numberText(box.height()).toLatin1()
        + "\" aspect=\"variable\" strokewidth=\"inherit\"><foreground><linecap cap=\"round\"/><linejoin join=\"round\"/>";
    auto number = [&xml](double v) {                           // two decimals
        long n = std::lround(v * 100);
        if (n < 0) { xml += '-'; n = -n; }
        xml += QByteArray::number(qlonglong(n / 100));
        if (n % 100) { xml += '.'; xml += char('0' + n / 10 % 10); if (n % 10) xml += char('0' + n % 10); }
    };
    auto point = [&](const char *name, QPointF p) { xml += '<'; xml += name; xml += " x=\""; number(p.x() - box.left()); xml += "\" y=\""; number(p.y() - box.top()); xml += "\"/>"; };
    double width = -1;
    for (auto &[s, w] : strokes) {
        if (std::abs(w - width) > .004) { xml += "<strokewidth width=\""; number(w); xml += "\"/>"; width = w; }
        xml += "<path>";
        for (int i = 0; i < s.size(); i++) point(i ? "line" : "move", s[i]);
        if (s.size() == 1) point("line", s[0] + QPointF(.1, 0));                  // a dot
        xml += "</path><stroke/>";
    }
    xml += "</foreground></shape>";
    QString style = c.styleText.section(')', 1);               // what follows "shape=stencil(...)"
    c.styleText = "shape=stencil(" + pack(QString::fromLatin1(xml)) + ')' + style;
    c.node->set("style", c.styleText);
    c.style = Style::of(c.styleText, false);
    setRect(c, box);
}

QString Document::inkOf(const QString &owner) const {
    for (auto &c : m_cells) if (c.ink && c.parent == owner) return c.id;
    return {};
}

QString Document::write(const Strokes &added, const QString &owner, const QString &into, const QColor &colour) {
    if (added.isEmpty()) return {};
    QRectF all;
    for (auto &s : added) { const QRectF b = s.points.boundingRect().adjusted(0, 0, .01, .01); all = all.isNull() ? b : all.united(b); }
    const QPointF middle = all.center();
    if (auto it = m_index.find(into); it != m_index.end() && m_cells[*it].ink) {
        Cell &c = m_cells[*it];
        const auto before = c.holder->copy();
        setInk(c, strokes(c) + added);
        addStep({0, 0, {}, c.id, before, c.holder->copy()});
        m_revision++;
        return c.id;
    }
    const Cell *o = find(owner);
    Cell c;
    c.parent = o ? o->id : containerAt(middle);
    c.node = c.holder = newCell(c.parent);
    c.id = c.node->attr(u"id");
    c.vertex = c.ink = true;
    c.node->set("value", QString());
    // "part" makes draw.io treat it as a part of its shape too. "ink" is our own mark; draw.io keeps it.
    c.styleText = ")" + QString(";fillColor=none;strokeColor=%1;strokeWidth=%2;ink=1;connectable=0;editable=0;%3")
        .arg(colour.name(), numberText(added.first().width), o && o->vertex ? "part=1;resizable=0;rotatable=0;" : "");
    c.node->set("vertex", QString("1"));
    auto g = makeGeometry(c.node);
    if (o && o->edge) {
        g->set("relative", QString("1"));
        g->set("x", QString::number(nearestOnRoute(o->route, middle).position, 'f', 4));
    }
    setInk(c, added);
    addStep({0, 0, {}, c.id, {}, c.holder->copy()});
    // Into the list behind its parent's other content, where rebuild() would put it
    c.parentIndex = m_index.value(c.parent, -1);
    c.visible = c.parentIndex < 0 || m_cells[c.parentIndex].visible;
    qsizetype at = c.parentIndex + 1;
    while (at < m_cells.size() && m_cells[at].parentIndex >= c.parentIndex) at++;
    for (auto &k : m_cells) if (k.parentIndex >= at) k.parentIndex++;
    for (auto &i : m_index) if (i >= at) i++;
    m_cells.insert(at, c);
    m_index.insert(c.id, at);
    m_revision++;
    return c.id;
}

bool Document::eraseInk(const QPolygonF &along, double radius, QRectF *where) {
    QList<std::pair<int, Strokes>> changed;
    const QRectF area = along.boundingRect().adjusted(-radius, -radius, radius, radius);
    for (int i = 0; i < m_cells.size(); i++) {
        const Cell &c = m_cells[i];
        if (!c.ink || !c.visible || !c.rect.adjusted(-1, -1, 1, 1).intersects(area)) continue;
        const Strokes before = strokes(c);
        Strokes left;
        for (auto &s : before) {
            bool hit = false;
            for (int k = 0; k < along.size() && !hit; k++) {
                const QPolygonF &line = s.points;
                hit = nearestOnRoute(line, along[k]).distance <= radius;
                for (int m = 1; m < line.size() && k && !hit; m++) hit = QLineF(line[m - 1], line[m]).intersects(QLineF(along[k - 1], along[k]), nullptr) == QLineF::BoundedIntersection;
            }
            if (!hit) left.append(s);
        }
        if (left.size() != before.size()) { changed.append({i, left}); if (where) *where = where->isNull() ? c.rect : where->united(c.rect); }
    }
    if (changed.isEmpty()) return false;
    begin();
    for (auto &[i, left] : changed) {
        if (left.isEmpty()) root()->children.removeOne(m_cells[i].holder);
        else setInk(m_cells[i], left);
    }
    end();
    return true;
}
