#include "portalfilepicker.h"

#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusInterface>
#include <QDBusMetaType>
#include <QDBusReply>
#include <QUrl>
#include <QUuid>

namespace {
struct PortalFilterRule {
    uint type;
    QString pattern;
};

struct PortalFilter {
    QString name;
    QList<PortalFilterRule> rules;
};

using PortalFilterList = QList<PortalFilter>;

QDBusArgument &operator<<(QDBusArgument &arg, const PortalFilterRule &rule) {
    arg.beginStructure();
    arg << rule.type << rule.pattern;
    arg.endStructure();
    return arg;
}

const QDBusArgument &operator>>(const QDBusArgument &arg, PortalFilterRule &rule) {
    arg.beginStructure();
    arg >> rule.type >> rule.pattern;
    arg.endStructure();
    return arg;
}

QDBusArgument &operator<<(QDBusArgument &arg, const PortalFilter &filter) {
    arg.beginStructure();
    arg << filter.name << filter.rules;
    arg.endStructure();
    return arg;
}

const QDBusArgument &operator>>(const QDBusArgument &arg, PortalFilter &filter) {
    arg.beginStructure();
    arg >> filter.name >> filter.rules;
    arg.endStructure();
    return arg;
}
} // namespace

Q_DECLARE_METATYPE(PortalFilterRule)
Q_DECLARE_METATYPE(PortalFilter)
Q_DECLARE_METATYPE(PortalFilterList)

PortalFilePicker::PortalFilePicker(QObject *parent) : FilePicker(parent) {
    qDBusRegisterMetaType<PortalFilterRule>();
    qDBusRegisterMetaType<PortalFilter>();
    qDBusRegisterMetaType<PortalFilterList>();
}

void PortalFilePicker::openFirmwareFile(const QString &title, const QString &currentFolder) {
    QDBusConnection bus = QDBusConnection::sessionBus();
    if (!bus.isConnected()) {
        emit failed(tr("Session D-Bus is unavailable for file picker"));
        return;
    }

    if (!m_requestPath.isEmpty()) {
        bus.disconnect("org.freedesktop.portal.Desktop", m_requestPath,
                       "org.freedesktop.portal.Request", "Response",
                       this, SLOT(onPortalResponse(uint,QVariantMap)));
        m_requestPath.clear();
    }

    const QString token = QString("pvstest_%1").arg(QUuid::createUuid().toString(QUuid::Id128));
    QString sender = bus.baseService();
    sender.remove(0, 1);
    sender.replace('.', '_');
    m_requestPath = QString("/org/freedesktop/portal/desktop/request/%1/%2").arg(sender, token);

    bus.connect("org.freedesktop.portal.Desktop", m_requestPath,
                "org.freedesktop.portal.Request", "Response",
                this, SLOT(onPortalResponse(uint,QVariantMap)));

    PortalFilter uf2Filter{tr("UF2 Firmware (*.uf2)"), {{0u, "*.uf2"}, {0u, "*.UF2"}}};
    PortalFilter allFilter{tr("All files"), {{0u, "*"}}};
    PortalFilterList filters{uf2Filter, allFilter};

    QVariantMap options;
    options.insert("handle_token", token);
    options.insert("modal", true);
    options.insert("filters", QVariant::fromValue(filters));
    if (!currentFolder.isEmpty()) {
        QByteArray folderBytes = currentFolder.toUtf8();
        folderBytes.append('\0');
        options.insert("current_folder", folderBytes);
    }

    QDBusInterface portal("org.freedesktop.portal.Desktop",
                          "/org/freedesktop/portal/desktop",
                          "org.freedesktop.portal.FileChooser",
                          bus);
    QDBusReply<QDBusObjectPath> reply = portal.call("OpenFile", QString(), title, options);
    if (!reply.isValid()) {
        bus.disconnect("org.freedesktop.portal.Desktop", m_requestPath,
                       "org.freedesktop.portal.Request", "Response",
                       this, SLOT(onPortalResponse(uint,QVariantMap)));
        m_requestPath.clear();
        emit failed(tr("File picker unavailable: %1").arg(reply.error().message()));
        return;
    }

    const QString actualPath = reply.value().path();
    if (!actualPath.isEmpty() && actualPath != m_requestPath) {
        bus.disconnect("org.freedesktop.portal.Desktop", m_requestPath,
                       "org.freedesktop.portal.Request", "Response",
                       this, SLOT(onPortalResponse(uint,QVariantMap)));
        m_requestPath = actualPath;
        bus.connect("org.freedesktop.portal.Desktop", m_requestPath,
                    "org.freedesktop.portal.Request", "Response",
                    this, SLOT(onPortalResponse(uint,QVariantMap)));
    }
}

void PortalFilePicker::onPortalResponse(uint response, const QVariantMap &results) {
    if (!m_requestPath.isEmpty()) {
        QDBusConnection::sessionBus().disconnect(
            "org.freedesktop.portal.Desktop", m_requestPath,
            "org.freedesktop.portal.Request", "Response",
            this, SLOT(onPortalResponse(uint,QVariantMap)));
        m_requestPath.clear();
    }

    if (response != 0)
        return; // User cancelled.

    const QStringList uris = results.value("uris").toStringList();
    if (uris.isEmpty())
        return;

    const QUrl url(uris.first());
    const QString path = url.isLocalFile() ? url.toLocalFile() : uris.first();
    if (!path.isEmpty())
        emit fileSelected(path);
}
