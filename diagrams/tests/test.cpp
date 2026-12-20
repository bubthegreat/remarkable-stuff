#include "bookshelf.h"
#include "canvas.h"
#include "document.h"
#include "library.h"
#include "picture.h"
#include "shapes.h"
#include "sketch.h"
#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonObject>
#include <QPainterPath>
#include <QRandomGenerator>
#include <QDirIterator>
#include <QTemporaryDir>
#include <QtTest>
#include <iostream>

static const char *box = "rounded=1;whiteSpace=wrap;html=1;";
static const char *group = "container=1;collapsible=0;recursiveResize=0;shape=mxgraph.aws4.group;grIcon=mxgraph.aws4.group_vpc2;";

static QByteArray page(const QString &cells) {
    return ("<mxfile host=\"x\"><diagram id=\"p\" name=\"P\"><mxGraphModel grid=\"1\"><root><mxCell id=\"0\"/><mxCell id=\"1\" parent=\"0\"/>" + cells + "</root></mxGraphModel></diagram></mxfile>").toUtf8();
}
static bool same(const Node &a, const Node &b) {
    if (a.name != b.name || a.attrs != b.attrs || a.text.trimmed() != b.text.trimmed() || a.children.size() != b.children.size()) return false;
    for (int i = 0; i < a.children.size(); i++) if (!same(*a.children[i], *b.children[i])) return false;
    return true;
}
static Document reopened(const Document &d) { Document r; QString e; if (!r.load(d.save(), &e)) qFatal("%s", qPrintable(e)); return r; }
static QJsonObject json(const QString &path) { QFile f(path); return f.open(QFile::ReadOnly) ? QJsonDocument::fromJson(f.readAll()).object() : QJsonObject(); }
static void store(const QString &path, const QJsonObject &o) { QFile f(path); if (!f.open(QFile::WriteOnly)) qFatal("cannot write"); f.write(QJsonDocument(o).toJson()); }
static bool near(QPointF a, QPointF b, double by = .06) { return QLineF(a, b).length() <= by; }

class Test : public QObject {
    Q_OBJECT
private slots:
    void initTestCase() {
        QStandardPaths::setTestModeEnabled(true);
        QCoreApplication::setOrganizationName("remarkable-diagrams-test");
        QSettings().clear();
        QFile f(":/assets/stencils.json"); QVERIFY(f.open(QFile::ReadOnly)); Stencils::load(f.readAll());
    }

    // ---- The file format
    void packing() {
        for (QString s : {"<a b=\"ä → 漢\"/>", "x", "100% & more"}) QCOMPARE(unpack(pack(s)), s);
        QCOMPARE(unpack("not packed!"), QString());
        QCOMPARE(unpack(""), QString());
    }
    void packedFile() {
        const QString model = "<mxGraphModel><root><mxCell id=\"0\"/><mxCell id=\"1\" parent=\"0\"/><mxCell id=\"a\" value=\"Hi\" vertex=\"1\" parent=\"1\"><mxGeometry x=\"10\" y=\"20\" width=\"30\" height=\"40\" as=\"geometry\"/></mxCell></root></mxGraphModel>";
        Document d; QString e;
        QVERIFY2(d.load(("<mxfile compressed=\"true\"><diagram id=\"p\" name=\"One\">" + pack(model) + "</diagram></mxfile>").toUtf8(), &e), qPrintable(e));
        QCOMPARE(d.find("a")->rect, QRectF(10, 20, 30, 40));
        QVERIFY(!d.save().contains("compressed"));
        QCOMPARE(reopened(d).find("a")->label, QString("Hi"));
    }
    void unknownContentSurvives() {
        const QByteArray in = page("<UserObject label=\"L&lt;br&gt;2\" link=\"http://x\" id=\"u\" custom=\"1\"><mxCell style=\"shape=mxgraph.nowhere.thing;foo=bar;\" vertex=\"1\" parent=\"1\" odd=\"yes\">"
            "<mxGeometry width=\"9.125\" height=\"8\" as=\"geometry\"><mxRectangle x=\"1\" as=\"alternateBounds\"/></mxGeometry></mxCell></UserObject>"
            "<mxCell id=\"n\" value=\"a&#xa;b&#x9;c\" vertex=\"1\" parent=\"1\"><mxGeometry x=\"300\" width=\"9\" height=\"8\" as=\"geometry\"/></mxCell>");
        Document d; QVERIFY(d.load(in, nullptr));
        QVERIFY(same(*Node::parse(in), *Node::parse(d.save())));
        d.move({"n"}, {10, 0});                                // a change elsewhere does not touch it
        auto before = Node::parse(in)->children[0]->children[0]->children[0]->children[2], after = Node::parse(d.save())->children[0]->children[0]->children[0]->children[2];
        QVERIFY(same(*before, *after));
        QCOMPARE(d.find("n")->label, QString("a\nb\tc"));
    }
    void badFiles_data() {
        QTest::addColumn<QByteArray>("data");
        QTest::newRow("empty") << QByteArray();
        QTest::newRow("text") << QByteArray("hello");
        QTest::newRow("other xml") << QByteArray("<svg/>");
        QTest::newRow("cut off") << page("").chopped(40);
        QTest::newRow("no pages") << QByteArray("<mxfile/>");
        QTest::newRow("broken pack") << QByteArray("<mxfile><diagram>AAAA====</diagram></mxfile>");
        QTest::newRow("deep") << QByteArray("<mxfile>" + QByteArray("<a>").repeated(5000));
    }
    void badFiles() { QFETCH(QByteArray, data); Document d; QString e; QVERIFY(!d.load(data, &e)); QVERIFY(!e.isEmpty()); }
    void oddFiles() {                                          // none of these may hang or crash
        for (QString cells : {"<mxCell id=\"a\" parent=\"b\" vertex=\"1\"/><mxCell id=\"b\" parent=\"a\" vertex=\"1\"/>", "<mxCell id=\"a\" parent=\"a\" vertex=\"1\"/>",
                 "<mxCell id=\"e\" parent=\"1\" edge=\"1\" source=\"e\" target=\"e\"/>", "<mxCell id=\"e\" parent=\"1\" edge=\"1\" source=\"gone\"><mxGeometry as=\"geometry\"/></mxCell>",
                 "<mxCell id=\"a\" parent=\"1\" vertex=\"1\"/><mxCell id=\"a\" parent=\"1\" vertex=\"1\"/>", "<mxCell id=\"a\" parent=\"1\" vertex=\"1\"><mxGeometry x=\"nan\" y=\"inf\" width=\"-5\" height=\"1e300\" as=\"geometry\"/></mxCell>",
                 "<mxCell/><object/><UserObject id=\"q\"/>"}) {
            Document d; QVERIFY(d.load(page(cells), nullptr));
            d.move({"a", "e"}, {10, 10}); d.duplicate({"a"}, {1, 1}); d.remove({"a"}); d.undo(); d.bounds();
            QImage i(200, 200, QImage::Format_RGB32); QPainter p(&i);
            for (auto &c : d.cells()) if (c.vertex) paintShape(p, *c.style, c.rect);
        }
    }

