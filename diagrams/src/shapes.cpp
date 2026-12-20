#include "shapes.h"
#include <QAbstractTextDocumentLayout>
#include <QCache>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QTextDocument>
#include <QTextOption>
#include <cmath>

namespace Stencils {
static QJsonObject &all() { static QJsonObject o; return o; }
void load(const QByteArray &json) { all() = QJsonDocument::fromJson(json).object(); }

static Node::Ptr parsed(const QString &key, const std::function<QString()> &xml) {
    static QCache<QString, Node::Ptr> cache(500);
    if (auto hit = cache.object(key)) return *hit;
    Node::Ptr node;
    if (QString text = xml(); !text.isEmpty()) node = Node::parse(text.toUtf8());
    if (node && node->name != u"shape") node.reset();
    cache.insert(key, new Node::Ptr(node));
    return node;
}
Node::Ptr find(const QString &name) {
    return parsed("name:" + name, [&] { return all().value(name.toLower()).toString(); });
}
Node::Ptr inlined(const QString &shape) {
    if (!shape.startsWith("stencil(") || !shape.endsWith(')')) return {};
    return parsed(shape, [&] { return unpack(shape.mid(8, shape.size() - 9)); });
}
}

// SVG's elliptical arc as cubic curves (SVG 1.1, appendix F.6)
void svgArc(QPainterPath &path, double rx, double ry, double turn, bool large, bool sweep, QPointF to) {
    QPointF from = path.currentPosition();
    rx = std::abs(rx); ry = std::abs(ry);
    if (rx < 1e-9 || ry < 1e-9 || from == to) { path.lineTo(to); return; }
    const double phi = turn * M_PI / 180, c = std::cos(phi), s = std::sin(phi);
    const double dx = (from.x() - to.x()) / 2, dy = (from.y() - to.y()) / 2;
    const double x = c * dx + s * dy, y = -s * dx + c * dy;
    const double grow = x * x / (rx * rx) + y * y / (ry * ry);
    if (grow > 1) { rx *= std::sqrt(grow); ry *= std::sqrt(grow); }
    const double below = rx * rx * y * y + ry * ry * x * x;
    double k = std::sqrt(std::max(0.0, (rx * rx * ry * ry - below) / below));
    if (large == sweep) k = -k;
    const double cx = k * rx * y / ry, cy = -k * ry * x / rx;
    const QPointF centre(c * cx - s * cy + (from.x() + to.x()) / 2, s * cx + c * cy + (from.y() + to.y()) / 2);
    const double a0 = std::atan2((y - cy) / ry, (x - cx) / rx);
    double sweepBy = std::atan2((-y - cy) / ry, (-x - cx) / rx) - a0;
    if (sweep && sweepBy < 0) sweepBy += 2 * M_PI;
    if (!sweep && sweepBy > 0) sweepBy -= 2 * M_PI;
    const int n = std::max(1, int(std::ceil(std::abs(sweepBy) / (M_PI / 2) - 1e-9)));
    const double step = sweepBy / n, t = 4.0 / 3 * std::tan(step / 4);
    auto at = [&](double px, double py) { return centre + QPointF(c * rx * px - s * ry * py, s * rx * px + c * ry * py); };
    for (int i = 0; i < n; i++) {
        const double a = a0 + i * step, b = a + step;
        path.cubicTo(at(std::cos(a) - t * std::sin(a), std::sin(a) + t * std::cos(a)),
                     at(std::cos(b) + t * std::sin(b), std::sin(b) - t * std::cos(b)),
                     i == n - 1 ? to : at(std::cos(b), std::sin(b)));
    }
}

// ---- The basic shapes: formulas from draw.io's Shapes.js, in a box of w x h at the origin.
// `lines` are strokes without a fill on top of the outline.

