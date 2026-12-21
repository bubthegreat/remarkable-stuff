#include "refreshmode.h"
#include "epaper.h"

void RefreshMode::setMode(const QString &m) {
    m_mode = m;
    if (!isComponentComplete()) return;
    if (!m_item && (m_item = Epaper::modeItem(this))) m_item->setSize(size());
    Epaper::setMode(m_item, m.toLatin1().constData());
}
void RefreshMode::geometryChange(const QRectF &now, const QRectF &before) {
    QQuickItem::geometryChange(now, before);
    if (m_item) m_item->setSize(now.size());
}