    // ---- Shapes and connectors
    void connectorsFollow() {
        Document d = Document::blank();
        const QString a = d.addShape(box, {0, 0, 120, 60}, ""), b = d.addShape(box, {300, 0, 120, 60}, "");
        const QString e = d.connect(a, b, "edgeStyle=orthogonalEdgeStyle;html=1;");
        QVERIFY(near(d.find(e)->route.first(), {120, 30})); QVERIFY(near(d.find(e)->route.last(), {300, 30}));
        d.move({b}, {0, 400});
        const auto r = d.find(e)->route;
        QVERIFY(d.find(b)->rect.adjusted(-.1, -.1, .1, .1).contains(r.last())); QVERIFY(d.find(a)->rect.adjusted(-.1, -.1, .1, .1).contains(r.first()));
        for (int i = 1; i < r.size(); i++) QVERIFY(std::abs(r[i].x() - r[i - 1].x()) < .01 || std::abs(r[i].y() - r[i - 1].y()) < .01);
        d.resize(b, {300, 400, 200, 200});
        QVERIFY(d.find(b)->rect.adjusted(-.1, -.1, .1, .1).contains(d.find(e)->route.last()));
        Document again = reopened(d);
        QCOMPARE(again.find(e)->source, a); QCOMPARE(again.find(e)->target, b);
        d.remove({a});
        QVERIFY(!d.find(e)); QVERIFY(d.find(b));                // no loose ends
        d.undo(); QVERIFY(d.find(e)); QVERIFY(d.find(a));
    }
    void squareRoutesKeepClear() {                             // from every side, the line stays out of both shapes
        Document d = Document::blank();
        const QString a = d.addShape(box, {0, 0, 120, 60}, ""), b = d.addShape(box, {400, 0, 120, 60}, ""), e = d.connect(a, b, "edgeStyle=orthogonalEdgeStyle;");
        for (int deg = 0; deg < 360; deg += 7) {
            d.resize(b, QRectF(std::round(260 * std::cos(deg * M_PI / 180)), std::round(220 * std::sin(deg * M_PI / 180)), 120, 60));
            const auto r = d.find(e)->route;
            QVERIFY(r.size() >= 2 && r.size() <= 5);
            for (const QString &s : {a, b}) for (int i = 1; i < r.size(); i++) {
                const QRectF in = d.find(s)->rect.adjusted(2, 2, -2, -2), l = QRectF(r[i - 1], r[i]).normalized();
                QVERIFY2(!(l.right() > in.left() && l.left() < in.right() && l.bottom() > in.top() && l.top() < in.bottom()), qPrintable(QString::number(deg)));
            }
        }
    }
    void everyShapeConnectsTheShortWay() {                     // also those whose border lies inside their box
        for (auto &s : ShapeLibrary::all()) {
            if (s.group != "General" && s.group != "Flowchart") continue;
            Document d = Document::blank();
            const QString a = d.addShape(s.style, {0, 0, s.w, s.h}, ""), b = d.addShape(box, {30, 600, 100, 60}, ""), e = d.connect(a, b, "edgeStyle=orthogonalEdgeStyle;");
            const auto r = d.find(e)->route;
            double l = 0; for (int i = 1; i < r.size(); i++) l += QLineF(r[i - 1], r[i]).length();
            QVERIFY2(l < 600 + s.w + s.h / 2 && r[1].y() >= r[0].y(), qPrintable(QString("%1: %2").arg(s.name).arg(l)));
        }
    }
    void shapesCloseTogether() {                               // no loops around them
        for (double gap : {4., 10., 30., 60.}) for (bool below : {false, true}) {
            Document d = Document::blank();
            const QString a = d.addShape(box, {0, 0, 120, 60}, ""), b = d.addShape(box, below ? QRectF(40, 60 + gap, 120, 60) : QRectF(120 + gap, 30, 120, 60), "");
            const auto r = d.find(d.connect(a, b, "edgeStyle=orthogonalEdgeStyle;"))->route;
            double l = 0; for (int i = 1; i < r.size(); i++) l += QLineF(r[i - 1], r[i]).length();
            QVERIFY2(l < gap + 45, qPrintable(QString("%1 %2 %3").arg(gap).arg(below).arg(l)));
        }
    }
    void cornersMoveWithBothEnds() {
        Document d; QVERIFY(d.load(page("<mxCell id=\"a\" vertex=\"1\" parent=\"1\"><mxGeometry width=\"40\" height=\"40\" as=\"geometry\"/></mxCell><mxCell id=\"b\" vertex=\"1\" parent=\"1\"><mxGeometry x=\"200\" width=\"40\" height=\"40\" as=\"geometry\"/></mxCell>"
            "<mxCell id=\"e\" edge=\"1\" parent=\"1\" source=\"a\" target=\"b\"><mxGeometry relative=\"1\" as=\"geometry\"><Array as=\"points\"><mxPoint x=\"120\" y=\"90\"/></Array></mxGeometry></mxCell>"), nullptr));
        d.move({"a"}, {10, 0}); QVERIFY(near(d.find("e")->route[1], {120, 90}));
        d.move({"a", "b"}, {10, 5}); QVERIFY(near(d.find("e")->route[1], {130, 95}));
    }
    void groupsTakeAndGive() {
        Document d = Document::blank();
        const QString g = d.addShape(group, {100, 100, 400, 300}, "VPC"), a = d.addShape(box, {600, 100, 80, 40}, "");
        QVERIFY(d.find(a)->parent != g);
        d.move({a}, {-400, 60});
        QCOMPARE(d.find(a)->parent, g); QCOMPARE(d.find(a)->rect, QRectF(200, 160, 80, 40));
        d.move({g}, {50, 50});
        QCOMPARE(d.find(a)->rect, QRectF(250, 210, 80, 40));    // goes where its group goes
        d.resize(g, {100, 100, 600, 500});
        QCOMPARE(d.find(a)->rect, QRectF(250, 210, 80, 40));    // resizing a group leaves its contents
        d.move({a}, {1000, 0});
        QVERIFY(d.find(a)->parent != g); QCOMPARE(d.find(a)->rect, QRectF(1250, 210, 80, 40));
        const QString inner = d.addShape(group, {150, 150, 200, 200}, "subnet");
        QCOMPARE(d.find(inner)->parent, g);
        d.remove({g}); QVERIFY(!d.find(inner));
    }
    void duplicates() {
        Document d = Document::blank();
        const QString g = d.addShape(group, {0, 0, 300, 300}, ""), a = d.addShape(box, {10, 10, 50, 50}, "x"), b = d.addShape(box, {200, 200, 50, 50}, "");
        d.connect(a, b, "");
        const int before = d.cells().size();
        const auto copy = d.duplicate({g}, {20, 20});
        QCOMPARE(copy.size(), 1); QCOMPARE(d.cells().size(), before + 4);
        QSet<QString> ids; for (auto &c : d.cells()) ids.insert(c.id);
        QCOMPARE(ids.size(), d.cells().size());
        for (auto &c : d.cells()) if (c.edge) QCOMPARE(d.find(c.source)->parentIndex, d.find(c.target)->parentIndex);
        QCOMPARE(d.find(*copy.begin())->rect, QRectF(20, 20, 300, 300));
    }
    void labels() {
        Document d = Document::blank();
        const QString a = d.addShape(box, {0, 0, 10, 10}, "");
        d.setLabel(a, "a < b\nc & d");
        QCOMPARE(d.find(a)->label, QString("a &lt; b<br>c &amp; d"));
        QCOMPARE(plainLabel(*d.find(a)->style, d.find(a)->label), QString("a < b\nc & d"));
        const auto r = d.revision(); d.setLabel(a, "a < b\nc & d"); QCOMPARE(d.revision(), r);
    }
    void undoAndRedo() {
        Document d = Document::blank();
        const QByteArray empty = d.save();
        const QString a = d.addShape(box, {0, 0, 10, 10}, "");
        d.write(Stroke{{{1, 1}, {5, 5}}, 1}, a, "", Qt::black); d.move({a}, {50, 50});
        const QByteArray full = d.save();
        for (int i = 0; i < 3; i++) d.undo();
        QCOMPARE(d.save(), empty); QVERIFY(!d.canUndo());
        for (int i = 0; i < 3; i++) d.redo();
        QCOMPARE(d.save(), full); QVERIFY(!d.canRedo());
    }

    // ---- Handwriting
    void inkBelongsToItsShape() {
        Document d = Document::blank();
        const QString a = d.addShape(box, {100, 100, 120, 60}, "");
        const QPolygonF line{{110, 110}, {130, 140}, {150.5, 111.25}};
        QString ink = d.write(Stroke{line, 1.5}, a, "", Qt::black);
        QCOMPARE(d.inkOf(a), ink);
        QCOMPARE(d.write(Stroke{{{160, 120}, {180, 120}}, .4}, a, ink, Qt::black), ink);
        auto s = Document::strokes(*d.find(ink));
        QCOMPARE(s.size(), 2); QCOMPARE(s[0].points.size(), 3); QVERIFY(std::abs(s[1].width - .4) < .01 && std::abs(s[0].width - 1.5) < .01);
        for (int i = 0; i < 3; i++) QVERIFY(near(s[0].points[i], line[i]));
        d.move({a}, {300, -20});
        s = Document::strokes(*reopened(d).find(ink));
        for (int i = 0; i < 3; i++) QVERIFY(near(s[0].points[i], line[i] + QPointF(300, -20)));
        const auto copies = d.duplicate({a}, {0, 200});
        QCOMPARE(Document::strokes(*d.find(d.inkOf(*copies.begin()))).size(), 2);
        d.remove({a}); QVERIFY(!d.find(ink));
    }
    void inkStaysReadableWhenItsShapeIsResized() {
        Document d = Document::blank();
        const QString a = d.addShape(box, {0, 0, 100, 100}, "");
        const QString ink = d.write(Stroke{{{20, 40}, {80, 60}}, 1}, a, "", Qt::black);
        d.resize(a, {0, 0, 400, 100});
        QCOMPARE(d.find(ink)->rect.size(), QSizeF(60, 20));     // not stretched
        QVERIFY(near(d.find(ink)->rect.center(), {200, 50}));
        d.resize(a, {0, 0, 30, 100});
        const QRectF r = d.find(ink)->rect;
        QVERIFY(near({r.width(), r.height()}, {30, 10})); QVERIFY(d.find(a)->rect.adjusted(-.1, -.1, .1, .1).contains(r));
        Document e = Document::blank();                        // a name under an icon stays under it
        const QString i = e.addShape("verticalLabelPosition=bottom;", {0, 0, 80, 80}, ""), name = e.write(Stroke{{{20, 90}, {60, 100}}, 1}, i, "", Qt::black);
        e.resize(i, {0, 0, 160, 160});
        QVERIFY(near(e.find(name)->rect.center(), {80, 175}));
        QCOMPARE(e.find(name)->rect.size(), QSizeF(40, 10));
    }
    void inkOnAConnector() {
        Document d = Document::blank();
        const QString a = d.addShape(box, {0, 0, 100, 100}, ""), b = d.addShape(box, {300, 0, 100, 100}, ""), e = d.connect(a, b, "edgeStyle=orthogonalEdgeStyle;");
        const QString ink = d.write(Stroke{{{190, 30}, {210, 45}}, 1}, e, "", Qt::black);
        QVERIFY(near(Document::strokes(*d.find(ink))[0].points[0], {190, 30}));
        d.move({a, b}, {50, 70});
        QVERIFY(near(Document::strokes(*reopened(d).find(ink))[0].points[0], {240, 100}));
    }
    void erasing() {
        Document d = Document::blank();
        const QString a = d.addShape(box, {0, 0, 100, 100}, "");
        QString ink = d.write(Stroke{{{10, 10}, {90, 10}}, 1}, a, "", Qt::black);
        d.write(Stroke{{{10, 50}, {90, 50}}, 1}, a, ink, Qt::black);
        QVERIFY(!d.eraseInk({{50, 80}, {60, 80}}, 3));
        QVERIFY(d.eraseInk({{50, 20}, {50, 5}}, 3));
        const auto s = Document::strokes(*d.find(ink));
        QCOMPARE(s.size(), 1); QVERIFY(near(s[0].points[0], {10, 50}));
        QVERIFY(d.eraseInk({{50, 60}, {50, 40}}, 3)); QVERIFY(!d.find(ink)); QVERIFY(d.find(a));
    }

