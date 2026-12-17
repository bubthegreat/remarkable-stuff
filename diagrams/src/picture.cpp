#include "picture.h"
#include "route.h"
#include "shapes.h"
#include <QBuffer>
#include <QPdfWriter>
#include <cmath>

void paintCells(QPainter &p, const Document &doc, const QRectF &part) {
    for (const Cell &c : doc.cells()) {
        if (!c.visible || !(c.vertex || c.edge)) continue;
        const double turn = c.vertex ? c.style->number("rotation", 0) : 0;
        const double reach = 12 + c.style->number("strokeWidth", 1) + (turn ? std::hypot(c.rect.width(), c.rect.height()) / 2 : 0);
        const QRectF box = c.rect.adjusted(-reach, -reach, reach, reach);
        const bool near = part.isNull() || (box.right() > part.left() && box.left() < part.right() && box.bottom() > part.top() && box.top() < part.bottom());
        if (c.edge) {
            if (near) paintConnector(p, *c.style, c.route);
            if (!c.label.isEmpty()) {
                auto g = c.node->child(u"mxGeometry");
                QPointF at = pointOnRoute(c.route, g ? g->number(u"x") : 0, g ? g->number(u"y") : 0);
                if (g) for (auto &o : g->children) if (o->attr(u"as") == u"offset") at += QPointF(o->number(u"x"), o->number(u"y"));
                const QString text = c.style->has("labelBackgroundColor") ? c.styleText : c.styleText + ";labelBackgroundColor=#ffffff;";
                paintLabel(p, *Style::of(c.style->has("fontSize") ? text : text + ";fontSize=11;", true), QRectF(at, QSizeF()), c.label);
            }
            continue;
        }
        if (near && !(c.styleText.startsWith("edgeLabel") || c.rect.isEmpty())) paintShape(p, *c.style, c.rect);
        if (!c.label.isEmpty() && (part.isNull() || box.adjusted(-200, -200, 200, 200).intersects(part))) paintLabel(p, *c.style, c.rect, c.label);
    }
}

// A page is as large as what is on it, but never smaller than the tablet's screen, so that a small diagram is not
// blown up. 100 units are an inch, as in draw.io; that is also the size at 100 % in the app.
QByteArray pdfOf(Document doc, const QByteArray &file, const QString &name) {
    static constexpr double unit = .72, screenWidth = 1620 / 226. * 72, screenHeight = 2160 / 226. * 72, most = 14400, margin = 24;
    QByteArray out;
    QBuffer buffer(&out);
    buffer.open(QBuffer::WriteOnly);
    QPdfWriter pdf(&buffer);
    pdf.setTitle(name);
    pdf.setCreator("diagrams");
    pdf.setResolution(72);
    pdf.setPageMargins(QMarginsF());
    pdf.addFileAttachment(name + ".drawio", file, "application/vnd.jgraph.mxfile");
    QPainter p;
    for (int i = 0; i < doc.pages(); i++) {
        doc.showPage(i);
        const QRectF all = doc.bounds().adjusted(-margin, -margin, margin, margin);
        const double k = std::min({unit, most / all.width(), most / all.height()});
        const QSizeF size(std::max(screenWidth, all.width() * k), std::max(screenHeight, all.height() * k));
        pdf.setPageSize(QPageSize(size, QPageSize::Point, {}, QPageSize::ExactMatch));
        if (i == 0) { if (!p.begin(&pdf)) return {}; } else if (!pdf.newPage()) return {};
        p.resetTransform();
        if (doc.background() != Qt::white) p.fillRect(QRectF(QPointF(), size), doc.background());
        p.setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing | QPainter::SmoothPixmapTransform);
        p.translate(size.width() / 2, size.height() / 2);
        p.scale(k, k);
        p.translate(-all.center());
        paintCells(p, doc);
    }
    return p.end() ? out : QByteArray();
}
