#include "backend.h"
#include "loginlink.h"
#include "whatsappclient.h"

#include <QCollator>
#include <QDnsLookup>
#include <QElapsedTimer>
#include <QCryptographicHash>
#include <QMimeDatabase>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QRegularExpression>
#include <QSaveFile>
#include <QClipboard>
#include <QtGlobal>
#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
#include <QProcess>
#elif defined(Q_OS_LINUX) && !defined(Q_OS_ANDROID)
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusUnixFileDescriptor>
#endif
#include <QBuffer>
#include <QImage>
#include <QImageReader>
#include <QPainter>
#include <QMimeData>
#include <QDesktopServices>
#include <QDomElement>
#include <QXmlStreamWriter>
#include <QGuiApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSslConfiguration>
#include <QStandardPaths>
#include <QUrl>
#include <QUrlQuery>
#include <QTimeZone>
#include <QUuid>

#include <QXmppAuthenticationError.h>
#include <QXmppCarbonManagerV2.h>
#include <QXmppClient.h>
#include <QXmppConfiguration.h>
#include <QXmppMamManager.h>
#include <QXmppDiscoveryIq.h>
#include <QXmppDiscoveryManager.h>
#include <QXmppHttpUploadManager.h>
#include <QXmppIq.h>
#include <QXmppLogger.h>
#include <QXmppFallback.h>
#include <QXmppMessage.h>
#include <QXmppMessageReaction.h>
#include <QXmppMessageRetraction.h>
#include <QXmppMessageReceiptManager.h>
#include <QXmppMucData.h>
#include <QXmppMucManagerV2.h>
#include <QXmppPepBookmarkManager.h>
#include <QXmppPubSubBaseItem.h>
#include <QXmppPubSubEvent.h>
#include <QXmppPubSubEventHandler.h>
#include <QXmppPubSubManager.h>
#include <QXmppPubSubNodeConfig.h>
#include <QXmppPingIq.h>
#include <QXmppMucForms.h>
#include <QXmppXmlElement.h>
#include <QXmppBitsOfBinaryContentId.h>
#include <QXmppBitsOfBinaryDataList.h>
#include <QXmppBitsOfBinaryIq.h>
#include <QXmppPresence.h>
#include <QXmppRosterManager.h>
#include <QXmppSocks.h>
#include <QXmppTask.h>
#include <QXmppTransferManager.h>
#include <QXmppStanzaId.h>
#include <QXmppUri.h>
#include <QXmppUtils.h>
#include <QXmppVCardIq.h>
#include <QXmppVersionManager.h>
#include <QXmppVCardManager.h>

#include "filepicker.h"
#include "files.h"
#include "firewall.h"
#include "gajimimport.h"
#include "richtext.h"
#include "notifier.h"
#include "rosterstore.h"
#include "textformat.h"
#include "secretstore.h"

static const int HistoryLimit = 300;

// For diagnosing a slow sign-in: OMAJIM_DEBUG=1 prints when each step
// happens, counted from startup. Never the stanzas themselves, since
// authentication carries the password.
static bool tracing() {
    static const bool enabled = qEnvironmentVariableIsSet("OMAJIM_DEBUG");
    return enabled;
}

static void trace(const QString &step) {
    static QElapsedTimer clock = [] {
        QElapsedTimer timer;
        timer.start();
        return timer;
    }();
    if (tracing())
        fprintf(stderr, "[omajim %6lld ms] %s\n", clock.elapsed(), qPrintable(step));
}

// Contacts connect to this port to fetch a file sent directly. QXmpp picks a
// random one, which no firewall rule can allow, so use a fixed port, the one
// the Python Omajim used, and an existing ufw rule keeps working.
static const quint16 DirectTransferPort = 28011;

// Messages per archive request.
static const int ArchivePageSize = 100;

// How far back the first sync of an account goes, in days, as Gajim's: so
// history from years back doesn't download on the first sign-in.
static const int FirstSyncDays = 7;

// Omajim's mark on a forwarded message, so another Omajim shows it as one;
// other clients ignore it and show the text, header and all.
static const QString ForwardedNamespace = QStringLiteral("https://github.com/higorhgon/omajim/forwarded");

static bool isForwarded(const QXmppMessage &message) {
    for (const auto &element : message.extensions().getAll<QXmpp::Xml::Element>())
        if (element.tag() == "forwarded" && element.xmlns() == ForwardedNamespace)
            return true;
    return false;
}

// The formatted text a message came with, if not absurdly long.
static QString receivedXhtml(const QXmppMessage &message) {
    const QString xhtml = message.xhtml();
    return xhtml.size() <= 64 * 1024 ? xhtml : QString();
}

static void markForwarded(QXmppMessage &message) {
    message.extensions().add(QXmpp::Xml::Element(QStringLiteral("forwarded"), ForwardedNamespace));
}

// Lines of history to ask a room for the first time we join it.
static const int RoomHistoryStanzas = 50;

// Pictures larger than this aren't fetched just to preview them.
static const qint64 PreviewLimit = 10 * 1024 * 1024;

// Asks when someone was last around (XEP-0012 Last Activity); sent to a
// bare address, their server answers for the time since they signed out.
class LastActivityIq : public QXmppIq {
protected:
    void toXmlElementFromChild(QXmlStreamWriter *writer) const override {
        writer->writeStartElement(QStringLiteral("query"));
        writer->writeDefaultNamespace(QStringLiteral("jabber:iq:last"));
        writer->writeEndElement();
    }
};

namespace {

const QString StickerPepNode = QStringLiteral("urn:omajim:stickers:1");

struct SyncedSticker {
    QString shortcut;
    QString cid;
    QString url;
    QByteArray inlineData;
};

// Message Displayed Synchronization (XEP-0490): how far each chat was read,
// one item per chat in a node of our own, so our other devices (Gajim,
// Conversations…) stop counting what was read here, and we what was read
// there.
const QString DisplayedPepNode = QStringLiteral("urn:xmpp:mds:displayed:0");
const QString StanzaIdNamespace = QStringLiteral("urn:xmpp:sid:0");

// <item id='chat'><displayed><stanza-id id='…' by='…'/></displayed></item>
class DisplayedPubSubItem : public QXmppPubSubBaseItem {
public:
    QString stanzaId;
    QString by;

    static bool isItem(const QDomElement &element) {
        return QXmppPubSubBaseItem::isItem(element, [](const QDomElement &payload) {
            return payload.tagName() == QLatin1String("displayed") && payload.namespaceURI() == DisplayedPepNode;
        });
    }

protected:
    void parsePayload(const QDomElement &payload) override {
        for (QDomElement el = payload.firstChildElement(QStringLiteral("stanza-id")); !el.isNull();
             el = el.nextSiblingElement(QStringLiteral("stanza-id"))) {
            if (el.namespaceURI() != StanzaIdNamespace)
                continue;
            stanzaId = el.attribute(QStringLiteral("id"));
            by = el.attribute(QStringLiteral("by"));
            return;
        }
    }

    void serializePayload(QXmlStreamWriter *writer) const override {
        writer->writeStartElement(QStringLiteral("displayed"));
        writer->writeDefaultNamespace(DisplayedPepNode);
        writer->writeStartElement(QStringLiteral("stanza-id"));
        writer->writeDefaultNamespace(StanzaIdNamespace);
        writer->writeAttribute(QStringLiteral("id"), stanzaId);
        writer->writeAttribute(QStringLiteral("by"), by);
        writer->writeEndElement();
        writer->writeEndElement();
    }
};

// Asks for the node's news in our capabilities (+notify) and hands each
// chat's new place over as it comes.
class DisplayedSync : public QXmppClientExtension, public QXmppPubSubEventHandler {
public:
    std::function<void(const QString &service, const QString &chat, const QString &stanzaId)> onDisplayed;

    QStringList discoveryFeatures() const override { return {DisplayedPepNode + QStringLiteral("+notify")}; }

    bool handlePubSubEvent(const QDomElement &element, const QString &service, const QString &node) override {
        if (node != DisplayedPepNode)
            return false;
        if (!QXmppPubSubEvent<DisplayedPubSubItem>::isPubSubEvent(element))
            return true;
        QXmppPubSubEvent<DisplayedPubSubItem> event;
        event.parse(element);
        for (const DisplayedPubSubItem &item : event.items())
            if (onDisplayed && !item.id().isEmpty() && !item.stanzaId.isEmpty())
                onDisplayed(service, item.id(), item.stanzaId);
        return true;
    }
};

// Armazena toda a lista de figurinhas em um único item PEP (id="current"),
// evitando o limite padrão max_items=1 do mod_pep do Prosody.
class StickerListPubSubItem : public QXmppPubSubBaseItem {
public:
    QList<SyncedSticker> stickers;

    static bool isItem(const QDomElement &element) {
        return QXmppPubSubBaseItem::isItem(element, [](const QDomElement &payload) {
            return payload.tagName() == QLatin1String("stickers")
                && payload.namespaceURI() == StickerPepNode;
        });
    }

protected:
    void parsePayload(const QDomElement &payload) override {
        stickers.clear();
        for (QDomElement el = payload.firstChildElement(QStringLiteral("sticker")); !el.isNull();
             el = el.nextSiblingElement(QStringLiteral("sticker"))) {
            SyncedSticker s;
            s.shortcut = el.attribute(QStringLiteral("shortcut"));
            s.cid = el.attribute(QStringLiteral("cid"));
            s.url = el.attribute(QStringLiteral("url"));
            const QString b64 = el.text().trimmed();
            if (!b64.isEmpty())
                s.inlineData = QByteArray::fromBase64(b64.toLatin1());
            if (!s.cid.isEmpty())
                stickers << s;
        }
    }

    void serializePayload(QXmlStreamWriter *writer) const override {
        writer->writeStartElement(QStringLiteral("stickers"));
        writer->writeDefaultNamespace(StickerPepNode);
        for (const SyncedSticker &s : stickers) {
            writer->writeStartElement(QStringLiteral("sticker"));
            if (!s.shortcut.isEmpty())
                writer->writeAttribute(QStringLiteral("shortcut"), s.shortcut);
            if (!s.cid.isEmpty())
                writer->writeAttribute(QStringLiteral("cid"), s.cid);
            if (!s.url.isEmpty())
                writer->writeAttribute(QStringLiteral("url"), s.url);
            if (!s.inlineData.isEmpty())
                writer->writeCharacters(QString::fromLatin1(s.inlineData.toBase64()));
            writer->writeEndElement();
        }
        writer->writeEndElement();
    }
};

} // namespace

Backend::Backend(const QString &configDirectory, const QString &dataDirectory, FilePicker *filePicker,
                 SecretStore *secrets, Notifier *notifier, QObject *parent, const QString &downloadDirectory)
    : QObject(parent),
      m_settings(QDir(configDirectory).filePath("omajim.conf"), QSettings::IniFormat),
      m_dataDirectory(dataDirectory),
      m_downloadDirectory(downloadDirectory),
      m_filePicker(filePicker),
      m_secrets(secrets),
      m_notifier(notifier),
      m_client(std::make_unique<QXmppClient>()),
      m_smileys(SmileyStore::shared(QDir(dataDirectory).filePath("smileys"))) {
    trace("start");
    if (tracing()) {
        auto *logger = new QXmppLogger(this);
        logger->setLoggingType(QXmppLogger::SignalLogging);
        logger->setMessageTypes(QXmppLogger::InformationMessage | QXmppLogger::WarningMessage);
        connect(logger, &QXmppLogger::message, this, [](QXmppLogger::MessageType, const QString &text) {
            trace("qxmpp: " + text);
        });
        m_client->setLogger(logger);
    }
    m_jid = m_settings.value("account/jid").toString();
    m_enabled = !m_settings.value("disabled/" + m_jid).toBool();
    m_contacts.setBrowsing(m_settings.value("ui/showAllContacts", false).toBool());
    // Off at first, as Pidgin's Show Offline Buddies.
    m_contacts.setShowOffline(m_settings.value("ui/showOffline", false).toBool());
    m_messages.setSenderFormatter([this](const QString &s) { return senderDisplayName(s); });
    connect(&m_contacts, &ContactModel::showOfflineChanged, this,
            [this] { m_settings.setValue("ui/showOffline", m_contacts.showOffline()); });
    m_sidebarCollapsed = m_settings.value("ui/sidebarCollapsed", false).toBool();
    m_voiceSpeed = m_settings.value("ui/voiceSpeed", 1.0).toDouble();
    if (m_voiceSpeed < 1.25)
        m_voiceSpeed = 1.0;
    else if (m_voiceSpeed < 1.75)
        m_voiceSpeed = 1.5;
    else
        m_voiceSpeed = 2.0;
    m_status = m_settings.value("account/status", "online").toString();
    m_statusMessage = m_settings.value("account/statusMessage").toString();

    // Contacts' clients show who they talk to: Omajim, not QXmpp's defaults.
    if (auto *version = m_client->findExtension<QXmppVersionManager>()) {
        version->setClientName("Omajim");
        version->setClientVersion(QCoreApplication::applicationVersion());
    }
    if (auto *disco = m_client->findExtension<QXmppDiscoveryManager>()) {
        disco->setClientName("Omajim");
        disco->setClientCategory("client");
        disco->setClientType("pc");
        disco->setClientCapabilitiesNode("https://github.com/higorhgon/omajim");
    }
    m_roster = m_client->findExtension<QXmppRosterManager>();
    // The roster lives in the account's database between runs.
    m_roster->setStorage(std::make_unique<RosterStore>(&m_history));
    m_client->addNewExtension<QXmppCarbonManagerV2>();
    m_mam = m_client->addNewExtension<QXmppMamManager>();
    m_vcards = m_client->findExtension<QXmppVCardManager>();
    if (!m_vcards)
        m_vcards = m_client->addNewExtension<QXmppVCardManager>();
    connect(m_client.get(), &QXmppClient::presenceReceived, this, &Backend::handleAvatarHash);
    auto *smileyResponder = m_client->addNewExtension<SmileyResponder>(m_smileys);
    connect(smileyResponder, &SmileyResponder::remoteStickerReceived, this, &Backend::applyRemoteSticker);
    connect(m_smileys, &SmileyStore::stickerAdded, this, [this](const QString &, const QString &) {
        if (m_client->state() == QXmppClient::ConnectedState)
            publishAllStickers();
    });
    connect(m_smileys, &SmileyStore::stickerRemoved, this, [this](const QString &, const QString &) {
        if (m_client->state() == QXmppClient::ConnectedState)
            publishAllStickers();
    });

    auto *receipts = m_client->addNewExtension<QXmppMessageReceiptManager>();
    connect(receipts, &QXmppMessageReceiptManager::messageDelivered, this, [this](const QString &jid, const QString &id) {
        const QString peer = QXmppUtils::jidToBareJid(jid).toLower();
        if (m_history.markDelivered(peer, id) && peer == m_currentChat)
            m_messages.markDelivered(id);
    });

    // Group chats (XEP-0045), and the rooms kept as bookmarks on the server
    // (XEP-0402), which needs PubSub underneath.
    m_pubsub = m_client->addNewExtension<QXmppPubSubManager>();
    auto *displayed = m_client->addNewExtension<DisplayedSync>();
    displayed->onDisplayed = [this](const QString &service, const QString &chat, const QString &stanzaId) {
        // Only our own account's node says what we read.
        if (QXmppUtils::jidToBareJid(service).toLower() == m_jid)
            applyDisplayed(normalizedJid(chat), stanzaId);
    };
    // A conversation (re)loaded: who read how far in it, if it's a group.
    connect(&m_messages, &QAbstractItemModel::modelReset, this, &Backend::refreshReaders);
    m_displayedTimer = new QTimer(this);
    m_displayedTimer->setSingleShot(true);
    // Read a while, then told: a burst of lines is one publish.
    m_displayedTimer->setInterval(2000);
    connect(m_displayedTimer, &QTimer::timeout, this, [this] {
        const QSet<QString> chats = std::exchange(m_displayedQueue, {});
        for (const QString &chat : chats) {
            publishDisplayed(chat);
            if (m_rooms.contains(chat))
                sendRoomMarker(chat);
        }
    });
    m_bookmarks = m_client->addNewExtension<QXmppPepBookmarkManager>();
    m_muc = m_client->addNewExtension<QXmppMucManagerV2>();
    auto loadBookmarks = [this](const QList<QXmppMucBookmark> &bookmarks) {
        for (const QXmppMucBookmark &bookmark : bookmarks) {
            const QString jid = bookmark.jid().toLower();
            addRoom(jid, {bookmark.name(), bookmark.nick(), bookmark.password(), bookmark.autojoin()});
            if (bookmark.autojoin())
                enterRoom(jid);
        }
    };
    connect(m_bookmarks, &QXmppPepBookmarkManager::bookmarksReset, this, [this, loadBookmarks] {
        trace("bookmarks: loaded");
        if (const auto &bookmarks = m_bookmarks->bookmarks())
            loadBookmarks(*bookmarks);
    });
    connect(m_bookmarks, &QXmppPepBookmarkManager::bookmarksAdded, this, loadBookmarks);
    connect(m_bookmarks, &QXmppPepBookmarkManager::bookmarksChanged, this,
            [loadBookmarks](const QList<QXmppPepBookmarkManager::BookmarkChange> &changes) {
                QList<QXmppMucBookmark> updated;
                for (const auto &change : changes)
                    updated << change.newBookmark;
                loadBookmarks(updated);
            });
    // Removed from another device: leave here too.
    connect(m_bookmarks, &QXmppPepBookmarkManager::bookmarksRemoved, this, [this](const QList<QString> &jids) {
        for (const QString &jid : jids)
            if (m_rooms.contains(jid.toLower()))
                leaveRoom(jid.toLower());
    });

    connect(m_muc, &QXmppMucManagerV2::messageReceived, this, [this](const QString &room, const QXmppMessage &message) {
        ingestRoomMessage(room.toLower(), message, Delivery::Live);
    });
    // A moderator's removal, checked by QXmpp to come from the room; one's
    // own retraction comes with its sender, in ingestRoomMessage().
    connect(m_muc, &QXmppMucManagerV2::messageRetracted, this,
            [this](const QString &room, const QXmppMessageRetraction &retraction) {
                if (!retraction.moderation())
                    return;
                const QString jid = room.toLower();
                const HistoryEntry entry = m_history.findByAnyId(jid, retraction.retractedId());
                if (entry.id == 0)
                    return;
                markRevoked(entry, true, retraction.moderation()->reason());
                refreshActivity(jid);
            });
    connect(m_muc, &QXmppMucManagerV2::roomHistoryReceived, this,
            [this](const QString &room, const QList<QXmppMessage> &messages) {
                for (const QXmppMessage &message : messages)
                    ingestRoomMessage(room.toLower(), message, Delivery::ArchivedSilently);
                if (m_reloadCurrentChat && !m_currentChat.isEmpty())
                    m_messages.reset(m_history.recent(m_currentChat, HistoryLimit));
                m_reloadCurrentChat = false;
            });
    connect(m_muc, &QXmppMucManagerV2::participantJoined, this,
            [this](const QString &room, const QXmppMucParticipant &) { refreshRoom(room.toLower()); });
    connect(m_muc, &QXmppMucManagerV2::participantLeft, this,
            [this](const QString &room, const QXmppMucParticipant &, QXmpp::Muc::LeaveReason) { refreshRoom(room.toLower()); });
    connect(m_muc, &QXmppMucManagerV2::removedFromRoom, this,
            [this](const QString &roomJid, QXmpp::Muc::LeaveReason reason, const std::optional<QXmpp::Muc::Destroy> &) {
                const QString room = roomJid.toLower();
                trace(QStringLiteral("muc: removed from %1, reason %2").arg(room).arg(int(reason)));
                m_contacts.setPresence(room, "offline", {});
                const QString name = m_contacts.nameOf(room);
                switch (reason) {
                case QXmpp::Muc::LeaveReason::Kicked: setError(tr("You were removed from %1.").arg(name)); break;
                case QXmpp::Muc::LeaveReason::Banned: setError(tr("You were banned from %1.").arg(name)); break;
                case QXmpp::Muc::LeaveReason::RoomDestroyed: setError(tr("%1 was closed.").arg(name)); break;
                case QXmpp::Muc::LeaveReason::AffiliationChanged:
                case QXmpp::Muc::LeaveReason::MembersOnly:
                    setError(tr("%1 is now for members only, and you aren't one.").arg(name));
                    break;
                case QXmpp::Muc::LeaveReason::ConnectionLost:
                    // Our stream went down: reconnecting enters every room.
                    // But QXmpp says this too when the room stops answering
                    // our self-ping (XEP-0410) while we're still connected.
                    if (!m_client->isAuthenticated())
                        break;
                    [[fallthrough]];
                case QXmpp::Muc::LeaveReason::ServiceShutdown:
                case QXmpp::Muc::LeaveReason::Error:
                    // The service restarting, or the room no longer
                    // answering our self-ping (XEP-0410): back in shortly,
                    // with "Not in the room" in the header meanwhile.
                    trace("muc: dropped from " + room + ", rejoining");
                    scheduleRejoin(room);
                    break;
                default: break;
                }
                if (room == m_currentChat)
                    emit participantsChanged();
            });
    connect(m_muc, &QXmppMucManagerV2::invitationReceived, this,
            [this](const QString &room, const QXmpp::Muc::Invite &invite, const QString &password) {
                addInvitation(room, invite.from(), invite.reason(), password, true);
            });
    connect(m_muc, &QXmppMucManagerV2::directInvitationReceived, this,
            [this](const QXmpp::Muc::DirectInvitation &invitation, const QString &from, const QXmppMessage &) {
                addInvitation(invitation.jid(), from, invitation.reason(), invitation.password(), false);
            });

    // Files through the server share one network manager, which trusts the
    // certificates the user accepted for the XMPP server too.
    m_network = new QNetworkAccessManager(this);
    connect(m_network, &QNetworkAccessManager::sslErrors, this, [this](QNetworkReply *reply, const QList<QSslError> &errors) {
        if (trustsCertificateOf(errors))
            reply->ignoreSslErrors(errors);
    });
    m_uploads = m_client->addNewExtension<QXmppHttpUploadManager>(m_network);
    connect(m_uploads, &QXmppHttpUploadManager::supportChanged, this, &Backend::uploadSupportChanged);

    // Some clients never send "paused", so a typing notice fades on its own.
    m_typingExpiry = new QTimer(this);
    m_typingExpiry->setInterval(5000);
    connect(m_typingExpiry, &QTimer::timeout, this, [this] {
        const QDateTime now = QDateTime::currentDateTimeUtc();
        bool changed = false;
        for (auto it = m_typing.begin(); it != m_typing.end();) {
            if (it.value() < now) {
                it = m_typing.erase(it);
                changed = true;
            } else {
                ++it;
            }
        }
        if (m_typing.isEmpty())
            m_typingExpiry->stop();
        if (changed)
            emit typingChanged();
    });
    m_draftTimer = new QTimer(this);
    m_draftTimer->setSingleShot(true);
    m_draftTimer->setInterval(1000);
    connect(m_draftTimer, &QTimer::timeout, this, &Backend::saveDrafts);
    m_pauseTimer = new QTimer(this);
    m_pauseTimer->setSingleShot(true);
    m_pauseTimer->setInterval(5000);
    connect(m_pauseTimer, &QTimer::timeout, this, [this] { sendChatState(QXmppMessage::Paused); });

    // Timers stop while suspended, so it checks the date instead of
    // waiting for midnight.
    auto *dayTimer = new QTimer(this);
    dayTimer->setInterval(60000);
    connect(dayTimer, &QTimer::timeout, this, [this] {
        const QDate today = QDate::currentDate();
        if (today == m_today)
            return;
        m_today = today;
        emit todayChanged();
    });
    dayTimer->start();
    m_transfers = m_client->addNewExtension<QXmppTransferManager>();
    if (auto *socks = m_transfers->findChild<QXmppSocksServer *>()) {
        socks->close();
        // Another program on the port (the Python Omajim, say) shouldn't
        // stop direct transfers; they work on any port the firewall allows.
        if (!socks->listen(DirectTransferPort))
            socks->listen();
        m_socks = socks;
    }

    connect(m_client.get(), &QXmppClient::stateChanged, this, [this](QXmppClient::State state) {
        trace(QStringLiteral("state: %1").arg(state == QXmppClient::ConnectedState ? "connected"
                                              : state == QXmppClient::ConnectingState ? "connecting" : "disconnected"));
        if (state == QXmppClient::DisconnectedState) {
            m_contacts.setAllOffline();
            emit currentChatChanged();
            emit lastSeenChanged();
        }
        if (state == QXmppClient::ConnectedState) {
            dismissError();
            // An account is kept once it signs in, not at a mistyped try.
            const QStringList kept = m_settings.value("accounts/list").toStringList();
            if (!kept.contains(m_jid)) {
                m_settings.setValue("accounts/list", kept + QStringList{m_jid});
                emit accountsChanged();
            }
            // Whatever arrived while we were away, or went through another
            // of the account's devices.
            syncArchive(m_settings.value("archive/" + m_jid + "/last").toString().isEmpty());
            discoverProxy();
            refreshOwnVCard();
            if (m_reconnectTimer)
                m_reconnectTimer->stop();
            m_reconnectFailures = 0;
            // Aguarda o disco#info do HTTP File Upload antes de sincronizar figurinhas.
            QTimer::singleShot(1500, this, &Backend::syncStickers);
            sendPending();
            recoverDroppedMessages();
            // The bookmarks bring their rooms back too, but a server without
            // bookmarks still has the rooms joined in this session.
            for (auto it = m_rooms.begin(); it != m_rooms.end(); ++it) {
                // The nickname we chose may be free again.
                it->fallbackNickname.clear();
                if (it->autojoin)
                    enterRoom(it.key());
            }
        }
        if (state == QXmppClient::DisconnectedState) {
            m_joiningRooms.clear();
            // Reconnecting enters every room anyway, with fresh waits.
            m_rejoinPending.clear();
            m_rejoinAttempts.clear();
            // Whatever was on its way unconfirmed goes again on reconnecting.
            m_sending.clear();
        }
        emit connectionStateChanged();
    });
    m_reconnectTimer = new QTimer(this);
    m_reconnectTimer->setSingleShot(true);
    m_reconnectTimer->setInterval(5000);
    connect(m_reconnectTimer, &QTimer::timeout, this, [this] {
        if (m_signedIn && !m_password.isEmpty() && m_status != "offline"
            && m_pendingCertificate.isNull()
            && m_client->state() == QXmppClient::DisconnectedState) {
            connectToServer();
        }
    });

    connect(m_client.get(), &QXmppClient::errorOccurred, this, [this](const QXmppError &error) {
        if (error.holdsType<QXmpp::AuthenticationError>()) {
            // A rejected password won't start working on a retry, so stop
            // reconnecting and ask for it again.
            m_reconnectTimer->stop();
            m_client->disconnectFromServer();
            m_password.clear();
            setSignedIn(false);
            setError(tr("The server didn't accept the password for %1.").arg(m_jid));
            return;
        }
        if (m_pendingCertificate.isNull()) {
            ++m_reconnectFailures;
            const bool canRetry = m_signedIn && !m_password.isEmpty() && m_status != "offline";
#ifdef Q_OS_ANDROID
            // Em segundo plano no Android o sistema suspende a rede; não exibimos
            // banner de erro enquanto o app está fora da tela.
            if (!m_windowActive) {
                if (canRetry && !m_reconnectTimer->isActive()) {
                    m_reconnectTimer->start(10000);
                    emit connectionStateChanged();
                }
                return;
            }
#endif
            if (canRetry && m_reconnectFailures == 1) {
                // Primeira falha transitória (ex.: DNS/rede acordando ao abrir o app):
                // tenta reconectar rápido em silêncio (o cabeçalho já mostra "Connecting…")
                // e só exibe o banner de erro se o retry também falhar.
                m_reconnectTimer->start(2000);
                emit connectionStateChanged();
            } else {
                setError(tr("Connection problem: %1").arg(error.description));
                if (canRetry && !m_reconnectTimer->isActive()) {
                    m_reconnectTimer->start(5000);
                    emit connectionStateChanged();
                }
            }
        }
    });
    connect(m_client.get(), &QXmppClient::sslErrors, this, [this](const QList<QSslError> &errors) {
        for (const QSslError &error : errors) {
            if (error.certificate().isNull())
                continue;
            // The same handshake can report it more than once.
            if (m_pendingCertificate == error.certificate())
                return;
            // Stop before authenticating: the password must never go to a
            // server whose certificate the user hasn't accepted. Left
            // unignored, the socket aborts the handshake on its own when this
            // returns; disconnecting here, inside the signal, would flush the
            // socket, resume the handshake and report the errors again, over
            // and over until the stack runs out. So only the reconnecting is
            // stopped, right after.
            m_reconnectTimer->stop();
            QTimer::singleShot(0, this, [this] { m_client->disconnectFromServer(); });
            m_pendingCertificate = error.certificate();
            setError(tr("The server's certificate isn't trusted: %1").arg(error.errorString()));
            emit certificateChanged();
            return;
        }
    });
    connect(m_client.get(), &QXmppClient::messageReceived, this,
            [this](const QXmppMessage &message) { ingest(message, Delivery::Live); });

    connect(m_roster, &QXmppRosterManager::rosterReceived, this, &Backend::syncRoster);
    connect(m_roster, &QXmppRosterManager::itemAdded, this, &Backend::showContact);
    connect(m_roster, &QXmppRosterManager::itemChanged, this, &Backend::showContact);
    connect(m_roster, &QXmppRosterManager::itemRemoved, this, [this](const QString &jid) {
        m_knownContacts.remove(jid);
        m_contacts.remove(jid);
        if (jid == m_currentChat)
            closeChat();
    });
    connect(m_roster, &QXmppRosterManager::presenceChanged, this,
            [this](const QString &jid, const QString &) { refreshPresence(jid); });
    connect(m_roster, &QXmppRosterManager::subscriptionRequestReceived, this,
            [this](const QString &jid, const QXmppPresence &) {
                if (m_requests.contains(jid))
                    return;
                m_requests << jid;
                emit subscriptionRequestsChanged();
            });

    connect(m_transfers, &QXmppTransferManager::fileReceived, this, [this](QXmppTransferJob *job) {
        HistoryEntry entry;
        entry.peer = QXmppUtils::jidToBareJid(job->jid());
        entry.kind = "file";
        entry.body = Files::safeFileName(job->fileName());
        entry.fileSize = job->fileSize();
        entry.state = "offered";
        if (!addEntry(entry)) {
            job->abort();
            return;
        }
        m_jobs.insert(entry.id, {job, entry.peer, {}, {}, false});
        watchTransfer(entry.id, job);
    });

    connect(&m_contacts, &ContactModel::contactChanged, this, [this](const QString &jid) {
        if (jid == m_currentChat)
            emit currentChatChanged();
    });

    if (m_filePicker) {
        // The picker is every account's: only the one that asked answers.
        connect(m_filePicker, &FilePicker::picked, this, [this](const QString &path) {
            if (!m_picking)
                return;
            m_picking = false;
            if (path.isEmpty())
                return;
            if (m_pickMethod == "avatar")
                setAvatar(path);
            else if (m_pickMethod == "smiley")
                emit smileyPicturePicked(path);
            else
                sendFile(path, m_pickMethod);
        });
        connect(m_filePicker, &FilePicker::pickedMultiple, this, [this](const QStringList &paths) {
            if (!m_picking)
                return;
            m_picking = false;
            for (const QString &path : paths) {
                if (path.isEmpty())
                    continue;
                if (m_pickMethod == "avatar") {
                    setAvatar(path);
                    break;
                }
                if (m_pickMethod == "smiley") {
                    emit smileyPicturePicked(path);
                    break;
                }
                sendFile(path, m_pickMethod);
            }
        });
        connect(m_filePicker, &FilePicker::failed, this, [this](const QString &error) {
            if (m_picking || !m_saveSource.isEmpty())
                setError(error);
            m_picking = false;
        });
        connect(m_filePicker, &FilePicker::savePicked, this, [this](const QString &target) {
            const QString source = m_saveSource;
            m_saveSource.clear();
            if (target.isEmpty() || source.isEmpty() || target == source)
                return;
            // Written beside the target and renamed, so a failed copy never
            // leaves half a file.
            QFile in(source);
            QSaveFile out(target);
            if (!in.open(QIODevice::ReadOnly) || !out.open(QIODevice::WriteOnly)) {
                setError(tr("%1 couldn't be saved to %2.").arg(QFileInfo(source).fileName(), target));
                return;
            }
            while (!in.atEnd())
                if (out.write(in.read(1 << 20)) < 0)
                    break;
            if (!out.commit())
                setError(tr("%1 couldn't be saved to %2.").arg(QFileInfo(source).fileName(), target));
        });
    }
    if (m_notifier) {
        // Each account's notifications start with its address.
        connect(m_notifier, &Notifier::activated, this, [this](const QString &key) {
            const QString prefix = m_jid + "\n";
            if (m_jid.isEmpty() || !key.startsWith(prefix))
                return;
            const QString what = key.mid(prefix.size());
            if (what.contains('@') && !what.contains(':'))
                openChat(what);
            emit raiseRequested();
        });
    }
}

