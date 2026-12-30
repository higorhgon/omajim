#include <QDir>
#include <QFile>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

#include <QSettings>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QXmlStreamWriter>
#include <QXmppBitsOfBinaryContentId.h>
#include <QXmppBitsOfBinaryIq.h>
#include <QXmppClient.h>
#include <QXmppXmlElement.h>
#include <QXmppFallback.h>
#include <QXmppMessage.h>
#include <QXmppMessageReaction.h>
#include <QXmppMessageRetraction.h>
#include <QXmppMucData.h>
#include <QXmppMucManagerV2.h>
#include <QXmppPepBookmarkManager.h>
#include <QXmppPubSubManager.h>
#include <QXmppResultSet.h>
#include <QXmppDiscoveryManager.h>
#include <QXmppRosterIq.h>
#include <QXmppVersionManager.h>
#include <QXmppRosterManager.h>
#include <QXmppTask.h>

#include <QBuffer>
#include <QQmlComponent>
#include <QQmlContext>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickTextDocument>
#include <QQuickWindow>
#include <QDomDocument>
#include <QClipboard>
#include <QGuiApplication>
#include <QStyleHints>
#include <QMimeData>
#include <QTcpServer>
#include <QTcpSocket>
#include <QCryptographicHash>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QImage>
#include <QImageReader>
#include <QRandomGenerator>

#include "accounts.h"
#include "avatarstore.h"
#include "backend.h"
#include "contactmodel.h"
#include <QTimeZone>
#include "emojicatalog.h"
#include "loginlink.h"

#include <QRegularExpression>
#include "filepicker.h"
#include "files.h"
#include "firewall.h"
#include "gajimimport.h"
#include "history.h"
#include "linkhints.h"
#include "linkpreview.h"
#include "richtext.h"
#include "composer.h"
#include "smileys.h"
#include "messagemodel.h"
#include "rosterstore.h"
#include "searchquery.h"
#include "secretstore.h"
#include "textformat.h"
#include "theme.h"
#include "translator.h"
#include "updater.h"
#ifdef Q_OS_LINUX
#include "omarchyplugin.h"
#include "tray.h"
#endif

// Hands out whatever the test put in, without touching the real keyring.
class FakeSecretStore : public SecretStore {
public:
    QHash<QString, QString> passwords;

    void lookup(const QString &account, LookupDone done) override { done(passwords.value(account), {}); }
    void store(const QString &account, const QString &password, Done done) override {
        passwords.insert(account, password);
        done({});
    }
    void clear(const QString &account, Done done) override {
        passwords.remove(account);
        done({});
    }
    QHash<QString, QString> gajimPasswords;
    void lookupGajim(const QString &account, LookupDone done) override { done(gajimPasswords.value(account), {}); }
};

class FakeFilePicker : public FilePicker {
public:
    QString lastTitle;
    QString saveTo;
    void openFile(const QString &title) override { lastTitle = title; }
    void saveFile(const QString &title, const QString &) override {
        lastTitle = title;
        emit savePicked(saveTo);
    }
};