    // ---- The library
    void everyShapeInTheLibraryIsDrawn() {
        QVERIFY(ShapeLibrary::all().size() > 900);
        for (auto &s : ShapeLibrary::all()) {
            auto style = Style::of(s.style, false);
            QVERIFY2(shapeIsKnown(*style), qPrintable(s.group + "/" + s.name + " " + s.style));
            if (s.name == "Text") continue;
            QImage i(qCeil(s.w) + 20, qCeil(s.h) + 20, QImage::Format_RGB32); i.fill(Qt::white);
            QPainter p(&i); p.translate(10, 10); paintShape(p, *style, {0, 0, s.w, s.h}); p.end();
            int ink = 0; for (int y = 0; y < i.height(); y++) for (int x = 0; x < i.width(); x++) ink += i.pixel(x, y) != 0xffffffff;
            QVERIFY2(ink > 20, qPrintable(s.group + "/" + s.name));
        }
    }
    void search() {
        ShapeLibrary l;
        l.setSearch("lambda"); QCOMPARE(l.data(l.index(0), Qt::UserRole).toString(), QString("Lambda"));
        l.setSearch("s3"); QVERIFY(l.count() > 3); l.setSearch("zzzz"); QCOMPARE(l.count(), 0);
        l.setGroup("AWS Databases"); QVERIFY(l.count() > 20);
    }

    // ---- Sketches: drawn by a shaky hand, from any corner, either way round, not quite closed or a little too far
    void sketches() {
        QRandomGenerator random(7);
        auto rnd = [&](double a, double b) { return a + (b - a) * random.generateDouble(); };
        struct Form { const char *name; Sketch::Kind kind; QPolygonF corners; QString direction; };
        QPolygonF round; for (int i = 0; i < 40; i++) round << QPointF(.5 + .5 * std::cos(i * M_PI / 20), .5 + .5 * std::sin(i * M_PI / 20));
        const QList<Form> forms{{"rectangle", Sketch::Rectangle, {{0, 0}, {1, 0}, {1, 1}, {0, 1}}, ""}, {"ellipse", Sketch::Ellipse, round, ""}, {"diamond", Sketch::Diamond, {{.5, 0}, {1, .5}, {.5, 1}, {0, .5}}, ""},
            {"triangle up", Sketch::Triangle, {{.5, 0}, {1, 1}, {0, 1}}, "north"}, {"triangle down", Sketch::Triangle, {{.5, 1}, {1, 0}, {0, 0}}, "south"}, {"triangle right", Sketch::Triangle, {{1, .5}, {0, 0}, {0, 1}}, "east"},
            {"parallelogram", Sketch::Parallelogram, {{.3, 0}, {1, 0}, {.7, 1}, {0, 1}}, ""}};
        for (auto &f : forms) {
            int right = 0; const int tries = 600; QHash<int, int> other;
            for (int t = 0; t < tries; t++) {
                const double w = rnd(60, 260), h = w * rnd(.5, 1.4), shaky = .022 * std::hypot(w, h), turn = rnd(-.07, .07);
                const int n = f.corners.size(), start = random.bounded(n); const bool back = random.bounded(2);
                QPolygonF corners;
                for (int i = 0; i <= n; i++) { QPointF c = f.corners[((back ? start - i : start + i) % n + n) % n]; const QPointF p(c.x() * w, c.y() * h), j = n < 10 ? QPointF(rnd(-1, 1), rnd(-1, 1)) * shaky * 1.6 : QPointF();
                    corners << QPointF(p.x() * std::cos(turn) - p.y() * std::sin(turn), p.x() * std::sin(turn) + p.y() * std::cos(turn)) + j; }
                QPolygonF line; QPointF wobble;
                for (int i = 1; i < corners.size(); i++) for (int k = 0; k < (n < 10 ? 18 : 3); k++) { wobble = wobble * .8 + QPointF(rnd(-1, 1), rnd(-1, 1)) * shaky * .3; line << corners[i - 1] + (corners[i] - corners[i - 1]) * k / (n < 10 ? 18. : 3.) + wobble; }
                line = line.mid(0, line.size() * rnd(.93, 1));                       // not quite closed
                QList<QPolygonF> strokes{line};
                if (t % 3 == 0) { const int cut = line.size() * rnd(.3, .7); strokes = {line.mid(0, cut), line.mid(cut)}; if (t % 2) strokes.swapItemsAt(0, 1); }     // in two strokes
                const Sketch s = Sketch::read(strokes);
                const bool ok = s.kind == f.kind && (f.direction.isEmpty() || s.direction == f.direction) && std::abs(s.box.width() - w) < .25 * w && std::abs(s.box.height() - h) < .25 * h;
                right += ok; if (!ok) other[s.kind]++;
            }
            QString wrong; for (auto i = other.begin(); i != other.end(); ++i) wrong += QString(" %1x kind %2").arg(i.value()).arg(i.key());
            qInfo("%-15s %5.1f %% right%s", f.name, 100. * right / tries, qPrintable(wrong));
            QVERIFY2(right >= tries * .95, f.name);
        }
        // As people draw them: round corners, going on past the start, a shaky hand, in one or two strokes
        auto drawnLike = [&](const QPolygonF &outline, double over) {
            QPolygonF e; for (int i = 0; i < outline.size() * (1 + over); i++) e << outline[i % outline.size()];
            QPointF wobble; QPolygonF line; const double w = outline.boundingRect().width();
            for (auto &p : e) { wobble = wobble * .8 + QPointF(rnd(-1, 1), rnd(-1, 1)) * w * .006; line << p + wobble; }
            return line;
        };
        auto around = [](const QPainterPath &p, int start) {   // evenly along the outline, from somewhere on it
            QPolygonF d; for (int i = 0; i < 160; i++) d << p.pointAtPercent(std::fmod((start + i) / 160., 1.)); return d; };
        int squares = 0, circles = 0;
        for (int t = 0; t < 300; t++) {
            const double side = rnd(70, 240), round = rnd(0, .3) * side;
            QPainterPath sq; sq.addRoundedRect(QRectF(0, 0, side, side * rnd(.9, 1.1)), round, round);
            const Sketch s = Sketch::read({drawnLike(around(sq, random.bounded(160)), rnd(-.06, .25))});
            squares += s.kind == Sketch::Rectangle;
            QPainterPath c; c.addEllipse(QRectF(0, 0, side, side * rnd(.8, 1.2)));
            circles += Sketch::read({drawnLike(around(c, random.bounded(160)), rnd(-.06, .25))}).kind == Sketch::Ellipse;
        }
        qInfo("squares as drawn: %.1f %% right, circles %.1f %%", squares / 3., circles / 3.);
        QVERIFY(squares >= 285); QVERIFY(circles >= 285);

        struct Tri { QPolygonF corners; Sketch::Kind kind; bool flipH, flipV; QString direction; double tip; };
        const QList<Tri> tris{{{{0, 0}, {0, 1}, {1, 1}}, Sketch::RightTriangle, false, false, "", 0}, {{{1, 0}, {1, 1}, {0, 1}}, Sketch::RightTriangle, true, false, "", 0},
            {{{0, 0}, {1, 0}, {0, 1}}, Sketch::RightTriangle, false, true, "", 0}, {{{0, 0}, {1, 0}, {1, 1}}, Sketch::RightTriangle, true, true, "", 0},
            {{{.25, 0}, {1, 1}, {0, 1}}, Sketch::Triangle, false, false, "north", .25}, {{{.8, 1}, {1, 0}, {0, 0}}, Sketch::Triangle, false, false, "south", .8},
            {{{.5, 0}, {1, 1}, {0, 1}}, Sketch::Triangle, false, false, "north", .5}};
        for (auto &f : tris) {
            int right = 0;
            for (int t = 0; t < 100; t++) {
                const double w = rnd(80, 240), h = w * rnd(.6, 1.3);
                QPainterPath p; p.moveTo(f.corners[0].x() * w, f.corners[0].y() * h);
                for (int i = 1; i <= 3; i++) p.lineTo(f.corners[i % 3].x() * w + rnd(-.03, .03) * w, f.corners[i % 3].y() * h + rnd(-.03, .03) * h);
                const Sketch s = Sketch::read({drawnLike(around(p, random.bounded(160)), rnd(-.05, .2))});
                right += s.kind == f.kind && s.flipH == f.flipH && s.flipV == f.flipV && (f.direction.isEmpty() || (s.direction == f.direction && std::abs(s.tip - f.tip) < .12));
            }
            qInfo("triangle %s%s %s %.2f: %d %% right", f.flipH ? "H" : "", f.flipV ? "V" : "", qPrintable(f.direction), f.tip, right);
            QVERIFY(right >= 92);
        }
        Sketch rt; rt.kind = Sketch::RightTriangle; rt.flipH = true; rt.box = {0, 0, 80, 60};
        QVERIFY(rt.style().contains("orthogonal_triangle") && rt.style().contains("flipH=1") && shapeIsKnown(*Style::of(rt.style(), false)));
        Sketch at; at.kind = Sketch::Triangle; at.direction = "south"; at.tip = .2; at.box = {0, 0, 80, 60};
        QVERIFY(at.style().contains("acute_triangle;dx=0.2") && at.style().contains("flipV=1") && shapeIsKnown(*Style::of(at.style(), false)));

        // Arrows: the head drawn in the same stroke, or as strokes of its own
        const Sketch oneStroke = Sketch::read({{{0, 0}, {60, 2}, {120, 0}, {104, -12}, {120, 0}, {105, 13}}});
        QCOMPARE(oneStroke.kind, Sketch::Line); QVERIFY(oneStroke.head); QVERIFY(near(oneStroke.to, {120, 0}, 3)); QVERIFY(near(oneStroke.from, {0, 0}, 3));
        const Sketch backwards = Sketch::read({{{104, -12}, {120, 0}, {105, 13}, {120, 0}, {60, 2}, {0, 0}}});
        QCOMPARE(backwards.kind, Sketch::Line); QVERIFY(backwards.head); QVERIFY(near(backwards.to, {120, 0}, 3));
        const Sketch twoBarbs = Sketch::read({{{0, 0}, {120, 0}}, {{108, -10}, {120, 0}}, {{108, 10}, {120, 0}}});
        QVERIFY(twoBarbs.head); QVERIFY(near(twoBarbs.to, {120, 0}));
        QVERIFY(!Sketch::read({{{0, 0}, {50, 4}, {100, -2}}}).head);
        const Sketch line = Sketch::read({{{0, 0}, {50, 4}, {100, -2}}}); QCOMPARE(line.kind, Sketch::Line); QVERIFY(near(line.to, {100, -2}));
        const Sketch arrow = Sketch::read({{{100, 0}, {50, 2}, {0, 0}}, {{90, -10}, {100, 0}, {88, 9}}}); QCOMPARE(arrow.kind, Sketch::Line); QVERIFY(near(arrow.to, {100, 0}));
        QCOMPARE(Sketch::read({}).kind, Sketch::None); QCOMPARE(Sketch::read({{{1, 1}}}).kind, Sketch::None);
        QPolygonF scribble; for (int i = 0; i < 300; i++) scribble << QPointF(60 + 60 * std::sin(i * .9), 50 + 50 * std::sin(i * 1.7)); QCOMPARE(Sketch::read({scribble}).kind, Sketch::None);
        for (auto &f : forms) { Sketch s; s.kind = f.kind; s.direction = f.direction; s.box = {0, 0, 80, 60}; QVERIFY(shapeIsKnown(*Style::of(s.style(), false))); }
    }

