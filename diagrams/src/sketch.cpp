#include "sketch.h"
#include <QLineF>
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

QString Sketch::style() const {
    const bool equal = std::abs(box.width() - box.height()) < .01;
    const QString fixed = equal ? "aspect=fixed;" : "";
    switch (kind) {
    case Rectangle: return "rounded=0;whiteSpace=wrap;html=1;" + fixed;
    case Ellipse: return "ellipse;whiteSpace=wrap;html=1;" + fixed;
    case Triangle: return "triangle;whiteSpace=wrap;html=1;" + (direction == "east" ? QString() : "direction=" + direction + ";");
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
    const double gap = length(line.last() - line.first());
    if (gap > .28 * size || total(line) < 1.8 * size) {        // open: a line, perhaps with an arrowhead
        QPolygonF shaft = *std::max_element(real.begin(), real.end(), [](auto &a, auto &b) { return total(a) < total(b); });
        if (length(shaft.last() - shaft.first()) < .5 * total(shaft)) return out;
        out.kind = Line; out.from = shaft.first(); out.to = shaft.last(); out.box = shaft.boundingRect();
        // With an arrowhead at one end, it points there
        double atStart = 0, atEnd = 0;
        for (auto &s : real) if (&s != &real[0] || real.size() == 1) { const QPointF m = s.boundingRect().center(); if (total(s) < .6 * total(shaft)) (length(m - shaft.first()) < length(m - shaft.last()) ? atStart : atEnd) += 1; }
        if (atStart > atEnd) std::swap(out.from, out.to);
        return out;
    }

    // A tail that runs on past the start would make the box too large: cut it off where the line meets itself
    if (line.size() > 8) {
        const QPolygonF even = evenly(line, 80);
        double least = 1e18; int a = 0, b = even.size() - 1;
        for (int i = 0; i < 12; i++) for (int k = even.size() - 12; k < even.size(); k++)
            if (const double d = length(even[i] - even[k]) + .02 * size * (i + even.size() - 1 - k) / 12; d < least) { least = d; a = i; b = k; }
        line = even.mid(a, b - a + 1);
        line << line.first();
        box = line.boundingRect();
    }
    if (box.width() < 1 || box.height() < 1) return out;

    const QPolygonF drawn = evenly(line, 72);
    const double w = box.width(), h = box.height();
    auto at = [&](double x, double y) { return QPointF(box.left() + x * w, box.top() + y * h); };
    auto closed = [&](std::initializer_list<QPointF> p) { QPolygonF q(p); q << q.first(); return evenly(q, 72); };
    double best = 1e18;
    auto attempt = [&](Kind kind, const QPolygonF &outline, double handicap, const QString &direction = {}, bool flipped = false) {
        const double m = misfit(drawn, outline) / std::hypot(w, h) * handicap;
        if (m < best) { best = m; out.kind = kind; out.direction = direction; out.flipped = flipped; }
    };
    attempt(Rectangle, closed({at(0, 0), at(1, 0), at(1, 1), at(0, 1)}), 1);
    QPolygonF round; for (int i = 0; i <= 72; i++) round << at(.5 + .5 * std::cos(i * M_PI / 36), .5 + .5 * std::sin(i * M_PI / 36));
    attempt(Ellipse, round, 1);
    attempt(Diamond, closed({at(.5, 0), at(1, .5), at(.5, 1), at(0, .5)}), 1);
    // The tip of a hand-drawn triangle is seldom in the middle
    for (double t : {.3, .5, .7}) {
        attempt(Triangle, closed({at(t, 0), at(1, 1), at(0, 1)}), 1, "north");
        attempt(Triangle, closed({at(t, 1), at(1, 0), at(0, 0)}), 1, "south");
        attempt(Triangle, closed({at(1, t), at(0, 0), at(0, 1)}), 1, "east");
        attempt(Triangle, closed({at(0, t), at(1, 0), at(1, 1)}), 1, "west");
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
