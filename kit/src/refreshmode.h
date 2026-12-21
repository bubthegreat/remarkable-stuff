#pragma once
#include <QQuickItem>
#include <QtQml/qqmlregistration.h>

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
