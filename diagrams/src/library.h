#pragma once
#include <QAbstractListModel>
#include <QQuickPaintedItem>
#include <QtQml/qqmlregistration.h>

// The shapes to choose from: those of one group, or those that match a search.
class ShapeLibrary : public QAbstractListModel {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(QStringList groups READ groups CONSTANT)
    Q_PROPERTY(QString group MEMBER m_group WRITE setGroup NOTIFY changed)
    Q_PROPERTY(QString search MEMBER m_search WRITE setSearch NOTIFY changed)
    Q_PROPERTY(int count READ count NOTIFY changed)
public:
    struct Shape { QString group, name, style, label, tags; double w, h; };
    explicit ShapeLibrary(QObject *parent = nullptr);
    ~ShapeLibrary() override;
    static const QList<Shape> &all();
    QStringList groups() const;
    int count() const { return m_shown.size(); }
    void setGroup(const QString &g);
    void setSearch(const QString &s);
    Q_INVOKABLE void used(const QString &style);               // goes to the front of "Recent"
    Q_INVOKABLE void togglePin(const QString &style);          // pinned shapes stay in the side bar
    Q_INVOKABLE void remove(const QString &style);             // out of the side bar, until it is used again
    int rowCount(const QModelIndex & = {}) const override { return m_shown.size(); }
    QVariant data(const QModelIndex &i, int role) const override;
    QHash<int, QByteArray> roleNames() const override;
signals:
    void changed();
private:
    void refresh();
    QString m_group = "General", m_search;
    QList<int> m_shown;
};

// What the app remembers about itself
class Preferences : public QObject {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(bool barOnTheRight READ right WRITE setRight NOTIFY changed)
public:
    using QObject::QObject;
    bool right() const;
    void setRight(bool r);
signals:
    void changed();
};

// A small picture of a shape
class ShapeIcon : public QQuickPaintedItem {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(QString shapeStyle MEMBER m_style WRITE setShapeStyle)
    Q_PROPERTY(qreal shapeWidth MEMBER m_w)
    Q_PROPERTY(qreal shapeHeight MEMBER m_h)
public:
    void setShapeStyle(const QString &s) { m_style = s; update(); }
    void paint(QPainter *p) override;
private:
    QString m_style; qreal m_w = 100, m_h = 100;
};

// How the panel refreshes what is under this item: "UI" looks best and takes about a second, "Animation" is quick
// and rough, "Pen" is the quickest and only for black on white. Does nothing on a computer.
class RefreshMode : public QQuickItem {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(QString mode MEMBER m_mode WRITE setMode)
public:
    using QQuickItem::QQuickItem;
    void setMode(const QString &m);
protected:
    void componentComplete() override { QQuickItem::componentComplete(); setMode(m_mode); }
    void geometryChange(const QRectF &now, const QRectF &before) override;
private:
    QString m_mode = "UI"; QQuickItem *m_item = nullptr;
};

// Signs for buttons; the tablet's font has no arrows
class Sign : public QQuickPaintedItem {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(QString name MEMBER m_name WRITE setName)
    Q_PROPERTY(QColor color MEMBER m_color WRITE setColor)
public:
    using QQuickPaintedItem::QQuickPaintedItem;
    void setName(const QString &n) { m_name = n; update(); }
    void setColor(const QColor &c) { m_color = c; update(); }
    void paint(QPainter *p) override;
private:
    QString m_name; QColor m_color = Qt::black;
};

// The diagrams on the tablet: *.drawio and *.xml in one folder
class Files : public QObject {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(QString folder READ folder CONSTANT)
    Q_PROPERTY(QVariantList list READ list NOTIFY changed)
public:
    using QObject::QObject;
    static QString folder();
    QVariantList list() const;                                 // newest first: {name, path, changed}
    Q_INVOKABLE QString create(const QString &from = {});   // from one of assets/templates, by its name
    Q_INVOKABLE QString rename(const QString &path, const QString &name);   // the new path; empty if that did not work
    Q_INVOKABLE QString copy(const QString &path);
    Q_INVOKABLE void trash(const QString &path);               // moves it to the folder ".trash"
    Q_INVOKABLE void refresh() { emit changed(); }
signals:
    void changed();
};
