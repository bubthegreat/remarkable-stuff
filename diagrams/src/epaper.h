#pragma once
#include <QRect>
class QQuickItem;

// The parts of reMarkable's display library (libqsgepaper) that its SDK ships without headers. On a computer, or
// with a library that differs, all of this does nothing.
namespace Epaper {
bool available();
QQuickItem *modeItem(QQuickItem *parent);        // what lies under it is refreshed in its mode; null if not available
void setMode(QQuickItem *modeItem, const char *mode);   // "UI", "Content", "Animation", "Mono", "Pen"
void finish();                                   // waits until the panel has finished what it is doing (for measuring)
}
