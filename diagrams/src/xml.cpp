#include "xml.h"
#include <QUrl>
#include <QXmlStreamReader>
#include <QXmlStreamWriter>
#include <cmath>
#include <zlib.h>

bool Node::has(QStringView key) const {
    for (auto &a : attrs) if (a.first == key) return true;
    return false;
}
QString Node::attr(QStringView key, const QString &fallback) const {
    for (auto &a : attrs) if (a.first == key) return a.second;
    return fallback;
}
double Node::number(QStringView key, double fallback) const {
    bool ok; double v = attr(key).toDouble(&ok);
    return ok && std::isfinite(v) ? v : fallback;
}
void Node::set(const QString &key, const QString &value) {
    for (auto &a : attrs) if (a.first == key) { a.second = value; return; }
    attrs.append({key, value});
}
void Node::set(const QString &key, double value) { set(key, numberText(value)); }
void Node::remove(QStringView key) {
    attrs.removeIf([&](auto &a) { return a.first == key; });
}
Node::Ptr Node::child(QStringView n) const {
    for (auto &c : children) if (c->name == n) return c;
    return {};
}
Node::Ptr Node::add(const QString &n) {
    auto c = std::make_shared<Node>(); c->name = n;
    children.append(c);
    return c;
}
Node::Ptr Node::copy() const {
    auto c = std::make_shared<Node>(*this);
    for (auto &child : c->children) child = child->copy();
    return c;
}

static Node::Ptr read(QXmlStreamReader &xml, int depth) {
    auto node = std::make_shared<Node>();
    node->name = xml.qualifiedName().toString();
    for (auto &a : xml.attributes()) node->attrs.append({a.qualifiedName().toString(), a.value().toString()});
    if (depth > 200) { xml.raiseError("nested too deeply"); return node; }
    while (!xml.atEnd()) {
        auto token = xml.readNext();
        if (token == QXmlStreamReader::StartElement) node->children.append(read(xml, depth + 1));
        else if (token == QXmlStreamReader::Characters) node->text += xml.text();
        else if (token == QXmlStreamReader::EndElement) break;
    }
    if (!node->children.isEmpty()) node->text.clear();
    return node;
}
Node::Ptr Node::parse(const QByteArray &data, QString *error) {
    QXmlStreamReader xml(data);
    xml.setNamespaceProcessing(false);
    Ptr root;
    if (xml.readNextStartElement()) root = read(xml, 0);
    if (xml.hasError() || !root) {
        if (error) *error = xml.hasError() ? xml.errorString() : QString("no content");
        return {};
    }
    return root;
}

static void write(QXmlStreamWriter &xml, const Node &n) {
    if (n.children.isEmpty() && n.text.isEmpty()) xml.writeEmptyElement(n.name);
    else xml.writeStartElement(n.name);
    for (auto &a : n.attrs) xml.writeAttribute(a.first, a.second);
    if (n.children.isEmpty() && n.text.isEmpty()) return;
    if (n.children.isEmpty()) xml.writeCharacters(n.text);
    for (auto &c : n.children) write(xml, *c);
    xml.writeEndElement();
}
QByteArray Node::toXml(bool indent) const {
    QByteArray out;
    QXmlStreamWriter xml(&out);
    xml.setAutoFormatting(indent);
    xml.setAutoFormattingIndent(2);
    write(xml, *this);
    out = out.trimmed();
    return out;
}

QString numberText(double v) {
    if (!std::isfinite(v)) return "0";
    QString s = QString::number(std::round(v * 100) / 100, 'f', 2);
    while (s.endsWith('0')) s.chop(1);
    if (s.endsWith('.')) s.chop(1);
    return s == "-0" ? "0" : s;
}

QString pack(const QString &text) {
    QByteArray in = QUrl::toPercentEncoding(text, "!*'()");    // what JavaScript's encodeURIComponent leaves alone
    z_stream z = {};
    if (deflateInit2(&z, Z_DEFAULT_COMPRESSION, Z_DEFLATED, -15, 8, Z_DEFAULT_STRATEGY) != Z_OK) return {};
    QByteArray out(deflateBound(&z, in.size()), 0);
    z.next_in = reinterpret_cast<Bytef *>(in.data()); z.avail_in = in.size();
    z.next_out = reinterpret_cast<Bytef *>(out.data()); z.avail_out = out.size();
    int r = deflate(&z, Z_FINISH);
    out.resize(z.total_out);
    deflateEnd(&z);
    return r == Z_STREAM_END ? QString::fromLatin1(out.toBase64()) : QString();
}

QString unpack(const QString &packed) {
    auto decoded = QByteArray::fromBase64Encoding(packed.trimmed().toLatin1(), QByteArray::AbortOnBase64DecodingErrors);
    if (!decoded) return {};
    QByteArray in = *decoded, out, chunk(1 << 16, 0);
    z_stream z = {};
    if (in.isEmpty() || inflateInit2(&z, -15) != Z_OK) return {};
    z.next_in = reinterpret_cast<Bytef *>(in.data()); z.avail_in = in.size();
    int r;
    do {
        z.next_out = reinterpret_cast<Bytef *>(chunk.data()); z.avail_out = chunk.size();
        r = inflate(&z, Z_NO_FLUSH);
        out.append(chunk.constData(), chunk.size() - z.avail_out);
    } while (r == Z_OK && out.size() < (100 << 20));          // no diagram is larger; a crafted file could be
    inflateEnd(&z);
    return r == Z_STREAM_END ? QUrl::fromPercentEncoding(out) : QString();
}
