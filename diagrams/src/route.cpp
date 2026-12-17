#include "route.h"
#include <cmath>

static double length(QPointF v) { return std::hypot(v.x(), v.y()); }

QPointF leave(const QPainterPath &outline, QPointF inside, QPointF outside) {
    std::optional<QPointF> best; double bestDistance = 0;
    const QLineF line(inside, outside);
    for (const QPolygonF &polygon : outline.toSubpathPolygons())
        for (int i = 1; i < polygon.size(); i++) {
            QPointF hit;
            if (QLineF(polygon[i - 1], polygon[i]).intersects(line, &hit) != QLineF::BoundedIntersection) continue;
            const double d = length(hit - outside);
            if (!best || d < bestDistance) { best = hit; bestDistance = d; }
        }
    return best.value_or(inside);
}

static QPointF centre(const End &e) { return e.fixed ? *e.fixed : e.rect ? e.rect->center() : e.point; }

static void addPoint(QPolygonF &line, QPointF p) {
    if (!line.isEmpty() && length(line.last() - p) < .01) return;
    if (line.size() >= 2) {                                    // drop the middle one of three in a row
        const QPointF a = line[line.size() - 2], b = line.last();
        const bool sameX = std::abs(a.x() - b.x()) < .01 && std::abs(b.x() - p.x()) < .01, sameY = std::abs(a.y() - b.y()) < .01 && std::abs(b.y() - p.y()) < .01;
        if (sameX || sameY) line.removeLast();
    }
    line.append(p);
}

// ---- Right-angled routes

namespace {
const QPointF directions[4] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};       // sideways first, like draw.io
struct Port { QPointF at, dir; bool free = false; };           // free: a loose end, which may leave in any direction
}

enum class Sides { Any, LeftRight, TopBottom };
static QList<Port> ports(const End &e, Sides sides) {
    QList<Port> out;
    if (!e.rect) { for (auto d : directions) out.append({e.point, d, true}); return out; }
    const QRectF r = *e.rect;
    if (e.fixed) {                                             // leaves from the side it lies on
        const QPointF p = *e.fixed;
        const double gaps[4] = {r.right() - p.x(), p.x() - r.left(), r.bottom() - p.y(), p.y() - r.top()};
        const double least = *std::min_element(gaps, gaps + 4);
        for (int i = 0; i < 4; i++) if (gaps[i] <= least + .5) out.append({p, directions[i]});
        return out;
    }
    static const QString names[4] = {"east", "west", "south", "north"};
    const QPointF c = r.center(), middles[4] = {{r.right(), c.y()}, {r.left(), c.y()}, {c.x(), r.bottom()}, {c.x(), r.top()}};
    for (int i = 0; i < 4; i++)
        if (!e.only.isEmpty() ? e.only.contains(names[i]) : sides == Sides::Any || (i < 2) == (sides == Sides::LeftRight)) out.append({leave(e.outline, c, middles[i] + directions[i]), directions[i]});
    return out;
}

static bool crosses(QPointF a, QPointF b, const QRectF &r) {   // for level and upright lines
    const QRectF box = QRectF(a, b).normalized();
    return box.right() > r.left() && box.left() < r.right() && box.bottom() > r.top() && box.top() < r.bottom();
}

