// Omajim: an XMPP chat client for Omarchy.

#include <QtGlobal>

#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
#include <QApplication>
#elif defined(Q_OS_LINUX) && !defined(Q_OS_ANDROID)
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusVariant>
#endif
#ifdef Q_OS_WIN
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif
#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QFontDatabase>
#include <QTimer>
#include <QFont>
#include <QGuiApplication>
#include <QIcon>
#ifdef Q_OS_ANDROID
#include <QAccessible>
#include <QColor>
#include <QJniObject>
#include <QKeyEvent>
#endif
#if QT_CONFIG(process)
#include <QProcess>
#endif
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QStandardPaths>
#include <QUrl>

#include "accounts.h"
#include "backend.h"
#include "composer.h"
#include "emojicatalog.h"
#include "gajimimport.h"
#include "idlemonitor.h"
#include "instance.h"
#include "linkhints.h"
#include "notifier.h"
#include "qrcode.h"
#include "secretstore.h"
#include "systeminsets.h"
#include "theme.h"
#include "updater.h"
#include "translator.h"
#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
#include "widgetfilepicker.h"
#include "widgettray.h"
#elif defined(Q_OS_ANDROID)
#include "androidfilepicker.h"
#include "androidtray.h"
#else
#include "portalfilepicker.h"
#include "omarchyplugin.h"
#include "tray.h"
#endif

#if defined(Q_OS_LINUX) && !defined(Q_OS_ANDROID)

// The desktop's interface font, e.g. "Adwaita Sans 11", from the settings
// portal, as Hype does; without it Qt's default font stays.
static void adoptDesktopFont() {
    auto call = QDBusMessage::createMethodCall("org.freedesktop.portal.Desktop", "/org/freedesktop/portal/desktop",
                                               "org.freedesktop.portal.Settings", "ReadOne");
    call.setArguments({"org.gnome.desktop.interface", "font-name"});
    const auto reply = QDBusConnection::sessionBus().call(call, QDBus::Block, 500);
    if (reply.type() != QDBusMessage::ReplyMessage || reply.arguments().isEmpty())
        return;
    const QString name = reply.arguments().first().value<QDBusVariant>().variant().toString();
    const int space = name.lastIndexOf(' ');
    const double size = name.mid(space + 1).toDouble();
    if (space <= 0 || size <= 0)
        return;
    QFont font(name.left(space));
    font.setPointSizeF(size);
    QGuiApplication::setFont(font);
}
#elif defined(Q_OS_ANDROID)

// Adota a fonte padrão e a escala de fonte configuradas no sistema Android.
static void adoptAndroidFont() {
    QFont font = QFontDatabase::systemFont(QFontDatabase::GeneralFont);
    font.setStyleHint(QFont::SansSerif);
    const QJniObject context = QNativeInterface::QAndroidApplication::context();
    if (context.isValid()) {
        const QJniObject resources = context.callObjectMethod("getResources", "()Landroid/content/res/Resources;");
        if (resources.isValid()) {
            const QJniObject config = resources.callObjectMethod("getConfiguration", "()Landroid/content/res/Configuration;");
            if (config.isValid()) {
                const float scale = config.getField<jfloat>("fontScale");
                if (scale > 0.5f && scale < 3.0f) {
                    const double base = font.pointSizeF() > 0 ? font.pointSizeF() : 14.0;
                    font.setPointSizeF(base * scale);
                }
            }
        }
    }
    QGuiApplication::setFont(font);
}

// No Android, qualquer serviço auxiliar (gerenciadores de senha, rotinas da
// Samsung, etc.) ativa AccessibilityManager.isEnabled() mesmo sem TalkBack,
// fazendo o Qt disparar milhares de eventos JNI síncronos na UI thread durante
// scroll e digitação. Só mantemos a bridge ativa com TalkBack (touch exploration).
static bool androidTouchExplorationEnabled() {
    const QJniObject context = QNativeInterface::QAndroidApplication::context();
    if (!context.isValid())
        return false;
    const QJniObject serviceName = QJniObject::fromString(QStringLiteral("accessibility"));
    const QJniObject manager = context.callObjectMethod(
        "getSystemService", "(Ljava/lang/String;)Ljava/lang/Object;", serviceName.object<jstring>());
    return manager.isValid() && manager.callMethod<jboolean>("isTouchExplorationEnabled");
}
#endif