Backend::~Backend() {
    saveDrafts();
    if (m_wa)
        m_wa->stop();
    // Leave cleanly so the server sends "offline" to contacts right away.
    if (m_client->isConnected())
        m_client->disconnectFromServer();
}

void Backend::start() {
    adoptGajim();
    if (m_jid.isEmpty())
        return;
    if (isWhatsApp()) {
        openHistory();
        setSignedIn(true);
        if (m_enabled)
            connectToServer();
        return;
    }
    if (!m_secrets)
        return;
    // Without a saved password: asked for in the window; an account that's
    // off just shows its conversations.
    if (!savePassword()) {
        if (!m_enabled) {
            openHistory();
            setSignedIn(true);
        }
        emit signedInChanged();
        return;
    }
    m_starting = true;
    emit signedInChanged();
    trace("keyring: looking up the password");
    const QString account = m_jid;
    auto signIn = [this, account](const QString &password) {
        m_starting = false;
        if (account != m_jid)
            return;
        if (password.isEmpty() && m_enabled) {
            emit signedInChanged();
            return;
        }
        m_password = password;
        openHistory();
        setSignedIn(true);
        connectToServer();
    };
    m_secrets->lookup(m_jid, [this, account, signIn](const QString &password, const QString &error) {
        trace("keyring: done");
        if (!error.isEmpty())
            setError(error);
        // An account taken over from Gajim signs in with Gajim's password
        // the first time, kept from then on as Omajim's own.
        if (password.isEmpty() && error.isEmpty() && m_settings.value("gajim/accounts").toStringList().contains(account)) {
            m_secrets->lookupGajim(account, [this, account, signIn](const QString &gajimPassword, const QString &) {
                if (!gajimPassword.isEmpty())
                    m_secrets->store(account, gajimPassword, [this](const QString &error) {
                        if (!error.isEmpty())
                            setError(error);
                    });
                signIn(gajimPassword);
            });
            return;
        }
        signIn(password);
    });
}

quint16 Backend::directTransferPort() const {
    return m_socks ? m_socks->serverPort() : 0;
}

QString Backend::host() const {
    return m_settings.value("hosts/" + m_jid).toString();
}

int Backend::awayMinutes() const {
    return m_settings.value("idle/awayMinutes", 5).toInt();
}

void Backend::setAwayMinutes(int minutes) {
    if (minutes == awayMinutes() || minutes < 0)
        return;
    m_settings.setValue("idle/awayMinutes", minutes);
    emit idleTimesChanged();
}

int Backend::xaMinutes() const {
    return m_settings.value("idle/xaMinutes", 15).toInt();
}

void Backend::setXaMinutes(int minutes) {
    if (minutes == xaMinutes() || minutes < 0)
        return;
    m_settings.setValue("idle/xaMinutes", minutes);
    emit idleTimesChanged();
}

bool Backend::notifications() const {
    return m_settings.value("ui/notifications", true).toBool();
}

void Backend::setNotifications(bool on) {
    if (on == notifications())
        return;
    m_settings.setValue("ui/notifications", on);
    emit notificationsChanged();
}

bool Backend::soundOnMessage() const {
    return m_settings.value("ui/soundOnMessage", false).toBool();
}

void Backend::setSoundOnMessage(bool on) {
    if (on == soundOnMessage())
        return;
    m_settings.setValue("ui/soundOnMessage", on);
    emit soundOnMessageChanged();
}

bool Backend::openOnMessage() const {
    return m_settings.value("ui/openOnMessage", false).toBool();
}

void Backend::setOpenOnMessage(bool on) {
    if (on == openOnMessage())
        return;
    m_settings.setValue("ui/openOnMessage", on);
    emit openOnMessageChanged();
}

bool Backend::notifyReactions() const {
    return m_settings.value("ui/notifyReactions", true).toBool();
}

void Backend::setNotifyReactions(bool on) {
    if (on == notifyReactions())
        return;
    m_settings.setValue("ui/notifyReactions", on);
    emit notifyReactionsChanged();
}

QString Backend::closeAction() const {
    return m_settings.value("ui/closeAction", "tray").toString();
}

void Backend::setCloseAction(const QString &action) {
    static const QStringList known{"tray", "minimize", "quit"};
    if (!known.contains(action) || action == closeAction())
        return;
    m_settings.setValue("ui/closeAction", action);
    emit closeActionChanged();
}

static const QStringList knownDateFormats{"", "dd/MM/yyyy", "MM/dd/yyyy", "yyyy-MM-dd", "d MMM yyyy"};

QString Backend::dateFormat() const {
    const QString format = m_settings.value("ui/dateFormat").toString();
    return knownDateFormats.contains(format) ? format : QString();
}

void Backend::setDateFormat(const QString &format) {
    if (!knownDateFormats.contains(format) || format == dateFormat())
        return;
    m_settings.setValue("ui/dateFormat", format);
    emit dateFormatChanged();
}

QStringList Backend::dateFormats() const {
    return knownDateFormats;
}

QString Backend::formatDate(const QDate &date, const QString &format) {
    return format.isEmpty() ? QLocale::system().toString(date, QLocale::ShortFormat)
                            : QLocale().toString(date, format);
}

QString Backend::dateExample(const QString &format) const {
    // Day 31, so day and month can't be taken for each other.
    return formatDate(QDate(2026, 12, 31), format);
}

QString Backend::dateText(const QDateTime &stamp) const {
    return formatDate(stamp.toLocalTime().date(), dateFormat());
}

QString Backend::relativeDay(const QDate &day, const QDate &today, const QString &format) {
    const qint64 days = day.daysTo(today);
    if (days == 0)
        return tr("Today");
    if (days == 1)
        return tr("Yesterday");
    if (days > 1 && days < 7) {
        const QString weekday = QLocale().standaloneDayName(day.dayOfWeek());
        return weekday.left(1).toUpper() + weekday.mid(1);
    }
    return formatDate(day, format);
}

QString Backend::dayLabel(const QString &day) const {
    return relativeDay(QDate::fromString(day, Qt::ISODate), m_today, dateFormat());
}

bool Backend::textSmileys() const {
    return m_settings.value("ui/textSmileys", true).toBool();
}

void Backend::setTextSmileys(bool on) {
    if (on == textSmileys())
        return;
    m_settings.setValue("ui/textSmileys", on);
    emit textSmileysChanged();
}

bool Backend::linkPreviews() const {
    return m_settings.value("ui/linkPreviews", true).toBool();
}

void Backend::setLinkPreviews(bool on) {
    if (on == linkPreviews())
        return;
    m_settings.setValue("ui/linkPreviews", on);
    emit linkPreviewsChanged();
    if (!on) {
        m_messages.clearLinkPreviews();
        return;
    }
    for (const HistoryEntry &entry : m_messages.entries())
        ensureLinkPreview(entry);
}

bool Backend::autoDownloadImages() const {
    return m_settings.value("downloads/autoImages", false).toBool();
}

void Backend::setAutoDownloadImages(bool on) {
    if (on == autoDownloadImages())
        return;
    m_settings.setValue("downloads/autoImages", on);
    emit autoDownloadChanged();
    if (on && isWhatsApp() && !m_currentChat.isEmpty()) {
        for (const HistoryEntry &entry : m_messages.entries())
            ensurePreview(entry);
    }
}

bool Backend::autoDownloadVideos() const {
    return m_settings.value("downloads/autoVideos", false).toBool();
}

void Backend::setAutoDownloadVideos(bool on) {
    if (on == autoDownloadVideos())
        return;
    m_settings.setValue("downloads/autoVideos", on);
    emit autoDownloadChanged();
    if (on && isWhatsApp() && !m_currentChat.isEmpty()) {
        for (const HistoryEntry &entry : m_messages.entries())
            ensurePreview(entry);
    }
}

QString Backend::connectionState() const {
    if (isWhatsApp()) {
        if (m_waState == QLatin1String("connected"))
            return QStringLiteral("online");
        if (m_waState == QLatin1String("connecting") || m_waState == QLatin1String("starting"))
            return QStringLiteral("connecting");
        return QStringLiteral("offline");
    }
    switch (m_client->state()) {
    case QXmppClient::ConnectedState: return "online";
    case QXmppClient::ConnectingState: return "connecting";
    default: return (m_reconnectTimer && m_reconnectTimer->isActive()) ? "connecting" : "offline";
    }
}

QString Backend::certificateFingerprint() const {
    if (m_pendingCertificate.isNull())
        return {};
    return QString::fromLatin1(m_pendingCertificate.digest(QCryptographicHash::Sha256).toHex(':').toUpper());
}

QString Backend::currentChatName() const {
    if (m_currentChat.isEmpty())
        return {};
    return m_contacts.nameOf(m_currentChat);
}

QString Backend::currentChatPresence() const {
    if (isWhatsApp() && m_rooms.contains(m_currentChat))
        return m_waState == QLatin1String("connected") ? QStringLiteral("online") : QStringLiteral("offline");
    return m_contacts.contains(m_currentChat) ? m_contacts.contact(m_currentChat).presence : QString("offline");
}

QString Backend::currentChatAvatar() const {
    return m_contacts.contact(m_currentChat).avatar;
}

QString Backend::currentChatStatusText() const {
    return m_contacts.contact(m_currentChat).statusText;
}

void Backend::setWindowActive(bool active) {
    if (active == m_windowActive)
        return;
    m_windowActive = active;
    if (active && !m_currentChat.isEmpty()) {
        clearUnread(m_currentChat);
        markRead(m_currentChat);
    }
#ifdef Q_OS_ANDROID
    if (active && m_signedIn && !m_password.isEmpty() && m_status != "offline"
        && m_pendingCertificate.isNull()
        && m_client->state() == QXmppClient::DisconnectedState) {
        m_reconnectFailures = 0;
        dismissError();
        if (m_reconnectTimer)
            m_reconnectTimer->stop();
        connectToServer();
    }
#endif
    emit windowActiveChanged();
}

QString Backend::normalizedJid(const QString &jid) {
    return QXmppUtils::jidToBareJid(jid.trimmed()).toLower();
}

QString Backend::presenceName(const QXmppPresence &presence) {
    if (presence.type() != QXmppPresence::Available)
        return "offline";
    switch (presence.availableStatusType()) {
    case QXmppPresence::Chat: return "chat";
    case QXmppPresence::Away: return "away";
    case QXmppPresence::XA: return "xa";
    case QXmppPresence::DND: return "dnd";
    default: return "online";
    }
}

static QXmppPresence presenceFor(const QString &status) {
    QXmppPresence presence(status == "offline" ? QXmppPresence::Unavailable : QXmppPresence::Available);
    if (status == "away")
        presence.setAvailableStatusType(QXmppPresence::Away);
    else if (status == "xa")
        presence.setAvailableStatusType(QXmppPresence::XA);
    else if (status == "dnd")
        presence.setAvailableStatusType(QXmppPresence::DND);
    else if (status == "chat")
        presence.setAvailableStatusType(QXmppPresence::Chat);
    return presence;
}

QVariantMap Backend::mobileLogin() const {
    if (!m_signedIn || m_jid.isEmpty() || m_password.isEmpty())
        return {};
    // Sealed with a code shown beside the QR, never in it: whoever sees or
    // scans the QR without the code gets nothing readable.
    const QString code = LoginLink::newCode();
    const QString link = LoginLink::seal({m_jid, m_password, host()}, code);
    if (link.isEmpty())
        return {};
    return {{QStringLiteral("link"), link}, {QStringLiteral("code"), code}};
}

bool Backend::verifyPassword(const QString &password) const {
    return m_signedIn && !m_password.isEmpty() && password == m_password;
}

bool Backend::isLoginLink(const QString &uri) const {
    return LoginLink::isLink(uri);
}

bool Backend::signInWithLink(const QString &uri, const QString &code) {
    QString error;
    const auto account = LoginLink::open(uri, code, &error);
    if (!account) {
        setError(error);
        return false;
    }
    signIn(account->jid, account->password, account->host, true);
    return true;
}

void Backend::signIn(const QString &jid, const QString &password, const QString &host, bool remember) {
    const QString bare = normalizedJid(jid);
    if (!bare.contains('@') || bare.startsWith('@') || bare.endsWith('@')) {
        setError(tr("Write the address as name@server."));
        return;
    }
    if (password.isEmpty()) {
        setError(tr("Write the password."));
        return;
    }

    // Another account: the one in use goes offline and out of the window.
    if (bare != m_jid)
        leaveAccount();
    m_jid = bare;
    m_password = password;
    m_settings.setValue("account/jid", bare);
    m_settings.setValue("savePassword/" + bare, remember);
    emit savePasswordChanged();
    m_settings.setValue("hosts/" + bare, host.trimmed());
    if (m_status == "offline")
        setStatus("online");

    if (m_secrets) {
        auto done = [this](const QString &error) {
            if (!error.isEmpty())
                setError(error);
        };
        if (remember)
            m_secrets->store(bare, password, done);
        else
            m_secrets->clear(bare, done);
    }

    dismissError();
    openHistory();
    setSignedIn(true);
    connectToServer();
}

void Backend::signOut() {
    if (isWhatsApp()) {
        if (m_wa)
            m_wa->logout();
        const QString waDir = whatsAppDataDir();
        if (!waDir.isEmpty()) {
            QDir dir(waDir);
            dir.removeRecursively();
        }
        m_settings.remove("protocols/" + m_jid);
        m_settings.remove("waDir/" + m_jid);
    } else if (m_secrets) {
        m_secrets->clear(m_jid, [this](const QString &error) {
            if (!error.isEmpty())
                setError(error);
        });
    }
    leaveAccount();
    setSignedIn(false);
    // The account leaves the list; the window goes on with another.
    QStringList list = m_settings.value("accounts/list").toStringList();
    list.removeAll(m_jid);
    m_settings.setValue("accounts/list", list);
    m_settings.remove("disabled/" + m_jid);
    emit accountsChanged();
}

void Backend::leaveAccount() {
    // Leave cleanly, so contacts see us offline right away.
    if (m_wa) {
        m_wa->stop();
        m_wa.reset();
    }
    m_waState.clear();
    m_waQr.clear();
    m_waPairCode.clear();
    m_waPendingSends.clear();
    m_waDownloads.clear();
    m_waGroupParticipants.clear();
    m_waUnreadIds.clear();
    m_waLidToPn.clear();
    m_waAvatarRequested.clear();
    m_waContactQueue.clear();
    m_waHistoryQueue.clear();
    m_client->disconnectFromServer();
    m_password.clear();
    m_contacts.clear();
    m_knownContacts.clear();
    m_rooms.clear();
    m_joiningRooms.clear();
    m_requests.clear();
    m_invitations.clear();
    m_typing.clear();
    m_chatStatePeers.clear();
    m_markable.clear();
    m_displayedQueue.clear();
    m_displayedPublished.clear();
    m_displayedPending.clear();
    m_displayedUntil.clear();
    m_roomMarked.clear();
    m_sending.clear();
    m_fetchingAvatars.clear();
    m_proxy.clear();
    m_roomService.clear();
    emit roomServiceChanged();
    m_syncing = false;
    m_silentSync = false;
    m_historySyncing = false;
    m_historySyncCount = 0;
    emit historySyncChanged();
    m_archivedUnread = 0;
    m_reloadCurrentChat = false;
    cancelEditing();
    cancelReply();
    emit subscriptionRequestsChanged();
    emit invitationsChanged();
    emit typingChanged();
    closeChat();
}

void Backend::setAccount(const QString &jid) {
    if (m_signedIn)
        return;
    m_jid = normalizedJid(jid);
    const QString savedProto = m_jid.isEmpty()
        ? QStringLiteral("xmpp")
        : m_settings.value("protocols/" + m_jid).toString();
    const bool looksWhatsApp = savedProto == QLatin1String("whatsapp")
        || m_jid.endsWith(QLatin1String("@s.whatsapp.net"))
        || m_jid.endsWith(QLatin1String("@lid"))
        || (!m_jid.isEmpty() && !m_settings.value("waDir/" + m_jid).toString().isEmpty());
    m_protocol = looksWhatsApp ? QStringLiteral("whatsapp") : QStringLiteral("xmpp");
    m_contacts.setWhatsAppMode(isWhatsApp());
    m_enabled = !m_settings.value("disabled/" + m_jid).toBool();
}

void Backend::setEnabled(bool enabled) {
    if (enabled == m_enabled)
        return;
    m_enabled = enabled;
    m_settings.setValue("disabled/" + m_jid, !enabled);
    emit enabledChanged();
    if (isWhatsApp()) {
        if (!enabled) {
            if (m_wa)
                m_wa->stop();
            m_waState = QStringLiteral("disconnected");
            emit connectionStateChanged();
        } else if (m_signedIn) {
            connectToServer();
        }
        return;
    }
    if (!enabled) {
        m_client->disconnectFromServer();
        // A password not kept doesn't outlast the account being off.
        if (!savePassword())
            m_password.clear();
    } else if (m_password.isEmpty()) {
        // Back on without its password: the window asks for it.
        setSignedIn(false);
    } else if (m_signedIn) {
        connectToServer();
    }
}

bool Backend::savePassword() const {
    return m_settings.value("savePassword/" + m_jid, true).toBool();
}

void Backend::setSavePassword(bool save) {
    if (save == savePassword() || m_jid.isEmpty())
        return;
    m_settings.setValue("savePassword/" + m_jid, save);
    emit savePasswordChanged();
    if (!m_secrets)
        return;
    auto done = [this](const QString &error) {
        if (!error.isEmpty())
            setError(error);
    };
    if (!save)
        m_secrets->clear(m_jid, done);
    else if (!m_password.isEmpty())
        m_secrets->store(m_jid, m_password, done);
}

void Backend::setHost(const QString &host) {
    if (m_jid.isEmpty() || host.trimmed() == this->host())
        return;
    m_settings.setValue("hosts/" + m_jid, host.trimmed());
    emit signedInChanged();
    // Connected or on the way: again, to the new server.
    if (m_client->state() != QXmppClient::DisconnectedState) {
        m_client->disconnectFromServer();
        connectToServer();
    }
}

void Backend::notify(const QString &key, const QString &title, const QString &body) {
    if (m_notifier) {
        const QString avatar = m_avatars ? m_avatars->pathFor(key) : QString();
        m_notifier->notify(m_jid + "\n" + key, title, body, avatar);
    }
}

void Backend::pickFile(const QString &method, const QString &title) {
    if (!m_filePicker)
        return;
    m_pickMethod = method;
    m_picking = true;
    if (method == "avatar" || method == "smiley")
        m_filePicker->openFile(title);
    else
        m_filePicker->openFiles(title);
}

// Custom statuses are kept as "status:message", the status first, as it
// has no colon. Every account reads the same list.
static const int MaxCustomStatuses = 10;

QVariantList Backend::customStatuses() const {
    QVariantList list;
    for (const QString &entry : m_settings.value("status/custom").toStringList()) {
        const qsizetype colon = entry.indexOf(':');
        if (colon > 0)
            list << QVariantMap{{"status", entry.left(colon)}, {"message", entry.mid(colon + 1)}};
    }
    return list;
}

void Backend::setStatus(const QString &status, const QString &message) {
    // A status picked by hand ends any automatic away.
    m_statusBeforeIdle.clear();
    m_messageBeforeIdle.clear();
    const QString text = message.simplified();
    applyStatus(status, text, true);
    if (text.isEmpty() || status == "offline" || status != m_status)
        return;
    QStringList kept = m_settings.value("status/custom").toStringList();
    const QString entry = status + ':' + text;
    if (!kept.contains(entry)) {
        kept << entry;
        while (kept.size() > MaxCustomStatuses)
            kept.removeFirst();
        m_settings.setValue("status/custom", kept);
    }
    // Another account may have kept it first; this one's list changed too.
    emit customStatusesChanged();
}

void Backend::removeCustomStatus(const QString &status, const QString &message) {
    QStringList kept = m_settings.value("status/custom").toStringList();
    if (kept.removeAll(status + ':' + message) == 0)
        return;
    m_settings.setValue("status/custom", kept);
    emit customStatusesChanged();
}

void Backend::applyStatus(const QString &status, const QString &message, bool remember) {
    static const QStringList known{"online", "chat", "away", "xa", "dnd", "offline"};
    if (!known.contains(status))
        return;
    // Offline has nothing to say.
    const QString text = status == "offline" ? QString() : message;
    if (status != m_status || text != m_statusMessage) {
        m_status = status;
        m_statusMessage = text;
        if (remember) {
            m_settings.setValue("account/status", status);
            m_settings.setValue("account/statusMessage", text);
        }
        emit statusChanged();
    }
    if (isWhatsApp()) {
        if (status == QLatin1String("offline")) {
            if (m_wa)
                m_wa->stop();
            m_waState = QStringLiteral("disconnected");
            emit connectionStateChanged();
        } else if (m_wa && m_waState == QLatin1String("connected")) {
            m_wa->setPresence(status == QLatin1String("online") || status == QLatin1String("chat"));
        } else if (m_signedIn && m_enabled) {
            connectToServer();
        }
        return;
    }
    if (status == "offline") {
        m_client->disconnectFromServer();
    } else if (m_client->isConnected()) {
        m_client->setClientPresence(ownPresence(status));
    } else if (m_signedIn && m_client->state() == QXmppClient::DisconnectedState) {
        connectToServer();
    }
}

void Backend::dismissError() {
    if (m_errorText.isEmpty() && m_pendingCertificate.isNull())
        return;
    m_errorText.clear();
    m_pendingCertificate.clear();
    emit errorTextChanged();
    emit certificateChanged();
}

void Backend::trustCertificate() {
    if (m_pendingCertificate.isNull())
        return;
    QStringList pems = m_settings.value("account/certificates").toStringList();
    pems << QString::fromLatin1(m_pendingCertificate.toPem());
    m_settings.setValue("account/certificates", pems);
    dismissError();
    connectToServer();
}

void Backend::rejectCertificate() {
    dismissError();
    if (m_status != "offline")
        setStatus("offline");
}

QList<QSslCertificate> Backend::trustedCertificates() const {
    QList<QSslCertificate> certificates = QSslConfiguration::systemCaCertificates();
    for (const QString &pem : m_settings.value("account/certificates").toStringList())
        certificates += QSslCertificate::fromData(pem.toLatin1());
    return certificates;
}

void Backend::connectToServer() {
    if (isWhatsApp()) {
        if (m_jid.isEmpty() || m_status == "offline" || !m_enabled)
            return;
        ensureWhatsAppClient();
        m_wa->start(whatsAppDataDir());
        return;
    }
    if (m_jid.isEmpty() || m_password.isEmpty() || m_status == "offline" || m_resolving || !m_enabled)
        return;
    const QString server = host();
    if (!server.isEmpty()) {
        // "host" or "host:port", typed in by the user.
        const qsizetype colon = server.lastIndexOf(':');
        bool numeric = false;
        const int port = colon > 0 ? server.mid(colon + 1).toInt(&numeric) : 0;
        connectTo(numeric ? server.left(colon) : server, numeric ? port : 5222);
        return;
    }

    // Without SRV records QXmpp first tries direct TLS on port 5223, and a
    // firewall that drops packets there (srv005 does) holds the sign-in for
    // minutes before it falls back to 5222. So look the records up here:
    // with any, QXmpp follows them; without, go straight to 5222 with
    // STARTTLS, as Gajim does.
    const QString domain = QXmppUtils::jidToDomain(m_jid);
    trace("dns: looking up SRV records of " + domain);
    m_resolving = true;
    auto pending = std::make_shared<int>(2);
    auto found = std::make_shared<bool>(false);
    for (const QString &service : {QStringLiteral("_xmpp-client._tcp."), QStringLiteral("_xmpps-client._tcp.")}) {
        auto *lookup = new QDnsLookup(QDnsLookup::SRV, service + domain, this);
        connect(lookup, &QDnsLookup::finished, this, [this, lookup, pending, found, domain] {
            *found = *found || (lookup->error() == QDnsLookup::NoError && !lookup->serviceRecords().isEmpty());
            lookup->deleteLater();
            if (--*pending > 0)
                return;
            m_resolving = false;
            trace(*found ? "dns: SRV records found" : "dns: no SRV records, using port 5222");
            // Signed out or switched accounts while looking up.
            if (QXmppUtils::jidToDomain(m_jid) != domain || m_password.isEmpty() || m_status == "offline")
                return;
            if (*found)
                connectTo({}, 0);
            else
                connectTo(domain, 5222);
        });
        lookup->lookup();
    }
}

void Backend::connectTo(const QString &server, int port) {
    QXmppConfiguration configuration;
    configuration.setJid(m_jid);
    configuration.setPassword(m_password);
    // Unique resource per installation so desktop and mobile can stay connected
    // to the same XMPP account simultaneously without triggering <conflict/>.
    QString resource = m_settings.value("account/resource").toString().trimmed();
    if (resource.isEmpty() || resource == QLatin1String("omajim")) {
#ifdef Q_OS_ANDROID
        const QString prefix = QStringLiteral("omajim-android-");
#else
        const QString prefix = QStringLiteral("omajim-");
#endif
        resource = prefix + QUuid::createUuid().toString(QUuid::Id128).left(6);
        m_settings.setValue("account/resource", resource);
    }
    configuration.setResource(resource);
    configuration.setAutoReconnectionEnabled(true);
    configuration.setCaCertificates(trustedCertificates());
    // Never fall back to an unencrypted stream: the password and every
    // message would go in the clear.
    configuration.setStreamSecurityMode(QXmppConfiguration::TLSRequired);
    if (!server.isEmpty()) {
        configuration.setHost(server);
        configuration.setPort(port);
    }
    trace(server.isEmpty() ? QStringLiteral("connecting through the SRV records")
                           : QStringLiteral("connecting to %1:%2").arg(server).arg(port));
    m_client->connectToServer(configuration, ownPresence(m_status));
}

void Backend::openHistory() {
    // The account before keeps what was left written.
    saveDrafts();
    const QString path = QDir(m_dataDirectory).filePath("accounts/" + m_jid + "/history.sqlite");
    if (!m_history.open(path)) {
        setError(tr("The message history couldn't be opened (%1): %2").arg(path, m_history.errorString()));
        return;
    }
    m_history.failInterruptedTransfers();
    m_avatars = std::make_unique<AvatarStore>(QDir(m_dataDirectory).filePath("accounts/" + m_jid + "/avatars"));
    m_ownAvatarKnown = false;
    m_ownAvatarHash.clear();
    emit ownAvatarChanged();
    m_ownNickname = m_settings.value("nickname/" + m_jid).toString();
    emit ownNicknameChanged();

    // Last session's contacts show right away, offline until the server
    // says otherwise, instead of an empty list while connecting.
    const auto cached = m_history.roster();
    m_knownContacts.clear();
    for (const RosterRow &row : cached) {
        m_knownContacts.insert(row.jid);
        // Drop any stale masked phone placeholders like "+55∙∙∙∙∙∙∙∙17" saved by earlier builds.
        QString rowName = row.name;
        if (isWhatsApp() && !rowName.isEmpty()) {
            bool hasLetter = false;
            for (const QChar c : rowName) {
                if (c.isLetter()) {
                    hasLetter = true;
                    break;
                }
            }
            if (!hasLetter && (rowName.startsWith(QLatin1Char('+'))
                               || rowName.contains(QChar(0x00B7))
                               || rowName.contains(QChar(0x2022))
                               || rowName.contains(QChar(0x2027))
                               || rowName.contains(QChar(0x2219))))
                rowName.clear();
        }
        if (isWhatsApp() && row.jid.endsWith(QLatin1String("@g.us"))) {
            m_rooms[row.jid].name = rowName;
            m_contacts.upsertRoom(row.jid, rowName);
        } else {
            m_contacts.upsert(row.jid, rowName);
        }
        m_contacts.setGroups(row.jid, row.groups);
        m_contacts.setAvatar(row.jid, m_avatars->pathFor(row.jid));
        loadSeen(row.jid);
    }
    trace(QStringLiteral("roster: %1 contacts from the cache").arg(cached.size()));

    const auto aliases = m_history.aliases();
    for (auto it = aliases.cbegin(); it != aliases.cend(); ++it)
        m_contacts.setAlias(it.key(), it.value());

    for (auto it = m_drafts.cbegin(); it != m_drafts.cend(); ++it)
        m_contacts.setDraft(it.key(), QString());
    m_drafts.clear();
    const auto drafts = m_history.drafts();
    for (auto it = drafts.cbegin(); it != drafts.cend(); ++it) {
        const QVariantList runs = QJsonDocument::fromJson(it.value().toUtf8()).array().toVariantList();
        QString plain;
        for (const QVariant &run : runs)
            plain += run.toMap().value("text").toString();
        if (plain.trimmed().isEmpty())
            continue;
        m_drafts.insert(it.key(), runs);
        m_contacts.setDraft(it.key(), plain.simplified());
    }

    const QStringList open = m_history.openChats();
    for (const QString &jid : open) {
        if (isWhatsApp() && (m_history.lastLine(jid).id == 0
                             || jid.endsWith(QLatin1String("@broadcast"))
                             || jid.endsWith(QLatin1String("@newsletter")))) {
            m_history.setChatOpen(jid, false);
            continue;
        }
        openConversation(jid);
    }
    const QSet<QString> muted = m_history.mutedChats();
    for (const QString &jid : muted)
        m_contacts.setMuted(jid, true);
    // WhatsApp's archived and pinned conversations, as last synced. An
    // archived one with lines shows in the Archived list.
    for (const QString &jid : m_history.archivedChats()) {
        m_contacts.ensure(jid);
        m_contacts.setArchived(jid, true);
        if (isWhatsApp() && !m_contacts.isOpen(jid) && m_history.lastLine(jid).id != 0)
            openConversation(jid);
    }
    const QHash<QString, qint64> pinned = m_history.pinnedChats();
    for (auto it = pinned.cbegin(); it != pinned.cend(); ++it) {
        m_contacts.ensure(it.key());
        m_contacts.setPinned(it.key(), it.value());
    }
    const auto unread = m_history.unreadCounts();
    for (auto it = unread.cbegin(); it != unread.cend(); ++it) {
        if (isWhatsApp()) {
            const HistoryEntry last = m_history.lastLine(it.key());
            if (last.id == 0 || last.outgoing) {
                m_history.setUnread(it.key(), 0);
                continue;
            }
        }
        if (!m_contacts.isOpen(it.key()))
            openConversation(it.key());
        if (muted.contains(it.key()))
            m_contacts.setMuted(it.key(), true);
        m_contacts.setUnread(it.key(), it.value());
    }
    // Closed conversations stay findable, even with people not in the roster.
    const QStringList known = m_history.knownChats();
    for (const QString &jid : known)
        m_contacts.ensure(jid);
}

