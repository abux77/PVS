#pragma once

#include <QByteArray>
#include <QColor>
#include <QImage>
#include <QQuickPaintedItem>

class Backend;

// Pixel-crisp SSD1306 128x64 OLED mirror fed directly from Backend's framebuffer.
class OledView : public QQuickPaintedItem {
    Q_OBJECT
    Q_PROPERTY(QObject *source READ source WRITE setSource NOTIFY sourceChanged)
    Q_PROPERTY(QColor pixelColor READ pixelColor WRITE setPixelColor NOTIFY pixelColorChanged)

public:
    explicit OledView(QQuickItem *parent = nullptr);

    QObject *source() const;
    void setSource(QObject *source);

    QColor pixelColor() const { return m_pixelColor; }
    void setPixelColor(const QColor &color);

    void paint(QPainter *painter) override;

signals:
    void sourceChanged();
    void pixelColorChanged();

private:
    void rebuildImage();

    Backend *m_backend = nullptr;
    QColor m_pixelColor = QColor("#e8f4ff");
    QColor m_lastColor;
    int m_lastRenderedFrames = -1;
    QImage m_image;
};
