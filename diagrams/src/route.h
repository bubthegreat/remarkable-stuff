#pragma once
#include "style.h"
#include <QPainter>
#include <QPainterPath>
#include <QPolygonF>
#include <optional>

// One end of a connector: a shape it is attached to, or a loose point.
struct End {
    std::optional<QRectF> rect;
    QPainterPath outline;                                      // of the shape, if attached
    QPointF point;                                             // if loose
    std::optional<QPointF> fixed;                              // attached at this point of the shape
    QString only;                                              // the sides it may use, such as "eastwest"; empty for all
};

// From a point inside the shape towards another: where the line crosses the border
QPointF leave(const QPainterPath &outline, QPointF inside, QPointF outside);
QPolygonF route(const Style &style, const End &from, const End &to, const QList<QPointF> &waypoints);
void paintConnector(QPainter &p, const Style &style, const QPolygonF &route);

struct OnRoute { QPointF point; double position = 0, distance = 0; };   // position is -1 at the start, 1 at the end
OnRoute nearestOnRoute(const QPolygonF &route, QPointF to);
QPointF pointOnRoute(const QPolygonF &route, double position, double away = 0);   // draw.io's rule for labels