void Backend::setError(const QString &text) {
    if (text == m_errorText)
        return;
    m_errorText = text;
    emit errorTextChanged();
}

void Backend::setSignedIn(bool signedIn) {
    if (signedIn == m_signedIn)
        return;
    m_signedIn = signedIn;
    emit signedInChanged();
    emit accountsChanged();
}

void Backend::syncRoster() {
    trace(QStringLiteral("roster: %1 contacts").arg(m_roster->getRosterBareJids().size()));
    const QStringList jids = m_roster->getRosterBareJids();
    for (const QString &jid : jids)
        showContact(jid);
    for (const QString &jid : jids)
        refreshPresence(jid);
}

void Backend::showContact(const QString &jid) {
    m_knownContacts.insert(jid);
    const auto entry = m_roster->getRosterEntry(jid);
    m_contacts.upsert(jid, entry.name());
    m_contacts.setGroups(jid, entry.groups().values());
    loadSeen(jid);
    if (m_avatars)
        m_contacts.setAvatar(jid, m_avatars->pathFor(jid));
}

void Backend::handleAvatarHash(const QXmppPresence &presence) {
    const QString jid = QXmppUtils::jidToBareJid(presence.from()).toLower();
    // Another of our devices changed our picture: read our vCard again.
    if (m_avatars && jid == m_jid && m_ownAvatarKnown
            && presence.vCardUpdateType() == QXmppPresence::VCardUpdateValidPhoto
            && AvatarStore::normalizedHash(presence.photoHash()) != m_ownAvatarHash) {
        refreshOwnVCard();
        return;
    }
    if (!m_avatars || jid.isEmpty() || jid == m_jid || !m_contacts.contains(jid))
        return;
    switch (presence.vCardUpdateType()) {
    case QXmppPresence::VCardUpdateNoPhoto:
        m_avatars->clear(jid);
        m_contacts.setAvatar(jid, {});
        break;
    case QXmppPresence::VCardUpdateValidPhoto: {
        const QString hash = AvatarStore::normalizedHash(presence.photoHash());
        if (hash.isEmpty() || hash == m_avatars->hashFor(jid))
            break;
        // Someone else may already have sent us this very picture.
        if (m_avatars->has(hash)) {
            m_avatars->assign(jid, hash);
            m_contacts.setAvatar(jid, m_avatars->pathFor(jid));
        } else {
            fetchAvatar(jid);
        }
        break;
    }
    default:
        // No word on the picture (or not yet): keep what we have.
        break;
    }
}

QString Backend::ownAvatar() const {
    const QString path = m_avatars ? m_avatars->pathFor(m_jid) : QString();
    return path.isEmpty() ? QString() : QUrl::fromLocalFile(path).toString();
}

QXmppPresence Backend::ownPresence(const QString &status) const {
    QXmppPresence presence = presenceFor(status);
    if (m_ownIdleSince.isValid() && !m_statusBeforeIdle.isEmpty())
        presence.setLastUserInteraction(m_ownIdleSince);
    if (status != "offline")
        presence.setStatusText(m_statusMessage);
    if (m_ownAvatarKnown) {
        presence.setVCardUpdateType(m_ownAvatarHash.isEmpty() ? QXmppPresence::VCardUpdateNoPhoto
                                                               : QXmppPresence::VCardUpdateValidPhoto);
        presence.setPhotoHash(QByteArray::fromHex(m_ownAvatarHash.toLatin1()));
    }
    return presence;
}

void Backend::refreshOwnVCard() {
    const QString account = m_jid;
    m_vcards->fetchVCard(m_jid).then(this, [this, account](QXmppVCardManager::VCardIqResult &&result) {
        if (account != m_jid || !m_avatars)
            return;
        if (const auto *vcard = std::get_if<QXmppVCardIq>(&result)) {
            adoptOwnPhoto(vcard->photo());
            adoptOwnNickname(vcard->nickName());
            return;
        }
        // No vCard yet is no picture; any other failure leaves it unknown.
        const auto error = std::get<QXmppError>(result).value<QXmppStanza::Error>();
        if (error && error->condition() == QXmppStanza::Error::ItemNotFound) {
            adoptOwnPhoto({});
            adoptOwnNickname({});
        }
    });
}

void Backend::adoptOwnNickname(const QString &nickname) {
    const QString trimmed = nickname.trimmed();
    if (trimmed == m_ownNickname)
        return;
    m_ownNickname = trimmed;
    m_settings.setValue("nickname/" + m_jid, trimmed);
    emit ownNicknameChanged();
}

void Backend::setNickname(const QString &nickname) {
    if (!m_client->isAuthenticated()) {
        setError(tr("You're offline, so your nickname wasn't changed."));
        return;
    }
    const QString trimmed = nickname.trimmed();
    updateOwnVCard([trimmed](QXmppVCardIq &vcard) { vcard.setNickName(trimmed); },
                   [this, trimmed] { adoptOwnNickname(trimmed); });
}

void Backend::adoptOwnPhoto(const QByteArray &photo) {
    const QString hash = photo.isEmpty() ? QString() : m_avatars->save(photo);
    if (hash.isEmpty())
        m_avatars->clear(m_jid);
    else
        m_avatars->assign(m_jid, hash);
    const bool changed = !m_ownAvatarKnown || hash != m_ownAvatarHash;
    m_ownAvatarKnown = true;
    m_ownAvatarHash = hash;
    emit ownAvatarChanged();
    // Contacts learn of it from our presence.
    if (changed && m_client->isAuthenticated() && m_status != "offline")
        m_client->setClientPresence(ownPresence(m_status));
}

void Backend::chooseSmileyPicture() {
    if (!m_filePicker)
        return;
    pickFile("smiley", tr("Pick a picture for the smiley"));
}

void Backend::chooseAvatar() {
    if (!m_filePicker)
        return;
    pickFile("avatar", tr("Pick a picture for your avatar"));
}

void Backend::setAvatar(const QString &path) {
    if (!m_client->isAuthenticated()) {
        setError(tr("You're offline, so your avatar wasn't changed."));
        return;
    }
    const QString file = path.startsWith("file:") ? QUrl(path).toLocalFile() : path;
    QString type;
    const QByteArray photo = AvatarStore::photoFrom(QImage(file), &type);
    if (photo.isEmpty()) {
        setError(tr("%1 isn't a picture.").arg(QFileInfo(file).fileName()));
        return;
    }
    updateOwnVCard([photo, type](QXmppVCardIq &vcard) {
        vcard.setPhoto(photo);
        vcard.setPhotoType(type);
    }, [this, photo] { adoptOwnPhoto(photo); });
}

void Backend::removeAvatar() {
    if (!m_client->isAuthenticated()) {
        setError(tr("You're offline, so your avatar wasn't changed."));
        return;
    }
    updateOwnVCard([](QXmppVCardIq &vcard) {
        vcard.setPhoto({});
        vcard.setPhotoType({});
    }, [this] { adoptOwnPhoto({}); });
}

void Backend::updateOwnVCard(std::function<void(QXmppVCardIq &)> change, std::function<void()> done) {
    const QString account = m_jid;
    // The rest of our vCard (name, e-mail…) stays as it is.
    m_vcards->fetchVCard(m_jid).then(this, [this, account, change, done](QXmppVCardManager::VCardIqResult &&result) {
        if (account != m_jid)
            return;
        QXmppVCardIq vcard;
        if (auto *current = std::get_if<QXmppVCardIq>(&result)) {
            vcard = *current;
        } else {
            const QXmppError &error = std::get<QXmppError>(result);
            const auto stanza = error.value<QXmppStanza::Error>();
            // Without a vCard yet we start one; otherwise writing would
            // throw away what we couldn't read.
            if (!stanza || stanza->condition() != QXmppStanza::Error::ItemNotFound) {
                setError(tr("Your profile couldn't be saved: %1").arg(error.description));
                return;
            }
        }
        // What came back was the server's answer; this goes out as ours.
        vcard.setType(QXmppIq::Set);
        vcard.setFrom({});
        vcard.setTo({});
        vcard.setId(QXmppUtils::generateStanzaUuid());
        change(vcard);
        m_vcards->setVCard(vcard).then(this, [this, account, done](QXmppVCardManager::Result &&saved) {
            if (account != m_jid)
                return;
            if (const auto *error = std::get_if<QXmppError>(&saved)) {
                setError(tr("Your profile couldn't be saved: %1").arg(error->description));
                return;
            }
            done();
        });
    });
}

void Backend::fetchAvatar(const QString &jid) {
    if (m_fetchingAvatars.contains(jid))
        return;
    m_fetchingAvatars.insert(jid);
    if (isWhatsApp()) {
        if (!m_wa || m_waState != QLatin1String("connected")) {
            m_fetchingAvatars.remove(jid);
            return;
        }
        const QString tmp = QDir(m_dataDirectory).filePath("accounts/" + m_jid + "/avatars/_tmp_" + Files::safeFileName(jid) + ".jpg");
        m_wa->fetchAvatar(jid, tmp);
        return;
    }
    const QString account = m_jid;
    m_vcards->fetchVCard(jid).then(this, [this, jid, account](QXmppVCardManager::VCardIqResult &&result) {
        m_fetchingAvatars.remove(jid);
        // A missing picture isn't worth an error in the window.
        if (account != m_jid || !m_avatars || !std::holds_alternative<QXmppVCardIq>(result))
            return;
        const QString hash = m_avatars->save(std::get<QXmppVCardIq>(result).photo());
        if (hash.isEmpty())
            return;
        m_avatars->assign(jid, hash);
        m_contacts.setAvatar(jid, m_avatars->pathFor(jid));
    });
}

void Backend::refreshPresence(const QString &bareJid) {
    // Several devices can be signed in at once; show the most available one.
    static const QStringList rank{"chat", "online", "dnd", "away", "xa", "offline"};
    QString best = "offline", statusText;
    QDateTime idleSince;
    const auto presences = m_roster->getAllPresencesForBareJid(bareJid);
    for (const QXmppPresence &presence : presences) {
        const QString name = presenceName(presence);
        if (rank.indexOf(name) < rank.indexOf(best)) {
            best = name;
            statusText = presence.statusText();
            // Since when they haven't touched that device (XEP-0319).
            idleSince = presence.lastUserInteraction();
        }
    }
    // Gone from their last device while we watched: that's when they were
    // last seen.
    const bool wasAround = m_contacts.contains(bareJid) && m_contacts.contact(bareJid).presence != "offline";
    if (best == "offline" && wasAround && m_client->isAuthenticated())
        m_lastSeen.insert(bareJid, QDateTime::currentDateTimeUtc());
    if (best != "offline" || wasAround)
        noteSeen(bareJid);
    if (idleSince.isValid())
        m_idleSince.insert(bareJid, idleSince.toUTC());
    else
        m_idleSince.remove(bareJid);
    m_contacts.setPresence(bareJid, best, statusText);
    if (bareJid == m_currentChat)
        emit lastSeenChanged();
}

// When a contact was last around, kept across starts so an account that
// never comes back (disabled on the server, which tells no one) drops out
// of the list after ContactModel::InactiveDays. One met for the first time
// counts from now.
void Backend::loadSeen(const QString &jid) {
    const QString key = "seen/" + m_jid + "/" + jid;
    QDateTime seen = m_settings.value(key).toDateTime();
    if (!seen.isValid()) {
        seen = QDateTime::currentDateTimeUtc();
        m_settings.setValue(key, seen);
    }
    m_contacts.setSeen(jid, seen);
}

void Backend::noteSeen(const QString &jid) {
    if (m_jid.isEmpty())
        return;
    const QDateTime now = QDateTime::currentDateTimeUtc();
    const QString key = "seen/" + m_jid + "/" + jid;
    // A few writes a day at most, however often their status changes.
    if (m_settings.value(key).toDateTime().addSecs(6 * 3600) < now)
        m_settings.setValue(key, now);
    m_contacts.setSeen(jid, now);
}

void Backend::requestLastActivity(const QString &bareJid) {
    if (!m_client->isAuthenticated() || m_rooms.contains(bareJid) || m_askedLastActivity.contains(bareJid))
        return;
    m_askedLastActivity.insert(bareJid);
    LastActivityIq iq;
    iq.setTo(bareJid);
    const QString account = m_jid;
    m_client->sendIq(std::move(iq)).then(this, [this, account, bareJid](QXmppClient::IqResult &&result) {
        if (account != m_jid)
            return;
        // Refused (no subscription, a server without it): just unknown.
        const auto *element = std::get_if<QDomElement>(&result);
        if (!element)
            return;
        const QDomElement query = element->firstChildElement(QStringLiteral("query"));
        bool ok = false;
        const qint64 seconds = query.attribute(QStringLiteral("seconds")).toLongLong(&ok);
        // Zero is "here now", for a server that counts the open session.
        if (!ok || seconds <= 0 || m_lastSeen.contains(bareJid))
            return;
        m_lastSeen.insert(bareJid, QDateTime::currentDateTimeUtc().addSecs(-seconds));
        if (bareJid == m_currentChat)
            emit lastSeenChanged();
    });
}

QString Backend::currentChatLastSeen() const {
    if (m_currentChat.isEmpty() || m_rooms.contains(m_currentChat))
        return {};
    return lastSeenText(m_lastSeen.value(m_currentChat), m_idleSince.value(m_currentChat),
                        currentChatPresence() != "offline", QDateTime::currentDateTimeUtc(), dateFormat());
}

QString Backend::lastSeenText(const QDateTime &lastSeen, const QDateTime &idleSince, bool online,
                              const QDateTime &now, const QString &dateFormat) {
    const QDate today = now.toLocalTime().date();
    auto timeOf = [](const QDateTime &stamp) {
        return QLocale().toString(stamp.toLocalTime().time(), QLocale::ShortFormat);
    };
    if (online) {
        // A minute or so is no news: everyone pauses.
        if (!idleSince.isValid() || idleSince.secsTo(now) < 120)
            return {};
        const QDate day = idleSince.toLocalTime().date();
        if (day == today)
            return tr("idle since %1").arg(timeOf(idleSince));
        if (day.daysTo(today) == 1)
            return tr("idle since yesterday at %1").arg(timeOf(idleSince));
        return tr("idle since %1 at %2").arg(formatDate(day, dateFormat), timeOf(idleSince));
    }
    if (!lastSeen.isValid())
        return {};
    if (lastSeen.secsTo(now) < 60)
        return tr("last seen just now");
    const QDate day = lastSeen.toLocalTime().date();
    if (day == today)
        return tr("last seen today at %1").arg(timeOf(lastSeen));
    if (day.daysTo(today) == 1)
        return tr("last seen yesterday at %1").arg(timeOf(lastSeen));
    return tr("last seen on %1 at %2").arg(formatDate(day, dateFormat), timeOf(lastSeen));
}

QString Backend::bestResource(const QString &bareJid) const {
    QString best;
    int priority = std::numeric_limits<int>::min();
    const auto presences = m_roster->getAllPresencesForBareJid(bareJid);
    for (auto it = presences.begin(); it != presences.end(); ++it) {
        if (it->type() == QXmppPresence::Available && it->priority() > priority) {
            priority = it->priority();
            best = it.key();
        }
    }
    return best;
}

qint64 Backend::addEntry(HistoryEntry &entry, Delivery delivery) {
    if (!m_contacts.contains(entry.peer))
        m_contacts.upsert(entry.peer, {});
    if (!m_history.add(entry)) {
        setError(tr("The message couldn't be saved to the history: %1").arg(m_history.errorString()));
        return 0;
    }
    m_history.setChatOpen(entry.peer, true);
    m_contacts.setActivity(entry.peer, entry.stamp, previewOf(entry), entry.outgoing);
    if (entry.peer == m_currentChat) {
        // Archived lines can be older than what's on screen, so the chat
        // reloads in order once the sync is over.
        if (delivery == Delivery::Live) {
            m_messages.append(entry);
            ensurePreview(entry);
            decorate(entry);
            if (m_windowActive && !isWhatsApp() && m_client->isAuthenticated())
                queueDisplayed(entry.peer);
        }
        else
            m_reloadCurrentChat = true;
    }

    // Read on another device already: nothing new here.
    if (!isWhatsApp() && readElsewhere(entry))
        return entry.id;
    if (entry.outgoing || delivery == Delivery::ArchivedSilently)
        return entry.id;
    if (entry.peer != m_currentChat || !m_windowActive) {
        m_contacts.addUnread(entry.peer);
        m_history.setUnread(entry.peer, m_contacts.contact(entry.peer).unread);
        // An archived conversation is quiet, as WhatsApp keeps it.
        const bool quiet = m_contacts.isMuted(entry.peer) || m_contacts.isArchived(entry.peer);
        if (delivery == Delivery::Archived) {
            if (!quiet)
                ++m_archivedUnread;
        } else if (m_status != "dnd" && !quiet) {
            // A busy group chat would notify all day; only being named, or
            // a private message, is worth it.
            const bool privateMessage = !m_rooms.contains(entry.peer);
            const bool mention = !privateMessage &&
                                 (entry.body.contains(roomNickname(entry.peer), Qt::CaseInsensitive) ||
                                  entry.sender.endsWith(tr("(private)")));
            if (privateMessage || mention) {
                if (m_notifier && notifications()) {
                    const QString name = m_contacts.nameOf(entry.peer);
                    const QString body = entry.kind == "file"
                        ? (entry.url.startsWith(QLatin1String("wa-media:"))
                           ? previewOf(entry).left(200)
                           : tr("Wants to send you %1").arg(entry.body))
                        : entry.body.left(200);
                    if (privateMessage)
                        notify(entry.peer, name, body);
                    else
                        notify(entry.peer, tr("%1 in %2").arg(entry.sender, name), body);
                }
                if (openOnMessage() && !m_windowActive)
                    emit openOnMessageRequested();
                emit messageAlerted(soundOnMessage());
            }
        }
    }
    return entry.id;
}

bool Backend::ingest(const QXmppMessage &message, Delivery delivery) {
    if (message.type() == QXmppMessage::Error) {
        if (delivery == Delivery::Live)
            setError(tr("A message to %1 didn't arrive.").arg(QXmppUtils::jidToBareJid(message.from())));
        return false;
    }
    if (message.type() == QXmppMessage::GroupChat)
        return false;

    const QString from = QXmppUtils::jidToBareJid(message.from()).toLower();
    if (delivery == Delivery::Live && from != m_jid && !m_rooms.contains(from) && message.state() != QXmppMessage::None)
        handleChatState(from, message.state());
    if (const auto reaction = message.reaction()) {
        const QString peer = from == m_jid ? QXmppUtils::jidToBareJid(message.to()).toLower() : from;
        applyReaction(peer, from, *reaction, delivery == Delivery::Live);
        return true;
    }
    // Taken back by whoever wrote it (XEP-0424): theirs, or ours from
    // another of our devices. The body is a fallback for other apps.
    if (const auto retraction = message.retraction()) {
        const bool ours = from == m_jid;
        const QString peer = ours ? QXmppUtils::jidToBareJid(message.to()).toLower() : from;
        if (!retraction->moderation() && !m_rooms.contains(peer))
            applyRetraction(peer, retraction->retractedId(), ours, {});
        return true;
    }
    // The other side got (XEP-0333's "received") or read one of ours, and
    // with it every one before. Ours from another device say nothing of them.
    if (message.marker() != QXmppMessage::NoMarker && from != m_jid && !message.markedId().isEmpty()) {
        if (message.marker() == QXmppMessage::Displayed || message.marker() == QXmppMessage::Acknowledged) {
            const QDateTime stamp = m_history.markReadUpTo(from, message.markedId());
            if (stamp.isValid() && from == m_currentChat)
                m_messages.markReadUpTo(stamp);
        } else if (m_history.markDelivered(from, message.markedId()) && from == m_currentChat) {
            m_messages.markDelivered(message.markedId());
        }
        if (message.body().isEmpty())
            return true;
    }
    if (message.body().isEmpty())
        return false;

    HistoryEntry entry;
    // A carbon of a message sent from another of our devices comes "from"
    // us; it belongs to the conversation with whoever it went to.
    entry.outgoing = from == m_jid;
    entry.peer = entry.outgoing ? QXmppUtils::jidToBareJid(message.to()).toLower() : from;
    if (entry.peer.isEmpty() || entry.peer == m_jid)
        return false;
    // A private message from someone in a group chat goes with that chat.
    if (m_rooms.contains(entry.peer))
        entry.sender = entry.outgoing ? roomNickname(entry.peer)
                                      : tr("%1 (private)").arg(QXmppUtils::jidToResource(message.from()));
    entry.body = message.body();
    if (const auto reply = message.reply()) {
        entry.replyId = reply->id;
        const QString stripped = message.readFallbackRemovedText(QXmppFallback::Body, {QStringLiteral("urn:xmpp:reply:0")});
        if (!stripped.trimmed().isEmpty())
            entry.body = stripped;
    }
    applyOutOfBand(entry, message);
    entry.smileys = receivedSmileys(message, entry.body);
    entry.forwarded = isForwarded(message);
    entry.xhtml = receivedXhtml(message);
    entry.xmppId = message.id();
    // Our server's id for it; another entity's stanza-id says nothing.
    const auto stanzaIds = message.stanzaIds();
    for (const QXmppStanzaId &stanzaId : stanzaIds)
        if (stanzaId.by.isEmpty() || QXmppUtils::jidToBareJid(stanzaId.by).toLower() == m_jid)
            entry.archiveId = stanzaId.id;
    entry.stamp = message.stamp().isValid() ? message.stamp().toUTC() : QDateTime::currentDateTimeUtc();
    if (!message.replaceId().isEmpty() && applyCorrection(entry, message.replaceId()))
        return true;
    if (m_history.contains(entry.peer, entry.xmppId, entry.archiveId, entry.body))
        return false;
    if (addEntry(entry, delivery) <= 0)
        return false;
    fetchSmileys(entry, message.from());
    // Theirs asking to be told when read: told as soon as it's seen.
    if (delivery == Delivery::Live && !entry.outgoing && message.isMarkable() && !m_rooms.contains(entry.peer)) {
        m_markable.insert(entry.peer, entry.xmppId);
        markRead(entry.peer);
    }
    return true;
}

void Backend::syncArchive(bool firstPage) {
    if (m_syncing || !m_history.isOpen())
        return;
    m_syncing = true;

    const QString key = "archive/" + m_jid + "/last";
    const QString last = m_settings.value(key).toString();
    QXmppResultSetQuery page;
    page.setMax(ArchivePageSize);
    // The first time, the last week, as Gajim does (mam.py); older history
    // comes by asking, in the preferences. Then from the last message on.
    QDateTime start;
    if (firstPage) {
        start = QDateTime::currentDateTimeUtc().addDays(-FirstSyncDays);
        m_silentSync = true;
        m_settings.setValue("archive/" + m_jid + "/from", start.toString(Qt::ISODate));
    } else {
        page.setAfter(last);
    }

    const QString account = m_jid;
    m_mam->retrieveMessages({}, {}, {}, start, {}, page)
        .then(this, [this, key, account, firstPage, last](QXmppMamManager::RetrieveResult &&result) {
            m_syncing = false;
            // Signed out or switched accounts meanwhile.
            if (account != m_jid)
                return;
            if (std::holds_alternative<QXmppError>(result)) {
                m_silentSync = false;
                // The server forgot the message we continue from (archives
                // expire), so start over from the last week. A server
                // without an archive just has nothing to add.
                if (!firstPage && !last.isEmpty()) {
                    m_settings.remove(key);
                    syncArchive(true);
                } else {
                    fetchDisplayed();
                }
                return;
            }

            const auto &retrieved = std::get<QXmppMamManager::RetrievedMessages>(result);
            // What came in the first sync is history, not news.
            const Delivery delivery = m_silentSync ? Delivery::ArchivedSilently : Delivery::Archived;
            for (const QXmppMessage &message : retrieved.messages)
                ingest(message, delivery);

            const QString newLast = retrieved.result.resultSetReply().last();
            if (!newLast.isEmpty())
                m_settings.setValue(key, newLast);
            if (!retrieved.result.complete() && !newLast.isEmpty() && newLast != last) {
                syncArchive(false);
                return;
            }
            m_silentSync = false;
            finishArchiveSync();
        });
}

void Backend::recoverDroppedMessages() {
    // Up to 1.0.0.r54, a message whose id an older one had (QXmpp's ids
    // start over on every run) was dropped as already here. The server's
    // archive still has them: the last week, once, brings them in.
    const QString key = "archive/" + m_jid + "/recoveredRepeatedIds";
    if (m_settings.value(key).toBool() || m_historySyncing || !m_history.isOpen())
        return;
    m_settings.setValue(key, true);
    m_historySyncing = true;
    m_historySyncCount = 0;
    emit historySyncChanged();
    trace("archive: bringing back messages dropped for a repeated id");
    fetchHistoryPage(m_jid, QDateTime::currentDateTimeUtc().addDays(-7), QDateTime::currentDateTimeUtc(), {}, false);
}

bool Backend::historyReaches(int days) const {
    const QString from = m_settings.value("archive/" + m_jid + "/from").toString();
    if (from == "all")
        return true;
    if (days < 0 || from.isEmpty())
        return false;
    return QDateTime::fromString(from, Qt::ISODate) <= QDateTime::currentDateTimeUtc().addDays(-days).addSecs(3600);
}

void Backend::syncHistory(int days) {
    if (m_historySyncing || !m_client->isAuthenticated() || !m_history.isOpen())
        return;
    // From that far back up to where the history already goes.
    const QString from = m_settings.value("archive/" + m_jid + "/from").toString();
    const QDateTime end = from.isEmpty() || from == "all" ? QDateTime::currentDateTimeUtc()
                                                         : QDateTime::fromString(from, Qt::ISODate);
    const QDateTime start = days < 0 ? QDateTime() : QDateTime::currentDateTimeUtc().addDays(-days);
    m_historySyncing = true;
    m_historySyncCount = 0;
    emit historySyncChanged();
    trace(QStringLiteral("archive: syncing back %1 days").arg(days));
    fetchHistoryPage(m_jid, start, end, {}, true);
}

void Backend::fetchHistoryPage(const QString &account, const QDateTime &start, const QDateTime &end,
                               const QString &after, bool reach) {
    QXmppResultSetQuery page;
    page.setMax(ArchivePageSize);
    if (!after.isEmpty())
        page.setAfter(after);
    m_mam->retrieveMessages({}, {}, {}, start, end, page)
        .then(this, [this, account, start, end, after, reach](QXmppMamManager::RetrieveResult &&result) {
            if (account != m_jid) {
                m_historySyncing = false;
                emit historySyncChanged();
                return;
            }
            if (auto *error = std::get_if<QXmppError>(&result)) {
                m_historySyncing = false;
                emit historySyncChanged();
                setError(tr("The server's history couldn't be synchronized: %1").arg(error->description));
                return;
            }
            const auto &retrieved = std::get<QXmppMamManager::RetrievedMessages>(result);
            for (const QXmppMessage &message : retrieved.messages)
                if (ingest(message, Delivery::ArchivedSilently))
                    ++m_historySyncCount;
            emit historySyncChanged();

            const QString last = retrieved.result.resultSetReply().last();
            if (!retrieved.result.complete() && !last.isEmpty() && last != after) {
                fetchHistoryPage(account, start, end, last, reach);
                return;
            }
            if (reach)
                m_settings.setValue("archive/" + m_jid + "/from",
                                    start.isValid() ? start.toString(Qt::ISODate) : QStringLiteral("all"));
            m_historySyncing = false;
            emit historySyncChanged();
            trace(QStringLiteral("archive: %1 older messages").arg(m_historySyncCount));
            if (!m_currentChat.isEmpty())
                m_messages.reset(m_history.recent(m_currentChat, HistoryLimit));
            m_reloadCurrentChat = false;
        });
}

void Backend::finishArchiveSync() {
    trace("archive: synced");
    if (m_reloadCurrentChat && !m_currentChat.isEmpty())
        m_messages.reset(m_history.recent(m_currentChat, HistoryLimit));
    m_reloadCurrentChat = false;
    // What was read on another device meanwhile isn't news.
    const QString account = m_jid;
    fetchDisplayed([this, account] {
        if (account != m_jid)
            return;
        if (m_archivedUnread > 0 && m_notifier && m_status != "dnd" && notifications())
            notify(QStringLiteral("archive"), QStringLiteral("Omajim"),
                   tr("%n new messages while you were away", "", m_archivedUnread));
        m_archivedUnread = 0;
    });
}

void Backend::fetchDisplayed(std::function<void()> done) {
    if (!m_pubsub || !m_client->isAuthenticated()) {
        if (done)
            done();
        return;
    }
    m_pubsub->requestItems<DisplayedPubSubItem>(m_jid, DisplayedPepNode).then(this, [this, done](auto result) {
        if (const auto *items = std::get_if<QXmppPubSubManager::Items<DisplayedPubSubItem>>(&result)) {
            for (const DisplayedPubSubItem &item : items->items)
                if (!item.id().isEmpty() && !item.stanzaId.isEmpty())
                    applyDisplayed(normalizedJid(item.id()), item.stanzaId);
        }
        if (done)
            done();
    });
}

int Backend::applyDisplayed(const QString &chat, const QString &stanzaId) {
    if (chat.isEmpty() || stanzaId.isEmpty() || isWhatsApp())
        return 0;
    m_displayedPublished.insert(chat, stanzaId);
    const HistoryEntry line = m_history.findByAnyId(chat, stanzaId);
    if (line.id == 0) {
        // Not here yet: when it comes, what's before it is read.
        m_displayedPending.insert(chat, stanzaId);
        return 0;
    }
    m_displayedPending.remove(chat);
    if (!m_displayedUntil.contains(chat) || m_displayedUntil.value(chat) < line.stamp)
        m_displayedUntil.insert(chat, line.stamp);
    const int unread = m_contacts.contact(chat).unread;
    const int left = m_history.incomingAfter(chat, line);
    if (left >= unread)
        return 0;
    m_contacts.setUnread(chat, left);
    m_history.setUnread(chat, left);
    const bool quiet = m_contacts.isMuted(chat) || m_contacts.isArchived(chat);
    if (!quiet)
        m_archivedUnread = std::max(0, m_archivedUnread - (unread - left));
    trace(QStringLiteral("displayed elsewhere: %1, %2 left unread").arg(chat).arg(left));
    return unread - left;
}

