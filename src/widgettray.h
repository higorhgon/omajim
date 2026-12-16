#pragma once

#include <QActionGroup>
#include <QList>
#include <QMenu>
#include <QObject>
#include <QSystemTrayIcon>
#include <QTimer>

class Backend;

// A bandeja do Windows e a barra de menus do macOS usam o mesmo menu de status.
class WidgetTray : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool available READ available NOTIFY availableChanged)
    Q_PROPERTY(QString iconColor READ iconColor WRITE setIconColor NOTIFY iconColorChanged)

public:
    explicit WidgetTray(Backend *backend, QObject *parent = nullptr);

    bool available() const { return m_icon.isVisible(); }
    QSystemTrayIcon *icon() { return &m_icon; }
    QString iconColor() const { return m_iconColor; }
    void setIconColor(const QString &color);
    void setSettingsFile(const QString &file);

    QString state() const;
    QString iconPath() const;
    void retranslate() { refresh(); }
    void setBackend(Backend *backend);

signals:
    void availableChanged();
    void iconColorChanged();
    void toggleWindowRequested();
    void quitRequested();
    // Um status para todas as contas; o personalizado vem com a mensagem.
    void statusRequested(const QString &status, const QString &message);

private:
    void refresh();
    void updateIcon();
    QString statusState() const;
    void detectLightTheme();
    void setLightTheme(bool light);

    Backend *m_backend = nullptr;
    QList<QMetaObject::Connection> m_watching;
    QSystemTrayIcon m_icon;
    QMenu m_menu;
    QMenu m_statusMenu;
    QAction *m_toggle = nullptr;
    QAction *m_quit = nullptr;
    QList<QAction *> m_statusActions;
    // Os status personalizados salvos, depois de uma linha; refeitos a cada
    // refresh.
    QList<QAction *> m_customActions;
    QActionGroup *m_statusGroup = nullptr;
    bool m_lightTheme = false;
    QString m_iconColor = QStringLiteral("auto");
    QString m_settingsFile;
    QString m_lastIconPath;
    QTimer m_blinkTimer;
    bool m_blinkUnread = false;
};
