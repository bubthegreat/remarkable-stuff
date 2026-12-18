#include "sketch.h"
#include "xml.h"
#include <QLineF>
#include <QPainterPath>
#include <algorithm>
#include <cmath>

static double length(QPointF v) { return std::hypot(v.x(), v.y()); }
static double total(const QPolygonF &p) { double l = 0; for (int i = 1; i < p.size(); i++) l += length(p[i] - p[i - 1]); return l; }

// n points at equal distances along the line
static QPolygonF evenly(const QPolygonF &p, int n) {
    const double step = total(p) / (n - 1);
    if (p.size() < 2 || step <= 0) return p;
    QPolygonF out{p.first()};
    double left = step;
    for (int i = 1; i < p.size(); i++) {
        QPointF a = p[i - 1]; double l = length(p[i] - a);
        while (l >= left && out.size() < n) { a += (p[i] - a) * (left / l); out << a; l = length(p[i] - a); left = step; }
        left -= l;
    }
    while (out.size() < n) out << p.last();
    return out;
}

// Strokes that were drawn one after the other, as one line: each goes on where the last one ended, as far as possible
static QPolygonF chained(QList<QPolygonF> strokes) {
    std::stable_sort(strokes.begin(), strokes.end(), [](auto &a, auto &b) { return total(a) > total(b); });
    QPolygonF line = strokes.takeFirst();
    while (!strokes.isEmpty()) {
        int best = 0, how = 0; double least = 1e18;
        for (int i = 0; i < strokes.size(); i++) {
            const QPointF ends[4] = {strokes[i].first() - line.last(), strokes[i].last() - line.last(), strokes[i].last() - line.first(), strokes[i].first() - line.first()};
            for (int k = 0; k < 4; k++) if (const double d = length(ends[k]); d < least) { least = d; best = i; how = k; }
        }
        QPolygonF s = strokes.takeAt(best);
        if (how == 1 || how == 3) std::reverse(s.begin(), s.end());
        line = how < 2 ? QPolygonF(line + s) : QPolygonF(s + line);
    }
    return line;
}

static double away(QPointF p, const QPolygonF &line) {
    double best = 1e18;
    for (int i = 1; i < line.size(); i++) {
        const QPointF v = line[i] - line[i - 1], w = p - line[i - 1]; const double l = v.x() * v.x() + v.y() * v.y();
        const double t = l > 0 ? std::clamp((w.x() * v.x() + w.y() * v.y()) / l, 0.0, 1.0) : 0;
        best = std::min(best, length(p - (line[i - 1] + v * t)));
    }
    return best;
}
// How badly two outlines fit: the mean distance, looked at from both
static double misfit(const QPolygonF &a, const QPolygonF &b) {
    double sum = 0;
    for (auto &p : a) sum += away(p, b) / a.size();
    for (auto &p : b) sum += away(p, a) / b.size();
    return sum / 2;
}

static double angleOf(QPointF v) { return std::atan2(v.y(), v.x()); }
static double turn(QPointF a, QPointF b) {                     // between two directions, 0 to pi
    double d = std::abs(angleOf(b) - angleOf(a));
    return d > M_PI ? 2 * M_PI - d : d;
}

// Where a closed outline turns sharply: a circle has none, a square four, even with round corners. The outline is
// n points at equal distances, the last the same as the first.
static QList<int> corners(const QPolygonF &loop) {
    const int n = loop.size() - 1, k = std::max(3, n / 16);
    QList<double> bend(n);
    for (int i = 0; i < n; i++) bend[i] = turn(loop[i] - loop[((i - k) % n + n) % n], loop[(i + k) % n] - loop[i]);
    QList<int> out;
    for (int i = 0; i < n; i++) {
        if (bend[i] < 55 * M_PI / 180) continue;
        bool top = true;                                       // the sharpest in its neighbourhood
        for (int d = -k; d <= k && top; d++) if (d && (bend[((i + d) % n + n) % n] > bend[i] || (bend[((i + d) % n + n) % n] == bend[i] && d < 0))) top = false;
        if (top) out << i;
    }
    return out;
}

// The part of a line that goes once around: from the point where it starts to where it first comes back. Empty if
// it does not come back. People start anywhere, and often go on past the start or stop short of it.
static QPolygonF loopOf(const QPolygonF &line, double size) {
    const QPolygonF e = evenly(line, 120);
    const int n = e.size();
    int bestI = -1, bestJ = -1;
    for (int i = 0; i < n * .45; i++)
        for (int j = n - 1; j >= i + n * .5; j--)
            if (length(e[i] - e[j]) < .1 * size && (bestI < 0 || j - i > bestJ - bestI)) { bestI = i; bestJ = j; break; }
    if (bestI >= 0) { QPolygonF l = e.mid(bestI, bestJ - bestI + 1); l << l.first(); return l; }
    if (length(line.last() - line.first()) <= .28 * size && total(line) >= 1.8 * size) { QPolygonF l = line; l << l.first(); return l; }
    return {};
}