class OmajimTests : public QObject {
    Q_OBJECT

private slots:
    void themeFallsBack() {
        QTemporaryDir dir;
        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QString("#FFFFFF"));
        QCOMPARE(theme.accentForeground(), QString("black"));
    }

    void themeReadsAccent() {
        QTemporaryDir dir;
        QDir(dir.path()).mkpath("theme");
        write(dir.path() + "/theme/colors.toml", "accent = \"#112233\"\n");

        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QString("#112233"));
        QCOMPARE(theme.accentForeground(), QString("white"));
    }

    void themeBuildsThePaletteFromTheTheme() {
        QTemporaryDir dir;
        QDir(dir.path()).mkpath("theme");
        write(dir.path() + "/theme/colors.toml",
              "accent = \"#89b4fa\"\nbackground = \"#1e1e2e\"\nforeground = '#cdd6f4' # text\nred = \"#f38ba8\"\n");
        Theme theme(dir.path());
        const QVariantMap colors = theme.colors();
        QCOMPARE(colors.value("background").value<QColor>(), QColor("#1e1e2e"));
        QCOMPARE(colors.value("error").value<QColor>(), QColor("#f38ba8"));
        // Text on the accent stays readable: dark on this light blue.
        QCOMPARE(colors.value("accentText").value<QColor>(), QColor("#111111"));
        // Surfaces sit between the background and the text.
        const QColor panel = colors.value("panel").value<QColor>();
        QVERIFY(panel != QColor("#1e1e2e") && panel.lightness() < QColor("#cdd6f4").lightness());

        // Without Omarchy, a full palette still comes out.
        QTemporaryDir empty;
        Theme fallback(empty.path());
        QCOMPARE(fallback.colors().value("accent").value<QColor>(), QColor("#ffffff"));
        QVERIFY(fallback.colors().contains("selectionText"));
    }

    void themeFollowsOmarchyGlassyWindows() {
        // Laid out as Omarchy's state is: current/theme beside toggles/hypr.
        QTemporaryDir state;
        const QString current = state.filePath("current");
        const QString toggle = state.filePath("toggles/hypr/window-glassy.lua");
        QDir(state.path()).mkpath("current/theme");
        QDir(state.path()).mkpath("toggles/hypr");
        write(current + "/theme/colors.toml", "background = \"#1e1e2e\"\nforeground = \"#cdd6f4\"\n");

        Theme theme(current);
        QVERIFY(!theme.glassy());
        // With no toggle, windows are Transparent, Omarchy's default: a light fade.
        QVERIFY(theme.translucent());
        QVERIFY(qAbs(theme.colors().value("glassBackground").value<QColor>().alphaF() - Theme::transparentOpacity) < 0.01);

        // Opaque makes the glass surfaces the solid ones.
        const QString opaque = state.filePath("toggles/hypr/window-opaque.lua");
        write(opaque, "-- opaque\n");
        QTRY_VERIFY(!theme.translucent());
        QCOMPARE(theme.colors().value("glassPanel").value<QColor>(), theme.colors().value("panel").value<QColor>());
        QCOMPARE(theme.colors().value("glassBackground").value<QColor>().alphaF(), 1.0);
        QVERIFY(QFile::remove(opaque));
        QTRY_VERIFY(theme.translucent());

        // Turning Glassy on while the app runs fades the surfaces, not their color.
        write(toggle, "-- glassy\n");
        QTRY_VERIFY(theme.glassy());
        const QColor glass = theme.colors().value("glassBackground").value<QColor>();
        QCOMPARE(glass.rgb(), QColor("#1e1e2e").rgb());
        QVERIFY(qAbs(glass.alphaF() - Theme::glassOpacity) < 0.01);
        // Cards and controls stay solid.
        QCOMPARE(theme.colors().value("panel").value<QColor>().alphaF(), 1.0);

        QVERIFY(QFile::remove(toggle));
        QTRY_VERIFY(!theme.glassy());
        QVERIFY(theme.translucent());

        // Without an Omarchy theme there is nothing to be glassy with.
        QTemporaryDir bare;
        QDir(bare.path()).mkpath("current");
        QDir(bare.path()).mkpath("toggles/hypr");
        write(bare.filePath("toggles/hypr/window-glassy.lua"), "-- glassy\n");
        Theme fallback(bare.filePath("current"));
        QVERIFY(!fallback.glassy());
        QVERIFY(!fallback.translucent());
    }

    void themeUsesTheChosenSchemeWithoutOmarchy() {
        QTemporaryDir empty, config;
        const QString settings = config.filePath("omajim.conf");
        {
            Theme theme(empty.path(), nullptr, {}, settings);
            QVERIFY(!theme.followsOmarchy());
            theme.setScheme("catppuccin");
            QCOMPARE(theme.colors().value("background").value<QColor>(), QColor("#1e1e2e"));
            QCOMPARE(theme.accent(), QString("#89B4FA"));
            // Every one of Omarchy's themes comes along, by its name.
            theme.setScheme("tokyo-night");
            QCOMPARE(theme.scheme(), QString("tokyo-night"));
            QCOMPARE(theme.colors().value("background").value<QColor>(), QColor("#1a1b26"));
            const QVariantList schemes = Theme::schemes();
            QCOMPARE(schemes.first().toMap().value("value").toString(), QString("system"));
            QVERIFY(std::any_of(schemes.cbegin(), schemes.cend(), [](const QVariant &scheme) {
                return scheme.toMap().value("label").toString() == "Tokyo Night";
            }));
            QCOMPARE(schemes.size(), 3 + 24);
            theme.setScheme("light");
            QCOMPARE(theme.colors().value("background").value<QColor>(), QColor("#fafafa"));
            theme.setScheme("nonsense");
            QCOMPARE(theme.scheme(), QString("light"));
        }
        // The choice is kept, and an Omarchy theme wins over it.
        Theme reopened(empty.path(), nullptr, {}, settings);
        QCOMPARE(reopened.scheme(), QString("light"));
        QTemporaryDir omarchy;
        QDir(omarchy.path()).mkpath("theme");
        write(omarchy.path() + "/theme/colors.toml", "background = \"#101010\"\n");
        Theme followed(omarchy.path(), nullptr, {}, settings);
        QVERIFY(followed.followsOmarchy());
        QCOMPARE(followed.colors().value("background").value<QColor>(), QColor("#101010"));
    }

    void localPathsBecomeFileUrlsAndBack() {
        // The URL Qt makes, not "file://" glued on: on Windows that would be
        // file://C:/…, which nothing loads; and # or % in a name survive.
        const QString path = QDir::tempPath() + "/a picture #1 100%.png";
        const QString url = Backend::fileUrl(path);
        QCOMPARE(url, QUrl::fromLocalFile(path).toString());
        QCOMPARE(Backend::localPath(url), path);
        QVERIFY(Backend::fileUrl({}).isEmpty());
    }

    void updaterComparesVersionsAndReadsChecksums() {
        QVERIFY(Updater::isNewer("v1.1.0", "1.0.0"));
        QVERIFY(Updater::isNewer("1.0.10", "1.0.9"));
        QVERIFY(!Updater::isNewer("v1.0.0", "1.0.0"));
        QVERIFY(!Updater::isNewer("v0.9.0", "1.0.0"));
        QVERIFY(!Updater::isNewer("nightly", "1.0.0"));

        const QByteArray sums = QByteArray(64, 'a') + "  omajim-1.1.0-x86_64.AppImage\n"
                              + QByteArray(64, 'B') + " *omajim-1.1.0-windows-x64-setup.exe\n";
        QCOMPARE(Updater::listedHash(sums, "omajim-1.1.0-x86_64.AppImage"), QString(64, 'a'));
        QCOMPARE(Updater::listedHash(sums, "omajim-1.1.0-windows-x64-setup.exe"), QString(64, 'b'));
        QVERIFY(Updater::listedHash(sums, "other").isEmpty());
    }

    void updaterFindsANewReleaseAndReplacesTheAppImage() {
        QTemporaryDir dir;
        const QString image = dir.filePath("Omajim.AppImage");
        write(image, "old");
        const QByteArray fresh = "#!/bin/sh\nexit 0\n";
        write(dir.filePath("new.AppImage"), fresh);
        const QString hash = QCryptographicHash::hash(fresh, QCryptographicHash::Sha256).toHex();
        auto release = [&](const QString &version, const QString &listed) {
            write(dir.filePath("SHA256SUMS"), (listed + "  omajim-" + version + "-x86_64.AppImage\n").toUtf8());
            const QJsonObject object{
                {"tag_name", "v" + version},
                {"html_url", "https://example.invalid/release"},
                {"assets", QJsonArray{
                    QJsonObject{{"name", "omajim-" + version + "-x86_64.AppImage"},
                                {"browser_download_url", QUrl::fromLocalFile(dir.filePath("new.AppImage")).toString()}},
                    QJsonObject{{"name", "SHA256SUMS"},
                                {"browser_download_url", QUrl::fromLocalFile(dir.filePath("SHA256SUMS")).toString()}}}}};
            write(dir.filePath("latest.json"), QJsonDocument(object).toJson());
        };
        const QString api = QUrl::fromLocalFile(dir.filePath("latest.json")).toString();
        const QString settings = dir.filePath("omajim.conf");

        // The same version as running: nothing to offer.
        release("1.0.0", hash);
        {
            Updater same(Updater::Kind::AppImage, settings, api, "1.0.0");
            same.check();
            QTest::qWait(200);
            QVERIFY(!same.available());
        }

        release("1.1.0", QString(64, '0'));
        qputenv("APPIMAGE", image.toUtf8());
        Updater updater(Updater::Kind::AppImage, settings, api, "1.0.0");
        QVERIFY(updater.enabled());
        updater.check();
        QTRY_VERIFY(updater.available());
        QCOMPARE(updater.latestVersion(), QString("1.1.0"));

        // A file that doesn't match the sums is thrown away.
        updater.update();
        QTRY_COMPARE(updater.state(), QString("failed"));
        QVERIFY(!QFile::exists(image + ".new"));
        QCOMPARE(readAll(image), QByteArray("old"));

        // One that matches takes the AppImage's place, runnable.
        release("1.1.0", hash);
        QSignalSpy restart(&updater, &Updater::restartRequested);
        updater.update();
        QTRY_COMPARE(restart.count(), 1);
        QCOMPARE(readAll(image), fresh);
        QVERIFY(QFileInfo(image).isExecutable());
        qunsetenv("APPIMAGE");

        // Not now hides it until the next version, across restarts.
        updater.dismiss();
        Updater later(Updater::Kind::AppImage, settings, api, "1.0.0");
        later.check();
        QTest::qWait(200);
        QVERIFY(!later.available());

        // Turned off, it never asks.
        later.setEnabled(false);
        Updater off(Updater::Kind::AppImage, settings, api, "0.1.0");
        QVERIFY(!off.enabled());
        off.check();
        QTest::qWait(200);
        QVERIFY(!off.available());

        // Asked for in the preferences: it looks even turned off, says what
        // it found, and a dismissed version shows again.
        off.checkNow();
        QCOMPARE(off.checkState(), QString("checking"));
        QTRY_COMPARE(off.checkState(), QString("found"));
        QVERIFY(off.available());
        Updater current(Updater::Kind::AppImage, settings, api, "1.1.0");
        current.checkNow();
        QTRY_COMPARE(current.checkState(), QString("current"));
        QVERIFY(!current.available());
        Updater unreachable(Updater::Kind::AppImage, settings, QUrl::fromLocalFile(dir.filePath("missing.json")).toString(), "1.0.0");
        unreachable.checkNow();
        QTRY_COMPARE(unreachable.checkState(), QString("failed"));
        QVERIFY(!unreachable.checkError().isEmpty());
    }

    void themeFollowsHyprlandRounding() {
        QTemporaryDir dir;
        const QString response = dir.filePath("response.json"), command = dir.filePath("hyprctl");
        write(command, "#!/bin/sh\ncat '" + response.toUtf8() + "'\n");
        QVERIFY(QFile::setPermissions(command, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
        write(response, "{\"int\":0}");

        Theme theme(dir.path(), nullptr, command);
        QCOMPARE(theme.radius(), 0);
        write(response, "{\"int\":6}");
        QTRY_COMPARE(theme.radius(), 6);
    }

    void translatorFallsBackToEnglish() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("en"));
        QVERIFY(translator.translate("Main", "Save").isNull());
    }

    void translatorFollowsTheLanguageFile() {
        QTemporaryDir dir;
        write(dir.path() + "/language", "pt-BR\n");
        write(dir.path() + "/pt.json", R"({"Save": "Guardar", "Open": "Abrir"})");
        write(dir.path() + "/pt-BR.json", R"({"Save": "Salvar"})");

        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("pt-BR"));
        QCOMPARE(translator.translate("Main", "Save"), QString("Salvar"));
        QCOMPARE(translator.translate("Main", "Open"), QString("Abrir"));
        QVERIFY(translator.translate("Main", "Quit").isNull());
    }

    void translatorFollowsTheSystemOrThePreferences() {
        // Automatic, without Omarchy: the system's language (Xubuntu in
        // pt_BR.UTF-8), or a sibling of it, or English.
        const QStringList catalogs{"en", "pt-BR"};
        QCOMPARE(Translator::pickLanguage({"pt-BR", "pt"}, catalogs), QString("pt-BR"));
        QCOMPARE(Translator::pickLanguage({"pt_BR"}, catalogs), QString("pt-BR"));
        QCOMPARE(Translator::pickLanguage({"pt-PT"}, catalogs), QString("pt-BR"));
        QCOMPARE(Translator::pickLanguage({"de-DE", "en-US"}, catalogs), QString("en"));
        QCOMPARE(Translator::pickLanguage({"de-DE"}, catalogs), QString("en"));

        QTemporaryDir dir;
        write(dir.path() + "/en.json", "{}");
        write(dir.path() + "/pt-BR.json", R"({"Save": "Salvar"})");
        const QString settings = dir.filePath("omajim.conf");
        {
            Translator translator(dir.path() + "/no-omarchy", dir.path());
            translator.setSystemLanguages({"pt-BR"});
            translator.setSettingsFile(settings);
            QCOMPARE(translator.choice(), QString("auto"));
            QCOMPARE(translator.language(), QString("pt-BR"));
            QCOMPARE(translator.translate("Main", "Save"), QString("Salvar"));
            // Picked in the preferences: wins, and is kept.
            translator.setChoice("en");
            QCOMPARE(translator.language(), QString("en"));
            translator.setChoice("klingon");
            QCOMPARE(translator.choice(), QString("en"));
            const QVariantList languages = translator.languages();
            QCOMPARE(languages.first().toMap().value("value").toString(), QString("auto"));
            QCOMPARE(languages.last().toMap().value("label").toString(), QString("Português (Brasil)"));
        }
        Translator reopened(dir.path() + "/no-omarchy", dir.path());
        reopened.setSystemLanguages({"pt-BR"});
        reopened.setSettingsFile(settings);
        QCOMPARE(reopened.language(), QString("en"));
        // Omarchy's language file beats the system's on Automatic.
        reopened.setChoice("auto");
        write(dir.path() + "/no-omarchy", "en\n");
        Translator omarchy(dir.path() + "/no-omarchy", dir.path());
        omarchy.setSystemLanguages({"pt-BR"});
        QCOMPARE(omarchy.language(), QString("en"));
    }

    void bundledCatalogTranslatesTheApp() {
        QTemporaryDir dir;
        write(dir.path() + "/language", "pt-BR\n");
        Translator translator(dir.path() + "/language", QFINDTESTDATA("../src/i18n"));
        QCOMPARE(translator.translate("Main", "Sign in"), QString("Entrar"));
    }

    void fileNamesFromContactsStayInTheFolder() {
        QCOMPARE(Files::safeFileName("../../.bashrc"), QString("bashrc"));
        QCOMPARE(Files::safeFileName("C:\\Users\\x\\photo.jpg"), QString("photo.jpg"));
        QCOMPARE(Files::safeFileName("..."), QString("file"));
        QCOMPARE(Files::safeFileName("report.pdf"), QString("report.pdf"));
    }

    void receivedFilesNeverReplaceExistingOnes() {
        QTemporaryDir dir;
        QCOMPARE(Files::uniquePath(dir.path(), "a.txt"), dir.filePath("a.txt"));
        write(dir.filePath("a.txt"), "x");
        QCOMPARE(Files::uniquePath(dir.path(), "a.txt"), dir.filePath("a (2).txt"));
        write(dir.filePath("a (2).txt.part"), "x");
        QCOMPARE(Files::uniquePath(dir.path(), "a.txt"), dir.filePath("a (3).txt"));
        write(dir.filePath("README"), "x");
        QCOMPARE(Files::uniquePath(dir.path(), "README"), dir.filePath("README (2)"));
    }

    void historyKeepsConversationsApart() {
        QTemporaryDir dir;
        History history;
        QVERIFY(history.open(dir.filePath("a/history.sqlite")));

        for (int i = 0; i < 5; ++i) {
            HistoryEntry entry;
            entry.peer = "bob@example.org";
            entry.body = QString::number(i);
            entry.stamp = QDateTime::fromMSecsSinceEpoch(1000 + i, QTimeZone::UTC);
            entry.xmppId = "id" + QString::number(i);
            QVERIFY(history.add(entry) > 0);
        }
        HistoryEntry other;
        other.peer = "carol@example.org";
        other.body = "hi";
        history.add(other);

        const auto recent = history.recent("bob@example.org", 3);
        QCOMPARE(recent.size(), 3);
        QCOMPARE(recent.first().body, QString("2"));
        QCOMPARE(recent.last().body, QString("4"));
        QVERIFY(history.contains("bob@example.org", "id1"));
        QVERIFY(!history.contains("carol@example.org", "id1"));
        QVERIFY(!history.contains("bob@example.org", ""));
    }

    void historyRecognizesArchivedCopies() {
        QTemporaryDir dir;
        History history;
        QVERIFY(history.open(dir.filePath("history.sqlite")));
        HistoryEntry entry;
        entry.peer = "bob@example.org";
        entry.body = "hi";
        entry.archiveId = "arch-1";
        history.add(entry);
        // The same message back from the archive, under a different id.
        QVERIFY(history.contains("bob@example.org", "other-id", "arch-1"));
        QVERIFY(!history.contains("bob@example.org", "other-id", "arch-2"));
        QVERIFY(!history.contains("bob@example.org", "", ""));
        QCOMPARE(history.recent("bob@example.org", 1).first().archiveId, QString("arch-1"));
    }

    void historyUpgradesOlderDatabases() {
        QTemporaryDir dir;
        const QString path = dir.filePath("history.sqlite");
        {
            QSqlDatabase db = QSqlDatabase::addDatabase("QSQLITE", "old");
            db.setDatabaseName(path);
            QVERIFY(db.open());
            QSqlQuery query(db);
            QVERIFY(query.exec("CREATE TABLE messages (id INTEGER PRIMARY KEY, peer TEXT NOT NULL,"
                               " outgoing INTEGER NOT NULL, kind TEXT NOT NULL, body TEXT NOT NULL,"
                               " stamp INTEGER NOT NULL, file_path TEXT, file_size INTEGER, state TEXT,"
                               " xmpp_id TEXT)"));
            QVERIFY(query.exec("INSERT INTO messages (peer, outgoing, kind, body, stamp, xmpp_id)"
                               " VALUES ('bob@example.org', 0, 'text', 'old', 1, 'x1')"));
            db.close();
        }
        QSqlDatabase::removeDatabase("old");

        History history;
        QVERIFY2(history.open(path), qPrintable(history.errorString()));
        QCOMPARE(history.recent("bob@example.org", 5).first().body, QString("old"));
        HistoryEntry entry;
        entry.peer = "bob@example.org";
        entry.body = "new";
        entry.archiveId = "a";
        QVERIFY(history.add(entry) > 0);
    }

    void emptyBeforeAsksTheArchiveForItsNewestPage() {
        // syncArchive relies on QXmpp writing an empty <before/>, which RSM
        // reads as "the last page".
        QXmppResultSetQuery page;
        page.setMax(100);
        page.setBefore(QStringLiteral(""));
        QString xml;
        QXmlStreamWriter writer(&xml);
        page.toXml(&writer);
        QVERIFY2(xml.contains("<before/>") || xml.contains("<before></before>"), qPrintable(xml));
    }

    void avatarsAreStoredOnceAndRound() {
        QTemporaryDir dir;
        AvatarStore store(dir.filePath("avatars"));
        QImage image(300, 200, QImage::Format_RGB32);
        image.fill(Qt::red);
        QByteArray png;
        QBuffer buffer(&png);
        buffer.open(QIODevice::WriteOnly);
        image.save(&buffer, "PNG");

        const QString hash = store.save(png);
        QCOMPARE(hash, QString::fromLatin1(QCryptographicHash::hash(png, QCryptographicHash::Sha1).toHex()));
        QVERIFY(store.has(hash));
        QVERIFY(store.pathFor("bob@example.org").isEmpty());

        store.assign("bob@example.org", hash);
        const QImage saved(store.pathFor("bob@example.org"));
        QCOMPARE(saved.size(), QSize(128, 128));
        // Round: the corner is see-through, the middle is the picture.
        QCOMPARE(qAlpha(saved.pixel(0, 0)), 0);
        QCOMPARE(QColor(saved.pixel(64, 64)), QColor(Qt::red));

        // The index outlives the store, like the files do.
        AvatarStore again(dir.filePath("avatars"));
        QCOMPARE(again.hashFor("bob@example.org"), hash);
        again.clear("bob@example.org");
        QVERIFY(again.pathFor("bob@example.org").isEmpty());

        QVERIFY(store.save("not an image").isEmpty());
    }

    void ownPicturesAreSquaredAndSmall() {
        // A wide photo: its middle square, shrunk to 256, as JPEG.
        QImage photo(1200, 800, QImage::Format_RGB32);
        photo.fill(Qt::blue);
        QString type;
        const QByteArray jpeg = AvatarStore::photoFrom(photo, &type);
        QCOMPARE(type, QString("image/jpeg"));
        QImage read;
        QVERIFY(read.loadFromData(jpeg));
        QCOMPARE(read.size(), QSize(256, 256));

        // See-through and small: PNG, not made bigger.
        QImage icon(100, 140, QImage::Format_ARGB32);
        icon.fill(Qt::transparent);
        const QByteArray png = AvatarStore::photoFrom(icon, &type);
        QCOMPARE(type, QString("image/png"));
        QVERIFY(read.loadFromData(png));
        QCOMPARE(read.size(), QSize(100, 100));

        QVERIFY(AvatarStore::photoFrom(QImage(), &type).isEmpty());
    }

    void ownAvatarNeedsAConnection() {
        QTemporaryDir dir;
        FakeSecretStore secrets;
        Backend backend(dir.filePath("config"), dir.filePath("data"), nullptr, &secrets);
        backend.setStatus("offline");
        backend.signIn("alice@example.org", "secret", "127.0.0.1:1", false);
        QVERIFY(backend.ownAvatar().isEmpty());
        backend.setAvatar(dir.filePath("nothing.png"));
        QVERIFY(backend.errorText().contains("offline"));
        backend.dismissError();
        QVERIFY(backend.ownNickname().isEmpty());
        backend.setNickname("Alice");
        QVERIFY(backend.errorText().contains("offline"));
        QVERIFY(backend.ownNickname().isEmpty());
    }

    void avatarHashesAreReadEitherWay() {
        const QByteArray raw = QCryptographicHash::hash("x", QCryptographicHash::Sha1);
        const QString hex = QString::fromLatin1(raw.toHex());
        QCOMPARE(AvatarStore::normalizedHash(raw), hex);
        QCOMPARE(AvatarStore::normalizedHash(raw.toHex().toUpper()), hex);
        QVERIFY(AvatarStore::normalizedHash("short").isEmpty());
    }

    void deliveryReceiptsMarkOnlyOurMessages() {
        QTemporaryDir dir;
        History history;
        QVERIFY(history.open(dir.filePath("history.sqlite")));
        HistoryEntry sent;
        sent.peer = "bob@example.org";
        sent.outgoing = true;
        sent.body = "hi";
        sent.xmppId = "m1";
        history.add(sent);
        HistoryEntry received = sent;
        received.outgoing = false;
        received.xmppId = "m2";
        history.add(received);

        QVERIFY(history.markDelivered("bob@example.org", "m1"));
        QVERIFY(!history.markDelivered("bob@example.org", "m2"));
        QVERIFY(!history.markDelivered("carol@example.org", "m1"));
        QVERIFY(history.recent("bob@example.org", 2).first().delivered);

        MessageModel model;
        model.reset(history.recent("bob@example.org", 2));
        model.markDelivered("m2");
        QVERIFY(!model.data(model.index(1), MessageModel::DeliveredRole).toBool());
    }

    void readOnAnotherDeviceIsNotUnreadHere() {
        QTemporaryDir dir;
        FakeSecretStore secrets;
        Backend backend(dir.filePath("config"), dir.filePath("data"), nullptr, &secrets);
        backend.setStatus("offline");
        backend.signIn("alice@example.org", "secret", "127.0.0.1:1", false);
        const QString bob = "bob@example.org";
        auto inject = [&](const QString &id, const QString &stanzaId, const QString &body) {
            QXmppMessage message(bob + "/phone", "alice@example.org", body);
            message.setType(QXmppMessage::Chat);
            message.setId(id);
            message.setStanzaIds({QXmppStanzaId{stanzaId, "alice@example.org"}});
            emit backend.client()->messageReceived(message);
        };
        // The PEP news of our node (XEP-0490), as another device publishes.
        auto *pubsub = backend.client()->findExtension<QXmppPubSubManager>();
        QVERIFY(pubsub);
        auto displayed = [&](const QString &from, const QString &chat, const QString &stanzaId) {
            QDomDocument doc;
            QVERIFY(doc.setContent(QStringLiteral(
                "<message xmlns='jabber:client' from='%1' to='alice@example.org/omajim'>"
                "<event xmlns='http://jabber.org/protocol/pubsub#event'>"
                "<items node='urn:xmpp:mds:displayed:0'><item id='%2'>"
                "<displayed xmlns='urn:xmpp:mds:displayed:0'>"
                "<stanza-id xmlns='urn:xmpp:sid:0' id='%3' by='alice@example.org'/>"
                "</displayed></item></items></event></message>").arg(from, chat, stanzaId),
                QDomDocument::ParseOption::UseNamespaceProcessing));
            QVERIFY(pubsub->handleStanza(doc.documentElement()));
        };
        const auto unread = [&] { return backend.contacts()->contact(bob).unread; };

        inject("m1", "s1", "um");
        inject("m2", "s2", "dois");
        inject("m3", "s3", "tres");
        QCOMPARE(unread(), 3);

        // Read up to the second on the phone: one left here.
        displayed("alice@example.org", bob, "s2");
        QCOMPARE(unread(), 1);
        // Someone else's node says nothing of what we read.
        displayed("mallory@example.org", bob, "s3");
        QCOMPARE(unread(), 1);
        // Nor does an older place bring unread lines back.
        displayed("alice@example.org", bob, "s1");
        QCOMPARE(unread(), 1);
        displayed("alice@example.org", bob, "s3");
        QCOMPARE(unread(), 0);

        // Read elsewhere before it reached us: when it comes, it's read,
        // and only what comes after counts.
        inject("m4", "s4", "quatro");
        QCOMPARE(unread(), 1);
        displayed("alice@example.org", bob, "s5");
        QCOMPARE(unread(), 1);
        inject("m5", "s5", "cinco");
        QCOMPARE(unread(), 0);
        inject("m6", "s6", "seis");
        QCOMPARE(unread(), 1);

        // A line from before what was read, late from the archive, is read.
        QXmppMessage late(bob + "/phone", "alice@example.org", "antiga");
        late.setType(QXmppMessage::Chat);
        late.setId("m0");
        late.setStamp(QDateTime::currentDateTimeUtc().addSecs(-3600));
        late.setStanzaIds({QXmppStanzaId{"s0", "alice@example.org"}});
        emit backend.client()->messageReceived(late);
        QCOMPARE(unread(), 1);
    }

    void reactionsToOurMessagesAlert() {
        QTemporaryDir dir;
        FakeSecretStore secrets;
        Backend backend(dir.filePath("config"), dir.filePath("data"), nullptr, &secrets);
        backend.setStatus("offline");
        backend.signIn("alice@example.org", "secret", "127.0.0.1:1", false);
        QVERIFY(backend.notifyReactions());
        const QString bob = "bob@example.org";
        auto chat = [&](const QString &from, const QString &to, const QString &id, const QString &body) {
            QXmppMessage message(from, to, body);
            message.setType(QXmppMessage::Chat);
            message.setId(id);
            return message;
        };
        emit backend.client()->messageReceived(chat("alice@example.org/phone", bob, "a1", "nosso"));
        emit backend.client()->messageReceived(chat(bob + "/phone", "alice@example.org", "b1", "deles"));
        QSignalSpy alerts(&backend, &Backend::messageAlerted);
        auto react = [&](const QString &from, const QString &to, const QString &id, const QStringList &emojis) {
            QXmppMessage message = chat(from, to, "x" + QString::number(alerts.count()) + id, {});
            QXmppMessageReaction reaction;
            reaction.setMessageId(id);
            reaction.setEmojis(emojis);
            message.setReaction(reaction);
            emit backend.client()->messageReceived(message);
        };

        // Theirs to ours: an alert.
        react(bob + "/phone", "alice@example.org", "a1", {"👍"});
        QCOMPARE(alerts.count(), 1);
        // The same again, or one taken away: nothing new.
        react(bob + "/phone", "alice@example.org", "a1", {"👍"});
        react(bob + "/phone", "alice@example.org", "a1", {});
        QCOMPARE(alerts.count(), 1);
        // To their own line, or ours from another device: nothing.
        react(bob + "/phone", "alice@example.org", "b1", {"❤️"});
        react("alice@example.org/phone", bob, "b1", {"😂"});
        QCOMPARE(alerts.count(), 1);
        // A muted chat stays quiet; so does the one on screen.
        backend.toggleMute(bob);
        react(bob + "/phone", "alice@example.org", "a1", {"🎉"});
        QCOMPARE(alerts.count(), 1);
        backend.toggleMute(bob);
        backend.setNotifyReactions(false);
        react(bob + "/phone", "alice@example.org", "a1", {"🔥"});
        QCOMPARE(alerts.count(), 1);
        backend.setNotifyReactions(true);
        react(bob + "/phone", "alice@example.org", "a1", {"🙏"});
        QCOMPARE(alerts.count(), 2);
    }

    void typingShowsForTheOpenChat() {
        QTemporaryDir dir;
        FakeSecretStore secrets;
        Backend backend(dir.filePath("config"), dir.filePath("data"), nullptr, &secrets);
        backend.setStatus("offline");
        backend.signIn("alice@example.org", "secret", "127.0.0.1:1", false);
        backend.openChat("bob@example.org");
        QSignalSpy typing(&backend, &Backend::typingChanged);

        auto inject = [&](QXmppMessage::State state, const QString &body = {}) {
            QXmppMessage message("bob@example.org/phone", "alice@example.org", body);
            message.setType(QXmppMessage::Chat);
            message.setState(state);
            message.setId(QString::number(typing.count()) + body);
            emit backend.client()->messageReceived(message);
        };
        inject(QXmppMessage::Composing);
        QVERIFY(backend.currentChatTyping());
        // Typing notices are no messages.
        QCOMPARE(backend.messages()->rowCount(), 0);

        inject(QXmppMessage::Active, "done");
        QVERIFY(!backend.currentChatTyping());
        QCOMPARE(backend.messages()->rowCount(), 1);

        inject(QXmppMessage::Composing);
        backend.openChat("carol@example.org");
        QVERIFY(!backend.currentChatTyping());
        backend.openChat("bob@example.org");
        QVERIFY(backend.currentChatTyping());
    }

    void messagesAreDeletedHereOrForEveryone() {
        QTemporaryDir dir;
        FakeSecretStore secrets;
        Backend backend(dir.filePath("config"), dir.filePath("data"), nullptr, &secrets);
        backend.setStatus("offline");
        backend.signIn("alice@example.org", "secret", "127.0.0.1:1", false);
        const QString bob = "bob@example.org";
        backend.openChat(bob);
        auto *messages = backend.messages();
        auto chat = [&](const QString &from, const QString &to, const QString &id, const QString &body) {
            QXmppMessage message(from, to, body);
            message.setType(QXmppMessage::Chat);
            message.setId(id);
            return message;
        };
        auto retraction = [&](const QString &from, const QString &to, const QString &id) {
            // As we send them: no fallback body.
            QXmppMessage message = chat(from, to, "r-" + id, {});
            message.setRetraction(QXmppMessageRetraction(id));
            return message;
        };
        const auto revoked = [&](int row) {
            return messages->data(messages->index(row), MessageModel::UrlRole).toString()
                .startsWith(QStringLiteral("wa-card:{\"type\":\"revoked\""));
        };
        emit backend.client()->messageReceived(chat(bob + "/phone", "alice@example.org", "b1", "deles"));
        // Ours, from another device of ours (a carbon).
        emit backend.client()->messageReceived(chat("alice@example.org/phone", bob, "a1", "nosso"));
        emit backend.client()->messageReceived(chat(bob + "/phone", "alice@example.org", "b2", "outra"));
        QCOMPARE(messages->rowCount(), 3);
        const qint64 theirs = messages->data(messages->index(0), MessageModel::IdRole).toLongLong();
        const qint64 ours = messages->data(messages->index(1), MessageModel::IdRole).toLongLong();

        // Ours can go for everyone, theirs only from here.
        QVERIFY(backend.deleteOptions({ours}).value("everyone").toBool());
        QVERIFY(!backend.deleteOptions({theirs}).value("everyone").toBool());
        QVERIFY(!backend.deleteOptions({ours, theirs}).value("everyone").toBool());

        // They can't take back one of ours, nor does the fallback become a line.
        emit backend.client()->messageReceived(retraction(bob + "/phone", "alice@example.org", "a1"));
        QCOMPARE(messages->rowCount(), 3);
        QVERIFY(!revoked(1));
        // They take back theirs: shown as deleted.
        emit backend.client()->messageReceived(retraction(bob + "/phone", "alice@example.org", "b1"));
        QTRY_VERIFY(revoked(0));
        // And we, from another device, ours.
        emit backend.client()->messageReceived(retraction("alice@example.org/phone", bob, "a1"));
        QVERIFY(revoked(1));
        QVERIFY(!revoked(2));
        // Already deleted: nothing more to delete for everyone.
        QVERIFY(!backend.deleteOptions({ours}).value("everyone").toBool());

        // From this computer only: gone from the conversation and the history.
        const qint64 other = messages->data(messages->index(2), MessageModel::IdRole).toLongLong();
        backend.deleteMessages({other}, false);
        QCOMPARE(messages->rowCount(), 2);
        backend.openChat("carol@example.org");
        backend.openChat(bob);
        QCOMPARE(messages->rowCount(), 2);
        // The list's preview is the line now last, not the deleted one.
        QVERIFY(backend.contacts()->data(backend.contacts()->index(backend.contacts()->rowOf(bob)),
                                         ContactModel::LastMessageRole).toString() != QString("outra"));

        // In a room: one's own retraction, by the same nickname only; a
        // moderator's, as the room says.
        auto *bookmarks = backend.client()->findExtension<QXmppPepBookmarkManager>();
        emit bookmarks->bookmarksAdded({QXmppMucBookmark("team@rooms.example.org", "Team", false, {}, {})});
        backend.openChat("team@rooms.example.org");
        auto *muc = backend.client()->findExtension<QXmppMucManagerV2>();
        auto roomMessage = [](const QString &nick, const QString &id, const QString &stanzaId, const QString &body) {
            QXmppMessage message("team@rooms.example.org/" + nick, "alice@example.org", body);
            message.setType(QXmppMessage::GroupChat);
            message.setId(id);
            message.setStanzaIds({QXmppStanzaId{stanzaId, "team@rooms.example.org"}});
            return message;
        };
        emit muc->messageReceived("team@rooms.example.org", roomMessage("bob", "r1", "s1", "um"));
        emit muc->messageReceived("team@rooms.example.org", roomMessage("carol", "r2", "s2", "dois"));
        QCOMPARE(messages->rowCount(), 2);
        QXmppMessage spoof = roomMessage("carol", "x1", "s3", "fallback");
        spoof.setRetraction(QXmppMessageRetraction("s1"));
        emit muc->messageReceived("team@rooms.example.org", spoof);
        QCOMPARE(messages->rowCount(), 2);
        QVERIFY(!revoked(0));
        QXmppMessage own = roomMessage("bob", "x2", "s4", "fallback");
        own.setRetraction(QXmppMessageRetraction("s1"));
        emit muc->messageReceived("team@rooms.example.org", own);
        QVERIFY(revoked(0));
        QXmppMessageRetraction moderated("s2");
        QXmppMessageModeration moderation;
        moderation.setReason("spam");
        moderated.setModeration(moderation);
        emit muc->messageRetracted("team@rooms.example.org", moderated);
        QVERIFY(revoked(1));
        QVERIFY(messages->data(messages->index(1), MessageModel::UrlRole).toString().contains("\"reason\":\"spam\""));
    }

    void groupsShowWhoReadHowFar() {
        QTemporaryDir dir;
        FakeSecretStore secrets;
        Backend backend(dir.filePath("config"), dir.filePath("data"), nullptr, &secrets);
        backend.setStatus("offline");
        backend.signIn("alice@example.org", "secret", "127.0.0.1:1", false);
        auto *bookmarks = backend.client()->findExtension<QXmppPepBookmarkManager>();
        emit bookmarks->bookmarksAdded({QXmppMucBookmark("team@rooms.example.org", "Team", false, {}, {})});
        backend.openChat("team@rooms.example.org");
        auto *muc = backend.client()->findExtension<QXmppMucManagerV2>();
        auto *messages = backend.messages();
        auto line = [](const QString &nick, const QString &id, const QString &stanzaId, const QString &body) {
            QXmppMessage message("team@rooms.example.org/" + nick, "alice@example.org", body);
            message.setType(QXmppMessage::GroupChat);
            message.setId(id);
            message.setStanzaIds({QXmppStanzaId{stanzaId, "team@rooms.example.org"}});
            message.setStamp(QDateTime::currentDateTimeUtc().addSecs(-100 + stanzaId.mid(1).toInt()));
            return message;
        };
        auto marker = [](const QString &nick, const QString &id) {
            QXmppMessage message("team@rooms.example.org/" + nick, "alice@example.org");
            message.setType(QXmppMessage::GroupChat);
            message.setMarker(QXmppMessage::Displayed);
            message.setMarkerId(id);
            return message;
        };
        const auto readers = [&](int row) {
            QStringList names;
            for (const QVariant &reader : messages->data(messages->index(row), MessageModel::ReadersRole).toList())
                names << reader.toMap().value("name").toString();
            return names;
        };
        emit muc->messageReceived("team@rooms.example.org", line("bob", "r1", "s1", "um"));
        emit muc->messageReceived("team@rooms.example.org", line("carol", "r2", "s2", "dois"));
        QCOMPARE(messages->rowCount(), 2);

        // Dave read the first; markers are no lines of their own.
        emit muc->messageReceived("team@rooms.example.org", marker("dave", "s1"));
        QCOMPARE(messages->rowCount(), 2);
        QCOMPARE(readers(0), QStringList{"dave"});
        // Then the second: he moves there.
        emit muc->messageReceived("team@rooms.example.org", marker("dave", "s2"));
        QCOMPARE(readers(0), QStringList());
        QCOMPARE(readers(1), QStringList{"dave"});
        // A late marker for an older line doesn't take him back.
        emit muc->messageReceived("team@rooms.example.org", marker("dave", "s1"));
        QCOMPARE(readers(1), QStringList{"dave"});
        // Ours, back from the room, isn't shown.
        emit muc->messageReceived("team@rooms.example.org", marker("alice", "s2"));
        emit muc->messageReceived("team@rooms.example.org", marker("bob", "s2"));
        QCOMPARE(readers(1), (QStringList{"bob", "dave"}));

        // Kept: there again when the room is opened again.
        backend.openChat("carol@example.org");
        backend.openChat("team@rooms.example.org");
        QCOMPARE(readers(1), (QStringList{"bob", "dave"}));
    }

    void roomsListFirstAndKeepWhoWrote() {
        QTemporaryDir dir;
        FakeSecretStore secrets;
        Backend backend(dir.filePath("config"), dir.filePath("data"), nullptr, &secrets);
        backend.setStatus("offline");
        backend.signIn("alice@example.org", "secret", "127.0.0.1:1", false);
        backend.contacts()->upsert("adam@example.org", "Adam");

        // A bookmark from the server brings the room into the list, on top.
        auto *bookmarks = backend.client()->findExtension<QXmppPepBookmarkManager>();
        emit bookmarks->bookmarksAdded({QXmppMucBookmark("team@rooms.example.org", "Team", false, {}, {})});
        QCOMPARE(backend.contacts()->jidAt(0), QString("team@rooms.example.org"));
        QVERIFY(backend.contacts()->data(backend.contacts()->index(0), ContactModel::IsRoomRole).toBool());

        backend.openChat("team@rooms.example.org");
        QVERIFY(backend.currentChatIsRoom());
        auto *muc = backend.client()->findExtension<QXmppMucManagerV2>();
        auto roomMessage = [](const QString &nick, const QString &id, const QString &body) {
            QXmppMessage message("team@rooms.example.org/" + nick, "alice@example.org", body);
            message.setType(QXmppMessage::GroupChat);
            message.setId(id);
            return message;
        };
        emit muc->messageReceived("team@rooms.example.org", roomMessage("bob", "r1", "hello all"));
        // Our own message, echoed back by the room.
        emit muc->messageReceived("team@rooms.example.org", roomMessage("alice", "r2", "hi"));
        // The same line again (a rejoin's history) isn't stored twice.
        emit muc->roomHistoryReceived("team@rooms.example.org", {roomMessage("bob", "r1", "hello all")});

        auto *messages = backend.messages();
        QCOMPARE(messages->rowCount(), 2);
        QCOMPARE(messages->data(messages->index(0), MessageModel::SenderRole).toString(), QString("bob"));
        QVERIFY(!messages->data(messages->index(0), MessageModel::OutgoingRole).toBool());
        QVERIFY(messages->data(messages->index(1), MessageModel::OutgoingRole).toBool());

        // A private message from someone in the room goes with the room.
        QXmppMessage whisper("team@rooms.example.org/bob", "alice@example.org", "psst");
        whisper.setType(QXmppMessage::Chat);
        whisper.setId("p1");
        emit backend.client()->messageReceived(whisper);
        QCOMPARE(messages->rowCount(), 3);
        QVERIFY(messages->data(messages->index(2), MessageModel::SenderRole).toString().startsWith("bob"));
        QVERIFY(!backend.currentChatTyping());

        // No files to rooms, and no sending while not in the room.
        QVERIFY(!backend.sendMessage("anyone?"));
    }

    void xmppLinksOpenHereAndAskFirst() {
        QTemporaryDir dir;
        FakeSecretStore secrets;
        Backend backend(dir.filePath("config"), dir.filePath("data"), nullptr, &secrets);
        backend.setStatus("offline");
        backend.signIn("alice@example.org", "secret", "127.0.0.1:1", false);
        QSignalSpy join(&backend, &Backend::joinRoomRequested);
        QSignalSpy add(&backend, &Backend::addContactRequested);
        QSignalSpy compose(&backend, &Backend::composeRequested);

        // A room's link, with its password (Gajim 2.7, #12814): asked, not joined.
        QVERIFY(backend.openUri("xmpp:Team@rooms.example.org?join;password=s3cret"));
        QCOMPARE(join.count(), 1);
        QCOMPARE(join.first().at(0).toString(), QString("team@rooms.example.org"));
        QCOMPARE(join.first().at(1).toString(), QString("s3cret"));
        QVERIFY(backend.currentChat().isEmpty());

        QVERIFY(backend.openUri("xmpp:carol@example.org?roster;name=Carol"));
        QCOMPARE(add.count(), 1);
        QCOMPARE(add.first().at(0).toString(), QString("carol@example.org"));
        QCOMPARE(add.first().at(1).toString(), QString("Carol"));

        QVERIFY(backend.openUri("xmpp:bob@example.org?message;body=Oi%20Bob"));
        QCOMPARE(backend.currentChat(), QString("bob@example.org"));
        QCOMPARE(compose.count(), 1);
        QCOMPARE(compose.first().at(0).toString(), QString("Oi Bob"));

        // A link in a message opens here, not in another program.
        backend.openLink("xmpp:dave@example.org/phone");
        QCOMPARE(backend.currentChat(), QString("dave@example.org"));

        QVERIFY(!backend.openUri("xmpp:"));
        QVERIFY(!backend.errorText().isEmpty());
    }

    void lastSeenSaysWhenSomeoneWasAround() {
        const QDateTime now = QDateTime(QDate(2026, 11, 30), QTime(15, 0)).toUTC();
        const QString time = QLocale().toString(QTime(14, 30), QLocale::ShortFormat);
        auto at = [](int daysAgo, int hour, int minute) {
            return QDateTime(QDate(2026, 11, 30).addDays(-daysAgo), QTime(hour, minute)).toUTC();
        };
        QCOMPARE(Backend::lastSeenText(at(0, 14, 30), {}, false, now, "dd/MM/yyyy"), QString("last seen today at %1").arg(time));
        QCOMPARE(Backend::lastSeenText(at(1, 14, 30), {}, false, now, "dd/MM/yyyy"), QString("last seen yesterday at %1").arg(time));
        QCOMPARE(Backend::lastSeenText(at(5, 14, 30), {}, false, now, "dd/MM/yyyy"),
                 QString("last seen on 25/11/2026 at %1").arg(time));
        QCOMPARE(Backend::lastSeenText(now.addSecs(-20), {}, false, now, {}), QString("last seen just now"));
        QVERIFY(Backend::lastSeenText({}, {}, false, now, {}).isEmpty());
        // Online: only how long they've been away from the computer, and not
        // for a short pause.
        QCOMPARE(Backend::lastSeenText(at(3, 9, 0), at(0, 14, 30), true, now, {}), QString("idle since %1").arg(time));
        QVERIFY(Backend::lastSeenText({}, now.addSecs(-60), true, now, {}).isEmpty());
        QVERIFY(Backend::lastSeenText(at(0, 14, 30), {}, true, now, {}).isEmpty());
    }

    void nicknamesCompleteThoseWhoWroteLastFirst() {
        const QStringList people{"Ana", "Bruno", "anderson", "João", "Mariana"};
        // Starting with what's typed first, then matching inside; among them,
        // who wrote last first, then the room's order.
        QCOMPARE(Backend::rankNicknames("an", people, {"Mariana", "anderson"}),
                 (QStringList{"anderson", "Ana", "Mariana"}));
        QCOMPARE(Backend::rankNicknames("joa", people, {}), QStringList{"João"});
        QCOMPARE(Backend::rankNicknames("", people, {"Bruno"}).first(), QString("Bruno"));
        QVERIFY(Backend::rankNicknames("zz", people, {}).isEmpty());
    }

    void addressesCompleteAfterXmpp() {
        QTemporaryDir dir;
        FakeSecretStore secrets;
        Backend backend(dir.filePath("config"), dir.filePath("data"), nullptr, &secrets);
        backend.setStatus("offline");
        backend.signIn("alice@example.org", "secret", "127.0.0.1:1", false);
        backend.contacts()->upsert("bob@example.org", "Bob");
        auto *bookmarks = backend.client()->findExtension<QXmppPepBookmarkManager>();
        emit bookmarks->bookmarksAdded({QXmppMucBookmark("team@rooms.example.org", "Team", false, {}, {})});

        const QVariantList bob = backend.completions("xmpp:bo", false);
        QCOMPARE(bob.size(), 1);
        QCOMPARE(bob.first().toMap().value("insert").toString(), QString("xmpp:bob@example.org "));
        const QVariantList team = backend.completions("xmpp:tea", false);
        QCOMPARE(team.first().toMap().value("insert").toString(), QString("xmpp:team@rooms.example.org?join "));
        // Nicknames only in a room.
        backend.openChat("bob@example.org");
        QVERIFY(backend.completions("@b", false).isEmpty());
    }

    void roomsComeBackAfterAnErrorButNotAfterAKick() {
        QTemporaryDir dir;
        FakeSecretStore secrets;
        Backend backend(dir.filePath("config"), dir.filePath("data"), nullptr, &secrets);
        backend.setStatus("offline");
        backend.signIn("alice@example.org", "secret", "127.0.0.1:1", false);
        auto *bookmarks = backend.client()->findExtension<QXmppPepBookmarkManager>();
        emit bookmarks->bookmarksAdded({QXmppMucBookmark("team@rooms.example.org", "Team", true, {}, {})});
        auto *muc = backend.client()->findExtension<QXmppMucManagerV2>();

        // Dropped by an error (or a failed self-ping): back in quietly.
        emit muc->removedFromRoom("team@rooms.example.org", QXmpp::Muc::LeaveReason::Error, std::nullopt);
        emit muc->removedFromRoom("team@rooms.example.org", QXmpp::Muc::LeaveReason::ServiceShutdown, std::nullopt);
        QVERIFY(backend.errorText().isEmpty());

        emit muc->removedFromRoom("team@rooms.example.org", QXmpp::Muc::LeaveReason::Kicked, std::nullopt);
        QVERIFY(backend.errorText().contains("removed"));
    }

    void hugePicturesAreNotDrawn() {
        QTemporaryDir dir;
        const QString path = dir.filePath("small.png");
        QImage image(40, 20, QImage::Format_RGB32);
        image.fill(Qt::white);
        QVERIFY(image.save(path));
        QVERIFY(Files::drawableImage(path));
        QVERIFY(!Files::drawableImage(path, 30));
        QVERIFY(!Files::drawableImage(path, 100, 500));
        QVERIFY(!Files::drawableImage(dir.filePath("missing.png")));
    }

    void invitationsCanBeDeclined() {
        QTemporaryDir dir;
        FakeSecretStore secrets;
        Backend backend(dir.filePath("config"), dir.filePath("data"), nullptr, &secrets);
        backend.setStatus("offline");
        backend.signIn("alice@example.org", "secret", "127.0.0.1:1", false);
        auto *muc = backend.client()->findExtension<QXmppMucManagerV2>();

        QXmpp::Muc::DirectInvitation invitation;
        invitation.setJid("Team@rooms.example.org");
        invitation.setReason("standup");
        emit muc->directInvitationReceived(invitation, "bob@example.org/phone", {});
        // The same room twice is one invitation.
        emit muc->directInvitationReceived(invitation, "carol@example.org", {});
        QCOMPARE(backend.invitations().size(), 1);
        const QVariantMap first = backend.invitations().first().toMap();
        QCOMPARE(first.value("room").toString(), QString("team@rooms.example.org"));
        QCOMPARE(first.value("from").toString(), QString("bob@example.org"));

        backend.declineInvitation(0);
        QVERIFY(backend.invitations().isEmpty());
    }

    void historyKnowsTheNewestLine() {
        QTemporaryDir dir;
        History history;
        QVERIFY(history.open(dir.filePath("history.sqlite")));
        QVERIFY(!history.lastStamp("team@rooms.example.org").isValid());
        HistoryEntry entry;
        entry.peer = "team@rooms.example.org";
        entry.body = "hi";
        entry.sender = "bob";
        entry.stamp = QDateTime::fromMSecsSinceEpoch(5000, QTimeZone::UTC);
        history.add(entry);
        QCOMPARE(history.lastStamp("team@rooms.example.org"), entry.stamp);
        QCOMPARE(history.recent("team@rooms.example.org", 1).first().sender, QString("bob"));
    }

    void sharedLinksBecomeFiles() {
        QTemporaryDir dir;
        FakeSecretStore secrets;
        Backend backend(dir.filePath("config"), dir.filePath("data"), nullptr, &secrets);
        backend.setStatus("offline");
        backend.signIn("alice@example.org", "secret", "127.0.0.1:1", false);
        backend.openChat("bob@example.org");

        auto receive = [&](const QString &id, const QString &body, const QString &oob) {
            QXmppMessage message("bob@example.org/phone", "alice@example.org", body);
            message.setType(QXmppMessage::Chat);
            message.setId(id);
            message.setOutOfBandUrl(oob);
            emit backend.client()->messageReceived(message);
        };
        const QString link = "https://upload.example.org/abc/Relat%C3%B3rio%20final.pdf";
        receive("f1", link, link);
        // A link mentioned in a sentence stays text.
        receive("f2", "look: " + link, link);

        auto *messages = backend.messages();
        QCOMPARE(messages->rowCount(), 2);
        QCOMPARE(messages->data(messages->index(0), MessageModel::KindRole).toString(), QString("file"));
        QCOMPARE(messages->data(messages->index(0), MessageModel::BodyRole).toString(), QString("Relatório final.pdf"));
        QCOMPARE(messages->data(messages->index(0), MessageModel::StateRole).toString(), QString("remote"));
        QCOMPARE(messages->data(messages->index(1), MessageModel::KindRole).toString(), QString("text"));
    }

    void filesComeDownFromTheServer() {
        QTemporaryDir dir;
        // Downloads land in a folder of the test's own.
        QVERIFY(QDir(dir.path()).mkpath("downloads"));

        // A one-file HTTP server.
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        const QByteArray content(100000, 'x');
        connect(&server, &QTcpServer::newConnection, &server, [&] {
            QTcpSocket *socket = server.nextPendingConnection();
            connect(socket, &QTcpSocket::readyRead, socket, [socket, content] {
                socket->readAll();
                socket->write("HTTP/1.1 200 OK\r\nContent-Length: " + QByteArray::number(content.size()) +
                              "\r\nConnection: close\r\n\r\n" + content);
                socket->disconnectFromHost();
            });
        });

        FakeSecretStore secrets;
        Backend backend(dir.filePath("config"), dir.filePath("data"), nullptr, &secrets,
                        nullptr, nullptr, dir.filePath("downloads"));
        backend.setStatus("offline");
        backend.signIn("alice@example.org", "secret", "127.0.0.1:1", false);
        backend.openChat("bob@example.org");
        write(dir.filePath("downloads/notes.txt"), "already here");

        const QString link = QStringLiteral("http://127.0.0.1:%1/notes.txt").arg(server.serverPort());
        QXmppMessage message("bob@example.org/phone", "alice@example.org", link);
        message.setType(QXmppMessage::Chat);
        message.setId("d1");
        message.setOutOfBandUrl(link);
        emit backend.client()->messageReceived(message);

        auto *messages = backend.messages();
        const qint64 id = messages->data(messages->index(0), MessageModel::IdRole).toLongLong();
        backend.downloadFile(id);
        QTRY_COMPARE(messages->data(messages->index(0), MessageModel::StateRole).toString(), QString("done"));
        // The file that was there stays; the new one takes the next name.
        const QString saved = messages->data(messages->index(0), MessageModel::FilePathRole).toString();
        QCOMPARE(saved, dir.filePath("downloads/notes (2).txt"));
        QFile file(saved);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), content);
        QFile original(dir.filePath("downloads/notes.txt"));
        QVERIFY(original.open(QIODevice::ReadOnly));
        QCOMPARE(original.readAll(), QByteArray("already here"));
    }

    void interruptedDownloadsCanStartOver() {
        QTemporaryDir dir;
        History history;
        QVERIFY(history.open(dir.filePath("history.sqlite")));
        HistoryEntry entry;
        entry.peer = "bob@example.org";
        entry.kind = "file";
        entry.body = "a.pdf";
        entry.url = "https://upload.example.org/a.pdf";
        entry.state = "downloading";
        entry.filePath = "/tmp/a.pdf";
        history.add(entry);
        HistoryEntry upload = entry;
        upload.outgoing = true;
        upload.state = "uploading";
        history.add(upload);

        history.failInterruptedTransfers();
        const auto entries = history.recent("bob@example.org", 5);
        QCOMPARE(entries.at(0).state, QString("remote"));
        QVERIFY(entries.at(0).filePath.isEmpty());
        QCOMPARE(entries.at(0).url, entry.url);
        QCOMPARE(entries.at(1).state, QString("failed"));
    }

    void correctionsReplaceTheirLine() {
        QTemporaryDir dir;
        FakeSecretStore secrets;
        Backend backend(dir.filePath("config"), dir.filePath("data"), nullptr, &secrets);
        backend.setStatus("offline");
        backend.signIn("alice@example.org", "secret", "127.0.0.1:1", false);
        backend.openChat("bob@example.org");

        auto receive = [&](const QString &from, const QString &id, const QString &body, const QString &replaces = {}) {
            QXmppMessage message(from, "alice@example.org", body);
            message.setType(QXmppMessage::Chat);
            message.setId(id);
            message.setReplaceId(replaces);
            emit backend.client()->messageReceived(message);
        };
        receive("bob@example.org/phone", "m1", "see you at 10");
        receive("bob@example.org/phone", "m2", "see you at 11", "m1");
        // A second correction may point at the first one.
        receive("bob@example.org/phone", "m3", "see you at 11:30", "m2");

        auto *messages = backend.messages();
        QCOMPARE(messages->rowCount(), 1);
        QCOMPARE(messages->data(messages->index(0), MessageModel::BodyRole).toString(), QString("see you at 11:30"));
        QVERIFY(messages->data(messages->index(0), MessageModel::EditedRole).toBool());

        // Nobody can rewrite someone else's line: our carbon "correcting"
        // Bob's message stays a line of its own.
        QXmppMessage forged("alice@example.org/laptop", "bob@example.org", "hijacked");
        forged.setType(QXmppMessage::Chat);
        forged.setId("m4");
        forged.setReplaceId("m1");
        emit backend.client()->messageReceived(forged);
        QCOMPARE(messages->data(messages->index(0), MessageModel::BodyRole).toString(), QString("see you at 11:30"));
        QCOMPARE(messages->rowCount(), 2);

        // That carbon is our last line now, so Up offers it for correcting.
        QCOMPARE(backend.startEditingLast(), QString("hijacked"));
        QVERIFY(backend.editing());
        backend.cancelEditing();
        QVERIFY(!backend.editing());

        // Bob's line last again: nothing of ours to correct.
        receive("bob@example.org/phone", "m5", "ok");
        QVERIFY(backend.startEditingLast().isEmpty());
    }

    void anyRecentLineOfOursCanBeEdited() {
        QTemporaryDir dir;
        FakeSecretStore secrets;
        Backend backend(dir.filePath("config"), dir.filePath("data"), nullptr, &secrets);
        backend.setStatus("offline");
        backend.signIn("alice@example.org", "secret", "127.0.0.1:1", false);
        backend.openChat("bob@example.org");
        auto send = [&](const QString &from, const QString &to, const QString &id, const QString &body,
                        const QDateTime &stamp = {}) {
            QXmppMessage message(from, to, body);
            message.setType(QXmppMessage::Chat);
            message.setId(id);
            if (stamp.isValid())
                message.setStamp(stamp);
            emit backend.client()->messageReceived(message);
        };
        // Ours from another device two hours ago, ours just now, then Bob's.
        send("alice@example.org/laptop", "bob@example.org", "old", "too late", QDateTime::currentDateTimeUtc().addSecs(-7200));
        send("alice@example.org/laptop", "bob@example.org", "mine", "typo hree");
        send("bob@example.org/phone", "alice@example.org", "his", "ok");
        auto *messages = backend.messages();
        QCOMPARE(messages->rowCount(), 3);
        auto id = [&](int row) { return messages->data(messages->index(row), MessageModel::IdRole).toLongLong(); };

        // Not the last line, yet ours and recent: it can be edited.
        QVERIFY(backend.canEdit(id(1)));
        QVERIFY(!backend.canEdit(id(0)));
        QVERIFY(!backend.canEdit(id(2)));
        QVERIFY(backend.startEditing(id(2)).isEmpty());
        QVERIFY(!backend.editing());

        QCOMPARE(backend.startEditing(id(1)), QString("typo hree"));
        QVERIFY(backend.editing());
        QCOMPARE(backend.editingText(), QString("typo hree"));
        // Another conversation drops it.
        backend.openChat("carol@example.org");
        QVERIFY(!backend.editing());
    }

    void destinationsFollowTheSidebarOrder() {
        ContactModel model;
        model.upsert("zoe@example.org", "Zoe");
        model.upsert("adam@example.org", "Adam");
        model.upsert("bea@example.org", "Bea");
        const QDateTime now = QDateTime::currentDateTimeUtc();
        model.setActivity("adam@example.org", now.addSecs(-60), "older", false);
        model.setActivity("zoe@example.org", now, "newer", true);
        auto jids = [](const QVariantList &list) {
            QStringList out;
            for (const QVariant &item : list)
                out << item.toMap().value("jid").toString();
            return out;
        };
        // Nothing typed: the open conversations, newest first.
        QCOMPARE(jids(model.destinations("")), (QStringList{"zoe@example.org", "adam@example.org"}));
        // Typed: anyone, the sidebar's own search untouched.
        QCOMPARE(jids(model.destinations("bea")), QStringList{"bea@example.org"});
        QCOMPARE(model.filter(), QString());
        QCOMPARE(model.rowCount(), 2);
        QCOMPARE(model.destinations("adam").first().toMap().value("name").toString(), QString("Adam"));
    }

    void rosterIsKeptBetweenRuns() {
        QTemporaryDir dir;
        History history;
        QVERIFY(history.open(dir.filePath("history.sqlite")));
        RosterStore store(&history);

        QXmppRosterIq::Item bob;
        bob.setBareJid("Bob@example.org");
        bob.setName("Bob");
        bob.setGroups({"Team", "Friends"});
        bob.setSubscriptionType(QXmppRosterIq::Item::Both);
        QXmppRosterIq::Item carol;
        carol.setBareJid("carol@example.org");
        carol.setSubscriptionType(QXmppRosterIq::Item::To);
        store.replaceAll("v1", {bob, carol});
        store.removeItem("v2", "carol@example.org");
        bob.setName("Bobby");
        store.upsertItem("v3", bob);

        QXmppRosterStorage::RosterCache cache;
        store.load().then(&m_taskContext, [&](QXmppRosterStorage::RosterCache &&loaded) { cache = loaded; });
        QCOMPARE(cache.version, QString("v3"));
        QCOMPARE(cache.items.size(), size_t(1));
        QCOMPARE(cache.items.front().bareJid(), QString("bob@example.org"));
        QCOMPARE(cache.items.front().name(), QString("Bobby"));
        QCOMPARE(cache.items.front().subscriptionType(), QXmppRosterIq::Item::Both);
        QCOMPARE(cache.items.front().groups(), QSet<QString>({"Team", "Friends"}));

        store.clear();
        QVERIFY(history.rosterVersion().isEmpty());
        QVERIFY(history.roster().isEmpty());
    }

    void cachedContactsShowBeforeConnecting() {
        QTemporaryDir dir;
        FakeSecretStore secrets;
        secrets.passwords.insert("alice@example.org", "secret");
        {
            History history;
            QVERIFY(history.open(dir.filePath("data/accounts/alice@example.org/history.sqlite")));
            history.replaceRoster("v1", {RosterRow{"bob@example.org", "Bob", {}, "both", false}});
        }
        QDir().mkpath(dir.filePath("config"));
        write(dir.filePath("config/omajim.conf"), "[account]\njid=alice@example.org\nhost=127.0.0.1:1\nstatus=offline\n");

        Backend backend(dir.filePath("config"), dir.filePath("data"), nullptr, &secrets);
        backend.start();
        QVERIFY(backend.signedIn());
        QCOMPARE(backend.connectionState(), QString("offline"));
        // No conversation with Bob yet, so he shows in a search.
        backend.contacts()->setFilter("bob");
        QCOMPARE(backend.contacts()->rowCount(), 1);
        QCOMPARE(backend.contacts()->data(backend.contacts()->index(0), ContactModel::NameRole).toString(), QString("Bob"));
    }

    void messagesGetSafeClickableLinks() {
        const QString html = TextFormat::toHtml("see https://example.org/a?b=1&c=2, or www.omarchy.org.\n<b>hi</b>", "#123456");
        QVERIFY(html.contains("<a href=\"https://example.org/a?b=1&amp;c=2\" style=\"color:#123456\">"));
        // The comma and the full stop end the sentence, not the link.
        QVERIFY(html.contains(">https://example.org/a?b=1&amp;c=2</a>, or"));
        QVERIFY(html.contains("<a href=\"https://www.omarchy.org\""));
        QVERIFY(html.contains("&lt;b&gt;hi&lt;/b&gt;"));
        QVERIFY(html.contains("<br>"));
        QVERIFY(!TextFormat::toHtml("javascript:alert(1)", "#000").contains("<a"));

        QVERIFY(TextFormat::isOpenableLink("https://example.org"));
        QVERIFY(TextFormat::isOpenableLink("xmpp:bob@example.org"));
        QVERIFY(!TextFormat::isOpenableLink("file:///etc/passwd"));
        QVERIFY(!TextFormat::isOpenableLink("javascript:alert(1)"));
    }

    void loginLinksOpenOnlyWithTheirCode() {
        const QString code = LoginLink::newCode();
        QVERIFY(QRegularExpression("^[2-9A-HJKMNP-TV-Z]{4}-[2-9A-HJKMNP-TV-Z]{4}$").match(code).hasMatch());
        QVERIFY(LoginLink::newCode() != code);

        const LoginLink::Account account{"ana@example.org", "s3nh@ çã&x=1#", "xmpp.example.org:5222"};
        const QString link = LoginLink::seal(account, code);
        QVERIFY(link.startsWith("omajim://login?d="));
        QVERIFY(LoginLink::isLink(link));
        // Nothing of the account in the open, and a new salt every time.
        QVERIFY(!link.contains("ana") && !link.contains("example") && !link.contains("s3nh"));
        QVERIFY(LoginLink::seal(account, code) != link);

        // The code as typed on a phone: lower case, no dash, spaces.
        const auto opened = LoginLink::open(link, " " + code.toLower().remove('-') + " ");
        QVERIFY(opened);
        QCOMPARE(opened->jid, account.jid);
        QCOMPARE(opened->password, account.password);
        QCOMPARE(opened->host, account.host);

        QString error;
        QVERIFY(!LoginLink::open(link, "2222-2222", &error));
        QVERIFY(error.startsWith("Wrong code"));
        // A changed byte anywhere fails the check, not just garbles the text.
        QString tampered = link;
        const qsizetype at = tampered.size() - 30;
        tampered[at] = tampered[at] == 'A' ? 'B' : 'A';
        QVERIFY(!LoginLink::open(tampered, code));

        // The old links, password in the open, are refused.
        QVERIFY(!LoginLink::open("omajim://login?jid=a@b&password=x", code, &error));
        QVERIFY(error.contains("older Omajim"));
        QVERIFY(!LoginLink::isLink("https://github.com/higorhgon/omajim/releases/latest/download/x.apk#jid=a@b&password=x"));

        // An account too long for a QR code gives no link.
        QVERIFY(LoginLink::seal({"ana@example.org", QString(200, 'x'), {}}, code).isEmpty());
    }

    void messagesFindTheLinkUnderThePointer() {
        QQmlEngine engine;
        QQmlComponent component(&engine);
        component.setData("import QtQuick\nTextEdit { textFormat: TextEdit.RichText }", QUrl());
        std::unique_ptr<QObject> edit(component.create());
        QVERIFY2(edit, qPrintable(component.errorString()));
        edit->setProperty("width", 400);
        edit->setProperty("height", 60);
        edit->setProperty("text", TextFormat::toHtml("see https://example.org/a?b=1&c=2 now", "#123456"));
        // The link under a point of the message is what the line's menu
        // copies, decoded as it was written; away from the text there is
        // none, which keeps the menu's offer off the rest of the bubble.
        auto linkAt = [&edit](qreal x, qreal y) {
            QString link;
            QMetaObject::invokeMethod(edit.get(), "linkAt", Q_RETURN_ARG(QString, link),
                                      Q_ARG(qreal, x), Q_ARG(qreal, y));
            return link;
        };
        QString found;
        for (qreal y = 0; y <= 60 && found.isEmpty(); y += 2)
            for (qreal x = 0; x <= 400 && found.isEmpty(); x += 2)
                found = linkAt(x, y);
        QCOMPARE(found, QString("https://example.org/a?b=1&c=2"));
        QVERIFY(linkAt(10, 50).isEmpty());
    }

    void messagesShowTheirStyling() {
        auto html = [](const QString &text) { return TextFormat::toHtml(text, "#1", "#2"); };
        QCOMPARE(html("*bold* _italic_ ~gone~ `a*b*c`"), QString("<b>bold</b> <i>italic</i> <s>gone</s> <code>a*b*c</code>"));
        QCOMPARE(html("*bold _and italic_*"), QString("<b>bold <i>and italic</i></b>"));
        // Not styling: inside words, links, and loose directives.
        QCOMPARE(html("file_name_here and 2*3*4"), QString("file_name_here and 2*3*4"));
        QVERIFY(html("https://example.org/a_b_c").contains(">https://example.org/a_b_c</a>"));
        QCOMPARE(html("* not bold *"), QString("* not bold *"));
        // Blocks: code as it is, quotes in the quote color.
        QCOMPARE(html("```\n*x* <y>\n```\nafter"), QString("<pre>*x* &lt;y&gt;</pre>after"));
        QCOMPARE(html("> said\nreply"), QString("<span style=\"color:#2\">│ said</span><br>reply"));
        // Still escaped inside styling.
        QCOMPARE(html("*<b>*"), QString("<b>&lt;b&gt;</b>"));
    }

    void accountsRunTogetherEachWithItsOwnHistory() {
        QTemporaryDir dir;
        FakeSecretStore secrets;
        // One account from before several: it becomes the list, with its server.
        {
            QSettings old(dir.filePath("config/omajim.conf"), QSettings::IniFormat);
            old.setValue("account/jid", "alice@example.org");
            old.setValue("account/host", "127.0.0.1:1");
            old.setValue("account/status", "offline");
        }
        secrets.passwords.insert("alice@example.org", "secret");
        secrets.passwords.insert("carol@example.org", "other");
        {
            Accounts accounts(dir.filePath("config"), dir.filePath("data"), nullptr, &secrets);
            accounts.start();
            QCOMPARE(accounts.list().size(), 1);
            QCOMPARE(accounts.current()->jid(), QString("alice@example.org"));
            QCOMPARE(accounts.current()->host(), QString("127.0.0.1:1"));
            QVERIFY(accounts.current()->signedIn());
            // Alone, it can't be turned off.
            accounts.setEnabled("alice@example.org", false);
            QVERIFY(accounts.current()->enabled());
        }
        {
            QSettings settings(dir.filePath("config/omajim.conf"), QSettings::IniFormat);
            settings.setValue("accounts/list", QStringList{"alice@example.org", "carol@example.org"});
            settings.setValue("hosts/carol@example.org", "127.0.0.1:2");
        }

        // Both signed in at once, each with its own conversations.
        Accounts accounts(dir.filePath("config"), dir.filePath("data"), nullptr, &secrets);
        accounts.start();
        QCOMPARE(accounts.backends().size(), 2);
        Backend *alice = accounts.backends().at(0);
        Backend *carol = accounts.backends().at(1);
        QVERIFY(alice->signedIn() && carol->signedIn());
        QCOMPARE(accounts.current(), alice);
        QXmppMessage message("bob@example.org/phone", "alice@example.org", "for alice");
        message.setType(QXmppMessage::Chat);
        message.setId("a1");
        emit alice->client()->messageReceived(message);
        QVERIFY(alice->contacts()->contains("bob@example.org"));
        QVERIFY(!carol->contacts()->contains("bob@example.org"));
        QCOMPARE(accounts.totalUnread(), 1);
        QCOMPARE(accounts.list().at(0).toMap().value("unread").toInt(), 1);

        // Moving between them, by name or by place (Ctrl+2).
        QSignalSpy current(&accounts, &Accounts::currentChanged);
        accounts.selectIndex(1);
        QCOMPARE(accounts.current(), carol);
        accounts.select("alice@example.org");
        QCOMPARE(accounts.current(), alice);
        QCOMPARE(current.count(), 2);

        // A notification brings up its own account and conversation.
        accounts.select("alice@example.org");
        emit carol->raiseRequested();
        QCOMPARE(accounts.current(), carol);
        accounts.select("alice@example.org");

        // One off: kept, offline, remembered; the last one on stays on.
        accounts.setEnabled("carol@example.org", false);
        QVERIFY(!carol->enabled());
        accounts.setEnabled("alice@example.org", false);
        QVERIFY(alice->enabled());
        accounts.setEnabled("carol@example.org", true);

        // A password not kept: asked for again once it's turned back on.
        accounts.configure("carol@example.org", "127.0.0.1:3", false);
        QCOMPARE(carol->host(), QString("127.0.0.1:3"));
        QVERIFY(!secrets.passwords.contains("carol@example.org"));
        accounts.setEnabled("carol@example.org", false);
        QVERIFY(carol->signedIn());
        accounts.setEnabled("carol@example.org", true);
        QVERIFY(!carol->signedIn());
        QCOMPARE(accounts.current(), carol);
        carol->signIn("carol@example.org", "other", "127.0.0.1:3", true);
        QVERIFY(carol->signedIn() && carol->savePassword());
        QCOMPARE(secrets.passwords.value("carol@example.org"), QString("other"));
        accounts.select("alice@example.org");

        // Our status goes to every account.
        accounts.setStatus("dnd");
        QCOMPARE(alice->status(), QString("dnd"));
        QCOMPARE(carol->status(), QString("dnd"));
        accounts.setStatus("offline");

        // Adding one: a sign-in of its own, and back if called off.
        accounts.addAccount();
        QVERIFY(accounts.adding());
        QVERIFY(accounts.current()->jid().isEmpty());
        QVERIFY(!accounts.current()->signedIn());
        accounts.cancelAdding();
        QVERIFY(!accounts.adding());
        QCOMPARE(accounts.current(), alice);

        // Signing out: off the list and the keyring, the other one shows.
        accounts.signOut("alice@example.org");
        QCOMPARE(accounts.backends().size(), 1);
        QCOMPARE(accounts.current(), carol);
        QVERIFY(!secrets.passwords.contains("alice@example.org"));
        QSettings settings(dir.filePath("config/omajim.conf"), QSettings::IniFormat);
        QCOMPARE(settings.value("accounts/list").toStringList(), QStringList{"carol@example.org"});
        // The last one too: signing in again.
        accounts.signOut("carol@example.org");
        QVERIFY(accounts.current());
        QVERIFY(!accounts.current()->signedIn());
        QVERIFY(accounts.list().isEmpty());
    }

    void preferencesAreKept() {
        QTemporaryDir dir;
        FakeSecretStore secrets;
        {
            Backend backend(dir.filePath("config"), dir.filePath("data"), nullptr, &secrets);
            QCOMPARE(backend.awayMinutes(), 5);
            QCOMPARE(backend.xaMinutes(), 15);
            QVERIFY(backend.notifications());
            QVERIFY(!backend.soundOnMessage());
            QVERIFY(!backend.openOnMessage());
            QVERIFY(backend.textSmileys());
            QSignalSpy idle(&backend, &Backend::idleTimesChanged);
            backend.setAwayMinutes(10);
            backend.setXaMinutes(0);
            QCOMPARE(idle.count(), 2);
            backend.setNotifications(false);
            backend.setSoundOnMessage(true);
            backend.setOpenOnMessage(true);
            backend.setTextSmileys(false);
            QCOMPARE(backend.closeAction(), QString("tray"));
            backend.setCloseAction("sideways");
            QCOMPARE(backend.closeAction(), QString("tray"));
            backend.setCloseAction("minimize");
            // Nothing synced yet: no period is here already.
            QVERIFY(!backend.historyReaches(30));
            QCOMPARE(backend.formatMessage(":) oi", "#1", "#2"), QString(":) oi"));
        }
        Backend backend(dir.filePath("config"), dir.filePath("data"), nullptr, &secrets);
        QCOMPARE(backend.awayMinutes(), 10);
        QCOMPARE(backend.xaMinutes(), 0);
        QVERIFY(!backend.notifications());
        QVERIFY(backend.soundOnMessage());
        QVERIFY(backend.openOnMessage());
        QVERIFY(!backend.textSmileys());
        QCOMPARE(backend.closeAction(), QString("minimize"));
    }

    void pidginTextSmileysBecomeEmoji() {
        auto html = [](const QString &text) { return TextFormat::toHtml(text, "#1", "#2"); };
        QCOMPARE(html(":) oi :-D, <3 e :beer:"), QString("🙂 oi 😃, ❤️ e 🍺"));
        QCOMPARE(html("O:-) \\m/"), QString("😇 🤘"));
        // Only standing apart, and never in code or links.
        QCOMPARE(html("a:) e (x:P) 10:30"), QString("a:) e (x:P) 10:30"));
        QCOMPARE(html("`:)`"), QString("<code>:)</code>"));
        QVERIFY(!html("https://example.org/:-D").contains("😃"));
        // Addresses with many parameters, where Pidgin found smileys.
        const QString address = "https://example.org/busca?q=a;)&b=:D&c=8-)&d=:P&e=:-*";
        QVERIFY(!html(address + " :)").contains("😃"));
        QVERIFY(html(address + " :)").endsWith(" 🙂"));
        QVERIFY(html(address).contains(QString(address).replace("&", "&amp;") + "</a>"));
        // Nor a custom smiley inside an address.
        const QString custom = TextFormat::toHtml("https://example.org/?x=:gato: :gato:", "#1", "#2", {{":gato:", "<img>"}});
        QCOMPARE(custom.count("<img>"), 1);
    }

    void formattedMessagesGoOutForGajimAndPidgin() {
        using RichText::Run;
        auto run = [](const QString &text, auto setup) {
            Run r;
            r.text = text;
            setup(r);
            return r;
        };
        auto none = [](Run &) {};
        // Plain text: no XHTML-IM.
        auto plain = RichText::compose({run("just text", none)});
        QCOMPARE(plain.body, QString("just text"));
        QVERIFY(plain.xhtml.isEmpty());

        // Markers for Gajim, at the words' edges; Pidgin's tags and spans.
        auto message = RichText::compose({run("a ", none), run("bold ", [](Run &r) { r.bold = true; }),
                                          run("red", [](Run &r) { r.bold = true; r.color = "#ff0000"; }),
                                          run(" and ", none),
                                          run("marked", [](Run &r) { r.background = "#ffff00"; r.underline = true; }),
                                          run(" f(x)", [](Run &r) { r.code = true; })});
        QCOMPARE(message.body, QString("a *bold red* and marked `f(x)`"));
        QCOMPARE(message.xhtml, QString("<p>a <strong>bold </strong><span style=\"color: #ff0000;\"><strong>red</strong></span> and "
                                        "<span style=\"background: #ffff00; text-decoration: underline;\">marked</span>"
                                        "<span style=\"font-family: monospace;\"> f(x)</span></p>"));

        // A code block keeps its lines, fenced; custom smileys as pictures, not in links.
        auto block = RichText::compose({run("veja :gato: https://x.org/:gato:\n", [](Run &r) { r.italic = true; }),
                                        run("int a;\nint b;", [](Run &r) { r.block = true; })},
                                       {{":gato:", "sha1+1@bob.xmpp.org"}});
        QCOMPARE(block.body, QString("_veja :gato: https://x.org/:gato:_\n```\nint a;\nint b;\n```"));
        QVERIFY(block.xhtml.contains("<em>veja <img alt=\":gato:\" src=\"cid:sha1+1@bob.xmpp.org\"/> https://x.org/:gato:</em>"));
        QVERIFY(block.xhtml.endsWith("<br/><span style=\"font-family: monospace;\">int a;</span><br/>"
                                     "<span style=\"font-family: monospace;\">int b;</span></p>"));
    }

    void theMessageFieldFormatsAsPidginsToolbar() {
        QQmlEngine engine;
        QQmlComponent component(&engine);
        component.setData("import QtQuick\nTextEdit { textFormat: TextEdit.RichText }", QUrl());
        std::unique_ptr<QObject> edit(component.create());
        QVERIFY2(edit, qPrintable(component.errorString()));
        auto *document = edit->property("textDocument").value<QQuickTextDocument *>();
        QVERIFY(document);
        Composer composer;
        // Text goes in as text, even what looks like markup.
        composer.setPlainText(document, "ola <b>mundo</b>");
        QCOMPARE(composer.plainText(document), QString("ola <b>mundo</b>"));
        composer.setPlainText(document, "ola mundo bonito");
        composer.toggle(document, 4, 9, "bold");
        QVERIFY(composer.formatOf(document, 4, 9).value("bold").toBool());
        QVERIFY(!composer.formatOf(document, 0, 9).value("bold").toBool());
        composer.setColor(document, 4, 9, "#e01b24", false);
        composer.setColor(document, 0, 3, "#fff3a0", true);
        composer.toggle(document, 10, 16, "underline");

        QVariantList runs = composer.runs(document);
        QList<RichText::Run> parts;
        for (const QVariant &value : runs) {
            const QVariantMap map = value.toMap();
            RichText::Run run;
            run.text = map.value("text").toString();
            run.bold = map.value("bold").toBool();
            run.underline = map.value("underline").toBool();
            run.color = map.value("color").toString();
            run.background = map.value("background").toString();
            parts << run;
        }
        const auto message = RichText::compose(parts);
        QCOMPARE(message.body, QString("ola *mundo* bonito"));
        QVERIFY2(message.xhtml.contains("<span style=\"color: #000000; background: #fff3a0;\">ola</span>"), qPrintable(message.xhtml));
        QVERIFY(message.xhtml.contains("<span style=\"color: #e01b24;\"><strong>mundo</strong></span>"));
        QVERIFY(message.xhtml.contains("<span style=\"text-decoration: underline;\">bonito</span>"));

        // Taking the background off takes the dark letters it brought; again
        // on bold, bold comes off.
        composer.setColor(document, 0, 3, "", true);
        composer.toggle(document, 4, 9, "bold");
        runs = composer.runs(document);
        QCOMPARE(runs.first().toMap().value("color").toString(), QString());
        QVERIFY(!composer.formatOf(document, 4, 9).value("bold").toBool());
        // A code block, and back to plain.
        composer.setPlainText(document, "veja\nint a;");
        composer.toggleBlock(document, 6, 6);
        runs = composer.runs(document);
        QVERIFY(!runs.first().toMap().value("block").toBool());
        QVERIFY(runs.last().toMap().value("block").toBool());
        composer.clearFormat(document, 0, 11);
        QVERIFY(!composer.runs(document).last().toMap().value("block").toBool());
    }

    void pidginFormattingShowsReadably() {
        const QColor bubble("#2a2b3d"), foreground("#e4e4e7");
        auto html = [&](const QString &xhtml) {
            return RichText::toHtml(xhtml, "#88f", {{"sha1+1@bob.xmpp.org", "<img src=\"file:///s.png\">"}}, true, bubble, foreground);
        };
        // As Pidgin sends it: spans with CSS, <br/>, text smileys still turned.
        const QString pidgin = html("<p><span style='font-weight: bold;'>oi</span> <span style='color: #ff0000;'>:)</span>"
                                    "<br/><em>it</em> <span style='text-decoration: underline;'>u</span></p>");
        QVERIFY2(pidgin.contains("<span style=\"font-weight:600\">oi</span>"), qPrintable(pidgin));
        QVERIFY(pidgin.contains("🙂"));
        QVERIFY(pidgin.contains("<br><span style=\"font-style:italic\">it</span>"));
        QVERIFY(pidgin.contains("text-decoration:underline"));
        // Black on the dark bubble comes up; a background brings dark text.
        const QString dark = html("<p><span style='color: #000000;'>escuro</span></p>");
        const QColor shown(QRegularExpression("color:(#[0-9a-f]{6})").match(dark).captured(1));
        QVERIFY(shown.lightness() > 120);
        const QString marked = html("<p><span style='background: #ffff00;'>marcado</span></p>");
        QVERIFY2(marked.contains("background-color:#ffff00"), qPrintable(marked));
        QVERIFY2(QColor(QRegularExpression("color:(#[0-9a-f]{6})").match(marked).captured(1)).lightness() < 100, qPrintable(marked));
        // Nothing else gets through: no script, no local links, no outside pictures.
        const QString hostile = html("<p><script>alert(1)</script><a href='file:///etc/passwd'>x</a>"
                                     "<img src='https://evil/x.png' alt='pic'/><img src='cid:sha1+1@bob.xmpp.org' alt=':g:'/>"
                                     "<span style='position:fixed' onclick='y'>&lt;b&gt;</span></p>");
        QVERIFY(!hostile.contains("alert"));
        QVERIFY(!hostile.contains("/etc/passwd"));
        QVERIFY(!hostile.contains("evil"));
        QVERIFY(hostile.contains("pic"));
        QVERIFY(hostile.contains("<img src=\"file:///s.png\">"));
        QVERIFY(!hostile.contains("onclick"));
        QVERIFY(hostile.contains("&lt;b&gt;"));
        // Links are still links, and unreadable or empty XHTML gives way to the body.
        QVERIFY(html("<p>see https://example.org</p>").contains("<a href=\"https://example.org\""));
        QVERIFY(html("<p>broken <b></p>").isEmpty());
        QVERIFY(html("<p> </p>").isEmpty());
    }

    void forwardedLinesShowWhoWroteThem() {
        // The header, up to the line break (or space) after it.
        const QString line = "[28/10/2026 10:20] Karen Fernanda de Moraes:\nele na intranet https://example.org/?a=1";
        QCOMPARE(TextFormat::forwardedHeaderLength(line), qsizetype(QString("[28/10/2026 10:20] Karen Fernanda de Moraes:\n").size()));
        QVERIFY(TextFormat::forwardedHeaderLength("[10/28/26, 10:20 AM] Bob: hi") > 0);
        QCOMPARE(TextFormat::forwardedHeaderLength("[nota] Bob: hi"), qsizetype(0));
        // Only a forwarded line gets the header set apart: a pasted copy is text.
        QVERIFY(TextFormat::toHtml(line, "#1", "#2", {}, true, true)
                    .startsWith("<span style=\"font-weight:600\">[28/10/2026 10:20] Karen Fernanda de Moraes:</span><br>ele na intranet <a"));
        QVERIFY(!TextFormat::toHtml(line, "#1", "#2").contains("font-weight"));
        // Forwarded before the line break: the header still on its own line.
        QVERIFY(TextFormat::toHtml("[28/10/2026 10:20] Karen: oi", "#1", "#2", {}, true, true).endsWith("Karen:</span><br>oi"));

        QTemporaryDir dir;
        FakeSecretStore secrets;
        Backend backend(dir.filePath("config"), dir.filePath("data"), nullptr, &secrets);
        backend.setStatus("offline");
        backend.signIn("alice@example.org", "secret", "127.0.0.1:1", false);
        backend.openChat("bob@example.org");
        // Omajim's mark says so, not the text.
        QXmppMessage forwarded("bob@example.org/pc", "alice@example.org", line);
        forwarded.setType(QXmppMessage::Chat);
        forwarded.setId("f1");
        forwarded.extensions().add(QXmpp::Xml::Element("forwarded", "https://github.com/higorhgon/omajim/forwarded"));
        // Through the wire and back, as another Omajim gets it.
        QByteArray xml;
        QXmlStreamWriter writer(&xml);
        forwarded.toXml(&writer);
        QDomDocument document;
        QVERIFY(bool(document.setContent(xml, QDomDocument::ParseOption::UseNamespaceProcessing)));
        QXmppMessage received;
        received.parse(document.documentElement());
        emit backend.client()->messageReceived(received);
        QXmppMessage pasted("bob@example.org/pc", "alice@example.org", line);
        pasted.setType(QXmppMessage::Chat);
        pasted.setId("f2");
        emit backend.client()->messageReceived(pasted);
        QCOMPARE(backend.messages()->rowCount(), 2);
        QVERIFY(backend.messages()->data(backend.messages()->index(0), MessageModel::ForwardedRole).toBool());
        QVERIFY(!backend.messages()->data(backend.messages()->index(1), MessageModel::ForwardedRole).toBool());
        // Kept in the history.
        backend.openChat("carol@example.org");
        backend.openChat("bob@example.org");
        QVERIFY(backend.messages()->data(backend.messages()->index(0), MessageModel::ForwardedRole).toBool());
    }

    void customSmileysTravelAsPidginSendsThem() {
        QTemporaryDir dir;
        SmileyStore store(dir.filePath("smileys"));
        auto picture = [&](const QString &name, int side, bool noisy) {
            QImage image(side, side, QImage::Format_ARGB32);
            QRandomGenerator noise(7);
            for (int y = 0; y < side; ++y)
                for (int x = 0; x < side; ++x)
                    image.setPixel(x, y, noisy ? (noise.generate() | 0xff000000) : qRgba(255, 0, 0, 255));
            const QString path = dir.filePath(name);
            image.save(path, "PNG");
            return path;
        };
        QVERIFY(store.add(":gato:", picture("gato.png", 24, false)).isEmpty());
        QVERIFY(!store.add(":gato:", picture("other.png", 24, false)).isEmpty());
        QVERIFY(!store.add("dois gatos", picture("other.png", 24, false)).isEmpty());
        QVERIFY(!store.add(":x:", dir.filePath("missing.png")).isEmpty());
        // Too big to fetch in one stanza (Prosody takes 256 KB): a still
        // picture is shrunk to a sticker's size...
        QVERIFY(QFileInfo(picture("big.png", 400, true)).size() > 150 * 1024);
        QVERIFY(store.add(":big:", dir.filePath("big.png")).isEmpty());
        QCOMPARE(store.own().size(), 2);
        // ...an animation, which would stop, is turned down; a smaller one
        // goes as it is, still moving.
        auto animated = [&](const QString &name, int padding) {
            // Two frames of one pixel, padded with a comment to the size wanted.
            QByteArray data = QByteArray("GIF89a\x01\x00\x01\x00\x80\x00\x00\x00\x00\x00\xff\xff\xff", 19);
            data += QByteArray("\x21\xff\x0bNETSCAPE2.0\x03\x01\x00\x00\x00", 19);
            const QByteArray frame("\x21\xf9\x04\x00\x0a\x00\x00\x00\x2c\x00\x00\x00\x00\x01\x00\x01\x00\x00\x02\x02\x44\x01\x00", 23);
            data += frame + frame;
            data += QByteArray("\x21\xfe", 2);
            for (int left = padding; left > 0; left -= 255)
                data += char(std::min(left, 255)) + QByteArray(std::min(left, 255), 'x');
            data += QByteArray("\x00\x3b", 2);
            QFile file(dir.filePath(name));
            file.open(QIODevice::WriteOnly);
            file.write(data);
            return file.fileName();
        };
        const QString heavy = animated("heavy.gif", 160 * 1024);
        QImageReader moving(heavy);
        QVERIFY(moving.supportsAnimation() && moving.imageCount() == 2);
        QVERIFY(store.add(":pesado:", heavy).contains("150"));
        const QString light = animated("light.gif", 1000);
        QVERIFY(store.add(":leve:", light).isEmpty());
        QFile lightFile(light);
        lightFile.open(QIODevice::ReadOnly);
        QCOMPARE(store.dataOf(store.findOwn(":leve:").value(":leve:"), nullptr), lightFile.readAll());
        store.remove(":leve:");
        QCOMPARE(store.own().size(), 2);

        const QHash<QString, QString> found = store.findOwn("olha :gato: e :big:");
        QCOMPARE(found.size(), 2);
        QVERIFY(found.value(":gato:").startsWith("sha1+"));
        QVERIFY(found.value(":gato:").endsWith("@bob.xmpp.org"));
        QString type;
        const QByteArray big = store.dataOf(found.value(":big:"), &type);
        QCOMPARE(type, QString("image/png"));
        QCOMPARE(QImage::fromData(big).size(), QSize(160, 160));
        QVERIFY(store.isOwn(found.value(":big:")));

        // In an address it's part of it, not a smiley.
        QVERIFY(store.findOwn("https://example.org/?a=:gato:&b=1").isEmpty());
        QCOMPARE(SmileyStore::xhtmlFor("https://example.org/?a=:gato: :gato:", found).count("<img"), 1);

        // What goes out, and what comes back from Pidgin: the same pictures.
        const QString xhtml = SmileyStore::xhtmlFor("a<b :gato:\nfim", {{":gato:", found.value(":gato:")}});
        QCOMPARE(xhtml, QString("<p>a&lt;b <img alt=\":gato:\" src=\"cid:%1\"/><br/>fim</p>").arg(found.value(":gato:")));
        QXmppMessage sent({}, "bob@example.org", "a<b :gato:\nfim");
        sent.setXhtml(xhtml);
        QByteArray xml;
        QXmlStreamWriter writer(&xml);
        sent.toXml(&writer);
        QDomDocument document;
        QVERIFY(bool(document.setContent(xml, QDomDocument::ParseOption::UseNamespaceProcessing)));
        QXmppMessage received;
        received.parse(document.documentElement());
        QCOMPARE(SmileyStore::imagesIn(received.xhtml()), (QHash<QString, QString>{{":gato:", found.value(":gato:")}}));

        // The request for a picture, and the answer, as Pidgin reads them.
        QXmppBitsOfBinaryIq request;
        request.setType(QXmppIq::Get);
        request.setCid(QXmppBitsOfBinaryContentId::fromContentId(found.value(":gato:")));
        QByteArray requestXml;
        QXmlStreamWriter requestWriter(&requestXml);
        request.toXml(&requestWriter);
        QVERIFY2(requestXml.contains("<data xmlns=\"urn:xmpp:bob\" cid=\"" + found.value(":gato:").toUtf8() + "\"></data>"), requestXml);

        // A picture must match its cid's hash, and be one small enough to
        // draw in the text.
        auto png = [](int width, int height) {
            QImage image(width, height, QImage::Format_RGB32);
            image.fill(Qt::red);
            QByteArray data;
            QBuffer buffer(&data);
            buffer.open(QIODevice::WriteOnly);
            image.save(&buffer, "PNG");
            return data;
        };
        const QByteArray gif = png(16, 16);
        QVERIFY(!store.store(SmileyStore::cidOf("something else"), gif));
        QVERIFY(store.store(SmileyStore::cidOf(gif), gif));
        const QByteArray notAPicture = "GIF89a not really";
        QVERIFY(!store.store(SmileyStore::cidOf(notAPicture), notAPicture));
        const QByteArray huge = png(2000, 4);
        QVERIFY(!store.store(SmileyStore::cidOf(huge), huge));

        store.remove(":big:");
        QCOMPARE(store.own().size(), 1);
        QVERIFY(!store.isOwn(found.value(":big:")));
        SmileyStore again(dir.filePath("smileys"));
        QCOMPARE(again.own().size(), 1);
    }

    void receivedCustomSmileysShowOnceThePictureIsHere() {
        QTemporaryDir dir;
        FakeSecretStore secrets;
        Backend backend(dir.filePath("config"), dir.filePath("data"), nullptr, &secrets);
        backend.setStatus("offline");
        backend.signIn("alice@example.org", "secret", "127.0.0.1:1", false);
        backend.openChat("bob@example.org");

        QImage image(20, 20, QImage::Format_RGB32);
        image.fill(Qt::green);
        QByteArray png;
        QBuffer buffer(&png);
        buffer.open(QIODevice::WriteOnly);
        image.save(&buffer, "PNG");
        const QString cid = SmileyStore::cidOf(png);

        // As Pidgin sends it: the text keeps the shortcut.
        QXmppMessage message("bob@example.org/pidgin", "alice@example.org", "oi :sapo:");
        message.setType(QXmppMessage::Chat);
        message.setId("p1");
        message.setXhtml(QString("<p>oi <img alt=':sapo:' src='cid:%1'/></p>").arg(cid));
        emit backend.client()->messageReceived(message);
        QCOMPARE(backend.messages()->rowCount(), 1);
        const QVariantMap smileys = backend.messages()->data(backend.messages()->index(0), MessageModel::SmileysRole).toMap();
        QCOMPARE(smileys.value(":sapo:").toString(), cid);
        // Until the picture comes, the text.
        QVERIFY(!backend.formatMessage("oi :sapo:", "#1", "#2", smileys).contains("<img"));
        QVERIFY(backend.smileys()->store(cid, png));
        const QString html = backend.formatMessage("oi :sapo:", "#1", "#2", smileys);
        QVERIFY(html.contains("<img"));
        QVERIFY(html.contains("width=\"20\""));

        // The history keeps them.
        backend.openChat("carol@example.org");
        backend.openChat("bob@example.org");
        QCOMPARE(backend.messages()->data(backend.messages()->index(0), MessageModel::SmileysRole).toMap(), smileys);

        // Pidgin only sends them to clients that say they take them.
        auto *disco = backend.client()->findExtension<QXmppDiscoveryManager>();
        const QStringList features = disco->capabilities().features();
        QVERIFY(features.contains("urn:xmpp:bob"));
        QVERIFY(features.contains("http://jabber.org/protocol/xhtml-im"));
        // Each once: Pidgin hashes the list as it comes, and a feature twice
        // gives a hash other than ours, so it drops all of our capabilities.
        QCOMPARE(QSet<QString>(features.cbegin(), features.cend()).size(), features.size());
    }

    void imagesFromKnownContactsGetPreviews() {
        QTemporaryDir dir;
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        QImage image(40, 30, QImage::Format_RGB32);
        image.fill(Qt::blue);
        QByteArray png;
        QBuffer buffer(&png);
        buffer.open(QIODevice::WriteOnly);
        image.save(&buffer, "PNG");
        int requests = 0;
        connect(&server, &QTcpServer::newConnection, &server, [&] {
            QTcpSocket *socket = server.nextPendingConnection();
            connect(socket, &QTcpSocket::readyRead, socket, [socket, png, &requests] {
                socket->readAll();
                ++requests;
                socket->write("HTTP/1.1 200 OK\r\nContent-Length: " + QByteArray::number(png.size()) +
                              "\r\nConnection: close\r\n\r\n" + png);
                socket->disconnectFromHost();
            });
        });

        FakeSecretStore secrets;
        Backend backend(dir.filePath("config"), dir.filePath("data"), nullptr, &secrets);
        backend.setStatus("offline");
        backend.signIn("alice@example.org", "secret", "127.0.0.1:1", false);
        // Bob is in the roster; Mallory isn't.
        backend.contacts()->upsert("bob@example.org", "Bob");
        emit backend.client()->findExtension<QXmppRosterManager>()->itemAdded("bob@example.org");

        auto share = [&](const QString &from, const QString &id, const QString &name) {
            const QString link = QStringLiteral("http://127.0.0.1:%1/%2").arg(server.serverPort()).arg(name);
            QXmppMessage message(from + "/phone", "alice@example.org", link);
            message.setType(QXmppMessage::Chat);
            message.setId(id);
            message.setOutOfBandUrl(link);
            emit backend.client()->messageReceived(message);
        };
        backend.openChat("bob@example.org");
        share("bob@example.org", "i1", "photo.png");
        auto *messages = backend.messages();
        QTRY_VERIFY(!messages->data(messages->index(0), MessageModel::PreviewRole).toString().isEmpty());
        QCOMPARE(QImage(QUrl(messages->data(messages->index(0), MessageModel::PreviewRole).toString()).toLocalFile()).size(),
                 QSize(40, 30));

        backend.openChat("mallory@example.org");
        share("mallory@example.org", "i2", "tracker.png");
        QTest::qWait(300);
        QCOMPARE(requests, 1);
        QVERIFY(messages->data(messages->index(0), MessageModel::PreviewRole).toString().isEmpty());
    }

    void gajimHistoryComesOverOnce() {
        QTemporaryDir dir;
        const QString source = dir.filePath("logs.db");
        {
            QSqlDatabase db = QSqlDatabase::addDatabase("QSQLITE", "gajim");
            db.setDatabaseName(source);
            QVERIFY(db.open());
            QSqlQuery q(db);
            for (const char *statement : {
                     "CREATE TABLE account (pk INTEGER PRIMARY KEY, jid TEXT NOT NULL)",
                     "CREATE TABLE remote (pk INTEGER PRIMARY KEY, jid TEXT NOT NULL)",
                     "CREATE TABLE message (pk INTEGER PRIMARY KEY, fk_account_pk INTEGER, fk_remote_pk INTEGER,"
                     " resource TEXT, type INTEGER, direction INTEGER, timestamp FLOAT, state INTEGER, id TEXT,"
                     " stanza_id TEXT, text TEXT, correction_id TEXT)",
                     "CREATE TABLE oob (pk INTEGER PRIMARY KEY, fk_message_pk INTEGER, url TEXT, description TEXT)",
                     "CREATE TABLE filetransfer (pk INTEGER PRIMARY KEY, fk_message_pk INTEGER, name TEXT, size INTEGER)",
                     "INSERT INTO account VALUES (1, 'alice@example.org'), (2, 'other@example.org')",
                     "INSERT INTO remote VALUES (1, 'bob@example.org'), (2, 'team@rooms.example.org')",
                     "INSERT INTO message VALUES (1, 1, 1, 'phone', 1, 1, 100.5, 0, 'g1', 's1', 'hi alice', NULL)",
                     "INSERT INTO message VALUES (2, 1, 1, NULL, 1, 2, 101, 0, 'g2', NULL, 'see you at 10', NULL)",
                     "INSERT INTO message VALUES (3, 1, 1, NULL, 1, 2, 102, 0, 'g3', NULL, 'see you at 11', 'g2')",
                     "INSERT INTO message VALUES (4, 1, 2, 'carol', 2, 1, 103, 0, NULL, NULL, 'standup now', NULL)",
                     "INSERT INTO message VALUES (5, 1, 2, 'dave', 3, 1, 104, 0, 'g5', NULL, 'psst', NULL)",
                     "INSERT INTO message VALUES (6, 1, 1, NULL, 1, 1, 105, 0, 'g6', NULL, 'https://up.example.org/a/plan.pdf', NULL)",
                     "INSERT INTO oob VALUES (1, 6, 'https://up.example.org/a/plan.pdf', NULL)",
                     "INSERT INTO message VALUES (7, 1, 1, NULL, 1, 1, 106, 0, 'g7', NULL, NULL, NULL)",
                     "INSERT INTO filetransfer VALUES (1, 7, 'photo.jpg', 2048)",
                     "INSERT INTO message VALUES (8, 2, 1, NULL, 1, 1, 107, 0, 'x1', NULL, 'not ours', NULL)"})
                QVERIFY2(q.exec(statement), qPrintable(q.lastError().text()));
            db.close();
        }
        QSqlDatabase::removeDatabase("gajim");
        QFile original(source);
        QVERIFY(original.open(QIODevice::ReadOnly));
        const QByteArray before = QCryptographicHash::hash(original.readAll(), QCryptographicHash::Sha256);
        original.close();

        QCOMPARE(GajimImport::count(source, "Alice@example.org").found, 6);

        History history;
        QVERIFY(history.open(dir.filePath("ours.sqlite")));
        // Already here from the server's archive: skipped by its id.
        HistoryEntry archived;
        archived.peer = "bob@example.org";
        archived.body = "hi alice";
        archived.archiveId = "s1";
        archived.stamp = QDateTime::fromMSecsSinceEpoch(100500, QTimeZone::UTC);
        history.add(archived);

        auto result = GajimImport::import(source, "alice@example.org", history);
        QVERIFY2(result.error.isEmpty(), qPrintable(result.error));
        QCOMPARE(result.found, 6);
        QCOMPARE(result.imported, 5);

        const auto bob = history.recent("bob@example.org", 10);
        QCOMPARE(bob.size(), 4);
        QCOMPARE(bob.at(1).body, QString("see you at 11"));
        QVERIFY(bob.at(1).edited && bob.at(1).outgoing);
        QCOMPARE(bob.at(2).kind, QString("file"));
        QCOMPARE(bob.at(2).body, QString("plan.pdf"));
        QCOMPARE(bob.at(2).state, QString("remote"));
        QCOMPARE(bob.at(3).body, QString("photo.jpg"));
        QCOMPARE(bob.at(3).fileSize, qint64(2048));

        const auto room = history.recent("team@rooms.example.org", 10);
        QCOMPARE(room.size(), 2);
        QCOMPARE(room.at(0).sender, QString("carol"));
        QVERIFY(room.at(1).sender.startsWith("dave"));

        // Again: nothing new, and Gajim's file is as it was.
        QCOMPARE(GajimImport::import(source, "alice@example.org", history).imported, 0);
        QVERIFY(original.open(QIODevice::ReadOnly));
        QCOMPARE(QCryptographicHash::hash(original.readAll(), QCryptographicHash::Sha256), before);
    }

    void gajimComesOverOnTheFirstRun() {
        QTemporaryDir dir;
        // Gajim's settings, only what differs from its defaults, and its history.
        const QString settings = dir.filePath("gajim/settings.sqlite");
        const QString logs = dir.filePath("gajim/logs.db");
        QDir().mkpath(dir.filePath("gajim"));
        {
            QSqlDatabase db = QSqlDatabase::addDatabase("QSQLITE", "gajim-settings");
            db.setDatabaseName(settings);
            QVERIFY(db.open());
            QSqlQuery q(db);
            for (const char *statement : {
                     "CREATE TABLE settings (name TEXT UNIQUE, settings TEXT)",
                     "CREATE TABLE account_settings (account TEXT UNIQUE, settings TEXT)",
                     "INSERT INTO settings VALUES ('app', '{\"autoawaytime\": 10, \"autoxa\": false,"
                     " \"show_notifications\": false, \"action_on_close\": \"minimize\"}')",
                     "INSERT INTO account_settings VALUES ('old', '{\"account\": {\"address\": \"Old@example.org\","
                     " \"active\": false}}')",
                     "INSERT INTO account_settings VALUES ('work', '{\"account\": {\"address\": \"alice@example.org\","
                     " \"use_custom_host\": true, \"custom_host\": \"127.0.0.1\", \"custom_port\": 1, \"password\": \"\"},"
                     " \"contact\": {}}')"})
                QVERIFY2(q.exec(statement), qPrintable(q.lastError().text()));
            db.close();
        }
        QSqlDatabase::removeDatabase("gajim-settings");
        {
            QSqlDatabase db = QSqlDatabase::addDatabase("QSQLITE", "gajim-logs");
            db.setDatabaseName(logs);
            QVERIFY(db.open());
            QSqlQuery q(db);
            for (const char *statement : {
                     "CREATE TABLE account (pk INTEGER PRIMARY KEY, jid TEXT NOT NULL)",
                     "CREATE TABLE remote (pk INTEGER PRIMARY KEY, jid TEXT NOT NULL)",
                     "CREATE TABLE message (pk INTEGER PRIMARY KEY, fk_account_pk INTEGER, fk_remote_pk INTEGER,"
                     " resource TEXT, type INTEGER, direction INTEGER, timestamp FLOAT, state INTEGER, id TEXT,"
                     " stanza_id TEXT, text TEXT, correction_id TEXT)",
                     "CREATE TABLE oob (pk INTEGER PRIMARY KEY, fk_message_pk INTEGER, url TEXT, description TEXT)",
                     "CREATE TABLE filetransfer (pk INTEGER PRIMARY KEY, fk_message_pk INTEGER, name TEXT, size INTEGER)",
                     "INSERT INTO account VALUES (1, 'alice@example.org')",
                     "INSERT INTO remote VALUES (1, 'bob@example.org')",
                     "INSERT INTO message VALUES (1, 1, 1, 'phone', 1, 1, 100.5, 0, 'g1', 's1', 'from gajim', NULL)"})
                QVERIFY2(q.exec(statement), qPrintable(q.lastError().text()));
            db.close();
        }
        QSqlDatabase::removeDatabase("gajim-logs");

        const auto read = GajimImport::readSettings(settings);
        QCOMPARE(read.accounts.size(), 2);
        QCOMPARE(read.accounts.at(0).jid, QString("old@example.org"));
        QVERIFY(!read.accounts.at(0).active);
        QCOMPARE(read.accounts.at(1).host, QString("127.0.0.1:1"));
        QCOMPARE(*read.awayMinutes, 10);
        QCOMPARE(*read.xaMinutes, 0);
        QVERIFY(!*read.notifications);
        QCOMPARE(*read.closeAction, QString("minimize"));

        FakeSecretStore secrets;
        secrets.gajimPasswords.insert("alice@example.org", "from-gajim");
        {
            Backend backend(dir.filePath("config"), dir.filePath("data"), nullptr, &secrets);
            backend.setStatus("offline");
            backend.setGajimSources({settings}, {logs});
            backend.start();
            // The active account, with its server, Gajim's password kept as ours.
            QCOMPARE(backend.jid(), QString("alice@example.org"));
            QCOMPARE(backend.host(), QString("127.0.0.1:1"));
            QSettings kept(dir.filePath("config/omajim.conf"), QSettings::IniFormat);
            QCOMPARE(kept.value("accounts/list").toStringList(), (QStringList{"old@example.org", "alice@example.org"}));
            // Off in Gajim, off here.
            QVERIFY(kept.value("disabled/old@example.org").toBool());
            QVERIFY(backend.signedIn());
            QCOMPARE(secrets.passwords.value("alice@example.org"), QString("from-gajim"));
            QCOMPARE(backend.awayMinutes(), 10);
            QCOMPARE(backend.xaMinutes(), 0);
            QVERIFY(!backend.notifications());
            QCOMPARE(backend.closeAction(), QString("minimize"));
            backend.openChat("bob@example.org");
            QCOMPARE(backend.messages()->rowCount(), 1);
            QCOMPARE(backend.messages()->data(backend.messages()->index(0), MessageModel::BodyRole).toString(),
                     QString("from gajim"));
        }
        // Only the first run: what changes here afterwards stays.
        {
            Backend backend(dir.filePath("config"), dir.filePath("data"), nullptr, &secrets);
            backend.setCloseAction("quit");
            backend.signOut();
        }
        Backend backend(dir.filePath("config"), dir.filePath("data"), nullptr, &secrets);
        backend.setStatus("offline");
        backend.setGajimSources({settings}, {logs});
        backend.start();
        QCOMPARE(backend.closeAction(), QString("quit"));
    }

    void ufwRulesDecideTheDirectPort() {
        QTemporaryDir dir;
        const QString conf = dir.filePath("ufw.conf"), defaults = dir.filePath("default"), rules = dir.filePath("user.rules");
        Firewall firewall(conf, defaults, rules);
        const QStringList lan{"192.168.0.5"};

        // No ufw at all: nothing in the way.
        QCOMPARE(firewall.isIncomingPortBlocked(28011, "tcp", lan), std::optional<bool>(false));

        write(conf, "ENABLED=no\n");
        QCOMPARE(firewall.isIncomingPortBlocked(28011, "tcp", lan), std::optional<bool>(false));

        write(conf, "ENABLED=yes\n");
        write(defaults, "DEFAULT_INPUT_POLICY=\"DROP\"\n");
        // The rules file can't be read: say so rather than guess.
        QCOMPARE(firewall.isIncomingPortBlocked(28011, "tcp", lan), std::nullopt);

        write(rules, "*filter\n### tuple ### allow tcp 22 0.0.0.0/0 any 0.0.0.0/0 in\n");
        QCOMPARE(firewall.isIncomingPortBlocked(28011, "tcp", lan), std::optional<bool>(true));

        // The rule the README suggests: the local network may connect.
        write(rules, "### tuple ### allow tcp 28011 0.0.0.0/0 any 192.168.0.0/24 in comment=omajim\n");
        QCOMPARE(firewall.isIncomingPortBlocked(28011, "tcp", lan), std::optional<bool>(false));
        QCOMPARE(firewall.isIncomingPortBlocked(28011, "tcp", {"10.1.2.3"}), std::optional<bool>(true));
        QCOMPARE(firewall.isIncomingPortBlocked(28011, "udp", lan), std::optional<bool>(true));

        // The first rule that fits wins, ranges and logging variants count.
        write(rules, "### tuple ### deny tcp 28011 0.0.0.0/0 any 0.0.0.0/0 in\n"
                     "### tuple ### allow tcp 28011 0.0.0.0/0 any 0.0.0.0/0 in\n");
        QCOMPARE(firewall.isIncomingPortBlocked(28011, "tcp", lan), std::optional<bool>(true));
        write(rules, "### tuple ### allow_log any 28000:28100 0.0.0.0/0 any 0.0.0.0/0 in\n");
        QCOMPARE(firewall.isIncomingPortBlocked(28011, "tcp", lan), std::optional<bool>(false));

        // An open default lets everything in.
        write(rules, "");
        write(defaults, "DEFAULT_INPUT_POLICY=\"ACCEPT\"\n");
        QCOMPARE(firewall.isIncomingPortBlocked(28011, "tcp", lan), std::optional<bool>(false));
    }

    void nicknamesStayLocal() {
        QTemporaryDir dir;
        FakeSecretStore secrets;
        {
            Backend backend(dir.filePath("config"), dir.filePath("data"), nullptr, &secrets);
            backend.setStatus("offline");
            backend.signIn("alice@example.org", "secret", "127.0.0.1:1", false);
            auto *contacts = backend.contacts();
            contacts->upsert("jcp@example.org", "Jean Carlos Pereira");
            backend.setAlias("JCP@example.org", "  Jean  ");
            backend.openChat("jcp@example.org");
            QCOMPARE(backend.currentChatName(), QString("Jean"));

            // Both names find the contact.
            contacts->setFilter("pereira");
            QCOMPARE(contacts->rowCount(), 1);
            QCOMPARE(contacts->data(contacts->index(0), ContactModel::NameRole).toString(), QString("Jean"));
            QCOMPARE(contacts->data(contacts->index(0), ContactModel::RosterNameRole).toString(), QString("Jean Carlos Pereira"));
        }
        // Back on the next start, until cleared.
        Backend again(dir.filePath("config"), dir.filePath("data"), nullptr, &secrets);
        again.setStatus("offline");
        again.signIn("alice@example.org", "secret", "127.0.0.1:1", false);
        again.contacts()->upsert("jcp@example.org", "Jean Carlos Pereira");
        QCOMPARE(again.contacts()->nameOf("jcp@example.org"), QString("Jean"));
        again.setAlias("jcp@example.org", "");
        QCOMPARE(again.contacts()->nameOf("jcp@example.org"), QString("Jean Carlos Pereira"));
    }

    void draftsStayWithTheirConversation() {
        QTemporaryDir dir;
        FakeSecretStore secrets;
        const QVariantList runs{QVariantMap{{"text", "ola "}, {"bold", false}, {"block", false}},
                                QVariantMap{{"text", "mundo\n  bonito"}, {"bold", true}, {"block", false}}};
        {
            Backend backend(dir.filePath("config"), dir.filePath("data"), nullptr, &secrets);
            backend.setStatus("offline");
            backend.signIn("alice@example.org", "secret", "127.0.0.1:1", false);
            backend.contacts()->upsert("jcp@example.org", "Jean");
            backend.setDraft("jcp@example.org", runs);
            backend.setDraft("bob@example.org", {QVariantMap{{"text", "tchau"}}});
            // Only spaces left is no draft.
            backend.setDraft("bob@example.org", {QVariantMap{{"text", "  "}}});
            QCOMPARE(backend.draft("jcp@example.org"), runs);
            QVERIFY(backend.draft("bob@example.org").isEmpty());
        }
        // Back on the next start, in one line in the list.
        Backend again(dir.filePath("config"), dir.filePath("data"), nullptr, &secrets);
        again.setStatus("offline");
        again.signIn("alice@example.org", "secret", "127.0.0.1:1", false);
        QCOMPARE(again.draft("jcp@example.org").size(), 2);
        QCOMPARE(again.draft("jcp@example.org").at(1).toMap().value("text").toString(), QString("mundo\n  bonito"));
        QVERIFY(again.draft("bob@example.org").isEmpty());
        auto *contacts = again.contacts();
        contacts->upsert("jcp@example.org", "Jean");
        contacts->setFilter("jean");
        QCOMPARE(contacts->rowCount(), 1);
        QCOMPARE(contacts->data(contacts->index(0), ContactModel::DraftRole).toString(), QString("ola mundo bonito"));
    }

    void composerWritesItsRunsBack() {
        QQmlEngine engine;
        QQmlComponent component(&engine);
        component.setData("import QtQuick\nTextEdit { textFormat: TextEdit.RichText }", QUrl());
        std::unique_ptr<QObject> edit(component.create());
        QVERIFY2(edit, qPrintable(component.errorString()));
        auto *document = edit->property("textDocument").value<QQuickTextDocument *>();
        Composer composer;
        composer.setPlainText(document, "ola mundo\ncodigo aqui\nfim");
        composer.toggle(document, 4, 9, "bold");
        composer.toggle(document, 0, 3, "code");
        composer.setColor(document, 4, 9, "#e01b24", false);
        composer.setColor(document, 22, 25, "#fff3a0", true);
        composer.toggleBlock(document, 10, 15);
        const QVariantList runs = composer.runs(document);

        composer.setPlainText(document, "");
        composer.setRuns(document, runs);
        QCOMPARE(composer.plainText(document), QString("ola mundo\ncodigo aqui\nfim"));
        QCOMPARE(composer.runs(document), runs);
        QVERIFY(composer.formatOf(document, 12, 14).value("block").toBool());
        QVERIFY(!composer.formatOf(document, 22, 25).value("block").toBool());
        QVERIFY(composer.formatOf(document, 0, 3).value("code").toBool());
    }

    void searchIsFuzzyAndAccentBlind() {
        QVERIFY(ContactModel::fuzzyScore("jcp", "Jean Carlos Pereira") > 0);
        QVERIFY(ContactModel::fuzzyScore("joao", "João Silva") > 0);
        QCOMPARE(ContactModel::fuzzyScore("xyz", "Jean Carlos Pereira"), -1);
        // Out of order isn't a match.
        QCOMPARE(ContactModel::fuzzyScore("pj", "Jean Pereira"), -1);
        // A word's start and a plain substring rank higher than scattered letters.
        QVERIFY(ContactModel::fuzzyScore("car", "Carla Souza") > ContactModel::fuzzyScore("car", "Oscar Ramos"));
        QVERIFY(ContactModel::fuzzyScore("car", "Oscar Ramos") > ContactModel::fuzzyScore("car", "Clara Rocha"));

        ContactModel model;
        model.upsert("clara@example.org", "Clara Rocha");
        model.upsert("carla@example.org", "Carla Souza");
        model.upsert("bob@example.org", "Bob");
        model.setFilter("car");
        QCOMPARE(model.rowCount(), 2);
        QCOMPARE(model.jidAt(0), QString("carla@example.org"));
    }

    void wholeMessagesCanBeSelectedAndCopied() {
        QTemporaryDir dir;
        FakeSecretStore secrets;
        Backend backend(dir.filePath("config"), dir.filePath("data"), nullptr, &secrets);
        backend.setStatus("offline");
        backend.signIn("alice@example.org", "secret", "127.0.0.1:1", false);
        backend.contacts()->upsert("bob@example.org", "Bob");
        backend.openChat("bob@example.org");
        auto receive = [&](const QString &id, const QString &body) {
            QXmppMessage message("bob@example.org/phone", "alice@example.org", body);
            message.setType(QXmppMessage::Chat);
            message.setId(id);
            emit backend.client()->messageReceived(message);
        };
        receive("s1", "first");
        receive("s2", "second");
        receive("s3", "third");
        auto *messages = backend.messages();
        auto id = [&](int row) { return messages->data(messages->index(row), MessageModel::IdRole).toLongLong(); };

        // From the third back to the first: all three, in order.
        messages->selectRange(id(2), id(0));
        QCOMPARE(messages->selectedCount(), 3);
        messages->toggleSelected(id(1));
        QCOMPARE(messages->selectedCount(), 2);
        QVERIFY(!messages->data(messages->index(1), MessageModel::SelectedRole).toBool());

        const QStringList lines = backend.selectedMessagesText().split('\n');
        QCOMPARE(lines.size(), 2);
        QVERIFY(lines.at(0).endsWith("] Bob: first"));
        QVERIFY(lines.at(1).endsWith("] Bob: third"));

        // Shift+drag from the second line: the third stays picked, and going
        // back over a line takes it out again.
        messages->toggleSelected(id(0));
        messages->holdSelection();
        messages->dragRange(id(1), id(0));
        QCOMPARE(messages->selectedCount(), 3);
        messages->dragRange(id(1), id(1));
        QCOMPARE(messages->selectedCount(), 2);
        QVERIFY(!messages->data(messages->index(0), MessageModel::SelectedRole).toBool());
        QVERIFY(messages->data(messages->index(2), MessageModel::SelectedRole).toBool());

        // Another conversation starts with nothing selected.
        backend.openChat("carol@example.org");
        QCOMPARE(messages->selectedCount(), 0);
    }

    void contactsSeeOmajim() {
        QTemporaryDir dir;
        FakeSecretStore secrets;
        Backend backend(dir.filePath("config"), dir.filePath("data"), nullptr, &secrets);
        QCOMPARE(backend.client()->findExtension<QXmppVersionManager>()->clientName(), QString("Omajim"));
        auto *disco = backend.client()->findExtension<QXmppDiscoveryManager>();
        QCOMPARE(disco->clientCapabilitiesNode(), QString("https://github.com/higorhgon/omajim"));
    }

    void repliesAndReactionsShowOnTheirLine() {
        QTemporaryDir dir;
        FakeSecretStore secrets;
        Backend backend(dir.filePath("config"), dir.filePath("data"), nullptr, &secrets);
        backend.setStatus("offline");
        backend.signIn("alice@example.org", "secret", "127.0.0.1:1", false);
        backend.contacts()->upsert("bob@example.org", "Bob");
        backend.openChat("bob@example.org");
        auto *client = backend.client();

        QXmppMessage first("bob@example.org/phone", "alice@example.org", "see you at 10");
        first.setType(QXmppMessage::Chat);
        first.setId("m1");
        emit client->messageReceived(first);

        // A reply whose body starts with the quote other clients show.
        const QString quote = "> Bob:\n> see you at 10\n";
        QXmppMessage answer("bob@example.org/phone", "alice@example.org", quote + "ok, 10 it is");
        answer.setType(QXmppMessage::Chat);
        answer.setId("m2");
        answer.setReply(QXmpp::Reply{"bob@example.org", "m1"});
        answer.setFallbackMarkers({QXmppFallback("urn:xmpp:reply:0",
            {QXmppFallback::Reference{QXmppFallback::Body, QXmppFallback::Range{0, uint32_t(quote.size())}}})});
        emit client->messageReceived(answer);

        auto *messages = backend.messages();
        QCOMPARE(messages->rowCount(), 2);
        QCOMPARE(messages->data(messages->index(1), MessageModel::BodyRole).toString(), QString("ok, 10 it is"));
        const QVariantMap reply = messages->data(messages->index(1), MessageModel::ReplyRole).toMap();
        QCOMPARE(reply.value("name").toString(), QString("Bob"));
        QCOMPARE(reply.value("text").toString(), QString("see you at 10"));
        QCOMPARE(messages->rowOfMessage("m1"), 0);

        auto react = [&](const QString &from, const QString &to, const QStringList &emojis) {
            QXmppMessageReaction reaction;
            reaction.setMessageId("m1");
            reaction.setEmojis(emojis);
            QXmppMessage message(from, to);
            message.setType(QXmppMessage::Chat);
            message.setReaction(reaction);
            emit client->messageReceived(message);
        };
        react("bob@example.org/phone", "alice@example.org", {"👍", "❤️"});
        // A new set replaces the old one.
        react("bob@example.org/phone", "alice@example.org", {"👍"});
        // Ours, from another of our devices.
        react("alice@example.org/laptop", "bob@example.org", {"👍"});

        const QVariantList reactions = messages->data(messages->index(0), MessageModel::ReactionsRole).toList();
        QCOMPARE(reactions.size(), 1);
        const QVariantMap thumbs = reactions.first().toMap();
        QCOMPARE(thumbs.value("emoji").toString(), QString("👍"));
        QCOMPARE(thumbs.value("count").toInt(), 2);
        QVERIFY(thumbs.value("mine").toBool());
        // Reactions aren't messages.
        QCOMPARE(messages->rowCount(), 2);
    }

    void idleTimeSetsAwayAndBack() {
        QTemporaryDir dir;
        FakeSecretStore secrets;
        Backend backend(dir.filePath("config"), dir.filePath("data"), nullptr, &secrets);
        backend.setStatus("online");
        backend.setIdleLevel(1);
        QCOMPARE(backend.status(), QString("away"));
        backend.setIdleLevel(2);
        QCOMPARE(backend.status(), QString("xa"));
        backend.setIdleLevel(0);
        QCOMPARE(backend.status(), QString("online"));

        // The saved status stays the chosen one, not the automatic away.
        backend.setIdleLevel(2);
        {
            QSettings saved(dir.filePath("config/omajim.conf"), QSettings::IniFormat);
            const QString status = saved.value("account/status", "online").toString();
            QVERIFY2(status == "online", qPrintable(status));
        }
        // A status picked meanwhile wins, and idle time leaves it alone.
        backend.setStatus("dnd");
        backend.setIdleLevel(0);
        QCOMPARE(backend.status(), QString("dnd"));
        backend.setIdleLevel(1);
        QCOMPARE(backend.status(), QString("dnd"));
    }

    void customStatusCarriesItsMessage() {
        QTemporaryDir dir;
        FakeSecretStore secrets;
        Backend backend(dir.filePath("config"), dir.filePath("data"), nullptr, &secrets);
        QSignalSpy kept(&backend, &Backend::customStatusesChanged);
        backend.setStatus("dnd", "  Em   reunião ");
        QCOMPARE(backend.status(), QString("dnd"));
        QCOMPARE(backend.statusMessage(), QString("Em reunião"));
        QCOMPARE(kept.count(), 1);
        const QVariantList customs = backend.customStatuses();
        QCOMPARE(customs.size(), 1);
        QCOMPARE(customs.first().toMap().value("status").toString(), QString("dnd"));
        QCOMPARE(customs.first().toMap().value("message").toString(), QString("Em reunião"));

        // Setting it again doesn't keep it twice; a message with a colon is whole.
        backend.setStatus("dnd", "Em reunião");
        backend.setStatus("online", "Trabalhando: até 18h");
        QCOMPARE(backend.customStatuses().size(), 2);
        QCOMPARE(backend.customStatuses().last().toMap().value("message").toString(), QString("Trabalhando: até 18h"));

        // Remembered for the next run, the message included.
        {
            Backend again(dir.filePath("config"), dir.filePath("data"), nullptr, &secrets);
            QCOMPARE(again.status(), QString("online"));
            QCOMPARE(again.statusMessage(), QString("Trabalhando: até 18h"));
            QCOMPARE(again.customStatuses().size(), 2);
        }

        // Automatic away leaves the message out, and brings it back.
        backend.setIdleLevel(1);
        QCOMPARE(backend.status(), QString("away"));
        QVERIFY(backend.statusMessage().isEmpty());
        backend.setIdleLevel(0);
        QCOMPARE(backend.status(), QString("online"));
        QCOMPARE(backend.statusMessage(), QString("Trabalhando: até 18h"));

        // A plain status has no message; the kept ones stay until removed.
        backend.setStatus("away");
        QVERIFY(backend.statusMessage().isEmpty());
        QCOMPARE(backend.customStatuses().size(), 2);
        backend.removeCustomStatus("dnd", "Em reunião");
        QCOMPARE(backend.customStatuses().size(), 1);
        backend.setStatus("offline", "Ignored");
        QVERIFY(backend.statusMessage().isEmpty());
        QCOMPARE(backend.customStatuses().size(), 1);
    }

    void daysAreNamedAsTheyGetOlder() {
        const QLocale previous;
        QLocale::setDefault(QLocale("pt_BR"));
        const QDate today(2026, 10, 30);
        const QString format("dd/MM/yyyy");
        QCOMPARE(Backend::relativeDay(today, today, format), Backend::tr("Today"));
        QCOMPARE(Backend::relativeDay(today.addDays(-1), today, format), Backend::tr("Yesterday"));
        QCOMPARE(Backend::relativeDay(today.addDays(-2), today, format), QString("Quarta-feira"));
        QCOMPARE(Backend::relativeDay(today.addDays(-6), today, format), QString("Sábado"));
        // A week ago is the same weekday as today, so it takes the date.
        QCOMPARE(Backend::relativeDay(today.addDays(-7), today, format), QString("23/10/2026"));
        // A clock behind the server's can put a message in the future.
        QCOMPARE(Backend::relativeDay(today.addDays(1), today, format), QString("31/10/2026"));
        QLocale::setDefault(previous);
    }

    void dateFormatIsKeptAndFollowsTheSystemByDefault() {
        QTemporaryDir dir;
        FakeSecretStore secrets;
        {
            Backend backend(dir.filePath("config"), dir.filePath("data"), nullptr, &secrets);
            QCOMPARE(backend.dateFormat(), QString());
            QCOMPARE(backend.dateExample(""),
                     QLocale::system().toString(QDate(2026, 12, 31), QLocale::ShortFormat));
            QSignalSpy changed(&backend, &Backend::dateFormatChanged);
            backend.setDateFormat("bogus");
            QCOMPARE(changed.count(), 0);
            backend.setDateFormat("yyyy-MM-dd");
            QCOMPARE(changed.count(), 1);
            QCOMPARE(backend.dateExample(backend.dateFormat()), QString("2026-12-31"));
            QCOMPARE(backend.dateText(QDateTime(QDate(2026, 3, 9), QTime(12, 0))), QString("2026-03-09"));
        }
        Backend backend(dir.filePath("config"), dir.filePath("data"), nullptr, &secrets);
        QCOMPARE(backend.dateFormat(), QString("yyyy-MM-dd"));
        QVERIFY(backend.dateFormats().contains(""));
    }

    void linesCarryTheirLocalDay() {
        MessageModel model;
        HistoryEntry entry;
        entry.id = 1;
        entry.stamp = QDateTime(QDate(2026, 10, 30), QTime(23, 30));
        model.reset({entry});
        const int role = model.roleNames().key("day");
        QCOMPARE(model.data(model.index(0), role).toString(), QString("2026-10-30"));
    }

    void textAcrossMessagesCopiesAsATranscript() {
        QTemporaryDir dir;
        FakeSecretStore secrets;
        Backend backend(dir.filePath("config"), dir.filePath("data"), nullptr, &secrets);
        backend.setStatus("offline");
        backend.signIn("alice@example.org", "secret", "127.0.0.1:1", false);
        backend.contacts()->upsert("bob@example.org", "Bob");
        backend.openChat("bob@example.org");
        for (const auto &[id, body] : {std::pair{"t1", "first line"}, {"t2", "second one"}, {"t3", "third here"}}) {
            QXmppMessage message("bob@example.org/phone", "alice@example.org", body);
            message.setType(QXmppMessage::Chat);
            message.setId(id);
            emit backend.client()->messageReceived(message);
        }

        // Within one message: just the text.
        QCOMPARE(backend.transcriptText({QVariantMap{{"row", 1}, {"text", "cond"}}}), QString("cond"));

        // The rich text's line breaks and no-break spaces come out plain.
        const QString broken = QString("a") + QChar::LineSeparator + "b" + QChar::ParagraphSeparator + "c" + QChar::Nbsp + "d";
        QCOMPARE(backend.transcriptText({QVariantMap{{"row", 1}, {"text", broken}}}), QString("a\nb\nc d"));

        // Across three: the tail of the first, the middle whole (scrolled
        // away, so taken from the history), the head of the last.
        const QStringList lines = backend.transcriptText({QVariantMap{{"row", 0}, {"text", "line"}},
                                                          QVariantMap{{"row", 1}, {"text", QVariant()}},
                                                          QVariantMap{{"row", 2}, {"text", "third"}}}).split('\n');
        QCOMPARE(lines.size(), 3);
        QVERIFY(lines.at(0).startsWith("[") && lines.at(0).endsWith("] Bob: line"));
        QVERIFY(lines.at(1).endsWith("] Bob: second one"));
        QVERIFY(lines.at(2).endsWith("] Bob: third"));
    }

    void conversationSearchReachesOldLines() {
        QTemporaryDir dir;
        FakeSecretStore secrets;
        {
            History history;
            QVERIFY(history.open(dir.filePath("data/accounts/alice@example.org/history.sqlite")));
            history.beginBatch();
            for (int i = 0; i < 400; ++i) {
                HistoryEntry entry;
                entry.peer = "bob@example.org";
                entry.body = i == 10 ? "A REUNIÃO foi adiada" : i == 390 ? "reuniao amanhã" : QString("line %1").arg(i);
                entry.stamp = QDateTime::fromMSecsSinceEpoch(1000LL * (i + 1), QTimeZone::UTC);
                history.add(entry);
            }
            history.commitBatch();
        }
        Backend backend(dir.filePath("config"), dir.filePath("data"), nullptr, &secrets);
        backend.setStatus("offline");
        backend.signIn("alice@example.org", "secret", "127.0.0.1:1", false);
        backend.openChat("bob@example.org");
        QCOMPARE(backend.messages()->rowCount(), 300);

        // Case and accents don't matter; oldest first.
        const QVariantList hits = backend.searchConversation("reunião");
        QCOMPARE(hits.size(), 2);

        // The newest is on screen already; the oldest comes in with the
        // lines after it.
        QVERIFY(backend.revealMessage(hits.last().toLongLong()) >= 0);
        const int row = backend.revealMessage(hits.first().toLongLong());
        QCOMPARE(row, 0);
        QCOMPARE(backend.messages()->data(backend.messages()->index(row), MessageModel::BodyRole).toString(),
                 QString("A REUNIÃO foi adiada"));
        QCOMPARE(backend.messages()->rowCount(), 390);
        QVERIFY(backend.searchConversation("  ").isEmpty());
    }

    void searchFiltersAreReadFromTheWords() {
        const QDate today(2026, 12, 30);
        const auto local = [](int y, int m, int d) {
            return QDateTime(QDate(y, m, d), QTime(0, 0), QTimeZone::LocalTime).toUTC();
        };
        SearchQuery q = SearchQuery::parse("reunião from:ana during:2026-12-25 has:file", today);
        QCOMPARE(q.text, QString("reunião"));
        QCOMPARE(q.from, QStringList{"ana"});
        QCOMPARE(q.after, local(2026, 12, 25));
        QCOMPARE(q.before, local(2026, 12, 26));
        QVERIFY(q.file);
        QVERIFY(!q.link);

        // In Portuguese, with a quoted name, a month and local dates.
        q = SearchQuery::parse("de:\"Ana Maria\" em:2026-11 tem:link", today);
        QVERIFY(q.text.isEmpty());
        QCOMPARE(q.from, QStringList{"Ana Maria"});
        QCOMPARE(q.after, local(2026, 11, 1));
        QCOMPARE(q.before, local(2026, 12, 1));
        QVERIFY(q.link);
        q = SearchQuery::parse("antes:25/12 depois:10/12/2026", today);
        QCOMPARE(q.before, local(2026, 12, 25));
        QCOMPARE(q.after, local(2026, 12, 11));
        q = SearchQuery::parse("on:ontem", today);
        QCOMPARE(q.after, local(2026, 12, 29));

        // What isn't a filter stays among the words: links, times, typos.
        q = SearchQuery::parse("às 12:30 em https://example.org de: during:amanhã has:foto", today);
        QCOMPARE(q.text, QString("às 12:30 em https://example.org de: during:amanhã has:foto"));
        QVERIFY(!q.hasFilters());
        QVERIFY(SearchQuery::parse("   ").isEmpty());
    }

    void conversationSearchTakesFiltersAndACalendar() {
        QTemporaryDir dir;
        FakeSecretStore secrets;
        const auto at = [](int day, int hour) {
            return QDateTime(QDate(2026, 12, day), QTime(hour, 0), QTimeZone::LocalTime).toUTC();
        };
        {
            History history;
            QVERIFY(history.open(dir.filePath("data/accounts/alice@example.org/history.sqlite")));
            auto add = [&](bool outgoing, const QString &body, const QDateTime &stamp, const QString &kind = "text") {
                HistoryEntry entry;
                entry.peer = "bob@example.org";
                entry.outgoing = outgoing;
                entry.body = body;
                entry.kind = kind;
                entry.stamp = stamp;
                history.add(entry);
            };
            add(false, "bom dia, reunião às 10", at(20, 9));
            add(true, "ok, reunião confirmada", at(20, 9).addSecs(60));
            add(false, "olha https://example.org/pauta", at(22, 14));
            add(false, "pauta.pdf", at(22, 15), "file");
            add(true, "a reunião foi ótima", at(25, 18));
        }
        Backend backend(dir.filePath("config"), dir.filePath("data"), nullptr, &secrets);
        backend.setStatus("offline");
        backend.signIn("alice@example.org", "secret", "127.0.0.1:1", false);
        backend.openChat("bob@example.org");
        const auto bodies = [&](const QString &search) {
            QStringList found;
            for (const QVariant &id : backend.searchConversation(search)) {
                const int row = backend.revealMessage(id.toLongLong());
                found << backend.messages()->data(backend.messages()->index(row), MessageModel::BodyRole).toString();
            }
            return found;
        };
        QCOMPARE(bodies("reuniao").size(), 3);
        // Who wrote it: them by name or address, us as "eu"/"me"/"You".
        QCOMPARE(bodies("reunião from:bob"), QStringList{"bom dia, reunião às 10"});
        QCOMPARE(bodies("reunião de:eu"), (QStringList{"ok, reunião confirmada", "a reunião foi ótima"}));
        // When.
        QCOMPARE(bodies("reunião em:2026-12-25"), QStringList{"a reunião foi ótima"});
        QCOMPARE(bodies("reunião antes:2026-12-21").size(), 2);
        QCOMPARE(bodies("depois:2026-12-21").size(), 3);
        // With a link, a file (by its name), or only filters.
        QCOMPARE(bodies("tem:link"), QStringList{"olha https://example.org/pauta"});
        QCOMPARE(bodies("has:file pauta"), QStringList{"pauta.pdf"});
        QCOMPARE(backend.searchWords("pauta has:file"), QString("pauta"));
        // Across all conversations too.
        QCOMPARE(backend.searchAll("reunião de:eu").size(), 2);

        // The calendar: the days with lines, and the first line of a day.
        QCOMPARE(backend.daysWithMessages(2026, 12), (QVariantList{20, 22, 25}));
        QVERIFY(backend.daysWithMessages(2026, 11).isEmpty());
        const qint64 first = backend.firstMessageFrom(2026, 12, 22);
        const int row = backend.revealMessage(first);
        QCOMPARE(backend.messages()->data(backend.messages()->index(row), MessageModel::BodyRole).toString(),
                 QString("olha https://example.org/pauta"));
        // A day without lines goes to the next one with some.
        QCOMPARE(backend.firstMessageFrom(2026, 12, 23),
                 backend.searchConversation("em:2026-12-25").first().toLongLong());
        QCOMPARE(backend.firstMessageFrom(2026, 12, 26), 0);
    }

    void pastedPicturesAndFilesAreOfferedToSend() {
        QTemporaryDir dir;
        FakeSecretStore secrets;
        Backend backend(dir.filePath("config"), dir.filePath("data"), nullptr, &secrets);
        backend.setStatus("offline");
        backend.signIn("alice@example.org", "secret", "127.0.0.1:1", false);
        QClipboard *clipboard = QGuiApplication::clipboard();

        // Files copied in a file manager.
        write(dir.filePath("video.mp4"), "x");
        auto *files = new QMimeData;
        files->setUrls({QUrl::fromLocalFile(dir.filePath("video.mp4")), QUrl::fromLocalFile(dir.filePath("gone.pdf"))});
        clipboard->setMimeData(files);
        QVariantMap content = backend.clipboardContent();
        QCOMPARE(content.value("kind").toString(), QString("files"));
        QCOMPARE(content.value("paths").toStringList(), QStringList{dir.filePath("video.mp4")});

        // A screenshot: saved as a PNG to send.
        QImage shot(30, 20, QImage::Format_RGB32);
        shot.fill(Qt::green);
        clipboard->setImage(shot);
        QCOMPARE(backend.clipboardContent().value("kind").toString(), QString("image"));
        const QString path = backend.savePastedImage();
        QVERIFY(path.endsWith(".png"));
        QCOMPARE(QImage(path).size(), QSize(30, 20));

        // Text stays text.
        clipboard->setText("just words");
        QVERIFY(backend.clipboardContent().isEmpty());
    }

    void filesCanBeSavedElsewhere() {
        QTemporaryDir dir;
        FakeSecretStore secrets;
        FakeFilePicker picker;
        Backend backend(dir.filePath("config"), dir.filePath("data"), &picker, &secrets);
        const QByteArray content(300000, 'z');
        write(dir.filePath("report.pdf"), content);
        QDir(dir.path()).mkpath("elsewhere");
        picker.saveTo = dir.filePath("elsewhere/copy.pdf");

        backend.saveFileAs(dir.filePath("report.pdf"), "report.pdf");
        QVERIFY(picker.lastTitle.contains("report.pdf"));
        QFile copy(picker.saveTo);
        QVERIFY(copy.open(QIODevice::ReadOnly));
        QCOMPARE(copy.readAll(), content);

        // Closing the dialog saves nothing; a file that's gone says so.
        picker.saveTo.clear();
        backend.saveFileAs(dir.filePath("report.pdf"), "report.pdf");
        backend.saveFileAs(dir.filePath("gone.pdf"), "gone.pdf");
        QVERIFY(backend.errorText().contains("gone.pdf"));
    }

    void historyMarksInterruptedTransfersAsFailed() {
        QTemporaryDir dir;
        History history;
        QVERIFY(history.open(dir.filePath("history.sqlite")));
        HistoryEntry file;
        file.peer = "bob@example.org";
        file.kind = "file";
        file.body = "a.zip";
        file.state = "active";
        history.add(file);
        HistoryEntry done = file;
        done.state = "done";
        history.add(done);

        history.failInterruptedTransfers();
        const auto entries = history.recent("bob@example.org", 10);
        QCOMPARE(entries.at(0).state, QString("failed"));
        QCOMPARE(entries.at(1).state, QString("done"));
    }

    void searchListsOnlinePeopleFirst() {
        ContactModel model;
        model.upsert("zoe@example.org", "Zoe");
        model.upsert("adam@example.org", "Adam");
        model.upsert("bea@example.org", {});
        // Without a search only open conversations show, and none is open.
        QCOMPARE(model.rowCount(), 0);
        model.setFilter("example");
        QCOMPARE(model.rowCount(), 3);
        QCOMPARE(model.jidAt(0), QString("adam@example.org"));

        model.setPresence("zoe@example.org", "away", "lunch");
        QCOMPARE(model.jidAt(0), QString("zoe@example.org"));
        QCOMPARE(model.data(model.index(0), ContactModel::StatusTextRole).toString(), QString("lunch"));
        QCOMPARE(model.data(model.index(2), ContactModel::NameRole).toString(), QString("bea"));

        model.setFilter("ad");
        QCOMPARE(model.rowCount(), 1);
        QCOMPARE(model.jidAt(0), QString("adam@example.org"));
    }

    void searchPutsSavedWhatsAppContactsFirst() {
        ContactModel model;
        model.setWhatsAppMode(true);
        // "~" marks a name the person chose, not one saved in the phone.
        model.upsert("5511960266647@s.whatsapp.net", "~Henrique");
        model.upsert("554488096437@s.whatsapp.net", "~Henrique Dias");
        model.upsert("5519991964951@s.whatsapp.net", "Henrique Arroyo");
        model.upsert("5519983622854@s.whatsapp.net", "Higor Henrique");
        model.upsert("553597250554@s.whatsapp.net", "~Luis Henrique");

        // Saved contacts first, even when an unsaved one matches as well.
        model.setFilter("henrique");
        QCOMPARE(model.rowCount(), 5);
        QCOMPARE(model.jidAt(0), QString("5519991964951@s.whatsapp.net"));
        QCOMPARE(model.jidAt(1), QString("5519983622854@s.whatsapp.net"));
        QVERIFY(model.data(model.index(2), ContactModel::NameRole).toString().startsWith("~"));

        // A name typed as it is still beats letters scattered in a saved one.
        model.upsert("5511900000001@s.whatsapp.net", "Hugo Ernesto Nunes");
        model.setFilter("hen");
        QCOMPARE(model.jidAt(model.rowCount() - 1), QString("5511900000001@s.whatsapp.net"));

        // The Contacts tab too: saved ones before the "~" names.
        model.setFilter({});
        model.setBrowsing(true);
        QCOMPARE(model.jidAt(0), QString("5519991964951@s.whatsapp.net"));
        QVERIFY(model.data(model.index(model.rowCount() - 1), ContactModel::NameRole).toString().startsWith("~"));
    }

    void whatsAppArchivedAndPinnedConversationsKeepTheirPlace() {
        ContactModel model;
        model.setWhatsAppMode(true);
        const QString ana = "5511900000001@s.whatsapp.net";
        const QString bia = "5511900000002@s.whatsapp.net";
        const QString caio = "5511900000003@s.whatsapp.net";
        const QString duda = "5511900000004@s.whatsapp.net";
        model.upsert(ana, "Ana");
        model.upsert(bia, "Bia");
        model.upsert(caio, "Caio");
        model.upsert(duda, "Duda");
        const QDateTime now = QDateTime::currentDateTimeUtc();
        model.setActivity(ana, now.addSecs(-40), "a", false);
        model.setActivity(bia, now.addSecs(-30), "b", false);
        model.setActivity(caio, now.addSecs(-20), "c", false);
        model.setActivity(duda, now.addSecs(-10), "d", false);
        QSignalSpy archivedCounts(&model, &ContactModel::archivedChanged);

        // Archived: out of the list, a new line or not.
        model.setArchived(caio, true);
        model.setActivity(caio, now, "again", false);
        model.addUnread(caio);
        QCOMPARE(model.rowCount(), 3);
        QCOMPARE(model.rowOf(caio), -1);
        QCOMPARE(model.archivedCount(), 1);
        QCOMPARE(model.archivedUnread(), 1);
        QVERIFY(archivedCounts.count() > 0);
        // Quiet, as WhatsApp keeps it: not in the unread total.
        model.addUnread(duda);
        QCOMPARE(model.totalUnread(), 1);

        // Pinned on top, the latest pin first, then the newest line.
        QCOMPARE(model.pinnedCount(), 0);
        model.setPinned(ana, 100);
        model.setPinned(bia, 200);
        QCOMPARE(model.pinnedCount(), 2);
        QVERIFY(model.isPinned(bia));
        QVERIFY(!model.isPinned(duda));
        QCOMPARE(model.jidAt(0), bia);
        QCOMPARE(model.jidAt(1), ana);
        QCOMPARE(model.jidAt(2), duda);
        QVERIFY(model.data(model.index(0), ContactModel::PinnedRole).toBool());
        QVERIFY(!model.data(model.index(2), ContactModel::PinnedRole).toBool());

        // The Archived list, in place of the others.
        model.setShowArchived(true);
        QCOMPARE(model.rowCount(), 1);
        QCOMPARE(model.jidAt(0), caio);
        // A search still finds everyone.
        model.setFilter("ana");
        QCOMPARE(model.jidAt(0), ana);
        model.setFilter({});
        model.setShowArchived(false);

        // Unarchived and unpinned, back by its newest line.
        model.setArchived(caio, false);
        model.setPinned(bia, 0);
        QCOMPARE(model.archivedCount(), 0);
        QCOMPARE(model.totalUnread(), 2);
        QCOMPARE(model.jidAt(0), ana);
        QCOMPARE(model.jidAt(1), caio);
    }

    void historyKeepsArchivedAndPinnedConversations() {
        QTemporaryDir dir;
        const QString path = dir.filePath("history.sqlite");
        {
            History history;
            QVERIFY(history.open(path));
            history.setArchived("ana@s.whatsapp.net", true);
            history.setPinned("bia@s.whatsapp.net", 1700000000);
            history.setPinned("caio@s.whatsapp.net", 1700000001);
            history.setPinned("caio@s.whatsapp.net", 0);
            history.setMuted("ana@s.whatsapp.net", true);
        }
        History history;
        QVERIFY(history.open(path));
        QCOMPARE(history.archivedChats(), QSet<QString>{"ana@s.whatsapp.net"});
        QCOMPARE(history.pinnedChats(), (QHash<QString, qint64>{{"bia@s.whatsapp.net", 1700000000}}));
        // Each flag on its own: archiving left the mute alone.
        QCOMPARE(history.mutedChats(), QSet<QString>{"ana@s.whatsapp.net"});
        history.setArchived("ana@s.whatsapp.net", false);
        QVERIFY(history.archivedChats().isEmpty());

        // A database from before the columns gets them.
        const QString old = dir.filePath("old.sqlite");
        {
            QSqlDatabase db = QSqlDatabase::addDatabase("QSQLITE", "old-history");
            db.setDatabaseName(old);
            QVERIFY(db.open());
            QSqlQuery query(db);
            QVERIFY(query.exec("CREATE TABLE chats (peer TEXT PRIMARY KEY, open INTEGER NOT NULL)"));
            QVERIFY(query.exec("INSERT INTO chats (peer, open) VALUES ('dora@s.whatsapp.net', 1)"));
            db.close();
        }
        QSqlDatabase::removeDatabase("old-history");
        History upgraded;
        QVERIFY2(upgraded.open(old), qPrintable(upgraded.errorString()));
        upgraded.setPinned("dora@s.whatsapp.net", 5);
        QCOMPARE(upgraded.pinnedChats().value("dora@s.whatsapp.net"), qint64(5));
        QVERIFY(upgraded.openChats().contains("dora@s.whatsapp.net"));
    }

    void openConversationsListNewestFirst() {
        ContactModel model;
        model.upsert("zoe@example.org", "Zoe");
        model.upsert("adam@example.org", "Adam");
        const QDateTime now = QDateTime::currentDateTimeUtc();
        model.setActivity("adam@example.org", now.addSecs(-60), "older", false);
        model.setActivity("zoe@example.org", now, "newer", true);
        QCOMPARE(model.rowCount(), 2);
        QCOMPARE(model.jidAt(0), QString("zoe@example.org"));
        QCOMPARE(model.data(model.index(0), ContactModel::LastMessageRole).toString(), QString("newer"));
        QVERIFY(model.data(model.index(0), ContactModel::LastOutgoingRole).toBool());

        // An older line arriving late doesn't push a conversation up.
        model.setActivity("adam@example.org", now.addSecs(-120), "oldest", false);
        QCOMPARE(model.jidAt(0), QString("zoe@example.org"));
        QCOMPARE(model.data(model.index(1), ContactModel::LastMessageRole).toString(), QString("older"));

        model.setOpen("zoe@example.org", false);
        QCOMPARE(model.rowCount(), 1);
    }

    void conversationsStayOpenOrClosed() {
        QTemporaryDir dir;
        FakeSecretStore secrets;
        {
            History history;
            QVERIFY(history.open(dir.filePath("data/accounts/alice@example.org/history.sqlite")));
            HistoryEntry old;
            old.peer = "bob@example.org";
            old.body = "from before";
            history.add(old);
        }
        Backend backend(dir.filePath("config"), dir.filePath("data"), nullptr, &secrets);
        backend.setStatus("offline");
        backend.signIn("alice@example.org", "secret", "127.0.0.1:1", false);
        // The first run opens the conversations that have history.
        QCOMPARE(backend.contacts()->rowCount(), 1);
        QCOMPARE(backend.contacts()->data(backend.contacts()->index(0), ContactModel::LastMessageRole).toString(),
                 QString("from before"));

        backend.closeConversation("bob@example.org");
        QCOMPARE(backend.contacts()->rowCount(), 0);

        // A message opens it again.
        QXmppMessage message("bob@example.org/phone", "alice@example.org", "hello again");
        message.setType(QXmppMessage::Chat);
        message.setId("o1");
        emit backend.client()->messageReceived(message);
        QCOMPARE(backend.contacts()->rowCount(), 1);
        QCOMPARE(backend.contacts()->data(backend.contacts()->index(0), ContactModel::LastMessageRole).toString(),
                 QString("hello again"));
        backend.closeConversation("bob@example.org");

        // Closed stays closed on the next start.
        Backend again(dir.filePath("config"), dir.filePath("data"), nullptr, &secrets);
        again.setStatus("offline");
        again.signIn("alice@example.org", "secret", "127.0.0.1:1", false);
        QCOMPARE(again.contacts()->rowCount(), 0);
        again.contacts()->setFilter("bob");
        QCOMPARE(again.contacts()->rowCount(), 1);
    }

    void browsingListsTheRosterByGroup() {
        ContactModel model;
        model.upsert("zoe@example.org", "Zoe");
        model.upsert("adam@example.org", "Adam");
        model.upsert("bea@example.org", "Bea");
        model.upsertRoom("team@rooms.example.org", "Team");
        model.setGroups("zoe@example.org", {"Work"});
        model.setGroups("bea@example.org", {"Family"});
        model.setActivity("adam@example.org", QDateTime::currentDateTimeUtc(), "hi", false);

        // Not browsing: only the open conversation.
        QCOMPARE(model.rowCount(), 1);

        // Browsing: rooms, then the groups in order, then people without one
        // (offline here, so shown as asked).
        model.setShowOffline(true);
        model.setBrowsing(true);
        QStringList order;
        for (int row = 0; row < model.rowCount(); ++row)
            order << model.jidAt(row);
        QCOMPARE(order, (QStringList{"team@rooms.example.org", "bea@example.org", "zoe@example.org", "adam@example.org"}));
        QCOMPARE(model.data(model.index(0), ContactModel::GroupRole).toString(), QString("#rooms"));
        QCOMPARE(model.data(model.index(3), ContactModel::GroupRole).toString(), QString());

        // A group's name finds its people.
        model.setFilter("work");
        QCOMPARE(model.rowCount(), 1);
        QCOMPARE(model.jidAt(0), QString("zoe@example.org"));
        QCOMPARE(model.allGroups(), (QStringList{"Family", "Work"}));
    }

    void theSidebarModeIsRemembered() {
        QTemporaryDir dir;
        FakeSecretStore secrets;
        {
            Backend backend(dir.filePath("config"), dir.filePath("data"), nullptr, &secrets);
            QVERIFY(!backend.showAllContacts());
            backend.setShowAllContacts(true);
            QVERIFY(backend.contacts()->browsing());
            QVERIFY(!backend.sidebarCollapsed());
            QSignalSpy collapsed(&backend, &Backend::sidebarCollapsedChanged);
            backend.setSidebarCollapsed(true);
            backend.setSidebarCollapsed(true);
            QCOMPARE(collapsed.count(), 1);
        }
        Backend again(dir.filePath("config"), dir.filePath("data"), nullptr, &secrets);
        QVERIFY(again.showAllContacts());
        QVERIFY(again.contacts()->browsing());
        QVERIFY(again.sidebarCollapsed());
    }

    void contactsCountUnread() {
        ContactModel model;
        model.upsert("bob@example.org", "Bob");
        QSignalSpy spy(&model, &ContactModel::totalUnreadChanged);
        model.addUnread("bob@example.org");
        model.addUnread("bob@example.org");
        QCOMPARE(model.totalUnread(), 2);
        model.clearUnread("bob@example.org");
        QCOMPARE(model.totalUnread(), 0);
        QCOMPARE(spy.count(), 3);
    }

    void messagesTrackTransferProgress() {
        MessageModel model;
        HistoryEntry entry;
        entry.id = 7;
        entry.kind = "file";
        entry.state = "offered";
        model.append(entry);
        model.setProgress(7, 0.5);
        QCOMPARE(model.data(model.index(0), MessageModel::ProgressRole).toDouble(), 0.5);
        model.updateFile(7, "done", "/tmp/x");
        QCOMPARE(model.data(model.index(0), MessageModel::StateRole).toString(), QString("done"));
        QCOMPARE(model.data(model.index(0), MessageModel::FilePathRole).toString(), QString("/tmp/x"));
    }

    void backendStartsSignedOutWithoutAnAccount() {
        QTemporaryDir dir;
        FakeSecretStore secrets;
        Backend backend(dir.filePath("config"), dir.filePath("data"), nullptr, &secrets);
        backend.start();
        QVERIFY(!backend.signedIn());
        QVERIFY(!backend.starting());
        QCOMPARE(backend.connectionState(), QString("offline"));
    }

    void backendRejectsAMalformedAddress() {
        QTemporaryDir dir;
        FakeSecretStore secrets;
        Backend backend(dir.filePath("config"), dir.filePath("data"), nullptr, &secrets);
        backend.signIn("not-an-address", "secret", {}, true);
        QVERIFY(!backend.signedIn());
        QVERIFY(!backend.errorText().isEmpty());
        QVERIFY(secrets.passwords.isEmpty());
    }

    void backendRemembersTheAccount() {
        QTemporaryDir dir;
        FakeSecretStore secrets;
        {
            Backend backend(dir.filePath("config"), dir.filePath("data"), nullptr, &secrets);
            backend.setStatus("offline");
            backend.signIn(" Alice@Example.org/laptop ", "secret", "127.0.0.1:1", true);
            QVERIFY(backend.signedIn());
            QCOMPARE(backend.jid(), QString("alice@example.org"));
            QCOMPARE(secrets.passwords.value("alice@example.org"), QString("secret"));
            backend.setStatus("offline");
        }
        QVERIFY(QFile::exists(dir.filePath("data/accounts/alice@example.org/history.sqlite")));

        Backend again(dir.filePath("config"), dir.filePath("data"), nullptr, &secrets);
        again.setStatus("offline");
        again.start();
        QVERIFY(again.signedIn());
        QCOMPARE(again.host(), QString("127.0.0.1:1"));

        again.signOut();
        QVERIFY(!again.signedIn());
        QVERIFY(secrets.passwords.isEmpty());
        // The address stays, so signing in again only needs the password.
        QCOMPARE(again.jid(), QString("alice@example.org"));
    }

    void backendOnlySendsFilesToSomeoneOnline() {
        QTemporaryDir dir;
        FakeSecretStore secrets;
        FakeFilePicker picker;
        Backend backend(dir.filePath("config"), dir.filePath("data"), &picker, &secrets);
        backend.setStatus("offline");
        backend.signIn("alice@example.org", "secret", "127.0.0.1:1", false);
        backend.openChat("bob@example.org");
        QCOMPARE(backend.currentChat(), QString("bob@example.org"));

        backend.chooseFileToSend("direct");
        QVERIFY(picker.lastTitle.contains("bob"));

        write(dir.filePath("a.txt"), "hello");
        emit picker.picked(dir.filePath("a.txt"));
        QVERIFY(backend.errorText().contains("bob"));
        QCOMPARE(backend.messages()->rowCount(), 0);
    }

    void backendListensForDirectTransfersOnAFixedPort() {
        QTemporaryDir dir;
        FakeSecretStore secrets;
        Backend backend(dir.filePath("config"), dir.filePath("data"), nullptr, &secrets);
        QVERIFY(backend.directTransferPort() != 0);

        // With the port taken, it still listens, on whatever port is free.
        Backend second(dir.filePath("config2"), dir.filePath("data2"), nullptr, &secrets);
        QVERIFY(second.directTransferPort() != 0);
        QVERIFY(second.directTransferPort() != backend.directTransferPort());
        if (backend.directTransferPort() != 28011)
            QSKIP("Port 28011 is in use on this machine");
    }

    void repeatedIdsFromARestartAreNotDropped() {
        QTemporaryDir dir;
        FakeSecretStore secrets;
        Backend backend(dir.filePath("config"), dir.filePath("data"), nullptr, &secrets);
        backend.setStatus("offline");
        backend.signIn("alice@example.org", "secret", "127.0.0.1:1", false);
        backend.openChat("jean@example.org");
        // QXmpp numbers ids per run: after Jean restarts, "qx23" again.
        auto incoming = [&](const QString &id, const QString &body, const QString &stanzaId = {}) {
            QXmppMessage message("jean@example.org/omajim", "alice@example.org", body);
            message.setType(QXmppMessage::Chat);
            message.setId(id);
            if (!stanzaId.isEmpty())
                message.setStanzaIds({QXmppStanzaId{stanzaId, "alice@example.org"}});
            emit backend.client()->messageReceived(message);
        };
        incoming("qx23", "oi", "a1");
        incoming("qx23", "tudo bem?", "a2");
        QCOMPARE(backend.messages()->rowCount(), 2);
        // The same message twice (live, then from the archive) still once.
        incoming("qx23", "tudo bem?", "a2");
        incoming("qx23", "tudo bem?");
        QCOMPARE(backend.messages()->rowCount(), 2);

        // Ours go out with an id of their own, not QXmpp's numbering.
        QVERIFY(backend.sendMessage("ok"));
        const auto *messages = backend.messages();
        const QString ours = messages->entry(messages->data(messages->index(2), MessageModel::IdRole).toLongLong()).xmppId;
        QVERIFY2(!ours.startsWith("qx") && ours.size() >= 32, qPrintable(ours));
    }

    void roomsAreCreatedWithAnAddressFromTheirName() {
        QTemporaryDir dir;
        FakeSecretStore secrets;
        Backend backend(dir.filePath("config"), dir.filePath("data"), nullptr, &secrets);
        // Letters without accents, digits, dashes.
        QCOMPARE(backend.roomAddressFor("Suporte TI"), QString("suporte-ti"));
        QCOMPARE(backend.roomAddressFor("  Ação Ágil — 2026!  "), QString("acao-agil-2026"));
        QCOMPARE(backend.roomAddressFor("devs.backend_01"), QString("devs.backend_01"));
        // Offline, or with no room service found, nothing is created.
        backend.setStatus("offline");
        backend.signIn("alice@example.org", "secret", "127.0.0.1:1", false);
        QVERIFY(!backend.createRoom({{"name", "Suporte"}, {"address", "suporte"}, {"access", "open"}, {"persistent", true}}));
        QVERIFY(!backend.errorText().isEmpty());
        // Not in a room: no people, no powers.
        QVERIFY(backend.roomParticipants().isEmpty());
        QVERIFY(backend.roomPowers().isEmpty());
    }

    void offlineMessagesWaitAndShowHowFarTheyGot() {
        QTemporaryDir dir;
        FakeSecretStore secrets;
        Backend backend(dir.filePath("config"), dir.filePath("data"), nullptr, &secrets);
        backend.setStatus("offline");
        backend.signIn("alice@example.org", "secret", "127.0.0.1:1", false);
        backend.openChat("bob@example.org");
        // Offline, it waits to go out (a clock), kept for the next connection.
        QVERIFY(backend.sendMessage("first"));
        QVERIFY(backend.sendMessage("second"));
        QVERIFY(backend.errorText().isEmpty());
        auto *messages = backend.messages();
        QCOMPARE(messages->rowCount(), 2);
        QCOMPARE(messages->data(messages->index(0), MessageModel::SendStateRole).toInt(), int(HistoryEntry::Pending));
        const QString firstId = messages->entry(messages->data(messages->index(0), MessageModel::IdRole).toLongLong()).xmppId;
        const QString secondId = messages->entry(messages->data(messages->index(1), MessageModel::IdRole).toLongLong()).xmppId;

        // Sent (as if the server took them), then their receipt, then read:
        // a read marker covers every one before it.
        History history;
        QVERIFY(history.open(dir.filePath("data/accounts/alice@example.org/history.sqlite")));
        QCOMPARE(history.pending().size(), 2);
        for (const HistoryEntry &entry : history.pending())
            history.setSendState(entry.id, HistoryEntry::Sent);
        QVERIFY(history.pending().isEmpty());
        backend.openChat("carol@example.org");
        backend.openChat("bob@example.org");
        QCOMPARE(messages->data(messages->index(1), MessageModel::SendStateRole).toInt(), int(HistoryEntry::Sent));

        QXmppMessage received("bob@example.org/pc", "alice@example.org");
        received.setType(QXmppMessage::Chat);
        received.setMarker(QXmppMessage::Received);
        received.setMarkerId(firstId);
        emit backend.client()->messageReceived(received);
        QCOMPARE(messages->data(messages->index(0), MessageModel::SendStateRole).toInt(), int(HistoryEntry::Delivered));
        QCOMPARE(messages->data(messages->index(1), MessageModel::SendStateRole).toInt(), int(HistoryEntry::Sent));

        QXmppMessage read("bob@example.org/pc", "alice@example.org");
        read.setType(QXmppMessage::Chat);
        read.setMarker(QXmppMessage::Displayed);
        read.setMarkerId(secondId);
        emit backend.client()->messageReceived(read);
        QCOMPARE(messages->data(messages->index(0), MessageModel::SendStateRole).toInt(), int(HistoryEntry::Read));
        QCOMPARE(messages->data(messages->index(1), MessageModel::SendStateRole).toInt(), int(HistoryEntry::Read));
        // Markers make no lines, and the history keeps the states.
        QCOMPARE(messages->rowCount(), 2);
        backend.openChat("carol@example.org");
        backend.openChat("bob@example.org");
        QCOMPARE(messages->data(messages->index(1), MessageModel::SendStateRole).toInt(), int(HistoryEntry::Read));

        // Telling them when we read theirs can be turned off.
        QVERIFY(backend.sendReadMarkers());
        backend.setSendReadMarkers(false);
        QVERIFY(!backend.sendReadMarkers());
    }

