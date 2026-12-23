#include "portalfilepicker.h"

#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDBusObjectPath>
#include <QUrl>
#include <QUuid>

static const char *Service = "org.freedesktop.portal.Desktop";
static const char *Path = "/org/freedesktop/portal/desktop";

void PortalFilePicker::openFile(const QString &title) {
    m_saving = false;
    m_multiple = false;
    request("OpenFile", title, {{"multiple", false}});
}

void PortalFilePicker::openFiles(const QString &title) {
    m_saving = false;
    m_multiple = true;
    request("OpenFile", title, {{"multiple", true}});
}

void PortalFilePicker::saveFile(const QString &title, const QString &suggestedName) {
    m_saving = true;
    m_multiple = false;
    request("SaveFile", title, {{"current_name", suggestedName}});
}

void PortalFilePicker::request(const QString &method, const QString &title, QVariantMap options) {
    QDBusConnection bus = QDBusConnection::sessionBus();
    if (!bus.isConnected()) {
        emit failed(tr("There's no session D-Bus, so the file chooser can't open."));
        return;
    }

    // Subscribe to the request's Response before calling, at the path the
    // portal will use, so a fast answer can't arrive before we listen.
    const QString token = "omajim" + QUuid::createUuid().toString(QUuid::Id128);
    QString sender = bus.baseService().mid(1);
    sender.replace('.', '_');
    if (!m_requestPath.isEmpty())
        bus.disconnect(Service, m_requestPath, "org.freedesktop.portal.Request", "Response", this,
                       SLOT(onResponse(uint, QVariantMap)));
    m_requestPath = QStringLiteral("%1/request/%2/%3").arg(Path, sender, token);
    bus.connect(Service, m_requestPath, "org.freedesktop.portal.Request", "Response", this,
                SLOT(onResponse(uint, QVariantMap)));

    options.insert("handle_token", token);
    QDBusMessage call = QDBusMessage::createMethodCall(Service, Path, "org.freedesktop.portal.FileChooser", method);
    call << QString() << title << options;
    auto *watcher = new QDBusPendingCallWatcher(bus.asyncCall(call), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this](QDBusPendingCallWatcher *watcher) {
        QDBusPendingReply<QDBusObjectPath> reply = *watcher;
        watcher->deleteLater();
        if (reply.isError())
            emit failed(tr("The file chooser didn't open (xdg-desktop-portal): %1").arg(reply.error().message()));
    });
}

void PortalFilePicker::onResponse(uint response, const QVariantMap &results) {
    // 0 is a pick, 1 the user cancelling, anything else a portal error.
    if (response == 1) {
        if (m_saving)
            emit savePicked({});
        else if (m_multiple)
            emit pickedMultiple({});
        else
            emit picked({});
        return;
    }
    const QStringList uris = results.value("uris").toStringList();
    if (response != 0 || uris.isEmpty()) {
        emit failed(tr("The file chooser couldn't hand over the file."));
        return;
    }
    if (m_saving) {
        emit savePicked(QUrl(uris.first()).toLocalFile());
    } else if (m_multiple) {
        QStringList paths;
        paths.reserve(uris.size());
        for (const QString &uri : uris) {
            const QString local = QUrl(uri).toLocalFile();
            if (!local.isEmpty())
                paths << local;
        }
        emit pickedMultiple(paths);
    } else {
        emit picked(QUrl(uris.first()).toLocalFile());
    }
}