    // ---- The canvas, as it is touched
    void drawWriteMoveConnect() {
        QTemporaryDir dir; qputenv("DIAGRAMS_DIR", dir.path().toUtf8());
        Files files; Canvas c; c.setSize({1600, 2000});
        const QString path = files.create(); QVERIFY(c.open(path));
        auto at = [&](double x, double y) { return c.toScreen({x, y}); };
        auto drag = [&](QPointF a, QPointF b) { c.fingerDown(a); c.fingerMoved((a + b) / 2); c.fingerMoved(b); c.fingerUp(); };
        auto pen = [&](QPointF a, QPointF b) { c.penDown(a, false); c.penMoved((a + b) / 2); c.penMoved(b); c.penUp(); };
        auto only = [&] { const Cell *x = nullptr; for (auto &k : c.document().cells()) if (k.isShape()) x = &k; return x; };

        c.place(box, 120, 60, ""); QCOMPARE(c.tool(), QString("place"));
        drag(at(0, 0), at(200, 100));                          // drawn at a size
        QCOMPARE(only()->rect, QRectF(0, 0, 200, 100)); QCOMPARE(c.selected(), QString("shape")); QCOMPARE(c.tool(), QString("write"));
        const QString a = only()->id;
        drag(at(200, 100), at(300, 160));                      // its corner
        QCOMPARE(c.document().find(a)->rect, QRectF(0, 0, 300, 160));
        c.place(box, 120, 60, "");
        c.fingerDown(at(560, 80)); c.fingerUp();               // placed with a tap
        const QString b = only()->id; QCOMPARE(c.document().find(b)->rect.size(), QSizeF(120, 60));

        c.unselect();
        pen(at(50, 50), at(90, 70)); pen(at(95, 50), at(95, 70));
        c.finishInk();
        const QString ink = c.document().inkOf(a);
        QVERIFY(!ink.isEmpty()); QCOMPARE(Document::strokes(*c.document().find(ink)).size(), 2);
        pen(at(520, 80), at(540, 80)); c.finishInk(); QVERIFY(!c.document().inkOf(b).isEmpty());
        pen(at(0, 400), at(30, 400)); pen(at(40, 400), at(60, 420));   // free writing: one piece
        c.finishInk();
        int loose = 0; for (auto &k : c.document().cells()) loose += k.ink && k.parent != a && k.parent != b;
        QCOMPARE(loose, 1);

        c.fingerDown(at(150, 30)); c.fingerUp(); QCOMPARE(c.selected(), QString("shape"));
        drag(QPointF(c.selectedArea().right() + 62, c.selectedArea().center().y()), at(560, 80));   // the arrow on the right
        QCOMPARE(c.selected(), QString("connector"));
        const Cell *e = nullptr; for (auto &k : c.document().cells()) if (k.edge) e = &k;
        QVERIFY(e && e->source == a && e->target == b);
        c.unselect();
        drag(at(560, 60), at(560, 460));
        for (auto &k : c.document().cells()) if (k.edge) QVERIFY(c.document().find(b)->rect.adjusted(-.1, -.1, .1, .1).contains(k.route.last()));

        const QPointF before = c.toPage({0, 0});
        c.unselect(); drag(at(0, 600), at(100, 700)); QVERIFY(near(c.toPage({0, 0}), before - QPointF(100, 100), .5));   // panned

        QVERIFY(c.save());
        Document saved; QFile f(path); QVERIFY(f.open(QFile::ReadOnly)); QVERIFY(saved.load(f.readAll(), nullptr));
        QCOMPARE(saved.save(), c.document().save());
        QVERIFY(QFile::exists(dir.path() + "/.backup/" + QFileInfo(path).fileName()));
    }
    void connectorsLeaveFromTheArrowThatWasPulled() {
        QTemporaryDir dir; qputenv("DIAGRAMS_DIR", dir.path().toUtf8());
        Files files; Canvas c; c.setSize({1600, 2000}); QVERIFY(c.open(files.create()));
        auto put = [&](double x, double y) { c.place(box, 120, 60, ""); c.fingerDown(c.toScreen({x, y})); c.fingerUp(); QString id; for (auto &k : c.document().cells()) if (k.isShape()) id = k.id; return id; };
        const QString b = put(200, 300), a = put(0, 0);            // b is below, to the right
        const QRectF ra = c.document().find(a)->rect, rb = c.document().find(b)->rect;
        const QPointF sides[4] = {{ra.center().x(), ra.top()}, {ra.right(), ra.center().y()}, {ra.center().x(), ra.bottom()}, {ra.left(), ra.center().y()}};
        const QPointF out[4] = {{0, -1}, {1, 0}, {0, 1}, {-1, 0}};
        auto last = [&] { const Cell *e = nullptr; for (auto &k : c.document().cells()) if (k.edge) e = &k; return e; };
        auto pull = [&](int side, QPointF to) {
            c.unselect(); c.fingerDown(c.toScreen(ra.center())); c.fingerUp();
            const QRectF s = c.selectedArea(); const QPointF m = s.center();
            const QPointF at[4] = {{m.x(), s.top() - 62}, {s.right() + 62, m.y()}, {m.x(), s.bottom() + 62}, {s.left() - 62, m.y()}};
            c.fingerDown(at[side]); c.fingerMoved(c.toScreen(to)); c.fingerUp();
        };
        for (int side = 0; side < 4; side++) {
            pull(side, rb.center());                               // dropped in the middle: the other end is free
            const Cell *e = last(); QVERIFY(e && e->source == a && e->target == b);
            QVERIFY2(near(e->route[0], sides[side]), qPrintable(QString::number(side)));
            const QPointF step = e->route[1] - e->route[0];
            QVERIFY2(step.x() * out[side].x() + step.y() * out[side].y() > 0, qPrintable(QString::number(side)));    // and goes that way
            QVERIFY(!e->style->has("entryX"));
            Document again = reopened(c.document()); QVERIFY(near(again.find(e->id)->route[0], sides[side]));
        }
        pull(2, {rb.left() + 4, rb.center().y()});                 // dropped on the left side: ends there
        QVERIFY(near(last()->route.last(), {rb.left(), rb.center().y()}));
        c.unselect(); c.fingerDown(c.toScreen(ra.center())); c.fingerMoved(c.toScreen(ra.center() + QPointF(-200, 100))); c.fingerUp();
        QVERIFY(near(last()->route.last(), {rb.left(), rb.center().y()})); QVERIFY(near(last()->route[0], sides[2] + QPointF(-200, 100), 8));      // stays at its side
    }
    void forwardsAndBackwards() {
        Document d = Document::blank();
        const QString a = d.addShape(box, {0, 0, 100, 100}, ""), far = d.addShape(box, {900, 0, 100, 100}, ""), b = d.addShape(box, {50, 0, 100, 100}, ""), c = d.addShape(box, {80, 0, 100, 100}, "");
        auto order = [&] { QString o; for (auto &k : d.cells()) o += k.id == a ? "a" : k.id == b ? "b" : k.id == c ? "c" : k.id == far ? "f" : ""; return o; };
        QCOMPARE(order(), QString("afbc"));
        QVERIFY(d.step({a}, true)); QCOMPARE(order(), QString("fbac"));       // past the next one it touches, not past one far away
        QVERIFY(d.step({a}, true)); QCOMPARE(order(), QString("fbca")); QVERIFY(!d.step({a}, true));
        QVERIFY(d.step({a}, false)); QCOMPARE(order(), QString("fbac"));
        QVERIFY(d.step({a, b}, true)); QCOMPARE(order(), QString("fcba")); QVERIFY(!d.step({far}, true));
        d.undo(); QCOMPARE(order(), QString("fbac"));
    }
    void fitShowsEverythingAsLargeAsItGoes() {
        QTemporaryDir dir; qputenv("DIAGRAMS_DIR", dir.path().toUtf8());
        Files files; Canvas c; c.setSize({1600, 2000}); QVERIFY(c.open(files.create()));
        c.place(box, 300, 200, ""); c.fingerDown({800, 800}); c.fingerUp();
        for (const QSizeF size : {QSizeF(300, 200), QSizeF(4000, 900), QSizeF(60, 5000)}) {
            for (auto &k : c.document().cells()) if (k.isShape()) { const_cast<Document &>(c.document()).resize(k.id, {QPointF(-777, 555), size}); break; }
            c.fit();
            const QRectF r(c.toScreen({-777, 555}), c.toScreen(QPointF(-777, 555) + QPointF(size.width(), size.height())));
            QVERIFY(QRectF(0, 0, 1600, 2000).contains(r));
            QVERIFY2(r.width() > 1300 || r.height() > 1600, qPrintable(QString("%1 x %2").arg(r.width()).arg(r.height())));
        }
    }
    void seeThrough() {
        Document d = Document::blank();
        const QString under = d.addShape("fillColor=#000000;", {0, 0, 50, 100}, ""), over = d.addShape("strokeColor=none;fillColor=#fff2cc;", {0, 0, 100, 100}, "");
        auto colour = [&](int x) { QImage i(100, 100, QImage::Format_RGB32); i.fill(Qt::white); QPainter p(&i); for (auto &c : d.cells()) if (c.isShape()) paintShape(p, *c.style, c.rect); p.end(); return i.pixelColor(x, 50); };
        QCOMPARE(colour(25), QColor("#fff2cc"));                              // nothing to be seen behind it
        d.setSeeThrough({over}, true);
        QVERIFY(colour(25).lightness() < 130 && colour(25).lightness() > 20); // what is behind shines through
        const QColor white = colour(75), was("#fff2cc"); QVERIFY(std::abs(white.red() - was.red()) < 3 && std::abs(white.green() - was.green()) < 3 && std::abs(white.blue() - was.blue()) < 3);
        d.setSeeThrough({over}, false); QCOMPARE(colour(25), QColor("#fff2cc")); QVERIFY(!d.find(over)->style->has("fillOpacity"));
        const QString plain = d.addShape("rounded=0;", {0, 0, 100, 100}, "");  // white becomes clear
        d.setSeeThrough({plain}, true); QCOMPARE(colour(75), QColor("#fff2cc"));
        d.setSeeThrough({plain}, false); QCOMPARE(colour(75), QColor(Qt::white));
    }
    void grid() {
        QTemporaryDir dir; qputenv("DIAGRAMS_DIR", dir.path().toUtf8());
        Files files; Canvas c; c.setSize({400, 400}); const QString path = files.create(); QVERIFY(c.open(path));
        auto marks = [&] { QImage i(400, 400, QImage::Format_RGB32); QPainter p(&i); c.paint(&p); p.end(); int n = 0; for (int x = 0; x < 400; x++) n += i.pixelColor(x, 203) != QColor(Qt::white); return n; };
        c.setGrid(true); QVERIFY(marks() > 10); c.setGrid(false); QCOMPARE(marks(), 0);
        c.save(); QVERIFY(c.open(path)); QVERIFY(!c.grid());                  // the file remembers
    }
    void eraserTakesShapesAndConnectorsToo() {
        QTemporaryDir dir; qputenv("DIAGRAMS_DIR", dir.path().toUtf8());
        for (const bool end : {true, false}) {                 // the marker's eraser end, and the tool with its tip
            Files files; Canvas c; c.setSize({1600, 2000}); QVERIFY(c.open(files.create()));
            auto put = [&](const QString &style, double x, double y, double w, double h) { c.place(style, w, h, ""); c.fingerDown(c.toScreen({x, y})); c.fingerUp(); c.unselect(); QString id; for (auto &k : c.document().cells()) if (k.isShape()) id = k.id; return id; };
            const QString g = put(group, 0, 0, 500, 400), a = put(box, -150, 0, 100, 60), b = put(box, 150, 0, 100, 60);
            const_cast<Document &>(c.document()).connect(a, b, "edgeStyle=orthogonalEdgeStyle;");
            auto pen = [&](QPointF from, QPointF to) { c.penDown(c.toScreen(from), false); for (int i = 1; i <= 20; i++) c.penMoved(c.toScreen(from + (to - from) * i / 20)); c.penUp(); };
            auto rub = [&](QPointF from, QPointF to) { if (!end) c.setTool("erase"); c.penDown(c.toScreen(from), end); for (int i = 1; i <= 30; i++) c.penMoved(c.toScreen(from + (to - from) * i / 30)); c.penUp(); c.setTool("write"); };
            auto edges = [&] { int n = 0; for (auto &k : c.document().cells()) n += k.edge; return n; };
            pen({-180, -10}, {-140, 10}); c.finishInk(); QVERIFY(!c.document().inkOf(a).isEmpty());
            rub({-160, -15}, {-160, 15}); QVERIFY(c.document().inkOf(a).isEmpty()); QVERIFY(c.document().find(a)); QCOMPARE(edges(), 1);      // inside: the writing only
            rub({-120, 20}, {-170, 20}); QVERIFY(c.document().find(a));                        // inside, and nothing there
            rub({0, -40}, {0, 40}); QCOMPARE(edges(), 0); QVERIFY(c.document().find(a) && c.document().find(b));      // across the connector
            c.undo(); QCOMPARE(edges(), 1);
            pen({-180, -10}, {-140, 10}); c.finishInk();
            rub({-150, 100}, {-150, 0}); QVERIFY(!c.document().find(a)); QVERIFY(c.document().inkOf(a).isEmpty()); QCOMPARE(edges(), 0); QVERIFY(c.document().find(b));      // from outside: the shape with all it has
            c.undo(); QVERIFY(c.document().find(a)); QVERIFY(!c.document().inkOf(a).isEmpty()); QCOMPARE(edges(), 1);      // one step
            rub({-400, 150}, {100, 150}); QVERIFY(c.document().find(g));                       // a group stays
        }
    }
    void sketchesBecomeShapes() {
        QTemporaryDir dir; qputenv("DIAGRAMS_DIR", dir.path().toUtf8());
        Files files; Canvas c; c.setSize({1600, 2000}); QVERIFY(c.open(files.create()));
        auto draw = [&](const QPolygonF &p) { c.penDown(c.toScreen(p[0]), false); for (int i = 1; i < p.size(); i++) for (int k = 1; k <= 15; k++) c.penMoved(c.toScreen(p[i - 1] + (p[i] - p[i - 1]) * k / 15)); };
        auto shapes = [&] { QList<const Cell *> l; for (auto &k : c.document().cells()) if (k.isShape()) l.append(&k); return l; };
        auto ink = [&] { int n = 0; for (auto &k : c.document().cells()) n += k.ink; return n; };
        c.setTool("sketch");
        draw({{0, 3}, {121, 0}, {118, 62}, {2, 59}, {1, 5}}); c.penUp();
        QCOMPARE(shapes().size(), 1); QCOMPARE(shapes()[0]->rect, QRectF(0, 0, 120, 60)); QCOMPARE(c.tool(), QString("sketch")); QCOMPARE(ink(), 0);
        QPolygonF round; for (int i = 0; i <= 24; i++) round << QPointF(360 + 41 * std::cos(i * M_PI / 12), 30 + 39 * std::sin(i * M_PI / 12));
        draw(round); c.penUp();
        QCOMPARE(shapes().size(), 2); QVERIFY(shapes()[1]->styleText.startsWith("ellipse") && shapes()[1]->rect.width() == shapes()[1]->rect.height());
        draw({{121, 30}, {220, 34}, {318, 29}}); c.penUp();                                    // from one to the other
        QTRY_VERIFY_WITH_TIMEOUT(std::any_of(c.document().cells().begin(), c.document().cells().end(), [](auto &k) { return k.edge; }), 2000);
        const Cell *e = nullptr; for (auto &k : c.document().cells()) if (k.edge) e = &k;
        QCOMPARE(e->source, shapes()[0]->id); QCOMPARE(e->target, shapes()[1]->id); QVERIFY(near(e->route.first(), {120, 30}));
        draw({{0, 200}, {30, 260}, {60, 190}, {90, 280}}); c.penUp();                          // nothing known: stays a drawing
        QTRY_VERIFY_WITH_TIMEOUT((c.finishInk(), ink()) == 1, 2000); QCOMPARE(shapes().size(), 2);
        const QString a = shapes()[0]->id, b = shapes()[1]->id;
        draw({{-40, -40}, {460, -42}, {458, 121}, {-41, 118}, {-40, -35}}); c.penUp();         // around them: a group
        QCOMPARE(shapes().size(), 3); QCOMPARE(c.document().find(a)->parent, c.document().find(b)->parent);
        QVERIFY(Document::isContainer(*c.document().find(c.document().find(a)->parent))); QCOMPARE(c.document().find(a)->rect, QRectF(0, 0, 120, 60));
        c.undo(); QCOMPARE(shapes().size(), 2);
        c.setTool("write");                                                                    // writing, and then holding still
        draw({{0, 400}, {100, 400}, {100, 480}, {0, 480}, {0, 402}});
        QTRY_COMPARE_WITH_TIMEOUT(shapes().size(), 3, 2000); c.penMoved(c.toScreen({5, 405})); c.penUp(); c.finishInk(); QCOMPARE(ink(), 1); QCOMPARE(shapes().size(), 3);
        draw({{200, 400}, {206, 400}, {206, 408}, {200, 408}, {200, 400}}); QTest::qWait(900); c.penUp(); QCOMPARE(shapes().size(), 3);      // a letter
    }
    void arrowsAndLassos() {
        QTemporaryDir dir; qputenv("DIAGRAMS_DIR", dir.path().toUtf8());
        Files files; Canvas c; c.setSize({1600, 2000}); QVERIFY(c.open(files.create()));
        auto draw = [&](const QPolygonF &p) { c.penDown(c.toScreen(p[0]), false); for (int i = 1; i < p.size(); i++) for (int k = 1; k <= 15; k++) c.penMoved(c.toScreen(p[i - 1] + (p[i] - p[i - 1]) * k / 15)); c.penUp(); };
        auto edges = [&] { QList<const Cell *> l; for (auto &k : c.document().cells()) if (k.edge) l.append(&k); return l; };
        c.setTool("sketch");
        draw({{0, 3}, {121, 0}, {118, 62}, {2, 59}, {1, 5}});                                   // a box
        draw({{121, 30}, {250, 32}, {380, 30}, {364, 18}, {380, 30}, {365, 43}});              // an arrow from it into the open
        QTRY_COMPARE_WITH_TIMEOUT(edges().size(), 1, 2000);
        QVERIFY(!edges()[0]->source.isEmpty()); QVERIFY(edges()[0]->target.isEmpty()); QVERIFY(near(edges()[0]->route.last(), {380, 30}, 4));
        Document again = reopened(c.document()); int loose = 0; for (auto &k : again.cells()) loose += k.edge && k.target.isEmpty() && near(k.route.last(), {380, 30}, 4); QCOMPARE(loose, 1);
        draw({{0, 300}, {200, 302}, {400, 299}, {385, 288}, {400, 299}, {386, 312}});           // nothing at either end: still an arrow
        QTRY_COMPARE_WITH_TIMEOUT(edges().size(), 2, 2000);
        draw({{0, 500}, {200, 502}, {400, 499}});                                              // a line in the open: writing
        QTest::qWait(900); c.finishInk(); QCOMPARE(edges().size(), 2);

        QFile log(dir.filePath(".sketches.jsonl")); QVERIFY(log.open(QFile::ReadOnly));
        const auto lines = log.readAll().trimmed().split('\n'); QCOMPARE(lines.size(), 4);
        const auto first = QJsonDocument::fromJson(lines[0]).object(); QCOMPARE(first["became"].toString(), "rounded=0"); QVERIFY(first["strokes"].toArray()[0].toArray().size() > 10);
        QCOMPARE(QJsonDocument::fromJson(lines[1]).object()["became"].toString(), "arrow");
        QCOMPARE(QJsonDocument::fromJson(lines[3]).object()["became"].toString(), "nothing");

        // A loop drawn around things selects what has its middle inside; a box only what is all inside
        c.setTool("select"); c.setSelectMode("lasso"); QCOMPARE(c.selectMode(), QString("lasso"));
        c.unselect();                                                                          // with the marker: down, round, up
        QPolygonF round; for (int i = 0; i <= 40; i++) round << QPointF(60 + 110 * std::cos(i * M_PI / 20), 30 + 60 * std::sin(i * M_PI / 20));
        QMouseEvent down(QEvent::MouseButtonPress, c.toScreen(round[0]), c.toScreen(round[0]), Qt::RightButton, Qt::RightButton, {});
        QCoreApplication::sendEvent(&c, &down);
        for (auto &p : round) { QMouseEvent move(QEvent::MouseMove, c.toScreen(p), c.toScreen(p), Qt::NoButton, Qt::RightButton, {}); QCoreApplication::sendEvent(&c, &move); }
        QMouseEvent up(QEvent::MouseButtonRelease, c.toScreen(round.last()), c.toScreen(round.last()), Qt::RightButton, Qt::NoButton, {});
        QCoreApplication::sendEvent(&c, &up);
        QCOMPARE(c.selected(), QString("shape"));                                              // the box; the arrow's middle is outside
        c.setSelectMode("box");

        c.setConnector("endArrow=none;html=1;"); QCOMPARE(c.connector(), QString("endArrow=none;html=1;"));
        QCOMPARE(QSettings().value("connector").toString(), QString("endArrow=none;html=1;")); QSettings().remove("connector");
    }
    // A diagram with these shapes, opened in a canvas: ids in the order given
    static QStringList openWith(Canvas &c, Files &files, const QList<QRectF> &boxes, bool joinFirstTwo = false) {
        Document d = Document::blank(); QStringList ids;
        for (auto &b : boxes) ids << d.addShape("rounded=0;whiteSpace=wrap;html=1;", b, "");
        if (joinFirstTwo) ids << d.connect(ids[0], ids[1], "html=1;endArrow=block;");
        const QString path = files.create(); QFile f(path); f.open(QFile::WriteOnly); f.write(d.save()); f.close();
        c.setSize({1600, 2000}); c.open(path); c.fit(2);
        return ids;
    }
    static void drag(Canvas &c, QPointF from, QPointF to) {    // with a finger, on the screen
        c.fingerDown(from); for (int k = 1; k <= 10; k++) c.fingerMoved(from + (to - from) * k / 10); c.fingerUp();
    }
    static void tap(Canvas &c, QPointF page) { QTest::qWait(650); c.fingerDown(c.toScreen(page)); c.fingerUp(); }
    void connectorEndsMove() {
        QTemporaryDir dir; qputenv("DIAGRAMS_DIR", dir.path().toUtf8());
        Files files; Canvas c;
        const auto ids = openWith(c, files, {{0, 0, 120, 60}, {300, 0, 120, 60}, {300, 200, 120, 60}}, true);
        tap(c, {210, 30}); QCOMPARE(c.selected(), QString("connector"));
        drag(c, c.toScreen(c.document().find(ids[3])->route.last()), c.toScreen({360, 230}));       // its end onto the third shape
        QCOMPARE(c.document().find(ids[3])->target, ids[2]); QCOMPARE(c.document().find(ids[3])->source, ids[0]);
        drag(c, c.toScreen(c.document().find(ids[3])->route.last()), c.toScreen({600, 400}));       // and into the open
        const Cell *e = c.document().find(ids[3]); QVERIFY(e->target.isEmpty()); QVERIFY(near(e->route.last(), {600, 400}, 2));
        Document again = reopened(c.document()); QVERIFY(again.find(ids[3])->target.isEmpty());
        c.undo(); QCOMPARE(c.document().find(ids[3])->target, ids[2]);
    }
    void guidesLineUp() {
        QTemporaryDir dir; qputenv("DIAGRAMS_DIR", dir.path().toUtf8());
        Files files; Canvas c;
        const auto ids = openWith(c, files, {{0, 0, 120, 60}, {300, 103, 120, 60}});
        tap(c, {60, 30}); QCOMPARE(c.selected(), QString("shape"));
        drag(c, c.toScreen({60, 30}), c.toScreen({60, 132}));           // 102 down: its top 1 away from the other's
        QCOMPARE(c.document().find(ids[0])->rect.top(), 103.0);
        drag(c, c.toScreen({60, 133}), c.toScreen({60, 333}));          // nothing to line up with: the grid
        QCOMPARE(c.document().find(ids[0])->rect.top(), 300.0);
    }
    void arrowIntoTheOpenMakesAShape() {
        QTemporaryDir dir; qputenv("DIAGRAMS_DIR", dir.path().toUtf8());
        Files files; Canvas c;
        const auto ids = openWith(c, files, {{0, 0, 120, 60}});
        tap(c, {60, 30});
        const QRectF r = c.selectedArea();
        drag(c, QPointF(r.right() + 62, r.center().y()), c.toScreen({400, 30}));      // the arrow on the right, let go in the open
        QList<const Cell *> shapes, edges;
        for (auto &k : c.document().cells()) { if (k.isShape()) shapes << &k; if (k.edge) edges << &k; }
        QCOMPARE(shapes.size(), 2); QCOMPARE(edges.size(), 1);
        QCOMPARE(shapes[1]->rect.size(), QSizeF(120, 60)); QCOMPARE(shapes[1]->styleText, shapes[0]->styleText);
        QVERIFY(near(shapes[1]->rect.center(), {400, 30}, 10));
        QCOMPARE(edges[0]->source, ids[0]); QCOMPARE(edges[0]->target, shapes[1]->id);
        QCOMPARE(c.selected(), QString("shape"));
        c.undo(); int n = 0; for (auto &k : c.document().cells()) n += k.isShape() || k.edge; QCOMPARE(n, 1);
    }
    void groupsAndLocks() {
        QTemporaryDir dir; qputenv("DIAGRAMS_DIR", dir.path().toUtf8());
        Files files; Canvas c;
        const auto ids = openWith(c, files, {{0, 0, 120, 60}, {200, 100, 120, 60}, {500, 0, 120, 60}, {500, 200, 120, 60}}, true);
        c.setTool("select"); tap(c, {60, 30}); tap(c, {260, 130}); QCOMPARE(c.selected(), QString("several"));
        c.groupSelected(); QVERIFY(c.isGroup());
        const QString group = c.document().find(ids[0])->parent; QVERIFY(Document::isGroup(*c.document().find(group)));
        QCOMPARE(c.document().find(ids[4])->parent, group);           // the connector between them goes along
        c.setTool("write"); c.unselect();
        tap(c, {60, 30}); QVERIFY(c.isGroup());                       // a tap takes the group
        drag(c, c.toScreen({60, 30}), c.toScreen({60, 230}));
        QCOMPARE(c.document().find(ids[0])->rect, QRectF(0, 200, 120, 60)); QCOMPARE(c.document().find(ids[1])->rect, QRectF(200, 300, 120, 60));
        tap(c, {60, 230}); QCOMPARE(c.selected(), QString("shape")); QVERIFY(!c.isGroup());      // then what is in it
        Document again = reopened(c.document()); QCOMPARE(again.find(ids[1])->rect, QRectF(200, 300, 120, 60));
        c.unselect(); tap(c, {60, 230}); c.ungroupSelected();
        QCOMPARE(c.selected(), QString("several")); QVERIFY(!c.document().find(group));
        QCOMPARE(c.document().find(ids[1])->rect, QRectF(200, 300, 120, 60)); QCOMPARE(c.document().find(ids[4])->parent, c.document().find(ids[2])->parent);

        c.unselect(); tap(c, {560, 30}); c.setLocked(true); QVERIFY(c.locked());
        drag(c, c.toScreen({560, 30}), c.toScreen({560, 500}));       // stays
        QCOMPARE(c.document().find(ids[2])->rect.topLeft(), QPointF(500, 0));
        tap(c, {560, 30}); c.deleteSelected(); QVERIFY(c.document().find(ids[2]));
        c.setTool("erase"); drag(c, c.toScreen({480, 30}), c.toScreen({640, 30})); c.setTool("write");
        QVERIFY(c.document().find(ids[2]));
        tap(c, {560, 30}); c.setLocked(false); QVERIFY(!c.locked()); QCOMPARE(c.styleOf("locked"), QString());
    }
    void pagesHaveNames() {
        QTemporaryDir dir; qputenv("DIAGRAMS_DIR", dir.path().toUtf8());
        Files files; Canvas c; openWith(c, files, {{0, 0, 120, 60}});
        c.addPage(); QCOMPARE(c.pages(), 2); QCOMPARE(c.page(), 1);
        c.renamePage(1, " Second "); c.renamePage(0, "  ");
        QCOMPARE(c.pageNames(), QStringList({"Page-1", "Second"}));
        const QString path = c.path(); QVERIFY(c.save());
        Canvas d; QVERIFY(d.open(path)); QCOMPARE(d.pageNames(), QStringList({"Page-1", "Second"}));
    }
    void templatesOpen() {                                     // every one that Main.qml offers
        QTemporaryDir dir; qputenv("DIAGRAMS_DIR", dir.path().toUtf8());
        Files files;
        for (const char *t : {"flowchart", "org-chart", "mind-map", "swimlanes", "timeline", "kanban"}) {
            Document d; QString e; QFile f(files.create(t)); QVERIFY(f.open(QFile::ReadOnly));
            QVERIFY2(d.load(f.readAll(), &e), t);
            int shapes = 0, edges = 0; for (auto &c : d.cells()) { shapes += c.isShape(); edges += c.edge; }
            QVERIFY2(shapes >= 5, t);
        }
        QFile blank(files.create()); QVERIFY(blank.open(QFile::ReadOnly));
        Document d; QString e; QVERIFY(d.load(blank.readAll(), &e)); for (auto &c : d.cells()) QVERIFY(!c.isShape());
    }
    void shapesLeaveTheSideBar() {
        QSettings().remove("hiddenShapes"); QSettings().remove("pinnedShapes"); QSettings().remove("recentShapes");
        ShapeLibrary quick; quick.setGroup("Quick");
        const QString first = quick.data(quick.index(0), Qt::UserRole + 1).toString(); QVERIFY(!first.isEmpty());
        quick.remove(first);
        for (int i = 0; i < quick.rowCount(); i++) QVERIFY(quick.data(quick.index(i), Qt::UserRole + 1).toString() != first);
        quick.togglePin(first); quick.remove(first); QVERIFY(!QSettings().value("pinnedShapes").toStringList().contains(first));
        quick.used(first); QCOMPARE(quick.data(quick.index(0), Qt::UserRole + 1).toString(), first);       // back when used again
    }
    void closeUp() {
        QTemporaryDir dir; qputenv("DIAGRAMS_DIR", dir.path().toUtf8());
        Files files; Canvas c; c.setSize({1600, 2000}); QVERIFY(c.open(files.create()));
        c.place("aspect=fixed;verticalLabelPosition=bottom;shape=mxgraph.aws4.resourceIcon;resIcon=mxgraph.aws4.lambda;", 78, 78, "");
        c.fingerDown({800, 800}); c.fingerUp();
        QString a; for (auto &k : c.document().cells()) if (k.isShape()) a = k.id;
        const QPointF was = c.toPage({0, 0});
        c.writeUpClose(); QVERIFY(c.closeUp()); QCOMPARE(c.zoomPercent(), 400);
        c.penDown({100, 100}, false); c.penMoved({200, 200}); c.penUp();       // even beside it
        c.finishInk(); QVERIFY(!c.document().inkOf(a).isEmpty());
        c.leaveCloseUp(); QVERIFY(near(c.toPage({0, 0}), was));
    }
    void strokesAreUndoneOneByOne() {
        QTemporaryDir dir; qputenv("DIAGRAMS_DIR", dir.path().toUtf8());
        Files files; Canvas c; c.setSize({1600, 2000}); QVERIFY(c.open(files.create()));
        c.place(box, 300, 200, ""); c.fingerDown({800, 800}); c.fingerUp();
        auto pen = [&](double x) { c.penDown({x, 700}, false); c.penMoved({x, 760}); c.penUp(); };
        auto strokes = [&] { c.finishInk(); int n = 0; for (auto &k : c.document().cells()) if (k.ink) n += Document::strokes(k).size(); return n; };
        for (int i = 0; i < 60; i++) pen(600 + 5 * i);
        const QByteArray all = (strokes(), c.document().save());
        QCOMPARE(strokes(), 60);
        c.undo(); QCOMPARE(strokes(), 59); c.undo(); c.undo(); QCOMPARE(strokes(), 57);
        c.redo(); QCOMPARE(strokes(), 58); c.redo(); c.redo(); QCOMPARE(strokes(), 60); QVERIFY(!c.canRedo());
        for (int i = 0; i < 60; i++) c.undo();
        QCOMPARE(strokes(), 0); QVERIFY(c.document().cells().size() > 2);
        c.undo(); QCOMPARE(c.document().cells().size(), 2); QVERIFY(!c.canUndo());     // the box
        for (int i = 0; i < 61; i++) c.redo();
        QCOMPARE(strokes(), 60); QVERIFY(!c.canRedo());                               // in the right order: the box first
        pen(950); c.undo(); pen(960); QVERIFY(!c.canRedo()); QCOMPARE(strokes(), 61);
        for (auto &k : c.document().cells()) if (k.ink) QVERIFY(Document::strokes(k).size() <= 24);
        Document again; QVERIFY(again.load(c.document().save(), nullptr));            // the quick way gives the same list
        QCOMPARE(again.cells().size(), c.document().cells().size());
        for (int i = 0; i < again.cells().size(); i++) { QCOMPARE(again.cells()[i].id, c.document().cells()[i].id); QCOMPARE(again.cells()[i].parentIndex, c.document().cells()[i].parentIndex); QVERIFY(near(again.cells()[i].rect.center(), c.document().cells()[i].rect.center())); }
    }
    void wordsStayTogetherWhenResized() {                      // in several cells, but one piece
        Document d = Document::blank();
        const QString a = d.addShape(box, {0, 0, 100, 100}, "");
        const QString i1 = d.write(Stroke{{{20, 40}, {40, 60}}, 1}, a, "", Qt::black), i2 = d.write(Stroke{{{45, 40}, {65, 60}}, 1}, a, "", Qt::black);
        d.resize(a, {0, 0, 400, 100});
        QCOMPARE(d.find(i2)->rect.left() - d.find(i1)->rect.left(), 25.0);
    }
    void writingOnAFullPageIsQuick() {
        QTemporaryDir dir; qputenv("DIAGRAMS_DIR", dir.path().toUtf8());
        Files files; Canvas c; c.setSize({1600, 2000}); QVERIFY(c.open(files.create()));
        c.place(box, 600, 800, ""); c.fingerDown({800, 1000}); c.fingerUp(); c.unselect();
        QList<double> took;
        for (int i = 0; i < 1000; i++) {
            const QPointF p(200 + i % 40 * 28, 200 + i / 40 * 60);
            c.penDown(p, false); for (int k = 1; k < 50; k++) c.penMoved(p + QPointF(10 * std::sin(k / 4.), k));
            QElapsedTimer t; t.start(); c.penUp(); took.append(t.nsecsElapsed() / 1e6);
        }
        double early = 0, late = 0; for (int i = 0; i < 200; i++) { early = std::max(early, took[i]); late = std::max(late, took[800 + i]); }
        qInfo("slowest end of a stroke: %.2f ms among the first 200, %.2f ms among the last 200 of 1000", early, late);
        QVERIFY(late < 15);
    }
    void fileChangedElsewhere() {
        QTemporaryDir dir; qputenv("DIAGRAMS_DIR", dir.path().toUtf8());
        Files files; Canvas c; c.setSize({1600, 2000}); const QString path = files.create(); QVERIFY(c.open(path));
        QFile f(path); QVERIFY(f.open(QFile::WriteOnly)); f.write(page("")); f.close();
        QVERIFY(f.open(QFile::ReadWrite)); f.setFileTime(QDateTime::currentDateTime().addSecs(60), QFile::FileModificationTime); f.close();
        c.place(box, 10, 10, ""); c.fingerDown({500, 500}); c.fingerUp();
        QVERIFY(c.save()); QVERIFY(c.path() != path); QCOMPARE(files.list().size(), 2);
        QVERIFY(f.open(QFile::ReadOnly)); QCOMPARE(f.readAll(), page(""));
    }
    void fileNames() {
        QTemporaryDir dir; qputenv("DIAGRAMS_DIR", dir.path().toUtf8());
        Files files; const QString a = files.create(), b = files.create(); QVERIFY(a != b);
        const QString c = files.rename(a, "../../evil/name"); QVERIFY(c.startsWith(dir.path() + '/')); QCOMPARE(files.list().size(), 2);
        QVERIFY(files.rename(b, QFileInfo(c).completeBaseName()) != c);        // never over another file
        QCOMPARE(files.rename(c, "  "), QString());
        files.trash(c); QCOMPARE(files.list().size(), 1);
    }

