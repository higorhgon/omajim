// Notificações do sistema pelo ícone da bandeja no Windows e no macOS.
#include "notifier.h"

#include <QFileInfo>
#include <QIcon>
#include <QSystemTrayIcon>

Notifier::Notifier(QObject *parent) : QObject(parent) {}

void Notifier::setTrayIcon(QSystemTrayIcon *icon) {
    m_trayIcon = icon;
    connect(icon, &QSystemTrayIcon::messageClicked, this, [this] {
        if (!m_shownKey.isEmpty())
            emit activated(m_shownKey);
    });
}

void Notifier::notify(const QString &key, const QString &title, const QString &body,
                      const QString &iconPath) {
    emit notified();
    if (!m_trayIcon || !m_trayIcon->isVisible())
        return;
    // A bandeja só informa que houve um clique, sem identificar a mensagem.
    m_shownKey = key;
    const QIcon icon = (!iconPath.isEmpty() && QFileInfo::exists(iconPath))
        ? QIcon(iconPath) : m_trayIcon->icon();
    m_trayIcon->showMessage(title, body, icon, 10000);
}