#ifdef Q_OS_LINUX
    void trayIconShowsNewMessagesFirst() {
        QTemporaryDir dir;
        FakeSecretStore secrets;
        Backend backend(dir.filePath("config"), dir.filePath("data"), nullptr, &secrets);
        Tray tray(&backend, nullptr, false);
        QCOMPARE(tray.iconName(), QString("omajim-status-offline"));

        QSignalSpy newIcon(&tray, &Tray::NewIcon);
        backend.contacts()->upsert("bob@example.org", "Bob");
        backend.contacts()->addUnread("bob@example.org");
        QCOMPARE(tray.state(), QString("message-new"));
        QCOMPARE(newIcon.count(), 1);

        // Alternates between message-new and the status while unread.
        QTRY_COMPARE_WITH_TIMEOUT(tray.state(), QString("offline"), 1500);
        QTRY_COMPARE_WITH_TIMEOUT(tray.state(), QString("message-new"), 1500);

        backend.contacts()->clearUnread("bob@example.org");
        QCOMPARE(tray.state(), QString("offline"));
    }

    void omarchyPluginInstallsOnceAndHidesTheTrayIcon() {
        QTemporaryDir dir;
        const OmarchyPlugin::Paths paths{dir.filePath("state"), dir.filePath("config"), dir.filePath("data/marker")};
        const QString plugin = paths.config + "/plugins/omajim.status";
        const QString shellJson = paths.config + "/shell.json";

        // Not Omarchy: nothing.
        OmarchyPlugin::install(paths, false);
        QVERIFY(!QDir(plugin).exists());

        QDir().mkpath(paths.state);
        QDir().mkpath(paths.config);
        auto writeJson = [&](const QByteArray &json) {
            QFile file(shellJson);
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write(json);
        };
        auto readJson = [&] {
            QFile file(shellJson);
            file.open(QIODevice::ReadOnly);
            return QJsonDocument::fromJson(file.readAll()).object();
        };
        writeJson(R"({"bar": {"layout": {"right": [{"id": "omarchy.tray", "pinned": ["io.github.higorhgon.Omajim"]}]}}})");
        OmarchyPlugin::install(paths, false);
        QVERIFY(QFile::exists(plugin + "/BarWidget.qml"));
        QVERIFY(QFile::exists(plugin + "/manifest.json"));
        QVERIFY(QFile::exists(paths.marker));
        QJsonObject layout = readJson()["bar"].toObject()["layout"].toObject();
        QCOMPARE(layout["tray"].toArray().first().toObject()["id"].toString(), QString("omajim.status"));
        QJsonObject tray = layout["right"].toArray().first().toObject();
        QCOMPARE(tray["hidden"].toArray(), QJsonArray{"io.github.higorhgon.Omajim"});
        QVERIFY(tray["pinned"].toArray().isEmpty());

        // An old copy is brought up to date; a widget the user placed
        // themselves still gets the tray icon hidden.
        QFile old(plugin + "/BarWidget.qml");
        QVERIFY(old.open(QIODevice::WriteOnly));
        old.write("old");
        old.close();
        writeJson(R"({"bar": {"layout": {"right": [{"id": "omarchy.tray"}, {"id": "omajim.status"}]}}})");
        OmarchyPlugin::install(paths, false);
        QVERIFY(old.open(QIODevice::ReadOnly));
        QVERIFY(old.readAll().contains("takeStatus"));
        old.close();
        layout = readJson()["bar"].toObject()["layout"].toObject();
        QVERIFY(!layout.contains("tray"));
        QCOMPARE(layout["right"].toArray().first().toObject()["hidden"].toArray(),
                 QJsonArray{"io.github.higorhgon.Omajim"});

        // Removed by the user: stays removed.
        QDir(plugin).removeRecursively();
        OmarchyPlugin::install(paths, false);
        QVERIFY(!QDir(plugin).exists());
    }

    void rosterHidesOfflineAndLongGonePeople() {
        ContactModel model;
        const QDateTime now = QDateTime(QDate(2026, 12, 3), QTime(12, 0), QTimeZone::UTC);
        model.setNow(now);
        model.upsert("ana@x", "Ana");
        model.upsert("bia@x", "Bia");
        model.upsert("old@x", "Old");
        model.upsertRoom("room@conf.x", "Room");
        model.setSeen("ana@x", now);
        model.setSeen("bia@x", now.addDays(-3));
        // Disabled on the server: never around since.
        model.setSeen("old@x", now.addDays(-45));
        model.setPresence("ana@x", "online", {});
        model.setBrowsing(true);
        auto rows = [&] {
            QStringList list;
            for (int i = 0; i < model.rowCount(); ++i)
                list << model.jidAt(i);
            list.sort();
            return list;
        };
        // Off by default, as Pidgin: only who's around, and rooms.
        QVERIFY(!model.showOffline());
        QCOMPARE(rows(), (QStringList{"ana@x", "room@conf.x"}));
        // Shown offline, the long gone still stay out, from a search too.
        model.setShowOffline(true);
        QCOMPARE(rows(), (QStringList{"ana@x", "bia@x", "room@conf.x"}));
        model.setFilter("old");
        QCOMPARE(model.rowCount(), 0);
        model.setFilter({});
        // Back online, or a conversation with them open, brings them back.
        model.setPresence("old@x", "away", {});
        QVERIFY(rows().contains("old@x"));
        model.setPresence("old@x", "offline", {});
        QVERIFY(!rows().contains("old@x"));
        model.setOpen("old@x", true);
        model.setBrowsing(false);
        QVERIFY(rows().contains("old@x"));
        // A message they sent lately counts as being around.
        model.upsert("talk@x", "Talk");
        model.setSeen("talk@x", now.addDays(-60));
        model.setActivity("talk@x", now.addDays(-2), "oi", false);
        model.setOpen("talk@x", false);
        QVERIFY(!model.isInactive(model.contact("talk@x")));
        model.setSeen("talk@x", now.addDays(-50));
        QVERIFY(!model.isInactive(model.contact("talk@x")));
    }

    void trayIconColorCanBePicked() {
        QTemporaryDir dir;
        FakeSecretStore secrets;
        Backend backend(dir.filePath("config"), dir.filePath("data"), nullptr, &secrets);
        const QString settings = dir.filePath("omajim.conf");
        {
            Tray tray(&backend, nullptr, false);
            tray.setSettingsFile(settings);
            QCOMPARE(tray.iconColor(), QString("auto"));
            QCOMPARE(tray.iconName(), QString("omajim-status-offline"));
            QSignalSpy newIcon(&tray, &Tray::NewIcon);
            tray.setIconColor("dark");
            QCOMPARE(tray.iconName(), QString("omajim-light-status-offline"));
            QCOMPARE(newIcon.count(), 1);
            tray.setIconColor("purple");
            QCOMPARE(tray.iconColor(), QString("dark"));
        }
        // Kept for the next start.
        Tray reopened(&backend, nullptr, false);
        reopened.setSettingsFile(settings);
        QCOMPARE(reopened.iconColor(), QString("dark"));
        reopened.setIconColor("white");
        QCOMPARE(reopened.iconName(), QString("omajim-status-offline"));
    }

    void trayReadsTheXfcePanelsColor() {
        auto panel = [](const QByteArray &settings) {
            return QByteArray(R"(<?xml version="1.0" encoding="UTF-8"?>
<channel name="xfce4-panel" version="1.0">
  <property name="panels" type="array">
    <value type="int" value="1"/>
    <property name="panel-1" type="empty">
      <property name="position" type="string" value="p=6;x=0;y=0"/>
)") + settings + R"(
    </property>
  </property>
</channel>)";
        };
        // Xubuntu: a dark panel under the light Greybird.
        QCOMPARE(Tray::xfcePanelIsLight(panel(R"(<property name="dark-mode" type="bool" value="true"/>)")), false);
        // Off only means following the theme.
        QVERIFY(!Tray::xfcePanelIsLight(panel(R"(<property name="dark-mode" type="bool" value="false"/>)")).has_value());
        // A color of its own wins over dark mode.
        QCOMPARE(Tray::xfcePanelIsLight(panel(R"(<property name="dark-mode" type="bool" value="true"/>
      <property name="background-style" type="uint" value="1"/>
      <property name="background-rgba" type="array">
        <value type="double" value="0.95"/><value type="double" value="0.95"/>
        <value type="double" value="0.95"/><value type="double" value="1"/>
      </property>)")), true);
        // Following the theme: no answer (white, on Xfce).
        QVERIFY(!Tray::xfcePanelIsLight(panel({})).has_value());
        // As on the colleague's Xubuntu: dark mode off, the theme's background.
        QVERIFY(!Tray::xfcePanelIsLight(R"(<channel name="xfce4-panel"><property name="panels" type="array">
  <property name="dark-mode" type="bool" value="false"/>
  <property name="panel-1" type="empty"><property name="background-style" type="uint" value="0"/></property>
  <property name="panel-2" type="empty"><property name="background-style" type="uint" value="0"/></property>
</property></channel>)").has_value());
        // Dark mode said once for every panel.
        QCOMPARE(Tray::xfcePanelIsLight(R"(<channel name="xfce4-panel"><property name="panels" type="array">
  <property name="dark-mode" type="bool" value="true"/>
  <property name="panel-1" type="empty"><property name="size" type="uint" value="24"/></property>
</property></channel>)"), false);
        QVERIFY(!Tray::xfcePanelIsLight("not xml").has_value());
    }

    void trayMenuSetsTheStatus() {
        QTemporaryDir dir;
        FakeSecretStore secrets;
        Backend backend(dir.filePath("config"), dir.filePath("data"), nullptr, &secrets);
        backend.setStatus("offline");
        backend.signIn("alice@example.org", "secret", "127.0.0.1:1", false);
        backend.setStatus("offline");
        TrayMenu menu(&backend);

        DBusMenuLayoutItem layout;
        menu.GetLayout(0, -1, {}, layout);
        QCOMPARE(layout.children.size(), 4);
        const DBusMenuLayoutItem status = layout.children.at(1);
        QCOMPARE(status.properties.value("children-display").toString(), QString("submenu"));
        QCOMPARE(status.children.size(), 6);
        QCOMPARE(status.children.last().properties.value("toggle-state").toInt(), 1);

        // Only the top level, when asked for depth 0.
        menu.GetLayout(0, 0, {}, layout);
        QVERIFY(layout.children.isEmpty());

        // A status picked there is for every account: it's asked for.
        QSignalSpy picked(&menu, &TrayMenu::statusRequested);
        menu.Event(14, "clicked", QDBusVariant(0), 0);
        QCOMPARE(picked.count(), 1);
        QCOMPARE(picked.first().first().toString(), QString("dnd"));
        QVERIFY(picked.first().at(1).toString().isEmpty());

        // The custom statuses kept come after a line, and carry their message.
        QSettings(dir.filePath("config/omajim.conf"), QSettings::IniFormat)
            .setValue("status/custom", QStringList{"dnd:Em reunião"});
        menu.GetLayout(0, -1, {}, layout);
        const DBusMenuLayoutItem withCustom = layout.children.at(1);
        QCOMPARE(withCustom.children.size(), 8);
        QCOMPARE(withCustom.children.at(6).properties.value("type").toString(), QString("separator"));
        QVERIFY(withCustom.children.at(7).properties.value("label").toString().startsWith("Em reunião"));
        menu.Event(withCustom.children.at(7).id, "clicked", QDBusVariant(0), 0);
        QCOMPARE(picked.count(), 2);
        QCOMPARE(picked.last().at(0).toString(), QString("dnd"));
        QCOMPARE(picked.last().at(1).toString(), QString("Em reunião"));

        QSignalSpy quit(&menu, &TrayMenu::quitRequested);
        QVERIFY(menu.EventGroup({DBusMenuEvent{4, "clicked", QDBusVariant(0), 0}}).isEmpty());
        QCOMPARE(quit.count(), 1);
        QCOMPARE(menu.EventGroup({DBusMenuEvent{99, "clicked", QDBusVariant(0), 0}}), QList<int>{99});
    }

#endif

    void quickReactionsAreChosenInThePreferences() {
        QTemporaryDir dir;
        const QString settings = dir.filePath("config/omajim.conf");
        {
            EmojiCatalog catalog(settings, QFINDTESTDATA("../src/emoji.tsv"));
            QCOMPARE(catalog.quickReactions(), EmojiCatalog::defaultQuickReactions());
            // No repeats or blanks, and no more than the limit.
            catalog.setQuickReactions({"🔥", " ", "🔥", "👀", "1", "2", "3", "4", "5", "6", "7"});
            QCOMPARE(catalog.quickReactions(), (QStringList{"🔥", "👀", "1", "2", "3", "4", "5", "6"}));
        }
        {
            // Kept for the next start; none means the default ones.
            EmojiCatalog catalog(settings, QFINDTESTDATA("../src/emoji.tsv"));
            QCOMPARE(catalog.quickReactions().first(), QString("🔥"));
            catalog.setQuickReactions({});
            QCOMPARE(catalog.quickReactions(), EmojiCatalog::defaultQuickReactions());
        }

        // The preferences show them, change one, and keep it on Save.
        FakeSecretStore secrets;
        Backend backend(dir.filePath("config"), dir.filePath("data"), nullptr, &secrets);
        Theme theme({}, nullptr, {}, settings);
        Translator translator;
        EmojiCatalog emojis(settings, QFINDTESTDATA("../src/emoji.tsv"));
        QQmlEngine engine;
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.rootContext()->setContextProperty("emojis", &emojis);
        const QString srcDir = QFINDTESTDATA("../src");
        QVERIFY(!srcDir.isEmpty());
        QQmlComponent component(&engine);
        component.setData(R"(
import QtQuick
import QtQuick.Controls
ApplicationWindow {
    width: 700; height: 900; visible: true
    QtObject { id: updater; property bool supported: false; property bool enabled: false }
    QtObject { id: tray; property bool available: false; property var iconColor }
    PreferencesDialog { objectName: "preferences" }
}
)", QUrl::fromLocalFile(srcDir + QStringLiteral("/TestHost.qml")));
        std::unique_ptr<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.get());
        QVERIFY(QTest::qWaitForWindowExposed(window));
        QObject *dialog = root->findChild<QObject *>("preferences");
        QVERIFY(dialog);
        QMetaObject::invokeMethod(dialog, "open");
        QTRY_VERIFY(dialog->property("opened").toBool());
        QCOMPARE(dialog->property("quickDraft").toStringList(), EmojiCatalog::defaultQuickReactions());
        auto *flow = root->findChild<QQuickItem *>("quickReactions");
        QVERIFY(flow);
        // Six emoji, the Repeater and the add button.
        QTRY_COMPARE(flow->childItems().size(), 8);

        // One already there trades places; a new one goes at the end.
        QMetaObject::invokeMethod(dialog, "setQuick", Q_ARG(QVariant, 0), Q_ARG(QVariant, QStringLiteral("😂")));
        QCOMPARE(dialog->property("quickDraft").toStringList().mid(0, 3), (QStringList{"😂", "❤️", "👍"}));
        QMetaObject::invokeMethod(dialog, "setQuick", Q_ARG(QVariant, -1), Q_ARG(QVariant, QStringLiteral("🔥")));
        QMetaObject::invokeMethod(dialog, "removeQuick", Q_ARG(QVariant, 1));
        QMetaObject::invokeMethod(dialog, "accept");
        QCOMPARE(emojis.quickReactions(), (QStringList{"😂", "👍", "😮", "😢", "🙏", "🔥"}));
    }

    void emojiCatalogFindsTonesAndRemembers() {
        QTemporaryDir dir;
        const QString settings = dir.filePath("omajim.conf");
        EmojiCatalog catalog(settings, QFINDTESTDATA("../src/emoji.tsv"));
        auto emojis = [](const QVariantList &items) {
            QStringList list;
            for (const QVariant &item : items)
                list << item.toMap().value("emoji").toString();
            return list;
        };

        // Every section has emoji; the first starts with the smileys.
        for (int section = 0; section < EmojiCatalog::sectionCount; ++section)
            QVERIFY(!catalog.section(section).isEmpty());
        QCOMPARE(emojis(catalog.section(0)).first(), QString::fromUtf8("😀"));

        // Found in Portuguese without accents, and in English.
        QVERIFY(emojis(catalog.search("coracao vermelho")).contains(QString::fromUtf8("❤️")));
        QCOMPARE(emojis(catalog.search("thumbs up")).first(), QString::fromUtf8("👍"));
        QVERIFY(catalog.search("nada-disso-existe").isEmpty());

        // A hand takes five tones, found again from any of them; a face none.
        const QStringList tones = catalog.tones(QString::fromUtf8("👍"));
        QCOMPARE(tones.size(), 5);
        QCOMPARE(tones.first(), QString::fromUtf8("👍🏻"));
        QCOMPARE(catalog.tones(tones.last()), tones);
        QVERIFY(catalog.tones(QString::fromUtf8("😀")).isEmpty());
        // Where the tone replaces the presentation selector, the plain one keeps it.
        QCOMPARE(catalog.tones(QString::fromUtf8("✌️")).first(), QString::fromUtf8("✌🏻"));

        // The last used first, with its tone, and kept for the next run.
        catalog.use(QString::fromUtf8("😀"));
        catalog.use(tones.at(2));
        catalog.use(QString::fromUtf8("😀"));
        QCOMPARE(emojis(catalog.recent()), (QStringList{QString::fromUtf8("😀"), tones.at(2)}));
        EmojiCatalog again(settings, QFINDTESTDATA("../src/emoji.tsv"));
        QCOMPARE(emojis(again.recent()), emojis(catalog.recent()));
    }

    void linkHintsLabelWhatCanBeClickedAndClickIt() {
        LinkHints hints;
        QCOMPARE(hints.labels(3), (QStringList{"s", "a", "d"}));
        // More than the home row: all two letters, so none starts another.
        const QStringList many = hints.labels(20);
        QCOMPARE(many.size(), 20);
        QCOMPARE(QSet<QString>(many.begin(), many.end()).size(), 20);
        for (const QString &label : many)
            QCOMPARE(label.size(), 2);

        QQmlEngine engine;
        QQmlComponent component(&engine);
        component.setData(R"(
import QtQuick
import QtQuick.Controls
Window {
    width: 300; height: 200; visible: true
    property int clicks: 0
    property int taps: 0
    Button { objectName: "button"; width: 100; height: 40; onClicked: clicks++ }
    Rectangle { objectName: "tap"; y: 50; width: 100; height: 40; TapHandler { onTapped: taps++ } }
    TextField { objectName: "field"; y: 100; width: 100 }
    // Neither hidden, nor out of the window, nor a mouse area that only drags.
    Button { y: 150; width: 100; height: 40; visible: false }
    Rectangle { y: 250; width: 100; height: 40; TapHandler {} }
    MouseArea { x: 150; width: 100; height: 100 }
    TextEdit { x: 150; y: 150; readOnly: true; text: "plain" }
}
)", QUrl());
        std::unique_ptr<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.get());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));

        const QVariantList found = hints.targets(window);
        QStringList names;
        for (const QVariant &target : found)
            names.append(target.toMap().value("item").value<QObject *>()->objectName());
        QCOMPARE(names, (QStringList{"button", "tap", "field"}));
        auto item = [&](int i) { return qobject_cast<QQuickItem *>(found.at(i).toMap().value("item").value<QObject *>()); };
        QCOMPARE(found.at(2).toMap().value("y").toReal(), 100.0);

        hints.click(item(0));
        QCOMPARE(root->property("clicks").toInt(), 1);
        hints.click(item(1));
        QCOMPARE(root->property("taps").toInt(), 1);
        hints.click(item(2));
        QVERIFY(item(2)->hasFocus());
    }

    void historySearchAllFindsAcrossConversations() {
        QTemporaryDir dir;
        History history;
        QVERIFY(history.open(dir.filePath("history.sqlite")));
        const QDateTime t1 = QDateTime::fromString("2026-01-01T10:00:00Z", Qt::ISODate);
        const QDateTime t2 = QDateTime::fromString("2026-01-02T11:00:00Z", Qt::ISODate);
        const QDateTime t3 = QDateTime::fromString("2026-01-03T12:00:00Z", Qt::ISODate);

        HistoryEntry e1;
        e1.peer = "ana@example.org";
        e1.body = "Olá João, tudo bem?";
        e1.stamp = t1;
        history.add(e1);

        HistoryEntry e2;
        e2.peer = "bob@example.org";
        e2.body = "Nada relacionado";
        e2.stamp = t2;
        history.add(e2);

        HistoryEntry e3;
        e3.peer = "sala@conference.example.org";
        e3.sender = "Carlos";
        e3.body = "Avisem o joao sobre a reunião";
        e3.stamp = t3;
        history.add(e3);

        const auto hits = history.searchAll("JOAO");
        QCOMPARE(hits.size(), 2);
        // Newest first.
        QCOMPARE(hits.at(0).peer, QString("sala@conference.example.org"));
        QCOMPARE(hits.at(0).sender, QString("Carlos"));
        QCOMPARE(hits.at(1).peer, QString("ana@example.org"));
        QCOMPARE(history.searchAll("joao", 1).size(), 1);
        QVERIFY(history.searchAll("   ").isEmpty());
    }

    void unreadCountsPersistInHistory() {
        QTemporaryDir dir;
        const QString path = dir.filePath("history.sqlite");
        {
            History history;
            QVERIFY(history.open(path));
            history.setChatOpen("bob@example.org", true);
            history.setUnread("bob@example.org", 3);
            history.setUnread("ana@example.org", 1);
            // Toggling open keeps unread intact.
            history.setChatOpen("bob@example.org", true);
            // Clearing an unknown peer must not create an open chat.
            history.setUnread("ghost@example.org", 0);
            QVERIFY(!history.isKnownChat("ghost@example.org"));
        }
        {
            History reopened;
            QVERIFY(reopened.open(path));
            const auto counts = reopened.unreadCounts();
            QCOMPARE(counts.size(), 2);
            QCOMPARE(counts.value("bob@example.org"), 3);
            QCOMPARE(counts.value("ana@example.org"), 1);

            reopened.setUnread("bob@example.org", 0);
            QCOMPARE(reopened.unreadCounts().size(), 1);
            QVERIFY(!reopened.unreadCounts().contains("bob@example.org"));
        }
    }

    void unreadCountsSurviveRestart() {
        QTemporaryDir dir;
        FakeSecretStore secrets;
        {
            Backend backend(dir.filePath("config"), dir.filePath("data"), nullptr, &secrets);
            backend.setStatus("offline");
            backend.signIn("alice@example.org", "secret", "127.0.0.1:1", true);
            QVERIFY(backend.signedIn());
        }
        {
            History history;
            QVERIFY(history.open(dir.filePath("data/accounts/alice@example.org/history.sqlite")));
            HistoryEntry entry;
            entry.peer = "bob@example.org";
            entry.body = "oi, viu isso?";
            entry.stamp = QDateTime::fromString("2026-12-07T10:00:00Z", Qt::ISODate);
            history.add(entry);
            history.setChatOpen("bob@example.org", true);
            history.setUnread("bob@example.org", 2);
        }
        {
            Backend restarted(dir.filePath("config"), dir.filePath("data"), nullptr, &secrets);
            restarted.setStatus("offline");
            restarted.start();
            QCOMPARE(restarted.contacts()->totalUnread(), 2);
            QCOMPARE(restarted.contacts()->contact("bob@example.org").unread, 2);
            QVERIFY(restarted.contacts()->isOpen("bob@example.org"));

            // Reading the conversation clears the persisted unread count.
            restarted.setWindowActive(true);
            restarted.openChat("bob@example.org");
            QCOMPARE(restarted.contacts()->totalUnread(), 0);
        }
        {
            Backend afterRead(dir.filePath("config"), dir.filePath("data"), nullptr, &secrets);
            afterRead.setStatus("offline");
            afterRead.start();
            QCOMPARE(afterRead.contacts()->totalUnread(), 0);
            QCOMPARE(afterRead.contacts()->contact("bob@example.org").unread, 0);
        }
    }

    void backgroundAccountAlertsAndDefersReadUntilSelected() {
        QTemporaryDir dir;
        FakeSecretStore secrets;
        secrets.passwords.insert("alice@example.org", "secret");
        secrets.passwords.insert("carol@example.org", "other");
        {
            QSettings settings(dir.filePath("config/omajim.conf"), QSettings::IniFormat);
            settings.setValue("accounts/list", QStringList{"alice@example.org", "carol@example.org"});
            settings.setValue("account/jid", "alice@example.org");
            settings.setValue("hosts/alice@example.org", "127.0.0.1:1");
            settings.setValue("hosts/carol@example.org", "127.0.0.1:2");
            settings.setValue("account/status", "offline");
        }

        Accounts accounts(dir.filePath("config"), dir.filePath("data"), nullptr, &secrets);
        accounts.start();
        QCOMPARE(accounts.backends().size(), 2);
        Backend *alice = accounts.backends().at(0);
        Backend *carol = accounts.backends().at(1);

        // Only the account on screen should be marked windowActive.
        QVERIFY(alice->windowActive());
        QVERIFY(!carol->windowActive());

        // Open a conversation on Alice, then switch to Carol.
        alice->openChat("bob@example.org");
        QCOMPARE(alice->currentChat(), QString("bob@example.org"));
        accounts.select("carol@example.org");
        QVERIFY(!alice->windowActive());
        QVERIFY(carol->windowActive());

        // While Carol is on screen, a message to Alice's selected chat must count
        // as unread, alert, and NOT steal focus even with openOnMessage enabled.
        alice->setOpenOnMessage(true);
        QSignalSpy alerts(&accounts, &Accounts::messageAlerted);
        QSignalSpy raises(&accounts, &Accounts::raiseRequested);
        QXmppMessage incoming("bob@example.org/phone", "alice@example.org", "oi alice");
        incoming.setType(QXmppMessage::Chat);
        incoming.setId("bg-1");
        incoming.setMarkable(true);
        emit alice->client()->messageReceived(incoming);

        QCOMPARE(alice->contacts()->contact("bob@example.org").unread, 1);
        QCOMPARE(accounts.totalUnread(), 1);
        QCOMPARE(alerts.count(), 1);
        QCOMPARE(raises.count(), 0);
        QCOMPARE(accounts.current(), carol);

        // Switching back to Alice while the window is active marks the open chat read.
        accounts.select("alice@example.org");
        QVERIFY(alice->windowActive());
        QVERIFY(!carol->windowActive());
        QCOMPARE(alice->contacts()->contact("bob@example.org").unread, 0);
        QCOMPARE(accounts.totalUnread(), 0);

        // The reverse direction: Carol has a selected chat, user switches to Alice,
        // and when the window itself is unfocused, openOnMessage DOES raise and switch.
        accounts.select("carol@example.org");
        carol->openChat("dave@example.org");
        accounts.select("alice@example.org");
        QVERIFY(alice->windowActive());
        QVERIFY(!carol->windowActive());

        accounts.setWindowActive(false);
        QVERIFY(!alice->windowActive());
        QVERIFY(!carol->windowActive());

        QXmppMessage forCarol("dave@example.org/pc", "carol@example.org", "oi carol");
        forCarol.setType(QXmppMessage::Chat);
        forCarol.setId("bg-2");
        emit carol->client()->messageReceived(forCarol);

        QCOMPARE(carol->contacts()->contact("dave@example.org").unread, 1);
        QCOMPARE(alerts.count(), 2);
        QCOMPARE(raises.count(), 1);
        QCOMPARE(accounts.current(), carol);
        // Window is still inactive, so unread stays until the window actually activates.
        QVERIFY(!carol->windowActive());
        QCOMPARE(carol->contacts()->contact("dave@example.org").unread, 1);

        accounts.setWindowActive(true);
        QVERIFY(carol->windowActive());
        QVERIFY(!alice->windowActive());
        QCOMPARE(carol->contacts()->contact("dave@example.org").unread, 0);
    }

    void contactSearchFilterStaysSyncedAcrossAccounts() {
        QTemporaryDir dir;
        FakeSecretStore secrets;
        secrets.passwords.insert("alice@example.org", "secret");
        secrets.passwords.insert("carol@example.org", "other");
        {
            QSettings settings(dir.filePath("config/omajim.conf"), QSettings::IniFormat);
            settings.setValue("accounts/list", QStringList{"alice@example.org", "carol@example.org"});
            settings.setValue("account/jid", "alice@example.org");
            settings.setValue("hosts/alice@example.org", "127.0.0.1:1");
            settings.setValue("hosts/carol@example.org", "127.0.0.1:2");
            settings.setValue("account/status", "offline");
        }

        Accounts accounts(dir.filePath("config"), dir.filePath("data"), nullptr, &secrets);
        accounts.start();
        Backend *alice = accounts.backends().at(0);
        Backend *carol = accounts.backends().at(1);
        alice->contacts()->upsert("joao@example.org", "João");
        alice->contacts()->upsert("maria@example.org", "Maria");
        carol->contacts()->upsert("pedro@example.org", "Pedro");
        carol->contacts()->upsert("paula@example.org", "Paula");

        Theme theme({}, nullptr, {}, dir.filePath("config/omajim.conf"));
        Translator translator;
        QQmlEngine engine;
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("accounts", &accounts);
        engine.rootContext()->setContextProperty("backend", accounts.current());
        QObject::connect(&accounts, &Accounts::currentChanged, &engine,
                         [&] { engine.rootContext()->setContextProperty("backend", accounts.current()); });

        const QString srcDir = QFINDTESTDATA("../src");
        QVERIFY(!srcDir.isEmpty());
        QQmlComponent component(&engine);
        component.setData(R"(
import QtQuick
Item {
    id: win
    width: 400; height: 600
    readonly property bool compact: false
    readonly property string ownPresence: "offline"
    function presenceLabel(p) { return p }
    ContactPane { id: pane; anchors.fill: parent }
}
)", QUrl::fromLocalFile(srcDir + QStringLiteral("/TestHost.qml")));
        std::unique_ptr<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        QObject *searchField = root->findChild<QObject *>(QStringLiteral("searchField"));
        QVERIFY(searchField);

        // Filter contacts on Alice.
        searchField->setProperty("text", QStringLiteral("joao"));
        QCOMPARE(alice->contacts()->filter(), QStringLiteral("joao"));
        QCOMPARE(alice->contacts()->rowCount(), 1);

        // Switching to Carol must show Carol's own (empty) filter without leaking Alice's.
        accounts.select("carol@example.org");
        QCOMPARE(searchField->property("text").toString(), QString());
        QCOMPARE(carol->contacts()->filter(), QString());

        // Filtering and clearing on Carol must not desync Alice.
        searchField->setProperty("text", QStringLiteral("pedro"));
        QCOMPARE(carol->contacts()->filter(), QStringLiteral("pedro"));
        QCOMPARE(carol->contacts()->rowCount(), 1);
        searchField->setProperty("text", QString());
        QCOMPARE(carol->contacts()->filter(), QString());

        // Switching back to Alice restores Alice's active filter in the search field so
        // the input and filtered list always match, and clearing it unfilters Alice.
        accounts.select("alice@example.org");
        QCOMPARE(searchField->property("text").toString(), QStringLiteral("joao"));
        QCOMPARE(alice->contacts()->filter(), QStringLiteral("joao"));
        searchField->setProperty("text", QString());
        QCOMPARE(alice->contacts()->filter(), QString());
    }

    // The full-window viewer: Esc and a click on the backdrop close it, and
    // f puts hints on its own buttons (the window's shortcuts are blocked
    // while it is open).
    void mediaViewerClosesAndTakesLinkHints() {
        QTemporaryDir dir;
        FakeSecretStore secrets;
        secrets.passwords.insert("alice@example.org", "secret");
        {
            QSettings settings(dir.filePath("config/omajim.conf"), QSettings::IniFormat);
            settings.setValue("accounts/list", QStringList{"alice@example.org"});
            settings.setValue("account/jid", "alice@example.org");
            settings.setValue("hosts/alice@example.org", "127.0.0.1:1");
            settings.setValue("account/status", "offline");
        }
        const QString picture = dir.filePath("foto.png");
        QImage image(400, 200, QImage::Format_RGB32);
        image.fill(Qt::red);
        QVERIFY(image.save(picture));
        {
            History history;
            QDir().mkpath(dir.filePath("data/accounts/alice@example.org"));
            QVERIFY(history.open(dir.filePath("data/accounts/alice@example.org/history.sqlite")));
            HistoryEntry entry;
            entry.peer = "bob@example.org";
            entry.kind = "file";
            entry.body = "foto.png";
            entry.state = "done";
            entry.filePath = picture;
            entry.stamp = QDateTime::currentDateTimeUtc();
            history.add(entry);
        }
        Accounts accounts(dir.filePath("config"), dir.filePath("data"), nullptr, &secrets);
        accounts.start();

        Theme theme({}, nullptr, {}, dir.filePath("config/omajim.conf"));
        Translator translator;
        LinkHints hints;
        Composer composer;
        EmojiCatalog emojis(dir.filePath("config/omajim.conf"));
        QQmlEngine engine;
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("accounts", &accounts);
        engine.rootContext()->setContextProperty("backend", accounts.current());
        engine.rootContext()->setContextProperty("linkHints", &hints);
        engine.rootContext()->setContextProperty("composerFormat", &composer);
        engine.rootContext()->setContextProperty("emojis", &emojis);

        const QString srcDir = QFINDTESTDATA("../src");
        QVERIFY(!srcDir.isEmpty());
        QQmlComponent component(&engine);
        component.setData(R"(
import QtQuick
import QtQuick.Controls
ApplicationWindow {
    id: win
    width: 900; height: 700; visible: true
    readonly property bool compact: false
    readonly property bool typing: false
    readonly property bool showShortcuts: false
    function presenceLabel(p) { return p }
    ChatPane { objectName: "chatPane"; anchors.fill: parent }
    HintLayer { id: hintLayer; parent: win.contentItem.parent }
    Shortcut { sequence: "F"; context: Qt.ApplicationShortcut; onActivated: hintLayer.start() }
}
)", QUrl::fromLocalFile(srcDir + QStringLiteral("/TestHost.qml")));
        std::unique_ptr<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.get());
        QVERIFY(window);
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowExposed(window));
        QObject *viewer = root->findChild<QObject *>(QStringLiteral("mediaViewer"));
        QVERIFY(viewer);
        auto *layer = root->findChild<QQuickItem *>(QStringLiteral("hintLayer"));
        QVERIFY(layer);

        auto open = [&] {
            QMetaObject::invokeMethod(viewer, "openSingleImage", Q_ARG(QVariant, QStringLiteral("Ana")),
                                      Q_ARG(QVariant, QUrl::fromLocalFile(picture).toString()),
                                      Q_ARG(QVariant, picture));
            QTRY_VERIFY(viewer->property("opened").toBool());
        };

        open();
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!viewer->property("visible").toBool());

        // As from the conversation: a click on the picture in its line.
        accounts.current()->openChat("bob@example.org");
        QQuickItem *thumbnail = nullptr;
        const std::function<QQuickItem *(QQuickItem *)> findPicture = [&](QQuickItem *item) -> QQuickItem * {
            if (item->inherits("QQuickImage") && item->isVisible() && item->width() > 40
                && item->property("status").toInt() == 1
                && item->property("source").toUrl().fileName() == QLatin1String("foto.png"))
                return item;
            for (QQuickItem *child : item->childItems()) {
                if (QQuickItem *found = findPicture(child))
                    return found;
            }
            return nullptr;
        };
        QTRY_VERIFY((thumbnail = findPicture(window->contentItem())));
        // A click on a line's text leaves where a selection would start,
        // and the conversation's own Esc waits to clear it.
        QQuickItem *conversation = thumbnail;
        while (conversation && conversation->metaObject()->indexOfMethod("startTextSelection(QVariant,QVariant)") < 0)
            conversation = conversation->parentItem();
        QVERIFY(conversation);
        QMetaObject::invokeMethod(conversation, "startTextSelection", Q_ARG(QVariant, 0), Q_ARG(QVariant, 0));
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                          thumbnail->mapToScene(QPointF(thumbnail->width() / 2, thumbnail->height() / 2)).toPoint());
        QTRY_VERIFY(viewer->property("opened").toBool());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!viewer->property("visible").toBool());

        // Esc still closes it once a button of its bar has the focus.
        open();
        auto *closeButton = root->findChild<QQuickItem *>(QStringLiteral("mediaViewerClose"));
        QVERIFY(closeButton);
        closeButton->forceActiveFocus();
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!viewer->property("visible").toBool());

        // Nor does the right-click menu, once gone, take Esc with it.
        open();
        const QPoint middle(window->width() / 2, window->height() / 2);
        QTest::mouseClick(window, Qt::RightButton, Qt::NoModifier, middle);
        QObject *imageMenu = root->findChild<QObject *>(QStringLiteral("mediaViewerMenu"));
        QVERIFY(imageMenu);
        QTRY_VERIFY(imageMenu->property("opened").toBool());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!imageMenu->property("visible").toBool());
        QVERIFY(viewer->property("visible").toBool());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!viewer->property("visible").toBool());

        // A click beside the picture closes it; one on the picture doesn't.
        open();
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, QPoint(window->width() / 2, window->height() / 2));
        QTest::qWait(50);
        QVERIFY(viewer->property("visible").toBool());
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, QPoint(20, window->height() / 2));
        QTRY_VERIFY(!viewer->property("visible").toBool());

        // f labels the viewer's own buttons, nothing under it, and Esc there
        // leaves the hints but not the viewer.
        open();
        QTest::keyClick(window, Qt::Key_F);
        QTRY_VERIFY(layer->isVisible());
        const QVariantList targets = layer->property("targets").toList();
        QVERIFY(!targets.isEmpty());
        bool labelsClose = false;
        for (const QVariant &target : targets) {
            auto *item = qobject_cast<QQuickItem *>(target.toMap().value("item").value<QObject *>());
            QVERIFY(item);
            QQuickItem *up = item;
            while (up && up->objectName() != QLatin1String("mediaViewerContent"))
                up = up->parentItem();
            QVERIFY2(up, qPrintable(item->objectName()));
            labelsClose = labelsClose || item == closeButton;
        }
        QVERIFY(labelsClose);
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!layer->isVisible());
        QVERIFY(viewer->property("visible").toBool());

        // Typing a label clicks there: the close button's closes the viewer.
        QTest::keyClick(window, Qt::Key_F);
        QTRY_VERIFY(layer->isVisible());
        QString closeLabel;
        for (const QVariant &target : layer->property("targets").toList()) {
            if (target.toMap().value("item").value<QObject *>() == closeButton)
                closeLabel = target.toMap().value("label").toString();
        }
        QVERIFY(!closeLabel.isEmpty());
        for (const QChar letter : closeLabel)
            QTest::keyClick(window, letter.toLatin1());
        QTRY_VERIFY(!viewer->property("visible").toBool());
    }

    void doubleClickBesideAMessageAnswersIt() {
        QTemporaryDir dir;
        FakeSecretStore secrets;
        secrets.passwords.insert("alice@example.org", "secret");
        {
            QSettings settings(dir.filePath("config/omajim.conf"), QSettings::IniFormat);
            settings.setValue("accounts/list", QStringList{"alice@example.org"});
            settings.setValue("account/jid", "alice@example.org");
            settings.setValue("hosts/alice@example.org", "127.0.0.1:1");
            settings.setValue("account/status", "offline");
        }
        {
            History history;
            QDir().mkpath(dir.filePath("data/accounts/alice@example.org"));
            QVERIFY(history.open(dir.filePath("data/accounts/alice@example.org/history.sqlite")));
            HistoryEntry theirs;
            theirs.peer = "bob@example.org";
            theirs.body = "Oi";
            theirs.xmppId = "m1";
            theirs.stamp = QDateTime::currentDateTimeUtc().addSecs(-60);
            history.add(theirs);
            HistoryEntry ours;
            ours.peer = "bob@example.org";
            ours.outgoing = true;
            ours.body = "Tudo bem?";
            ours.xmppId = "m2";
            ours.stamp = QDateTime::currentDateTimeUtc();
            history.add(ours);
        }
        Accounts accounts(dir.filePath("config"), dir.filePath("data"), nullptr, &secrets);
        accounts.start();

        Theme theme({}, nullptr, {}, dir.filePath("config/omajim.conf"));
        Translator translator;
        LinkHints hints;
        Composer composer;
        EmojiCatalog emojis(dir.filePath("config/omajim.conf"));
        QQmlEngine engine;
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("accounts", &accounts);
        engine.rootContext()->setContextProperty("backend", accounts.current());
        engine.rootContext()->setContextProperty("linkHints", &hints);
        engine.rootContext()->setContextProperty("composerFormat", &composer);
        engine.rootContext()->setContextProperty("emojis", &emojis);

        const QString srcDir = QFINDTESTDATA("../src");
        QVERIFY(!srcDir.isEmpty());
        QQmlComponent component(&engine);
        component.setData(R"(
import QtQuick
import QtQuick.Controls
ApplicationWindow {
    id: win
    width: 900; height: 700; visible: true
    readonly property bool compact: false
    readonly property bool typing: false
    readonly property bool showShortcuts: false
    function presenceLabel(p) { return p }
    ChatPane { anchors.fill: parent }
}
)", QUrl::fromLocalFile(srcDir + QStringLiteral("/TestHost.qml")));
        std::unique_ptr<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.get());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        Backend *backend = accounts.current();
        backend->openChat("bob@example.org");

        // A conversation's line by its text, and the bubble in it.
        const std::function<QQuickItem *(QQuickItem *, const QString &)> findLine =
            [&](QQuickItem *item, const QString &body) -> QQuickItem * {
            if (item->isVisible() && item->metaObject()->indexOfProperty("isRevokedCard") >= 0
                && item->property("body").toString() == body)
                return item;
            for (QQuickItem *child : item->childItems()) {
                if (QQuickItem *found = findLine(child, body))
                    return found;
            }
            return nullptr;
        };
        const auto bubbleOf = [](QQuickItem *line) -> QQuickItem * {
            for (QQuickItem *child : line->childItems()) {
                if (child->inherits("QQuickRectangle"))
                    return child;
            }
            return nullptr;
        };
        QQuickItem *theirs = nullptr;
        QQuickItem *ours = nullptr;
        QTRY_VERIFY((theirs = findLine(window->contentItem(), "Oi")));
        QTRY_VERIFY((ours = findLine(window->contentItem(), "Tudo bem?")));
        QQuickItem *theirBubble = bubbleOf(theirs);
        QQuickItem *ourBubble = bubbleOf(ours);
        QVERIFY(theirBubble && ourBubble);
        QTRY_VERIFY(theirBubble->width() > 0 && theirBubble->width() < theirs->width() / 2);
        QVERIFY(ourBubble->x() > ours->width() / 2);
        QCOMPARE(backend->replyingTo(), QString());

        // Beside their message, on its right: it's the one answered.
        QTest::mouseDClick(window, Qt::LeftButton, Qt::NoModifier,
                           theirs->mapToScene(QPointF(theirs->width() * 0.8, theirs->height() / 2)).toPoint());
        QTRY_VERIFY(backend->replyingTo().endsWith(QStringLiteral("Oi")));

        // Beside ours, on its left, the answer moves to it.
        QTest::mouseDClick(window, Qt::LeftButton, Qt::NoModifier,
                           ours->mapToScene(QPointF(ours->width() * 0.2, ours->height() / 2)).toPoint());
        QTRY_VERIFY(backend->replyingTo().endsWith(QStringLiteral("Tudo bem?")));

        // On the bubble itself a double click picks a word, and answers nothing.
        backend->cancelReply();
        QTest::mouseDClick(window, Qt::LeftButton, Qt::NoModifier,
                           theirBubble->mapToScene(QPointF(theirBubble->width() / 2, theirBubble->height() / 2)).toPoint());
        QTest::qWait(50);
        QCOMPARE(backend->replyingTo(), QString());

        // Nor does a single click beside it.
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                          theirs->mapToScene(QPointF(theirs->width() * 0.8, theirs->height() / 2)).toPoint());
        QTest::qWait(QGuiApplication::styleHints()->mouseDoubleClickInterval() + 50);
        QCOMPARE(backend->replyingTo(), QString());

        // The history calendar opens on this month, today's lines marked.
        QObject *calendar = root->findChild<QObject *>("historyCalendar");
        QVERIFY(calendar);
        QMetaObject::invokeMethod(calendar, "openAt", Q_ARG(QVariant, QVariant::fromValue<QObject *>(theirs)),
                                  Q_ARG(QVariant, QVariant()));
        QTRY_VERIFY(calendar->property("opened").toBool());
        QVERIFY(calendar->property("days").toList().contains(QDate::currentDate().day()));
        QVERIFY(root->findChild<QQuickItem *>("historyCalendarGrid"));
    }

    void linkPreviewReadsAPagesOpenGraphTags() {
        QCOMPARE(LinkPreview::firstWebLink("veja www.exemplo.com.br/x, e https://a.org"), QString("https://www.exemplo.com.br/x"));
        QCOMPARE(LinkPreview::firstWebLink("fale comigo em xmpp:ana@example.org ou mailto:a@b.org"), QString());
        QCOMPARE(LinkPreview::firstWebLink("http://example.org/a?b=1."), QString("http://example.org/a?b=1"));

        // Never this computer or the network here, by name or address.
        QVERIFY(LinkPreview::isFetchable(QUrl("https://example.org/page")));
        QVERIFY(LinkPreview::isFetchable(QUrl("http://93.184.216.34/")));
        for (const char *local : {"http://localhost:8080/", "http://127.0.0.1/", "http://192.168.0.1/admin",
                                  "http://10.0.0.5/", "http://172.16.3.4/", "http://169.254.1.1/", "http://[::1]/",
                                  "http://[fd00::1]/", "http://roteador/", "http://nas.local/", "ftp://example.org/",
                                  "file:///etc/passwd", "http://0.0.0.0/", "http://100.64.1.1/"})
            QVERIFY2(!LinkPreview::isFetchable(QUrl(QString::fromLatin1(local))), local);

        // Either order of the attributes, either quotes, entities, and a
        // picture relative to the page.
        const QByteArray page = R"(<!doctype html><html><head>
            <title>Ignored when og:title is there</title>
            <meta content="Caf&eacute; &amp; P&atilde;o &#8212; o &#x201C;guia&#x201D;" property="og:title">
            <meta property='og:description' content='Tudo   sobre
                p&atilde;o.'>
            <meta name="description" content="not this one">
            <meta property="og:site_name" content="Padaria S&Atilde;O">
            <meta property="og:image" content="/img/capa.jpg">
            </head><body><meta property="og:title" content="from the body"></body></html>)";
        LinkPreview::Info info = LinkPreview::parse(page, QUrl("https://padaria.example/receitas/pao"));
        QCOMPARE(info.title, QString::fromUtf8("Café & Pão — o “guia”"));
        QCOMPARE(info.description, QString::fromUtf8("Tudo sobre pão."));
        QCOMPARE(info.site, QString::fromUtf8("Padaria SÃO"));
        QCOMPARE(info.image, QString("https://padaria.example/img/capa.jpg"));

        // Without Open Graph: the <title>, the description, and the host
        // for a site name; the charset from the header.
        const QByteArray latin = QString::fromUtf8("<html><head><title>Ação</title>"
                                                   "<meta name=\"description\" content=\"Descrição\"></head></html>")
                                     .toLatin1();
        info = LinkPreview::parse(latin, QUrl("https://www.exemplo.org/a"), "text/html; charset=ISO-8859-1");
        QCOMPARE(info.title, QString::fromUtf8("Ação"));
        QCOMPARE(info.description, QString::fromUtf8("Descrição"));
        QCOMPARE(info.site, QString("exemplo.org"));
        QVERIFY(info.image.isEmpty());

        // Nothing to show: no card.
        info = LinkPreview::parse("<html><head></head><body>oi</body></html>", QUrl("https://example.org/"));
        QVERIFY(info.isEmpty());
        QVERIFY(LinkPreview::toMap(info).isEmpty());

        // Kept and read back as it was.
        info.title = "T";
        info.description = "D";
        info.site = "S";
        info.url = "https://example.org/";
        info.image = "/tmp/x.jpg";
        const LinkPreview::Info back = LinkPreview::fromJson(LinkPreview::toJson(info));
        QCOMPARE(back.title, info.title);
        QCOMPARE(back.image, info.image);
        QCOMPARE(LinkPreview::toMap(back).value("image").toString(), QUrl::fromLocalFile("/tmp/x.jpg").toString());
    }

    void linkPreviewCardShowsUnderTheMessage() {
        QTemporaryDir dir;
        FakeSecretStore secrets;
        secrets.passwords.insert("alice@example.org", "secret");
        {
            QSettings settings(dir.filePath("config/omajim.conf"), QSettings::IniFormat);
            settings.setValue("accounts/list", QStringList{"alice@example.org"});
            settings.setValue("account/jid", "alice@example.org");
            settings.setValue("hosts/alice@example.org", "127.0.0.1:1");
            settings.setValue("account/status", "offline");
        }
        const QString link = "https://example.org/artigo";
        const QString base = dir.filePath("data/accounts/alice@example.org/previews/link_")
                             + QCryptographicHash::hash(link.toUtf8(), QCryptographicHash::Sha1).toHex();
        {
            History history;
            QDir().mkpath(dir.filePath("data/accounts/alice@example.org/previews"));
            QVERIFY(history.open(dir.filePath("data/accounts/alice@example.org/history.sqlite")));
            HistoryEntry entry;
            entry.peer = "bob@example.org";
            entry.body = "Olha isto: " + link;
            entry.xmppId = "m1";
            entry.stamp = QDateTime::currentDateTimeUtc();
            history.add(entry);
            HistoryEntry plain;
            plain.peer = "bob@example.org";
            plain.body = "Sem link";
            plain.xmppId = "m2";
            plain.stamp = QDateTime::currentDateTimeUtc();
            history.add(plain);
            QImage picture(320, 160, QImage::Format_RGB32);
            picture.fill(Qt::blue);
            QVERIFY(picture.save(base + ".jpg"));
            LinkPreview::Info info;
            info.url = link;
            info.title = "Um artigo";
            info.description = "Sobre algo";
            info.site = "example.org";
            info.image = base + ".jpg";
            write(base + ".json", LinkPreview::toJson(info));
        }
        Accounts accounts(dir.filePath("config"), dir.filePath("data"), nullptr, &secrets);
        accounts.start();

        Theme theme({}, nullptr, {}, dir.filePath("config/omajim.conf"));
        Translator translator;
        LinkHints hints;
        Composer composer;
        EmojiCatalog emojis(dir.filePath("config/omajim.conf"));
        QQmlEngine engine;
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("accounts", &accounts);
        engine.rootContext()->setContextProperty("backend", accounts.current());
        engine.rootContext()->setContextProperty("linkHints", &hints);
        engine.rootContext()->setContextProperty("composerFormat", &composer);
        engine.rootContext()->setContextProperty("emojis", &emojis);

        const QString srcDir = QFINDTESTDATA("../src");
        QVERIFY(!srcDir.isEmpty());
        QQmlComponent component(&engine);
        component.setData(R"(
import QtQuick
import QtQuick.Controls
ApplicationWindow {
    id: win
    width: 900; height: 700; visible: true
    readonly property bool compact: false
    readonly property bool typing: false
    readonly property bool showShortcuts: false
    function presenceLabel(p) { return p }
    ChatPane { anchors.fill: parent }
}
)", QUrl::fromLocalFile(srcDir + QStringLiteral("/TestHost.qml")));
        std::unique_ptr<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.get());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        Backend *backend = accounts.current();
        QVERIFY(backend->linkPreviews());
        backend->openChat("bob@example.org");

        const auto cards = [&] {
            QList<QQuickItem *> found;
            const std::function<void(QQuickItem *)> walk = [&](QQuickItem *item) {
                if (item->objectName() == QLatin1String("linkPreviewCard") && item->isVisible())
                    found << item;
                for (QQuickItem *child : item->childItems())
                    walk(child);
            };
            walk(window->contentItem());
            return found;
        };
        // One card, for the line with the link, with the page's title.
        QTRY_COMPARE(cards().size(), 1);
        QQuickItem *card = cards().first();
        QQuickItem *up = card;
        while (up && up->metaObject()->indexOfProperty("isRevokedCard") < 0)
            up = up->parentItem();
        QVERIFY(up);
        QCOMPARE(up->property("linkPreview").toMap().value("title").toString(), QString("Um artigo"));
        // With its picture, once loaded.
        QTRY_VERIFY(card->height() > 160 / 2);

        // Turned off, the cards go; on again, they're back from the cache.
        backend->setLinkPreviews(false);
        QTRY_COMPARE(cards().size(), 0);
        backend->setLinkPreviews(true);
        QTRY_COMPARE(cards().size(), 1);
    }

private:
    QObject m_taskContext;

    static void write(const QString &path, const QByteArray &contents) {
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(contents);
    }

    static QByteArray readAll(const QString &path) {
        QFile file(path);
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
    }
};

QTEST_MAIN(OmajimTests)
#include "omajim_tests.moc"