static bool basicShape(const Style &st, double w, double h, QPainterPath &out, QPainterPath &lines) {
    const QString &n = st.shape;
    auto polygon = [&](std::initializer_list<QPointF> pts) { out.addPolygon(QPolygonF(pts)); out.closeSubpath(); };
    auto size = [&](double share, double fixed, double of) {           // a size as a share of the width, or in units
        return st.flag("fixedSize") ? std::clamp(st.number("size", fixed), 0.0, of)
                                    : of * std::clamp(st.number("size", share), 0.0, 1.0);
    };
    if (n == "waypoint") { const double r = std::min({w, h, st.number("size", 6)}) / 2; out.addEllipse(QPointF(w / 2, h / 2), r, r); }
    else if (n == "rectangle" || n == "rect" || n == "label" || n == "ext" || n == "partialRectangle") {
        double r = 0;
        if (st.flag("rounded"))
            r = st.flag("absoluteArcSize") ? st.number("arcSize", 20) / 2 : std::min(w, h) * st.number("arcSize", 15) / 100;
        r = std::min(r, std::min(w, h) / 2);
        if (r > 0) out.addRoundedRect(0, 0, w, h, r, r); else out.addRect(0, 0, w, h);
        if (n == "ext" && st.flag("double")) lines.addRect(4, 4, w - 8, h - 8);
        if (n == "partialRectangle") {                         // not every side has a line
            const char *side[4] = {"top", "right", "bottom", "left"}; const QPointF at[5] = {{0, 0}, {w, 0}, {w, h}, {0, h}, {0, 0}};
            for (int i = 0; i < 4; i++) if (st.flag(side[i], true)) { lines.moveTo(at[i]); lines.lineTo(at[i + 1]); }
        }
    } else if (n == "ellipse") out.addEllipse(0, 0, w, h);
    else if (n == "doubleEllipse") { out.addEllipse(0, 0, w, h); const double m = std::min(4.0, std::min(w, h) / 5); lines.addEllipse(m, m, w - 2 * m, h - 2 * m); }
    else if (n == "rhombus") polygon({{w / 2, 0}, {w, h / 2}, {w / 2, h}, {0, h / 2}});
    else if (n == "triangle") polygon({{0, 0}, {w, h / 2}, {0, h}});
    else if (n == "mxgraph.basic.orthogonal_triangle") polygon({{0, 0}, {w, h}, {0, h}});          // the right angle at the bottom left
    else if (n == "mxgraph.basic.acute_triangle") polygon({{w * std::clamp(st.number("dx", .5), 0.0, 1.0), 0}, {w, h}, {0, h}});
    else if (n == "hexagon") { double s = std::min(w / 2, size(.25, 20, w)); polygon({{s, 0}, {w - s, 0}, {w, h / 2}, {w - s, h}, {s, h}, {0, h / 2}}); }
    else if (n == "parallelogram") { double s = size(.2, 20, w); polygon({{0, h}, {s, 0}, {w, 0}, {w - s, h}}); }
    else if (n == "trapezoid") { double s = std::min(w / 2, size(.2, 20, w)); polygon({{0, h}, {s, 0}, {w - s, 0}, {w, h}}); }
    else if (n == "step") { double s = size(.2, 20, w); polygon({{0, 0}, {w - s, 0}, {w, h / 2}, {w - s, h}, {0, h}, {s, h / 2}}); }
    else if (n == "process") {
        double s = st.flag("fixedSize") ? std::clamp(st.number("size", 20), 0.0, w / 2) : w * std::clamp(st.number("size", .1), 0.0, .5);
        out.addRect(0, 0, w, h);
        lines.moveTo(s, 0); lines.lineTo(s, h); lines.moveTo(w - s, 0); lines.lineTo(w - s, h);
    } else if (n == "cylinder3" || n == "cylinder" || n == "cylinder2" || n == "datastore") {
        double s = n == "cylinder3" || n == "cylinder2" ? std::clamp(st.number("size", 15), 0.0, h / 2) : std::min(40.0, h / 5);
        out.moveTo(0, s); svgArc(out, w / 2, s, 0, false, true, {w / 2, 0}); svgArc(out, w / 2, s, 0, false, true, {w, s});
        out.lineTo(w, h - s); svgArc(out, w / 2, s, 0, false, true, {w / 2, h}); svgArc(out, w / 2, s, 0, false, true, {0, h - s});
        out.closeSubpath();
        lines.moveTo(w, s); svgArc(lines, w / 2, s, 0, false, true, {w / 2, 2 * s}); svgArc(lines, w / 2, s, 0, false, true, {0, s});
    } else if (n == "cloud") {
        out.moveTo(.25 * w, .25 * h);
        out.cubicTo(.05 * w, .25 * h, 0, .5 * h, .16 * w, .55 * h); out.cubicTo(0, .66 * h, .18 * w, .9 * h, .31 * w, .8 * h);
        out.cubicTo(.4 * w, h, .7 * w, h, .8 * w, .8 * h); out.cubicTo(w, .8 * h, w, .6 * h, .875 * w, .5 * h);
        out.cubicTo(w, .3 * h, .8 * w, .1 * h, .625 * w, .2 * h); out.cubicTo(.5 * w, .05 * h, .3 * w, .05 * h, .25 * w, .25 * h);
        out.closeSubpath();
    } else if (n == "document") {
        double d = h * std::clamp(st.number("size", .3), 0.0, 1.0), f = 1.4;
        out.lineTo(w, 0); out.lineTo(w, h - d / 2);
        out.quadTo(w * 3 / 4, h - d * f, w / 2, h - d / 2); out.quadTo(w / 4, h - d * (1 - f), 0, h - d / 2);
        out.closeSubpath();
    } else if (n == "tape") {
        double d = h * std::clamp(st.number("size", .4), 0.0, 1.0), f = 1.4;
        out.moveTo(0, d / 2); out.quadTo(w / 4, d * f, w / 2, d / 2); out.quadTo(w * 3 / 4, d * (1 - f), w, d / 2);
        out.lineTo(w, h - d / 2); out.quadTo(w * 3 / 4, h - d * f, w / 2, h - d / 2); out.quadTo(w / 4, h - d * (1 - f), 0, h - d / 2);
        out.closeSubpath();
    } else if (n == "internalStorage") {
        double x = std::clamp(st.number("dx", 20), 0.0, w), y = std::clamp(st.number("dy", 20), 0.0, h);
        out.addRect(0, 0, w, h);
        lines.moveTo(0, y); lines.lineTo(w, y); lines.moveTo(x, 0); lines.lineTo(x, h);
    } else if (n == "cube") {
        double s = std::clamp(st.number("size", 20), 0.0, std::min(w, h));
        polygon({{0, 0}, {w - s, 0}, {w, s}, {w, h}, {s, h}, {0, h - s}});
        lines.moveTo(s, h); lines.lineTo(s, s); lines.lineTo(0, 0); lines.moveTo(s, s); lines.lineTo(w, s);
    } else if (n == "note" || n == "note2") {
        double s = std::clamp(st.number("size", 30), 0.0, std::min(w, h));
        polygon({{0, 0}, {w - s, 0}, {w, s}, {w, h}, {0, h}});
        lines.moveTo(w - s, 0); lines.lineTo(w - s, s); lines.lineTo(w, s);
    } else if (n == "card") { double s = std::clamp(st.number("size", 30), 0.0, std::min(w, h)); polygon({{s, 0}, {w, 0}, {w, h}, {0, h}, {0, s}}); }
    else if (n == "callout") {
        double s = std::clamp(st.number("size", 30), 0.0, h), x = w * std::clamp(st.number("position", .5), 0.0, 1.0);
        double tip = w * std::clamp(st.number("position2", .5), 0.0, 1.0), base = std::clamp(st.number("base", 20), 0.0, w);
        polygon({{0, 0}, {w, 0}, {w, h - s}, {std::min(w, x + base), h - s}, {tip, h}, {x, h - s}, {0, h - s}});
    } else if (n == "dataStorage") {
        double s = size(.1, 20, w);
        out.moveTo(s, 0); out.lineTo(w, 0); out.quadTo(w - s * 2, h / 2, w, h); out.lineTo(s, h); out.quadTo(s - s * 2, h / 2, s, 0); out.closeSubpath();
    } else if (n == "or") { out.quadTo(w, 0, w, h / 2); out.quadTo(w, h, 0, h); out.closeSubpath(); }
    else if (n == "xor") { out.quadTo(w, 0, w, h / 2); out.quadTo(w, h, 0, h); out.quadTo(w / 2, h / 2, 0, 0); out.closeSubpath(); }
    else if (n == "umlActor" || n == "actor") {
        out.addEllipse(w / 4, 0, w / 2, h / 4);
        lines.moveTo(w / 2, h / 4); lines.lineTo(w / 2, h * 2 / 3); lines.moveTo(w / 2, h / 3); lines.lineTo(0, h / 3);
        lines.moveTo(w / 2, h / 3); lines.lineTo(w, h / 3); lines.moveTo(w / 2, h * 2 / 3); lines.lineTo(0, h);
        lines.moveTo(w / 2, h * 2 / 3); lines.lineTo(w, h);
    } else if (n == "folder") {
        const double tw = std::clamp(st.number("tabWidth", 60), 0.0, w), th = std::clamp(st.number("tabHeight", 20), 0.0, h);
        const double left = st.value("tabPosition", "right") == "left" ? 0 : w - tw;
        polygon({{left, 0}, {left + tw, 0}, {left + tw, th}, {w, th}, {w, h}, {0, h}, {0, th}, {left, th}});
    } else if (n == "component" || n == "module") {
        const double jw = st.number("jettyWidth", 20), jh = st.number("jettyHeight", 10), x = jw / 2, y0 = std::min(jh, h - jh), y1 = std::min(y0 + 2 * jh, h - jh);
        polygon({{x, 0}, {w, 0}, {w, h}, {x, h}, {x, y1 + jh}, {0, y1 + jh}, {0, y1}, {x, y1}, {x, y0 + jh}, {0, y0 + jh}, {0, y0}, {x, y0}});
        lines.moveTo(x, y0); lines.lineTo(jw, y0); lines.lineTo(jw, y0 + jh); lines.lineTo(x, y0 + jh);
        lines.moveTo(x, y1); lines.lineTo(jw, y1); lines.lineTo(jw, y1 + jh); lines.lineTo(x, y1 + jh);
    } else if (n == "line") { lines.moveTo(0, h / 2); lines.lineTo(w, h / 2); }
    else if (n == "swimlane" || n == "table" || n == "tableRow") {
        const double s = n == "tableRow" ? 0 : st.number("startSize", n == "table" ? 30 : 40);
        out.addRect(0, 0, w, h);
        if (s > 0 && st.flag("horizontal", true)) { lines.moveTo(0, std::min(s, h)); lines.lineTo(w, std::min(s, h)); }
        else if (s > 0) { lines.moveTo(std::min(s, w), 0); lines.lineTo(std::min(s, w), h); }
    } else return false;
    return true;
}

