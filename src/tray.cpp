#include "tray.h"

#include <QCoreApplication>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusMetaType>
#include <QDBusPendingCallWatcher>
#include <QDBusServiceWatcher>
#include <QDir>
#include <QFile>
#include <QRegularExpression>
#include <QSettings>
#include <QStandardPaths>
#include <QXmlStreamReader>
#include <QGuiApplication>

#include "backend.h"
#include "contactmodel.h"

static const char *WatcherService = "org.kde.StatusNotifierWatcher";
static const char *PortalService = "org.freedesktop.portal.Desktop";
static const char *PortalPath = "/org/freedesktop/portal/desktop";
static const char *PortalSettings = "org.freedesktop.portal.Settings";

QDBusArgument &operator<<(QDBusArgument &argument, const DBusMenuLayoutItem &item) {
    argument.beginStructure();
    argument << item.id << item.properties;
    argument.beginArray(qMetaTypeId<QDBusVariant>());
    for (const DBusMenuLayoutItem &child : item.children)
        argument << QDBusVariant(QVariant::fromValue(child));
    argument.endArray();
    argument.endStructure();
    return argument;
}

const QDBusArgument &operator>>(const QDBusArgument &argument, DBusMenuLayoutItem &item) {
    argument.beginStructure();
    argument >> item.id >> item.properties;
    argument.beginArray();
    item.children.clear();
    while (!argument.atEnd()) {
        QDBusVariant child;
        argument >> child;
        item.children << qdbus_cast<DBusMenuLayoutItem>(child.variant());
    }
    argument.endArray();
    argument.endStructure();
    return argument;
}

QDBusArgument &operator<<(QDBusArgument &argument, const DBusMenuItemProperties &item) {
    argument.beginStructure();
    argument << item.id << item.properties;
    argument.endStructure();
    return argument;
}

const QDBusArgument &operator>>(const QDBusArgument &argument, DBusMenuItemProperties &item) {
    argument.beginStructure();
    argument >> item.id >> item.properties;
    argument.endStructure();
    return argument;
}

QDBusArgument &operator<<(QDBusArgument &argument, const DBusMenuEvent &event) {
    argument.beginStructure();
    argument << event.id << event.eventId << event.data << event.timestamp;
    argument.endStructure();
    return argument;
}

const QDBusArgument &operator>>(const QDBusArgument &argument, DBusMenuEvent &event) {
    argument.beginStructure();
    argument >> event.id >> event.eventId >> event.data >> event.timestamp;
    argument.endStructure();
    return argument;
}

// Menu ids. The statuses follow the order of the window's status menu, the
// custom ones after them.
enum : int {
    RootId = 0,
    ToggleWindowId = 1,
    StatusId = 2,
    SeparatorId = 3,
    QuitId = 4,
    CustomSeparatorId = 5,
    FirstStatusId = 10,
    FirstCustomId = 100
};
static const QStringList Statuses{"online", "chat", "away", "xa", "dnd", "offline"};

TrayMenu::TrayMenu(Backend *backend, QObject *parent) : QObject(parent), m_backend(backend) {
    qDBusRegisterMetaType<DBusMenuLayoutItem>();
    qDBusRegisterMetaType<DBusMenuItemProperties>();
    qDBusRegisterMetaType<QList<DBusMenuItemProperties>>();
    qDBusRegisterMetaType<DBusMenuEvent>();
    qDBusRegisterMetaType<QList<DBusMenuEvent>>();
}

QString TrayMenu::textDirection() const {
    return QGuiApplication::layoutDirection() == Qt::RightToLeft ? QStringLiteral("rtl") : QStringLiteral("ltr");
}

void TrayMenu::refresh() {
    emit LayoutUpdated(++m_revision, RootId);
}

