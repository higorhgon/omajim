#include "secretstore.h"

#include <QDir>
#include <QSettings>
#include <QStandardPaths>
#include <QTimer>

static QString secretsFilePath() {
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation);
    QDir().mkpath(dir);
    return QDir(dir).filePath(QStringLiteral("secrets.ini"));
}

SecretStore::SecretStore(QObject *parent, const QString &secretTool)
    : QObject(parent) {
    Q_UNUSED(secretTool)
}

void SecretStore::lookup(const QString &account, LookupDone done) {
    QSettings settings(secretsFilePath(), QSettings::IniFormat);
    const QString password = settings.value(QStringLiteral("accounts/") + account).toString();
    QTimer::singleShot(0, this, [done, password] { done(password, {}); });
}

void SecretStore::lookupGajim(const QString &account, LookupDone done) {
    Q_UNUSED(account)
    QTimer::singleShot(0, this, [done] { done({}, {}); });
}

void SecretStore::store(const QString &account, const QString &password, Done done) {
    QSettings settings(secretsFilePath(), QSettings::IniFormat);
    settings.setValue(QStringLiteral("accounts/") + account, password);
    settings.sync();
    QTimer::singleShot(0, this, [done] { done({}); });
}

void SecretStore::clear(const QString &account, Done done) {
    QSettings settings(secretsFilePath(), QSettings::IniFormat);
    settings.remove(QStringLiteral("accounts/") + account);
    settings.sync();
    QTimer::singleShot(0, this, [done] { done({}); });
}