// Pisca o botão da janela na barra de tarefas até ela voltar ao foco:
// FlashWindowEx no Windows (como o Pidgin) e QWindow::alert(0) no Linux/macOS
// (_NET_WM_STATE_DEMANDS_ATTENTION no X11, como Linux Mint e Xubuntu, e
// xdg_activation_v1 no Wayland).
static void alertTaskbar(QWindow *window, bool active) {
    if (!window)
        return;
#ifdef Q_OS_WIN
    const HWND hwnd = reinterpret_cast<HWND>(window->winId());
    if (!hwnd)
        return;
    FLASHWINFO info{};
    info.cbSize = sizeof(info);
    info.hwnd = hwnd;
    if (active) {
        info.dwFlags = FLASHW_TRAY | FLASHW_TIMERNOFG;
        info.uCount = 0;
        info.dwTimeout = 0;
    } else {
        info.dwFlags = FLASHW_STOP;
    }
    FlashWindowEx(&info);
#else
    if (active)
        window->alert(0);
#endif
}

// Som curto do sistema ao receber mensagem (opt-in nas preferências), com um
// intervalo mínimo para rajadas não empilharem sons.
static void playNotificationSound() {
    static QElapsedTimer lastPlayed;
    if (lastPlayed.isValid() && lastPlayed.elapsed() < 800)
        return;
    lastPlayed.restart();
#ifdef Q_OS_WIN
    MessageBeep(MB_ICONASTERISK);
#elif defined(Q_OS_MACOS)
    QProcess::startDetached(QStringLiteral("/usr/bin/afplay"), {QStringLiteral("/System/Library/Sounds/Glass.aiff")});
#elif defined(Q_OS_ANDROID)
    // Android notification sounds are handled by the system notification channel.
#else
    const QString canberra = QStandardPaths::findExecutable(QStringLiteral("canberra-gtk-play"));
    if (!canberra.isEmpty()) {
        QProcess::startDetached(canberra, {QStringLiteral("-i"), QStringLiteral("message-new-instant"),
                                           QStringLiteral("-d"), QStringLiteral("Omajim")});
        return;
    }
    static const QStringList soundCandidates{
        QStringLiteral("/usr/share/sounds/freedesktop/stereo/message-new-instant.oga"),
        QStringLiteral("/usr/share/sounds/freedesktop/stereo/message.oga"),
        QStringLiteral("/usr/share/sounds/freedesktop/stereo/bell.oga"),
    };
    QString soundFile;
    for (const QString &candidate : soundCandidates) {
        if (QFileInfo::exists(candidate)) {
            soundFile = candidate;
            break;
        }
    }
    if (!soundFile.isEmpty()) {
        for (const char *player : {"paplay", "pw-play"}) {
            const QString exe = QStandardPaths::findExecutable(QLatin1String(player));
            if (!exe.isEmpty()) {
                QProcess::startDetached(exe, {soundFile});
                return;
            }
        }
    }
#endif
}