// For shapes that are drawn turned: the box to draw in, and how it gets to its place.
static QTransform place(const Style &st, const QRectF &r, QSizeF &box) {
    const QString dir = st.value("direction", "east");
    const double turn = dir == "south" ? 90 : dir == "west" ? 180 : dir == "north" ? 270 : 0;
    box = turn == 90 || turn == 270 ? QSizeF(r.height(), r.width()) : r.size();
    QTransform t;
    t.translate(r.center().x(), r.center().y());
    t.rotate(st.number("rotation", 0));
    t.scale(st.flag("flipH") ? -1 : 1, st.flag("flipV") ? -1 : 1);
    t.rotate(turn);
    t.translate(-box.width() / 2, -box.height() / 2);
    return t;
}

QPainterPath shapeOutline(const Style &st, const QRectF &r) {
    QSizeF box; QTransform t = place(st, r, box);
    QPainterPath out, lines;
    if (!basicShape(st, box.width(), box.height(), out, lines) || out.isEmpty() || st.shape == "umlActor" || st.shape == "actor") {
        out = QPainterPath();
        out.addRect(0, 0, box.width(), box.height());
    }
    return t.map(out);
}

// ---- Stencils

struct Ink {                                                  // what a stencil draws with
    QColor fill, stroke;
    double width = 1; bool dashed = false; double alpha = 1;
    Qt::PenCapStyle cap = Qt::FlatCap; Qt::PenJoinStyle join = Qt::MiterJoin;
};

