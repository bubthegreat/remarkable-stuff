#pragma once
#include "document.h"
#include "pen.h"
#include <QElapsedTimer>
#include <QImage>
#include <QQuickPaintedItem>
#include <QTimer>

// The endless canvas. Fingers select, move, resize, pan and zoom. The marker writes: on the shape under it, or
// on the canvas. With the tools "connect", "erase" and "place" both do what the tool says.
class Canvas : public QQuickPaintedItem {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(QString path READ path NOTIFY fileChanged)
    Q_PROPERTY(QString title READ title NOTIFY fileChanged)
    Q_PROPERTY(int page READ page NOTIFY changed)
    Q_PROPERTY(int pages READ pages NOTIFY changed)
    Q_PROPERTY(QString tool READ tool WRITE setTool NOTIFY toolChanged)
    Q_PROPERTY(bool canUndo READ canUndo NOTIFY changed)
    Q_PROPERTY(bool canRedo READ canRedo NOTIFY changed)
    Q_PROPERTY(QString selected READ selected NOTIFY selectionChanged)      // "", "shape", "connector", "ink" or "several"
    Q_PROPERTY(QRectF selectedArea READ selectedArea NOTIFY selectionChanged)   // on the screen
    Q_PROPERTY(bool closeUp READ closeUp NOTIFY toolChanged)                // writing on one shape, zoomed in on it
    Q_PROPERTY(bool grid READ grid WRITE setGrid NOTIFY changed)
    Q_PROPERTY(int zoomPercent READ zoomPercent NOTIFY viewChanged)
    Q_PROPERTY(QString selectMode READ selectMode WRITE setSelectMode NOTIFY toolChanged)     // "box" or "lasso"
    Q_PROPERTY(QString connector READ connector WRITE setConnector NOTIFY toolChanged)       // the style of new connectors
    Q_PROPERTY(bool locked READ locked NOTIFY selectionChanged)            // something selected is locked
    Q_PROPERTY(bool group READ isGroup NOTIFY selectionChanged)            // one group is selected
public:
    explicit Canvas(QQuickItem *parent = nullptr);
    ~Canvas() override;
    void paint(QPainter *p) override;

    QString path() const { return m_path; }
    QString title() const;
    int page() const { return m_doc.page(); }
    int pages() const { return m_doc.pages(); }
    QString tool() const { return m_tool; }
    void setTool(const QString &t);
    bool canUndo() const { return m_doc.canUndo() || !m_pending.isEmpty(); }
    bool canRedo() const { return m_doc.canRedo() || !m_undone.isEmpty(); }
    QString selected() const;
    QRectF selectedArea() const;
    bool closeUp() const { return !m_closeUp.isEmpty(); }
    int zoomPercent() const { return qRound(m_zoom / defaultZoom * 100); }
    bool grid() const { return m_doc.grid(); }
    void setGrid(bool on);
    const Document &document() const { return m_doc; }
    QString selectMode() const;
    void setSelectMode(const QString &m);
    QString connector() const;
    void setConnector(const QString &style);

    Q_INVOKABLE bool open(const QString &path);
    Q_INVOKABLE bool save();
    Q_INVOKABLE void close();
    Q_INVOKABLE void movedTo(const QString &path);             // the file was renamed
    Q_INVOKABLE void undo();
    Q_INVOKABLE void redo();
    Q_INVOKABLE void showPage(int i);
    Q_INVOKABLE void addPage();
    Q_INVOKABLE QStringList pageNames() const;
    Q_INVOKABLE void renamePage(int i, const QString &name);
    Q_INVOKABLE void fit(double most = 4);                     // all there is, as large as it goes, but not over this zoom
    Q_INVOKABLE void zoomBy(double factor);
    Q_INVOKABLE void place(const QString &style, double w, double h, const QString &label);
    Q_INVOKABLE void deleteSelected();
    Q_INVOKABLE void duplicateSelected();
    Q_INVOKABLE void raiseSelected(bool front);
    Q_INVOKABLE void stepSelected(bool forward);
    Q_INVOKABLE bool seeThrough() const;                       // of the first selected shape
    Q_INVOKABLE void setSeeThrough(bool on);
    Q_INVOKABLE void fill(const QString &colour, const QString &border);   // keeps it see-through if it is
    Q_INVOKABLE void unselect();
    Q_INVOKABLE void groupSelected();
    Q_INVOKABLE void ungroupSelected();
    bool isGroup() const;
    bool locked() const;
    Q_INVOKABLE void setLocked(bool on);
    Q_INVOKABLE QString styleOf(const QString &key) const;     // of the first selected cell
    Q_INVOKABLE void style(const QVariantMap &values);         // sets these for what is selected
    Q_INVOKABLE QString label() const;
    Q_INVOKABLE void setLabel(const QString &text);
    Q_INVOKABLE void writeUpClose();                           // zooms in on the selected shape
    Q_INVOKABLE void leaveCloseUp();