int main(int argc, char *argv[]) {
    // Set application identity BEFORE constructing QGuiApplication so Qt's
    // host-portal Registry call registers "omajim" once with the final desktop
    // ID (avoiding xdg-desktop-portal's "Connection already associated with an
    // application ID" warning when setDesktopFileName runs after init).
    QCoreApplication::setApplicationName("omajim");
    QCoreApplication::setApplicationVersion("1.2.0");
    QGuiApplication::setDesktopFileName("omajim");

    // Omajim draws every control in the Omarchy theme's colors itself; the
    // gtk3 platform theme would only bring GTK's own look and font rules.
#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
    QApplication app(argc, argv);
#elif defined(Q_OS_ANDROID)
    QGuiApplication app(argc, argv);
    if (!androidTouchExplorationEnabled()) {
        QAccessible::setActive(false);
        QAccessible::installUpdateHandler([](QAccessibleEvent *) {});
        QTimer::singleShot(500, &app, [] {
            if (!androidTouchExplorationEnabled())
                QAccessible::setActive(false);
        });
    }
#else
    qputenv("QT_QPA_PLATFORMTHEME", "generic");
    QGuiApplication app(argc, argv);
#endif
#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
    app.setWindowIcon(QIcon(":/widgets/omajim.svg"));
#else
    // The installed icon when there is one; otherwise (the AppImage, whose
    // icons nothing installed and which has no SVG icon engine) the copy
    // inside, as PNGs. Xfce's taskbar and other X11 panels draw the window
    // icon (_NET_WM_ICON) and show nothing without it.
    QIcon builtIn;
    for (int size : {16, 24, 32, 48, 64, 128, 256})
        builtIn.addFile(QString(":/icons/omajim-%1.png").arg(size), QSize(size, size));
    app.setWindowIcon(qEnvironmentVariableIsEmpty("APPDIR") ? QIcon::fromTheme("omajim", builtIn) : builtIn);
#endif

    // An xmpp: link the desktop opens with us (omajim.desktop's %u).
    QString uri;
    for (const QString &argument : app.arguments().mid(1))
        if (argument.startsWith(QLatin1String("xmpp:"), Qt::CaseInsensitive))
            uri = argument;
    Instance instance;
    if (!instance.claim(uri))
        return 0;

#ifdef Q_OS_ANDROID
    app.setQuitOnLastWindowClosed(true);
#else
    // Closing the window only hides it while the tray can bring it back, so
    // the app decides itself when to quit.
    app.setQuitOnLastWindowClosed(false);
#endif

#if defined(Q_OS_LINUX) && !defined(Q_OS_ANDROID)
    adoptDesktopFont();
#elif defined(Q_OS_ANDROID)
    adoptAndroidFont();
#endif
    // The plain Basic style, restyled in QML with the theme's palette, the
    // way Omarchy's own apps (Hype) look.
    QQuickStyle::setStyle("Basic");

#ifdef Q_OS_ANDROID
    const QString config = QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation);
    const QString data = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    QDir().mkpath(config);
    QDir().mkpath(data);
#else
    const QString config = QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) + "/omajim";
    const QString data = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + "/omajim";
#endif

    // Installed before anything is translated, and every qsTr() binding is
    // re-evaluated when the Omarchy language changes.
    Translator translator;
    translator.setSettingsFile(QDir(config).filePath("omajim.conf"));
    app.installTranslator(&translator);

    Theme theme({}, nullptr, {}, QDir(config).filePath("omajim.conf"));
#ifdef Q_OS_ANDROID
    auto syncAndroidBars = [&theme] {
        const QColor panel(theme.colors().value(QStringLiteral("panel")).toString());
        if (!panel.isValid())
            return;
        const bool isLight = panel.lightnessF() > 0.5;
        const QJniObject activity = QNativeInterface::QAndroidApplication::context();
        if (activity.isValid()) {
            QJniObject::callStaticMethod<void>(
                "io/github/higorhgon/omajim/OmajimActivity",
                "applySystemBars",
                "(Landroid/app/Activity;IZ)V",
                activity.object<jobject>(),
                jint(panel.rgba()),
                jboolean(isLight));
        }
    };
    syncAndroidBars();
    QObject::connect(&theme, &Theme::changed, &theme, syncAndroidBars);
#endif
#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
    WidgetFilePicker filePicker;
#elif defined(Q_OS_ANDROID)
    AndroidFilePicker filePicker;