static void paintStencil(QPainter &p, const Node &shape, const Style &st, const QRectF &r, QColor fill, QColor stroke, int depth = 0) {
    if (depth > 3 || r.width() <= 0 || r.height() <= 0) return;
    const double w0 = std::max(1e-6, shape.number(u"w", 100)), h0 = std::max(1e-6, shape.number(u"h", 100));
    double sx = r.width() / w0, sy = r.height() / h0;
    QPointF at = r.topLeft();
    if (shape.attr(u"aspect") == u"fixed") {
        sx = sy = std::min(sx, sy);
        at += QPointF((r.width() - w0 * sx) / 2, (r.height() - h0 * sy) / 2);
    }
    const double small = std::min(sx, sy);
    Ink ink{fill, stroke};
    ink.width = shape.attr(u"strokewidth") == u"inherit" ? st.number("strokeWidth", 1) : shape.number(u"strokewidth", 1) * small;
    QList<Ink> saved;
    QPainterPath path;
    auto X = [&](const Node &n, QStringView k) { return at.x() + n.number(k) * sx; };
    auto Y = [&](const Node &n, QStringView k) { return at.y() + n.number(k) * sy; };
    auto colour = [&](const Node &n) -> QColor {
        const QString c = n.attr(u"color");
        if (c == "stroke") return stroke;
        if (c == "fill") return fill;
        if (c.startsWith('#') || c.startsWith("rgb") || c == "none" || QColor::isValidColorName(c)) return Style::parseColor(c, Qt::black);
        return st.color(c, Style::parseColor(n.attr(u"default"), n.name == u"fillcolor" ? Qt::white : Qt::black));
    };
    auto segment = [&](const Node &n) {
        if (n.name == u"move") path.moveTo(X(n, u"x"), Y(n, u"y"));
        else if (n.name == u"line") path.lineTo(X(n, u"x"), Y(n, u"y"));
        else if (n.name == u"quad") path.quadTo(X(n, u"x1"), Y(n, u"y1"), X(n, u"x2"), Y(n, u"y2"));
        else if (n.name == u"curve") path.cubicTo(X(n, u"x1"), Y(n, u"y1"), X(n, u"x2"), Y(n, u"y2"), X(n, u"x3"), Y(n, u"y3"));
        else if (n.name == u"arc") svgArc(path, n.number(u"rx") * sx, n.number(u"ry") * sy, n.number(u"x-axis-rotation"),
                                          n.attr(u"large-arc-flag") == u"1", n.attr(u"sweep-flag") == u"1", {X(n, u"x"), Y(n, u"y")});
        else if (n.name == u"close") path.closeSubpath();
    };
    auto finish = [&](bool doFill, bool doStroke) {
        p.setOpacity(ink.alpha);
        if (doFill && ink.fill.isValid()) p.fillPath(path, ink.fill);
        if (doStroke && ink.stroke.isValid()) {
            QPen pen(ink.stroke, ink.width, ink.dashed ? Qt::DashLine : Qt::SolidLine, ink.cap, ink.join);
            p.strokePath(path, pen);
        }
        p.setOpacity(1);
    };
    for (const char16_t *part : {u"background", u"foreground"}) {
        auto layer = shape.child(part);
        if (!layer) continue;
        for (auto &c : layer->children) {
            const Node &n = *c;
            const QString &k = n.name;
            const QRectF box(X(n, u"x"), Y(n, u"y"), n.number(u"w") * sx, n.number(u"h") * sy);
            if (k == u"path") { path = {}; for (auto &s : n.children) segment(*s); }
            else if (k == u"rect") { path = {}; path.addRect(box); }
            else if (k == u"ellipse") { path = {}; path.addEllipse(box); }
            else if (k == u"roundrect") {
                const double a = n.number(u"arcsize") == 0 ? 15 : n.number(u"arcsize"), rr = std::min(box.width(), box.height()) * a / 100;
                path = {}; path.addRoundedRect(box, rr, rr);
            } else if (k == u"fillstroke") finish(true, true);
            else if (k == u"fill") finish(true, false);
            else if (k == u"stroke") finish(false, true);
            else if (k == u"save") saved.append(ink);
            else if (k == u"restore") { if (!saved.isEmpty()) ink = saved.takeLast(); }
            else if (k == u"strokewidth") ink.width = n.number(u"width", 1) * (n.attr(u"fixed") == u"1" ? 1 : small);
            else if (k == u"dashed") ink.dashed = n.attr(u"dashed") == u"1";
            else if (k == u"strokecolor") ink.stroke = colour(n);
            else if (k == u"fillcolor") ink.fill = colour(n);
            else if (k == u"alpha" || k == u"fillalpha" || k == u"strokealpha") ink.alpha = n.number(u"alpha", 1);
            else if (k == u"linecap") ink.cap = n.attr(u"cap") == u"round" ? Qt::RoundCap : n.attr(u"cap") == u"square" ? Qt::SquareCap : Qt::FlatCap;
            else if (k == u"linejoin") ink.join = n.attr(u"join") == u"round" ? Qt::RoundJoin : n.attr(u"join") == u"bevel" ? Qt::BevelJoin : Qt::MiterJoin;
            else if (k == u"include-shape") { if (auto inner = Stencils::find(n.attr(u"name"))) paintStencil(p, *inner, st, box, fill, stroke, depth + 1); }
        }
    }
}