    // ---- The reader's library
    void aPdfHasEveryPageAndTheFile() {
        Document d = Document::blank();
        d.addShape(box, {0, 0, 100, 100}, "One"); d.addPage(); d.addShape(box, {-3000, 0, 9000, 100}, "Two");
        const QByteArray file = d.save(), pdf = pdfOf(d, file, "Made up");
        QVERIFY(pdf.startsWith("%PDF-")); QVERIFY(pdf.trimmed().endsWith("%%EOF"));
        QCOMPARE(pdf.count("/Type /Page\n"), 2);
        QVERIFY(pdf.contains("/EmbeddedFiles"));
    }
    void libraryFollowsTheDiagrams() {
        QTemporaryDir dir, lib; qputenv("DIAGRAMS_DIR", dir.path().toUtf8());
        auto docs = [&] { QHash<QString, QJsonObject> all; for (auto &f : QDir(lib.path()).entryInfoList({"*.metadata"})) all[f.completeBaseName()] = json(f.filePath()); return all; };
        auto idOf = [&](const QString &name) { const auto all = docs(); for (auto i = all.begin(); i != all.end(); ++i) if (i.value()["visibleName"] == name) return i.key(); return QString(); };
        auto change = [&](const QString &path) { QFile f(path); if (!f.open(QFile::ReadOnly)) qFatal("no file"); Document d; QString e; d.load(f.readAll(), &e); f.close(); d.addShape(box, {0, 0, 50, 50}, ""); if (!f.open(QFile::WriteOnly)) qFatal("no file"); f.write(d.save()); };
        auto fill = [&](const QStringList &only = {}) { return Bookshelf::fill(dir.path(), lib.path(), only); };
        Files files; const QString a = files.rename(files.create(), "Alpha"), b = files.rename(files.create(), "Beta");

        QCOMPARE(fill({"Alpha"}).written, 1); QCOMPARE(docs().size(), 2);      // the folder and one PDF
        const QString folder = idOf("Diagrams"), alpha = idOf("Alpha"); QCOMPARE(docs()[alpha]["parent"].toString(), folder); QCOMPARE(docs()[folder]["type"].toString(), "CollectionType");
        auto r = fill(); QCOMPARE(r.written, 1); QCOMPARE(r.unchanged, 1); QCOMPARE(docs().size(), 3);
        QCOMPARE(fill().unchanged, 2);
        for (auto &id : docs().keys()) { QVERIFY(!QUuid(id).isNull()); QVERIFY(QFile::exists(lib.filePath(id + ".content"))); }
        QCOMPARE(json(lib.filePath(alpha + ".content"))["fileType"].toString(), "pdf");
        QCOMPARE(json(lib.filePath(alpha + ".content"))["pageCount"].toInt(), 1); QCOMPARE(json(lib.filePath(alpha + ".content"))["pages"].toArray().size(), 1);

        // a change goes into the same document; its name and place in the library are the owner's
        const QString beta = idOf("Beta"); auto m = json(lib.filePath(beta + ".metadata")); m["visibleName"] = "Mine"; m["parent"] = ""; m["pinned"] = true; store(lib.filePath(beta + ".metadata"), m);
        QVERIFY(QDir().mkpath(lib.filePath(beta + ".thumbnails"))); store(lib.filePath(beta + ".thumbnails/p1.png"), {{"old", 1}});
        QFile pdf(lib.filePath(beta + ".pdf")); QVERIFY(pdf.open(QFile::ReadOnly)); const QByteArray before = pdf.readAll(); pdf.close();
        change(b); QCOMPARE(fill().written, 1); QCOMPARE(docs().size(), 3);
        QVERIFY(pdf.open(QFile::ReadOnly)); QVERIFY(pdf.readAll() != before);
        QVERIFY(!QFile::exists(lib.filePath(beta + ".thumbnails/p1.png"))); QCOMPARE(json(dir.filePath(".old-covers/" + beta + "/p1.png"))["old"].toInt(), 1);
        QCOMPARE(docs()[beta]["visibleName"].toString(), "Mine"); QCOMPARE(docs()[beta]["parent"].toString(), ""); QVERIFY(docs()[beta]["pinned"].toBool());

        // renamed in the app: the same document with the new name
        const QString a2 = files.rename(a, "Alpha two"); QCOMPARE(fill().written, 1); QCOMPARE(idOf("Alpha two"), alpha); QCOMPARE(docs().size(), 3);

        // deleted in the reader: not made again
        m = docs()[alpha]; m["parent"] = "trash"; store(lib.filePath(alpha + ".metadata"), m);
        change(a2); r = fill(); QCOMPARE(r.written, 0); QCOMPARE(r.leftAlone, 1);
        QVERIFY(QFile::remove(lib.filePath(alpha + ".metadata"))); QCOMPARE(fill().leftAlone, 1);

        // moved to the trash in the app: a new diagram of that name does not take over the old PDF
        files.trash(b); const QString c = files.rename(files.create(), "Beta"); QCOMPARE(QFileInfo(c).fileName(), "Beta.drawio");
        QCOMPARE(fill().written, 1); QVERIFY(idOf("Beta") != beta); QCOMPARE(docs()[beta]["visibleName"].toString(), "Mine"); QCOMPARE(docs()[idOf("Beta")]["parent"].toString(), folder);
    }
    void libraryAfterAStopHalfway() {                          // the document was noted, but is not complete
        QTemporaryDir dir, lib; qputenv("DIAGRAMS_DIR", dir.path().toUtf8());
        Files files; const QString a = files.rename(files.create(), "Alpha");
        QCOMPARE(Bookshelf::fill(dir.path(), lib.path()).written, 1);
        auto record = json(dir.filePath(".library.json")); auto all = record["diagrams"].toObject(); auto entry = all["Alpha.drawio"].toObject();
        const QString id = entry["id"].toString(); entry.remove("sha"); all["Alpha.drawio"] = entry; record["diagrams"] = all; store(dir.filePath(".library.json"), record);
        QVERIFY(QFile::remove(lib.filePath(id + ".metadata")));
        QCOMPARE(Bookshelf::fill(dir.path(), lib.path()).written, 1);
        QVERIFY(QFile::exists(lib.filePath(id + ".metadata"))); QCOMPARE(QDir(lib.path()).entryList({"*.pdf"}).size(), 1);
        QVERIFY(QFile::resize(a, 0)); QCOMPARE(Bookshelf::fill(dir.path(), lib.path()).failed, QStringList("Alpha"));
        QCOMPARE(Bookshelf::fill(dir.path(), lib.path() + "/none").failed.size(), 1);
    }
    void aFolderThatIsThereIsUsed() {                          // one made by hand, not the one in the trash
        QTemporaryDir dir, lib; qputenv("DIAGRAMS_DIR", dir.path().toUtf8());
        Files files; files.create();
        store(lib.filePath("a.metadata"), {{"type", "CollectionType"}, {"visibleName", "Diagrams"}, {"parent", "trash"}});
        store(lib.filePath("b.metadata"), {{"type", "CollectionType"}, {"visibleName", "Diagrams"}, {"parent", ""}});
        QCOMPARE(Bookshelf::fill(dir.path(), lib.path()).written, 1);
        QCOMPARE(json(dir.filePath(".library.json"))["folder"].toString(), "b");
    }
};