bool Backend::readElsewhere(const HistoryEntry &entry) {
    const QString pending = m_displayedPending.value(entry.peer);
    if (!pending.isEmpty() && (pending == entry.archiveId || pending == entry.xmppId)) {
        // The line read elsewhere, just come: it and all before it.
        m_displayedPending.remove(entry.peer);
        m_displayedUntil.insert(entry.peer, entry.stamp);
        const int unread = m_contacts.contact(entry.peer).unread;
        if (unread > 0) {
            m_contacts.setUnread(entry.peer, 0);
            m_history.setUnread(entry.peer, 0);
            if (!m_contacts.isMuted(entry.peer) && !m_contacts.isArchived(entry.peer))
                m_archivedUnread = std::max(0, m_archivedUnread - unread);
        }
        return true;
    }
    // Strictly older: one of the same moment may be new, and is better
    // shown as unread than missed.
    const auto until = m_displayedUntil.constFind(entry.peer);
    return until != m_displayedUntil.cend() && entry.stamp < *until;
}

void Backend::noteRead(const QString &peer, const QString &reader, const QString &messageId) {
    const HistoryEntry line = m_history.findByAnyId(peer, messageId);
    if (line.id == 0 || reader.isEmpty())
        return;
    if (m_history.setReadMarker(peer, reader, messageId, line.stamp) && peer == m_currentChat)
        refreshReaders();
}

QVariantMap Backend::readerInfo(const QString &peer, const QString &reader) const {
    QString name = reader;
    QString avatar;
    if (isWhatsApp()) {
        name = m_contacts.nameOf(reader);
        avatar = m_avatars ? m_avatars->pathFor(reader) : QString();
    } else if (const auto room = m_muc->findRoom(peer)) {
        for (const QXmppMucParticipant &participant : room->participants()) {
            if (participant.nickname().value() != reader)
                continue;
            const QString bare = QXmppUtils::jidToBareJid(participant.jid().value());
            if (!bare.isEmpty() && m_avatars)
                avatar = m_avatars->pathFor(bare);
            break;
        }
    }
    return {{"key", reader}, {"name", name}, {"avatar", avatar.isEmpty() ? QString() : fileUrl(avatar)}};
}

void Backend::refreshReaders() {
    QHash<qint64, QVariantList> readers;
    if (m_rooms.contains(m_currentChat)) {
        const QString self = isWhatsApp() ? m_jid : roomNickname(m_currentChat);
        for (const ReadMarker &marker : m_history.readMarkers(m_currentChat)) {
            if (marker.reader == self)
                continue;
            const int row = m_messages.rowOfMessage(marker.messageId);
            if (row >= 0)
                readers[m_messages.entries().at(row).id] << readerInfo(m_currentChat, marker.reader);
        }
    }
    m_messages.setReaders(readers);
}

void Backend::sendRoomMarker(const QString &room) {
    if (!sendReadMarkers() || isWhatsApp() || room != m_currentChat || !m_client->isAuthenticated())
        return;
    auto joined = m_muc->findRoom(room);
    if (!joined || !joined->joined().value())
        return;
    // The newest of theirs, by the room's id for it, as XEP-0333 asks.
    QString id;
    const QList<HistoryEntry> &entries = m_messages.entries();
    for (qsizetype i = entries.size() - 1; i >= 0 && id.isEmpty(); --i)
        if (!entries[i].outgoing && !entries[i].archiveId.isEmpty())
            id = entries[i].archiveId;
    if (id.isEmpty() || m_roomMarked.value(room) == id)
        return;
    m_roomMarked.insert(room, id);
    QXmppMessage marker;
    marker.setMarker(QXmppMessage::Displayed);
    marker.setMarkerId(id);
    joined->sendMessage(marker);
}

void Backend::queueDisplayed(const QString &chat) {
    if (chat.isEmpty() || isWhatsApp())
        return;
    m_displayedQueue.insert(chat);
    m_displayedTimer->start();
}

void Backend::publishDisplayed(const QString &chat) {
    if (!m_pubsub || !m_client->isAuthenticated() || isWhatsApp())
        return;
    const QString stanzaId = m_history.lastArchiveId(chat);
    if (stanzaId.isEmpty() || m_displayedPublished.value(chat) == stanzaId)
        return;
    m_displayedPublished.insert(chat, stanzaId);
    const HistoryEntry line = m_history.findByAnyId(chat, stanzaId);
    if (line.id != 0)
        m_displayedUntil.insert(chat, std::max(m_displayedUntil.value(chat), line.stamp));
    DisplayedPubSubItem item;
    item.setId(chat);
    item.stanzaId = stanzaId;
    // A room's ids are the room's; ours are our server's.
    item.by = m_rooms.contains(chat) ? chat : m_jid;
    QXmppPubSubPublishOptions options;
    options.setPersistItems(true);
    options.setMaxItems(QXmppPubSubNodeConfig::Max());
    options.setSendLastItem(QXmppPubSubNodeConfig::SendLastItemType::Never);
    options.setAccessModel(QXmppPubSubNodeConfig::Allowlist);
    m_pubsub->publishOwnPepItem(DisplayedPepNode, item, options).then(this, [this, item](auto result) {
        const auto *error = std::get_if<QXmppError>(&result);
        if (!error)
            return;
        // A node another client made with other options refuses ours;
        // its own still keep the items.
        trace("displayed: publishing with options for " + item.id() + " failed: " + error->description);
        m_pubsub->publishOwnPepItem(DisplayedPepNode, item).then(this, [this, item](auto retry) {
            if (const auto *again = std::get_if<QXmppError>(&retry))
                trace("displayed: couldn't publish for " + item.id() + ": " + again->description);
        });
    });
}

void Backend::openChat(const QString &jid) {
    const QString bare = normalizedJid(jid);
    if (bare.isEmpty())
        return;
    // The one open already stays as it is, scrolled to its end.
    if (bare == m_currentChat) {
        if (m_windowActive)
            clearUnread(bare);
        markRead(bare);
        emit currentChatReselected();
        return;
    }
    if (bare != m_currentChat && (m_sentState == QXmppMessage::Composing || m_sentState == QXmppMessage::Paused))
        sendChatState(QXmppMessage::Active);
    m_pauseTimer->stop();
    m_sentState = 0;
    if (bare != m_currentChat) {
        cancelEditing();
        cancelReply();
    }
    m_currentChat = bare;
    if (!m_contacts.isOpen(bare))
        openConversation(bare);
    m_messages.reset(m_history.recent(bare, HistoryLimit));
    for (const HistoryEntry &entry : m_messages.entries()) {
        ensurePreview(entry);
        decorate(entry);
    }
    if (m_windowActive)
        clearUnread(bare);
    markRead(bare);
    if (m_rooms.contains(bare)) {
        if (isWhatsApp()) {
            if (m_wa && m_waState == QLatin1String("connected"))
                m_wa->fetchGroupInfo(bare);
        } else {
            enterRoom(bare);
        }
    } else if (!isWhatsApp() && currentChatPresence() == "offline" && !m_lastSeen.contains(bare)) {
        requestLastActivity(bare);
    }
    emit currentChatChanged();
    emit typingChanged();
    emit participantsChanged();
    emit lastSeenChanged();
}

void Backend::closeChat() {
    if (m_currentChat.isEmpty())
        return;
    m_currentChat.clear();
    m_messages.reset({});
    emit currentChatChanged();
    emit typingChanged();
}

void Backend::setDraft(const QString &jid, const QVariantList &runs) {
    if (jid.isEmpty())
        return;
    QString plain;
    for (const QVariant &run : runs)
        plain += run.toMap().value("text").toString();
    if (plain.trimmed().isEmpty()) {
        if (!m_drafts.remove(jid))
            return;
    } else {
        if (m_drafts.value(jid) == runs)
            return;
        m_drafts.insert(jid, runs);
    }
    m_contacts.setDraft(jid, plain.trimmed().isEmpty() ? QString() : plain.simplified());
    m_unsavedDrafts.insert(jid);
    m_draftTimer->start();
}

void Backend::saveDrafts() {
    if (m_draftTimer)
        m_draftTimer->stop();
    for (const QString &jid : std::as_const(m_unsavedDrafts)) {
        const auto it = m_drafts.constFind(jid);
        m_history.setDraft(jid, it == m_drafts.cend()
                                    ? QString()
                                    : QString::fromUtf8(QJsonDocument(QJsonArray::fromVariantList(*it)).toJson(QJsonDocument::Compact)));
    }
    m_unsavedDrafts.clear();
}

bool Backend::sendComposed(const QVariantList &runs) {
    QList<RichText::Run> parts;
    for (const QVariant &value : runs) {
        const QVariantMap map = value.toMap();
        RichText::Run run;
        run.text = map.value("text").toString();
        run.bold = map.value("bold").toBool();
        run.italic = map.value("italic").toBool();
        run.underline = map.value("underline").toBool();
        run.strike = map.value("strike").toBool();
        run.code = map.value("code").toBool();
        run.block = map.value("block").toBool();
        run.color = map.value("color").toString();
        run.background = map.value("background").toString();
        parts << run;
    }
    QString plain;
    for (const RichText::Run &run : std::as_const(parts))
        plain += run.text;
    const RichText::Message message = RichText::compose(parts, m_smileys->findOwn(plain));
    return sendMessage(message.body, message.xhtml);
}

bool Backend::sendMessage(const QString &text, const QString &xhtml) {
    const QString body = text.trimmed();
    if (body.isEmpty() || m_currentChat.isEmpty())
        return false;
    if (isWhatsApp()) {
        if (editing())
            return sendCorrection(body, xhtml);
        return sendWhatsAppMessage(body);
    }
    // A correction or a room needs the connection; a message to someone
    // waits for it.
    const bool connected = m_client->isAuthenticated();
    if (!connected && (editing() || m_rooms.contains(m_currentChat))) {
        setError(tr("You're offline, so the message wasn't sent."));
        return false;
    }
    if (editing())
        return sendCorrection(body, xhtml);
    if (m_rooms.contains(m_currentChat)) {
        auto room = m_muc->findRoom(m_currentChat);
        if (!room || !room->joined().value()) {
            setError(tr("You aren't in %1 right now, so the message wasn't sent.").arg(currentChatName()));
            return false;
        }
        // The room echoes our message back; the id tells it apart.
        QXmppMessage message;
        message.setBody(body);
        message.setId(QXmppUtils::generateStanzaUuid());
        message.setOriginId(message.id());
        HistoryEntry entry;
        entry.peer = m_currentChat;
        entry.outgoing = true;
        entry.body = body;
        entry.xmppId = message.id();
        entry.sender = roomNickname(m_currentChat);
        quoteReply(message, entry);
        attachSmileys(message, entry, xhtml);
        if (m_forwarding) {
            entry.forwarded = true;
            markForwarded(message);
        }
        entry.sendState = HistoryEntry::Pending;
        const qint64 id = addEntry(entry);
        const QString name = currentChatName();
        room->sendMessage(message).then(this, [this, name, id](QXmpp::Result<> &&result) {
            if (auto *error = std::get_if<QXmppError>(&result))
                setError(tr("The message to %1 wasn't sent: %2").arg(name, error->description));
            else
                setSendState(id, HistoryEntry::Sent);
        });
        cancelReply();
        return true;
    }

    QXmppMessage message({}, m_currentChat, body);
    message.setType(QXmppMessage::Chat);
    // An id of its own: QXmpp's (qx1, qx2…) start over on every run, and a
    // repeated one is taken for a message already there.
    message.setId(QXmppUtils::generateStanzaUuid());
    message.setOriginId(message.id());
    // Asks the other side to say it got it (XEP-0184) and when it's read
    // (XEP-0333).
    message.setReceiptRequested(true);
    message.setMarkable(true);
    if (m_chatStatePeers.contains(m_currentChat))
        message.setState(QXmppMessage::Active);
    m_sentState = QXmppMessage::Active;
    m_pauseTimer->stop();
    HistoryEntry entry;
    entry.peer = m_currentChat;
    entry.outgoing = true;
    entry.body = body;
    entry.xmppId = message.id();
    quoteReply(message, entry);
    attachSmileys(message, entry, xhtml);
    if (m_forwarding) {
        entry.forwarded = true;
        markForwarded(message);
    }
    // Waiting until the server has it; offline, until there's a connection.
    entry.sendState = HistoryEntry::Pending;
    const qint64 id = addEntry(entry);
    if (connected)
        sendTracked(std::move(message), id);
    cancelReply();
    return true;
}

void Backend::sendTracked(QXmppMessage &&message, qint64 id) {
    if (id == 0)
        return;
    m_sending.insert(id);
    m_client->send(std::move(message)).then(this, [this, id](QXmpp::SendResult &&result) {
        // Not sent: it stays waiting, and goes again on the next connection.
        if (std::holds_alternative<QXmppError>(result)) {
            m_sending.remove(id);
            return;
        }
        // The server confirmed it (Stream Management, XEP-0198).
        if (std::get<QXmpp::SendSuccess>(result).acknowledged) {
            m_sending.remove(id);
            setSendState(id, HistoryEntry::Sent);
            return;
        }
        // Only written to the connection, which without a network takes a
        // while to notice it's gone. A ping to the server (XEP-0199) answered
        // says it got the message: the stream delivers in order.
        QXmppPingIq ping;
        ping.setTo(QXmppUtils::jidToDomain(m_jid));
        m_client->sendIq(std::move(ping)).then(this, [this, id](QXmppClient::IqResult &&answer) {
            m_sending.remove(id);
            if (std::holds_alternative<QDomElement>(answer))
                setSendState(id, HistoryEntry::Sent);
        });
    });
}

void Backend::setSendState(qint64 id, int state) {
    const HistoryEntry entry = m_history.byId(id);
    // A later state (received, read) may have come first.
    if (entry.id == 0 || entry.sendState >= state)
        return;
    m_history.setSendState(id, state);
    if (entry.peer == m_currentChat)
        m_messages.setSendState(id, state);
}

void Backend::sendPending() {
    // What was written while offline, in the order it was written.
    const QList<HistoryEntry> waiting = m_history.pending();
    for (const HistoryEntry &entry : waiting) {
        if (m_sending.contains(entry.id) || m_rooms.contains(entry.peer))
            continue;
        QXmppMessage message({}, entry.peer, entry.body);
        message.setType(QXmppMessage::Chat);
        // The same id, so its receipt and read marker find it.
        message.setId(entry.xmppId);
        message.setReceiptRequested(true);
        message.setMarkable(true);
        if (!entry.xhtml.isEmpty())
            message.setXhtml(entry.xhtml);
        else if (!entry.smileys.isEmpty())
            message.setXhtml(SmileyStore::xhtmlFor(entry.body, entry.smileys));
        if (entry.forwarded)
            markForwarded(message);
        if (!entry.replyId.isEmpty())
            message.setReply(QXmpp::Reply{entry.peer, entry.replyId});
        sendTracked(std::move(message), entry.id);
    }
}

bool Backend::sendReadMarkers() const {
    return m_settings.value("ui/readMarkers", true).toBool();
}

void Backend::setSendReadMarkers(bool on) {
    if (on == sendReadMarkers())
        return;
    m_settings.setValue("ui/readMarkers", on);
    emit sendReadMarkersChanged();
}

void Backend::clearUnread(const QString &peer) {
    m_contacts.clearUnread(peer);
    m_history.setUnread(peer, 0);
}

void Backend::markRead(const QString &peer) {
    if (isWhatsApp()) {
        if (peer != m_currentChat || !m_windowActive || !m_wa || m_waState != QLatin1String("connected"))
            return;
        const QStringList ids = m_waUnreadIds.take(peer);
        if (ids.isEmpty() || !sendReadMarkers())
            return;
        m_wa->markRead(peer, ids);
        return;
    }
    // Seen: the conversation on screen, the window in front.
    if (peer != m_currentChat || !m_windowActive || !m_client->isAuthenticated())
        return;
    queueDisplayed(peer);
    const QString id = m_markable.take(peer);
    if (id.isEmpty() || !sendReadMarkers())
        return;
    QXmppMessage marker({}, peer);
    marker.setType(QXmppMessage::Chat);
    marker.setMarker(QXmppMessage::Displayed);
    marker.setMarkerId(id);
    m_client->send(std::move(marker));
}

void Backend::handleChatState(const QString &peer, int state) {
    m_chatStatePeers.insert(peer);
    const bool typing = state == QXmppMessage::Composing;
    if (typing) {
        m_typing.insert(peer, QDateTime::currentDateTimeUtc().addSecs(30));
        if (!m_typingExpiry->isActive())
            m_typingExpiry->start();
    } else if (!m_typing.remove(peer)) {
        return;
    }
    if (peer == m_currentChat)
        emit typingChanged();
}

void Backend::setComposing(bool composing) {
    if (composing) {
        // One "composing" per burst of typing, then "paused" once it stops.
        if (m_sentState != QXmppMessage::Composing)
            sendChatState(QXmppMessage::Composing);
        m_pauseTimer->start();
    } else {
        m_pauseTimer->stop();
        if (m_sentState == QXmppMessage::Composing || m_sentState == QXmppMessage::Paused)
            sendChatState(QXmppMessage::Active);
    }
}

void Backend::sendChatState(int state) {
    m_sentState = state;
    if (isWhatsApp()) {
        if (m_currentChat.isEmpty() || !m_wa || m_waState != QLatin1String("connected"))
            return;
        m_wa->sendTyping(m_currentChat, state == QXmppMessage::Composing);
        return;
    }
    if (m_currentChat.isEmpty() || !m_chatStatePeers.contains(m_currentChat) || !m_client->isAuthenticated())
        return;
    QXmppMessage message({}, m_currentChat);
    message.setType(QXmppMessage::Chat);
    message.setState(QXmppMessage::State(state));
    m_client->send(std::move(message));
}

bool Backend::serverUploadAvailable() const {
    if (isWhatsApp())
        return m_waState == QLatin1String("connected");
    return m_uploads->support() == QXmppHttpUploadManager::Support::Supported;
}

void Backend::chooseFileToSend(const QString &method) {
    if (m_currentChat.isEmpty() || !m_filePicker)
        return;
    pickFile(method, tr("Send a file to %1").arg(currentChatName()));
}

void Backend::sendFile(const QString &path, const QString &method) {
    if (m_currentChat.isEmpty())
        return;
    // A file dropped on the window arrives as a file:// URL.
    const QFileInfo info(path.startsWith("file:") ? QUrl(path).toLocalFile() : path);
    if (!info.isFile() || !info.isReadable()) {
        setError(tr("%1 can't be read.").arg(path));
        return;
    }
    if (isWhatsApp()) {
        sendWhatsAppFile(info);
        return;
    }
    if (method == "direct")
        sendFileDirect(info);
    else
        uploadFile(info);
}

void Backend::sendFileDirect(const QFileInfo &info) {
    // SI goes to one person's device; a room has no device to send to.
    if (m_rooms.contains(m_currentChat)) {
        setError(tr("Files can't be sent directly to a group chat. Send them through the server instead."));
        return;
    }
    // A file goes straight to one of the contact's devices, so it has to be
    // online; the server doesn't hold it for later.
    const QString resource = bestResource(m_currentChat);
    if (!m_client->isAuthenticated() || resource.isEmpty()) {
        setError(tr("%1 is offline. Files go directly to a connected device, so try again when they're online.")
                     .arg(currentChatName()));
        return;
    }
    // The contact connects to us on our port, unless ufw drops it: then the
    // server's proxy carries the file, or, without one, the XMPP stream
    // itself (IBB), slow but sure to pass.
    const auto blocked = Firewall().isIncomingPortBlocked(directTransferPort(), "tcp", Firewall::localAddresses());
    QString route = "direct";
    m_transfers->setProxy(m_proxy);
    m_transfers->setProxyOnly(false);
    m_transfers->setSupportedMethods(QXmppTransferJob::AnyMethod);
    if (blocked.value_or(false)) {
        if (!m_proxy.isEmpty()) {
            m_transfers->setProxyOnly(true);
            route = "proxy-ufw";
        } else {
            m_transfers->setSupportedMethods(QXmppTransferJob::InBandMethod);
            route = "ibb-ufw";
        }
    }
    trace(QStringLiteral("si: sending %1 (%2)").arg(info.fileName(), route));
    QXmppTransferJob *job = m_transfers->sendFile(m_currentChat + "/" + resource, info.absoluteFilePath());
    if (!job) {
        setError(tr("The transfer of %1 couldn't start.").arg(info.fileName()));
        return;
    }

    HistoryEntry entry;
    entry.peer = m_currentChat;
    entry.outgoing = true;
    entry.kind = "file";
    entry.body = info.fileName();
    entry.filePath = info.absoluteFilePath();
    entry.fileSize = info.size();
    entry.state = "offered";
    if (!addEntry(entry)) {
        job->abort();
        return;
    }
    m_jobs.insert(entry.id, {job, entry.peer, entry.filePath, {}, false, route});
    m_messages.setRoute(entry.id, route);
    watchTransfer(entry.id, job);
}

void Backend::uploadFile(const QFileInfo &info) {
    if (!m_client->isAuthenticated()) {
        setError(tr("You're offline, so the file wasn't sent."));
        return;
    }
    if (!serverUploadAvailable()) {
        setError(tr("Your server doesn't take files (HTTP Upload). Send it directly to the person instead."));
        return;
    }
    const auto services = m_uploads->services();
    if (!services.isEmpty() && services.first().sizeLimit() && quint64(info.size()) > *services.first().sizeLimit()) {
        setError(tr("%1 is %2, and your server takes files up to %3.")
                     .arg(info.fileName(), Files::formatSize(info.size()),
                          Files::formatSize(qint64(*services.first().sizeLimit()))));
        return;
    }
    if (m_rooms.contains(m_currentChat)) {
        auto room = m_muc->findRoom(m_currentChat);
        if (!room || !room->joined().value()) {
            setError(tr("You aren't in %1 right now, so the file wasn't sent.").arg(currentChatName()));
            return;
        }
    }

    HistoryEntry entry;
    entry.peer = m_currentChat;
    entry.outgoing = true;
    entry.kind = "file";
    entry.body = info.fileName();
    entry.filePath = info.absoluteFilePath();
    entry.fileSize = info.size();
    entry.state = "uploading";
    if (m_rooms.contains(m_currentChat))
        entry.sender = roomNickname(m_currentChat);
    if (!addEntry(entry))
        return;

    const qint64 id = entry.id;
    const QString peer = entry.peer;
    auto upload = m_uploads->uploadFile(info);
    m_uploadJobs.insert(id, upload);
    connect(upload.get(), &QXmppHttpUpload::progressChanged, this, [this, id] {
        if (auto job = m_uploadJobs.value(id))
            m_messages.setProgress(id, job->progress());
    });
    connect(upload.get(), &QXmppHttpUpload::finished, this,
            [this, id, peer, name = info.fileName(), path = info.absoluteFilePath()](const QXmppHttpUpload::Result &result) {
        m_uploadJobs.remove(id);
        if (const QUrl *url = std::get_if<QUrl>(&result)) {
            const QString messageId = sendFileLink(peer, *url);
            m_history.setLink(id, url->toString(), messageId);
            m_messages.setLink(id, url->toString(), messageId);
            updateTransfer(id, "done", path);
        } else if (std::holds_alternative<QXmpp::Cancelled>(result)) {
            updateTransfer(id, "canceled", path);
        } else {
            updateTransfer(id, "failed", path);
            setError(tr("%1 couldn't be uploaded: %2").arg(name, std::get<QXmppError>(result).description));
        }
    });
}

QString Backend::sendFileLink(const QString &peer, const QUrl &url) {
    // The body is the link itself, as Gajim and Conversations expect, so
    // clients without file support still show something useful.
    QXmppMessage message({}, peer, url.toString());
    message.setOutOfBandUrl(url.toString());
    const QString id = QXmppUtils::generateStanzaUuid();
    message.setId(id);
    if (m_rooms.contains(peer)) {
        if (auto room = m_muc->findRoom(peer)) {
            message.setOriginId(id);
            room->sendMessage(message);
        }
        return id;
    }
    message.setType(QXmppMessage::Chat);
    message.setReceiptRequested(true);
    m_client->send(std::move(message));
    return id;
}

void Backend::applyOutOfBand(HistoryEntry &entry, const QXmppMessage &message) const {
    // A message whose whole body is the shared link is a file, not text.
    const QString url = message.outOfBandUrl();
    if (url.isEmpty() || message.body().trimmed() != url)
        return;
    const QUrl parsed(url);
    if (parsed.scheme() != "https" && parsed.scheme() != "http")
        return;
    entry.kind = "file";
    entry.url = url;
    entry.body = Files::safeFileName(parsed.fileName(QUrl::FullyDecoded));
    entry.state = entry.outgoing ? "done" : "remote";
}

QString Backend::downloadDirectory() const {
    return m_downloadDirectory.isEmpty()
        ? QStandardPaths::writableLocation(QStandardPaths::DownloadLocation) : m_downloadDirectory;
}

void Backend::downloadFile(qint64 messageId) {
    if (isWhatsApp()) {
        downloadWhatsAppFile(messageId);
        return;
    }
    if (m_downloads.contains(messageId))
        return;
    const QString url = m_messages.url(messageId);
    if (url.isEmpty())
        return;
    const QString directory = downloadDirectory();
    if (!QDir().mkpath(directory)) {
        setError(tr("The download folder %1 can't be created.").arg(directory));
        return;
    }
    const QString path = Files::uniquePath(directory, Files::safeFileName(QUrl(url).fileName(QUrl::FullyDecoded)));
    // QSaveFile writes beside the target and renames when complete, so a
    // broken download never looks finished.
    auto *file = new QSaveFile(path);
    if (!file->open(QIODevice::WriteOnly)) {
        setError(tr("%1 can't be written: %2").arg(path, file->errorString()));
        delete file;
        return;
    }

    QNetworkReply *reply = m_network->get(QNetworkRequest(QUrl(url)));
    file->setParent(reply);
    m_downloads.insert(messageId, reply);
    updateTransfer(messageId, "downloading", path);
    connect(reply, &QNetworkReply::readyRead, file, [reply, file] { file->write(reply->readAll()); });
    connect(reply, &QNetworkReply::downloadProgress, this, [this, messageId](qint64 done, qint64 total) {
        if (total > 0)
            m_messages.setProgress(messageId, double(done) / double(total));
    });
    connect(reply, &QNetworkReply::finished, this, [this, messageId, reply, file, path] {
        m_downloads.remove(messageId);
        file->write(reply->readAll());
        if (reply->error() == QNetworkReply::NoError && file->commit()) {
            m_messages.setProgress(messageId, 1.0);
            updateTransfer(messageId, "done", path);
        } else {
            file->cancelWriting();
            const bool canceled = reply->error() == QNetworkReply::OperationCanceledError;
            updateTransfer(messageId, canceled ? "remote" : "failed", {});
            if (!canceled)
                setError(tr("%1 couldn't be downloaded: %2").arg(QFileInfo(path).fileName(), reply->errorString()));
        }
        reply->deleteLater();
    });
}

bool Backend::trustsCertificateOf(const QList<QSslError> &errors) const {
    const QList<QSslCertificate> pinned = trustedCertificates();
    for (const QSslError &error : errors)
        if (error.certificate().isNull() || !pinned.contains(error.certificate()))
            return false;
    return !errors.isEmpty();
}

void Backend::acceptFile(qint64 messageId) {
    auto it = m_jobs.find(messageId);
    if (it == m_jobs.end() || !it->job || it->job->direction() != QXmppTransferJob::IncomingDirection)
        return;
    const QString directory = downloadDirectory();
    if (!QDir().mkpath(directory)) {
        setError(tr("The download folder %1 can't be created.").arg(directory));
        return;
    }
    // It arrives as a ".part" file and gets its real name only once it's
    // complete and checked, so a broken transfer never looks finished.
    it->finalPath = Files::uniquePath(directory, Files::safeFileName(it->job->fileName()));
    it->partPath = it->finalPath + ".part";
    it->job->accept(it->partPath);
    updateTransfer(messageId, "active", it->finalPath);
}

void Backend::refuseFile(qint64 messageId) {
    auto it = m_jobs.find(messageId);
    if (it == m_jobs.end())
        return;
    it->canceledHere = true;
    if (it->job)
        it->job->abort();
    updateTransfer(messageId, "refused", {});
}

void Backend::cancelTransfer(qint64 messageId) {
    if (auto upload = m_uploadJobs.value(messageId)) {
        upload->cancel();
        return;
    }
    if (QNetworkReply *download = m_downloads.value(messageId)) {
        download->abort();
        return;
    }
    auto it = m_jobs.find(messageId);
    if (it == m_jobs.end())
        return;
    it->canceledHere = true;
    if (it->job)
        it->job->abort();
}

void Backend::openFile(const QString &path) {
    if (!QFileInfo::exists(path)) {
        setError(tr("%1 isn't there anymore.").arg(path));
        return;
    }
    QDesktopServices::openUrl(QUrl::fromLocalFile(path));
}

void Backend::watchTransfer(qint64 id, QXmppTransferJob *job) {
    connect(job, &QXmppTransferJob::stateChanged, this, [this, id, job](QXmppTransferJob::State state) {
        if (state != QXmppTransferJob::TransferState)
            return;
        // Now the method is settled: what the other side picked of what we offered.
        auto it = m_jobs.find(id);
        if (it != m_jobs.end()) {
            const bool ufw = it->route.endsWith("-ufw");
            if (job->method() == QXmppTransferJob::InBandMethod)
                it->route = ufw ? "ibb-ufw" : "ibb";
            else if (job->direction() == QXmppTransferJob::IncomingDirection)
                it->route = "socks";
            m_messages.setRoute(id, it->route);
            trace(QStringLiteral("si: transferring by %1").arg(it->route));
        }
        updateTransfer(id, "active", m_jobs.value(id).finalPath);
    });
    connect(job, &QXmppTransferJob::progress, this, [this, id](qint64 done, qint64 total) {
        if (total > 0)
            m_messages.setProgress(id, double(done) / double(total));
    });
    connect(job, &QXmppTransferJob::finished, this, [this, id] { finishTransfer(id); });
}

void Backend::finishTransfer(qint64 id) {
    auto it = m_jobs.find(id);
    if (it == m_jobs.end() || !it->job)
        return;
    QXmppTransferJob *job = it->job;
    const bool incoming = job->direction() == QXmppTransferJob::IncomingDirection;
    const QXmppTransferJob::Error error = job->error();

    QString state, path = it->finalPath;
    if (error == QXmppTransferJob::NoError) {
        state = "done";
        if (incoming) {
            // Someone may have taken the name while it downloaded.
            if (QFileInfo::exists(path))
                path = Files::uniquePath(QFileInfo(path).absolutePath(), QFileInfo(path).fileName());
            if (!QFile::rename(it->partPath, path)) {
                state = "failed";
                setError(tr("%1 arrived but couldn't be renamed from %2.").arg(path, it->partPath));
                path = it->partPath;
            } else if (m_notifier && m_status != "dnd") {
                notify("file:" + path, tr("File received"),
                                   tr("%1 from %2 is in %3.")
                                       .arg(QFileInfo(path).fileName(),
                                            m_contacts.nameOf(it->peer),
                                            QFileInfo(path).absolutePath()));
            }
        }
    } else {
        if (incoming && !it->partPath.isEmpty())
            QFile::remove(it->partPath);
        if (it->canceledHere) {
            state = incoming && it->partPath.isEmpty() ? "refused" : "canceled";
        } else if (error == QXmppTransferJob::AbortError) {
            state = incoming ? "canceled" : "refused";
        } else {
            state = "failed";
            const QString name = QFileInfo(it->finalPath).fileName();
            switch (error) {
            case QXmppTransferJob::FileAccessError:
                setError(tr("%1 couldn't be read or written.").arg(name));
                break;
            case QXmppTransferJob::FileCorruptError:
                setError(tr("%1 arrived damaged (size or checksum don't match), so it was discarded.").arg(name));
                break;
            default:
                setError(tr("The transfer with %1 failed. If you're sending, the other side may not be able to "
                            "reach this computer: check the firewall (ufw).")
                             .arg(m_contacts.nameOf(it->peer)));
            }
        }
        if (!incoming)
            path = it->finalPath;
        else
            path.clear();
    }
    m_messages.setProgress(id, state == "done" ? 1.0 : 0.0);
    updateTransfer(id, state, path);
    m_jobs.erase(it);
    job->deleteLater();
}

