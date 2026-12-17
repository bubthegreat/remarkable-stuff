#pragma once
#include <QByteArray>
#include <QList>
#include <QString>
#include <memory>

// A small XML tree. Unlike Qt's, it keeps the attributes in order, so that a file we did not change much
// also does not look much changed.
struct Node {
    using Ptr = std::shared_ptr<Node>;
    QString name, text;                         // text is used for elements without child elements
    QList<std::pair<QString, QString>> attrs;
    QList<Ptr> children;

    bool has(QStringView key) const;
    QString attr(QStringView key, const QString &fallback = {}) const;
    double number(QStringView key, double fallback = 0) const;
    void set(const QString &key, const QString &value);
    void set(const QString &key, double value);
    void remove(QStringView key);
    Ptr child(QStringView name) const;
    Ptr add(const QString &name);
    Ptr copy() const;

    static Ptr parse(const QByteArray &xml, QString *error = nullptr);
    QByteArray toXml(bool indent = true) const;
};

QString numberText(double value);               // as draw.io writes it: no trailing zeros, two decimals

// draw.io's packing of text inside files: URI encoding, raw deflate, base64. unpack returns an empty string for
// anything that is not packed this way.
QString pack(const QString &text);
QString unpack(const QString &packed);
