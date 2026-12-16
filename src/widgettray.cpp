#include "widgettray.h"

#include <QActionGroup>
#include <QCoreApplication>
#include <QGuiApplication>
#include <QSettings>
#include <QStyleHints>

#include "backend.h"
#include "contactmodel.h"

// Na ordem do menu de status da janela, como no tray.cpp.
static const QStringList Statuses{"online", "chat", "away", "xa", "dnd", "offline"};

// Os mesmos textos do menu do Linux, que já têm tradução.
static QString statusLabel(const QString &status) {
    if (status == "online") return QCoreApplication::translate("TrayMenu", "Available");
    if (status == "chat") return QCoreApplication::translate("TrayMenu", "Free to chat");
    if (status == "away") return QCoreApplication::translate("TrayMenu", "Away");
    if (status == "xa") return QCoreApplication::translate("TrayMenu", "Not available");
    if (status == "dnd") return QCoreApplication::translate("TrayMenu", "Busy");
    return QCoreApplication::translate("TrayMenu", "Offline");
}

WidgetTray::WidgetTray(Backend *backend, QObject *parent) : QObject(parent) {
    m_toggle = m_menu.addAction(QString());
    connect(m_toggle, &QAction::triggered, this, &WidgetTray::toggleWindowRequested);
    m_menu.addMenu(&m_statusMenu);
    m_statusGroup = new QActionGroup(this);
    for (const QString &value : Statuses) {
        QAction *action = m_statusMenu.addAction(QString());
        action->setCheckable(true);
        m_statusGroup->addAction(action);
        connect(action, &QAction::triggered, this, [this, value] { emit statusRequested(value, QString()); });
        m_statusActions << action;
    }
    m_menu.addSeparator();
    m_quit = m_menu.addAction(QString());
    connect(m_quit, &QAction::triggered, this, &WidgetTray::quitRequested);

    if (auto *hints = QGuiApplication::styleHints())
        connect(hints, &QStyleHints::colorSchemeChanged, this, &WidgetTray::detectLightTheme);
    detectLightTheme();

    m_blinkTimer.setInterval(600);
    connect(&m_blinkTimer, &QTimer::timeout, this, [this] {
        m_blinkUnread = !m_blinkUnread;
        updateIcon();
    });

    m_icon.setContextMenu(&m_menu);
    // Um clique (ou dois) no ícone mostra ou esconde a janela; o direito abre
    // o menu.
    connect(&m_icon, &QSystemTrayIcon::activated, this, [this](QSystemTrayIcon::ActivationReason reason) {
        if (reason == QSystemTrayIcon::Trigger || reason == QSystemTrayIcon::DoubleClick)
            emit toggleWindowRequested();
    });
    setBackend(backend);
    if (QSystemTrayIcon::isSystemTrayAvailable()) {
        m_icon.show();
        emit availableChanged();
    }
}

void WidgetTray::setSettingsFile(const QString &file) {
    m_settingsFile = file;
    const QString saved = QSettings(file, QSettings::IniFormat).value("tray/iconColor", "auto").toString();
    if (saved != m_iconColor && QStringList{"auto", "white", "dark"}.contains(saved)) {
        m_iconColor = saved;
        emit iconColorChanged();
        updateIcon();
    }
}

void WidgetTray::setIconColor(const QString &color) {
    if (color == m_iconColor || !QStringList{"auto", "white", "dark"}.contains(color))
        return;
    m_iconColor = color;
    if (!m_settingsFile.isEmpty())
        QSettings(m_settingsFile, QSettings::IniFormat).setValue("tray/iconColor", color);
    emit iconColorChanged();
    updateIcon();
}

void WidgetTray::detectLightTheme() {
#ifdef Q_OS_WIN
    // SystemUsesLightTheme controla a cor da barra de tarefas (onde fica a tray):
    // 1 = barra clara (ícone escuro), 0 = barra escura (ícone branco).
    QSettings personalize(
        QStringLiteral("HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize"),
        QSettings::NativeFormat);
    setLightTheme(personalize.value(QStringLiteral("SystemUsesLightTheme"), 0).toInt() != 0);
#else
    auto *hints = QGuiApplication::styleHints();
    setLightTheme(hints && hints->colorScheme() == Qt::ColorScheme::Light);
#endif
}

void WidgetTray::setLightTheme(bool light) {
    if (light == m_lightTheme)
        return;
    m_lightTheme = light;
    if (m_iconColor == "auto")
        updateIcon();
}

QString WidgetTray::statusState() const {
    if (!m_backend)
        return QStringLiteral("offline");
    const QString connection = m_backend->connectionState();
    if (connection == "online")
        return m_backend->status();
    if (connection == "connecting")
        return QStringLiteral("connecting");
    if (m_backend->signedIn() && m_backend->status() != "offline" && !m_backend->errorText().isEmpty())
        return QStringLiteral("error");
    return QStringLiteral("offline");
}