static QString statusLabel(const QString &status) {
    if (status == "online") return TrayMenu::tr("Available");
    if (status == "chat") return TrayMenu::tr("Free to chat");
    if (status == "away") return TrayMenu::tr("Away");
    if (status == "xa") return TrayMenu::tr("Not available");
    if (status == "dnd") return TrayMenu::tr("Busy");
    return TrayMenu::tr("Offline");
}

DBusMenuLayoutItem TrayMenu::build() const {
    auto entry = [](int id, const QString &label) {
        return DBusMenuLayoutItem{id, {{"label", label}, {"enabled", true}, {"visible", true}}, {}};
    };

    DBusMenuLayoutItem status = entry(StatusId, tr("Status"));
    status.properties.insert("children-display", "submenu");
    for (int i = 0; i < Statuses.size(); ++i) {
        DBusMenuLayoutItem item = entry(FirstStatusId + i, statusLabel(Statuses.at(i)));
        item.properties.insert("toggle-type", "radio");
        item.properties.insert("toggle-state",
                               m_backend->status() == Statuses.at(i) && m_backend->statusMessage().isEmpty() ? 1 : 0);
        // Picking a status needs an account to go online with.
        item.properties.insert("enabled", m_backend->signedIn());
        status.children << item;
    }
    // Picked by its message, its status after it.
    const QVariantList customs = m_backend->customStatuses();
    if (!customs.isEmpty())
        status.children << DBusMenuLayoutItem{CustomSeparatorId, {{"type", "separator"}, {"visible", true}}, {}};
    for (int i = 0; i < customs.size(); ++i) {
        const QVariantMap custom = customs.at(i).toMap();
        const QString kind = custom.value("status").toString(), message = custom.value("message").toString();
        DBusMenuLayoutItem item = entry(FirstCustomId + i, QStringLiteral("%1 — %2").arg(message, statusLabel(kind)));
        item.properties.insert("toggle-type", "radio");
        item.properties.insert("toggle-state",
                               m_backend->status() == kind && m_backend->statusMessage() == message ? 1 : 0);
        item.properties.insert("enabled", m_backend->signedIn());
        status.children << item;
    }

    DBusMenuLayoutItem separator{SeparatorId, {{"type", "separator"}, {"visible", true}}, {}};
    DBusMenuLayoutItem root{RootId, {{"children-display", "submenu"}}, {}};
    root.children << entry(ToggleWindowId, tr("Show or hide the window")) << status << separator
                  << entry(QuitId, tr("Quit"));
    return root;
}

static const DBusMenuLayoutItem *findItem(const DBusMenuLayoutItem &item, int id) {
    if (item.id == id)
        return &item;
    for (const DBusMenuLayoutItem &child : item.children)
        if (const DBusMenuLayoutItem *found = findItem(child, id))
            return found;
    return nullptr;
}

static DBusMenuLayoutItem pruned(const DBusMenuLayoutItem &item, int depth, const QStringList &names) {
    DBusMenuLayoutItem copy{item.id, {}, {}};
    for (auto it = item.properties.begin(); it != item.properties.end(); ++it)
        if (names.isEmpty() || names.contains(it.key()))
            copy.properties.insert(it.key(), it.value());
    // A depth of -1 means the whole tree.
    if (depth != 0)
        for (const DBusMenuLayoutItem &child : item.children)
            copy.children << pruned(child, depth < 0 ? -1 : depth - 1, names);
    return copy;
}

uint TrayMenu::GetLayout(int parentId, int recursionDepth, const QStringList &propertyNames,
                         DBusMenuLayoutItem &layout) {
    const DBusMenuLayoutItem root = build();
    const DBusMenuLayoutItem *parent = findItem(root, parentId);
    layout = parent ? pruned(*parent, recursionDepth, propertyNames) : DBusMenuLayoutItem{parentId, {}, {}};
    return m_revision;
}