    // Input, in item coordinates. Public for the tests.
    void finishInk() { storeInk(); }
    void penDown(QPointF at, bool eraser);
    void penMoved(QPointF at);
    void penUp();
    void fingerDown(QPointF at);
    void fingerMoved(QPointF at);
    void fingerUp(bool cancelled = false);
    QPointF toPage(QPointF p) const { return (p - m_pan) / m_zoom; }
    QPointF toScreen(QPointF p) const { return p * m_zoom + m_pan; }
    static constexpr double defaultZoom = 2.25;                // 100 %: a box of 120 x 60 is about 3 x 1.5 cm

signals:
    void fileChanged();
    void changed();
    void toolChanged();
    void selectionChanged();
    void viewChanged();
    void notice(const QString &text);

protected:
    void touchEvent(QTouchEvent *e) override;
    void mousePressEvent(QMouseEvent *e) override;
    void mouseMoveEvent(QMouseEvent *e) override;
    void mouseReleaseEvent(QMouseEvent *e) override;
    void wheelEvent(QWheelEvent *e) override;
    void geometryChange(const QRectF &now, const QRectF &before) override;

private:
    enum class Act { None, Pressed, Pan, Move, Resize, Connect, Reconnect, Place, Rubber, Ink, Erase };
    void render(const QRectF &screenArea = {});                // draws the diagram into m_scene
    void documentChanged();
    void select(const QSet<QString> &ids);
    void setView(double zoom, QPointF pan);
    QRectF screenRect(const QRectF &page) const { return {toScreen(page.topLeft()), page.size() * m_zoom}; }
    int handleAt(QPointF at, double reach) const;              // 0-7 around the shape, 10-13 the connector arrows, 20-21 the ends of a connector, -1 none
    QRectF selectionBox() const;                               // on the page
    QPointF arrowPlace(int side) const;
    QPointF sideMiddle(const Cell &c, int side) const;          // on the screen; -1 the middle
    void drawDrop(QPainter *p, QPointF from, const Cell *except) const;     // a connector being pulled, and where it can end
    struct Guide { bool x = false, y = false; QPointF shift; };
    Guide guide(const QRectF &r, int xs, int ys);              // lines up with the shapes around it; xs, ys: which edges (1 2 4)
    QString grouped(const QString &id) const;
    QRectF dropShape(QPointF at) const;                        // where a connector let go in the open makes a shape                  // what a tap there takes: a whole group at first
    bool anyLocked() const;
    int sideAt(const Cell &c, QPointF screen) const;           // the side of the shape that this is close to, -1 for its middle
    void drawGrid(QPainter &p, const QRectF &page) const;
    QString pick(QPointF page, double slack) const;
    void startInk(QPointF page);
    void refresh(const char *mode);                            // how the panel shows what comes next
    void storeInk();                                           // moves what is waiting into the document
    void addPending(const QString &owner, const Stroke &stroke);
    void forgetInk();
    void startErase(QPointF at);
    void eraseTo(QPointF at);
    void finishErase();
    bool makeShape(const QList<QPolygonF> &drawn);             // a rough drawing becomes a shape or a connector
    bool makeShape(const struct Sketch &s);
    void finishSketch();
    void drawInk(QPointF from, QPointF to);                    // the newest piece of the stroke, right into m_scene
    void finishAct(QPointF at);
    void dragTo(QPointF at);
    void drawOverlay(QPainter *p);
    double inkWidth() const { return std::max(3.2 / m_zoom, .7); }       // the same on the screen, but never too thin to read at 100 %
    double snapped(double v) const { return std::round(v / 10) * 10; }
    bool overCanvas(QPointF scene) const;
    void sendMouse(QEvent::Type type, QPointF scene);
    void noteSketch(const QList<QPolygonF> &drawn, const QString &became);

    Document m_doc = Document::blank();
    QString m_path, m_tool = "write", m_closeUp;
    QDateTime m_fileTime; bool m_unsaved = false, m_backedUp = false;
    QTimer m_saveTimer;
    QImage m_scene;
    double m_zoom = defaultZoom; QPointF m_pan{0, 0};
    double m_zoomBefore = 1; QPointF m_panBefore;

    QSet<QString> m_selection;
    Act m_act = Act::None;
    bool m_byPen = false;
    QPointF m_start, m_last; QString m_pressedOn; int m_handle = -1;
    QRectF m_box;                                              // the new place of the shape while resizing or placing
    QList<QPolygonF> m_routes;                                 // connectors while moving or resizing
    QList<QLineF> m_guides;                                    // what lines up, while moving or resizing
    QString m_connectFrom; int m_connectSide = -1;             // the arrow that was pulled, or the side that was touched
    struct { QString style, label; double w = 100, h = 100; } m_place;

    QPolygonF m_line;                                          // the stroke being written or erased, on the page
    QPolygonF m_lasso;                                         // drawn around what is to be selected, on the screen
    // Finished strokes wait here until the marker rests, so that writing never waits for the document.
    struct Bundle { QString owner; Strokes strokes; QRectF area; };
    struct Written { quint64 step; Bundle bundle; };           // bundles in the document, to undo them stroke by stroke
    struct Undone { Bundle stroke; int redoSteps; };
    static constexpr int mostStrokes = 24;                     // in one cell: adding to it has to stay quick
    QList<Bundle> m_pending; QList<Written> m_written; QList<Undone> m_undone;
    QString m_inkOwner; QElapsedTimer m_inkClock;
    QSet<QString> m_doomed; QString m_eraseInside; int m_erased = 0;   // what goes when the eraser is lifted
    QList<std::pair<QString, Stroke>> m_sketch; QTimer m_sketchTimer, m_holdTimer; QPointF m_holdAt;
    QString m_lastCell; Bundle m_lastBundle;                   // the cell that more writing can join
    QTimer m_inkTimer;
    bool m_couldUndo = false;

    std::unique_ptr<Pen> m_pen;
    QQuickItem *m_refresh = nullptr;                           // how the panel refreshes the canvas
    bool m_penNear = false, m_penOnControls = false; QElapsedTimer m_penClock;
    bool m_pinching = false; double m_pinchStart = 1; QPointF m_pinchMiddle; double m_pinchZoom = 1; QPointF m_pinchPan;
    double m_liveZoom = 1; QPointF m_livePan;                  // how m_scene is moved and scaled until it is drawn again
    QElapsedTimer m_tapClock; QPointF m_tapAt;
};