// The shapes of draw.io's mxAWS4.js: a coloured tile with an icon, and groups with an icon in the corner.
static bool awsShape(const QString &n) {
    return n == "mxgraph.aws4.resourceIcon" || n == "mxgraph.aws4.productIcon" || n == "mxgraph.aws4.group"
        || n == "mxgraph.aws4.groupCenter" || n == "mxgraph.aws4.group2";
}

static QPixmap inlineImage(const QString &uri) {
    if (!uri.startsWith("data:image/")) return {};             // nothing is ever fetched
    static QCache<QString, QPixmap> cache(50);
    if (auto hit = cache.object(uri)) return *hit;
    const QString body = uri.section(',', 1);
    auto image = new QPixmap;
    if (!image->loadFromData(QByteArray::fromBase64(body.toLatin1()))) image->loadFromData(QByteArray::fromPercentEncoding(body.toUtf8()));
    QPixmap result = *image;
    cache.insert(uri, image);
    return result;
}

bool shapeIsKnown(const Style &st) {
    QPainterPath a, b;
    return awsShape(st.shape) || Stencils::find(st.shape) || Stencils::inlined(st.shape) || basicShape(st, 10, 10, a, b)
        || (st.shape == "image" && !inlineImage(st.value("image")).isNull());
}

void paintShape(QPainter &p, const Style &st, const QRectF &r) {
    QSizeF box; QTransform t = place(st, r, box);
    const double w = box.width(), h = box.height();
    QColor fill = st.color("fillColor", Qt::white), stroke = st.color("strokeColor", Qt::black);
    const double opacity = std::clamp(st.number("opacity", 100) / 100, 0.0, 1.0);
    if (fill.isValid()) fill.setAlphaF(fill.alphaF() * opacity * std::clamp(st.number("fillOpacity", 100) / 100, 0.0, 1.0));
    if (stroke.isValid()) stroke.setAlphaF(stroke.alphaF() * opacity * std::clamp(st.number("strokeOpacity", 100) / 100, 0.0, 1.0));
    const double width = std::max(0.0, st.number("strokeWidth", 1));
    QPen pen(stroke, width, Qt::SolidLine, Qt::FlatCap, Qt::MiterJoin);
    if (st.flag("dashed")) {
        QList<qreal> dashes;
        for (auto &d : st.value("dashPattern", "3 3").split(' ', Qt::SkipEmptyParts)) dashes.append(std::max(.1, d.toDouble()));
        if (dashes.size() % 2) dashes.append(dashes.last());
        pen.setDashPattern(dashes);
    }
    QBrush brush(fill.isValid() ? QBrush(fill) : QBrush(Qt::NoBrush));
    if (QColor second = st.color("gradientColor", {}); fill.isValid() && second.isValid()) {
        const QString d = st.value("gradientDirection", "south");
        QLinearGradient g(d == "west" ? w : 0, d == "north" ? h : 0, d == "east" ? w : 0, d == "south" ? h : 0);
        g.setColorAt(0, fill); g.setColorAt(1, second);
        brush = g;
    }
    p.save();
    p.setTransform(t, true);

    QPainterPath out, lines;
    if (awsShape(st.shape)) {
        const QString kind = st.shape.section('.', -1);
        const QRectF all(0, 0, w, h);
        auto icon = [&](const char *key, const QRectF &where, const QColor &c) {
            if (auto s = Stencils::find(st.value(key))) paintStencil(p, *s, st, where, c, {});
        };
        if (kind == "resourceIcon") {
            p.fillRect(all, brush);
            icon("resIcon", {w * .1, h * .1, w * .8, h * .8}, st.color("strokeColor", Qt::black));
        } else if (kind == "productIcon") {
            if (stroke.isValid()) p.fillRect(all, stroke);
            p.fillRect(QRectF(1, 1, w - 2, w - 2), brush);
            icon("prIcon", {1 + w * .15, 1 + w * .15, w * .7 - 2, w * .7 - 2}, stroke);
        } else {
            if (fill.isValid()) p.fillRect(all, fill);
            if (stroke.isValid() && (kind == "group2" || st.flag("grStroke", true))) { p.setPen(pen); p.setBrush(Qt::NoBrush); p.drawRect(all); }
            const double s = st.number("grIconSize", 25);
            if (kind == "group2") { if (stroke.isValid()) p.fillRect(QRectF(0, 0, 25, 25), stroke); icon("grIcon", {s * .1, s * .1, s * .8, s * .8}, Qt::white); }
            else icon("grIcon", {kind == "group" ? 0 : (w - s) / 2, 0, s, s}, stroke);
        }
    } else if (auto s = Stencils::inlined(st.shape); s || (s = Stencils::find(st.shape))) {
        paintStencil(p, *s, st, {0, 0, w, h}, fill, stroke);
    } else if (st.shape == "image") {
        const QPixmap image = inlineImage(st.value("image"));
        if (!image.isNull()) {
            QRectF to(0, 0, w, h);
            if (st.flag("imageAspect", true)) { QSizeF s = QSizeF(image.size()).scaled(to.size(), Qt::KeepAspectRatio); to = QRectF((w - s.width()) / 2, (h - s.height()) / 2, s.width(), s.height()); }
            p.drawPixmap(to, image, image.rect());
        } else { p.setPen(QPen(Qt::gray, 1, Qt::DashLine)); p.setBrush(Qt::NoBrush); p.drawRect(QRectF(0, 0, w, h)); }
    } else {
        const bool known = basicShape(st, w, h, out, lines);
        if (!known) { out.addRect(0, 0, w, h); pen.setStyle(Qt::DashLine); if (!stroke.isValid()) pen.setColor(Qt::gray); }
        if (st.shape == "swimlane" || st.shape == "table") {    // the fill is for the title only
            const double s = st.number("startSize", st.shape == "table" ? 30 : 40);
            const QColor body = st.color("swimlaneFillColor", {});
            if (body.isValid()) p.fillRect(QRectF(0, 0, w, h), body);
            p.fillRect(st.flag("horizontal", true) ? QRectF(0, 0, w, std::min(s, h)) : QRectF(0, 0, std::min(s, w), h), brush);
            brush = Qt::NoBrush;
        }
        p.fillPath(out, brush);
        if (stroke.isValid() || !known) {
            if (width > 0) { if (st.shape != "partialRectangle") p.strokePath(out, pen); p.strokePath(lines, pen); }
        }
        if (!known && st.shape.size() < 80) {
            QFont f = p.font(); f.setPixelSize(9); p.setFont(f); p.setPen(Qt::darkGray);
            p.drawText(QRectF(2, 2, w - 4, h - 4), Qt::AlignRight | Qt::AlignTop | Qt::TextWrapAnywhere, st.shape.section('.', -1).replace('_', ' '));
        }
    }
    p.restore();
}