QList<DBusMenuItemProperties> TrayMenu::GetGroupProperties(const QList<int> &ids, const QStringList &propertyNames) {
    const DBusMenuLayoutItem root = build();
    QList<DBusMenuItemProperties> result;
    std::function<void(const DBusMenuLayoutItem &)> collect = [&](const DBusMenuLayoutItem &item) {
        if (ids.isEmpty() || ids.contains(item.id))
            result << DBusMenuItemProperties{item.id, pruned(item, 0, propertyNames).properties};
        for (const DBusMenuLayoutItem &child : item.children)
            collect(child);
    };
    collect(root);
    return result;
}

QDBusVariant TrayMenu::GetProperty(int id, const QString &name) {
    const DBusMenuLayoutItem root = build();
    const DBusMenuLayoutItem *item = findItem(root, id);
    return QDBusVariant(item ? item->properties.value(name) : QVariant());
}

void TrayMenu::Event(int id, const QString &eventId, const QDBusVariant &, uint) {
    if (eventId == "clicked")
        trigger(id);
}

QList<int> TrayMenu::EventGroup(const QList<DBusMenuEvent> &events) {
    QList<int> errors;
    for (const DBusMenuEvent &event : events)
        if (event.eventId == "clicked" && !trigger(event.id))
            errors << event.id;
    return errors;
}

bool TrayMenu::AboutToShow(int) {
    return false;
}

QList<int> TrayMenu::AboutToShowGroup(const QList<int> &, QList<int> &idErrors) {
    idErrors.clear();
    return {};
}

bool TrayMenu::trigger(int id) {
    if (id == ToggleWindowId) {
        emit toggleWindowRequested();
    } else if (id == QuitId) {
        emit quitRequested();
    } else if (id >= FirstStatusId && id < FirstStatusId + Statuses.size()) {
        emit statusRequested(Statuses.at(id - FirstStatusId), QString());
    } else if (id >= FirstCustomId) {
        const QVariantList customs = m_backend->customStatuses();
        if (id - FirstCustomId >= customs.size())
            return false;
        const QVariantMap custom = customs.at(id - FirstCustomId).toMap();
        emit statusRequested(custom.value("status").toString(), custom.value("message").toString());
    } else {
        return false;
    }
    return true;
}

Tray::Tray(Backend *backend, QObject *parent, bool exportOnBus)
    : QObject(parent),
      m_menu(backend),
      m_serviceName(QStringLiteral("org.kde.StatusNotifierItem-%1-1").arg(QCoreApplication::applicationPid())) {
    connect(&m_menu, &TrayMenu::toggleWindowRequested, this, &Tray::toggleWindowRequested);
    connect(&m_menu, &TrayMenu::quitRequested, this, &Tray::quitRequested);
    connect(&m_menu, &TrayMenu::statusRequested, this, &Tray::statusRequested);
    m_blinkTimer.setInterval(600);
    connect(&m_blinkTimer, &QTimer::timeout, this, [this] {
        m_blinkUnread = !m_blinkUnread;
        refresh();
    });
    setBackend(backend);
    m_lastState = state();

    QDBusConnection bus = QDBusConnection::sessionBus();
    if (!exportOnBus || !bus.isConnected())
        return;
    const auto options = QDBusConnection::ExportScriptableSlots | QDBusConnection::ExportScriptableSignals |
                         QDBusConnection::ExportAllProperties;
    bus.registerObject("/StatusNotifierItem", this, options);
    bus.registerObject("/MenuBar", &m_menu, options);
    bus.registerService(m_serviceName);

    // The bar can restart (a theme or config change), and its watcher forgets
    // every item, so register again whenever it comes back.
    auto *watcher = new QDBusServiceWatcher(WatcherService, bus,
                                            QDBusServiceWatcher::WatchForRegistration |
                                                QDBusServiceWatcher::WatchForUnregistration,
                                            this);
    connect(watcher, &QDBusServiceWatcher::serviceRegistered, this, &Tray::registerWithWatcher);
    connect(watcher, &QDBusServiceWatcher::serviceUnregistered, this, [this] { setAvailable(false); });
    registerWithWatcher();

    bus.connect(PortalService, PortalPath, PortalSettings, "SettingChanged", this,
                SLOT(onPortalSettingChanged(QString, QString, QDBusVariant)));
    QDBusMessage read = QDBusMessage::createMethodCall(PortalService, PortalPath, PortalSettings, "ReadOne");
    read << QStringLiteral("org.freedesktop.appearance") << QStringLiteral("color-scheme");
    auto *pending = new QDBusPendingCallWatcher(bus.asyncCall(read), this);
    connect(pending, &QDBusPendingCallWatcher::finished, this, [this](QDBusPendingCallWatcher *pending) {
        pending->deleteLater();
        const QDBusMessage reply = pending->reply();
        if (reply.type() == QDBusMessage::ReplyMessage && !reply.arguments().isEmpty())
            m_portalScheme = reply.arguments().first().value<QDBusVariant>().variant().toUInt();
        detectLightTheme();
    });
    connect(&m_themeFiles, &QFileSystemWatcher::fileChanged, this, &Tray::detectLightTheme);
    detectLightTheme();
}