void Backend::updateTransfer(qint64 id, const QString &state, const QString &path) {
    m_history.updateFile(id, state, path);
    m_messages.updateFile(id, state, path);
    if (state == "done" && TextFormat::isImageName(path))
        showPreview(id, path);
}

bool Backend::addContact(const QString &jid, const QString &name) {
    const QString bare = normalizedJid(jid);
    if (!bare.contains('@')) {
        setError(tr("Write the address as name@server."));
        return false;
    }
    if (!m_client->isAuthenticated()) {
        setError(tr("You're offline, so the contact can't be added."));
        return false;
    }
    m_roster->addItem(bare, name.trimmed());
    m_roster->subscribe(bare);
    return true;
}

void Backend::acceptRequest(const QString &jid) {
    m_roster->acceptSubscription(jid);
    // Accepting someone means wanting to see them too, as other clients do.
    const auto entry = m_roster->getRosterEntry(jid);
    if (entry.subscriptionType() != QXmppRosterIq::Item::Both &&
        entry.subscriptionType() != QXmppRosterIq::Item::To)
        m_roster->subscribe(jid);
    m_requests.removeAll(jid);
    emit subscriptionRequestsChanged();
}

void Backend::refuseRequest(const QString &jid) {
    m_roster->refuseSubscription(jid);
    m_requests.removeAll(jid);
    emit subscriptionRequestsChanged();
}

QString Backend::roomNickname(const QString &jid) const {
    if (auto room = m_muc->findRoom(jid); room && room->joined().value())
        return room->nickname().value();
    if (const QString fallback = m_rooms.value(jid).fallbackNickname; !fallback.isEmpty())
        return fallback;
    const QString chosen = m_rooms.value(jid).nickname;
    return chosen.isEmpty() ? QXmppUtils::jidToUser(m_jid) : chosen;
}

QStringList Backend::currentRoomParticipants() const {
    if (isWhatsApp()) {
        QStringList names;
        const QStringList jids = m_waGroupParticipants.value(m_currentChat);
        names.reserve(jids.size());
        for (const QString &j : jids)
            names << (j == m_jid && !m_ownNickname.isEmpty() ? m_ownNickname : m_contacts.nameOf(j));
        QCollator collator;
        collator.setCaseSensitivity(Qt::CaseInsensitive);
        std::sort(names.begin(), names.end(), [&](const QString &a, const QString &b) { return collator.compare(a, b) < 0; });
        return names;
    }
    QStringList names;
    if (!m_rooms.contains(m_currentChat))
        return names;
    if (auto room = m_muc->findRoom(m_currentChat); room && room->joined().value()) {
        const auto participants = room->participants();
        for (const QXmppMucParticipant &participant : participants)
            names << participant.nickname().value();
    }
    QCollator collator;
    collator.setCaseSensitivity(Qt::CaseInsensitive);
    std::sort(names.begin(), names.end(), [&](const QString &a, const QString &b) { return collator.compare(a, b) < 0; });
    return names;
}

void Backend::addRoom(const QString &jid, const Room &room) {
    m_rooms.insert(jid, room);
    m_contacts.upsertRoom(jid, room.name);
    if (!m_history.isKnownChat(jid))
        openConversation(jid);
    refreshRoom(jid);
}

void Backend::enterRoom(const QString &jid) {
    if (!m_client->isAuthenticated() || m_joiningRooms.contains(jid))
        return;
    if (auto room = m_muc->findRoom(jid); room && room->joined().value()) {
        refreshRoom(jid);
        return;
    }
    m_joiningRooms.insert(jid);

    // Only what we haven't stored yet: since the newest line we have, or a
    // first page of history for a room we've never been in.
    QXmpp::Muc::HistoryOptions history;
    const QDateTime last = m_history.lastStamp(jid);
    if (last.isValid())
        history.setSince(last);
    else
        history.setMaxStanzas(RoomHistoryStanzas);

    m_muc->joinRoom(jid, roomNickname(jid), history, m_rooms.value(jid).password)
        .then(this, [this, jid](QXmpp::Result<QXmppMucRoomV2> &&result) {
            m_joiningRooms.remove(jid);
            if (auto *error = std::get_if<QXmppError>(&result)) {
                const auto stanzaError = error->value<QXmppStanza::Error>();
                const auto condition = stanzaError ? stanzaError->condition() : QXmppStanza::Error::NoCondition;
                trace(QStringLiteral("muc: joining %1 as %2 failed (%3): %4")
                          .arg(jid, roomNickname(jid)).arg(int(condition)).arg(error->description));
                // Our nickname taken (by someone else, or by a copy of us
                // the room still holds): in with "nick_" for now, as Gajim.
                if (condition == QXmppStanza::Error::Conflict && m_rooms.contains(jid)) {
                    const QString chosen = m_rooms.value(jid).nickname.isEmpty() ? QXmppUtils::jidToUser(m_jid)
                                                                                 : m_rooms.value(jid).nickname;
                    const QString tried = roomNickname(jid);
                    if (tried.size() - chosen.size() < 3) {
                        m_rooms[jid].fallbackNickname = tried + "_";
                        enterRoom(jid);
                        return;
                    }
                }
                // What a retry can't fix: a password, a ban, members only, no
                // such room. Anything else (the service down, no answer) is
                // tried again, quietly after the first time.
                static const QList<QXmppStanza::Error::Condition> lasting{
                    QXmppStanza::Error::NotAuthorized, QXmppStanza::Error::Forbidden,
                    QXmppStanza::Error::RegistrationRequired, QXmppStanza::Error::ItemNotFound,
                    QXmppStanza::Error::NotAllowed, QXmppStanza::Error::Conflict,
                    QXmppStanza::Error::JidMalformed, QXmppStanza::Error::Gone,
                    QXmppStanza::Error::NotAcceptable};
                const bool retrying = m_rejoinAttempts.contains(jid);
                if (!retrying || lasting.contains(condition))
                    setError(tr("Couldn't join %1: %2").arg(m_contacts.nameOf(jid), error->description));
                if (lasting.contains(condition))
                    m_rejoinAttempts.remove(jid);
                else
                    scheduleRejoin(jid);
            } else {
                trace("muc: joined " + jid + " as " + roomNickname(jid));
                m_rejoinAttempts.remove(jid);
                // In after all (a room that didn't exist yet, a service that
                // came back): the error about it is old news.
                if (m_errorText.startsWith(tr("Couldn't join %1: %2").arg(m_contacts.nameOf(jid), QString())))
                    dismissError();
            }
            refreshRoom(jid);
        });
}

void Backend::scheduleRejoin(const QString &jid) {
    // Only a room we want to be in: kept to join, or the one on screen.
    if (!m_rooms.contains(jid) || (!m_rooms.value(jid).autojoin && jid != m_currentChat)
        || m_rejoinPending.contains(jid))
        return;
    static const int delays[] = {5, 15, 30, 60, 120, 300};
    const int attempt = m_rejoinAttempts.value(jid);
    const int seconds = delays[std::min<int>(attempt, int(std::size(delays)) - 1)];
    m_rejoinAttempts.insert(jid, attempt + 1);
    m_rejoinPending.insert(jid);
    const QString account = m_jid;
    QTimer::singleShot(std::chrono::seconds(seconds), this, [this, account, jid] {
        if (!m_rejoinPending.remove(jid) || account != m_jid || !m_rooms.contains(jid))
            return;
        enterRoom(jid);
    });
}

void Backend::refreshRoom(const QString &jid) {
    if (!m_rooms.contains(jid))
        return;
    auto room = m_muc->findRoom(jid);
    if (room && room->joined().value())
        m_contacts.setPresence(jid, "online", room->subject().value());
    else
        m_contacts.setPresence(jid, "offline", {});
    if (jid == m_currentChat)
        emit participantsChanged();
}

void Backend::ingestRoomMessage(const QString &roomJid, const QXmppMessage &message, Delivery delivery) {
    if (const auto reaction = message.reaction()) {
        applyReaction(roomJid, QXmppUtils::jidToResource(message.from()), *reaction, delivery == Delivery::Live);
        return;
    }
    // Someone read up to a line (XEP-0333); ours, back from the room, isn't news.
    if ((message.marker() == QXmppMessage::Displayed || message.marker() == QXmppMessage::Acknowledged)
        && !message.markedId().isEmpty()) {
        const QString nick = QXmppUtils::jidToResource(message.from());
        if (!nick.isEmpty() && nick != roomNickname(roomJid))
            noteRead(roomJid, nick, message.markedId());
        if (message.body().isEmpty())
            return;
    }
    // Taken back: by its writer here, by a moderator in messageRetracted.
    // Its body is only a fallback for apps that don't know retractions.
    if (const auto retraction = message.retraction()) {
        if (!retraction->moderation()) {
            const QString nick = QXmppUtils::jidToResource(message.from());
            applyRetraction(roomJid, retraction->retractedId(), !nick.isEmpty() && nick == roomNickname(roomJid), nick);
        }
        return;
    }
    // A message without a body is a subject change or a state; the header
    // shows the subject.
    if (message.body().isEmpty()) {
        refreshRoom(roomJid);
        return;
    }
    HistoryEntry entry;
    entry.peer = roomJid;
    entry.sender = QXmppUtils::jidToResource(message.from());
    entry.outgoing = !entry.sender.isEmpty() && entry.sender == roomNickname(roomJid);
    entry.body = message.body();
    if (const auto reply = message.reply()) {
        entry.replyId = reply->id;
        const QString stripped = message.readFallbackRemovedText(QXmppFallback::Body, {QStringLiteral("urn:xmpp:reply:0")});
        if (!stripped.trimmed().isEmpty())
            entry.body = stripped;
    }
    applyOutOfBand(entry, message);
    entry.smileys = receivedSmileys(message, entry.body);
    entry.forwarded = isForwarded(message);
    entry.xhtml = receivedXhtml(message);
    entry.xmppId = message.originId().isEmpty() ? message.id() : message.originId();
    const auto stanzaIds = message.stanzaIds();
    for (const QXmppStanzaId &stanzaId : stanzaIds)
        if (QXmppUtils::jidToBareJid(stanzaId.by).toLower() == roomJid)
            entry.archiveId = stanzaId.id;
    entry.stamp = message.stamp().isValid() ? message.stamp().toUTC() : QDateTime::currentDateTimeUtc();
    if (!message.replaceId().isEmpty() && applyCorrection(entry, message.replaceId()))
        return;
    if (m_history.contains(roomJid, entry.xmppId, entry.archiveId, entry.body)) {
        // Ours, back from the room with the id it gave it.
        if (entry.outgoing && !entry.archiveId.isEmpty()) {
            m_history.rememberArchiveId(roomJid, entry.xmppId, entry.archiveId);
            if (roomJid == m_currentChat) {
                const int row = m_messages.rowOfMessage(entry.xmppId);
                if (row >= 0)
                    m_messages.setArchiveId(m_messages.entries().at(row).id, entry.archiveId);
            }
        }
        return;
    }
    if (addEntry(entry, delivery) > 0)
        fetchSmileys(entry, message.from());
}

void Backend::saveBookmark(const QString &jid) {
    const Room room = m_rooms.value(jid);
    m_bookmarks->setBookmark(QXmppMucBookmark(jid, room.name, room.autojoin, room.nickname, room.password))
        .then(this, [this, jid](QXmpp::Result<> &&result) {
            if (auto *error = std::get_if<QXmppError>(&result))
                setError(tr("The server didn't keep %1 as a bookmark, so it won't be back after you sign out: %2")
                             .arg(jid, error->description));
        });
}

bool Backend::joinRoom(const QString &jid, const QString &nickname, const QString &password) {
    const QString bare = normalizedJid(jid);
    if (!bare.contains('@') || bare.startsWith('@') || bare.endsWith('@')) {
        setError(tr("Write the room address as room@server."));
        return false;
    }
    if (!m_client->isAuthenticated()) {
        setError(tr("You're offline, so you can't join a group chat."));
        return false;
    }
    Room room = m_rooms.value(bare);
    room.nickname = nickname.trimmed();
    room.fallbackNickname.clear();
    room.password = password;
    room.autojoin = true;
    addRoom(bare, room);
    saveBookmark(bare);
    enterRoom(bare);
    openChat(bare);
    return true;
}

void Backend::leaveRoom(const QString &jid) {
    if (!m_rooms.contains(jid))
        return;
    if (auto room = m_muc->findRoom(jid))
        room->leave();
    m_rooms.remove(jid);
    m_rejoinPending.remove(jid);
    m_rejoinAttempts.remove(jid);
    m_bookmarks->removeBookmark(jid);
    m_history.setUnread(jid, 0);
    m_history.setChatOpen(jid, false);
    m_contacts.remove(jid);
    if (jid == m_currentChat)
        closeChat();
}

// --- Rooms we own or moderate ------------------------------------------

// The settings a room is created or changed with, from the window's
// {name, description, access: open|members|password, password, listed,
// persistent}.
static void applyRoomSettings(QXmppMucRoomConfig &config, const QVariantMap &settings) {
    config.setName(settings.value("name").toString().trimmed());
    config.setDescription(settings.value("description").toString().trimmed());
    const QString access = settings.value("access").toString();
    config.setMembersOnly(access == "members");
    config.setPasswordProtected(access == "password");
    config.setPassword(access == "password" ? settings.value("password").toString() : QString());
    config.setPublic(settings.value("listed").toBool());
    config.setPersistent(settings.value("persistent").toBool());
}

static QString roleName(QXmpp::Muc::Role role) {
    switch (role) {
    case QXmpp::Muc::Role::Moderator: return QStringLiteral("moderator");
    case QXmpp::Muc::Role::Participant: return QStringLiteral("participant");
    case QXmpp::Muc::Role::Visitor: return QStringLiteral("visitor");
    default: return QStringLiteral("none");
    }
}

static QString affiliationName(QXmpp::Muc::Affiliation affiliation) {
    switch (affiliation) {
    case QXmpp::Muc::Affiliation::Owner: return QStringLiteral("owner");
    case QXmpp::Muc::Affiliation::Admin: return QStringLiteral("admin");
    case QXmpp::Muc::Affiliation::Member: return QStringLiteral("member");
    case QXmpp::Muc::Affiliation::Outcast: return QStringLiteral("outcast");
    default: return QStringLiteral("none");
    }
}

QString Backend::roomAddressFor(const QString &name) const {
    // "Suporte TI" -> "suporte-ti": letters without accents, digits, dashes.
    QString local = name.normalized(QString::NormalizationForm_D).toLower();
    local.remove(QRegularExpression("[\\x{0300}-\\x{036f}]"));
    local.replace(QRegularExpression("[^a-z0-9._-]+"), "-");
    local.remove(QRegularExpression("^-+|-+$"));
    return local;
}

bool Backend::createRoom(const QVariantMap &settings) {
    if (!m_client->isAuthenticated()) {
        setError(tr("You're offline, so the room can't be created."));
        return false;
    }
    if (m_roomService.isEmpty()) {
        setError(tr("Your server has no group chat service to create rooms on."));
        return false;
    }
    const QString local = settings.value("address").toString().trimmed().toLower();
    if (!QRegularExpression("^[a-z0-9._-]+$").match(local).hasMatch()) {
        setError(tr("The room's address can have only letters without accents, digits, dots and dashes."));
        return false;
    }
    const QString jid = local + "@" + m_roomService;
    if (m_rooms.contains(jid)) {
        openChat(jid);
        return true;
    }
    const QString nickname = !m_ownNickname.isEmpty() ? m_ownNickname : QXmppUtils::jidToUser(m_jid);
    const QString name = settings.value("name").toString().trimmed();
    const QString account = m_jid;
    // A room that exists already is joined, not taken over.
    m_muc->isMucRoom(jid).then(this, [this, account, jid, nickname, name, settings](QXmpp::Result<bool> &&exists) {
        if (account != m_jid)
            return;
        if (auto *known = std::get_if<bool>(&exists); known && *known) {
            setError(tr("There's a room at %1 already: Join a group chat enters it.").arg(jid));
            return;
        }
        // Entering a room that doesn't exist creates it, ours, locked until
        // its settings are in (XEP-0045 §10.1).
        m_muc->joinRoom(jid, nickname).then(this, [this, account, jid, nickname, name, settings](
                                                     QXmpp::Result<QXmppMucRoomV2> &&joined) {
            if (account != m_jid)
                return;
            if (auto *error = std::get_if<QXmppError>(&joined)) {
                setError(tr("The room couldn't be created: %1").arg(error->description));
                return;
            }
            auto room = std::get<QXmppMucRoomV2>(std::move(joined));
            room.requestRoomConfig().then(this, [this, account, jid, nickname, name, settings, room](
                                                    QXmpp::Result<QXmppMucRoomConfig> &&form) mutable {
                if (account != m_jid)
                    return;
                QXmppMucRoomConfig config;
                if (auto *current = std::get_if<QXmppMucRoomConfig>(&form))
                    config = *current;
                applyRoomSettings(config, settings);
                room.setRoomConfig(config).then(this, [this, account, jid, nickname, name, settings](QXmpp::Result<> &&set) {
                    if (account != m_jid)
                        return;
                    if (auto *error = std::get_if<QXmppError>(&set)) {
                        setError(tr("The room was created, but its settings weren't saved: %1").arg(error->description));
                        return;
                    }
                    trace("muc: created " + jid);
                    const QString password = settings.value("access") == "password" ? settings.value("password").toString() : QString();
                    addRoom(jid, {name.isEmpty() ? QXmppUtils::jidToUser(jid) : name, nickname, password, true});
                    saveBookmark(jid);
                    openChat(jid);
                });
            });
        });
    });
    return true;
}

QVariantList Backend::roomParticipants() const {
    QVariantList list;
    if (isWhatsApp()) {
        if (!m_rooms.contains(m_currentChat))
            return list;
        const QStringList jids = m_waGroupParticipants.value(m_currentChat);
        for (const QString &j : jids) {
            const bool isSelf = (j == m_jid);
            const QString nick = isSelf && !m_ownNickname.isEmpty() ? m_ownNickname : m_contacts.nameOf(j);
            const QString avPath = m_avatars ? m_avatars->pathFor(j) : QString();
            list << QVariantMap{{"nickname", nick},
                                {"jid", j},
                                {"avatar", avPath.isEmpty() ? QString() : fileUrl(avPath)},
                                {"role", QString()},
                                {"affiliation", QString()},
                                {"self", isSelf}};
        }
        QCollator collator;
        collator.setCaseSensitivity(Qt::CaseInsensitive);
        std::sort(list.begin(), list.end(), [&](const QVariant &a, const QVariant &b) {
            return collator.compare(a.toMap().value("nickname").toString(), b.toMap().value("nickname").toString()) < 0;
        });
        return list;
    }
    auto room = m_muc->findRoom(m_currentChat);
    if (!m_rooms.contains(m_currentChat) || !room || !room->joined().value())
        return list;
    const QString self = room->nickname().value();
    const auto participants = room->participants();
    for (const QXmppMucParticipant &participant : participants) {
        const QString bare = QXmppUtils::jidToBareJid(participant.jid().value());
        const bool isSelf = (participant.nickname().value() == self);
        const QString avKey = !bare.isEmpty() ? bare : (isSelf ? m_jid : QString());
        const QString avPath = (!avKey.isEmpty() && m_avatars) ? m_avatars->pathFor(avKey) : QString();
        list << QVariantMap{{"nickname", participant.nickname().value()},
                            {"jid", bare},
                            {"avatar", avPath.isEmpty() ? QString() : fileUrl(avPath)},
                            {"role", roleName(participant.role().value())},
                            {"affiliation", affiliationName(participant.affiliation().value())},
                            {"self", isSelf}};
    }
    QCollator collator;
    collator.setCaseSensitivity(Qt::CaseInsensitive);
    std::sort(list.begin(), list.end(), [&](const QVariant &a, const QVariant &b) {
        return collator.compare(a.toMap().value("nickname").toString(), b.toMap().value("nickname").toString()) < 0;
    });
    return list;
}

QVariantMap Backend::roomPowers() const {
    auto room = m_muc->findRoom(m_currentChat);
    if (!m_rooms.contains(m_currentChat) || !room || !room->joined().value())
        return {};
    return {{"setRoles", room->canSetRoles().value()},
            {"setAffiliations", room->canSetAffiliations().value()},
            {"configure", room->canConfigureRoom().value()},
            {"changeSubject", room->canChangeSubject().value()}};
}

// Something a moderator does to one in the room, reported if it fails.
template<typename Run>
static void onParticipant(std::optional<QXmppMucRoomV2> room, const QString &nickname, Run run) {
    if (!room)
        return;
    const auto participants = room->participants();
    for (const QXmppMucParticipant &participant : participants)
        if (participant.nickname().value() == nickname) {
            run(*room, participant);
            return;
        }
}

void Backend::reportModeration(QXmppTask<QXmpp::Result<>> &&task, const QString &what) {
    task.then(this, [this, what](QXmpp::Result<> &&result) {
        if (auto *error = std::get_if<QXmppError>(&result))
            setError(tr("%1 didn't work: %2").arg(what, error->description));
        else if (!m_currentChat.isEmpty())
            emit participantsChanged();
    });
}

void Backend::kickParticipant(const QString &nickname, const QString &reason) {
    onParticipant(m_muc->findRoom(m_currentChat), nickname, [&](QXmppMucRoomV2 &room, const QXmppMucParticipant &who) {
        reportModeration(room.setRole(who, QXmpp::Muc::Role::None, reason), tr("Removing %1").arg(nickname));
    });
}

void Backend::banParticipant(const QString &nickname, const QString &reason) {
    onParticipant(m_muc->findRoom(m_currentChat), nickname, [&](QXmppMucRoomV2 &room, const QXmppMucParticipant &who) {
        const QString jid = QXmppUtils::jidToBareJid(who.jid().value());
        // A ban is by address: without it (a room that hides them), nothing to ban.
        if (jid.isEmpty()) {
            setError(tr("%1's address isn't visible in this room, so they can't be banned.").arg(nickname));
            return;
        }
        reportModeration(room.setAffiliation(jid, QXmpp::Muc::Affiliation::Outcast, reason), tr("Banning %1").arg(nickname));
    });
}

void Backend::setModerator(const QString &nickname, bool moderator) {
    onParticipant(m_muc->findRoom(m_currentChat), nickname, [&](QXmppMucRoomV2 &room, const QXmppMucParticipant &who) {
        reportModeration(room.setRole(who, moderator ? QXmpp::Muc::Role::Moderator : QXmpp::Muc::Role::Participant),
                         moderator ? tr("Making %1 a moderator").arg(nickname) : tr("Taking moderation from %1").arg(nickname));
    });
}

void Backend::setMember(const QString &nickname, bool member) {
    onParticipant(m_muc->findRoom(m_currentChat), nickname, [&](QXmppMucRoomV2 &room, const QXmppMucParticipant &who) {
        const QString jid = QXmppUtils::jidToBareJid(who.jid().value());
        if (jid.isEmpty()) {
            setError(tr("%1's address isn't visible in this room.").arg(nickname));
            return;
        }
        reportModeration(room.setAffiliation(jid, member ? QXmpp::Muc::Affiliation::Member : QXmpp::Muc::Affiliation::None),
                         member ? tr("Making %1 a member").arg(nickname) : tr("Taking membership from %1").arg(nickname));
    });
}

void Backend::requestRoomSettings() {
    auto room = m_muc->findRoom(m_currentChat);
    if (!room)
        return;
    const QString jid = m_currentChat;
    room->requestRoomConfig().then(this, [this, jid](QXmpp::Result<QXmppMucRoomConfig> &&result) {
        if (auto *error = std::get_if<QXmppError>(&result)) {
            setError(tr("The room's settings couldn't be read: %1").arg(error->description));
            return;
        }
        const auto &config = std::get<QXmppMucRoomConfig>(result);
        const QString access = config.isPasswordProtected().value_or(false) ? "password"
                             : config.isMembersOnly().value_or(false) ? "members" : "open";
        QString subject;
        if (auto room = m_muc->findRoom(jid))
            subject = room->subject().value();
        emit roomSettingsRead(QVariantMap{{"room", jid}, {"name", config.name()}, {"description", config.description()},
                                          {"access", access}, {"password", config.password()},
                                          {"listed", config.isPublic().value_or(false)},
                                          {"persistent", config.isPersistent().value_or(false)}, {"subject", subject}});
    });
}

void Backend::configureRoom(const QVariantMap &settings) {
    auto room = m_muc->findRoom(m_currentChat);
    if (!room)
        return;
    const QString jid = m_currentChat;
    const QString subject = settings.value("subject").toString().trimmed();
    if (room->canChangeSubject().value() && subject != room->subject().value())
        reportModeration(room->setSubject(subject), tr("Changing the subject"));
    if (!room->canConfigureRoom().value())
        return;
    room->requestRoomConfig().then(this, [this, jid, settings](QXmpp::Result<QXmppMucRoomConfig> &&result) {
        auto room = m_muc->findRoom(jid);
        if (!room)
            return;
        QXmppMucRoomConfig config;
        if (auto *current = std::get_if<QXmppMucRoomConfig>(&result))
            config = *current;
        applyRoomSettings(config, settings);
        reportModeration(room->setRoomConfig(config), tr("Saving the room's settings"));
        // The name shows in the sidebar and the bookmark at once.
        const QString name = settings.value("name").toString().trimmed();
        if (!name.isEmpty() && m_rooms.contains(jid)) {
            m_rooms[jid].name = name;
            m_rooms[jid].password = settings.value("access") == "password" ? settings.value("password").toString() : QString();
            m_contacts.upsertRoom(jid, name);
            saveBookmark(jid);
        }
    });
}

void Backend::inviteToRoom(const QString &jid, const QString &reason) {
    auto room = m_muc->findRoom(m_currentChat);
    const QString bare = normalizedJid(jid);
    if (!room || bare.isEmpty())
        return;
    QXmpp::Muc::Invite invite;
    invite.setTo(bare);
    invite.setReason(reason.trimmed());
    const QString name = m_contacts.nameOf(bare);
    room->inviteUser(invite).then(this, [this, name](QXmpp::SendResult &&result) {
        if (auto *error = std::get_if<QXmppError>(&result))
            setError(tr("%1 wasn't invited: %2").arg(name, error->description));
    });
}

void Backend::destroyRoom(const QString &reason) {
    auto room = m_muc->findRoom(m_currentChat);
    if (!room || !room->canConfigureRoom().value())
        return;
    const QString jid = m_currentChat;
    room->destroyRoom(reason.trimmed()).then(this, [this, jid](QXmpp::Result<> &&result) {
        if (auto *error = std::get_if<QXmppError>(&result)) {
            setError(tr("The room couldn't be closed: %1").arg(error->description));
            return;
        }
        leaveRoom(jid);
    });
}

void Backend::addInvitation(const QString &room, const QString &from, const QString &reason, const QString &password,
                            bool mediated) {
    const QString jid = room.toLower();
    if (m_rooms.contains(jid))
        return;
    for (const QVariant &invitation : std::as_const(m_invitations))
        if (invitation.toMap().value("room") == jid)
            return;
    const QString inviter = QXmppUtils::jidToBareJid(from).toLower();
    m_invitations << QVariantMap{{"room", jid}, {"from", inviter}, {"reason", reason},
                                 {"password", password}, {"mediated", mediated}};
    emit invitationsChanged();
    if (m_notifier && m_status != "dnd")
        notify("invite:" + jid, tr("Group chat invitation"),
                           tr("%1 invites you to %2").arg(m_contacts.nameOf(inviter), jid));
}

void Backend::acceptInvitation(int index) {
    if (index < 0 || index >= m_invitations.size())
        return;
    const QVariantMap invitation = m_invitations.takeAt(index).toMap();
    emit invitationsChanged();
    joinRoom(invitation.value("room").toString(), {}, invitation.value("password").toString());
}

void Backend::declineInvitation(int index) {
    if (index < 0 || index >= m_invitations.size())
        return;
    const QVariantMap invitation = m_invitations.takeAt(index).toMap();
    emit invitationsChanged();
    // Only an invitation sent through the room can be declined back.
    if (invitation.value("mediated").toBool() && m_client->isAuthenticated()) {
        QXmpp::Muc::Decline decline;
        decline.setTo(invitation.value("from").toString());
        m_muc->declineInvitation(invitation.value("room").toString(), decline);
    }
}

bool Backend::applyCorrection(const HistoryEntry &correction, const QString &replaceId) {
    if (correction.kind != "text")
        return false;
    const HistoryEntry original = m_history.findCorrectable(correction.peer, replaceId);
    // Only whoever wrote a line may change it.
    if (original.id == 0 || original.outgoing != correction.outgoing || original.sender != correction.sender)
        return false;
    m_history.applyCorrection(original.id, correction.body, correction.xmppId, correction.xhtml);
    if (original.peer == m_currentChat) {
        m_messages.applyCorrection(original.id, correction.body, correction.xhtml);
        ensureLinkPreview(m_messages.entry(original.id));
    }
    return true;
}

QString Backend::startEditingLast() {
    return beginEditing(m_history.lastOwnText(m_currentChat));
}

bool Backend::canEdit(qint64 messageId) const {
    const HistoryEntry entry = m_messages.entry(messageId);
    // Gajim's limit (MAX_MESSAGE_CORRECTION_DELAY): an hour.
    return entry.id != 0 && entry.outgoing && entry.kind == "text" && !entry.xmppId.isEmpty()
        && entry.stamp.secsTo(QDateTime::currentDateTimeUtc()) <= 3600;
}

QString Backend::startEditing(qint64 messageId) {
    return canEdit(messageId) ? beginEditing(m_messages.entry(messageId)) : QString();
}

QString Backend::beginEditing(const HistoryEntry &entry) {
    if (entry.id == 0)
        return {};
    // One thing at a time in the message field.
    cancelReply();
    m_editing = entry;
    emit editingChanged();
    return entry.body;
}

void Backend::cancelEditing() {
    if (m_editing.id == 0)
        return;
    m_editing = {};
    emit editingChanged();
}

