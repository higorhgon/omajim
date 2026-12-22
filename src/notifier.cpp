#include "notifier.h"

#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDir>
#include <QFileInfo>
#include <QHash>
#include <QUrl>

static const char *Service = "org.freedesktop.Notifications";
static const char *Path = "/org/freedesktop/Notifications";

// The notification daemon finds "omajim" in the icon theme when a package
// installed it. Inside an AppImage nothing did, so the file itself goes.
static QString appIcon() {
    const QString appDir = qEnvironmentVariable("APPDIR");
    if (!appDir.isEmpty()) {
        const QString file = QDir(appDir).filePath("usr/share/icons/hicolor/scalable/apps/omajim.svg");
        if (QFileInfo::exists(file))
            return file;
    }
    return QStringLiteral("omajim");
}

Notifier::Notifier(QObject *parent) : QObject(parent) {
    QDBusConnection::sessionBus().connect(Service, Path, Service, "ActionInvoked", this,
                                          SLOT(onActionInvoked(uint, QString)));
}

void Notifier::notify(const QString &key, const QString &title, const QString &body,
                      const QString &iconPath) {
    emit notified();
    const bool hasAvatar = !iconPath.isEmpty() && QFileInfo::exists(iconPath);
    QVariantMap hints{{QStringLiteral("desktop-entry"), QStringLiteral("omajim")}};
    if (hasAvatar)
        hints.insert(QStringLiteral("image-path"), QUrl::fromLocalFile(iconPath).toString());
    // A new message from the same person replaces their last notification
    // instead of stacking up.
    QDBusMessage call = QDBusMessage::createMethodCall(Service, Path, Service, "Notify");
    call << QStringLiteral("Omajim") << m_ids.value(key, 0u)
         << (hasAvatar ? iconPath : appIcon()) << title << body
         << QStringList{"default", tr("Open")} << hints << -1;
    auto *watcher = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(call), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, key](QDBusPendingCallWatcher *watcher) {
        QDBusPendingReply<uint> reply = *watcher;
        watcher->deleteLater();
        if (reply.isError())
            return;
        m_ids.insert(key, reply.value());
        m_keys.insert(reply.value(), key);
    });
}

void Notifier::onActionInvoked(uint id, const QString &) {
    if (m_keys.contains(id))
        emit activated(m_keys.value(id));
}