void Tray::onPortalSettingChanged(const QString &group, const QString &key, const QDBusVariant &value) {
    if (group != "org.freedesktop.appearance" || key != "color-scheme")
        return;
    m_portalScheme = value.variant().toUInt();
    detectLightTheme();
}

std::optional<bool> Tray::xfcePanelIsLight(const QByteArray &xml) {
    // <property name="panel-1"> holds each panel's settings: dark-mode
    // (bool), and background-style 1 with background-rgba, four doubles,
    // for a color of its own. The first panel that says, wins.
    QXmlStreamReader reader(xml);
    QString panel, list;
    struct Panel {
        std::optional<bool> darkMode;
        bool ownColor = false;
        QList<double> rgba;
    };
    QMap<QString, Panel> panels;
    QStringList order;
    // Said once for every panel, before them.
    std::optional<bool> everyPanelDark;
    while (!reader.atEnd()) {
        reader.readNext();
        if (reader.isStartElement() && reader.name() == u"property") {
            const QString name = reader.attributes().value("name").toString();
            const QString value = reader.attributes().value("value").toString();
            if (name.startsWith("panel-")) {
                panel = name;
                if (!order.contains(name))
                    order << name;
            } else if (name == "dark-mode") {
                if (panel.isEmpty())
                    everyPanelDark = value == "true";
                else
                    panels[panel].darkMode = value == "true";
            } else if (!panel.isEmpty() && name == "background-style") {
                panels[panel].ownColor = value == "1";
            } else if (!panel.isEmpty() && name == "background-rgba") {
                list = panel;
            }
        } else if (reader.isStartElement() && reader.name() == u"value" && !list.isEmpty()) {
            panels[list].rgba << reader.attributes().value("value").toDouble();
        } else if (reader.isEndElement() && reader.name() == u"property" && !list.isEmpty()) {
            list.clear();
        }
    }
    for (const QString &name : std::as_const(order)) {
        const Panel &p = panels[name];
        if (p.ownColor && p.rgba.size() >= 3) {
            const double luminance = .2126 * p.rgba[0] + .7152 * p.rgba[1] + .0722 * p.rgba[2];
            return luminance > .5;
        }
        // Dark mode off means following the theme, not a light panel.
        if (p.darkMode.value_or(false))
            return false;
    }
    if (everyPanelDark.value_or(false))
        return false;
    return std::nullopt;
}