bool Backend::sendCorrection(const QString &body, const QString &xhtml) {
    const HistoryEntry original = m_editing;
    cancelEditing();
    if (original.peer != m_currentChat)
        return false;
    if (body == original.body && xhtml == original.xhtml)
        return true;

    if (isWhatsApp()) {
        if (!m_wa || m_waState != QLatin1String("connected")) {
            setError(tr("You're offline, so the correction wasn't sent."));
            return false;
        }
        m_wa->editText(m_currentChat, original.xmppId, body);
        m_history.applyCorrection(original.id, body, original.xmppId, xhtml);
        m_messages.applyCorrection(original.id, body, xhtml);
        ensureLinkPreview(m_messages.entry(original.id));
        return true;
    }

    QXmppMessage message({}, m_currentChat, body);
    if (!xhtml.isEmpty())
        message.setXhtml(xhtml);
    const QString id = QXmppUtils::generateStanzaUuid();
    message.setId(id);
    // Always the first line's id, as XEP-0308 asks.
    message.setReplaceId(original.xmppId);
    const QString name = currentChatName();
    auto report = [this, name](const QString &error) {
        setError(tr("The correction to %1 wasn't sent: %2").arg(name, error));
    };
    if (m_rooms.contains(m_currentChat)) {
        auto room = m_muc->findRoom(m_currentChat);
        if (!room || !room->joined().value()) {
            setError(tr("You aren't in %1 right now, so the message wasn't sent.").arg(name));
            return false;
        }
        message.setOriginId(id);
        room->sendMessage(message).then(this, [report](QXmpp::Result<> &&result) {
            if (auto *error = std::get_if<QXmppError>(&result))
                report(error->description);
        });
    } else {
        message.setType(QXmppMessage::Chat);
        m_client->send(std::move(message)).then(this, [report](QXmpp::SendResult &&result) {
            if (auto *error = std::get_if<QXmppError>(&result))
                report(error->description);
        });
    }
    m_history.applyCorrection(original.id, body, id, xhtml);
    m_messages.applyCorrection(original.id, body, xhtml);
    ensureLinkPreview(m_messages.entry(original.id));
    return true;
}

QString Backend::formatMessage(const QString &body, const QString &linkColor, const QString &quoteColor,
                               const QVariantMap &smileys, bool forwarded, const QString &xhtml,
                               const QColor &bubble, const QColor &foreground) const {
    // Custom smileys at their size, but no bigger than a sticker.
    static const int Largest = 48;
    QHash<QString, QString> images;
    for (auto it = smileys.cbegin(); it != smileys.cend(); ++it) {
        const QString cid = it.value().toString();
        const QString path = m_smileys->pathOf(cid);
        QSize size = m_smileys->sizeOf(cid);
        if (path.isEmpty() || size.isEmpty())
            continue;
        if (size.width() > Largest || size.height() > Largest)
            size.scale(Largest, Largest, Qt::KeepAspectRatio);
        images.insert(it.key(), QStringLiteral("<img src=\"%1\" width=\"%2\" height=\"%3\" alt=\"%4\" align=\"middle\">")
                                    .arg(QUrl::fromLocalFile(path).toString().toHtmlEscaped())
                                    .arg(size.width())
                                    .arg(size.height())
                                    .arg(it.key().toHtmlEscaped()));
    }
    // Formatted as it came (Pidgin's colors and the like), when it reads.
    if (!xhtml.isEmpty()) {
        QHash<QString, QString> pictures;
        for (auto it = smileys.cbegin(); it != smileys.cend(); ++it)
            pictures.insert(it.value().toString(), images.value(it.key()));
        const QString html = RichText::toHtml(xhtml, linkColor, pictures, textSmileys(), bubble, foreground);
        if (!html.isEmpty())
            return html;
    }
    const QString html = TextFormat::toHtml(body, linkColor, quoteColor, images, textSmileys(), forwarded);
    const int onlyCount = images.isEmpty() ? TextFormat::emojiOnlyCount(body) : 0;
    if (onlyCount >= 1 && onlyCount <= 3)
        return html;
    return TextFormat::scaleInlineEmojis(html, 17);
}

int Backend::emojiOnlyCount(const QString &text) const {
    return TextFormat::emojiOnlyCount(text);
}

void Backend::attachSmileys(QXmppMessage &message, HistoryEntry &entry, const QString &xhtml) const {
    // The text still carries the shortcuts for clients without pictures;
    // the XHTML-IM swaps them for ours, as Pidgin sends its own.
    entry.smileys = m_smileys->findOwn(entry.body);
    if (!xhtml.isEmpty()) {
        // Formatted already, smileys and all; a reply's quote goes before it.
        entry.xhtml = xhtml;
        const QString quote = message.body().left(message.body().size() - entry.body.size());
        QString quoted = quote.toHtmlEscaped();
        quoted.replace('\n', "<br/>");
        message.setXhtml(quote.isEmpty() ? xhtml : "<p>" + quoted + xhtml.mid(3));
    } else if (!entry.smileys.isEmpty()) {
        message.setXhtml(SmileyStore::xhtmlFor(message.body(), m_smileys->findOwn(message.body())));
    }
}

QHash<QString, QString> Backend::receivedSmileys(const QXmppMessage &message, const QString &body) {
    // Pictures may come along in the message itself.
    for (const QXmppBitsOfBinaryData &data : message.bitsOfBinaryData())
        m_smileys->store(data.cid().toContentId(), data.data());
    QHash<QString, QString> smileys = SmileyStore::imagesIn(message.xhtml());
    for (auto it = smileys.begin(); it != smileys.end();)
        it = body.contains(it.key()) ? std::next(it) : smileys.erase(it);
    return smileys;
}

void Backend::fetchSmileys(const HistoryEntry &entry, const QString &from) {
    // Asked of whoever sent it, as Pidgin does (XEP-0231); the line shows
    // the picture as soon as it's here.
    for (const QString &cid : entry.smileys) {
        if (!m_smileys->pathOf(cid).isEmpty() || m_fetchingSmileys.contains(cid) || !m_client->isAuthenticated())
            continue;
        m_fetchingSmileys.insert(cid);
        QXmppBitsOfBinaryIq request;
        request.setType(QXmppIq::Get);
        request.setTo(from);
        request.setCid(QXmppBitsOfBinaryContentId::fromContentId(cid));
        m_client->sendIq(std::move(request)).then(this, [this, cid](QXmppClient::IqResult &&result) {
            m_fetchingSmileys.remove(cid);
            if (auto *element = std::get_if<QDomElement>(&result)) {
                QXmppBitsOfBinaryIq reply;
                reply.parse(*element);
                m_smileys->store(cid, reply.data());
            }
        });
    }
}

void Backend::openLink(const QString &url) {
    // Ours to open, not another program's (or Gajim's, if it's installed).
    if (QUrl(url).scheme().compare(QStringLiteral("xmpp"), Qt::CaseInsensitive) == 0) {
        openUri(url);
        return;
    }
    if (TextFormat::isOpenableLink(url))
        QDesktopServices::openUrl(QUrl(url));
}

bool Backend::openUri(const QString &text) {
    auto parsed = QXmppUri::fromString(text.trimmed());
    const QXmppUri *uri = std::get_if<QXmppUri>(&parsed);
    const QString jid = uri ? normalizedJid(uri->jid()) : QString();
    if (jid.isEmpty()) {
        setError(tr("%1 isn't a valid xmpp: address.").arg(text.trimmed()));
        return false;
    }
    if (m_jid.isEmpty())
        return false;
    // The action after "?" and its key=value pairs, read from the text: on
    // macOS, std::any_cast on QXmppUri::query() fails across the QXmpp
    // library (libc++ tells types apart by the address of a symbol each
    // library has its own copy of), and every link opened as a plain chat.
    const QString trimmed = text.trimmed();
    const qsizetype mark = trimmed.indexOf('?');
    QString action;
    QHash<QString, QString> params;
    if (mark >= 0) {
        const QStringList parts = trimmed.mid(mark + 1).split(';');
        action = parts.first().toLower();
        for (qsizetype i = 1; i < parts.size(); ++i) {
            const qsizetype equals = parts.at(i).indexOf('=');
            if (equals > 0)
                params.insert(parts.at(i).left(equals).toLower(),
                              QUrl::fromPercentEncoding(parts.at(i).mid(equals + 1).toUtf8()));
        }
    }
    if (action == "join") {
        if (m_rooms.contains(jid))
            openChat(jid);
        else
            emit joinRoomRequested(jid, params.value("password"));
        return true;
    }
    if (action == "roster" || action == "subscribe") {
        if (m_knownContacts.contains(jid))
            openChat(jid);
        else
            emit addContactRequested(jid, action == "roster" ? params.value("name") : QString());
        return true;
    }
    if (action == "message") {
        openChat(jid);
        if (!params.value("body").isEmpty())
            emit composeRequested(params.value("body"));
        return true;
    }
    // Just an address: a room or a person we know, or else the server says
    // whether it's a room.
    if (m_rooms.contains(jid) || m_knownContacts.contains(jid) || !jid.contains('@') || !m_client->isAuthenticated()) {
        openChat(jid);
        return true;
    }
    const QString account = m_jid;
    m_muc->isMucRoom(jid).then(this, [this, account, jid](QXmpp::Result<bool> &&result) {
        if (account != m_jid)
            return;
        if (const bool *room = std::get_if<bool>(&result); room && *room)
            emit joinRoomRequested(jid, {});
        else
            openChat(jid);
    });
    return true;
}

QStringList Backend::rankNicknames(const QString &typed, const QStringList &people, const QStringList &recent) {
    struct Hit {
        QString nickname;
        bool prefix;
        qsizetype recent;
    };
    QList<Hit> hits;
    for (const QString &nickname : people) {
        if (!typed.isEmpty() && ContactModel::fuzzyScore(typed, nickname) < 0)
            continue;
        // Starting with what's typed, accents aside, before matching inside.
        const bool prefix = typed.isEmpty() || ContactModel::fuzzyScore(typed, nickname.left(typed.size())) >= 0;
        const qsizetype at = recent.indexOf(nickname);
        hits.append({nickname, prefix, at < 0 ? std::numeric_limits<qsizetype>::max() : at});
    }
    // People come alphabetical: a stable sort keeps that among equals.
    std::stable_sort(hits.begin(), hits.end(), [](const Hit &a, const Hit &b) {
        if (a.prefix != b.prefix)
            return a.prefix;
        return a.recent < b.recent;
    });
    QStringList ranked;
    for (const Hit &hit : std::as_const(hits))
        ranked << hit.nickname;
    return ranked;
}

QVariantList Backend::completions(const QString &word, bool lineStart) const {
    static const int Limit = 8;
    QVariantList list;
    if (word.startsWith(QStringLiteral("xmpp:"), Qt::CaseInsensitive)) {
        const QVariantList found = m_contacts.destinations(word.mid(5));
        for (const QVariant &item : found) {
            const QVariantMap map = item.toMap();
            const QString jid = map.value("jid").toString();
            const bool room = map.value("isRoom").toBool();
            list << QVariantMap{{"label", map.value("name")}, {"detail", jid},
                                {"insert", "xmpp:" + jid + (room ? "?join " : " ")}};
            if (list.size() == Limit)
                break;
        }
        return list;
    }
    if (!m_rooms.contains(m_currentChat))
        return list;
    const QString needle = word.startsWith('@') ? word.mid(1) : word;
    if (needle.isEmpty() && !word.startsWith('@'))
        return list;
    // Those who wrote last come first: who one answers, usually.
    QStringList recent;
    const QList<HistoryEntry> &entries = m_messages.entries();
    for (qsizetype i = entries.size() - 1; i >= 0 && recent.size() < 50; --i)
        if (!entries[i].sender.isEmpty() && !recent.contains(entries[i].sender))
            recent << entries[i].sender;
    QStringList people = currentRoomParticipants();
    people.removeAll(roomNickname(m_currentChat));
    const QStringList ranked = rankNicknames(needle, people, recent);
    for (qsizetype i = 0; i < std::min<qsizetype>(ranked.size(), Limit); ++i)
        list << QVariantMap{{"label", ranked[i]}, {"detail", QString()},
                            {"insert", ranked[i] + (lineStart ? QStringLiteral(": ") : QStringLiteral(" "))}};
    return list;
}

void Backend::showPreview(qint64 id, const QString &path) {
    // One that would take gigabytes to draw stays a file card, to open
    // outside if wanted.
    if (Files::drawableImage(path))
        m_messages.setPreview(id, path);
    else
        trace("preview: too large to draw " + path);
}

QString Backend::previewPath(const QString &url) const {
    const QString hash = QString::fromLatin1(QCryptographicHash::hash(url.toUtf8(), QCryptographicHash::Sha1).toHex());
    const QString suffix = QFileInfo(QUrl(url).fileName()).suffix().toLower();
    return QDir(m_dataDirectory).filePath("accounts/" + m_jid + "/previews/" + hash + "." + suffix);
}

// A page is read only this far for its card; the tags are in its head.
static const qint64 LinkPageLimit = 1024 * 1024;
// And its picture only up to this size, shown at most this wide.
static const qint64 LinkImageLimit = 5 * 1024 * 1024;
static const int LinkImageWidth = 640;

QString Backend::linkPreviewBase(const QString &link) const {
    const QString hash = QString::fromLatin1(QCryptographicHash::hash(link.toUtf8(), QCryptographicHash::Sha1).toHex());
    return QDir(m_dataDirectory).filePath("accounts/" + m_jid + "/previews/link_" + hash);
}

void Backend::ensureLinkPreview(const HistoryEntry &entry) {
    if (entry.id == 0 || entry.kind != QLatin1String("text") || entry.url.startsWith(QLatin1String("wa-card:")))
        return;
    const QString link = linkPreviews() ? LinkPreview::firstWebLink(entry.body) : QString();
    if (link.isEmpty()) {
        m_messages.setLinkPreview(entry.id, {});
        return;
    }
    QFile cached(linkPreviewBase(link) + QStringLiteral(".json"));
    if (cached.open(QIODevice::ReadOnly)) {
        m_messages.setLinkPreview(entry.id, LinkPreview::toMap(LinkPreview::fromJson(cached.readAll())));
        return;
    }
    m_messages.setLinkPreview(entry.id, {});
    // WhatsApp's cards come with the message, made by whoever sent it.
    if (isWhatsApp() || m_linkPreviewFailed.contains(link))
        return;
    // Fetching a page tells its server our address, so, as for pictures,
    // only for links from people in the roster and rooms we're in.
    const bool known = m_rooms.contains(entry.peer) || m_knownContacts.contains(entry.peer) || entry.outgoing;
    if (!known || !LinkPreview::isFetchable(QUrl(link)))
        return;
    QList<qint64> &waiting = m_linkPreviewWaiting[link];
    const bool fetching = !waiting.isEmpty();
    if (!waiting.contains(entry.id))
        waiting.append(entry.id);
    if (!fetching)
        fetchLinkPreview(link);
}

void Backend::fetchLinkPreview(const QString &link) {
    QNetworkRequest request{QUrl(link)};
    request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("Mozilla/5.0 (compatible; Omajim)"));
    request.setRawHeader("Accept", "text/html,application/xhtml+xml;q=0.9,*/*;q=0.1");
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::UserVerifiedRedirectPolicy);
    request.setMaximumRedirectsAllowed(5);
    request.setTransferTimeout(15000);
    QNetworkReply *reply = m_network->get(request);
    auto body = std::make_shared<QByteArray>();
    auto enough = std::make_shared<bool>(false);
    auto notPage = std::make_shared<bool>(false);
    // A redirect may not lead to this computer or the network here either.
    connect(reply, &QNetworkReply::redirected, reply, [reply](const QUrl &to) {
        if (LinkPreview::isFetchable(to))
            emit reply->redirectAllowed();
        else
            reply->abort();
    });
    connect(reply, &QNetworkReply::metaDataChanged, reply, [reply, notPage] {
        const QString type = reply->header(QNetworkRequest::ContentTypeHeader).toString().toLower();
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (status >= 300 && status < 400)
            return;
        if (!type.isEmpty() && !type.contains(QLatin1String("html"))) {
            *notPage = true;
            reply->abort();
        }
    });
    connect(reply, &QNetworkReply::readyRead, reply, [reply, body, enough] {
        body->append(reply->read(LinkPageLimit - body->size()));
        if (body->size() >= LinkPageLimit && !*enough) {
            *enough = true;
            reply->abort();
        }
    });
    connect(reply, &QNetworkReply::finished, this, [this, reply, link, body, enough, notPage] {
        reply->deleteLater();
        if (!*enough)
            body->append(reply->read(LinkPageLimit - body->size()));
        if (*notPage) {
            // A file, not a page: nothing to show, now or later.
            saveLinkPreview(link, {}, {});
            return;
        }
        if (!*enough && reply->error() != QNetworkReply::NoError) {
            trace("link preview: " + link + ": " + reply->errorString());
            m_linkPreviewFailed.insert(link);
            m_linkPreviewWaiting.remove(link);
            return;
        }
        LinkPreview::Info info = LinkPreview::parse(*body, reply->url(),
                                                    reply->header(QNetworkRequest::ContentTypeHeader).toByteArray());
        info.url = link;
        if (!info.isEmpty() && !info.image.isEmpty() && LinkPreview::isFetchable(QUrl(info.image)))
            fetchLinkPreviewImage(link, info);
        else
            saveLinkPreview(link, info, {});
    });
}

void Backend::fetchLinkPreviewImage(const QString &link, const LinkPreview::Info &info) {
    QNetworkRequest request{QUrl(info.image)};
    request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("Mozilla/5.0 (compatible; Omajim)"));
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::UserVerifiedRedirectPolicy);
    request.setMaximumRedirectsAllowed(5);
    request.setTransferTimeout(20000);
    QNetworkReply *reply = m_network->get(request);
    connect(reply, &QNetworkReply::redirected, reply, [reply](const QUrl &to) {
        if (LinkPreview::isFetchable(to))
            emit reply->redirectAllowed();
        else
            reply->abort();
    });
    connect(reply, &QNetworkReply::downloadProgress, reply, [reply](qint64 received, qint64 total) {
        if (received > LinkImageLimit || total > LinkImageLimit)
            reply->abort();
    });
    connect(reply, &QNetworkReply::finished, this, [this, reply, link, info] {
        reply->deleteLater();
        QImage image;
        if (reply->error() == QNetworkReply::NoError) {
            QByteArray data = reply->readAll();
            QBuffer buffer(&data);
            QImageReader reader(&buffer);
            const QSize size = reader.size();
            // One with absurd dimensions is left out, as for pictures.
            if (size.isValid() && qint64(size.width()) * size.height() <= 50'000'000LL) {
                if (size.width() > LinkImageWidth)
                    reader.setScaledSize(QSize(LinkImageWidth, std::max(1, size.height() * LinkImageWidth / size.width())));
                image = reader.read();
            }
        }
        // The card is worth having without its picture.
        saveLinkPreview(link, info, image);
    });
}

void Backend::saveLinkPreview(const QString &link, LinkPreview::Info info, const QImage &image) {
    const QString base = linkPreviewBase(link);
    QDir().mkpath(QFileInfo(base).absolutePath());
    info.image.clear();
    if (!image.isNull()) {
        const QImage scaled = image.width() > LinkImageWidth
            ? image.scaledToWidth(LinkImageWidth, Qt::SmoothTransformation) : image;
        // Over white, where the picture is see-through: JPEG keeps no alpha.
        QImage flat(scaled.size(), QImage::Format_RGB32);
        flat.fill(Qt::white);
        QPainter painter(&flat);
        painter.drawImage(0, 0, scaled);
        painter.end();
        if (flat.save(base + QStringLiteral(".jpg"), "JPEG", 85))
            info.image = base + QStringLiteral(".jpg");
    }
    QSaveFile file(base + QStringLiteral(".json"));
    if (file.open(QIODevice::WriteOnly)) {
        file.write(LinkPreview::toJson(info));
        file.commit();
    }
    const QVariantMap preview = LinkPreview::toMap(info);
    for (const qint64 id : m_linkPreviewWaiting.take(link))
        m_messages.setLinkPreview(id, preview);
}

static QImage blurThumbnail(const QImage &src) {
    if (src.isNull())
        return {};
    QImage img = src.scaledToWidth(160, Qt::SmoothTransformation).convertToFormat(QImage::Format_RGB32);
    const int w = img.width(), h = img.height();
    const int radius = 6;
    QImage tmp(w, h, QImage::Format_RGB32);
    for (int pass = 0; pass < 2; ++pass) {
        for (int y = 0; y < h; ++y) {
            const QRgb *in = reinterpret_cast<const QRgb *>(img.constScanLine(y));
            QRgb *out = reinterpret_cast<QRgb *>(tmp.scanLine(y));
            for (int x = 0; x < w; ++x) {
                int r = 0, g = 0, b = 0, n = 0;
                for (int k = -radius; k <= radius; ++k) {
                    const int xx = std::clamp(x + k, 0, w - 1);
                    r += qRed(in[xx]);
                    g += qGreen(in[xx]);
                    b += qBlue(in[xx]);
                    ++n;
                }
                out[x] = qRgb(r / n, g / n, b / n);
            }
        }
        for (int y = 0; y < h; ++y) {
            QRgb *out = reinterpret_cast<QRgb *>(img.scanLine(y));
            for (int x = 0; x < w; ++x) {
                int r = 0, g = 0, b = 0, n = 0;
                for (int k = -radius; k <= radius; ++k) {
                    const int yy = std::clamp(y + k, 0, h - 1);
                    const QRgb p = reinterpret_cast<const QRgb *>(tmp.constScanLine(yy))[x];
                    r += qRed(p);
                    g += qGreen(p);
                    b += qBlue(p);
                    ++n;
                }
                out[x] = qRgb(r / n, g / n, b / n);
            }
        }
    }
    return img;
}

void Backend::ensurePreview(const HistoryEntry &entry) {
    ensureLinkPreview(entry);
    if (entry.url.startsWith(QLatin1String("wa-card:"))) {
        const QJsonObject obj = QJsonDocument::fromJson(entry.url.mid(8).toUtf8()).object();
        const QString type = obj.value(QStringLiteral("type")).toString();
        if (type == QLatin1String("poll") && obj.value(QStringLiteral("secret")).toString().isEmpty()) {
            requestWhatsAppCardRecovery(entry);
            return;
        }
        if (type == QLatin1String("event")) {
            if (obj.value(QStringLiteral("secret")).toString().isEmpty())
                requestWhatsAppCardRecovery(entry);
            const QString coverMedia = obj.value(QStringLiteral("cover_media")).toString();
            if (!coverMedia.isEmpty()) {
                const QString hash = QString::fromLatin1(
                    QCryptographicHash::hash(coverMedia.toUtf8(), QCryptographicHash::Sha1).toHex());
                const QString path = QDir(m_dataDirectory).filePath(
                    "accounts/" + m_jid + "/previews/evcover_" + hash + ".jpg");
                if (QFileInfo::exists(path)) {
                    showPreview(entry.id, path);
                    return;
                }
                const QString fetchKey = QStringLiteral("evcover:") + entry.xmppId;
                if (m_wa && m_waState == QLatin1String("connected")
                    && !entry.xmppId.isEmpty()
                    && !m_waPreviewFetching.contains(fetchKey)) {
                    const QString rawTmp = QDir(m_dataDirectory).filePath(
                        "accounts/" + m_jid + "/previews/evcover_raw_" + hash + ".bin");
                    m_waPreviewFetching.insert(fetchKey, entry.id);
                    m_wa->fetchPreview(fetchKey, entry.peer, coverMedia, rawTmp);
                }
            }
            const QString thumbB64 = obj.value(QStringLiteral("thumbnail")).toString();
            if (!thumbB64.isEmpty()) {
                const QString hash = QString::fromLatin1(
                    QCryptographicHash::hash(thumbB64.toLatin1(), QCryptographicHash::Sha1).toHex());
                const QString path = QDir(m_dataDirectory).filePath(
                    "accounts/" + m_jid + "/previews/card_" + hash + ".jpg");
                if (QFileInfo::exists(path)) {
                    showPreview(entry.id, path);
                    return;
                }
                if (QDir().mkpath(QFileInfo(path).absolutePath())) {
                    QImage img;
                    if (img.loadFromData(QByteArray::fromBase64(thumbB64.toLatin1()))
                        && img.save(path, "JPEG", 88)) {
                        showPreview(entry.id, path);
                    }
                }
            }
            return;
        }
        if (type == QLatin1String("location") || type == QLatin1String("live_location")) {
            const QString thumbB64 = obj.value(QStringLiteral("thumbnail")).toString();
            if (!thumbB64.isEmpty()) {
                const QString hash = QString::fromLatin1(
                    QCryptographicHash::hash(thumbB64.toLatin1(), QCryptographicHash::Sha1).toHex());
                const QString path = QDir(m_dataDirectory).filePath(
                    "accounts/" + m_jid + "/previews/card_" + hash + ".jpg");
                if (QFileInfo::exists(path)) {
                    showPreview(entry.id, path);
                    return;
                }
                if (QDir().mkpath(QFileInfo(path).absolutePath())) {
                    QImage img;
                    if (img.loadFromData(QByteArray::fromBase64(thumbB64.toLatin1()))
                        && img.save(path, "JPEG", 88)) {
                        showPreview(entry.id, path);
                    }
                }
            }
        }
        return;
    }
    if (entry.kind == QLatin1String("text") && entry.url.isEmpty() && isWhatsApp()) {
        const QString trimmed = entry.body.trimmed();
        if (trimmed.startsWith(QStringLiteral("📊 "))
            || trimmed.startsWith(QStringLiteral("📍 "))
            || trimmed.startsWith(QStringLiteral("📅 ")))
            requestWhatsAppCardRecovery(entry);
        return;
    }
    if (entry.kind != "file")
        return;
    if (entry.url.startsWith(QLatin1String("wa-media:"))) {
        const QString mediaJson = entry.url.mid(9);
        const QJsonObject obj = QJsonDocument::fromJson(mediaJson.toUtf8()).object();
        const QString kind = obj.value(QStringLiteral("kind")).toString();
        if (kind == QLatin1String("audio")) {
            if (entry.state == "done" && !entry.filePath.isEmpty() && QFileInfo::exists(entry.filePath)) {
                if (obj.value(QStringLiteral("waveform")).toArray().isEmpty()
                    && m_wa && !entry.xmppId.isEmpty() && !m_waVoiceAnalyzing.contains(entry.xmppId)) {
                    m_waVoiceAnalyzing.insert(entry.xmppId);
                    m_wa->analyzeVoice(entry.xmppId, entry.peer, entry.filePath);
                }
            } else if (entry.state == "remote"
                       && m_wa && m_waState == QLatin1String("connected")
                       && entry.fileSize <= 5 * 1024 * 1024
                       && !m_waDownloads.contains(entry.xmppId)) {
                downloadWhatsAppVoice(entry.id);
            }
            return;
        }
        if (kind == QLatin1String("sticker")) {
            if (entry.state == "done" && !entry.filePath.isEmpty() && QFileInfo::exists(entry.filePath)) {
                showPreview(entry.id, entry.filePath);
            } else if (entry.state == "remote"
                       && m_wa && m_waState == QLatin1String("connected")
                       && entry.fileSize <= 5 * 1024 * 1024
                       && !m_waDownloads.contains(entry.xmppId)) {
                downloadWhatsAppSticker(entry.id, true);
            }
            if (obj.contains(QStringLiteral("audio"))
                && m_wa && m_waState == QLatin1String("connected")
                && !entry.xmppId.isEmpty()) {
                downloadWhatsAppStickerAudio(entry.id, true);
            }
            return;
        }
        const bool isVideo = kind == QLatin1String("video");
        const bool isImg = kind == QLatin1String("image")
                           || (!isVideo && TextFormat::isImageName(entry.filePath));
        if (isImg && !entry.filePath.isEmpty() && entry.state == "done" && QFileInfo::exists(entry.filePath)) {
            showPreview(entry.id, entry.filePath);
            return;
        }
        // Auto-download WhatsApp images / videos when enabled in Preferences.
        if (entry.state == "remote"
            && m_wa && m_waState == QLatin1String("connected")
            && !entry.xmppId.isEmpty()
            && !m_waDownloads.contains(entry.xmppId)
            && ((kind == QLatin1String("image") && autoDownloadImages())
                || (isVideo && autoDownloadVideos()))) {
            downloadWhatsAppFile(entry.id, true);
        }
        const QString hash = QString::fromLatin1(
            QCryptographicHash::hash(entry.url.toUtf8(), QCryptographicHash::Sha1).toHex());
        if (isVideo && entry.state == "done") {
            const QString crispPath = QDir(m_dataDirectory).filePath("accounts/" + m_jid + "/previews/" + hash + "_thumb.jpg");
            if (QFileInfo::exists(crispPath)) {
                showPreview(entry.id, crispPath);
                return;
            }
            const QString thumbB64 = obj.value(QStringLiteral("thumbnail")).toString();
            if (!thumbB64.isEmpty() && QDir().mkpath(QFileInfo(crispPath).absolutePath())) {
                QImage thumb;
                if (thumb.loadFromData(QByteArray::fromBase64(thumbB64.toLatin1()))
                    && thumb.save(crispPath, "JPEG", 88)) {
                    showPreview(entry.id, crispPath);
                    return;
                }
            }
        }
        const QString path = QDir(m_dataDirectory).filePath("accounts/" + m_jid + "/previews/" + hash + ".jpg");
        if (QFileInfo::exists(path)) {
            showPreview(entry.id, path);
            return;
        }
        const QString thumbB64 = obj.value(QStringLiteral("thumbnail")).toString();
        if (!thumbB64.isEmpty()) {
            if (!QDir().mkpath(QFileInfo(path).absolutePath()))
                return;
            const QByteArray raw = QByteArray::fromBase64(thumbB64.toLatin1());
            QImage thumb;
            if (!thumb.loadFromData(raw))
                return;
            const QImage blurred = blurThumbnail(thumb);
            if (!blurred.isNull() && blurred.save(path, "JPEG", 82))
                showPreview(entry.id, path);
            return;
        }
        // No inline jpeg_thumbnail (common for HistorySync, albums, and business bots):
        // fetch the encrypted image into a temporary file, blur it into previews/, and discard the raw file.
        if (kind == QLatin1String("image")
            && m_wa && m_waState == QLatin1String("connected")
            && !entry.xmppId.isEmpty()
            && entry.fileSize <= 5 * 1024 * 1024
            && !m_waPreviewFetching.contains(entry.xmppId)) {
            const QString tmp = QDir(m_dataDirectory).filePath("accounts/" + m_jid + "/previews/_raw_" + hash);
            m_waPreviewFetching.insert(entry.xmppId, entry.id);
            m_wa->fetchPreview(entry.xmppId, entry.peer, mediaJson, tmp);
        }
        return;
    }
    if (!TextFormat::isImageName(entry.body))
        return;
    if (!entry.filePath.isEmpty() && entry.state == "done" && QFileInfo::exists(entry.filePath)) {
        showPreview(entry.id, entry.filePath);
        return;
    }
    if (entry.url.isEmpty())
        return;
    const QString path = previewPath(entry.url);
    if (QFileInfo::exists(path)) {
        showPreview(entry.id, path);
        return;
    }
    // Fetching a link tells its server our address, so only for people in
    // the roster and rooms we're in, never for strangers.
    const bool known = m_rooms.contains(entry.peer) || m_knownContacts.contains(entry.peer) || entry.outgoing;
    if (!known || m_previewDownloads.contains(entry.url) || !QDir().mkpath(QFileInfo(path).absolutePath()))
        return;

    auto *file = new QSaveFile(path);
    if (!file->open(QIODevice::WriteOnly)) {
        delete file;
        return;
    }
    QNetworkReply *reply = m_network->get(QNetworkRequest(QUrl(entry.url)));
    file->setParent(reply);
    m_previewDownloads.insert(entry.url, reply);
    const qint64 id = entry.id;
    connect(reply, &QNetworkReply::downloadProgress, reply, [reply](qint64 received, qint64 total) {
        if (received > PreviewLimit || total > PreviewLimit)
            reply->abort();
    });
    connect(reply, &QNetworkReply::readyRead, file, [reply, file] { file->write(reply->readAll()); });
    connect(reply, &QNetworkReply::finished, this, [this, reply, file, id, url = entry.url, path] {
        m_previewDownloads.remove(url);
        file->write(reply->readAll());
        // A preview that doesn't come is no error worth showing: the file
        // can still be downloaded by hand.
        if (reply->error() == QNetworkReply::NoError && file->commit())
            showPreview(id, path);
        else
            file->cancelWriting();
        reply->deleteLater();
    });
}

