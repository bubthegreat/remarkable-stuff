#include "style.h"
#include <QRegularExpression>
#include <cmath>

// draw.io's default.xml, reduced to what this app draws.
static const QHash<QString, QString> &namedStyles() {
    static const QHash<QString, QString> s = {
        {"text", "fillColor=none;strokeColor=none;align=left;verticalAlign=top"},
        {"edgeLabel", "fillColor=none;strokeColor=none;align=left;verticalAlign=top;labelBackgroundColor=#ffffff;fontSize=11"},
        {"label", "fontStyle=1;align=left;verticalAlign=middle;spacing=2;spacingLeft=52;rounded=1"},
        {"icon", "shape=label;align=center;verticalAlign=top;spacingTop=52"},
        {"swimlane", "shape=swimlane;fontSize=12;fontStyle=1;startSize=23;verticalAlign=top"},
        {"group", "verticalAlign=top;fillColor=none;strokeColor=none;pointerEvents=0"},
        {"ellipse", "shape=ellipse"},
        {"rhombus", "shape=rhombus"},
        {"triangle", "shape=triangle"},
        {"line", "shape=line;strokeWidth=4;labelBackgroundColor=#ffffff;verticalAlign=top;spacingTop=8"},
        {"image", "shape=image;labelBackgroundColor=#ffffff;verticalAlign=top;verticalLabelPosition=bottom"},
        {"roundImage", "shape=image"},
        {"arrow", "shape=arrow"},
    };
    return s;
}

static void apply(QHash<QString, QString> &into, const QString &text) {
    for (const QString &part : text.split(';', Qt::SkipEmptyParts)) {
        int eq = part.indexOf('=');
        if (eq > 0) into.insert(part.left(eq).trimmed(), part.mid(eq + 1));
        else if (auto it = namedStyles().find(part.trimmed()); it != namedStyles().end()) apply(into, *it);
    }
}

Style::Ptr Style::of(const QString &text, bool edge) {
    static QHash<QString, Ptr> cache[2];
    auto &known = cache[edge];
    if (auto it = known.find(text); it != known.end()) return *it;
    if (known.size() > 5000) known.clear();
    auto s = std::make_shared<Style>();
    if (edge) s->m_values.insert("endArrow", "classic");
    apply(s->m_values, text);
    s->shape = s->m_values.value("shape", edge ? "connector" : "rectangle");
    known.insert(text, s);
    return s;
}

double Style::number(const QString &key, double fallback) const {
    auto it = m_values.find(key);
    if (it == m_values.end()) return fallback;
    bool ok; double v = it->toDouble(&ok);
    return ok && std::isfinite(v) ? v : fallback;
}
bool Style::flag(const QString &key, bool fallback) const {
    auto it = m_values.find(key);
    return it == m_values.end() ? fallback : *it == "1" || *it == "true";
}

QColor Style::parseColor(const QString &text, const QColor &fallback) {
    QString t = text.trimmed();
    if (t.startsWith("light-dark(")) t = t.mid(11).section(',', 0, t.contains("rgb") ? 2 : 0).trimmed();   // the light one
    if (t == "none" || t == "transparent") return {};
    if (t.isEmpty() || t == "default" || t == "inherit") return fallback;
    static const QRegularExpression rgb(R"(^rgba?\(\s*(\d+)\s*,\s*(\d+)\s*,\s*(\d+)\s*(?:,\s*([\d.]+)\s*)?\))");
    if (auto m = rgb.match(t); m.hasMatch()) {
        const double alpha = m.captured(4).isEmpty() ? 1 : std::min(1.0, m.captured(4).toDouble());
        if (alpha == 0) return {};
        QColor c(qMin(255, m.captured(1).toInt()), qMin(255, m.captured(2).toInt()), qMin(255, m.captured(3).toInt()));
        c.setAlphaF(alpha);
        return c;
    }
    QColor c = QColor::fromString(t);
    return c.isValid() ? c : fallback;
}
QColor Style::color(const QString &key, const QColor &fallback) const {
    auto it = m_values.find(key);
    return it == m_values.end() ? fallback : parseColor(*it, fallback);
}

QString Style::with(const QString &text, const QString &key, const QString &value) {
    QStringList parts = text.split(';', Qt::SkipEmptyParts);
    bool done = value.isEmpty();
    for (int i = 0; i < parts.size(); i++) {
        if (parts[i].section('=', 0, 0) != key || !parts[i].contains('=')) continue;
        if (done) parts.removeAt(i--);
        else { parts[i] = key + '=' + value; done = true; }
    }
    if (!done) parts.append(key + '=' + value);
    return parts.isEmpty() ? QString() : parts.join(';') + ';';
}