void Tray::detectLightTheme() {
    // The icon sits on the panel, whose color can differ from the theme's:
    // Xubuntu's panel is dark under the light Greybird. Xfce says it.
    const QString config = QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation);
    const QString panelFile = "/xfce4/xfconf/xfce-perchannel-xml/xfce4-panel.xml";
    QStringList panelFiles{config + panelFile};
    // What the user's file doesn't say comes from the distribution's
    // defaults, as xfconf does it.
    for (const QString &dir : qEnvironmentVariable("XDG_CONFIG_DIRS", "/etc/xdg").split(':', Qt::SkipEmptyParts))
        panelFiles << dir + panelFile;
    if (QFile::exists(panelFiles.first()) && !m_themeFiles.files().contains(panelFiles.first()))
        m_themeFiles.addPath(panelFiles.first());
    bool xfce = qEnvironmentVariable("XDG_CURRENT_DESKTOP").contains("XFCE", Qt::CaseInsensitive);
    for (const QString &path : std::as_const(panelFiles)) {
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly))
            continue;
        xfce = true;
        if (const auto light = xfcePanelIsLight(file.readAll())) {
            setLightTheme(*light);
            return;
        }
    }
    // A panel that follows the theme is dark in most of Xfce's, light ones
    // included: Greybird, Xubuntu's, and Arc draw it dark. White, then.
    if (xfce) {
        setLightTheme(false);
        return;
    }

    // 1 is dark, 2 light. Xfce and older desktops leave it at 0, "no
    // preference", even in a light theme.
    if (m_portalScheme == 1 || m_portalScheme == 2) {
        setLightTheme(m_portalScheme == 2);
        return;
    }
    // Then the theme's name: Greybird, Adwaita and Mint-Y are light, their
    // -dark (or -Darker) versions dark.
    static const QRegularExpression dark(QStringLiteral("dark"), QRegularExpression::CaseInsensitiveOption);
    // Xfce keeps its theme in xfconf, which rewrites the file on change.
    const QString xsettings = config + "/xfce4/xfconf/xfce-perchannel-xml/xsettings.xml";
    const QString gtk = config + "/gtk-3.0/settings.ini";
    for (const QString &file : {xsettings, gtk}) {
        if (QFile::exists(file) && !m_themeFiles.files().contains(file))
            m_themeFiles.addPath(file);
    }
    QFile xfconf(xsettings);
    if (xfconf.open(QIODevice::ReadOnly)) {
        static const QRegularExpression themeName(
            QStringLiteral("<property name=\"ThemeName\" type=\"string\" value=\"([^\"]*)\""));
        const auto match = themeName.match(QString::fromUtf8(xfconf.readAll()));
        if (match.hasMatch()) {
            setLightTheme(!match.captured(1).contains(dark));
            return;
        }
    }
    if (QFile::exists(gtk)) {
        QSettings settings(gtk, QSettings::IniFormat);
        settings.beginGroup("Settings");
        const QString name = settings.value("gtk-theme-name").toString();
        const bool preferDark = settings.value("gtk-application-prefer-dark-theme").toString() == "1" ||
                                settings.value("gtk-application-prefer-dark-theme").toBool();
        if (!name.isEmpty() || preferDark) {
            setLightTheme(!preferDark && !name.contains(dark));
            return;
        }
    }
    // Nothing to go by: white, for the dark bars most desktops have.
    setLightTheme(false);
}

void Tray::setLightTheme(bool light) {
    if (light == m_lightTheme)
        return;
    m_lightTheme = light;
    if (m_iconColor == "auto")
        emit NewIcon();
}

void Tray::setSettingsFile(const QString &file) {
    m_settingsFile = file;
    const QString saved = QSettings(file, QSettings::IniFormat).value("tray/iconColor", "auto").toString();
    if (saved != m_iconColor && QStringList{"auto", "white", "dark"}.contains(saved)) {
        m_iconColor = saved;
        emit iconColorChanged();
        emit NewIcon();
    }
}

void Tray::setIconColor(const QString &color) {
    if (color == m_iconColor || !QStringList{"auto", "white", "dark"}.contains(color))
        return;
    m_iconColor = color;
    if (!m_settingsFile.isEmpty())
        QSettings(m_settingsFile, QSettings::IniFormat).setValue("tray/iconColor", color);
    emit iconColorChanged();
    emit NewIcon();
}

