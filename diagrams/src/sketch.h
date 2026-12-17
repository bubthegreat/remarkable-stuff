#pragma once
#include <QList>
#include <QPolygonF>
#include <QRectF>
#include <QString>

// Turns a rough drawing into a shape.
struct Sketch {
    enum Kind { None, Rectangle, Ellipse, Triangle, Diamond, Parallelogram, Line } kind = None;
    QRectF box;
    QString direction;                                         // where a triangle points: "north", "east", "south", "west"
    bool flipped = false;                                      // a parallelogram that leans to the left
    QPointF from, to;                                          // of a line
    QString style() const;                                     // of the draw.io shape

    static Sketch read(const QList<QPolygonF> &strokes);       // one drawing, in one or more strokes
};
