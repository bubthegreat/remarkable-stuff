#pragma once
#include "style.h"
#include "xml.h"
#include <QPainter>
#include <QPainterPath>

// The drawings of draw.io's shape libraries (assets/stencils.json). Names are like "mxgraph.aws4.lambda".
namespace Stencils {
void load(const QByteArray &json);
Node::Ptr find(const QString &name);                  // null if there is none
Node::Ptr inlined(const QString &shape);              // the drawing inside a "stencil(...)" shape, or null
}

// The border of a shape that connectors end at, in the coordinates of the rectangle, rotation included.
QPainterPath shapeOutline(const Style &style, const QRectF &rect);

// Whether the shape is drawn as draw.io draws it. Any other is drawn as a box with its name.
bool shapeIsKnown(const Style &style);

void paintShape(QPainter &p, const Style &style, const QRectF &rect);
void paintLabel(QPainter &p, const Style &style, const QRectF &rect, const QString &label);
QString plainLabel(const Style &style, const QString &label);          // without the HTML
QString labelFromPlain(const Style &style, const QString &plain);

void svgArc(QPainterPath &path, double rx, double ry, double turn, bool large, bool sweep, QPointF to);
