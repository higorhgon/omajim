#pragma once

#include <QFileSystemWatcher>
#include <QHash>
#include <QJsonValue>
#include <QLocale>
#include <QTimer>
#include <QTranslator>
#include <QVariantList>

// Follows the language picked in the preferences; on Automatic, the one
// picked under Omarchy's Setup > Language, or else the system's (LANG and
// friends: an Xubuntu in pt_BR.UTF-8 gets pt-BR). Catalogs are
// flat JSON objects from English source text to translation, one per Omarchy
// language code (i18n/da.json, i18n/pt-BR.json), so QML keeps plain
// qsTr("Save") and C++ keeps tr("Save"). A counted string,
// qsTr("%n clips", "", count), maps to an object of plural forms keyed by
// CLDR category ({"one": "%n klip", "other": "%n klip"}).
class Translator : public QTranslator {
    Q_OBJECT
    Q_PROPERTY(QString language READ language NOTIFY changed)
    // What the preferences picked: "auto", or a catalog's code. Kept in
    // omajim.conf.
    Q_PROPERTY(QString choice READ choice WRITE setChoice NOTIFY changed)
    // For the preferences: {value, label} for Automatic and each catalog,
    // labeled in its own language ("Português (Brasil)").
    Q_PROPERTY(QVariantList languages READ languages CONSTANT)

public:
    explicit Translator(const QString &languageFile = {}, const QString &catalogDirectory = ":/i18n",
                        QObject *parent = nullptr);

    QString language() const { return m_language; }
    QString choice() const { return m_choice; }
    void setChoice(const QString &choice);
    QVariantList languages() const;
    // Where the choice is kept; read at once.
    void setSettingsFile(const QString &file);
    // The system's languages, most wanted first; tests pass their own.
    void setSystemLanguages(const QStringList &languages);
    // The first of the system's languages there's a catalog for, or of its
    // region's siblings ("pt" or "pt-PT" picks pt-BR), else English.
    static QString pickLanguage(const QStringList &systemLanguages, const QStringList &catalogs);
    bool isEmpty() const override { return m_strings.isEmpty(); }
    QString translate(const char *context, const char *sourceText, const char *disambiguation = nullptr,
                      int n = -1) const override;

    static QString readLanguage(const QString &path);
    static QString pluralCategory(const QString &language, long long count);
    static QLocale formatLocale(const QString &language);

signals:
    void changed();

private:
    void reload();
    QStringList catalogs() const;

    QString m_choice = QStringLiteral("auto");
    QString m_settingsFile;
    QStringList m_systemLanguages;
    QString m_languageFile;
    QString m_catalogDirectory;
    QString m_language;
    QHash<QString, QJsonValue> m_strings;
    QFileSystemWatcher m_watcher;
    QTimer m_debounce;
};
