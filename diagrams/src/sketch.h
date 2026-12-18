#pragma once
#include <QList>
#include <QPolygonF>
#include <QRectF>
#include <QString>

// Turns a rough drawing into a shape.
struct Sketch {
    enum Kind { None, Rectangle, Ellipse, Triangle, Diamond, Parallelogram, Line, RightTriangle } kind = None;
    QRectF box;
    QString direction;                                         // where a triangle points: "north", "east", "south", "west"
    double tip = .5;                                           // where along its base a triangle that points north or south has its tip
    bool flipped = false;                                      // a parallelogram that leans to the left
    bool flipH = false, flipV = false;                         // where a right triangle has its right angle: bottom left unless flipped
    QPointF from, to;                                          // of a line
    bool head = false;                                         // a line with an arrowhead, at `to`
    QString style() const;                                     // of the draw.io shape

    static Sketch read(const QList<QPolygonF> &strokes);       // one drawing, in one or more strokes
};
