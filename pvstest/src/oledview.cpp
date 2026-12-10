#include "oledview.h"

#include "backend.h"

#include <QPainter>
#include <QRectF>

OledView::OledView(QQuickItem *parent)
    : QQuickPaintedItem(parent),
      m_image(128, 64, QImage::Format_ARGB32) {
    m_image.fill(QColor("#050608"));
    setAntialiasing(false);
}

QObject *OledView::source() const {
    return m_backend;
}

void OledView::setSource(QObject *obj) {
    auto *b = qobject_cast<Backend *>(obj);
    if (m_backend == b)
        return;
    if (m_backend)
        disconnect(m_backend, nullptr, this, nullptr);
    m_backend = b;
    m_lastRenderedFrames = -1;
    if (m_backend) {
        connect(m_backend, &Backend::oledFrameChanged, this, &OledView::rebuildImage);
        connect(m_backend, &Backend::oledChanged, this, &OledView::rebuildImage);
    }
    rebuildImage();
    emit sourceChanged();
}

void OledView::setPixelColor(const QColor &color) {
    if (m_pixelColor == color)
        return;
    m_pixelColor = color;
    rebuildImage();
    emit pixelColorChanged();
}

void OledView::rebuildImage() {
    const int frames = m_backend ? m_backend->oledFrames() : 0;
    if (frames == m_lastRenderedFrames && m_pixelColor == m_lastColor)
        return;
    m_lastRenderedFrames = frames;
    m_lastColor = m_pixelColor;

    const QRgb bg = QColor("#050608").rgba();
    const QRgb fg = m_pixelColor.rgba();

    if (m_backend && frames > 0) {
        const QByteArray pixels = m_backend->oledPixels();
        const bool inverted = m_backend->oledInverted();
        if (pixels.size() == 1024) {
            for (int y = 0; y < 64; ++y) {
                auto *scanline = reinterpret_cast<QRgb *>(m_image.scanLine(y));
                const int pageOffset = (y >> 3) * 128;
                const uint8_t mask = static_cast<uint8_t>(1u << (y & 7));
                for (int x = 0; x < 128; ++x) {
                    const bool lit = ((static_cast<uint8_t>(pixels[pageOffset + x]) & mask) != 0) != inverted;
                    scanline[x] = lit ? fg : bg;
                }
            }
            update();
            return;
        }
    }
    m_image.fill(bg);
    update();
}

void OledView::paint(QPainter *painter) {
    painter->setRenderHint(QPainter::SmoothPixmapTransform, false);
    painter->fillRect(boundingRect(), QColor("#050608"));

    // Integer-aspect fit inside the item bounds so SSD1306 pixels stay crisp.
    const double scale = qMin(width() / 128.0, height() / 64.0);
    const double drawW = 128.0 * scale;
    const double drawH = 64.0 * scale;
    const QRectF target((width() - drawW) * 0.5, (height() - drawH) * 0.5, drawW, drawH);
    painter->drawImage(target, m_image);
}