static QPolygonF squareRoute(const End &from, const End &to, Sides sides) {
    double stub = 20;                                          // how far it goes straight before it turns
    QPolygonF best; double bestCost = 0;
    if (from.rect && to.rect) {                                // one corner only if they are well apart both ways, like draw.io
        const QRectF a = *from.rect, b = *to.rect;
        const double across = std::max(b.left() - a.right(), a.left() - b.right()), down = std::max(b.top() - a.bottom(), a.top() - b.bottom());
        const bool bound = from.fixed || to.fixed;             // an end that has its side goes its own way
        if (sides == Sides::Any && !bound && across > 0 && down < 2 * stub && across >= down) sides = Sides::LeftRight;
        else if (sides == Sides::Any && !bound && down > 0 && across < 2 * stub) sides = Sides::TopBottom;
        double gap = sides == Sides::LeftRight ? across : sides == Sides::TopBottom ? down : 2 * stub;
        if (bound) { if (across > 0) gap = std::min(gap, across); if (down > 0) gap = std::min(gap, down); }
        if (gap > 0) stub = std::clamp(gap / 2, 1.0, stub);
    }
    auto wall = [](const End &e) { return e.rect ? e.rect->adjusted(1, 1, -1, -1) : QRectF(); };
    const QRectF walls[2] = {wall(from), wall(to)};
    const bool nested = from.rect && to.rect && walls[0].intersects(walls[1]);   // a container and its content
    QList<double> xs, ys;
    if (from.rect && to.rect) {
        const QRectF a = *from.rect, b = *to.rect;
        if (a.right() < b.left()) xs << (a.right() + b.left()) / 2; else if (b.right() < a.left()) xs << (b.right() + a.left()) / 2;
        if (a.bottom() < b.top()) ys << (a.bottom() + b.top()) / 2; else if (b.bottom() < a.top()) ys << (b.bottom() + a.top()) / 2;
    } else { xs << (centre(from).x() + centre(to).x()) / 2; ys << (centre(from).y() + centre(to).y()) / 2; }
    for (const End *e : {&from, &to}) if (e->rect) {
        xs << e->rect->left() - stub << e->rect->right() + stub; ys << e->rect->top() - stub << e->rect->bottom() + stub;
    }
    for (const Port &a : ports(from, sides)) for (const Port &b : ports(to, sides)) {
        const QPointF a1 = a.free ? a.at : a.at + a.dir * stub, b1 = b.free ? b.at : b.at + b.dir * stub;
        auto attempt = [&](std::initializer_list<QPointF> middle, bool direct = false) {
            QPolygonF line;
            QList<QPointF> all{a.at};
            if (!direct) { all << a1; all.append(QList<QPointF>(middle)); all << b1; }
            all << b.at;
            for (int i = 1; i < all.size(); i++) if (std::abs(all[i].x() - all[i - 1].x()) > .01 && std::abs(all[i].y() - all[i - 1].y()) > .01) return;
            double cost = 0;
            for (int i = 1; i < all.size(); i++) {
                const QPointF v = all[i] - all[i - 1];
                cost += length(v);
                if (i >= 2) { const QPointF u = all[i - 1] - all[i - 2]; if (u.x() * v.x() + u.y() * v.y() < -.01) cost += 2000; }     // turns back on itself
                // The first piece may start inside its own shape's box, and the last end there: a border can curve inwards
                if (!nested && i > 1 && from.rect && crosses(all[i - 1], all[i], walls[0])) cost += 3000;
                if (!nested && i < all.size() - 1 && to.rect && crosses(all[i - 1], all[i], walls[1])) cost += 3000;
                addPoint(line, all[i - 1]);
            }
            addPoint(line, all.last());
            if (direct && !a.free) { const QPointF v = b.at - a.at; if (v.x() * a.dir.x() + v.y() * a.dir.y() <= 0) return; }
            if (direct && !b.free) { const QPointF v = a.at - b.at; if (v.x() * b.dir.x() + v.y() * b.dir.y() <= 0) return; }
            cost += std::max<qsizetype>(0, line.size() - 2) * 60;
            if (best.isEmpty() || cost < bestCost - .01) { best = line; bestCost = cost; }
        };
        attempt({}, true);
        attempt({});
        for (double x : xs) attempt({{x, a1.y()}, {x, b1.y()}});          // the middle comes first, so it wins a draw
        for (double y : ys) attempt({{a1.x(), y}, {b1.x(), y}});
        attempt({{a1.x(), b1.y()}}); attempt({{b1.x(), a1.y()}});
    }
    // Shapes next to each other but not quite level: a straight line reads better than a tiny step
    if (from.rect && to.rect && !from.fixed && !to.fixed && best.size() > 2 && !nested) {
        const QRectF a = *from.rect, b = *to.rect;
        const double top = std::max(a.top(), b.top()), bottom = std::min(a.bottom(), b.bottom()), left = std::max(a.left(), b.left()), right = std::min(a.right(), b.right());
        const bool right_ = a.right() < b.left(), left_ = b.right() < a.left(), below = a.bottom() < b.top(), over = b.bottom() < a.top();
        if ((right_ || left_) && std::abs(a.center().y() - b.center().y()) < 10 && bottom - top > 8) {
            const double y = (top + bottom) / 2;
            return {leave(from.outline, {a.center().x(), y}, {right_ ? b.left() : b.right(), y}), leave(to.outline, {b.center().x(), y}, {right_ ? a.right() : a.left(), y})};
        }
        if ((below || over) && std::abs(a.center().x() - b.center().x()) < 10 && right - left > 8) {
            const double x = (left + right) / 2;
            return {leave(from.outline, {x, a.center().y()}, {x, below ? b.top() : b.bottom()}), leave(to.outline, {x, b.center().y()}, {x, below ? a.bottom() : a.top()})};
        }
    }
    return best;
}

// From a shape towards a point that the connector must pass: straight out if the point is beside the shape.
static QPointF towards(const End &e, QPointF p) {
    if (!e.rect) return e.point;
    if (e.fixed) return *e.fixed;
    const QRectF r = *e.rect; QPointF c = r.center();
    if (p.y() >= r.top() && p.y() <= r.bottom()) c.setY(p.y()); else if (p.x() >= r.left() && p.x() <= r.right()) c.setX(p.x());
    return leave(e.outline, c, p);
}

