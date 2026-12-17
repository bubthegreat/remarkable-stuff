#pragma once
#include <QObject>
#include <QPointF>
#include <QSocketNotifier>
#include <memory>

// The tablet's marker. Qt does not handle it on the tablet (reMarkable's developer docs leave it to the app), so
// this reads the kernel's input device. Positions are shares of the screen, 0 to 1, in portrait.
class Pen : public QObject {
    Q_OBJECT
public:
    explicit Pen(QObject *parent = nullptr);
    ~Pen() override;
    bool found() const { return m_fd >= 0; }
signals:
    void near(bool near);                                      // the marker is close to the screen
    void down(QPointF at, bool eraser);
    void moved(QPointF at);
    void up();
private:
    void read();
    int m_fd = -1;
    std::unique_ptr<QSocketNotifier> m_notifier;
    int m_xMin = 0, m_xMax = 1, m_yMin = 0, m_yMax = 1, m_x = 0, m_y = 0;
    bool m_touch = false, m_wasTouch = false, m_eraser = false, m_near = false, m_wasNear = false, m_dropped = false;
};
