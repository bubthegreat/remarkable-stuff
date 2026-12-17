#pragma once
#include <QColor>
#include <QHash>
#include <QString>
#include <memory>

// The style of a cell, such as "rounded=1;fillColor=#ffffff;". Names without a value ("ellipse") stand for a set
// of defaults. Styles are shared and cached by their text.
class Style {
public:
    using Ptr = std::shared_ptr<const Style>;
    static Ptr of(const QString &text, bool edge);

    QString shape;                                             // what to draw: "rectangle", "ellipse", "mxgraph.aws4.lambda", …
    bool has(const QString &key) const { return m_values.contains(key); }
    QString value(const QString &key, const QString &fallback = {}) const { return m_values.value(key, fallback); }
    double number(const QString &key, double fallback) const;
    bool flag(const QString &key, bool fallback = false) const;
    QColor color(const QString &key, const QColor &fallback) const;   // an invalid colour means "none"

    // The text with one value changed; an empty value removes the key.
    static QString with(const QString &text, const QString &key, const QString &value);
    static QColor parseColor(const QString &text, const QColor &fallback);

private:
    QHash<QString, QString> m_values;
};