// The file with the most of an account's messages, when both Gajim and
// the Python Omajim have one, into its history here.
void Backend::importGajimHistory(const QString &jid, History &history) {
    QString best;
    int most = 0;
    for (const QString &path : std::as_const(m_gajimHistories)) {
        const int found = GajimImport::count(path, jid).found;
        if (found > most) {
            best = path;
            most = found;
        }
    }
    if (best.isEmpty())
        return;
    const auto result = GajimImport::import(best, jid, history);
    trace(QStringLiteral("gajim import: %1 of %2 messages of %3").arg(result.imported).arg(result.found).arg(jid));
    if (!result.error.isEmpty())
        setError(tr("Gajim's history of %1 couldn't be brought over: %2").arg(jid, result.error));
}

void Backend::setGajimSources(const QStringList &settings, const QStringList &histories) {
    m_gajimSettings = settings;
    m_gajimHistories = histories;
}

// The first run on a computer with Gajim (or the Python Omajim): its
// accounts, the preferences Omajim has too, and each account's history.
// The passwords come from Gajim's keyring entries when each account signs
// in. Only once, and never over accounts already here.
void Backend::adoptGajim() {
    if (!m_jid.isEmpty() || m_settings.value("gajim/adopted").toBool())
        return;
    if (m_gajimSettings.isEmpty() && m_gajimHistories.isEmpty())
        return;
    m_settings.setValue("gajim/adopted", true);

    GajimImport::Settings gajim;
    for (const QString &path : std::as_const(m_gajimSettings)) {
        gajim = GajimImport::readSettings(path);
        if (!gajim.accounts.isEmpty())
            break;
    }
    if (gajim.awayMinutes)
        setAwayMinutes(*gajim.awayMinutes);
    if (gajim.xaMinutes)
        setXaMinutes(*gajim.xaMinutes);
    if (gajim.notifications)
        setNotifications(*gajim.notifications);
    if (gajim.closeAction)
        setCloseAction(*gajim.closeAction);

    QStringList jids;
    for (const GajimImport::Account &account : std::as_const(gajim.accounts)) {
        if (jids.contains(account.jid))
            continue;
        jids << account.jid;
        m_settings.setValue("hosts/" + account.jid, account.host);
        // Off in Gajim, off here: listed, not connected.
        if (!account.active)
            m_settings.setValue("disabled/" + account.jid, true);
        History history;
        if (history.open(QDir(m_dataDirectory).filePath("accounts/" + account.jid + "/history.sqlite")))
            importGajimHistory(account.jid, history);
    }
    if (jids.isEmpty())
        return;
    trace(QStringLiteral("gajim: took over %1 accounts").arg(jids.size()));
    m_settings.setValue("accounts/list", jids);
    m_settings.setValue("gajim/accounts", jids);
    // The first active one, as Gajim would connect it.
    m_jid = jids.first();
    for (const GajimImport::Account &account : std::as_const(gajim.accounts))
        if (account.active) {
            m_jid = account.jid;
            break;
        }
    m_settings.setValue("account/jid", m_jid);
    emit accountsChanged();
    emit signedInChanged();
}

static QString entrySummary(const HistoryEntry &entry) {
    auto formatDur = [](int totalSeconds) {
        const int s = qMax(0, totalSeconds);
        return QStringLiteral("%1:%2").arg(s / 60).arg(s % 60, 2, 10, QLatin1Char('0'));
    };
    auto captionOf = [](const QString &body, const QString &defaultName) -> QString {
        const QString clean = body.simplified();
        if (clean.isEmpty() || clean.compare(defaultName, Qt::CaseInsensitive) == 0)
            return {};
        // Bare generated filenames like "image.jpg" or "video.mp4" are not captions.
        static const QRegularExpression bareFile(QStringLiteral("^\\S+\\.[a-zA-Z0-9]{1,5}$"));
        if (bareFile.match(clean).hasMatch())
            return {};
        return clean;
    };

    if (entry.kind == QLatin1String("file")) {
        if (entry.url.startsWith(QLatin1String("wa-media:"))) {
            const QJsonObject obj = QJsonDocument::fromJson(entry.url.mid(9).toUtf8()).object();
            const QString kind = obj.value(QStringLiteral("kind")).toString();
            if (kind == QLatin1String("sticker"))
                return Backend::tr("Sticker");
            if (kind == QLatin1String("image")) {
                const QString cap = captionOf(entry.body, QStringLiteral("image.jpg"));
                return cap.isEmpty() ? Backend::tr("Photo") : Backend::tr("Photo: %1").arg(cap);
            }
            if (kind == QLatin1String("video")) {
                const QString cap = captionOf(entry.body, QStringLiteral("video.mp4"));
                return cap.isEmpty() ? Backend::tr("Video") : Backend::tr("Video: %1").arg(cap);
            }
            if (kind == QLatin1String("audio")) {
                const bool ptt = obj.value(QStringLiteral("ptt")).toBool();
                const int secs = obj.value(QStringLiteral("seconds")).toInt(0);
                if (ptt)
                    return secs > 0 ? Backend::tr("Voice message (%1)").arg(formatDur(secs))
                                    : Backend::tr("Voice message");
                return secs > 0 ? Backend::tr("Audio (%1)").arg(formatDur(secs))
                                : Backend::tr("Audio");
            }
            if (kind == QLatin1String("document")) {
                const QString clean = entry.body.simplified();
                return clean.isEmpty() ? Backend::tr("Document") : Backend::tr("Document: %1").arg(clean);
            }
        }
        const QString clean = entry.body.simplified();
        const QString lower = (entry.filePath.isEmpty() ? clean : entry.filePath).toLower();
        if (lower.endsWith(QLatin1String(".webp")) && clean.compare(QLatin1String("sticker.webp"), Qt::CaseInsensitive) == 0)
            return Backend::tr("Sticker");
        if (TextFormat::isImageName(lower))
            return Backend::tr("Photo");
        if (lower.endsWith(QLatin1String(".mp4")) || lower.endsWith(QLatin1String(".mkv"))
            || lower.endsWith(QLatin1String(".webm")) || lower.endsWith(QLatin1String(".mov"))
            || lower.endsWith(QLatin1String(".avi")))
            return Backend::tr("Video");
        if (lower.endsWith(QLatin1String(".ogg")) || lower.endsWith(QLatin1String(".opus"))
            || lower.endsWith(QLatin1String(".mp3")) || lower.endsWith(QLatin1String(".m4a"))
            || lower.endsWith(QLatin1String(".wav")) || lower.endsWith(QLatin1String(".flac"))
            || lower.endsWith(QLatin1String(".aac")))
            return Backend::tr("Audio");
        return Backend::tr("File: %1").arg(clean);
    }

    const QString trimmed = entry.body.trimmed();
    if (entry.url.startsWith(QLatin1String("wa-card:"))) {
        const QJsonObject obj = QJsonDocument::fromJson(entry.url.mid(8).toUtf8()).object();
        const QString type = obj.value(QStringLiteral("type")).toString();
        if (type == QLatin1String("revoked"))
            return Backend::tr("This message was deleted");
        if (type == QLatin1String("view_once")) {
            const QString media = obj.value(QStringLiteral("media")).toString();
            if (media == QLatin1String("photo"))
                return Backend::tr("View once photo");
            if (media == QLatin1String("video"))
                return Backend::tr("View once video");
            if (media == QLatin1String("voice"))
                return Backend::tr("View once voice message");
            if (media == QLatin1String("audio"))
                return Backend::tr("View once audio");
            return Backend::tr("View once message");
        }
        if (type == QLatin1String("live_location_phone"))
            return Backend::tr("Live location");
        if (type == QLatin1String("phone_only"))
            return Backend::tr("This message can only be seen on your phone.");
        if (type == QLatin1String("waiting"))
            return Backend::tr("Waiting for this message");
        if (type == QLatin1String("unsupported"))
            return Backend::tr("Unsupported message");
        if (type == QLatin1String("event")) {
            const QString name = obj.value(QStringLiteral("name")).toString();
            return name.isEmpty() ? Backend::tr("Event") : Backend::tr("Event: %1").arg(name);
        }
        if (type == QLatin1String("pix")) {
            const QString title = obj.value(QStringLiteral("title")).toString();
            const QString amt = obj.value(QStringLiteral("amount")).toString();
            if (!amt.isEmpty())
                return QStringLiteral("%1: %2").arg(title.isEmpty() ? Backend::tr("Pix") : title, amt);
            return title.isEmpty() ? Backend::tr("Pix") : title;
        }
    }
    if (entry.smileys.size() == 1 && trimmed == entry.smileys.cbegin().key())
        return Backend::tr("Sticker");
    if (trimmed.startsWith(QStringLiteral("📍 "))) {
        const QString firstLine = trimmed.section(QLatin1Char('\n'), 0, 0).mid(3).trimmed();
        if (firstLine.isEmpty() || firstLine == QLatin1String("Localização"))
            return Backend::tr("Location");
        if (firstLine == QLatin1String("Localização em tempo real"))
            return Backend::tr("Live location");
        return Backend::tr("Location: %1").arg(firstLine);
    }
    if (trimmed.startsWith(QStringLiteral("👤 "))) {
        const QString firstLine = trimmed.section(QLatin1Char('\n'), 0, 0).mid(3).trimmed();
        return firstLine.isEmpty() ? Backend::tr("Contact") : Backend::tr("Contact: %1").arg(firstLine);
    }
    if (trimmed.startsWith(QStringLiteral("📊 "))) {
        const QString firstLine = trimmed.section(QLatin1Char('\n'), 0, 0).mid(3).trimmed();
        return firstLine.isEmpty() ? Backend::tr("Poll") : Backend::tr("Poll: %1").arg(firstLine);
    }
    return entry.body.simplified();
}

QString Backend::previewOf(const HistoryEntry &entry) const {
    const QString text = entrySummary(entry);
    // In a room, who said it.
    return !entry.outgoing && !entry.sender.isEmpty()
        ? QStringLiteral("%1: %2").arg(senderDisplayName(entry.sender), text) : text;
}

void Backend::openConversation(const QString &jid) {
    m_history.setChatOpen(jid, true);
    if (m_avatars) {
        const QString avatar = m_avatars->pathFor(jid);
        if (!avatar.isEmpty())
            m_contacts.setAvatar(jid, avatar);
    }
    const HistoryEntry last = m_history.lastLine(jid);
    if (last.id != 0)
        m_contacts.setActivity(jid, last.stamp, previewOf(last), last.outgoing);
    else if (!isWhatsApp())
        m_contacts.setActivity(jid, QDateTime::currentDateTimeUtc(), {}, false);
}

void Backend::closeConversation(const QString &jid) {
    const QString bare = normalizedJid(jid);
    if (bare.isEmpty())
        return;
    clearUnread(bare);
    m_history.setChatOpen(bare, false);
    m_contacts.setOpen(bare, false);
    if (bare == m_currentChat)
        closeChat();
}

void Backend::discoverProxy() {
    auto *disco = m_client->findExtension<QXmppDiscoveryManager>();
    if (!disco)
        return;
    const QString account = m_jid;
    disco->items(QXmppUtils::jidToDomain(m_jid)).then(this, [this, disco, account](QXmpp::Result<QList<QXmppDiscoItem>> &&result) {
        if (account != m_jid || !std::holds_alternative<QList<QXmppDiscoItem>>(result))
            return;
        for (const QXmppDiscoItem &item : std::get<QList<QXmppDiscoItem>>(result)) {
            disco->info(item.jid()).then(this, [this, account, jid = item.jid()](QXmpp::Result<QXmppDiscoInfo> &&info) {
                if (account != m_jid || !std::holds_alternative<QXmppDiscoInfo>(info))
                    return;
                for (const QXmppDiscoIdentity &identity : std::get<QXmppDiscoInfo>(info).identities()) {
                    // The server's room service (Prosody's conference.*), for new rooms.
                    if (identity.category() == "conference" && identity.type() == "text" && m_roomService.isEmpty()) {
                        m_roomService = jid;
                        emit roomServiceChanged();
                        trace("muc: service " + jid);
                    }
                    if (identity.category() == "proxy" && identity.type() == "bytestreams" && m_proxy.isEmpty()) {
                        m_proxy = jid;
                        m_transfers->setProxy(jid);
                        trace("si: proxy " + jid);
                        return;
                    }
                }
            });
        }
    });
}

void Backend::setAlias(const QString &jid, const QString &alias) {
    const QString bare = normalizedJid(jid);
    if (bare.isEmpty())
        return;
    m_history.setAlias(bare, alias);
    m_contacts.setAlias(bare, alias);
}

// One message as a transcript line, with the text given or its own.
static QString transcriptLine(const HistoryEntry &entry, const QString &who, const QString &text,
                              const QString &dateFormat) {
    const QDateTime stamp = entry.stamp.toLocalTime();
    const QString when = Backend::formatDate(stamp.date(), dateFormat) + ' ' + QLocale().toString(stamp.time(), QLocale::ShortFormat);
    return who.isEmpty() ? QStringLiteral("[%1] %2").arg(when, text) : QStringLiteral("[%1] %2: %3").arg(when, who, text);
}

// Who wrote a line: our account's name, our nickname in a room, the
// nickname of whoever wrote in one, or the contact's name.
QString Backend::senderDisplayName(const QString &sender) const {
    if (sender.isEmpty())
        return {};
    if (sender.contains(QLatin1Char('@'))) {
        QString resolved = sender;
        if (m_waLidToPn.contains(resolved))
            resolved = m_waLidToPn.value(resolved);
        if (resolved == m_jid)
            return !m_ownNickname.isEmpty() ? m_ownNickname : tr("You");
        if (m_contacts.contains(resolved) && !m_contacts.contact(resolved).name.isEmpty())
            return m_contacts.nameOf(resolved);
        // Check Brazilian 8/9-digit sibling if the exact JID has no saved name.
        if (resolved.endsWith(QLatin1String("@s.whatsapp.net"))) {
            const QString user = resolved.left(resolved.indexOf(QLatin1Char('@')));
            if (user.startsWith(QLatin1String("55"))) {
                QString sibling;
                if (user.size() == 13 && user.at(4) == QLatin1Char('9'))
                    sibling = user.left(4) + user.mid(5) + QStringLiteral("@s.whatsapp.net");
                else if (user.size() == 12)
                    sibling = user.left(4) + QLatin1Char('9') + user.mid(4) + QStringLiteral("@s.whatsapp.net");
                if (!sibling.isEmpty() && m_contacts.contains(sibling) && !m_contacts.contact(sibling).name.isEmpty())
                    return m_contacts.nameOf(sibling);
            }
        }
        return m_contacts.nameOf(resolved);
    }
    return sender;
}

QString Backend::authorOf(const HistoryEntry &entry) const {
    if (entry.outgoing)
        return entry.sender.isEmpty() ? QXmppUtils::jidToUser(m_jid) : senderDisplayName(entry.sender);
    return !entry.sender.isEmpty() ? senderDisplayName(entry.sender) : m_contacts.nameOf(entry.peer);
}

QString Backend::selectedMessagesText() const {
    QStringList lines;
    const auto entries = m_messages.selectedEntries();
    for (const HistoryEntry &entry : entries) {
        const QString who = authorOf(entry);
        const QString text = entry.kind == "file" ? (entry.url.isEmpty() ? tr("File: %1").arg(entry.body) : entry.url)
                                                  : entry.body;
        lines << transcriptLine(entry, who, text, dateFormat());
    }
    return lines.join('\n');
}

// A message's text as its rich text gives it back: the breaks come as
// Unicode separators and the spaces it keeps as no-break ones, which most
// apps don't take for breaks; plain ones, for the clipboard.
static QString plainText(QString text) {
    return text.replace(QChar::LineSeparator, '\n').replace(QChar::ParagraphSeparator, '\n').replace(QChar::Nbsp, ' ');
}

QString Backend::transcriptText(const QVariantList &parts) const {
    const auto &entries = m_messages.entries();
    if (parts.size() == 1)
        return plainText(parts.first().toMap().value("text").toString());
    QStringList lines;
    for (const QVariant &value : parts) {
        const QVariantMap part = value.toMap();
        const int row = part.value("row").toInt();
        if (row < 0 || row >= entries.size())
            continue;
        const HistoryEntry &entry = entries.at(row);
        const QString who = authorOf(entry);
        // A partial line starts or ends wherever the drag did, spaces and all.
        QString text = part.value("text").isNull() ? entry.body : plainText(part.value("text").toString()).trimmed();
        if (entry.kind == "file")
            text = QStringLiteral("[%1]").arg(tr("File: %1").arg(entry.body));
        if (!text.isEmpty())
            lines << transcriptLine(entry, who, text, dateFormat());
    }
    return lines.join('\n');
}

void Backend::copyTranscript(const QVariantList &parts) {
    const QString text = transcriptText(parts);
    if (!text.isEmpty())
        QGuiApplication::clipboard()->setText(text);
}

void Backend::copySelectedMessages() {
    const QString text = selectedMessagesText();
    if (!text.isEmpty())
        QGuiApplication::clipboard()->setText(text);
}

void Backend::forwardSelected(const QString &jid) {
    const QList<HistoryEntry> entries = m_messages.selectedEntries();
    if (entries.isEmpty() || jid.isEmpty())
        return;
    if (!m_client->isAuthenticated()) {
        setError(tr("You're offline, so nothing was forwarded."));
        return;
    }
    // Each goes with who wrote it and when, as the copy has it, worked
    // out before the other conversation opens.
    // The header on a line of its own, the text below it.
    QStringList headers;
    for (const HistoryEntry &original : entries)
        headers << transcriptLine(original, authorOf(original),
                                  "\n" + (original.kind == "text" ? original.body : tr("File: %1").arg(original.body)),
                                  dateFormat())
                       .replace(": \n", ":\n");
    m_messages.clearSelection();
    openChat(jid);
    cancelEditing();
    cancelReply();
    const bool room = m_rooms.contains(jid);
    bool missing = false;
    for (int i = 0; i < entries.size(); ++i) {
        const HistoryEntry &original = entries.at(i);
        // A text in a single message; a file after a line saying whose it is.
        m_forwarding = true;
        sendMessage(headers.at(i));
        m_forwarding = false;
        if (original.kind == "text")
            continue;
        if (!original.url.isEmpty()) {
            // Already on the server: the link is enough.
            HistoryEntry entry;
            entry.peer = jid;
            entry.outgoing = true;
            entry.kind = "file";
            entry.body = original.body;
            entry.fileSize = original.fileSize;
            entry.url = original.url;
            entry.state = "done";
            if (original.state == "done")
                entry.filePath = original.filePath;
            if (room)
                entry.sender = roomNickname(jid);
            entry.xmppId = sendFileLink(jid, QUrl(original.url));
            addEntry(entry);
        } else if (original.state == "done" && QFileInfo(original.filePath).isReadable()) {
            sendFile(original.filePath, serverUploadAvailable() || room ? "server" : "direct");
        } else {
            missing = true;
        }
    }
    if (missing)
        setError(tr("Some files weren't forwarded: they're neither on the server nor on this computer."));
}

QString Backend::targetId(const HistoryEntry &entry) const {
    if (m_rooms.contains(entry.peer) && !entry.archiveId.isEmpty())
        return entry.archiveId;
    return entry.xmppId;
}

QString Backend::ownReactionKey(const QString &peer) const {
    return m_rooms.contains(peer) ? roomNickname(peer) : m_jid;
}

void Backend::decorate(const HistoryEntry &entry) {
    if (!entry.replyId.isEmpty()) {
        const HistoryEntry original = m_history.findByAnyId(entry.peer, entry.replyId);
        QVariantMap reply{{"id", entry.replyId}};
        if (original.id != 0) {
            reply.insert("name", original.outgoing ? tr("You")
                                 : !original.sender.isEmpty() ? senderDisplayName(original.sender) : m_contacts.nameOf(original.peer));
            reply.insert("text", entrySummary(original));
        } else {
            reply.insert("name", QString());
            reply.insert("text", tr("A message that isn't in this history"));
        }
        m_messages.setReply(entry.id, reply);
    }

    // Some clients point at the room's id, some at the message's own.
    QList<Reaction> reactions = m_history.reactions(entry.peer, targetId(entry));
    if (!entry.xmppId.isEmpty() && targetId(entry) != entry.xmppId)
        reactions += m_history.reactions(entry.peer, entry.xmppId);
    const QString own = ownReactionKey(entry.peer);
    QList<QString> order;
    QHash<QString, QStringList> who;
    for (const Reaction &reaction : reactions) {
        for (const QString &emoji : reaction.emojis) {
            if (!who.contains(emoji))
                order << emoji;
            const QString name = reaction.sender == own ? tr("You")
                               : m_rooms.contains(entry.peer) ? senderDisplayName(reaction.sender)
                               : m_contacts.nameOf(reaction.sender);
            if (!who[emoji].contains(name))
                who[emoji] << name;
        }
    }
    QVariantList list;
    for (const QString &emoji : order)
        list << QVariantMap{{"emoji", emoji}, {"count", who.value(emoji).size()},
                            {"mine", who.value(emoji).contains(tr("You"))}, {"who", who.value(emoji).join(", ")}};
    m_messages.setReactions(entry.id, list);
}

void Backend::applyReaction(const QString &peer, const QString &sender, const QXmppMessageReaction &reaction,
                            bool live) {
    QStringList emojis;
    for (const QString &emoji : reaction.emojis())
        if (!emoji.trimmed().isEmpty() && !emojis.contains(emoji))
            emojis << emoji;
    QStringList before;
    if (live) {
        for (const Reaction &had : m_history.reactions(peer, reaction.messageId()))
            if (had.sender == sender)
                before = had.emojis;
    }
    m_history.setReaction(peer, reaction.messageId(), sender, emojis);
    // Ours from another device, or our own nickname in a room, aren't news.
    const bool ours = m_rooms.contains(peer) ? sender == roomNickname(peer) : sender == m_jid;
    if (live && !ours)
        notifyReaction(peer, reaction.messageId(),
                       m_rooms.contains(peer) ? sender : m_contacts.nameOf(peer), before, emojis);
    if (peer != m_currentChat)
        return;
    const int row = m_messages.rowOfMessage(reaction.messageId());
    if (row >= 0)
        decorate(m_messages.entries().at(row));
}

void Backend::notifyReaction(const QString &peer, const QString &messageId, const QString &who,
                             const QStringList &before, const QStringList &after) {
    QStringList added;
    for (const QString &emoji : after)
        if (!before.contains(emoji))
            added << emoji;
    if (added.isEmpty() || !notifyReactions() || !notifications() || m_status == "dnd")
        return;
    if (peer == m_currentChat && m_windowActive)
        return;
    if (m_contacts.isMuted(peer) || m_contacts.isArchived(peer))
        return;
    // Only to our lines: in a room, others' reactions to others are theirs.
    const HistoryEntry line = m_history.findByAnyId(peer, messageId);
    if (line.id == 0 || !line.outgoing)
        return;
    const QString name = m_contacts.nameOf(peer);
    const QString title = m_rooms.contains(peer) ? tr("%1 in %2").arg(who, name) : name;
    QString text = entrySummary(line).simplified();
    if (text.size() > 80)
        text = text.left(79).trimmed() + QStringLiteral("…");
    if (m_notifier)
        notify(peer, title, tr("Reacted %1 to “%2”").arg(added.join(QString()), text));
    emit messageAlerted(soundOnMessage());
}

void Backend::quoteReply(QXmppMessage &message, HistoryEntry &entry) {
    if (m_replyId == 0)
        return;
    const HistoryEntry original = m_messages.entry(m_replyId);
    const QString id = targetId(original);
    if (original.id == 0 || id.isEmpty())
        return;
    const QString to = m_rooms.contains(original.peer)
                           ? original.peer + "/" + (original.outgoing ? roomNickname(original.peer) : original.sender)
                           : (original.outgoing ? m_jid : original.peer);
    message.setReply(QXmpp::Reply{to, id});

    // Clients without replies see the quote the body starts with; the
    // fallback marker (XEP-0428) lets the others leave it out.
    const QString name = original.outgoing ? QXmppUtils::jidToUser(m_jid)
                       : !original.sender.isEmpty() ? original.sender : m_contacts.nameOf(original.peer);
    QString quote;
    for (const QString &line : original.body.split('\n'))
        quote += "> " + line + "\n";
    quote = QStringLiteral("> %1:\n").arg(name) + quote;
    message.setBody(quote + entry.body);
    const auto length = uint32_t(quote.toUcs4().size());
    message.setFallbackMarkers({QXmppFallback(QStringLiteral("urn:xmpp:reply:0"),
                                              {QXmppFallback::Reference{QXmppFallback::Body, QXmppFallback::Range{0, length}}})});
    entry.replyId = id;
}

QString Backend::replyingTo() const {
    if (m_replyId == 0)
        return {};
    const HistoryEntry original = m_messages.entry(m_replyId);
    const QString name = original.outgoing ? tr("You")
                       : !original.sender.isEmpty() ? original.sender : m_contacts.nameOf(original.peer);
    const QString text = original.kind == "file" ? tr("File: %1").arg(original.body) : original.body.simplified();
    return name.isEmpty() ? text : QStringLiteral("%1: %2").arg(name, text);
}

// WhatsApp lets one delete for everyone for about two and a half days.
static const qint64 WhatsAppRevokeSeconds = 60 * 60 * 60;
static const QString RevokedCard = QStringLiteral("wa-card:{\"type\":\"revoked\"");

static bool isRevokedLine(const HistoryEntry &entry) {
    return entry.url.startsWith(RevokedCard);
}

bool Backend::canRetract(const HistoryEntry &entry) const {
    if (entry.id == 0 || !entry.outgoing || isRevokedLine(entry))
        return false;
    if (isWhatsApp())
        return !entry.xmppId.isEmpty()
            && entry.stamp.secsTo(QDateTime::currentDateTimeUtc()) <= WhatsAppRevokeSeconds;
    if (entry.xmppId.isEmpty() && entry.archiveId.isEmpty())
        return false;
    if (m_rooms.contains(entry.peer)) {
        const auto room = m_muc->findRoom(entry.peer);
        return room && room->joined().value();
    }
    return true;
}

bool Backend::canModerate(const HistoryEntry &entry) const {
    if (isWhatsApp() || entry.id == 0 || entry.outgoing || isRevokedLine(entry) || entry.archiveId.isEmpty()
        || !m_rooms.contains(entry.peer))
        return false;
    const auto room = m_muc->findRoom(entry.peer);
    return room && room->joined().value() && room->canModerateMessages().value();
}

QVariantMap Backend::deleteOptions(const QVariantList &ids) const {
    bool everyone = !ids.isEmpty();
    bool moderate = false;
    for (const QVariant &id : ids) {
        const HistoryEntry entry = m_messages.entry(id.toLongLong());
        if (canRetract(entry))
            continue;
        if (canModerate(entry))
            moderate = true;
        else
            everyone = false;
    }
    return {{"everyone", everyone}, {"moderate", everyone && moderate}};
}

QVariantList Backend::selectedMessageIds() const {
    QVariantList ids;
    for (const HistoryEntry &entry : m_messages.selectedEntries())
        ids << entry.id;
    return ids;
}

void Backend::deleteMessages(const QVariantList &ids, bool everyone, const QString &reason) {
    if (everyone && !deleteOptions(ids).value("everyone").toBool())
        return;
    if (everyone && !isWhatsApp() && !m_client->isAuthenticated()) {
        setError(tr("You're offline, so the message wasn't deleted for everyone."));
        return;
    }
    if (everyone && isWhatsApp() && (!m_wa || m_waState != QLatin1String("connected"))) {
        setError(tr("You're offline, so the message wasn't deleted for everyone."));
        return;
    }
    QSet<QString> peers;
    for (const QVariant &id : ids) {
        const HistoryEntry entry = m_messages.entry(id.toLongLong());
        if (entry.id == 0)
            continue;
        if (m_replyId == entry.id)
            cancelReply();
        if (m_editing.id == entry.id)
            cancelEditing();
        if (!everyone)
            removeLocally(entry);
        else if (canRetract(entry))
            retract(entry);
        else
            moderate(entry, reason);
        peers.insert(entry.peer);
    }
    for (const QString &peer : std::as_const(peers))
        refreshActivity(peer);
}

void Backend::retract(const HistoryEntry &entry) {
    if (isWhatsApp()) {
        // Shown as deleted once WhatsApp takes it, as from another device.
        m_wa->revokeMessage(entry.peer, entry.xmppId);
        return;
    }
    const bool room = m_rooms.contains(entry.peer);
    // In a room, the room's id for it; between two, ours.
    const QString id = room && !entry.archiveId.isEmpty() ? entry.archiveId : entry.xmppId;
    // No fallback body: an app without retractions would show it as a new
    // line, which says less than leaving the message as it was. Kept in
    // the archive (MAM) by the hint, for our other devices and later.
    QXmppMessage message({}, entry.peer);
    message.setRetraction(QXmppMessageRetraction(id));
    message.addHint(QXmppMessage::Store);
    const QString name = m_contacts.nameOf(entry.peer);
    auto report = [this, name](const QString &error) {
        setError(tr("The message to %1 wasn't deleted for everyone: %2").arg(name, error));
    };
    if (room) {
        auto joined = m_muc->findRoom(entry.peer);
        if (!joined)
            return;
        message.setOriginId(QXmppUtils::generateStanzaUuid());
        joined->sendMessage(message).then(this, [report](QXmpp::Result<> &&result) {
            if (auto *error = std::get_if<QXmppError>(&result))
                report(error->description);
        });
    } else {
        message.setType(QXmppMessage::Chat);
        message.setId(QXmppUtils::generateStanzaUuid());
        m_client->send(std::move(message)).then(this, [report](QXmpp::SendResult &&result) {
            if (auto *error = std::get_if<QXmppError>(&result))
                report(error->description);
        });
    }
    markRevoked(entry);
}

void Backend::moderate(const HistoryEntry &entry, const QString &reason) {
    auto room = m_muc->findRoom(entry.peer);
    if (!room || !canModerate(entry))
        return;
    const qint64 id = entry.id;
    const QString text = reason.trimmed();
    room->moderateMessage(entry.archiveId, text).then(this, [this, id, text](QXmpp::Result<> &&result) {
        if (auto *error = std::get_if<QXmppError>(&result)) {
            setError(tr("The message wasn't removed: %1").arg(error->description));
            return;
        }
        // The room tells everyone, us too; this doesn't wait for it.
        const HistoryEntry line = m_history.byId(id);
        if (line.id != 0) {
            markRevoked(line, true, text);
            refreshActivity(line.peer);
        }
    });
}

void Backend::markRevoked(const HistoryEntry &entry, bool moderated, const QString &reason) {
    if (entry.id == 0 || isRevokedLine(entry))
        return;
    // "type" first, as the other revoked cards start: QJsonDocument would
    // sort the keys.
    QString url = QStringLiteral("wa-card:{\"type\":\"revoked\"");
    if (moderated) {
        url += QStringLiteral(",\"moderated\":true");
        if (!reason.isEmpty()) {
            const QByteArray quoted = QJsonDocument(QJsonArray{reason}).toJson(QJsonDocument::Compact);
            url += QStringLiteral(",\"reason\":") + QString::fromUtf8(quoted.mid(1, quoted.size() - 2));
        }
    }
    url += QLatin1Char('}');
    const QString text = tr("This message was deleted");
    m_history.revoke(entry.id, entry.peer, targetId(entry), text, url);
    if (!entry.xmppId.isEmpty() && entry.xmppId != targetId(entry))
        m_history.revoke(entry.id, entry.peer, entry.xmppId, text, url);
    if (entry.peer == m_currentChat)
        m_messages.revoke(entry.id, text, url);
}

