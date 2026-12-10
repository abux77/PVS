#pragma once

#include <QObject>
#include <QString>

// Abstract file picker so production uses xdg-desktop-portal over D-Bus
// while offscreen tests can inject deterministic paths.
class FilePicker : public QObject {
    Q_OBJECT

public:
    explicit FilePicker(QObject *parent = nullptr) : QObject(parent) {}
    ~FilePicker() override = default;

    virtual void openFirmwareFile(const QString &title, const QString &currentFolder) = 0;

signals:
    void fileSelected(const QString &path);
    void failed(const QString &error);
};