// ---- Labels

static const QRegularExpression &lineBreaks() {
    static const QRegularExpression r(R"(<br\s*/?>|</?div[^>]*>|</?p[^>]*>)", QRegularExpression::CaseInsensitiveOption);
    return r;
}

QString plainLabel(const Style &st, const QString &label) {
    if (!st.flag("html")) return label;
    if (!label.contains('<') && !label.contains('&')) return label;
    QTextDocument doc; doc.setHtml(label);
    return doc.toPlainText();
}
QString labelFromPlain(const Style &st, const QString &plain) {
    return st.flag("html") ? plain.toHtmlEscaped().replace('\n', "<br>") : plain;
}

void paintLabel(QPainter &p, const Style &st, const QRectF &shape, const QString &label) {
    if (label.trimmed().isEmpty() || st.flag("noLabel")) return;
    const double size = std::max(1.0, st.number("fontSize", 12));
    const QColor colour = st.color("fontColor", Qt::black);
    if (!colour.isValid()) return;
    const int fontStyle = st.number("fontStyle", 0);
    QFont font;
    font.setPixelSize(std::max(1, int(std::lround(size))));
    font.setBold(fontStyle & 1); font.setItalic(fontStyle & 2); font.setUnderline(fontStyle & 4); font.setStrikeOut(fontStyle & 8);
    font.setHintingPreference(QFont::PreferNoHinting);

    // The area for the label: the shape, or the space next to it
    QRectF r = shape;
    if (st.shape == "swimlane" || st.shape == "table") {
        const double s = st.number("startSize", st.shape == "table" ? 30 : 40);
        if (st.flag("horizontal", true)) r.setHeight(std::min(s, r.height())); else r.setWidth(std::min(s, r.width()));
    }
    const QString beside = st.value("labelPosition", "center"), above = st.value("verticalLabelPosition", "middle");
    if (beside == "left") r.moveRight(shape.left()); else if (beside == "right") r.moveLeft(shape.right());
    if (above == "top") r.moveBottom(shape.top()); else if (above == "bottom") r.moveTop(shape.bottom());
    const double pad = st.number("spacing", 2);
    r.adjust(pad + st.number("spacingLeft", 0), pad + st.number("spacingTop", 0), -pad - st.number("spacingRight", 0), -pad - st.number("spacingBottom", 0));
    if (st.shape == "cylinder3" && st.flag("boundedLbl")) r.setTop(r.top() + 2 * st.number("size", 15));
    // A lane's title turned sideways is laid out along the lane, in the title strip turned with it
    if (st.shape == "swimlane" && !st.flag("horizontal", true)) { const QPointF c = r.center(); r = QRectF(c.x() - r.height() / 2, c.y() - r.width() / 2, r.height(), r.width()); }

    const bool wrap = st.value("whiteSpace") == "wrap" && r.width() > 4;
    const QString align = st.value("align", "center"), valign = st.value("verticalAlign", "middle");
    const bool html = st.flag("html") && (label.contains('<') || label.contains('&'));
    QString text = label;
    bool rich = false;
    if (html) {
        QString simple = text; simple.replace(lineBreaks(), "\n");
        rich = simple.contains('<');
        if (!rich) text = plainLabel(st, label).trimmed();
    }

    static QCache<QString, QTextDocument> cache(400);
    const QString key = QString("%1|%2|%3|%4|%5|").arg(size).arg(fontStyle).arg(wrap ? r.width() : -1).arg(align, colour.name()) + (rich ? 'h' : 'p') + text;
    QTextDocument *doc = cache.object(key);
    std::unique_ptr<QTextDocument> own;
    if (!doc) {
        own = std::make_unique<QTextDocument>();
        own->setDocumentMargin(0); own->setDefaultFont(font); own->setUndoRedoEnabled(false);
        QTextOption o(align == "left" ? Qt::AlignLeft : align == "right" ? Qt::AlignRight : Qt::AlignHCenter);
        o.setWrapMode(wrap ? QTextOption::WordWrap : QTextOption::NoWrap);
        own->setDefaultTextOption(o);
        if (rich) own->setHtml(text); else own->setPlainText(text);
        own->setTextWidth(wrap ? r.width() : -1);
        if (!wrap) own->setTextWidth(own->idealWidth());
        doc = own.get();
    }
    const QSizeF used = doc->size();
    const double x = wrap ? r.left() : align == "left" ? r.left() : align == "right" ? r.right() - used.width() : r.center().x() - used.width() / 2;
    const double y = valign == "top" ? r.top() + 5 : valign == "bottom" ? r.bottom() - 1 - used.height()
                   : r.center().y() - used.height() / 2;        // 5 and 1 are draw.io's own distances

    p.save();
    const double turn = st.number("rotation", 0) + (st.shape == "swimlane" && !st.flag("horizontal", true) ? -90 : st.flag("horizontal", true) ? 0 : -90);
    if (turn) { const QPointF c = st.shape == "swimlane" ? r.center() : shape.center(); p.translate(c); p.rotate(turn); p.translate(-c); }
    if (st.value("overflow") == "hidden" || st.value("overflow") == "fill") p.setClipRect(shape, Qt::IntersectClip);
    if (QColor back = st.color("labelBackgroundColor", {}); back.isValid()) {
        const double tw = wrap ? std::min(doc->idealWidth(), r.width()) : used.width();
        const double tx = !wrap || align == "left" ? x : align == "right" ? r.right() - tw : r.center().x() - tw / 2;
        p.fillRect(QRectF(tx - 1, y, tw + 2, used.height()), back);
    }
    p.translate(x, y);
    QAbstractTextDocumentLayout::PaintContext context;
    context.palette.setColor(QPalette::Text, colour);
    doc->documentLayout()->draw(&p, context);
    p.restore();
    if (own) cache.insert(key, own.release());
}