#else
    PortalFilePicker filePicker;
#endif
    SecretStore secrets;
    Notifier notifier;
    // Every account, each connected on its own; the window shows one.
    Accounts accounts(config, data, &filePicker, &secrets, &notifier);
    // On the first run, what Gajim (or the Python Omajim) has comes over.
#ifdef Q_OS_ANDROID
    accounts.start({}, {});
#else
    accounts.start(GajimImport::settingsCandidates(), GajimImport::candidates());
#endif
#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
    WidgetTray tray(accounts.current());
    tray.setSettingsFile(QDir(config).filePath("omajim.conf"));
    notifier.setTrayIcon(tray.icon());
    using Tray = WidgetTray;
#elif defined(Q_OS_ANDROID)
    AndroidTray tray(accounts.current());
    tray.setSettingsFile(QDir(config).filePath("omajim.conf"));
    using Tray = AndroidTray;
#else
    Tray tray(accounts.current());
    tray.setSettingsFile(QDir(config).filePath("omajim.conf"));
    // On Omarchy, the bar widget that stands in for the tray icon.
    OmarchyPlugin::install(OmarchyPlugin::defaultPaths());
#endif
    QObject::connect(&accounts, &Accounts::currentChanged, &tray, [&] { tray.setBackend(accounts.current()); });
    QObject::connect(&tray, &Tray::statusRequested, &accounts, &Accounts::setStatus);
    EmojiCatalog emojis(QDir(config).filePath("omajim.conf"));
    // New versions from GitHub, for the AppImage and the Windows builds.
    Updater updater(QDir(config).filePath("omajim.conf"));
    Composer composer;
    LinkHints linkHints;
    QrScanner qrScanner;
    SystemInsets systemInsets;

#ifndef Q_OS_ANDROID
    // Text drawn by FreeType with the desktop's hinting, like every other app:
    // Qt Quick's default distance-field text smears small bold type at 1x.
    QQuickWindow::setTextRenderType(QQuickWindow::NativeTextRendering);
#endif
#if !defined(Q_OS_WIN) && !defined(Q_OS_MACOS) && !defined(Q_OS_ANDROID)
    // Omarchy's Glassy and Transparent windows need a window that can be see-through, and the
    // buffer is picked when the window is made, so it is asked for up front;
    // the window stays opaque until the theme says Glassy or Transparent.
    QQuickWindow::setDefaultAlphaBuffer(true);
#endif

    QQmlApplicationEngine engine;
    engine.addImageProvider(QStringLiteral("qr"), new QrImageProvider);
    QObject::connect(&translator, &Translator::changed, &engine, &QQmlEngine::retranslate);
    QObject::connect(&translator, &Translator::changed, &tray, &Tray::retranslate);
    engine.rootContext()->setContextProperty("translator", &translator);
    engine.rootContext()->setContextProperty("theme", &theme);
    engine.rootContext()->setContextProperty("updater", &updater);
    engine.rootContext()->setContextProperty("accounts", &accounts);
    // "backend" is the account on screen; switching accounts swaps it, and
    // every binding to it follows.
    engine.rootContext()->setContextProperty("backend", accounts.current());
    QObject::connect(&accounts, &Accounts::currentChanged, &engine,
                     [&] { engine.rootContext()->setContextProperty("backend", accounts.current()); });
    engine.rootContext()->setContextProperty("tray", &tray);
    engine.rootContext()->setContextProperty("emojis", &emojis);
    engine.rootContext()->setContextProperty("composerFormat", &composer);
    engine.rootContext()->setContextProperty("linkHints", &linkHints);
    engine.rootContext()->setContextProperty("qrScanner", &qrScanner);
    engine.rootContext()->setContextProperty("systemInsets", &systemInsets);
    engine.load(QUrl("qrc:/Main.qml"));
    if (engine.rootObjects().isEmpty())
        return 1;

    auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