// diagrams_test --files DIR [OUT]: opens, saves and draws every draw.io file in a folder
static int checkFolder(const QString &folder, const QString &out) {
    { QFile f(":/assets/stencils.json"); if (f.open(QFile::ReadOnly)) Stencils::load(f.readAll()); }
    int good = 0, skipped = 0, bad = 0, unknown = 0, cells = 0; QHash<QString, int> missing;
    QDirIterator it(folder, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString path = it.next();
        if (!path.endsWith(".drawio") && !path.endsWith(".xml")) continue;
        QFile f(path); if (!f.open(QFile::ReadOnly)) continue;
        const QByteArray data = f.readAll();
        Document d, again; QString e;
        if (!d.load(data, &e)) { skipped++; std::cout << "not opened: " << qPrintable(path) << ": " << qPrintable(e) << "\n"; continue; }
        const QByteArray saved = d.save();
        if (!again.load(saved, &e) || again.save() != saved) { bad++; std::cout << "CHANGED: " << qPrintable(path) << "\n"; continue; }
        if (auto a = Node::parse(data); a && a->name == u"mxfile" && a->children.value(0) && a->children[0]->text.trimmed().isEmpty()) {
            a->remove(u"compressed");
            bool packed = false; for (auto &p : a->children) packed |= !p->text.trimmed().isEmpty() || p->children.isEmpty();
            if (!packed && !same(*a, *Node::parse(saved))) { bad++; std::cout << "CHANGED: " << qPrintable(path) << "\n"; continue; }
        }
        for (int i = 0; i < d.pages(); i++) {
            d.showPage(i);
            for (auto &c : d.cells()) if (c.vertex) { cells++; if (!shapeIsKnown(*c.style)) { unknown++; missing[c.style->shape.left(60)]++; } }
        }
        d.showPage(0);
        if (!out.isEmpty()) {
            Canvas c; c.setSize({1200, 1200});
            QFile t(out + "/in.drawio"); if (!t.open(QFile::WriteOnly)) return 2; t.write(saved); t.close();
            c.open(t.fileName());
            QImage i(1200, 1200, QImage::Format_RGB32); QPainter p(&i); c.paint(&p); p.end();
            i.save(out + '/' + QFileInfo(path).completeBaseName() + ".ours.png");
            QFile pdf(out + '/' + QFileInfo(path).completeBaseName() + ".ours.pdf"); if (pdf.open(QFile::WriteOnly)) pdf.write(pdfOf(d, saved, QFileInfo(path).completeBaseName()));
        }
        good++;
    }
    std::cout << good << " files fine, " << skipped << " not opened, " << bad << " changed by saving; " << unknown << " of " << cells << " shapes drawn as a plain box\n";
    QList<std::pair<int, QString>> top; for (auto m = missing.begin(); m != missing.end(); ++m) top.append({-m.value(), m.key()});
    std::sort(top.begin(), top.end());
    for (auto &[n, s] : top.mid(0, 40)) std::cout << "  " << -n << "  " << qPrintable(s) << "\n";
    return bad ? 1 : 0;
}

int main(int argc, char **argv) {
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QGuiApplication app(argc, argv);
    if (app.arguments().value(1) == "--files") return checkFolder(app.arguments().value(2), app.arguments().value(3));
    Test t; return QTest::qExec(&t, argc, argv);
}
#include "test.moc"