// Where a stroke doubles back on itself, as at the tip of an arrowhead drawn in the same stroke: the first such place
// coming from the long part, which is the shaft. The barbs double back too, close by: the tip is the point there that
// is furthest from the other end of the shaft. -1 if none.
static int doublesBack(const QPolygonF &e) {
    const int n = e.size(), k = 3;
    auto sharp = [&](int i) { return turn(e[i] - e[i - k], e[i + k] - e[i]) > 125 * M_PI / 180; };
    auto furthest = [&](int from, int to, QPointF other) {
        int best = from; for (int i = std::max(0, from); i <= std::min(n - 1, to); i++) if (length(e[i] - other) > length(e[best] - other)) best = i; return best; };
    for (int i = std::max(k, n / 2); i < n - k; i++) if (sharp(i)) return furthest(i - k, i + k, e.first());      // the head at the end
    for (int i = std::min(n / 2, n - k - 1); i >= k; i--) if (sharp(i)) return furthest(i - k, i + k, e.last());   // or at the start
    return -1;
}

QString Sketch::style() const {
    const bool equal = std::abs(box.width() - box.height()) < .01;
    const QString fixed = equal ? "aspect=fixed;" : "";
    switch (kind) {
    case Rectangle: return "rounded=0;whiteSpace=wrap;html=1;" + fixed;
    case Ellipse: return "ellipse;whiteSpace=wrap;html=1;" + fixed;
    case Triangle:
        if ((direction == "north" || direction == "south") && std::abs(tip - .5) > .12)       // draw.io's own triangle has its tip in the middle
            return QString("shape=mxgraph.basic.acute_triangle;dx=%1;whiteSpace=wrap;html=1;").arg(numberText(tip)) + (direction == "south" ? "flipV=1;" : "");
        return "triangle;whiteSpace=wrap;html=1;" + (direction == "east" ? QString() : "direction=" + direction + ";");
    case RightTriangle: return QString("shape=mxgraph.basic.orthogonal_triangle;whiteSpace=wrap;html=1;") + (flipH ? "flipH=1;" : "") + (flipV ? "flipV=1;" : "");
    case Diamond: return "rhombus;whiteSpace=wrap;html=1;";
    case Parallelogram: return QString("shape=parallelogram;perimeter=parallelogramPerimeter;whiteSpace=wrap;html=1;fixedSize=1;") + (flipped ? "flipH=1;" : "");
    default: return {};
    }
}