#ifdef Q_OS_ANDROID
    // Intercept Android's system Back key before QtActivity finishes the app:
    // close search or return from a conversation to the contact list first.
    class AndroidBackFilter : public QObject {
    public:
        explicit AndroidBackFilter(QQuickWindow *win) : QObject(win), m_win(win) {}
        bool eventFilter(QObject *, QEvent *event) override {
            if (event->type() == QEvent::KeyPress || event->type() == QEvent::KeyRelease) {
                auto *key = static_cast<QKeyEvent *>(event);
                if (key->key() == Qt::Key_Back) {
                    if (event->type() == QEvent::KeyPress) {
                        QVariant handled = false;
                        QMetaObject::invokeMethod(m_win, "handleAndroidBack", Q_RETURN_ARG(QVariant, handled));
                        m_consumed = handled.toBool();
                        if (m_consumed) {
                            key->accept();
                            return true;
                        }
                    } else if (m_consumed) {
                        m_consumed = false;
                        key->accept();
                        return true;
                    } else {
                        QVariant handled = false;
                        QMetaObject::invokeMethod(m_win, "handleAndroidBack", Q_RETURN_ARG(QVariant, handled));
                        if (handled.toBool()) {
                            key->accept();
                            return true;
                        }
                    }
                }
            }
            return false;
        }
    private:
        QQuickWindow *m_win;
        bool m_consumed = false;
    };
    app.installEventFilter(new AndroidBackFilter(window));
#endif
    QObject::connect(&notifier, &Notifier::notified, window, [window] {
        if (window->isVisible() && !window->isActive())
            alertTaskbar(window, true);
    });
    QObject::connect(&accounts, &Accounts::messageAlerted, window, [window](bool playSound) {
        if (playSound)
            playNotificationSound();
        if (window->isVisible() && !window->isActive())
            alertTaskbar(window, true);
    });
    QObject::connect(window, &QWindow::activeChanged, window, [window] {
        if (window->isActive())
            alertTaskbar(window, false);
    });
    auto showWindow = [window] {
        if (window->visibility() == QWindow::Minimized)
            window->showNormal();
        else
            window->show();
        window->raise();
        window->requestActivate();
    };
    QObject::connect(&instance, &Instance::showRequested, window, showWindow);
    QObject::connect(&instance, &Instance::openRequested, window, [&accounts, showWindow](const QString &link) {
        showWindow();
        accounts.current()->openUri(link);
    });
    // The account's history opens as it starts; the link waits for that.
    if (!uri.isEmpty())
        QTimer::singleShot(0, &accounts, [&accounts, uri] { accounts.current()->openUri(uri); });
    QObject::connect(&tray, &Tray::toggleWindowRequested, window, [window, showWindow] {
        if (window->isVisible() && window->isActive())
            window->hide();
        else
            showWindow();
    });
    // exit(), not quit(): quit() asks the window to close first, and closing
    // it only hides it while the tray shows, which calls the quit off.
    QObject::connect(&tray, &Tray::quitRequested, &app, [] { QCoreApplication::exit(0); });
    // The new version opens by itself once this one has closed.
    QObject::connect(&updater, &Updater::restartRequested, &app, [] { QCoreApplication::exit(0); });

    // Away after a while without using the computer, as Gajim does; 0 turns
    // a step off. Watched anew when the preferences change the times.
    std::unique_ptr<IdleMonitor> idle;
    auto watchIdle = [&idle, &accounts] {
        // Changing them is using the computer: an automatic away ends.
        accounts.setIdleLevel(0);
        Backend *backend = accounts.current();
        idle = std::make_unique<IdleMonitor>(QList<int>{backend->awayMinutes() * 60000, backend->xaMinutes() * 60000});
        QObject::connect(idle.get(), &IdleMonitor::levelChanged, &accounts, &Accounts::setIdleLevel);
    };
    watchIdle();
    QObject::connect(&accounts, &Accounts::idleTimesChanged, &accounts, watchIdle);
    return app.exec();
}