QString Tray::statusState() const {
    const QString connection = m_backend->connectionState();
    if (connection == "online")
        return m_backend->status();
    if (connection == "connecting")
        return QStringLiteral("connecting");
    if (m_backend->signedIn() && m_backend->status() != "offline" && !m_backend->errorText().isEmpty())
        return QStringLiteral("error");
    return QStringLiteral("offline");
}

QString Tray::state() const {
    if (m_backend->contacts()->totalUnread() > 0 && m_blinkUnread)
        return QStringLiteral("message-new");
    return statusState();
}

QString Tray::iconName() const {
    // Dark icons for a light theme. "light" goes before "-status-", so the
    // omajim.status bar widget still reads the state from the name.
    const bool darkIcon = m_iconColor == "dark" || (m_iconColor == "auto" && m_lightTheme);
    if (darkIcon)
        return QStringLiteral("omajim-light-status-%1").arg(state());
    return QStringLiteral("omajim-status-%1").arg(state());
}

QString Tray::iconThemePath() const {
    // The tray host looks the icon name up itself, in its own icon theme. An
    // AppImage's icons aren't installed anywhere it looks (XDG_DATA_DIRS in
    // AppRun only reaches us), so it's told where they are.
    const QString appDir = qEnvironmentVariable("APPDIR");
    if (appDir.isEmpty())
        return {};
    const QString icons = QDir(appDir).filePath("usr/share/icons");
    return QDir(icons).exists() ? icons : QString();
}

void Tray::Activate(int, int) {
    emit toggleWindowRequested();
}

void Tray::SecondaryActivate(int, int) {
    emit toggleWindowRequested();
}

void Tray::ContextMenu(int, int) {
    // Hosts draw the menu from /MenuBar themselves.
}

void Tray::Scroll(int, const QString &) {}

void Tray::registerWithWatcher() {
    QDBusMessage call = QDBusMessage::createMethodCall(WatcherService, "/StatusNotifierWatcher", WatcherService,
                                                       "RegisterStatusNotifierItem");
    call << m_serviceName;
    auto *pending = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(call), this);
    connect(pending, &QDBusPendingCallWatcher::finished, this, [this](QDBusPendingCallWatcher *pending) {
        setAvailable(!pending->isError());
        pending->deleteLater();
    });
}

void Tray::setAvailable(bool available) {
    if (available == m_available)
        return;
    m_available = available;
    emit availableChanged();
}

void Tray::setBackend(Backend *backend) {
    for (const auto &connection : std::as_const(m_watching))
        disconnect(connection);
    m_watching.clear();
    m_backend = backend;
    m_menu.setBackend(backend);
    auto both = [this] {
        refresh();
        m_menu.refresh();
    };
    m_watching << connect(backend, &Backend::connectionStateChanged, this, &Tray::refresh)
               << connect(backend, &Backend::errorTextChanged, this, &Tray::refresh)
               << connect(backend->contacts(), &ContactModel::totalUnreadChanged, this, &Tray::refresh)
               << connect(backend, &Backend::statusChanged, this, both)
               << connect(backend, &Backend::customStatusesChanged, &m_menu, &TrayMenu::refresh)
               << connect(backend, &Backend::signedInChanged, this, both);
    refresh();
}

void Tray::refresh() {
    const bool hasUnread = m_backend->contacts()->totalUnread() > 0;
    if (hasUnread) {
        if (!m_blinkTimer.isActive()) {
            m_blinkUnread = true;
            m_blinkTimer.start();
        }
    } else if (m_blinkTimer.isActive() || m_blinkUnread) {
        m_blinkTimer.stop();
        m_blinkUnread = false;
    }
    const QString current = state();
    if (current == m_lastState)
        return;
    m_lastState = current;
    emit NewIcon();
}