QPolygonF route(const Style &style, const End &from, const End &to, const QList<QPointF> &waypoints) {
    const QString kind = style.value("edgeStyle");
    const bool square = kind.contains("orthogonal") || kind.contains("elbow") || kind.contains("entityRelation") || kind.contains("segment")
        || kind == "sideToSideEdgeStyle" || kind == "topToBottomEdgeStyle" || kind == "isometricEdgeStyle";
    if (square && waypoints.isEmpty() && !(from.rect && to.rect && *from.rect == *to.rect))
        return squareRoute(from, to, !kind.contains("elbow") ? Sides::Any : style.value("elbow") == "vertical" ? Sides::TopBottom : Sides::LeftRight);
    if (from.rect && to.rect && *from.rect == *to.rect && waypoints.isEmpty()) {     // a loop
        const QRectF r = *from.rect; const double x = r.right() + 30, y = r.top() - 30;
        return {{r.right(), r.center().y()}, {x, r.center().y()}, {x, y}, {r.center().x(), y}, {r.center().x(), r.top()}};
    }
    QPolygonF line;
    if (!square) {
        const QPointF next = waypoints.isEmpty() ? centre(to) : waypoints.first(), last = waypoints.isEmpty() ? centre(from) : waypoints.last();
        line << (from.rect && !from.fixed ? leave(from.outline, centre(from), next) : centre(from));
        line << waypoints;
        line << (to.rect && !to.fixed ? leave(to.outline, centre(to), last) : centre(to));
        return line;
    }
    QList<QPointF> all{towards(from, waypoints.first())};
    all.append(waypoints);
    all << towards(to, waypoints.last());
    bool level = std::abs(all[0].y() - all[1].y()) < .5 || (from.rect && !(all[1].x() >= from.rect->left() && all[1].x() <= from.rect->right()));
    addPoint(line, all[0]);
    for (int i = 1; i < all.size(); i++) {
        const QPointF a = all[i - 1], b = all[i];
        if (std::abs(a.x() - b.x()) > .5 && std::abs(a.y() - b.y()) > .5) {          // a corner is needed
            if (i == all.size() - 1 && to.rect) level = all.last().y() != std::clamp(all.last().y(), to.rect->top() + 1, to.rect->bottom() - 1);
            addPoint(line, level ? QPointF(b.x(), a.y()) : QPointF(a.x(), b.y()));
            level = !level;
        } else level = std::abs(a.x() - b.x()) > std::abs(a.y() - b.y());
        addPoint(line, b);
    }
    return line;
}

// ---- Drawing

static void paintArrow(QPainter &p, const QString &kind, double size, bool filled, QPointF tip, QPointF from, const QColor &colour, double width, double *shorten) {
    *shorten = 0;
    const double l = length(tip - from);
    if (kind == "none" || kind.isEmpty() || l < .01) return;
    const QPointF d = (tip - from) / l, n(-d.y(), d.x());
    const double s = size + width;
    auto at = [&](double back, double side) { return tip - d * back + n * side; };
    QPainterPath a;
    const QPen pen(colour, width, Qt::SolidLine, Qt::FlatCap, Qt::MiterJoin);
    const double slim = kind.endsWith("Thin") ? 3 : 2;
    if (kind.startsWith("open")) { a.moveTo(at(s, s / slim)); a.lineTo(tip); a.lineTo(at(s, -s / slim)); p.strokePath(a, pen); return; }
    if (kind.startsWith("ER")) {
        const bool many = kind.contains("many", Qt::CaseInsensitive), one = kind.contains("one", Qt::CaseInsensitive) || kind == "ERmandOne", zero = kind.contains("zero", Qt::CaseInsensitive);
        if (many) { a.moveTo(at(0, s)); a.lineTo(at(s, 0)); a.lineTo(at(0, -s)); }
        if (one || kind == "ERmandOne") { a.moveTo(at(s, s * .8)); a.lineTo(at(s, -s * .8)); }
        if (kind == "ERmandOne") { a.moveTo(at(s * .5, s * .8)); a.lineTo(at(s * .5, -s * .8)); }
        if (zero) a.addEllipse(at(s * 1.5, 0), s / 2, s / 2);
        p.strokePath(a, pen);
        return;
    }
    if (kind == "oval") a.addEllipse(tip, s / 2, s / 2);
    else if (kind.startsWith("diamond")) { a.moveTo(tip); a.lineTo(at(s, s / slim)); a.lineTo(at(2 * s, 0)); a.lineTo(at(s, -s / slim)); a.closeSubpath(); *shorten = 2 * s; }
    else if (kind.startsWith("block")) { a.moveTo(tip); a.lineTo(at(s, s / slim)); a.lineTo(at(s, -s / slim)); a.closeSubpath(); *shorten = s; }
    else { a.moveTo(tip); a.lineTo(at(s, s / slim)); a.lineTo(at(s * .75, 0)); a.lineTo(at(s, -s / slim)); a.closeSubpath(); *shorten = s * .75; }
    p.fillPath(a, filled ? colour : QColor(Qt::white));
    p.strokePath(a, pen);
}

