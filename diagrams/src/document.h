#pragma once
#include "route.h"
#include "style.h"
#include "xml.h"
#include <QHash>
#include <QPolygonF>
#include <QSet>

// A shape, connector or layer of the page that is shown. Made from the XML after every change, and never
// written back: changes go to the XML.
struct Cell {
    Node::Ptr node;                                            // the mxCell
    Node::Ptr holder;                                          // the element with the id and label; usually the same
    QString id, parent, source, target, label, styleText;
    Style::Ptr style;
    bool vertex = false, edge = false, visible = true;
    bool ink = false;                                          // handwriting
    int parentIndex = -1;
    QRectF rect;                                               // on the page, before rotation
    QPolygonF route;                                           // of a connector
    bool isShape() const { return vertex && !ink; }
};

struct Stroke { QPolygonF points; double width = 1.5; };
using Strokes = QList<Stroke>;

// A draw.io file. Everything this app does not know about stays in it as it was.
class Document {
public:
    static Document blank();
    bool load(const QByteArray &data, QString *error);
    QByteArray save() const;

    int pages() const { return m_pages.size(); }
    int page() const { return m_page; }
    QString pageName(int i) const;
    void setPageName(int i, const QString &name);
    void showPage(int i);
    void addPage();

    const QList<Cell> &cells() const { return m_cells; }       // in the order they are painted
    const Cell *find(const QString &id) const;
    QRectF bounds() const;
    QColor background() const;

    // What is where. `slack` is how far off a hit may be, in page units.
    const Cell *shapeAt(QPointF p, double slack = 0, const QSet<QString> &except = {}) const;
    const Cell *edgeAt(QPointF p, double slack) const;
    const Cell *inkAt(QPointF p, double slack) const;
    QString containerAt(QPointF p, const QSet<QString> &except = {}) const;    // the id of the group or layer there
    bool within(const QString &id, const QSet<QString> &ancestors) const;
    static bool isContainer(const Cell &c);

    // Changes. Each is one step for undo, unless made between begin() and end().
    void begin();
    void end();
    QString addShape(const QString &style, const QRectF &rect, const QString &label);
    // A side is 0 to 3: top, right, bottom, left; -1 leaves it to the route
    // An empty id leaves that end loose, at the point given for it (on the page)
    QString connect(const QString &from, const QString &to, const QString &style, int fromSide = -1, int toSide = -1, QPointF fromPoint = {}, QPointF toPoint = {});
    // One end of a connector goes to another shape (side as for connect), or with an empty id stays loose there
    void reconnect(const QString &edge, bool sourceEnd, const QString &to, int side, QPointF point = {});
    void move(const QSet<QString> &ids, QPointF by);           // connectors follow; a shape joins the group it lands in
    void resize(const QString &id, const QRectF &rect);
    void remove(const QSet<QString> &ids);
    QSet<QString> duplicate(const QSet<QString> &ids, QPointF by);
    void setLabel(const QString &id, const QString &plainText);
    void setStyle(const QSet<QString> &ids, const QString &key, const QString &value);
    void raise(const QSet<QString> &ids, bool toFront);
    bool step(const QSet<QString> &ids, bool forward);         // past the next thing it overlaps; false if there is none
    // See-through like a highlighter, or covering what is behind. On white it looks the same either way.
    void setSeeThrough(const QSet<QString> &ids, bool on);
    static bool isSeeThrough(const Cell &c);
    bool grid() const { return model() && model()->attr(u"grid", "1") != u"0"; }
    void setGrid(bool on) { if (model()) model()->set("grid", QString(on ? "1" : "0")); }
    // Handwriting belongs to a shape or connector, or with an empty owner to the page. It goes into the ink
    // cell `into` if that is given. Returns the ink cell.
    // This is quick however large the page is: only that one cell is touched.
    QString write(const Strokes &strokes, const QString &owner, const QString &into, const QColor &colour);
    QString write(const Stroke &stroke, const QString &owner, const QString &into, const QColor &colour) { return write(Strokes{stroke}, owner, into, colour); }
    bool eraseInk(const QPolygonF &along, double radius, QRectF *area = nullptr);      // whole strokes that the eraser touches
    QString addGroup(const QRectF &rect);                      // a box around what is there, which then belongs to it
    QString group(const QSet<QString> &ids);                   // draw.io's group: invisible, and moves what is in it
    QSet<QString> ungroup(const QString &id);                  // what was in it
    static bool isGroup(const Cell &c) { return c.isShape() && c.styleText.section(';', 0, 0) == u"group"; }
    static bool isLocked(const Cell &c) { return c.style->flag("locked", false); }

    // Where connectors would run if these shapes were at these places (for the preview while dragging)
    QList<QPolygonF> routesIf(const QHash<QString, QRectF> &places);
    QString inkOf(const QString &owner) const;                 // the ink cell of a shape or connector, if any
    static Strokes strokes(const Cell &ink);                   // on the page
    bool canUndo() const { return !m_undo.isEmpty(); }
    bool canRedo() const { return !m_redo.isEmpty(); }
    void undo();
    void redo();
    void mergeSteps() { if (m_undo.size() > 1) m_undo.removeLast(); }           // the last two changes become one to undo
    void takeBack();                                           // undo that cannot be redone
    quint64 lastStep() const { return m_undo.isEmpty() ? 0 : m_undo.last().id; }
    int redoSteps() const { return m_redo.size(); }
    quint64 revision() const { return m_revision; }

private:
    struct Step {                                              // how the page was: all of it, or just one cell
        quint64 id; int page; Node::Ptr model;
        QString cell; Node::Ptr before, after;                 // null: the cell was not there
    };
    Node::Ptr model() const { return m_pages.value(m_page); }
    Node::Ptr root() const { return model() ? model()->child(u"root") : Node::Ptr(); }
    void rebuild();
    void addStep(Step s);
    Step goBack(Step s, bool forward);                         // makes the page like this; returns the way back
    Node::Ptr newCell(const QString &parent);
    QString newId() const;
    QPointF origin(const QString &parent) const;               // what the coordinates of its children start from
    QString firstLayer() const;
    void setRect(Cell &c, const QRectF &rect);
    void setParent(Cell &c, const QString &parent);
    void setInk(Cell &c, const Strokes &strokes);
    QString commonParent(const QString &a, const QString &b) const;
    void routeEdge(Cell &c) const;
    void fitInk(const QString &owner, const QRectF &before, const QRectF &after);

    Node::Ptr m_file;                                          // mxfile
    QList<Node::Ptr> m_pages;                                  // an mxGraphModel for each diagram
    int m_page = 0, m_depth = 0;
    QList<Cell> m_cells;
    QHash<QString, int> m_index;
    QList<Step> m_undo, m_redo;
    quint64 m_steps = 0;
    quint64 m_revision = 0;
};