Sketch Sketch::read(const QList<QPolygonF> &strokes) {
    Sketch out;
    QList<QPolygonF> real;
    for (auto &s : strokes) if (s.size() >= 2 && total(s) > 4) real.append(s);
    if (real.isEmpty()) return out;

    QPolygonF line = chained(real);
    QRectF box = line.boundingRect();
    const double size = std::hypot(box.width(), box.height());
    QPolygonF loop = loopOf(line, size);
    if (loop.isEmpty()) {                                      // open: a line, perhaps with an arrowhead
        QPolygonF shaft = *std::max_element(real.begin(), real.end(), [](auto &a, auto &b) { return total(a) < total(b); });
        const QPolygonF even = evenly(shaft, 60);
        bool headAtEnd = false, headAtStart = false;
        if (const int back = doublesBack(even); back > 0) {     // the head in the same stroke
            if (back > even.size() * .55) { shaft = even.mid(0, back + 1); headAtEnd = true; }
            else if (back < even.size() * .45) { shaft = even.mid(back); headAtStart = true; }
            else return out;
        }
        if (length(shaft.last() - shaft.first()) < .6 * total(shaft)) return out;
        out.kind = Line; out.from = shaft.first(); out.to = shaft.last(); out.box = shaft.boundingRect();
        // Strokes of their own near one end: an arrowhead there
        const double reach = .35 * total(shaft);
        for (auto &s : real) if (total(s) < .6 * total(shaft) && s != shaft) {
            const QPointF m = s.boundingRect().center();
            if (length(m - shaft.last()) < reach && length(m - shaft.last()) < length(m - shaft.first())) headAtEnd = true;
            else if (length(m - shaft.first()) < reach) headAtStart = true;
        }
        if (headAtStart && !headAtEnd) std::swap(out.from, out.to);
        out.head = headAtStart != headAtEnd;
        return out;
    }
    line = loop;
    box = line.boundingRect();
    if (box.width() < 1 || box.height() < 1) return out;

    const QPolygonF drawn = evenly(line, 72);
    const QList<int> sharp = corners(drawn);
    const double w = box.width(), h = box.height();
    auto at = [&](double x, double y) { return QPointF(box.left() + x * w, box.top() + y * h); };
    auto closed = [&](std::initializer_list<QPointF> p) { QPolygonF q(p); q << q.first(); return evenly(q, 72); };
    double best = 1e18;
    auto attempt = [&](Kind kind, const QPolygonF &outline, double handicap, const QString &direction = {}, bool flipped = false, bool flipV = false, double tip = .5) {
        const double m = misfit(drawn, outline) / std::hypot(w, h) * handicap;
        if (m < best) { best = m; out.kind = kind; out.direction = direction; out.flipped = out.flipH = flipped; out.flipV = flipV; out.tip = tip; }
    };
    // A triangle, made from three of its corners as they were drawn. Where the stroke closes it often leaves a small
    // kink, which looks like one more corner: so the three that fit best.
    QPointF c[3]; double fit = 1e18;
    if (sharp.size() >= 3 && sharp.size() <= 7)
        for (int a = 0; a < sharp.size(); a++) for (int b = a + 1; b < sharp.size(); b++) for (int d = b + 1; d < sharp.size(); d++) {
            const QPolygonF tri{drawn[sharp[a]], drawn[sharp[b]], drawn[sharp[d]], drawn[sharp[a]]};
            if (const double m = misfit(drawn, evenly(tri, 72)) / std::hypot(w, h); m < fit) { fit = m; c[0] = tri[0]; c[1] = tri[1]; c[2] = tri[2]; }
        }
    {
        if (fit < .035) {
            // Along the page, measured by the triangle's own size: a right triangle's legs are two sides of its box
            auto level = [&](QPointF v) { return std::abs(v.y()) < .1 * h && std::abs(v.x()) > .5 * w; };
            auto upright = [&](QPointF v) { return std::abs(v.x()) < .1 * w && std::abs(v.y()) > .5 * h; };
            for (int i = 0; i < 3; i++) {                     // a right angle with its sides along the page
                const QPointF a = c[(i + 1) % 3] - c[i], b = c[(i + 2) % 3] - c[i];
                if ((level(a) && upright(b)) || (upright(a) && level(b))) {
                    out.kind = RightTriangle; out.flipH = c[i].x() > box.center().x(); out.flipV = c[i].y() < box.center().y(); out.box = box;
                    return out;
                }
            }
            for (int i = 0; i < 3; i++) {                     // a base along the page, and its tip anywhere
                const QPointF a = c[(i + 1) % 3], b = c[(i + 2) % 3], apex = c[i];
                if (level(b - a)) {
                    out.kind = Triangle; out.direction = apex.y() < (a.y() + b.y()) / 2 ? "north" : "south";
                    out.tip = std::clamp((apex.x() - box.left()) / w, 0.0, 1.0); out.box = box;
                    if (out.tip < .1 || out.tip > .9) {     // the tip above a corner of the base: a right angle there
                        out.kind = RightTriangle; out.flipH = out.tip > .5; out.flipV = out.direction == "south"; out.direction.clear();
                    }
                    return out;
                }
            }
        }
    }
    if (sharp.size() >= 3 && sharp.size() <= 5)                // corners: never a circle
        attempt(Rectangle, closed({at(0, 0), at(1, 0), at(1, 1), at(0, 1)}), 1);
    else {
        attempt(Rectangle, closed({at(0, 0), at(1, 0), at(1, 1), at(0, 1)}), sharp.size() < 2 ? 1.6 : 1);   // no corners: hardly a box
        for (double r : {.15, .3}) {                           // a box drawn quickly has round corners, but still straight sides
            QPainterPath p; p.addRoundedRect(box, r * std::min(w, h), r * std::min(w, h));
            QPolygonF q; for (int i = 0; i <= 72; i++) q << p.pointAtPercent(i / 72.);
            attempt(Rectangle, q, 1);
        }
        QPolygonF round; for (int i = 0; i <= 72; i++) round << at(.5 + .5 * std::cos(i * M_PI / 36), .5 + .5 * std::sin(i * M_PI / 36));
        attempt(Ellipse, round, 1);
    }
    attempt(Diamond, closed({at(.5, 0), at(1, .5), at(.5, 1), at(0, .5)}), 1);
    // The tip of a hand-drawn triangle is seldom in the middle
    for (double t : {.2, .3, .5, .7, .8}) {
        attempt(Triangle, closed({at(t, 0), at(1, 1), at(0, 1)}), 1, "north", false, false, t);
        attempt(Triangle, closed({at(t, 1), at(1, 0), at(0, 0)}), 1, "south", false, false, t);
        attempt(Triangle, closed({at(1, t), at(0, 0), at(0, 1)}), 1, "east");
        attempt(Triangle, closed({at(0, t), at(1, 0), at(1, 1)}), 1, "west");
    }
    for (bool right : {false, true}) for (bool below : {false, true}) {      // the corner with the right angle
        const QPointF corner = at(right, !below), across = at(!right, !below), up = at(right, below);
        attempt(RightTriangle, closed({corner, across, up}), 1, {}, right, below);
    }
    for (double lean : {.2, .3, .4}) {                         // must fit clearly better than a crooked box
        attempt(Parallelogram, closed({at(lean, 0), at(1, 0), at(1 - lean, 1), at(0, 1)}), 1.35, {}, false);
        attempt(Parallelogram, closed({at(0, 0), at(1 - lean, 0), at(1, 1), at(lean, 1)}), 1.35, {}, true);
    }
    if (best > .055) { out.kind = None; return out; }
    if ((out.kind == Rectangle || out.kind == Ellipse) && std::abs(w - h) < .17 * std::max(w, h)) {      // meant to be equal
        const double s = (w + h) / 2; const QPointF m = box.center();
        box = QRectF(m.x() - s / 2, m.y() - s / 2, s, s);
    }
    out.box = box;
    return out;
}