void paintConnector(QPainter &p, const Style &st, const QPolygonF &points) {
    const QColor colour = st.color("strokeColor", Qt::black);
    if (points.size() < 2 || !colour.isValid()) return;
    const double width = std::max(.1, st.number("strokeWidth", 1));
    p.save();
    p.setOpacity(std::clamp(st.number("opacity", 100) / 100, 0.0, 1.0));
    QPolygonF line = points;
    double cutStart, cutEnd;
    paintArrow(p, st.value("startArrow", "none"), st.number("startSize", 6), st.flag("startFill", true), line.first(), line[1], colour, width, &cutStart);
    paintArrow(p, st.value("endArrow", "classic"), st.number("endSize", 6), st.flag("endFill", true), line.last(), line[line.size() - 2], colour, width, &cutEnd);
    auto cut = [](QPointF &end, QPointF next, double by) { const double l = length(next - end); if (l > .01) end += (next - end) / l * std::min(by, l * .9); };
    cut(line.first(), line[1], cutStart);
    cut(line.last(), line[line.size() - 2], cutEnd);

    QPainterPath path(line.first());
    if (st.flag("curved") && line.size() > 2) {
        for (int i = 1; i < line.size() - 2; i++) path.quadTo(line[i], (line[i] + line[i + 1]) / 2);
        path.quadTo(line[line.size() - 2], line.last());
    } else {
        const double r = st.flag("rounded") ? st.number("arcSize", 20) / 2 : 0;
        for (int i = 1; i < line.size() - 1; i++) {
            const QPointF in = line[i - 1] - line[i], out = line[i + 1] - line[i];
            const double a = length(in), b = length(out), k = std::min({r, a / 2, b / 2});
            if (k < .5) { path.lineTo(line[i]); continue; }
            path.lineTo(line[i] + in / a * k); path.quadTo(line[i], line[i] + out / b * k);
        }
        path.lineTo(line.last());
    }
    QPen pen(colour, width, Qt::SolidLine, Qt::FlatCap, Qt::MiterJoin);
    if (st.flag("dashed")) {
        QList<qreal> dashes;
        for (auto &d : st.value("dashPattern", "3 3").split(' ', Qt::SkipEmptyParts)) dashes.append(std::max(.1, d.toDouble()));
        if (dashes.size() % 2) dashes.append(dashes.last());
        if (!dashes.isEmpty()) pen.setDashPattern(dashes);
    }
    if (st.shape == "link" || st.shape == "flexArrow") {       // two lines
        pen.setWidthF(width + 4); p.strokePath(path, pen);
        p.strokePath(path, QPen(Qt::white, 4 - std::min(2.0, width), Qt::SolidLine, Qt::FlatCap, Qt::MiterJoin));
    } else p.strokePath(path, pen);
    p.restore();
}

// ---- Places along a route

static double total(const QPolygonF &r) { double l = 0; for (int i = 1; i < r.size(); i++) l += length(r[i] - r[i - 1]); return l; }

OnRoute nearestOnRoute(const QPolygonF &r, QPointF to) {
    OnRoute best; best.distance = 1e18;
    if (!r.isEmpty()) best = {r.first(), 0, length(to - r.first())};
    const double all = total(r); double before = 0;
    for (int i = 1; i < r.size(); i++) {
        const QPointF v = r[i] - r[i - 1]; const double l = length(v);
        if (l > 0) {
            const QPointF w = to - r[i - 1];
            const double t = std::clamp((w.x() * v.x() + w.y() * v.y()) / (l * l), 0.0, 1.0);
            const QPointF p = r[i - 1] + v * t; const double d = length(to - p);
            if (d < best.distance) best = {p, all > 0 ? 2 * (before + t * l) / all - 1 : 0, d};
        }
        before += l;
    }
    return best;
}

QPointF pointOnRoute(const QPolygonF &r, double position, double away) {
    if (r.isEmpty()) return {};
    double left = (position / 2 + .5) * total(r);
    for (int i = 1; i < r.size(); i++) {
        const QPointF v = r[i] - r[i - 1]; const double l = length(v);
        if (l > 0 && (left <= l || i == r.size() - 1)) return r[i - 1] + v * (left / l) + QPointF(v.y(), -v.x()) / l * away;
        left -= l;
    }
    return r.first();
}
