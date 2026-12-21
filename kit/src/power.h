#pragma once
#include <QElapsedTimer>
#include <QObject>
#include <QProcess>
#include <QSocketNotifier>
#include <QTimer>
#include <QtQml/qqmlregistration.h>
#include <memory>
#include <vector>

// Sleep as the reader does it: on the power button, when the cover closes, and after a while without use. The system
// is told to ignore the button and the cover (logind's HandlePowerKey and HandleLidSwitch), because the reader handles
// them itself; an app that takes the reader's place has to do the same, or the screen stays on.
//
// When it is time, `sleepWanted` asks the window to show the sleep picture; the window calls `sleepNow` once the
// picture is on the screen. `woke` follows when the tablet is awake again. AppWindow does all of this.
class Power : public QObject {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(QString picture READ picture CONSTANT)          // the reader's sleep picture, as it is set there
    Q_PROPERTY(int idleDelay READ idleDelay CONSTANT)          // ms without use before sleeping; 0: never
public:
    explicit Power(QObject *parent = nullptr);
    ~Power() override;
    QString picture() const { return m_picture; }
    int idleDelay() const { return m_idleDelay; }
    Q_INVOKABLE void sleepNow();
signals:
    void sleepWanted(const QString &why);                      // "button", "cover" or "idle"
    void woke();
private:
    void want(const char *why);
    void awake(const char *how);
    void readButtons();
    void checkIdle();
    struct Device { int fd; std::unique_ptr<QSocketNotifier> notifier; };
    std::vector<Device> m_buttons;                             // the power button and the cover: read at once
    std::vector<int> m_others;                                 // marker and touch: only looked at for signs of use
    QString m_picture;
    int m_idleDelay = 0;
    bool m_asleep = false;
    QElapsedTimer m_used, m_awake;                             // since the last use; since the last wake
    QTimer m_idle, m_stuck;
    QProcess m_suspend;
};
