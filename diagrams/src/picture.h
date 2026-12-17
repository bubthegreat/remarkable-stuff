#pragma once
#include "document.h"
#include <QPainter>

// Draws what lies in this part of the page that is shown; everything if it is empty. Not the background or the grid.
void paintCells(QPainter &p, const Document &doc, const QRectF &part = {});

// All pages as a PDF, with the draw.io file inside as an attachment
QByteArray pdfOf(Document doc, const QByteArray &file, const QString &name);