void Backend::applyRetraction(const QString &peer, const QString &id, bool outgoing, const QString &sender) {
    const HistoryEntry entry = m_history.findByAnyId(peer, id);
    if (entry.id == 0 || entry.outgoing != outgoing)
        return;
    // In a room, the same nickname; between two, the other side or us.
    if (m_rooms.contains(peer) && !outgoing && entry.sender != sender)
        return;
    markRevoked(entry);
    refreshActivity(peer);
}

void Backend::removeLocally(const HistoryEntry &entry) {
    m_history.remove(entry.id, entry.peer, {targetId(entry), entry.xmppId});
    m_messages.remove(entry.id);
}

void Backend::refreshActivity(const QString &peer) {
    const HistoryEntry last = m_history.lastLine(peer);
    if (last.id != 0)
        m_contacts.replaceActivity(peer, last.stamp, previewOf(last), last.outgoing);
    else
        m_contacts.replaceActivity(peer, {}, {}, false);
}

void Backend::startReply(qint64 messageId) {
    const HistoryEntry original = m_messages.entry(messageId);
    if (original.id == 0 || targetId(original).isEmpty()) {
        setError(tr("This message can't be answered: it has no id to point at."));
        return;
    }
    cancelEditing();
    m_replyId = messageId;
    emit replyChanged();
}

void Backend::cancelReply() {
    if (m_replyId == 0)
        return;
    m_replyId = 0;
    emit replyChanged();
}

void Backend::toggleReaction(qint64 messageId, const QString &emoji) {
    react(messageId, emoji, true);
}

void Backend::addReaction(qint64 messageId, const QString &emoji) {
    react(messageId, emoji, false);
}

void Backend::react(qint64 messageId, const QString &emoji, bool toggle) {
    const HistoryEntry entry = m_messages.entry(messageId);
    const QString target = targetId(entry);
    if (entry.id == 0 || target.isEmpty())
        return;
    if (isWhatsApp()) {
        if (!m_wa || m_waState != QLatin1String("connected")) {
            setError(tr("You're offline, so the reaction wasn't sent."));
            return;
        }
        const QString own = m_jid;
        QStringList emojis;
        for (const Reaction &reaction : m_history.reactions(entry.peer, target))
            if (reaction.sender == own)
                emojis = reaction.emojis;
        QString nextEmoji = emoji;
        if (emojis.contains(emoji)) {
            if (!toggle)
                return;
            nextEmoji.clear();
            emojis.clear();
        } else {
            emojis = QStringList{emoji};
        }
        m_wa->sendReaction(entry.peer, target, entry.outgoing, entry.sender, nextEmoji);
        m_history.setReaction(entry.peer, target, own, emojis);
        decorate(entry);
        return;
    }
    if (!m_client->isAuthenticated()) {
        setError(tr("You're offline, so the reaction wasn't sent."));
        return;
    }
    // A reaction always carries our whole set for the message.
    const QString own = ownReactionKey(entry.peer);
    QStringList emojis;
    for (const Reaction &reaction : m_history.reactions(entry.peer, target))
        if (reaction.sender == own)
            emojis = reaction.emojis;
    if (emojis.contains(emoji) && !toggle)
        return;
    if (!emojis.removeAll(emoji))
        emojis << emoji;

    QXmppMessageReaction reaction;
    reaction.setMessageId(target);
    reaction.setEmojis(emojis);
    QXmppMessage message({}, entry.peer);
    message.setId(QXmppUtils::generateStanzaUuid());
    message.setReaction(reaction);
    if (m_rooms.contains(entry.peer)) {
        if (auto room = m_muc->findRoom(entry.peer))
            room->sendMessage(message);
    } else {
        message.setType(QXmppMessage::Chat);
        m_client->send(std::move(message));
    }
    m_history.setReaction(entry.peer, target, own, emojis);
    decorate(entry);
}

void Backend::copyText(const QString &text) {
    QGuiApplication::clipboard()->setText(text);
}

void Backend::setIdleLevel(int level) {
    // Gajim's auto away: available becomes away, then not available, and
    // comes back on its own; a status picked by hand is left alone.
    if (level == 0) {
        m_ownIdleSince = {};
        if (!m_statusBeforeIdle.isEmpty()) {
            const QString previous = m_statusBeforeIdle;
            const QString message = m_messageBeforeIdle;
            m_statusBeforeIdle.clear();
            m_messageBeforeIdle.clear();
            applyStatus(previous, message, false);
        }
        return;
    }
    if (m_statusBeforeIdle.isEmpty()) {
        if (m_status != "online" && m_status != "chat")
            return;
        m_statusBeforeIdle = m_status;
        // Contacts' clients show "idle since" from this (XEP-0319): away
        // began when the computer was last used, minutes before.
        m_ownIdleSince = QDateTime::currentDateTimeUtc().addSecs(-qint64(awayMinutes()) * 60);
        m_messageBeforeIdle = m_statusMessage;
    }
    trace(QStringLiteral("idle: level %1").arg(level));
    // A message like "around for calls" wouldn't hold while away.
    applyStatus(level >= 2 ? "xa" : "away", QString(), false);
}

bool Backend::writtenBy(const HistoryEntry &entry, const QStringList &names) const {
    QStringList candidates;
    if (entry.outgoing)
        candidates << tr("You") << QStringLiteral("me") << QStringLiteral("eu") << QXmppUtils::jidToUser(m_jid)
                   << m_ownNickname << entry.sender;
    else if (!entry.sender.isEmpty())
        candidates << senderDisplayName(entry.sender) << entry.sender;
    else
        candidates << m_contacts.nameOf(entry.peer) << entry.peer;
    for (const QString &name : names) {
        const QString wanted = History::fold(name);
        for (const QString &candidate : std::as_const(candidates))
            if (!candidate.isEmpty() && History::fold(candidate).contains(wanted))
                return true;
    }
    return false;
}

QString Backend::searchWords(const QString &text) const {
    return SearchQuery::parse(text).text;
}

QVariantList Backend::searchConversation(const QString &text) const {
    QVariantList ids;
    if (m_currentChat.isEmpty())
        return ids;
    const SearchQuery query = SearchQuery::parse(text);
    const auto found = m_history.find(m_currentChat, query,
                                      [this, &query](const HistoryEntry &entry) { return writtenBy(entry, query.from); },
                                      false);
    for (const HistoryEntry &entry : found)
        ids << entry.id;
    return ids;
}

QVariantList Backend::daysWithMessages(int year, int month) const {
    QVariantList days;
    const QDate first(year, month, 1);
    if (m_currentChat.isEmpty() || !first.isValid())
        return days;
    const QDateTime from = QDateTime(first, QTime(0, 0), QTimeZone::LocalTime).toUTC();
    const QDateTime to = QDateTime(first.addMonths(1), QTime(0, 0), QTimeZone::LocalTime).toUTC();
    QSet<int> seen;
    for (const QDateTime &stamp : m_history.stampsBetween(m_currentChat, from, to))
        seen.insert(stamp.toLocalTime().date().day());
    QList<int> sorted(seen.cbegin(), seen.cend());
    std::sort(sorted.begin(), sorted.end());
    for (int day : sorted)
        days << day;
    return days;
}

qint64 Backend::firstMessageFrom(int year, int month, int day) const {
    const QDate date(year, month, day);
    if (m_currentChat.isEmpty() || !date.isValid())
        return 0;
    return m_history.firstFrom(m_currentChat, QDateTime(date, QTime(0, 0), QTimeZone::LocalTime).toUTC());
}

QVariantList Backend::searchAll(const QString &text) const {
    QVariantList hits;
    const SearchQuery query = SearchQuery::parse(text);
    const auto found = m_history.find({}, query,
                                      [this, &query](const HistoryEntry &entry) { return writtenBy(entry, query.from); },
                                      true, 200);
    for (const HistoryEntry &entry : found) {
        const QString peerName = m_contacts.nameOf(entry.peer);
        const QDateTime local = entry.stamp.toLocalTime();
        const QString day = dayLabel(local.toString(QStringLiteral("yyyy-MM-dd")));
        const QString time = local.toString(QStringLiteral("HH:mm"));
        const QString sender = entry.outgoing ? tr("You")
                             : !entry.sender.isEmpty() ? entry.sender
                             : peerName;
        hits << QVariantMap{
            {QStringLiteral("id"), entry.id},
            {QStringLiteral("peer"), entry.peer},
            {QStringLiteral("peerName"), peerName},
            {QStringLiteral("isRoom"), m_rooms.contains(entry.peer)},
            {QStringLiteral("outgoing"), entry.outgoing},
            {QStringLiteral("sender"), sender},
            {QStringLiteral("body"), entry.body},
            {QStringLiteral("day"), day},
            {QStringLiteral("time"), time},
        };
    }
    return hits;
}

int Backend::revealMessage(qint64 id) {
    const auto &entries = m_messages.entries();
    for (int row = 0; row < entries.size(); ++row)
        if (entries.at(row).id == id)
            return row;
    const HistoryEntry entry = m_history.byId(id);
    if (entry.id == 0 || entry.peer != m_currentChat)
        return -1;
    // Further back than what's shown: show everything from it on.
    m_messages.reset(m_history.since(m_currentChat, entry.stamp));
    for (const HistoryEntry &line : m_messages.entries()) {
        ensurePreview(line);
        decorate(line);
    }
    const auto &shown = m_messages.entries();
    for (int row = 0; row < shown.size(); ++row)
        if (shown.at(row).id == id)
            return row;
    return -1;
}

QString Backend::clipboardText() const {
    return QGuiApplication::clipboard()->text();
}

QVariantMap Backend::clipboardContent() const {
    const QMimeData *data = QGuiApplication::clipboard()->mimeData();
    if (!data)
        return {};
    // Files copied in a file manager come as a list of file URLs.
    if (data->hasUrls()) {
        QStringList paths;
        for (const QUrl &url : data->urls())
            if (url.isLocalFile() && QFileInfo(url.toLocalFile()).isFile())
                paths << url.toLocalFile();
        if (!paths.isEmpty())
            return {{"kind", "files"}, {"paths", paths}};
    }
    if (data->hasImage())
        return {{"kind", "image"}};
    return {};
}

QString Backend::savePastedImage() {
    const QMimeData *data = QGuiApplication::clipboard()->mimeData();
    if (!data || !data->hasImage())
        return {};
    const QString directory = QDir(m_dataDirectory).filePath("accounts/" + m_jid + "/pasted");
    QDir().mkpath(directory);
    const QString name = tr("pasted-%1.png").arg(QDateTime::currentDateTime().toString("yyyyMMdd-HHmmss"));
    const QString path = Files::uniquePath(directory, name);
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) {
        setError(tr("%1 can't be written: %2").arg(path, file.errorString()));
        return {};
    }
    // The PNG as the source gave it, when it did; otherwise encoded here.
    const QByteArray png = data->data("image/png");
    const bool written = !png.isEmpty() ? file.write(png) == png.size()
                                        : qvariant_cast<QImage>(data->imageData()).save(&file, "PNG");
    if (!written || !file.commit()) {
        setError(tr("The pasted picture couldn't be saved."));
        return {};
    }
    return path;
}

void Backend::setShowAllContacts(bool show) {
    if (show == m_contacts.browsing())
        return;
    m_contacts.setBrowsing(show);
    m_settings.setValue("ui/showAllContacts", show);
    emit showAllContactsChanged();
}

void Backend::setSidebarCollapsed(bool collapsed) {
    if (collapsed == m_sidebarCollapsed)
        return;
    m_sidebarCollapsed = collapsed;
    m_settings.setValue("ui/sidebarCollapsed", collapsed);
    emit sidebarCollapsedChanged();
}

void Backend::openFolder(const QString &path) {
    if (!QFileInfo::exists(path)) {
        setError(tr("%1 isn't there anymore.").arg(path));
        return;
    }
#ifdef Q_OS_WIN
    // O Explorer abre a pasta com o arquivo selecionado.
    QProcess::startDetached("explorer.exe", {"/select,", QDir::toNativeSeparators(path)});
#elif defined(Q_OS_MACOS)
    QProcess::startDetached("/usr/bin/open", {"-R", QFileInfo(path).absoluteFilePath()});
#elif defined(Q_OS_ANDROID)
    QDesktopServices::openUrl(QUrl::fromLocalFile(path));
#else
    // Most file managers show the file selected; the folder alone if none answers.
    QDBusMessage call = QDBusMessage::createMethodCall("org.freedesktop.FileManager1", "/org/freedesktop/FileManager1",
                                                       "org.freedesktop.FileManager1", "ShowItems");
    call << QStringList{QUrl::fromLocalFile(path).toString()} << QString();
    auto *watcher = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(call, 3000), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [path](QDBusPendingCallWatcher *watcher) {
        if (watcher->isError())
            QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(path).absolutePath()));
        watcher->deleteLater();
    });
#endif
}

bool Backend::canChooseApp() const {
#if defined(Q_OS_WIN) || (defined(Q_OS_LINUX) && !defined(Q_OS_ANDROID))
    return true;
#else
    return false;
#endif
}

void Backend::openFileWith(const QString &path) {
    if (!QFileInfo::exists(path)) {
        setError(tr("%1 isn't there anymore.").arg(path));
        return;
    }
#ifdef Q_OS_WIN
    // The shell's own "Open with" dialog. OpenAs_RunDLL reads the rest of
    // the command line as the path, so it goes unquoted.
    QProcess process;
    process.setProgram(QStringLiteral("rundll32.exe"));
    process.setNativeArguments(QStringLiteral("shell32.dll,OpenAs_RunDLL ") + QDir::toNativeSeparators(path));
    if (!process.startDetached())
        openFile(path);
#elif defined(Q_OS_LINUX) && !defined(Q_OS_ANDROID)
    // The portal's OpenFile with ask set shows the app chooser; it takes the
    // file as a descriptor, which the message keeps a copy of.
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        openFile(path);
        return;
    }
    QDBusMessage call = QDBusMessage::createMethodCall("org.freedesktop.portal.Desktop", "/org/freedesktop/portal/desktop",
                                                       "org.freedesktop.portal.OpenURI", "OpenFile");
    call << QString() << QVariant::fromValue(QDBusUnixFileDescriptor(file.handle()))
         << QVariantMap{{"ask", true}};
    auto *watcher = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(call, 5000), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, path](QDBusPendingCallWatcher *watcher) {
        // Without a portal, the default app at least.
        if (watcher->isError()) {
            trace("portal: OpenFile failed: " + watcher->error().message());
            openFile(path);
        }
        watcher->deleteLater();
    });
#else
    openFile(path);
#endif
}

void Backend::saveFileAs(const QString &path, const QString &suggestedName) {
    if (!m_filePicker)
        return;
    if (!QFileInfo::exists(path)) {
        setError(tr("%1 isn't there anymore.").arg(path));
        return;
    }
    m_saveSource = path;
    m_filePicker->saveFile(tr("Save %1").arg(suggestedName), suggestedName);
}

QString Backend::fileUrl(const QString &path) {
    return path.isEmpty() ? QString() : QUrl::fromLocalFile(path).toString();
}

QString Backend::localPath(const QString &url) {
    return url.isEmpty() ? QString() : QUrl(url).toLocalFile();
}

QVariantMap Backend::stickerInfo(const QString &path) {
    QVariantMap out;
    const QString local = path.startsWith(QLatin1String("file:")) ? QUrl(path).toLocalFile() : path;
    QFile file(local);
    if (local.isEmpty() || !file.open(QIODevice::ReadOnly))
        return out;
    const QByteArray bytes = file.read(512 * 1024);
    if (bytes.size() < 12 || bytes.left(4) != "RIFF" || bytes.mid(8, 4) != "WEBP")
        return out;
    qsizetype pos = 12;
    while (pos + 8 <= bytes.size()) {
        const QByteArray id = bytes.mid(pos, 4);
        const quint32 size = quint8(bytes[pos + 4])
            | (quint32(quint8(bytes[pos + 5])) << 8)
            | (quint32(quint8(bytes[pos + 6])) << 16)
            | (quint32(quint8(bytes[pos + 7])) << 24);
        const qsizetype start = pos + 8;
        if (start + qsizetype(size) > bytes.size())
            break;
        if (id == "EXIF") {
            const QByteArray chunk = bytes.mid(start, qsizetype(size));
            const qsizetype first = chunk.indexOf('{');
            const qsizetype last = chunk.lastIndexOf('}');
            if (first >= 0 && last > first) {
                const QJsonObject obj = QJsonDocument::fromJson(chunk.mid(first, last - first + 1)).object();
                const QString pack = obj.value(QStringLiteral("sticker-pack-name")).toString().trimmed();
                const QString publisher = obj.value(QStringLiteral("sticker-pack-publisher")).toString().trimmed();
                if (!pack.isEmpty())
                    out.insert(QStringLiteral("packName"), pack);
                if (!publisher.isEmpty())
                    out.insert(QStringLiteral("publisher"), publisher);
            }
            break;
        }
        pos = start + qsizetype(size) + (size & 1);
    }
    return out;
}

void Backend::copyImage(const QString &path) const {
    const QString local = path.startsWith(QLatin1String("file:")) ? QUrl(path).toLocalFile() : path;
    if (local.isEmpty())
        return;
    QImage img(local);
    if (!img.isNull() && QGuiApplication::clipboard())
        QGuiApplication::clipboard()->setImage(img);
}

QVariantList Backend::chatMediaItems() const {
    QVariantList items;
    const auto &entries = m_messages.entries();
    auto isVideoExt = [](const QString &name) {
        const QString lower = name.toLower();
        return lower.endsWith(QLatin1String(".mp4")) || lower.endsWith(QLatin1String(".mkv"))
               || lower.endsWith(QLatin1String(".webm")) || lower.endsWith(QLatin1String(".mov"))
               || lower.endsWith(QLatin1String(".avi"));
    };
    for (int i = 0; i < entries.size(); ++i) {
        const HistoryEntry &e = entries.at(i);
        if (e.kind != QLatin1String("file"))
            continue;
        bool isImage = false;
        bool isVideo = false;
        int seconds = 0;
        if (e.url.startsWith(QLatin1String("wa-media:"))) {
            const QJsonObject obj = QJsonDocument::fromJson(e.url.mid(9).toUtf8()).object();
            const QString kind = obj.value(QStringLiteral("kind")).toString();
            if (kind == QLatin1String("image"))
                isImage = true;
            else if (kind == QLatin1String("video")) {
                isVideo = true;
                seconds = obj.value(QStringLiteral("seconds")).toInt(0);
            } else {
                continue;
            }
        } else {
            isImage = TextFormat::isImageName(e.filePath) || TextFormat::isImageName(e.body);
            isVideo = !isImage && (isVideoExt(e.filePath) || isVideoExt(e.body));
            if (!isImage && !isVideo)
                continue;
        }
        const QString local = (e.state == QLatin1String("done") && !e.filePath.isEmpty()
                               && QFileInfo::exists(e.filePath))
                                  ? e.filePath
                                  : QString();
        const QString previewUrl = m_messages.data(m_messages.index(i, 0), MessageModel::PreviewRole).toString();
        QString who;
        if (e.outgoing)
            who = tr("You");
        else if (!e.sender.isEmpty())
            who = senderDisplayName(e.sender);
        else
            who = currentChatName();
        items << QVariantMap{
            {QStringLiteral("messageId"), e.id},
            {QStringLiteral("sender"), who},
            {QStringLiteral("stamp"), e.stamp.toLocalTime()},
            {QStringLiteral("body"), e.body},
            {QStringLiteral("preview"), previewUrl},
            {QStringLiteral("localPath"), local},
            {QStringLiteral("transferState"), e.state},
            {QStringLiteral("isVideo"), isVideo},
            {QStringLiteral("seconds"), seconds},
            {QStringLiteral("outgoing"), e.outgoing},
            {QStringLiteral("fileSize"), Files::formatSize(e.fileSize)},
        };
    }
    return items;
}

static QString formatDisplayPhone(const QString &jid) {
    if (!jid.endsWith(QLatin1String("@s.whatsapp.net")))
        return jid;
    const QString d = jid.left(jid.indexOf(QLatin1Char('@')));
    if (d.startsWith(QLatin1String("55")) && d.size() == 13)
        return QStringLiteral("+55 %1 %2-%3").arg(d.mid(2, 2), d.mid(4, 5), d.mid(9, 4));
    if (d.startsWith(QLatin1String("55")) && d.size() == 12)
        return QStringLiteral("+55 %1 %2-%3").arg(d.mid(2, 2), d.mid(4, 4), d.mid(8, 4));
    return QStringLiteral("+") + d;
}

QVariantMap Backend::contactDetails(const QString &jid) const {
    const QString bare = normalizedJid(jid);
    QVariantMap out;
    if (bare.isEmpty())
        return out;
    const Contact c = m_contacts.contact(bare);
    const bool isRoom = c.isRoom || m_rooms.contains(bare) || bare.endsWith(QLatin1String("@g.us"));
    const QString avPath = m_avatars ? m_avatars->pathFor(bare) : QString();

    out.insert(QStringLiteral("jid"), bare);
    out.insert(QStringLiteral("name"), m_contacts.nameOf(bare));
    out.insert(QStringLiteral("alias"), c.alias);
    out.insert(QStringLiteral("rosterName"), ContactModel::displayName(bare, c.name));
    out.insert(QStringLiteral("phone"), isRoom ? QString() : formatDisplayPhone(bare));
    out.insert(QStringLiteral("avatar"), avPath.isEmpty() ? QString() : fileUrl(avPath));
    out.insert(QStringLiteral("avatarPath"), avPath);
    out.insert(QStringLiteral("isRoom"), isRoom);
    out.insert(QStringLiteral("muted"), c.muted);
    out.insert(QStringLiteral("archived"), c.archived);
    out.insert(QStringLiteral("pinned"), c.pinned > 0);
    out.insert(QStringLiteral("presence"), c.presence);
    out.insert(QStringLiteral("statusText"), c.statusText);

    // Recent media (photos & videos) and total media count from history.
    QVariantList recentMedia;
    int mediaCount = 0;
    const auto lines = m_history.recent(bare, 300);
    for (qsizetype i = lines.size() - 1; i >= 0; --i) {
        const HistoryEntry &e = lines.at(i);
        if (e.kind != QLatin1String("file"))
            continue;
        bool isImage = false;
        bool isVideo = false;
        bool isDoc = false;
        if (e.url.startsWith(QLatin1String("wa-media:"))) {
            const QJsonObject obj = QJsonDocument::fromJson(e.url.mid(9).toUtf8()).object();
            const QString kind = obj.value(QStringLiteral("kind")).toString();
            isImage = (kind == QLatin1String("image"));
            isVideo = (kind == QLatin1String("video"));
            isDoc = (kind == QLatin1String("document"));
        } else {
            isImage = TextFormat::isImageName(e.filePath) || TextFormat::isImageName(e.body);
            const QString lower = (e.filePath.isEmpty() ? e.body : e.filePath).toLower();
            isVideo = !isImage && (lower.endsWith(QLatin1String(".mp4")) || lower.endsWith(QLatin1String(".mkv"))
                                   || lower.endsWith(QLatin1String(".webm")) || lower.endsWith(QLatin1String(".mov")));
            isDoc = !isImage && !isVideo;
        }
        if (!isImage && !isVideo && !isDoc)
            continue;
        ++mediaCount;
        if ((isImage || isVideo) && recentMedia.size() < 6) {
            QString local = (e.state == QLatin1String("done") && !e.filePath.isEmpty()
                             && QFileInfo::exists(e.filePath))
                                ? e.filePath
                                : QString();
            QString previewUrl;
            if (isImage && !local.isEmpty()) {
                previewUrl = fileUrl(local);
            } else if (e.url.startsWith(QLatin1String("wa-media:"))) {
                const QString hash = QString::fromLatin1(
                    QCryptographicHash::hash(e.url.toUtf8(), QCryptographicHash::Sha1).toHex());
                const QString crisp = QDir(m_dataDirectory).filePath("accounts/" + m_jid + "/previews/" + hash + "_thumb.jpg");
                const QString blur = QDir(m_dataDirectory).filePath("accounts/" + m_jid + "/previews/" + hash + ".jpg");
                if (isVideo && QFileInfo::exists(crisp))
                    previewUrl = fileUrl(crisp);
                else if (QFileInfo::exists(blur))
                    previewUrl = fileUrl(blur);
            } else if (!e.url.isEmpty()) {
                const QString cached = previewPath(e.url);
                if (QFileInfo::exists(cached))
                    previewUrl = fileUrl(cached);
            }
            recentMedia << QVariantMap{
                {QStringLiteral("messageId"), e.id},
                {QStringLiteral("preview"), previewUrl},
                {QStringLiteral("localPath"), local},
                {QStringLiteral("isVideo"), isVideo},
            };
        }
    }
    out.insert(QStringLiteral("mediaCount"), mediaCount);
    out.insert(QStringLiteral("recentMedia"), recentMedia);

    // Groups in common with this person.
    QVariantList commonGroups;
    if (!isRoom) {
        if (isWhatsApp()) {
            for (auto it = m_waGroupParticipants.cbegin(); it != m_waGroupParticipants.cend(); ++it) {
                if (it.value().contains(bare)) {
                    const QString gJid = it.key();
                    const QString gAv = m_avatars ? m_avatars->pathFor(gJid) : QString();
                    commonGroups << QVariantMap{
                        {QStringLiteral("jid"), gJid},
                        {QStringLiteral("name"), m_contacts.nameOf(gJid)},
                        {QStringLiteral("avatar"), gAv.isEmpty() ? QString() : fileUrl(gAv)},
                    };
                }
            }
        }
        QCollator collator;
        collator.setCaseSensitivity(Qt::CaseInsensitive);
        std::sort(commonGroups.begin(), commonGroups.end(), [&](const QVariant &a, const QVariant &b) {
            return collator.compare(a.toMap().value("name").toString(), b.toMap().value("name").toString()) < 0;
        });
    } else if (isWhatsApp()) {
        out.insert(QStringLiteral("participantCount"), m_waGroupParticipants.value(bare).size());
    }
    out.insert(QStringLiteral("commonGroups"), commonGroups);
    return out;
}

void Backend::toggleMute(const QString &jid) {
    const QString bare = normalizedJid(jid);
    if (bare.isEmpty())
        return;
    const bool next = !m_contacts.isMuted(bare);
    m_history.setMuted(bare, next);
    m_contacts.setMuted(bare, next);
}

void Backend::syncStickers() {
    if (!m_pubsub || !m_smileys || m_client->state() != QXmppClient::ConnectedState)
        return;
    m_pubsub->requestItems<StickerListPubSubItem>(m_jid, StickerPepNode).then(this, [this](auto result) {
        QSet<QString> remoteCids;
        if (const auto *items = std::get_if<QXmppPubSubManager::Items<StickerListPubSubItem>>(&result)) {
            for (const StickerListPubSubItem &item : items->items) {
                for (const SyncedSticker &s : item.stickers) {
                    if (s.cid.isEmpty())
                        continue;
                    remoteCids.insert(s.cid);
                    if (!s.url.isEmpty())
                        m_stickerUrls.insert(s.cid, s.url);
                    applyRemoteSticker(s.shortcut, s.cid, s.url, s.inlineData);
                }
            }
        }
        bool needsPublish = false;
        for (const SmileyStore::OwnEntry &entry : m_smileys->ownEntries()) {
            if (!remoteCids.contains(entry.cid)) {
                needsPublish = true;
                break;
            }
        }
        if (needsPublish)
            publishAllStickers();
    });
}

void Backend::publishAllStickers() {
    if (!m_pubsub || !m_smileys || m_client->state() != QXmppClient::ConnectedState)
        return;
    const QList<SmileyStore::OwnEntry> entries = m_smileys->ownEntries();

    // Se HTTP Upload estiver disponível, sobe primeiro as figurinhas que ainda não têm URL.
    if (m_uploads && serverUploadAvailable()) {
        bool startedUpload = false;
        for (const SmileyStore::OwnEntry &entry : entries) {
            if (m_stickerUrls.contains(entry.cid) || m_uploadingStickers.contains(entry.cid))
                continue;
            const QString path = m_smileys->pathOf(entry.cid);
            if (path.isEmpty() || !QFileInfo::exists(path))
                continue;
            m_uploadingStickers.insert(entry.cid);
            startedUpload = true;
            auto upload = m_uploads->uploadFile(QFileInfo(path));
            connect(upload.get(), &QXmppHttpUpload::finished, this,
                    [this, upload, cid = entry.cid](const QXmppHttpUpload::Result &result) {
                        m_uploadingStickers.remove(cid);
                        if (const auto *url = std::get_if<QUrl>(&result))
                            m_stickerUrls.insert(cid, url->toString());
                        else
                            m_stickerUrls.insert(cid, QString()); // fallback para inline se couber
                        if (m_uploadingStickers.isEmpty())
                            publishAllStickers();
                    });
        }
        if (startedUpload || !m_uploadingStickers.isEmpty())
            return;
    }

    StickerListPubSubItem item;
    item.setId(QStringLiteral("current"));
    qint64 inlineBudget = 160 * 1024;
    for (const SmileyStore::OwnEntry &entry : entries) {
        SyncedSticker s;
        s.shortcut = entry.shortcut;
        s.cid = entry.cid;
        s.url = m_stickerUrls.value(entry.cid);
        if (s.url.isEmpty()) {
            QString type;
            const QByteArray bytes = m_smileys->dataOf(entry.cid, &type);
            if (!bytes.isEmpty() && bytes.size() <= inlineBudget) {
                s.inlineData = bytes;
                inlineBudget -= bytes.size();
            } else {
                continue;
            }
        }
        item.stickers << s;
    }

    QXmppPubSubPublishOptions options;
    options.setAccessModel(QXmppPubSubNodeConfig::Allowlist);
    options.setPersistItems(true);
    m_pubsub->publishOwnPepItem(StickerPepNode, item, options).then(this, [this, item](auto result) {
        if (std::holds_alternative<QXmppError>(result))
            m_pubsub->publishOwnPepItem(StickerPepNode, item);
    });
}

void Backend::applyRemoteSticker(const QString &shortcut, const QString &cid,
                                 const QString &url, const QByteArray &inlineData) {
    if (!m_smileys || cid.isEmpty())
        return;
    if (!url.isEmpty())
        m_stickerUrls.insert(cid, url);
    if (m_smileys->isOwn(cid)) {
        m_smileys->addFromSync(shortcut, cid, {});
        return;
    }
    if (!inlineData.isEmpty()) {
        m_smileys->addFromSync(shortcut, cid, inlineData);
        return;
    }
    if (url.isEmpty() || m_downloadingStickers.contains(cid))
        return;
    m_downloadingStickers.insert(cid);
    QNetworkRequest request{QUrl(url)};
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    QNetworkReply *reply = m_network->get(request);
    connect(reply, &QNetworkReply::finished, this, [this, reply, shortcut, cid] {
        reply->deleteLater();
        m_downloadingStickers.remove(cid);
        if (reply->error() != QNetworkReply::NoError)
            return;
        const QByteArray data = reply->readAll();
        if (!data.isEmpty())
            m_smileys->addFromSync(shortcut, cid, data);
    });
}