QString WidgetTray::state() const {
    if (m_backend && m_backend->contacts()->totalUnread() > 0 && m_blinkUnread)
        return QStringLiteral("message-new");
    return statusState();
}

QString WidgetTray::iconPath() const {
    const bool darkIcon = m_iconColor == "dark" || (m_iconColor == "auto" && m_lightTheme);
    if (darkIcon)
        return QStringLiteral(":/widgets/icons/omajim-light-status-%1.svg").arg(state());
    return QStringLiteral(":/widgets/icons/omajim-status-%1.svg").arg(state());
}

void WidgetTray::updateIcon() {
    if (!m_backend)
        return;
    const QString path = iconPath();
    if (path == m_lastIconPath)
        return;
    m_lastIconPath = path;
    m_icon.setIcon(QIcon(path));
}

void WidgetTray::setBackend(Backend *backend) {
    for (const auto &connection : std::as_const(m_watching))
        disconnect(connection);
    m_watching.clear();
    m_backend = backend;
    m_watching << connect(backend, &Backend::connectionStateChanged, this, &WidgetTray::refresh)
               << connect(backend, &Backend::errorTextChanged, this, &WidgetTray::refresh)
               << connect(backend->contacts(), &ContactModel::totalUnreadChanged, this, &WidgetTray::refresh)
               << connect(backend, &Backend::statusChanged, this, &WidgetTray::refresh)
               << connect(backend, &Backend::customStatusesChanged, this, &WidgetTray::refresh)
               << connect(backend, &Backend::signedInChanged, this, &WidgetTray::refresh);
    refresh();
}

// Ícone de status/notificação, textos (o idioma pode ter mudado), o status
// marcado e a dica do ícone.
void WidgetTray::refresh() {
#ifdef Q_OS_WIN
    // O usuário pode trocar só o tema da barra de tarefas sem mudar o tema de
    // aplicativos (que é o que dispara colorSchemeChanged).
    detectLightTheme();
#endif
    const bool hasUnread = m_backend && m_backend->contacts()->totalUnread() > 0;
    if (hasUnread) {
        if (!m_blinkTimer.isActive()) {
            m_blinkUnread = true;
            m_blinkTimer.start();
        }
    } else if (m_blinkTimer.isActive() || m_blinkUnread) {
        m_blinkTimer.stop();
        m_blinkUnread = false;
    }
    updateIcon();

    QString tip = QStringLiteral("Omajim");
    if (m_backend->signedIn())
        tip += QStringLiteral(" — ") + statusLabel(m_backend->status());
    const int unread = m_backend->contacts()->totalUnread();
    if (unread > 0)
        tip += QStringLiteral(" (%1)").arg(unread);
    m_icon.setToolTip(tip);

    m_toggle->setText(QCoreApplication::translate("TrayMenu", "Show or hide the window"));
    m_statusMenu.setTitle(QCoreApplication::translate("TrayMenu", "Status"));
    for (int i = 0; i < Statuses.size(); ++i) {
        QAction *action = m_statusActions.at(i);
        action->setText(statusLabel(Statuses.at(i)));
        action->setChecked(m_backend->status() == Statuses.at(i) && m_backend->statusMessage().isEmpty());
        // Escolher um status pede uma conta com que ficar online.
        action->setEnabled(m_backend->signedIn());
    }
    // Os personalizados, pela mensagem e com o status depois.
    // A ação clicada ainda está emitindo quando o status muda e isto roda.
    for (QAction *action : std::as_const(m_customActions)) {
        m_statusMenu.removeAction(action);
        m_statusGroup->removeAction(action);
        action->deleteLater();
    }
    m_customActions.clear();
    const QVariantList customs = m_backend->customStatuses();
    if (!customs.isEmpty())
        m_customActions << m_statusMenu.addSeparator();
    for (const QVariant &entry : customs) {
        const QVariantMap custom = entry.toMap();
        const QString kind = custom.value("status").toString(), message = custom.value("message").toString();
        QAction *action = m_statusMenu.addAction(QStringLiteral("%1 — %2").arg(message, statusLabel(kind)));
        action->setCheckable(true);
        m_statusGroup->addAction(action);
        action->setChecked(m_backend->status() == kind && m_backend->statusMessage() == message);
        action->setEnabled(m_backend->signedIn());
        connect(action, &QAction::triggered, this, [this, kind, message] { emit statusRequested(kind, message); });
        m_customActions << action;
    }
    m_quit->setText(QCoreApplication::translate("TrayMenu", "Quit"));
}
