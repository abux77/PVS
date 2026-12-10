#pragma once

#include "filepicker.h"

#include <QDBusObjectPath>
#include <QVariantMap>

// Opens native file dialogs through xdg-desktop-portal (org.freedesktop.portal.FileChooser)
// without linking Qt Widgets or QFileDialog.
class PortalFilePicker : public FilePicker {
    Q_OBJECT

public:
    explicit PortalFilePicker(QObject *parent = nullptr);
    void openFirmwareFile(const QString &title, const QString &currentFolder) override;

private slots:
    void onPortalResponse(uint response, const QVariantMap &results);

private:
    QString m_requestPath;
};
