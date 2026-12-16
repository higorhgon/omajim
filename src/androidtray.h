#pragma once

#include <QObject>

class Backend;

// Android has no desktop system tray; this stub satisfies QML and main.cpp.
class AndroidTray : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool available READ available NOTIFY availableChanged)
    Q_PROPERTY(QString iconColor READ iconColor WRITE setIconColor NOTIFY iconColorChanged)

public:
    explicit AndroidTray(Backend *backend, QObject *parent = nullptr) : QObject(parent) { Q_UNUSED(backend) }

    bool available() const { return false; }
    QString iconColor() const { return m_iconColor; }
    void setIconColor(const QString &color) {
        if (color == m_iconColor)
            return;
        m_iconColor = color;
        emit iconColorChanged();
    }
    void setSettingsFile(const QString &file) { Q_UNUSED(file) }
    void retranslate() {}
    void setBackend(Backend *backend) { Q_UNUSED(backend) }

signals:
    void availableChanged();
    void iconColorChanged();
    void toggleWindowRequested();
    void quitRequested();
    void statusRequested(const QString &status, const QString &message);

private:
    QString m_iconColor = QStringLiteral("auto");
};
