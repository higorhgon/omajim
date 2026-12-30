#include "backend.h"
#include "files.h"
#include "whatsappclient.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMimeDatabase>
#include <QStandardPaths>
#include <QUrl>
#include <QUuid>
#include <algorithm>

bool Backend::whatsappAvailable() const {
    return WhatsAppClient::isAvailable();
}

QString Backend::whatsAppDataDir() const {
    if (!m_jid.isEmpty()) {
        const QString saved = m_settings.value("waDir/" + m_jid).toString();
        if (!saved.isEmpty())
            return saved;
        return QDir(m_dataDirectory).filePath("accounts/" + m_jid + "/whatsapp");
    }
    return m_waPendingDir;
}

void Backend::ensureWhatsAppClient() {
    if (m_wa)
        return;
    m_wa = std::make_unique<WhatsAppClient>(this);
    connect(m_wa.get(), &WhatsAppClient::statusChanged, this, &Backend::handleWhatsAppStatus);
    connect(m_wa.get(), &WhatsAppClient::chatReceived, this, &Backend::handleWhatsAppChat);
    connect(m_wa.get(), &WhatsAppClient::contactReceived, this,
            [this](const QString &jid, const QString &name, bool isBook) {
                m_waContactQueue.append({jid, name, isBook});
                if (!m_waContactTimer) {
                    m_waContactTimer = new QTimer(this);
                    m_waContactTimer->setSingleShot(true);
                    m_waContactTimer->setInterval(60);
                    connect(m_waContactTimer, &QTimer::timeout, this, &Backend::flushWhatsAppContacts);
                }
                if (!m_waContactTimer->isActive())
                    m_waContactTimer->start();
            });
    connect(m_wa.get(), &WhatsAppClient::avatarReceived, this, &Backend::handleWhatsAppAvatar);
    connect(m_wa.get(), &WhatsAppClient::messageReceived, this, &Backend::handleWhatsAppMessage);
    connect(m_wa.get(), &WhatsAppClient::messageSent, this, &Backend::handleWhatsAppMessageSent);
    connect(m_wa.get(), &WhatsAppClient::messageFailed, this, &Backend::handleWhatsAppMessageFailed);
    connect(m_wa.get(), &WhatsAppClient::messageEdited, this, &Backend::handleWhatsAppMessageEdited);
    connect(m_wa.get(), &WhatsAppClient::messageRevoked, this, &Backend::handleWhatsAppMessageRevoked);
    connect(m_wa.get(), &WhatsAppClient::reactionReceived, this, &Backend::handleWhatsAppReaction);
    connect(m_wa.get(), &WhatsAppClient::receiptReceived, this, &Backend::handleWhatsAppReceipt);
    connect(m_wa.get(), &WhatsAppClient::typingReceived, this, &Backend::handleWhatsAppTyping);
    connect(m_wa.get(), &WhatsAppClient::presenceReceived, this, &Backend::handleWhatsAppPresence);
    connect(m_wa.get(), &WhatsAppClient::mediaDownloaded, this, &Backend::handleWhatsAppMediaDownloaded);
    connect(m_wa.get(), &WhatsAppClient::groupParticipantsReceived, this, &Backend::handleWhatsAppGroupParticipants);
    connect(m_wa.get(), &WhatsAppClient::chatStarted, this, &Backend::handleWhatsAppChatStarted);
    connect(m_wa.get(), &WhatsAppClient::historyBatchReceived, this, &Backend::handleWhatsAppHistoryBatch);
    connect(m_wa.get(), &WhatsAppClient::lidMappingReceived, this, &Backend::handleWhatsAppLidMapping);
    connect(m_wa.get(), &WhatsAppClient::previewReady, this, &Backend::handleWhatsAppPreviewReady);
    connect(m_wa.get(), &WhatsAppClient::voiceStateChanged, this, &Backend::handleWhatsAppVoiceState);
    connect(m_wa.get(), &WhatsAppClient::voiceAnalyzed, this, &Backend::handleWhatsAppVoiceAnalyzed);
    connect(m_wa.get(), &WhatsAppClient::chatFlagsChanged, this, &Backend::handleWhatsAppChatFlags);
    connect(m_wa.get(), &WhatsAppClient::chatActionFailed, this, &Backend::handleWhatsAppChatActionFailed);
    connect(m_wa.get(), &WhatsAppClient::pollVoteRawReceived, this, &Backend::handleWhatsAppPollVoteRaw);
    connect(m_wa.get(), &WhatsAppClient::pollVoteDecrypted, this, &Backend::handleWhatsAppPollVoteDecrypted);
    connect(m_wa.get(), &WhatsAppClient::pollVoted, this, &Backend::handleWhatsAppPollVoted);
    connect(m_wa.get(), &WhatsAppClient::eventResponseRawReceived, this, &Backend::handleWhatsAppEventResponseRaw);
    connect(m_wa.get(), &WhatsAppClient::eventResponseDecrypted, this, &Backend::handleWhatsAppEventResponseDecrypted);
    connect(m_wa.get(), &WhatsAppClient::eventResponded, this, &Backend::handleWhatsAppEventResponded);
    connect(m_wa.get(), &WhatsAppClient::eventCoverReceived, this, &Backend::handleWhatsAppEventCover);
}

void Backend::startWhatsAppPairing() {
    if (m_signedIn)
        return;
    dismissError();
    if (m_protocol != QLatin1String("whatsapp")) {
        m_protocol = QStringLiteral("whatsapp");
        m_contacts.setWhatsAppMode(true);
        emit protocolChanged();
    }
    if (m_wa)
        m_wa->stop();
    m_waQr.clear();
    m_waPairCode.clear();
    m_waState = QStringLiteral("starting");
    emit pairingChanged();

    if (m_waPendingDir.isEmpty()) {
        const QString id = QUuid::createUuid().toString(QUuid::WithoutBraces);
        m_waPendingDir = QDir(m_dataDirectory).filePath("accounts/_wa_" + id + "/whatsapp");
    }
    ensureWhatsAppClient();
    m_wa->start(m_waPendingDir);
}

void Backend::requestWhatsAppPairCode(const QString &phone) {
    QString digits;
    for (const QChar c : phone) {
        if (c.isDigit())
            digits.append(c);
    }
    if (digits.size() < 8) {
        setError(tr("Enter the full phone number with country code (digits only, e.g. 5511999999999)."));
        return;
    }
    if (!m_wa)
        startWhatsAppPairing();
    dismissError();
    m_waPairCode.clear();
    emit pairingChanged();
    m_wa->pairPhone(digits);
}

void Backend::cancelWhatsAppPairing() {
    if (m_signedIn)
        return;
    if (m_wa) {
        m_wa->stop();
        m_wa.reset();
    }
    if (!m_waPendingDir.isEmpty()) {
        QDir dir(m_waPendingDir);
        dir.cdUp();
        dir.removeRecursively();
        m_waPendingDir.clear();
    }
    m_waQr.clear();
    m_waPairCode.clear();
    m_waState.clear();
    if (m_protocol != QLatin1String("xmpp")) {
        m_protocol = QStringLiteral("xmpp");
        m_contacts.setWhatsAppMode(false);
        emit protocolChanged();
    }
    emit pairingChanged();
}

void Backend::openWhatsAppPhone(const QString &phone) {
    if (!isWhatsApp())
        return;
    QString digits;
    for (const QChar c : phone) {
        if (c.isDigit())
            digits.append(c);
    }
    if (digits.size() < 8) {
        setError(tr("Enter the full phone number with country code (e.g. +55 19 99999-9999)."));
        return;
    }
    if (!m_wa || m_waState != QLatin1String("connected")) {
        setError(tr("You're offline, so the number couldn't be checked."));
        return;
    }
    dismissError();
    m_wa->startChat(digits);
}

void Backend::requestAvatar(const QString &jid) {
    if (!isWhatsApp() || !m_avatars)
        return;
    const QString bare = normalizedJid(jid);
    if (bare.isEmpty())
        return;
    const QString cached = m_avatars->pathFor(bare);
    if (!cached.isEmpty()) {
        m_contacts.setAvatar(bare, cached);
        return;
    }
    if (!m_wa || m_waState != QLatin1String("connected") || m_waAvatarRequested.contains(bare))
        return;
    m_waAvatarRequested.insert(bare);
    fetchAvatar(bare);
}

void Backend::flushWhatsAppContacts() {
    if (m_waContactQueue.isEmpty())
        return;
    const auto batch = std::move(m_waContactQueue);
    m_waContactQueue.clear();
    m_history.beginBatch();
    m_contacts.beginBatch();
    for (const auto &c : batch)
        handleWhatsAppContact(c.jid, c.name, c.isBook);
    m_history.commitBatch();
    m_contacts.endBatch();
    if (m_rooms.contains(m_currentChat))
        m_messages.refreshSenders();
}

void Backend::drainWhatsAppHistory() {
    if (m_waHistoryQueue.isEmpty())
        return;
    constexpr qsizetype Slice = 250;
    const qsizetype count = std::min<qsizetype>(Slice, m_waHistoryQueue.size());
    m_history.beginBatch();
    m_contacts.beginBatch();
    for (qsizetype i = 0; i < count; ++i)
        handleWhatsAppMessage(m_waHistoryQueue.at(i).toMap());
    m_waHistoryQueue.erase(m_waHistoryQueue.begin(), m_waHistoryQueue.begin() + count);
    m_history.commitBatch();
    m_contacts.endBatch();
    if (!m_waHistoryQueue.isEmpty()) {
        if (m_waHistoryTimer)
            m_waHistoryTimer->start();
    } else if (m_reloadCurrentChat && !m_currentChat.isEmpty()) {
        m_reloadCurrentChat = false;
        m_messages.reset(m_history.recent(m_currentChat, 200));
        for (const HistoryEntry &entry : m_messages.entries()) {
            ensurePreview(entry);
            decorate(entry);
        }
    }
}

void Backend::handleWhatsAppLidMapping(const QString &lid, const QString &pn) {
    const QString bareLid = normalizedJid(lid);
    const QString barePn = normalizedJid(pn);
    if (bareLid.isEmpty() || barePn.isEmpty())
        return;
    if (m_waLidToPn.value(bareLid) == barePn)
        return;
    m_waLidToPn.insert(bareLid, barePn);
    for (auto it = m_rooms.cbegin(); it != m_rooms.cend(); ++it) {
        if (!m_contacts.contains(it.key()))
            continue;
        if (m_contacts.contact(it.key()).lastMessage.contains(QLatin1Char('@'))) {
            const HistoryEntry last = m_history.lastLine(it.key());
            if (last.id != 0 && last.sender == bareLid)
                m_contacts.setActivity(it.key(), last.stamp, previewOf(last), last.outgoing);
        }
    }
    if (m_rooms.contains(m_currentChat))
        m_messages.refreshSenders();
}

void Backend::handleWhatsAppHistoryBatch(const QVariantList &contacts, const QVariantList &chats,
                                         const QVariantList &messages) {
    m_history.beginBatch();
    m_contacts.beginBatch();
    for (const QVariant &v : contacts) {
        const QVariantMap c = v.toMap();
        handleWhatsAppContact(c.value(QStringLiteral("jid")).toString(),
                              c.value(QStringLiteral("name")).toString(),
                              c.value(QStringLiteral("is_book")).toBool());
    }
    for (const QVariant &v : chats) {
        const QVariantMap c = v.toMap();
        const QString jid = c.value(QStringLiteral("jid")).toString();
        handleWhatsAppChat(jid,
                           c.value(QStringLiteral("name")).toString(),
                           c.value(QStringLiteral("is_group")).toBool(),
                           c.value(QStringLiteral("last_activity")).toLongLong(),
                           c.value(QStringLiteral("unread")).toInt());
        const int muted = c.contains(QStringLiteral("muted"))
            ? (c.value(QStringLiteral("muted")).toBool() ? 1 : 0) : -1;
        // A history sync can be older than the app state's changes, which
        // also bring the unarchiving and unpinning: from it, only the flags
        // that are set.
        const int archived = c.value(QStringLiteral("archived")).toBool() ? 1 : -1;
        const qint64 pinnedAt = c.value(QStringLiteral("pinned")).toLongLong();
        handleWhatsAppChatFlags(jid, muted, archived, pinnedAt > 0 ? pinnedAt : -1);
    }
    m_history.commitBatch();
    m_contacts.endBatch();

    if (!messages.isEmpty()) {
        m_waHistoryQueue.append(messages);
        if (!m_waHistoryTimer) {
            m_waHistoryTimer = new QTimer(this);
            m_waHistoryTimer->setSingleShot(true);
            m_waHistoryTimer->setInterval(0);
            connect(m_waHistoryTimer, &QTimer::timeout, this, &Backend::drainWhatsAppHistory);
        }
        if (!m_waHistoryTimer->isActive())
            m_waHistoryTimer->start();
    }
}

void Backend::handleWhatsAppChatStarted(const QString &phone, const QString &jid, const QString &error) {
    Q_UNUSED(phone);
    if (!error.isEmpty() || jid.isEmpty()) {
        setError(error.isEmpty() ? tr("This number is not registered on WhatsApp.") : error);
        return;
    }
    const QString bare = normalizedJid(jid);
    if (!m_contacts.contains(bare))
        m_contacts.upsert(bare, {});
    openChat(bare);
}

void Backend::handleWhatsAppStatus(const QString &state, const QString &qr, const QString &pairCode,
                                   const QString &ownJid, const QString &ownName, const QString &error) {
    const QString prevState = m_waState;
    m_waState = state;
    m_waQr = qr;
    m_waPairCode = pairCode;
    emit pairingChanged();

    if (!error.isEmpty())
        setError(error);

    if (!ownName.isEmpty()) {
        if (ownName != m_ownNickname) {
            m_ownNickname = ownName;
            if (!m_jid.isEmpty())
                m_settings.setValue("nickname/" + m_jid, m_ownNickname);
            emit ownNicknameChanged();
        }
    }

    if (state == QLatin1String("connected")) {
        dismissError();
        if (m_jid.isEmpty() && !ownJid.isEmpty()) {
            m_jid = normalizedJid(ownJid);
            m_protocol = QStringLiteral("whatsapp");
            m_contacts.setWhatsAppMode(true);
            m_settings.setValue("protocols/" + m_jid, m_protocol);
            if (!m_waPendingDir.isEmpty())
                m_settings.setValue("waDir/" + m_jid, m_waPendingDir);
            if (!m_ownNickname.isEmpty())
                m_settings.setValue("nickname/" + m_jid, m_ownNickname);
            m_settings.sync();
            emit protocolChanged();
            openHistory();
            setSignedIn(true);
        } else if (!m_signedIn && !m_jid.isEmpty()) {
            openHistory();
            setSignedIn(true);
        }
        if (m_history.isOpen() && !m_jid.isEmpty() && !m_ownNickname.isEmpty())
            m_history.renameSender(m_jid, m_ownNickname);
        if (m_wa && m_status != QLatin1String("offline"))
            m_wa->setPresence(m_status == QLatin1String("online") || m_status == QLatin1String("chat"));
        if (m_avatars && !m_jid.isEmpty() && m_avatars->pathFor(m_jid).isEmpty())
            fetchAvatar(m_jid);
        if (m_avatars) {
            for (const QString &peer : m_history.openChats()) {
                if (m_avatars->pathFor(peer).isEmpty())
                    fetchAvatar(peer);
            }
        }
        if (!m_currentChat.isEmpty()) {
            for (const HistoryEntry &entry : m_messages.entries())
                ensurePreview(entry);
        }
        emit uploadSupportChanged();
    } else if (state == QLatin1String("logged_out")) {
        if (m_signedIn) {
            setError(tr("WhatsApp was unlinked from your phone."));
            setSignedIn(false);
        }
    }

    if (prevState != m_waState)
        emit connectionStateChanged();
}

void Backend::handleWhatsAppChat(const QString &jid, const QString &name, bool isGroup,
                                 qint64 lastActivity, int unread) {
    const QString bare = normalizedJid(jid);
    if (bare.isEmpty())
        return;
    m_knownContacts.insert(bare);
    const QString existingName = m_contacts.contains(bare) ? m_contacts.contact(bare).name : QString();
    const QString chosenName = !name.isEmpty() ? name : existingName;
    if (isGroup) {
        if (!m_rooms.contains(bare)) {
            Room room;
            room.name = chosenName;
            m_rooms.insert(bare, room);
        } else if (!chosenName.isEmpty()) {
            m_rooms[bare].name = chosenName;
        }
        m_contacts.upsertRoom(bare, chosenName);
    } else if (!m_contacts.contains(bare) || !name.isEmpty()) {
        m_contacts.upsert(bare, chosenName);
    }
    if (!chosenName.isEmpty()) {
        RosterRow row;
        row.jid = bare;
        row.name = chosenName;
        m_history.upsertRosterRow({}, row);
    }
    if (m_avatars) {
        const QString cached = m_avatars->pathFor(bare);
        if (!cached.isEmpty())
            m_contacts.setAvatar(bare, cached);
        else
            fetchAvatar(bare);
    }
    const HistoryEntry last = m_history.lastLine(bare);
    if (last.id != 0) {
        const QDateTime stamp = lastActivity > 0
            ? QDateTime::fromSecsSinceEpoch(lastActivity, QTimeZone::utc())
            : QDateTime();
        const QDateTime best = (stamp.isValid() && stamp > last.stamp) ? stamp : last.stamp;
        m_contacts.setActivity(bare, best, previewOf(last), last.outgoing);
        m_history.setChatOpen(bare, true);
    } else {
        m_history.setChatOpen(bare, false);
        m_contacts.setOpen(bare, false);
    }
    if (unread > 0 && last.id != 0 && !last.outgoing && lastActivity > 0
        && (bare != m_currentChat || !m_windowActive)) {
        m_contacts.setUnread(bare, unread);
        m_history.setUnread(bare, unread);
    }
}

void Backend::handleWhatsAppChatFlags(const QString &chat, int muted, int archived, qint64 pinned) {
    if (muted < 0 && archived < 0 && pinned < 0)
        return;
    QString bare = normalizedJid(chat);
    if (bare.isEmpty())
        return;
    if (bare.endsWith(QLatin1String("@lid")) && m_waLidToPn.contains(bare))
        bare = m_waLidToPn.value(bare);

    QStringList peers{bare};
    if (bare.endsWith(QLatin1String("@s.whatsapp.net"))) {
        const QString user = bare.left(bare.indexOf(QLatin1Char('@')));
        if (user.startsWith(QLatin1String("55"))) {
            QString sibling;
            if (user.size() == 13 && user.at(4) == QLatin1Char('9'))
                sibling = user.left(4) + user.mid(5) + QStringLiteral("@s.whatsapp.net");
            else if (user.size() == 12)
                sibling = user.left(4) + QLatin1Char('9') + user.mid(4) + QStringLiteral("@s.whatsapp.net");
            if (!sibling.isEmpty() && !peers.contains(sibling))
                peers << sibling;
        }
    }

    for (const QString &peer : peers) {
        if (!m_contacts.contains(peer) && peer != bare)
            continue;
        // Known before its first line, to keep the flags until it comes.
        if (archived >= 0 || pinned >= 0)
            m_contacts.ensure(peer);
        if (muted >= 0) {
            const bool isMuted = (muted == 1);
            m_history.setMuted(peer, isMuted);
            m_contacts.setMuted(peer, isMuted);
        }
        // Archived, it stays out of the list of conversations, new
        // messages or not, in the Archived list (when it has any line).
        if (archived >= 0) {
            m_history.setArchived(peer, archived == 1);
            m_contacts.setArchived(peer, archived == 1);
            if (archived == 1 && !m_contacts.isOpen(peer) && m_history.lastLine(peer).id != 0)
                openConversation(peer);
        }
        if (pinned >= 0) {
            m_history.setPinned(peer, pinned);
            m_contacts.setPinned(peer, pinned);
        }
    }
}

void Backend::setChatArchived(const QString &jid, bool archived) {
    const QString bare = normalizedJid(jid);
    if (!isWhatsApp() || !m_wa || bare.isEmpty() || m_contacts.isArchived(bare) == archived)
        return;
    // As the phone does: an archived conversation isn't pinned.
    if (archived && m_contacts.isPinned(bare)) {
        m_wa->setChatPinned(bare, false);
        handleWhatsAppChatFlags(bare, -1, -1, 0);
    }
    m_wa->setChatArchived(bare, archived);
    handleWhatsAppChatFlags(bare, -1, archived ? 1 : 0, -1);
}

void Backend::setChatPinned(const QString &jid, bool pinned) {
    const QString bare = normalizedJid(jid);
    if (!isWhatsApp() || !m_wa || bare.isEmpty() || m_contacts.isPinned(bare) == pinned)
        return;
    if (pinned && m_contacts.pinnedCount() >= MaxPinnedChats) {
        setError(tr("You can pin up to %1 conversations.").arg(MaxPinnedChats));
        return;
    }
    // A pinned conversation is back among the others.
    if (pinned && m_contacts.isArchived(bare)) {
        m_wa->setChatArchived(bare, false);
        handleWhatsAppChatFlags(bare, -1, 0, -1);
    }
    m_wa->setChatPinned(bare, pinned);
    handleWhatsAppChatFlags(bare, -1, -1, pinned ? QDateTime::currentSecsSinceEpoch() : 0);
}

// What didn't reach WhatsApp goes back to how it was, with a word why.
void Backend::handleWhatsAppChatActionFailed(const QString &chat, const QString &action, bool value,
                                             const QString &error) {
    if (action == QLatin1String("revoke")) {
        setError(tr("Couldn't delete the message for everyone: %1").arg(error));
    } else if (action == QLatin1String("archive")) {
        handleWhatsAppChatFlags(chat, -1, value ? 0 : 1, -1);
        setError((value ? tr("Couldn't archive the conversation: %1") : tr("Couldn't unarchive the conversation: %1"))
                     .arg(error));
    } else {
        handleWhatsAppChatFlags(chat, -1, -1, value ? 0 : QDateTime::currentSecsSinceEpoch());
        setError((value ? tr("Couldn't pin the conversation: %1") : tr("Couldn't unpin the conversation: %1"))
                     .arg(error));
    }
}

void Backend::handleWhatsAppContact(const QString &jid, const QString &name, bool isBook) {
    const QString bare = normalizedJid(jid);
    if (bare.isEmpty() || name.isEmpty())
        return;
    // Ignore masked phone placeholders like "+55········17" (starts with '+' and has no letters).
    bool hasLetter = false;
    for (const QChar c : name) {
        if (c.isLetter()) {
            hasLetter = true;
            break;
        }
    }
    if (!hasLetter && (name.startsWith(QLatin1Char('+'))
                       || name.contains(QChar(0x00B7))
                       || name.contains(QChar(0x2022))
                       || name.contains(QChar(0x2027))
                       || name.contains(QChar(0x2219))))
        return;
    auto applyTo = [&](const QString &targetJid) {
        m_knownContacts.insert(targetJid);
        // Address-book names always win; pushnames only fill in when we have no name yet.
        const QString existing = m_contacts.contains(targetJid) ? m_contacts.contact(targetJid).name : QString();
        if (!isBook && !existing.isEmpty() && !existing.startsWith(QLatin1Char('~')))
            return;
        if (!isBook && !existing.isEmpty())
            return;
        if (targetJid.endsWith(QLatin1String("@g.us")) || m_rooms.contains(targetJid)) {
            m_rooms[targetJid].name = name;
            m_contacts.upsertRoom(targetJid, name);
        } else {
            m_contacts.upsert(targetJid, name);
        }
        if (m_avatars) {
            const QString cached = m_avatars->pathFor(targetJid);
            if (!cached.isEmpty())
                m_contacts.setAvatar(targetJid, cached);
        }
        RosterRow row;
        row.jid = targetJid;
        row.name = name;
        m_history.upsertRosterRow({}, row);
        if (targetJid == m_currentChat)
            emit currentChatChanged();
    };
    applyTo(bare);
    // Also apply address-book name to Brazilian 8/9-digit sibling JID if already present.
    if (isBook && bare.endsWith(QLatin1String("@s.whatsapp.net"))) {
        const QString user = bare.left(bare.indexOf(QLatin1Char('@')));
        if (user.startsWith(QLatin1String("55"))) {
            QString sibling;
            if (user.size() == 13 && user.at(4) == QLatin1Char('9'))
                sibling = user.left(4) + user.mid(5) + QStringLiteral("@s.whatsapp.net");
            else if (user.size() == 12)
                sibling = user.left(4) + QLatin1Char('9') + user.mid(4) + QStringLiteral("@s.whatsapp.net");
            if (!sibling.isEmpty() && m_contacts.contains(sibling))
                applyTo(sibling);
        }
    }
}

void Backend::handleWhatsAppAvatar(const QString &jid, const QString &path) {
    const QString bare = normalizedJid(jid);
    m_fetchingAvatars.remove(bare);
    if (bare.isEmpty() || path.isEmpty() || !m_avatars)
        return;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return;
    const QByteArray data = file.readAll();
    file.close();
    QFile::remove(path);
    const QString hash = m_avatars->save(data);
    if (hash.isEmpty())
        return;
    m_avatars->assign(bare, hash);
    if (bare == m_jid)
        emit ownAvatarChanged();
    m_contacts.setAvatar(bare, m_avatars->pathFor(bare));
    if (bare == m_currentChat)
        emit currentChatChanged();
    if (m_rooms.contains(m_currentChat) && m_waGroupParticipants.value(m_currentChat).contains(bare))
        emit participantsChanged();
}

void Backend::handleWhatsAppMessage(const QVariantMap &msg) {
    const QString chat = normalizedJid(msg.value(QStringLiteral("chat")).toString());
    const QString id = msg.value(QStringLiteral("id")).toString();
    if (chat.isEmpty() || id.isEmpty())
        return;

    const bool isGroup = msg.value(QStringLiteral("is_group")).toBool();
    const bool outgoing = msg.value(QStringLiteral("outgoing")).toBool();
    const bool isHistory = msg.value(QStringLiteral("history")).toBool();
    const QString sender = normalizedJid(msg.value(QStringLiteral("sender")).toString());
    const QString senderName = msg.value(QStringLiteral("sender_name")).toString();
    const QString body = msg.value(QStringLiteral("body")).toString();
    const qint64 stampSec = msg.value(QStringLiteral("stamp")).toLongLong();
    const QString replyId = msg.value(QStringLiteral("reply_id")).toString();
    const QVariantMap media = msg.value(QStringLiteral("media")).toMap();
    const QString cardJson = msg.value(QStringLiteral("card_json")).toString();

    // The card the sender's phone made for the link, kept as ours would be,
    // under the link as the conversation finds it in the text.
    const QVariantMap link = msg.value(QStringLiteral("link")).toMap();
    const QString linked = link.isEmpty() || !media.isEmpty() ? QString() : LinkPreview::firstWebLink(body);
    if (!linked.isEmpty() && !QFileInfo::exists(linkPreviewBase(linked) + QStringLiteral(".json"))) {
        LinkPreview::Info info;
        info.url = linked;
        info.title = link.value(QStringLiteral("title")).toString().simplified();
        info.description = link.value(QStringLiteral("description")).toString().simplified();
        info.site = QUrl(linked).host();
        if (info.site.startsWith(QLatin1String("www.")))
            info.site = info.site.mid(4);
        QImage thumbnail;
        thumbnail.loadFromData(QByteArray::fromBase64(link.value(QStringLiteral("thumbnail")).toString().toLatin1()));
        saveLinkPreview(linked, info, thumbnail);
    }

    m_knownContacts.insert(chat);
    if (isGroup) {
        if (!m_rooms.contains(chat)) {
            Room room;
            m_rooms.insert(chat, room);
            m_contacts.upsertRoom(chat, {});
        }
    } else if (!m_contacts.contains(chat)) {
        m_contacts.upsert(chat, {});
    }
    if (!isGroup && !outgoing && !senderName.isEmpty())
        handleWhatsAppContact(chat, QStringLiteral("~") + senderName, false);

    // Live location updates: absorb follow-up positions (or masked phone-only
    // placeholders) into the sender's active live-location card in place so the
    // conversation doesn't spawn duplicate bubbles.
    if (!isHistory) {
        const qint64 nowSec = stampSec > 0 ? stampSec : QDateTime::currentSecsSinceEpoch();
        constexpr qint64 LiveLocationLimit = 8 * 60 * 60;
        constexpr qint64 LiveLocationGap = 15 * 60;
        auto matchesLiveSender = [&](const HistoryEntry &e) {
            if (e.outgoing != outgoing)
                return false;
            if (isGroup && !outgoing)
                return e.sender == sender;
            return true;
        };

        if (!cardJson.isEmpty() && cardJson.contains(QLatin1String("\"type\":\"live_location\""))) {
            const QJsonObject incomingCard = QJsonDocument::fromJson(cardJson.toUtf8()).object();
            const QString refId = incomingCard.value(QStringLiteral("ref_id")).toString();
            const QList<HistoryEntry> rec = m_history.recent(chat, 30);
            for (int i = rec.size() - 1; i >= 0; --i) {
                const HistoryEntry &cand = rec.at(i);
                if (!cand.url.startsWith(QLatin1String("wa-card:"))
                    || !cand.url.contains(QLatin1String("\"type\":\"live_location\""))
                    || !matchesLiveSender(cand))
                    continue;
                QJsonObject oldObj = QJsonDocument::fromJson(cand.url.mid(8).toUtf8()).object();
                const bool ended = oldObj.value(QStringLiteral("ended")).toBool();
                const qint64 startedAt = cand.stamp.toSecsSinceEpoch();
                const qint64 lastUpd = oldObj.value(QStringLiteral("updated")).toInteger(startedAt);
                const bool explicitRef = (!refId.isEmpty() && cand.xmppId == refId) || cand.xmppId == id;
                const bool recentActive = !ended
                    && (nowSec - startedAt <= LiveLocationLimit)
                    && (nowSec - lastUpd <= LiveLocationGap);
                if (explicitRef || recentActive) {
                    oldObj.insert(QStringLiteral("lat"), incomingCard.value(QStringLiteral("lat")));
                    oldObj.insert(QStringLiteral("lon"), incomingCard.value(QStringLiteral("lon")));
                    if (incomingCard.contains(QStringLiteral("accuracy")))
                        oldObj.insert(QStringLiteral("accuracy"), incomingCard.value(QStringLiteral("accuracy")));
                    if (incomingCard.contains(QStringLiteral("speed")))
                        oldObj.insert(QStringLiteral("speed"), incomingCard.value(QStringLiteral("speed")));
                    if (incomingCard.contains(QStringLiteral("sequence")))
                        oldObj.insert(QStringLiteral("sequence"), incomingCard.value(QStringLiteral("sequence")));
                    if (incomingCard.contains(QStringLiteral("caption")))
                        oldObj.insert(QStringLiteral("caption"), incomingCard.value(QStringLiteral("caption")));
                    if (incomingCard.contains(QStringLiteral("thumbnail")))
                        oldObj.insert(QStringLiteral("thumbnail"), incomingCard.value(QStringLiteral("thumbnail")));
                    oldObj.insert(QStringLiteral("updated"), nowSec);
                    oldObj.insert(QStringLiteral("newer_on_phone"), false);
                    const QString newUrl = QStringLiteral("wa-card:")
                        + QString::fromUtf8(QJsonDocument(oldObj).toJson(QJsonDocument::Compact));
                    m_history.setLink(cand.id, newUrl, cand.xmppId);
                    if (chat == m_currentChat) {
                        m_messages.setLink(cand.id, newUrl, cand.xmppId);
                        HistoryEntry updated = cand;
                        updated.url = newUrl;
                        ensurePreview(updated);
                    }
                    return;
                }
            }
        } else if (body == QLatin1String("[Mensagem disponível apenas no celular]")) {
            const QList<HistoryEntry> rec = m_history.recent(chat, 30);
            for (int i = rec.size() - 1; i >= 0; --i) {
                const HistoryEntry &cand = rec.at(i);
                if (!cand.url.startsWith(QLatin1String("wa-card:"))
                    || !cand.url.contains(QLatin1String("\"type\":\"live_location\""))
                    || !matchesLiveSender(cand))
                    continue;
                QJsonObject oldObj = QJsonDocument::fromJson(cand.url.mid(8).toUtf8()).object();
                const qint64 startedAt = cand.stamp.toSecsSinceEpoch();
                const qint64 lastUpd = oldObj.value(QStringLiteral("updated")).toInteger(startedAt);
                if (!oldObj.value(QStringLiteral("ended")).toBool()
                    && (nowSec - startedAt <= LiveLocationLimit)
                    && lastUpd <= nowSec) {
                    if (!oldObj.value(QStringLiteral("newer_on_phone")).toBool()) {
                        oldObj.insert(QStringLiteral("newer_on_phone"), true);
                        const QString newUrl = QStringLiteral("wa-card:")
                            + QString::fromUtf8(QJsonDocument(oldObj).toJson(QJsonDocument::Compact));
                        m_history.setLink(cand.id, newUrl, cand.xmppId);
                        if (chat == m_currentChat)
                            m_messages.setLink(cand.id, newUrl, cand.xmppId);
                    }
                    return;
                }
            }
        }
    }

    QString targetChat = chat;
    HistoryEntry existing = m_history.findByAnyId(chat, id);
    if (existing.id == 0 && chat.endsWith(QLatin1String("@s.whatsapp.net"))) {
        const QString user = chat.left(chat.indexOf(QLatin1Char('@')));
        if (user.startsWith(QLatin1String("55"))) {
            QString sibling;
            if (user.size() == 13 && user.at(4) == QLatin1Char('9'))
                sibling = user.left(4) + user.mid(5) + QStringLiteral("@s.whatsapp.net");
            else if (user.size() == 12)
                sibling = user.left(4) + QLatin1Char('9') + user.mid(4) + QStringLiteral("@s.whatsapp.net");
            if (!sibling.isEmpty()) {
                const HistoryEntry sibEntry = m_history.findByAnyId(sibling, id);
                if (sibEntry.id != 0) {
                    existing = sibEntry;
                    targetChat = sibling;
                }
            }
        }
    }

    if (existing.id != 0 || m_history.contains(chat, id, id, body)) {
        // If we previously stored a temporary "waiting" undecryptable placeholder
        // and the real decrypted message has now arrived, replace it in place.
        if (existing.id != 0
            && existing.url == QLatin1String("wa-card:{\"type\":\"waiting\"}")
            && !cardJson.contains(QLatin1String("\"type\":\"waiting\""))) {
            const QString newUrl = !media.isEmpty()
                ? QStringLiteral("wa-media:") + media.value(QStringLiteral("media_json")).toString()
                : (!cardJson.isEmpty() ? QStringLiteral("wa-card:") + cardJson : QString());
            if (media.isEmpty()) {
                m_history.revoke(existing.id, targetChat, id, body, newUrl);
                if (targetChat == m_currentChat) {
                    m_messages.revoke(existing.id, body, newUrl);
                    HistoryEntry updated = existing;
                    updated.body = body;
                    updated.url = newUrl;
                    ensurePreview(updated);
                }
                const HistoryEntry last = m_history.lastLine(targetChat);
                if (last.id == existing.id)
                    m_contacts.setActivity(targetChat, last.stamp, previewOf(last), last.outgoing);
                return;
            }
        }
        const bool upgradeSender = isGroup && !outgoing && sender.contains(QLatin1Char('@'));
        const QString mediaJson = media.value(QStringLiteral("media_json")).toString();
        const bool upgradeMedia = !media.isEmpty()
            && (mediaJson.contains(QLatin1String("\"thumbnail\""))
                || mediaJson.contains(QLatin1String("\"waveform\""))
                || mediaJson.contains(QLatin1String("\"seconds\"")));
        const bool upgradeCard = !cardJson.isEmpty();
        if (upgradeSender || upgradeMedia || upgradeCard) {
            if (existing.id == 0)
                existing = m_history.findByAnyId(chat, id);
            if (existing.id != 0) {
                if (upgradeSender && !existing.sender.contains(QLatin1Char('@'))) {
                    m_history.setSender(existing.id, sender);
                    if (targetChat == m_currentChat)
                        m_reloadCurrentChat = true;
                }
                const bool needsMedia = upgradeMedia
                    && ((mediaJson.contains(QLatin1String("\"thumbnail\"")) && !existing.url.contains(QLatin1String("\"thumbnail\"")))
                        || (mediaJson.contains(QLatin1String("\"waveform\"")) && !existing.url.contains(QLatin1String("\"waveform\"")))
                        || (mediaJson.contains(QLatin1String("\"seconds\"")) && !existing.url.contains(QLatin1String("\"seconds\""))));
                if (needsMedia) {
                    const QString newUrl = QStringLiteral("wa-media:") + mediaJson;
                    m_history.setLink(existing.id, newUrl, id);
                    if (targetChat == m_currentChat) {
                        m_messages.setLink(existing.id, newUrl, id);
                        HistoryEntry updated = existing;
                        updated.url = newUrl;
                        ensurePreview(updated);
                    }
                } else if (upgradeCard) {
                    if (cardJson.contains(QLatin1String("\"type\":\"revoked\""))) {
                        handleWhatsAppMessageRevoked(targetChat, id);
                        return;
                    }
                    if (cardJson.contains(QLatin1String("\"type\":\"view_once\""))
                        && existing.kind == QLatin1String("file")) {
                        const QString voUrl = QStringLiteral("wa-card:") + cardJson;
                        m_history.revoke(existing.id, targetChat, existing.xmppId, body, voUrl);
                        if (targetChat == m_currentChat)
                            m_messages.revoke(existing.id, body, voUrl);
                        return;
                    }
                    QString newUrl;
                    if (!existing.url.startsWith(QLatin1String("wa-card:"))) {
                        newUrl = QStringLiteral("wa-card:") + cardJson;
                    } else {
                        // Merge secret or votes if the incoming card has more data.
                        QJsonObject oldObj = QJsonDocument::fromJson(existing.url.mid(8).toUtf8()).object();
                        const QJsonObject incObj = QJsonDocument::fromJson(cardJson.toUtf8()).object();
                        const QString oldType = oldObj.value(QStringLiteral("type")).toString();
                        const QString incType = incObj.value(QStringLiteral("type")).toString();
                        bool changed = false;
                        if ((oldType == QLatin1String("unsupported") || oldType == QLatin1String("waiting"))
                            && incType != oldType && !incType.isEmpty()) {
                            newUrl = QStringLiteral("wa-card:") + cardJson;
                        } else if (oldType == QLatin1String("poll")) {
                            if (oldObj.value(QStringLiteral("secret")).toString().isEmpty()
                                && !incObj.value(QStringLiteral("secret")).toString().isEmpty()) {
                                oldObj.insert(QStringLiteral("secret"), incObj.value(QStringLiteral("secret")));
                                changed = true;
                            }
                            if (oldObj.value(QStringLiteral("creator")).toString().isEmpty()
                                && !incObj.value(QStringLiteral("creator")).toString().isEmpty()) {
                                oldObj.insert(QStringLiteral("creator"), incObj.value(QStringLiteral("creator")));
                                changed = true;
                            }
                            QJsonObject votes = oldObj.value(QStringLiteral("votes")).toObject();
                            const QJsonObject incVotes = incObj.value(QStringLiteral("votes")).toObject();
                            for (auto it = incVotes.constBegin(); it != incVotes.constEnd(); ++it) {
                                if (votes.value(it.key()) != it.value()) {
                                    votes.insert(it.key(), it.value());
                                    changed = true;
                                }
                            }
                            if (changed) {
                                oldObj.insert(QStringLiteral("votes"), votes);
                                newUrl = QStringLiteral("wa-card:")
                                    + QString::fromUtf8(QJsonDocument(oldObj).toJson(QJsonDocument::Compact));
                            }
                        } else if (oldType == QLatin1String("event") && incType == QLatin1String("event")) {
                            if (incObj.value(QStringLiteral("invite")).toBool()
                                && !oldObj.value(QStringLiteral("invite")).toBool()) {
                                oldObj.insert(QStringLiteral("invite"), true);
                                changed = true;
                            }
                            if (oldObj.value(QStringLiteral("secret")).toString().isEmpty()
                                && !incObj.value(QStringLiteral("secret")).toString().isEmpty()) {
                                oldObj.insert(QStringLiteral("secret"), incObj.value(QStringLiteral("secret")));
                                changed = true;
                            }
                            if (oldObj.value(QStringLiteral("creator")).toString().isEmpty()
                                && !incObj.value(QStringLiteral("creator")).toString().isEmpty()) {
                                oldObj.insert(QStringLiteral("creator"), incObj.value(QStringLiteral("creator")));
                                changed = true;
                            }
                            if (incObj.value(QStringLiteral("canceled")).toBool()
                                && !oldObj.value(QStringLiteral("canceled")).toBool()) {
                                oldObj.insert(QStringLiteral("canceled"), true);
                                changed = true;
                            }
                            QJsonObject resps = oldObj.value(QStringLiteral("responses")).toObject();
                            const QJsonObject incResps = incObj.value(QStringLiteral("responses")).toObject();
                            for (auto it = incResps.constBegin(); it != incResps.constEnd(); ++it) {
                                if (resps.value(it.key()) != it.value()) {
                                    resps.insert(it.key(), it.value());
                                    changed = true;
                                }
                            }
                            if (changed) {
                                oldObj.insert(QStringLiteral("responses"), resps);
                                newUrl = QStringLiteral("wa-card:")
                                    + QString::fromUtf8(QJsonDocument(oldObj).toJson(QJsonDocument::Compact));
                            }
                        }
                    }
                    if (!newUrl.isEmpty()) {
                        m_history.setLink(existing.id, newUrl, id);
                        if (targetChat == m_currentChat) {
                            m_messages.setLink(existing.id, newUrl, id);
                            HistoryEntry updated = existing;
                            updated.url = newUrl;
                            ensurePreview(updated);
                        }
                    }
                }
            }
        }
        return;
    }

    HistoryEntry entry;
    entry.peer = chat;
    entry.outgoing = outgoing;
    entry.xmppId = id;
    entry.archiveId = id;
    entry.stamp = stampSec > 0
        ? QDateTime::fromSecsSinceEpoch(stampSec, QTimeZone::utc())
        : (isHistory ? QDateTime::fromSecsSinceEpoch(1, QTimeZone::utc())
                     : QDateTime::currentDateTimeUtc());
    entry.replyId = replyId;
    entry.sendState = outgoing ? HistoryEntry::Sent : HistoryEntry::Delivered;

    if (isGroup) {
        if (outgoing) {
            entry.sender = m_jid;
        } else {
            if (!sender.isEmpty() && !senderName.isEmpty())
                handleWhatsAppContact(sender, QStringLiteral("~") + senderName, false);
            entry.sender = sender;
        }
    }

    if (!media.isEmpty()) {
        entry.kind = QStringLiteral("file");
        const QString filename = media.value(QStringLiteral("filename")).toString();
        entry.body = body.isEmpty() ? filename : body;
        entry.fileSize = media.value(QStringLiteral("size")).toLongLong();
        // Store the WhatsApp media download descriptor in url with a custom scheme
        // so History persists it cleanly and downloadWhatsAppFile can decrypt it later.
        entry.url = QStringLiteral("wa-media:") + media.value(QStringLiteral("media_json")).toString();
        entry.state = QStringLiteral("remote");
    } else {
        entry.kind = QStringLiteral("text");
        entry.body = body;
        if (!cardJson.isEmpty())
            entry.url = QStringLiteral("wa-card:") + cardJson;
    }

    const Delivery delivery = isHistory ? Delivery::ArchivedSilently : Delivery::Live;
    addEntry(entry, delivery);

    // A live message arriving with history=true (e.g. already read on phone)
    // sets m_reloadCurrentChat instead of appending directly; when not inside
    // a history batch drain, reload the open chat immediately so it appears.
    if (m_reloadCurrentChat && m_waHistoryQueue.isEmpty() && !m_currentChat.isEmpty()) {
        m_reloadCurrentChat = false;
        m_messages.reset(m_history.recent(m_currentChat, 200));
        for (const HistoryEntry &e : m_messages.entries()) {
            ensurePreview(e);
            decorate(e);
        }
    }

    // Drain any encrypted poll votes that arrived before the poll message itself.
    if (!cardJson.isEmpty() && cardJson.contains(QLatin1String("\"type\":\"poll\""))) {
        const QString key = chat + QLatin1Char('|') + id;
        const auto queued = m_waPendingPollVotes.take(key);
        for (const auto &pv : queued)
            handleWhatsAppPollVoteRaw(chat, id, pv.voter, pv.encPayloadB64, pv.encIvB64, pv.stamp);
    }

    // Drain any event cover image that arrived before the event message itself.
    if (!cardJson.isEmpty() && cardJson.contains(QLatin1String("\"type\":\"event\""))) {
        const QString key = chat + QLatin1Char('|') + id;
        if (m_waPendingEventCovers.contains(key)) {
            const PendingEventCover cov = m_waPendingEventCovers.take(key);
            handleWhatsAppEventCover(chat, id, cov.thumbnailB64, cov.mediaJson);
        }
    }

    if (outgoing && !isHistory) {
        clearUnread(chat);
        m_waUnreadIds.remove(chat);
    } else if (!outgoing && !isHistory) {
        m_waUnreadIds[chat].append(id);
        if (chat == m_currentChat && m_windowActive)
            markRead(chat);
    }
}

void Backend::handleWhatsAppMessageSent(const QString &clientId, const QString &id,
                                        const QString &chat, qint64 stamp) {
    Q_UNUSED(chat);
    Q_UNUSED(stamp);
    const qint64 histId = m_waPendingSends.take(clientId);
    if (histId == 0)
        return;
    const HistoryEntry entry = m_history.byId(histId);
    if (entry.id == 0)
        return;
    if (!id.isEmpty()) {
        m_history.setLink(histId, entry.url, id);
        m_messages.setLink(histId, entry.url, id);
    }
    if (entry.kind == QLatin1String("file")) {
        m_messages.setProgress(histId, 1.0);
        updateTransfer(histId, QStringLiteral("done"), entry.filePath);
    }
    if (entry.sendState < HistoryEntry::Sent)
        setSendState(histId, HistoryEntry::Sent);
}

void Backend::handleWhatsAppMessageFailed(const QString &clientId, const QString &chat,
                                          const QString &error) {
    const qint64 histId = m_waPendingSends.take(clientId);
    if (histId != 0) {
        const HistoryEntry entry = m_history.byId(histId);
        if (entry.kind == QLatin1String("file"))
            updateTransfer(histId, QStringLiteral("failed"), entry.filePath);
    }
    setError(tr("The message to %1 wasn't sent: %2").arg(m_contacts.nameOf(chat), error));
}

void Backend::handleWhatsAppMessageEdited(const QString &chat, const QString &id, const QString &body) {
    const QString bare = normalizedJid(chat);
    const HistoryEntry target = m_history.findCorrectable(bare, id);
    if (target.id == 0)
        return;
    m_history.applyCorrection(target.id, body, id);
    if (bare == m_currentChat) {
        m_messages.applyCorrection(target.id, body);
        ensureLinkPreview(m_messages.entry(target.id));
    }
}

void Backend::handleWhatsAppMessageRevoked(const QString &chat, const QString &id) {
    if (chat.isEmpty() || id.isEmpty())
        return;
    QString bare = normalizedJid(chat);
    if (m_waLidToPn.contains(bare))
        bare = m_waLidToPn.value(bare);

    QStringList peers{bare};
    if (bare.endsWith(QLatin1String("@s.whatsapp.net"))) {
        const QString user = bare.left(bare.indexOf(QLatin1Char('@')));
        if (user.startsWith(QLatin1String("55"))) {
            QString sibling;
            if (user.size() == 13 && user.at(4) == QLatin1Char('9'))
                sibling = user.left(4) + user.mid(5) + QStringLiteral("@s.whatsapp.net");
            else if (user.size() == 12)
                sibling = user.left(4) + QLatin1Char('9') + user.mid(4) + QStringLiteral("@s.whatsapp.net");
            if (!sibling.isEmpty() && !peers.contains(sibling))
                peers << sibling;
        }
    }

    QString matchedPeer;
    HistoryEntry target;
    for (const QString &peer : peers) {
        target = m_history.findByAnyId(peer, id);
        if (target.id != 0) {
            matchedPeer = peer;
            break;
        }
    }
    if (target.id == 0)
        return;

    const QString revokedUrl = QStringLiteral("wa-card:{\"type\":\"revoked\"}");
    if (target.url == revokedUrl)
        return;

    const QString deletedText = tr("This message was deleted");
    const QString msgKey = target.xmppId.isEmpty() ? id : target.xmppId;
    m_history.revoke(target.id, matchedPeer, msgKey, deletedText, revokedUrl);
    if (matchedPeer == m_currentChat)
        m_messages.revoke(target.id, deletedText, revokedUrl);

    if (m_waUnreadIds.contains(matchedPeer) && m_waUnreadIds[matchedPeer].removeAll(id) > 0) {
        const int cur = m_contacts.contains(matchedPeer) ? m_contacts.contact(matchedPeer).unread : 0;
        const int next = qMax(0, cur - 1);
        m_contacts.setUnread(matchedPeer, next);
        m_history.setUnread(matchedPeer, next);
    }

    const HistoryEntry last = m_history.lastLine(matchedPeer);
    if (last.id == target.id)
        m_contacts.setActivity(matchedPeer, last.stamp, previewOf(last), last.outgoing);
}

void Backend::handleWhatsAppReaction(const QString &chat, const QString &messageId,
                                     const QString &sender, const QString &emoji, bool outgoing, bool live) {
    const QString bare = normalizedJid(chat);
    const QString from = normalizedJid(sender);
    if (bare.isEmpty() || messageId.isEmpty())
        return;
    QStringList emojis;
    if (!emoji.isEmpty())
        emojis << emoji;
    QStringList before;
    if (live && !outgoing) {
        for (const Reaction &had : m_history.reactions(bare, messageId))
            if (had.sender == from)
                before = had.emojis;
    }
    m_history.setReaction(bare, messageId, from, emojis);
    if (live && !outgoing)
        notifyReaction(bare, messageId, m_rooms.contains(bare) ? senderDisplayName(from) : m_contacts.nameOf(bare),
                       before, emojis);
    if (bare == m_currentChat) {
        const HistoryEntry entry = m_history.findByAnyId(bare, messageId);
        if (entry.id != 0)
            decorate(entry);
    }
}

void Backend::handleWhatsAppReceipt(const QString &chat, const QStringList &messageIds,
                                    const QString &kind, qint64 until, const QString &reader) {
    QString bare = normalizedJid(chat);
    if (m_waLidToPn.contains(bare))
        bare = m_waLidToPn.value(bare);

    // In a group, each participant reads on their own: how far, to show
    // who read which line.
    if (kind == QLatin1String("read") && !reader.isEmpty() && m_rooms.contains(bare)) {
        QString who = normalizedJid(reader);
        if (m_waLidToPn.contains(who))
            who = m_waLidToPn.value(who);
        HistoryEntry newest;
        QString newestId;
        for (const QString &id : messageIds) {
            const HistoryEntry line = m_history.findByAnyId(bare, id);
            if (line.id != 0 && (newest.id == 0 || line.stamp > newest.stamp)) {
                newest = line;
                newestId = id;
            }
        }
        if (newest.id != 0)
            noteRead(bare, who, newestId);
    }

    // Build list of candidate peers (exact JID + Brazilian 8/9-digit sibling if present).
    QStringList peers{bare};
    if (bare.endsWith(QLatin1String("@s.whatsapp.net"))) {
        const QString user = bare.left(bare.indexOf(QLatin1Char('@')));
        if (user.startsWith(QLatin1String("55"))) {
            QString sibling;
            if (user.size() == 13 && user.at(4) == QLatin1Char('9'))
                sibling = user.left(4) + user.mid(5) + QStringLiteral("@s.whatsapp.net");
            else if (user.size() == 12)
                sibling = user.left(4) + QLatin1Char('9') + user.mid(4) + QStringLiteral("@s.whatsapp.net");
            if (!sibling.isEmpty() && !peers.contains(sibling))
                peers << sibling;
        }
    }

    if (kind == QLatin1String("read_self") || kind == QLatin1String("played_self")) {
        for (const QString &peer : peers) {
            if (kind == QLatin1String("played_self")) {
                for (const QString &id : messageIds) {
                    const HistoryEntry entry = m_history.findByAnyId(peer, id);
                    if (entry.id != 0)
                        markVoicePlayedLocal(entry.id, false);
                }
            }
            const HistoryEntry last = m_history.lastLine(peer);
            bool shouldClear = (last.id == 0 || last.outgoing);
            if (!shouldClear && !messageIds.isEmpty()) {
                if (messageIds.contains(last.xmppId) || messageIds.contains(last.archiveId)) {
                    shouldClear = true;
                } else {
                    for (const QString &id : messageIds) {
                        const HistoryEntry readMsg = m_history.findByAnyId(peer, id);
                        if (readMsg.id != 0 && readMsg.stamp >= last.stamp) {
                            shouldClear = true;
                            break;
                        }
                    }
                }
            } else if (!shouldClear && until > 0) {
                if (last.stamp.toSecsSinceEpoch() <= until + 2)
                    shouldClear = true;
            } else if (!shouldClear && messageIds.isEmpty() && until <= 0) {
                shouldClear = true;
            }
            if (shouldClear) {
                clearUnread(peer);
                m_waUnreadIds.remove(peer);
            }
        }
        return;
    }

    for (const QString &id : messageIds) {
        if (kind == QLatin1String("read")) {
            bool marked = false;
            for (const QString &peer : peers) {
                const QDateTime upto = m_history.markReadUpTo(peer, id);
                if (upto.isValid()) {
                    if (peer == m_currentChat)
                        m_messages.markReadUpTo(upto);
                    marked = true;
                    break;
                }
            }
            if (!marked && !m_currentChat.isEmpty() && !peers.contains(m_currentChat)) {
                const QDateTime upto = m_history.markReadUpTo(m_currentChat, id);
                if (upto.isValid())
                    m_messages.markReadUpTo(upto);
            }
        } else {
            bool marked = false;
            for (const QString &peer : peers) {
                if (m_history.markDelivered(peer, id)) {
                    if (peer == m_currentChat)
                        m_messages.markDelivered(id);
                    marked = true;
                    break;
                }
            }
            if (!marked && !m_currentChat.isEmpty() && !peers.contains(m_currentChat)
                && m_history.markDelivered(m_currentChat, id)) {
                m_messages.markDelivered(id);
            }
        }
    }
}

void Backend::handleWhatsAppTyping(const QString &chat, const QString &sender, bool composing) {
    Q_UNUSED(sender);
    const QString bare = normalizedJid(chat);
    if (composing) {
        m_typing.insert(bare, QDateTime::currentDateTimeUtc().addSecs(30));
        if (!m_typingExpiry->isActive())
            m_typingExpiry->start();
    } else if (!m_typing.remove(bare)) {
        return;
    }
    if (bare == m_currentChat)
        emit typingChanged();
}

void Backend::handleWhatsAppPresence(const QString &jid, bool online, qint64 lastSeen) {
    const QString bare = normalizedJid(jid);
    if (bare.isEmpty())
        return;
    m_contacts.setPresence(bare, online ? QStringLiteral("online") : QStringLiteral("offline"), {});
    if (lastSeen > 0)
        m_lastSeen.insert(bare, QDateTime::fromSecsSinceEpoch(lastSeen, QTimeZone::utc()));
    if (bare == m_currentChat) {
        emit currentChatChanged();
        emit lastSeenChanged();
    }
}

void Backend::handleWhatsAppPreviewReady(const QString &id, const QString &chat, const QString &rawPath) {
    const qint64 histId = m_waPreviewFetching.take(id);
    if (rawPath.isEmpty())
        return;
    QImage src(rawPath);
    QFile::remove(rawPath);
    if (histId == 0 || src.isNull())
        return;
    const HistoryEntry entry = m_history.byId(histId);
    if (entry.id == 0)
        return;
    if (id.startsWith(QLatin1String("evcover:")) && entry.url.startsWith(QLatin1String("wa-card:"))) {
        const QJsonObject cardObj = QJsonDocument::fromJson(entry.url.mid(8).toUtf8()).object();
        const QString coverMedia = cardObj.value(QStringLiteral("cover_media")).toString();
        if (coverMedia.isEmpty())
            return;
        const QString hash = QString::fromLatin1(
            QCryptographicHash::hash(coverMedia.toUtf8(), QCryptographicHash::Sha1).toHex());
        const QString path = QDir(m_dataDirectory).filePath(
            "accounts/" + m_jid + "/previews/evcover_" + hash + ".jpg");
        if (!QDir().mkpath(QFileInfo(path).absolutePath()))
            return;
        const QImage scaled = src.width() > 640
            ? src.scaledToWidth(640, Qt::SmoothTransformation) : src;
        if (scaled.save(path, "JPEG", 90) && normalizedJid(chat) == m_currentChat)
            showPreview(entry.id, path);
        return;
    }
    if (!entry.url.startsWith(QLatin1String("wa-media:")))
        return;
    const QJsonObject obj = QJsonDocument::fromJson(entry.url.mid(9).toUtf8()).object();
    const bool isSticker = obj.value(QStringLiteral("kind")).toString() == QLatin1String("sticker");
    const QString hash = QString::fromLatin1(
        QCryptographicHash::hash(entry.url.toUtf8(), QCryptographicHash::Sha1).toHex());
    const QString path = QDir(m_dataDirectory).filePath(
        "accounts/" + m_jid + "/previews/" + hash + (isSticker ? QStringLiteral(".png") : QStringLiteral(".jpg")));
    if (!QDir().mkpath(QFileInfo(path).absolutePath()))
        return;
    bool saved = false;
    if (isSticker) {
        saved = src.scaled(220, 220, Qt::KeepAspectRatio, Qt::SmoothTransformation).save(path, "PNG");
    } else {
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
                        r += qRed(in[xx]); g += qGreen(in[xx]); b += qBlue(in[xx]); ++n;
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
                        r += qRed(p); g += qGreen(p); b += qBlue(p); ++n;
                    }
                    out[x] = qRgb(r / n, g / n, b / n);
                }
            }
        }
        saved = !img.isNull() && img.save(path, "JPEG", 82);
    }
    if (saved && normalizedJid(chat) == m_currentChat)
        showPreview(histId, path);
}

void Backend::handleWhatsAppMediaDownloaded(const QString &id, const QString &chat,
                                            const QString &path, bool ok, const QString &error) {
    Q_UNUSED(chat);
    const qint64 histId = m_waDownloads.take(id);
    const bool silent = m_waSilentDownloads.remove(id);
    if (histId == 0)
        return;
    // Paired audio track for a WhatsApp audio sticker: keep the sticker's
    // .webp filePath intact and trigger playback if the user tapped it.
    if (id.endsWith(QLatin1String(":audio"))) {
        if (ok) {
            ++m_voiceRevision;
            emit voicePlaybackChanged();
            if (m_waAutoPlayVoiceId == histId) {
                m_waAutoPlayVoiceId = 0;
                toggleVoice(histId);
            }
        } else {
            const bool wantedPlay = (m_waAutoPlayVoiceId == histId);
            if (wantedPlay)
                m_waAutoPlayVoiceId = 0;
            if ((!silent || wantedPlay) && !error.isEmpty())
                setError(tr("Media download failed: %1").arg(error));
        }
        return;
    }
    if (ok) {
        m_messages.setProgress(histId, 1.0);
        updateTransfer(histId, QStringLiteral("done"), path);
        const HistoryEntry updated = m_history.byId(histId);
        if (updated.id != 0 && updated.peer == m_currentChat)
            ensurePreview(updated);
        if (m_waAutoPlayVoiceId == histId) {
            m_waAutoPlayVoiceId = 0;
            toggleVoice(histId);
        }
    } else {
        const bool wantedPlay = (m_waAutoPlayVoiceId == histId);
        if (wantedPlay)
            m_waAutoPlayVoiceId = 0;
        updateTransfer(histId, silent && !wantedPlay ? QStringLiteral("remote") : QStringLiteral("failed"), {});
        if ((!silent || wantedPlay) && !error.isEmpty())
            setError(tr("Media download failed: %1").arg(error));
    }
}

void Backend::downloadWhatsAppSticker(qint64 messageId, bool silent) {
    if (!m_wa || m_waState != QLatin1String("connected"))
        return;
    const HistoryEntry entry = m_history.byId(messageId);
    if (entry.id == 0 || !entry.url.startsWith(QLatin1String("wa-media:")))
        return;
    if (m_waDownloads.contains(entry.xmppId)) {
        if (!silent)
            m_waSilentDownloads.remove(entry.xmppId);
        return;
    }
    const QString stickerDir = QDir(m_dataDirectory).filePath("accounts/" + m_jid + "/stickers");
    if (!QDir().mkpath(stickerDir))
        return;
    const QString hash = QString::fromLatin1(
        QCryptographicHash::hash(entry.url.toUtf8(), QCryptographicHash::Sha1).toHex());
    const QString path = QDir(stickerDir).filePath(hash + QStringLiteral(".webp"));
    if (QFileInfo::exists(path)) {
        updateTransfer(messageId, QStringLiteral("done"), path);
        if (entry.peer == m_currentChat)
            showPreview(messageId, path);
        return;
    }
    const QString mediaJson = entry.url.mid(9);
    const QString participant = m_rooms.contains(entry.peer) ? entry.sender : QString();
    m_waDownloads.insert(entry.xmppId, messageId);
    if (silent)
        m_waSilentDownloads.insert(entry.xmppId);
    updateTransfer(messageId, QStringLiteral("downloading"), path);
    m_wa->downloadMedia(entry.xmppId, entry.peer, mediaJson, path, entry.outgoing, participant);
}

void Backend::downloadWhatsAppStickerAudio(qint64 messageId, bool silent) {
    if (!m_wa || m_waState != QLatin1String("connected"))
        return;
    const HistoryEntry entry = m_history.byId(messageId);
    if (entry.id == 0 || !entry.url.startsWith(QLatin1String("wa-media:")))
        return;
    const QJsonObject obj = QJsonDocument::fromJson(entry.url.mid(9).toUtf8()).object();
    if (!obj.contains(QStringLiteral("audio")))
        return;
    const QString dlId = entry.xmppId + QStringLiteral(":audio");
    if (m_waDownloads.contains(dlId)) {
        if (!silent)
            m_waSilentDownloads.remove(dlId);
        return;
    }
    const QString stickerDir = QDir(m_dataDirectory).filePath("accounts/" + m_jid + "/stickers");
    if (!QDir().mkpath(stickerDir))
        return;
    const QString hash = QString::fromLatin1(
        QCryptographicHash::hash(entry.url.toUtf8(), QCryptographicHash::Sha1).toHex());
    const QString audioPath = QDir(stickerDir).filePath(hash + QStringLiteral("_audio.ogg"));
    if (QFileInfo::exists(audioPath)) {
        if (m_waAutoPlayVoiceId == messageId) {
            m_waAutoPlayVoiceId = 0;
            toggleVoice(messageId);
        }
        return;
    }
    const QString audioJson = QString::fromUtf8(
        QJsonDocument(obj.value(QStringLiteral("audio")).toObject()).toJson(QJsonDocument::Compact));
    const QString participant = m_rooms.contains(entry.peer) ? entry.sender : QString();
    m_waDownloads.insert(dlId, messageId);
    if (silent)
        m_waSilentDownloads.insert(dlId);
    m_wa->downloadMedia(dlId, entry.peer, audioJson, audioPath, entry.outgoing, participant);
}

void Backend::downloadWhatsAppVoice(qint64 messageId, bool silent) {
    if (!m_wa || m_waState != QLatin1String("connected"))
        return;
    const HistoryEntry entry = m_history.byId(messageId);
    if (entry.id == 0 || !entry.url.startsWith(QLatin1String("wa-media:")))
        return;
    if (m_waDownloads.contains(entry.xmppId)) {
        if (!silent)
            m_waSilentDownloads.remove(entry.xmppId);
        return;
    }
    const QString voiceDir = QDir(m_dataDirectory).filePath("accounts/" + m_jid + "/voice");
    if (!QDir().mkpath(voiceDir))
        return;
    const QString hash = QString::fromLatin1(
        QCryptographicHash::hash(entry.url.toUtf8(), QCryptographicHash::Sha1).toHex());
    const QString path = QDir(voiceDir).filePath(hash + QStringLiteral(".ogg"));
    if (QFileInfo::exists(path)) {
        updateTransfer(messageId, QStringLiteral("done"), path);
        const HistoryEntry updated = m_history.byId(messageId);
        if (updated.id != 0 && updated.peer == m_currentChat)
            ensurePreview(updated);
        if (m_waAutoPlayVoiceId == messageId) {
            m_waAutoPlayVoiceId = 0;
            toggleVoice(messageId);
        }
        return;
    }
    const QString mediaJson = entry.url.mid(9);
    const QString participant = m_rooms.contains(entry.peer) ? entry.sender : QString();
    m_waDownloads.insert(entry.xmppId, messageId);
    if (silent)
        m_waSilentDownloads.insert(entry.xmppId);
    updateTransfer(messageId, QStringLiteral("downloading"), path);
    m_wa->downloadMedia(entry.xmppId, entry.peer, mediaJson, path, entry.outgoing, participant);
}

void Backend::toggleVoice(qint64 messageId) {
    if (!m_wa)
        return;
    const HistoryEntry entry = m_history.byId(messageId);
    if (entry.id == 0 || !entry.url.startsWith(QLatin1String("wa-media:")))
        return;
    const QString key = QString::number(messageId);
    const QJsonObject obj = QJsonDocument::fromJson(entry.url.mid(9).toUtf8()).object();
    if (obj.value(QStringLiteral("kind")).toString() == QLatin1String("sticker")
        && obj.contains(QStringLiteral("audio"))) {
        if (m_playingVoiceId == key && m_playingVoiceState == QLatin1String("playing")) {
            stopVoice();
            return;
        }
        const QString hash = QString::fromLatin1(
            QCryptographicHash::hash(entry.url.toUtf8(), QCryptographicHash::Sha1).toHex());
        const QString audioPath = QDir(m_dataDirectory).filePath(
            "accounts/" + m_jid + "/stickers/" + hash + QStringLiteral("_audio.ogg"));
        if (QFileInfo::exists(audioPath)) {
            if (m_playingVoiceId != key) {
                m_playingVoiceId = key;
                m_playingVoiceState = QStringLiteral("loading");
                m_playingVoicePosMs = 0;
                emit voicePlaybackChanged();
            }
            m_wa->playVoice(key, audioPath, 1.0);
            return;
        }
        m_waAutoPlayVoiceId = messageId;
        downloadWhatsAppStickerAudio(messageId, false);
        return;
    }
    if (!entry.filePath.isEmpty() && entry.state == QLatin1String("done") && QFileInfo::exists(entry.filePath)) {
        if (!entry.outgoing && !isVoicePlayed(messageId))
            markVoicePlayedLocal(messageId, true);
        if (m_playingVoiceId != key) {
            m_playingVoiceId = key;
            m_playingVoiceState = QStringLiteral("loading");
            m_playingVoicePosMs = 0;
            emit voicePlaybackChanged();
        }
        m_wa->playVoice(key, entry.filePath, m_voiceSpeed);
        return;
    }
    m_waAutoPlayVoiceId = messageId;
    downloadWhatsAppVoice(messageId, false);
}

void Backend::seekVoice(qint64 messageId, double fraction) {
    if (!m_wa)
        return;
    const HistoryEntry entry = m_history.byId(messageId);
    if (entry.id == 0 || entry.filePath.isEmpty() || !QFileInfo::exists(entry.filePath))
        return;
    if (!entry.outgoing && !isVoicePlayed(messageId))
        markVoicePlayedLocal(messageId, true);
    const QString key = QString::number(messageId);
    const double clamped = std::clamp(fraction, 0.0, 1.0);
    m_playingVoiceId = key;
    if (m_playingVoiceDurMs > 0)
        m_playingVoicePosMs = qint64(clamped * double(m_playingVoiceDurMs));
    emit voicePlaybackChanged();
    m_wa->seekVoice(key, entry.filePath, clamped, m_voiceSpeed);
}

void Backend::cycleVoiceSpeed() {
    if (m_voiceSpeed < 1.25)
        m_voiceSpeed = 1.5;
    else if (m_voiceSpeed < 1.75)
        m_voiceSpeed = 2.0;
    else
        m_voiceSpeed = 1.0;
    m_settings.setValue("ui/voiceSpeed", m_voiceSpeed);
    if (m_wa)
        m_wa->setVoiceSpeed(m_voiceSpeed);
    emit voicePlaybackChanged();
}

void Backend::stopVoice() {
    if (m_wa)
        m_wa->stopVoice();
    if (!m_playingVoiceId.isEmpty() || m_playingVoiceState != QLatin1String("idle")) {
        m_playingVoiceId.clear();
        m_playingVoiceState = QStringLiteral("idle");
        m_playingVoicePosMs = 0;
        m_playingVoiceDurMs = 0;
        emit voicePlaybackChanged();
    }
}

bool Backend::isVoicePlayed(qint64 messageId) const {
    if (m_waPlayedVoiceIds.contains(messageId))
        return true;
    const HistoryEntry entry = m_messages.entry(messageId);
    if (entry.id != 0 && entry.url.contains(QLatin1String("\"played\":true")))
        return true;
    return false;
}

void Backend::markVoicePlayedLocal(qint64 messageId, bool sendReceipt) {
    if (messageId == 0)
        return;
    m_waPlayedVoiceIds.insert(messageId);
    const HistoryEntry entry = m_history.byId(messageId);
    if (entry.id != 0 && entry.url.startsWith(QLatin1String("wa-media:"))) {
        QJsonObject obj = QJsonDocument::fromJson(entry.url.mid(9).toUtf8()).object();
        if (!obj.value(QStringLiteral("played")).toBool()) {
            obj.insert(QStringLiteral("played"), true);
            const QString updatedUrl = QStringLiteral("wa-media:")
                + QString::fromUtf8(QJsonDocument(obj).toJson(QJsonDocument::Compact));
            m_history.setLink(entry.id, updatedUrl, entry.xmppId);
            if (entry.peer == m_currentChat)
                m_messages.setLink(entry.id, updatedUrl, entry.xmppId);
        }
        if (sendReceipt && m_wa && m_waState == QLatin1String("connected") && !entry.outgoing && !entry.xmppId.isEmpty()) {
            const QString sender = m_rooms.contains(entry.peer) ? entry.sender : QString();
            m_wa->markPlayed(entry.peer, entry.xmppId, sender);
        }
    }
    ++m_voiceRevision;
    emit voiceRevisionChanged();
}

void Backend::handleWhatsAppVoiceState(const QString &id, const QString &state, qint64 positionMs,
                                       qint64 durationMs, double speed, const QVariantList &waveform) {
    Q_UNUSED(speed);
    const qint64 histId = id.toLongLong();
    if (!waveform.isEmpty() && histId != 0) {
        const HistoryEntry entry = m_history.byId(histId);
        if (entry.id != 0 && entry.url.startsWith(QLatin1String("wa-media:"))
            && !entry.url.contains(QLatin1String("\"kind\":\"sticker\""))
            && !entry.url.contains(QLatin1String("\"waveform\""))) {
            QJsonObject obj = QJsonDocument::fromJson(entry.url.mid(9).toUtf8()).object();
            QJsonArray arr;
            for (const QVariant &v : waveform)
                arr.append(v.toInt());
            obj.insert(QStringLiteral("waveform"), arr);
            if (durationMs > 0 && !obj.contains(QStringLiteral("seconds")))
                obj.insert(QStringLiteral("seconds"), qMax(1, int(qRound(double(durationMs) / 1000.0))));
            const QString newUrl = QStringLiteral("wa-media:")
                + QString::fromUtf8(QJsonDocument(obj).toJson(QJsonDocument::Compact));
            m_history.setLink(entry.id, newUrl, entry.xmppId);
            if (entry.peer == m_currentChat)
                m_messages.setLink(entry.id, newUrl, entry.xmppId);
            ++m_voiceRevision;
            emit voiceRevisionChanged();
        }
    }
    if (state == QLatin1String("finished")) {
        m_playingVoiceId.clear();
        m_playingVoiceState = QStringLiteral("idle");
        m_playingVoicePosMs = 0;
        m_playingVoiceDurMs = durationMs;
        emit voicePlaybackChanged();
        // Auto-advance to the next consecutive incoming unplayed voice message (as in ZapFast).
        if (histId != 0 && !m_currentChat.isEmpty()) {
            const auto &entries = m_messages.entries();
            for (int i = 0; i + 1 < entries.size(); ++i) {
                if (entries.at(i).id == histId) {
                    if (entries.at(i).url.contains(QLatin1String("\"kind\":\"sticker\"")))
                        break;
                    const HistoryEntry &next = entries.at(i + 1);
                    if (!next.outgoing && next.kind == QLatin1String("file")
                        && next.url.startsWith(QLatin1String("wa-media:"))
                        && !next.url.contains(QLatin1String("\"kind\":\"sticker\""))
                        && next.url.contains(QLatin1String("\"kind\":\"audio\""))
                        && !isVoicePlayed(next.id)) {
                        toggleVoice(next.id);
                    }
                    break;
                }
            }
        }
        return;
    }
    if (state == QLatin1String("idle")) {
        if (m_playingVoiceId == id) {
            m_playingVoiceId.clear();
            m_playingVoiceState = QStringLiteral("idle");
            m_playingVoicePosMs = 0;
            m_playingVoiceDurMs = 0;
            emit voicePlaybackChanged();
        }
        return;
    }
    m_playingVoiceId = id;
    m_playingVoiceState = state;
    m_playingVoicePosMs = positionMs;
    m_playingVoiceDurMs = durationMs;
    emit voicePlaybackChanged();
}

void Backend::handleWhatsAppVoiceAnalyzed(const QString &id, const QString &chat, int seconds,
                                          const QVariantList &waveform) {
    m_waVoiceAnalyzing.remove(id);
    if (waveform.isEmpty())
        return;
    const QString bare = normalizedJid(chat);
    const HistoryEntry entry = m_history.findByAnyId(bare, id);
    if (entry.id == 0 || !entry.url.startsWith(QLatin1String("wa-media:")))
        return;
    QJsonObject obj = QJsonDocument::fromJson(entry.url.mid(9).toUtf8()).object();
    QJsonArray arr;
    for (const QVariant &v : waveform)
        arr.append(v.toInt());
    obj.insert(QStringLiteral("waveform"), arr);
    if (seconds > 0)
        obj.insert(QStringLiteral("seconds"), seconds);
    const QString newUrl = QStringLiteral("wa-media:")
        + QString::fromUtf8(QJsonDocument(obj).toJson(QJsonDocument::Compact));
    m_history.setLink(entry.id, newUrl, entry.xmppId);
    if (bare == m_currentChat)
        m_messages.setLink(entry.id, newUrl, entry.xmppId);
    ++m_voiceRevision;
    emit voiceRevisionChanged();
}

void Backend::handleWhatsAppGroupParticipants(const QString &chat, const QString &subject,
                                              const QStringList &participants) {
    const QString bare = normalizedJid(chat);
    if (!subject.isEmpty()) {
        m_rooms[bare].name = subject;
        m_contacts.upsertRoom(bare, subject);
    }
    QStringList normalized;
    normalized.reserve(participants.size());
    for (const QString &p : participants) {
        const QString j = normalizedJid(p);
        if (!j.isEmpty() && !normalized.contains(j))
            normalized << j;
    }
    m_waGroupParticipants.insert(bare, normalized);
    if (bare == m_currentChat) {
        emit currentChatChanged();
        emit participantsChanged();
    }
}

bool Backend::sendWhatsAppMessage(const QString &body) {
    if (!m_wa || m_waState != QLatin1String("connected")) {
        setError(tr("You're offline, so the message wasn't sent."));
        return false;
    }
    // A single own sticker/smiley shortcut sends as a real WhatsApp sticker.
    if (m_smileys) {
        const QString trimmed = body.trimmed();
        const QHash<QString, QString> found = m_smileys->findOwn(trimmed);
        if (found.size() == 1 && found.contains(trimmed)) {
            const QString stickerPath = m_smileys->pathOf(found.value(trimmed));
            if (!stickerPath.isEmpty() && QFileInfo::exists(stickerPath)) {
                const QString clientId = QStringLiteral("3EB0")
                    + QUuid::createUuid().toString(QUuid::Id128).toUpper().left(16);
                HistoryEntry entry;
                entry.peer = m_currentChat;
                entry.outgoing = true;
                entry.kind = QStringLiteral("file");
                entry.body = QStringLiteral("sticker.webp");
                entry.filePath = stickerPath;
                entry.fileSize = QFileInfo(stickerPath).size();
                entry.url = QStringLiteral("wa-media:{\"kind\":\"sticker\"}");
                entry.state = QStringLiteral("done");
                entry.xmppId = clientId;
                entry.sendState = HistoryEntry::Pending;
                if (m_rooms.contains(m_currentChat))
                    entry.sender = m_ownNickname.isEmpty() ? m_jid : m_ownNickname;
                const qint64 histId = addEntry(entry);
                m_waPendingSends.insert(clientId, histId);
                m_wa->sendFile(clientId, m_currentChat, stickerPath, {}, false, true);
                cancelReply();
                return true;
            }
        }
    }
    const QString clientId = QStringLiteral("3EB0") + QUuid::createUuid().toString(QUuid::Id128).toUpper().left(16);
    HistoryEntry entry;
    entry.peer = m_currentChat;
    entry.outgoing = true;
    entry.body = body;
    entry.xmppId = clientId;
    entry.sendState = HistoryEntry::Pending;
    if (m_rooms.contains(m_currentChat))
        entry.sender = m_ownNickname.isEmpty() ? m_jid : m_ownNickname;

    QString replyId, replySender, replyBody;
    if (m_replyId != 0) {
        const HistoryEntry target = m_messages.entry(m_replyId);
        if (target.id != 0 && !target.xmppId.isEmpty()) {
            entry.replyId = target.xmppId;
            replyId = target.xmppId;
            replySender = target.outgoing ? m_jid : (m_rooms.contains(m_currentChat) ? target.sender : m_currentChat);
            replyBody = target.body;
        }
    }

    const qint64 histId = addEntry(entry);
    m_waPendingSends.insert(clientId, histId);
    m_wa->sendText(clientId, m_currentChat, body, replyId, replySender, replyBody);
    cancelReply();
    return true;
}

void Backend::sendWhatsAppFile(const QFileInfo &info) {
    if (!m_wa || m_waState != QLatin1String("connected")) {
        setError(tr("You're offline, so the file wasn't sent."));
        return;
    }
    const QString clientId = QStringLiteral("3EB0") + QUuid::createUuid().toString(QUuid::Id128).toUpper().left(16);
    const QString mime = QMimeDatabase().mimeTypeForFile(info).name();
    const bool isImage = mime.startsWith(QLatin1String("image/"));

    HistoryEntry entry;
    entry.peer = m_currentChat;
    entry.outgoing = true;
    entry.kind = QStringLiteral("file");
    entry.body = info.fileName();
    entry.filePath = info.absoluteFilePath();
    entry.fileSize = info.size();
    entry.state = QStringLiteral("uploading");
    entry.xmppId = clientId;
    entry.sendState = HistoryEntry::Pending;
    if (m_rooms.contains(m_currentChat))
        entry.sender = m_ownNickname.isEmpty() ? m_jid : m_ownNickname;

    const qint64 histId = addEntry(entry);
    m_waPendingSends.insert(clientId, histId);
    m_wa->sendFile(clientId, m_currentChat, info.absoluteFilePath(), {}, isImage);
}

void Backend::downloadWhatsAppFile(qint64 messageId, bool silent) {
    if (!m_wa || m_waState != QLatin1String("connected")) {
        if (!silent)
            setError(tr("You're offline, so the file couldn't be downloaded."));
        return;
    }
    const HistoryEntry entry = m_history.byId(messageId);
    if (entry.id == 0 || !entry.url.startsWith(QLatin1String("wa-media:")))
        return;
    if (entry.url.contains(QLatin1String("\"kind\":\"sticker\""))) {
        downloadWhatsAppSticker(messageId, silent);
        return;
    }
    if (m_waDownloads.contains(entry.xmppId)) {
        if (!silent)
            m_waSilentDownloads.remove(entry.xmppId);
        return;
    }

    const QString directory = downloadDirectory();
    if (!QDir().mkpath(directory)) {
        if (!silent)
            setError(tr("The download folder %1 can't be created.").arg(directory));
        return;
    }
    const QString mediaJson = entry.url.mid(9); // strip "wa-media:"
    const QJsonObject obj = QJsonDocument::fromJson(mediaJson.toUtf8()).object();
    const QString kind = obj.value(QStringLiteral("kind")).toString();
    QString rawName;
    if (kind == QLatin1String("image")) {
        rawName = QStringLiteral("image.jpg");
    } else if (kind == QLatin1String("video")) {
        rawName = QStringLiteral("video.mp4");
    } else if (kind == QLatin1String("audio")) {
        rawName = QStringLiteral("audio.ogg");
    } else {
        rawName = entry.body.isEmpty() ? QStringLiteral("file") : entry.body;
    }
    const QString suggested = Files::safeFileName(rawName);
    const QString path = Files::uniquePath(directory, suggested);
    const QString participant = m_rooms.contains(entry.peer) ? entry.sender : QString();

    m_waDownloads.insert(entry.xmppId, messageId);
    if (silent)
        m_waSilentDownloads.insert(entry.xmppId);
    updateTransfer(messageId, QStringLiteral("downloading"), path);
    m_wa->downloadMedia(entry.xmppId, entry.peer, mediaJson, path, entry.outgoing, participant);
}

void Backend::requestWhatsAppCardRecovery(const HistoryEntry &entry, bool force) {
    if (!m_wa || m_waState != QLatin1String("connected") || entry.id == 0 || entry.peer.isEmpty())
        return;
    if (!force && m_waCardRecoveryRequested.contains(entry.id))
        return;
    m_waCardRecoveryRequested.insert(entry.id);

    // Always pick the next message strictly after `entry` as the on-demand
    // history anchor (matching ZapFast's poll_history_anchor), and also pass
    // the exact message key so Rust requests PDO placeholder resend too.
    QString anchorId;
    bool anchorFromMe = false;
    qint64 anchorTs = entry.stamp.toSecsSinceEpoch() + 1;
    const auto &entries = m_messages.entries();
    for (int i = 0; i < entries.size(); ++i) {
        if (entries.at(i).id == entry.id) {
            if (i + 1 < entries.size()) {
                const HistoryEntry &next = entries.at(i + 1);
                if (!next.xmppId.isEmpty()) {
                    anchorId = next.xmppId;
                    anchorFromMe = next.outgoing;
                    anchorTs = next.stamp.toSecsSinceEpoch();
                }
            }
            break;
        }
    }
    const QString sender = m_rooms.contains(entry.peer) ? entry.sender : QString();
    m_wa->fetchHistory(entry.peer, anchorId, anchorFromMe, anchorTs, 25,
                       entry.xmppId, entry.outgoing, sender);
}

void Backend::refreshWhatsAppPoll(qint64 messageId) {
    const HistoryEntry entry = m_history.byId(messageId);
    if (entry.id == 0)
        return;
    requestWhatsAppCardRecovery(entry, true);
}

void Backend::handleWhatsAppPollVoteRaw(const QString &chat, const QString &pollId,
                                        const QString &voter, const QString &encPayloadB64,
                                        const QString &encIvB64, qint64 stamp) {
    if (!m_wa || chat.isEmpty() || pollId.isEmpty() || encPayloadB64.isEmpty() || encIvB64.isEmpty())
        return;
    const QString bareChat = normalizedJid(chat);
    const HistoryEntry entry = m_history.findByAnyId(bareChat, pollId);
    if (entry.id == 0 || !entry.url.startsWith(QLatin1String("wa-card:"))) {
        const QString key = bareChat + QLatin1Char('|') + pollId;
        auto &queue = m_waPendingPollVotes[key];
        if (queue.size() < 64)
            queue.append({voter, encPayloadB64, encIvB64, stamp});
        return;
    }
    const QJsonObject obj = QJsonDocument::fromJson(entry.url.mid(8).toUtf8()).object();
    if (obj.value(QStringLiteral("type")).toString() != QLatin1String("poll"))
        return;
    const QString secretB64 = obj.value(QStringLiteral("secret")).toString();
    const QString creator = obj.value(QStringLiteral("creator")).toString();
    if (secretB64.isEmpty() || creator.isEmpty())
        return;
    QStringList options;
    for (const QJsonValue &v : obj.value(QStringLiteral("options")).toArray())
        options << v.toString();
    if (options.isEmpty())
        return;
    m_wa->decryptPollVote(bareChat, pollId, creator, voter, secretB64, options,
                          encPayloadB64, encIvB64, stamp);
}

void Backend::applyWhatsAppPollVote(const QString &chat, const QString &pollId,
                                    const QString &voter, const QList<int> &choices) {
    const QString bareChat = normalizedJid(chat);
    QString voterKey = normalizedJid(voter);
    if (voterKey.isEmpty())
        voterKey = m_jid;
    if (m_waLidToPn.contains(voterKey))
        voterKey = m_waLidToPn.value(voterKey);

    const HistoryEntry entry = m_history.findByAnyId(bareChat, pollId);
    if (entry.id == 0 || !entry.url.startsWith(QLatin1String("wa-card:")))
        return;
    QJsonObject obj = QJsonDocument::fromJson(entry.url.mid(8).toUtf8()).object();
    if (obj.value(QStringLiteral("type")).toString() != QLatin1String("poll"))
        return;

    QJsonObject votes = obj.value(QStringLiteral("votes")).toObject();
    if (choices.isEmpty()) {
        votes.remove(voterKey);
    } else {
        QJsonArray arr;
        for (int idx : choices)
            arr.append(idx);
        votes.insert(voterKey, arr);
    }
    obj.insert(QStringLiteral("votes"), votes);

    const QString newUrl = QStringLiteral("wa-card:")
        + QString::fromUtf8(QJsonDocument(obj).toJson(QJsonDocument::Compact));
    m_history.setLink(entry.id, newUrl, entry.xmppId);
    if (bareChat == m_currentChat)
        m_messages.setLink(entry.id, newUrl, entry.xmppId);
}

void Backend::handleWhatsAppPollVoteDecrypted(const QString &chat, const QString &pollId,
                                              const QString &voter, const QList<int> &choices,
                                              qint64 stamp) {
    Q_UNUSED(stamp);
    applyWhatsAppPollVote(chat, pollId, voter, choices);
}

void Backend::handleWhatsAppPollVoted(const QString &chat, const QString &pollId,
                                      const QString &voter, const QList<int> &choices,
                                      bool ok, const QString &error) {
    const QString key = normalizedJid(chat) + QLatin1Char('|') + pollId;
    m_waPollVoting.remove(key);
    if (!ok) {
        setError(error.isEmpty() ? tr("Could not send your vote. Please try again.") : error);
        return;
    }
    applyWhatsAppPollVote(chat, pollId, voter.isEmpty() ? m_jid : voter, choices);
}

void Backend::voteWhatsAppPoll(qint64 messageId, int optionIndex) {
    if (!m_wa || m_waState != QLatin1String("connected")) {
        setError(tr("You're offline, so your vote wasn't sent."));
        return;
    }
    const HistoryEntry entry = m_history.byId(messageId);
    if (entry.id == 0 || !entry.url.startsWith(QLatin1String("wa-card:")))
        return;
    const QJsonObject obj = QJsonDocument::fromJson(entry.url.mid(8).toUtf8()).object();
    if (obj.value(QStringLiteral("type")).toString() != QLatin1String("poll"))
        return;
    const QString secretB64 = obj.value(QStringLiteral("secret")).toString();
    const QString creator = obj.value(QStringLiteral("creator")).toString();
    if (secretB64.isEmpty() || creator.isEmpty()) {
        setError(tr("This poll can't be voted on because its voting key isn't available."));
        return;
    }
    QStringList options;
    for (const QJsonValue &v : obj.value(QStringLiteral("options")).toArray())
        options << v.toString();
    if (optionIndex < 0 || optionIndex >= options.size())
        return;

    const QString key = entry.peer + QLatin1Char('|') + entry.xmppId;
    if (m_waPollVoting.contains(key))
        return;

    const int selectable = obj.value(QStringLiteral("selectable")).toInt(0);
    const QJsonObject votes = obj.value(QStringLiteral("votes")).toObject();
    QList<int> current;
    for (const QJsonValue &v : votes.value(m_jid).toArray())
        current << v.toInt();

    QList<int> next;
    if (selectable == 1) {
        if (!current.contains(optionIndex))
            next << optionIndex;
    } else {
        next = current;
        if (next.contains(optionIndex))
            next.removeAll(optionIndex);
        else if (selectable == 0 || next.size() < selectable)
            next << optionIndex;
        std::sort(next.begin(), next.end());
    }

    m_waPollVoting.insert(key);
    m_wa->votePoll(entry.peer, entry.xmppId, creator, secretB64, options, next);
}

QVariantMap Backend::pollVoteDetails(qint64 messageId) const {
    QVariantMap result;
    const HistoryEntry entry = m_history.byId(messageId);
    if (entry.id == 0 || !entry.url.startsWith(QLatin1String("wa-card:")))
        return result;
    const QJsonObject obj = QJsonDocument::fromJson(entry.url.mid(8).toUtf8()).object();
    if (obj.value(QStringLiteral("type")).toString() != QLatin1String("poll"))
        return result;

    result.insert(QStringLiteral("question"), obj.value(QStringLiteral("question")).toString());
    const QJsonArray optsArr = obj.value(QStringLiteral("options")).toArray();
    const QJsonObject votes = obj.value(QStringLiteral("votes")).toObject();

    QList<QVariantList> perOption(optsArr.size());
    int totalVoters = 0;
    for (auto it = votes.constBegin(); it != votes.constEnd(); ++it) {
        const QJsonArray chosen = it.value().toArray();
        if (chosen.isEmpty())
            continue;
        ++totalVoters;
        const QString voterJid = normalizedJid(it.key());
        const bool isMe = (voterJid == m_jid);
        QString displayName;
        if (isMe) {
            displayName = tr("You");
        } else {
            displayName = senderDisplayName(voterJid);
            if (displayName.isEmpty())
                displayName = voterJid;
        }
        QString avatar;
        if (m_avatars) {
            const QString p = m_avatars->pathFor(voterJid);
            if (!p.isEmpty())
                avatar = fileUrl(p);
        }
        QVariantMap voterMap;
        voterMap.insert(QStringLiteral("jid"), voterJid);
        voterMap.insert(QStringLiteral("name"), displayName);
        voterMap.insert(QStringLiteral("avatar"), avatar);
        for (const QJsonValue &v : chosen) {
            const int idx = v.toInt(-1);
            if (idx >= 0 && idx < perOption.size())
                perOption[idx].append(voterMap);
        }
    }

    QVariantList optionsOut;
    for (int i = 0; i < optsArr.size(); ++i) {
        QVariantMap optMap;
        optMap.insert(QStringLiteral("name"), optsArr.at(i).toString());
        optMap.insert(QStringLiteral("count"), perOption.at(i).size());
        optMap.insert(QStringLiteral("voters"), perOption.at(i));
        optionsOut.append(optMap);
    }
    result.insert(QStringLiteral("options"), optionsOut);
    result.insert(QStringLiteral("totalVoters"), totalVoters);
    return result;
}

void Backend::handleWhatsAppEventResponseRaw(const QString &chat, const QString &eventId,
                                             const QString &responder, const QString &encPayloadB64,
                                             const QString &encIvB64) {
    if (!m_wa || chat.isEmpty() || eventId.isEmpty() || encPayloadB64.isEmpty() || encIvB64.isEmpty())
        return;
    const QString bareChat = normalizedJid(chat);
    const HistoryEntry entry = m_history.findByAnyId(bareChat, eventId);
    if (entry.id == 0 || !entry.url.startsWith(QLatin1String("wa-card:")))
        return;
    const QJsonObject obj = QJsonDocument::fromJson(entry.url.mid(8).toUtf8()).object();
    if (obj.value(QStringLiteral("type")).toString() != QLatin1String("event"))
        return;
    const QString secretB64 = obj.value(QStringLiteral("secret")).toString();
    const QString creator = obj.value(QStringLiteral("creator")).toString();
    if (secretB64.isEmpty() || creator.isEmpty()) {
        qWarning("[omajim-wa] event_response_raw missing secret/creator for eventId=%s",
                 qPrintable(eventId));
        return;
    }
    m_wa->decryptEventResponse(bareChat, eventId, creator, responder, secretB64, encPayloadB64, encIvB64);
}

void Backend::applyWhatsAppEventResponse(const QString &chat, const QString &eventId,
                                         const QString &responder, const QString &status) {
    const QString bareChat = normalizedJid(chat);
    QString who = normalizedJid(responder);
    if (who.isEmpty())
        who = m_jid;
    if (m_waLidToPn.contains(who))
        who = m_waLidToPn.value(who);

    const HistoryEntry entry = m_history.findByAnyId(bareChat, eventId);
    if (entry.id == 0 || !entry.url.startsWith(QLatin1String("wa-card:")))
        return;
    QJsonObject obj = QJsonDocument::fromJson(entry.url.mid(8).toUtf8()).object();
    if (obj.value(QStringLiteral("type")).toString() != QLatin1String("event"))
        return;

    QJsonObject responses = obj.value(QStringLiteral("responses")).toObject();
    if (status.isEmpty())
        responses.remove(who);
    else
        responses.insert(who, status);
    obj.insert(QStringLiteral("responses"), responses);

    const QString newUrl = QStringLiteral("wa-card:")
        + QString::fromUtf8(QJsonDocument(obj).toJson(QJsonDocument::Compact));
    m_history.setLink(entry.id, newUrl, entry.xmppId);
    if (bareChat == m_currentChat)
        m_messages.setLink(entry.id, newUrl, entry.xmppId);
}

void Backend::handleWhatsAppEventResponseDecrypted(const QString &chat, const QString &eventId,
                                                   const QString &responder, const QString &status) {
    applyWhatsAppEventResponse(chat, eventId, responder, status);
}

void Backend::handleWhatsAppEventResponded(const QString &chat, const QString &eventId,
                                           const QString &responder, const QString &status,
                                           bool ok, const QString &error) {
    if (!ok) {
        setError(error.isEmpty() ? tr("Could not send your response. Please try again.") : error);
        return;
    }
    applyWhatsAppEventResponse(chat, eventId, responder.isEmpty() ? m_jid : responder, status);
}

void Backend::respondWhatsAppEvent(qint64 messageId, const QString &status) {
    if (!m_wa || m_waState != QLatin1String("connected")) {
        setError(tr("You're offline, so your response wasn't sent."));
        return;
    }
    const HistoryEntry entry = m_history.byId(messageId);
    if (entry.id == 0 || !entry.url.startsWith(QLatin1String("wa-card:")))
        return;
    const QJsonObject obj = QJsonDocument::fromJson(entry.url.mid(8).toUtf8()).object();
    if (obj.value(QStringLiteral("type")).toString() != QLatin1String("event"))
        return;
    const QString secretB64 = obj.value(QStringLiteral("secret")).toString();
    const QString creator = obj.value(QStringLiteral("creator")).toString();
    if (secretB64.isEmpty() || creator.isEmpty()) {
        setError(tr("This event can't be answered because its key isn't available."));
        return;
    }
    m_wa->respondEvent(entry.peer, entry.xmppId, creator, secretB64, status);
}

void Backend::handleWhatsAppEventCover(const QString &chat, const QString &eventId,
                                       const QString &thumbnailB64, const QString &mediaJson) {
    const QString bareChat = normalizedJid(chat);
    if (bareChat.isEmpty() || eventId.isEmpty() || (thumbnailB64.isEmpty() && mediaJson.isEmpty()))
        return;
    const HistoryEntry entry = m_history.findByAnyId(bareChat, eventId);
    if (entry.id == 0 || !entry.url.startsWith(QLatin1String("wa-card:"))) {
        m_waPendingEventCovers.insert(bareChat + QLatin1Char('|') + eventId,
                                      PendingEventCover{thumbnailB64, mediaJson});
        return;
    }
    QJsonObject obj = QJsonDocument::fromJson(entry.url.mid(8).toUtf8()).object();
    if (obj.value(QStringLiteral("type")).toString() != QLatin1String("event"))
        return;
    bool changed = false;
    if (!thumbnailB64.isEmpty() && obj.value(QStringLiteral("thumbnail")).toString() != thumbnailB64) {
        obj.insert(QStringLiteral("thumbnail"), thumbnailB64);
        changed = true;
    }
    if (!mediaJson.isEmpty() && obj.value(QStringLiteral("cover_media")).toString() != mediaJson) {
        obj.insert(QStringLiteral("cover_media"), mediaJson);
        changed = true;
    }
    if (!changed)
        return;
    const QString newUrl = QStringLiteral("wa-card:")
        + QString::fromUtf8(QJsonDocument(obj).toJson(QJsonDocument::Compact));
    m_history.setLink(entry.id, newUrl, entry.xmppId);
    if (bareChat == m_currentChat) {
        m_messages.setLink(entry.id, newUrl, entry.xmppId);
        HistoryEntry updated = entry;
        updated.url = newUrl;
        ensurePreview(updated);
    }
}

QVariantMap Backend::whatsAppEventDetails(qint64 messageId) const {
    QVariantMap result;
    const HistoryEntry entry = m_history.byId(messageId);
    if (entry.id == 0 || !entry.url.startsWith(QLatin1String("wa-card:")))
        return result;
    const QJsonObject obj = QJsonDocument::fromJson(entry.url.mid(8).toUtf8()).object();
    if (obj.value(QStringLiteral("type")).toString() != QLatin1String("event"))
        return result;

    result.insert(QStringLiteral("messageId"), entry.id);
    result.insert(QStringLiteral("name"), obj.value(QStringLiteral("name")).toString());
    result.insert(QStringLiteral("description"), obj.value(QStringLiteral("description")).toString());
    result.insert(QStringLiteral("start"), obj.value(QStringLiteral("start")).toInteger(0));
    result.insert(QStringLiteral("end"), obj.value(QStringLiteral("end")).toInteger(0));
    result.insert(QStringLiteral("canceled"), obj.value(QStringLiteral("canceled")).toBool(false));
    result.insert(QStringLiteral("location_name"), obj.value(QStringLiteral("location_name")).toString());
    result.insert(QStringLiteral("location_address"), obj.value(QStringLiteral("location_address")).toString());
    if (obj.contains(QStringLiteral("lat")) && obj.contains(QStringLiteral("lon"))) {
        result.insert(QStringLiteral("lat"), obj.value(QStringLiteral("lat")).toDouble());
        result.insert(QStringLiteral("lon"), obj.value(QStringLiteral("lon")).toDouble());
    }
    result.insert(QStringLiteral("join_link"), obj.value(QStringLiteral("join_link")).toString());
    result.insert(QStringLiteral("is_call"), obj.value(QStringLiteral("is_call")).toBool(false));
    const bool isInvite = obj.value(QStringLiteral("invite")).toBool(false);
    result.insert(QStringLiteral("invite"), isInvite);
    const bool canRespond = !isInvite
        && !obj.value(QStringLiteral("canceled")).toBool(false)
        && !obj.value(QStringLiteral("secret")).toString().isEmpty()
        && !obj.value(QStringLiteral("creator")).toString().isEmpty();
    result.insert(QStringLiteral("can_respond"), canRespond);

    QVariantList goingList, maybeList, notGoingList;
    QString myStatus;
    QString organizerJid = normalizedJid(obj.value(QStringLiteral("creator")).toString());
    if (m_waLidToPn.contains(organizerJid))
        organizerJid = m_waLidToPn.value(organizerJid);
    if (organizerJid.isEmpty())
        organizerJid = entry.outgoing ? m_jid
                     : (m_rooms.contains(entry.peer) && !entry.sender.isEmpty() ? entry.sender : entry.peer);

    auto makePerson = [&](const QString &whoJid) {
        const bool isMe = (whoJid == m_jid);
        QString displayName = isMe ? tr("You") : senderDisplayName(whoJid);
        if (displayName.isEmpty())
            displayName = whoJid;
        QString avatar;
        if (m_avatars) {
            const QString p = m_avatars->pathFor(whoJid);
            if (!p.isEmpty())
                avatar = fileUrl(p);
        }
        QVariantMap person;
        person.insert(QStringLiteral("jid"), whoJid);
        person.insert(QStringLiteral("name"), displayName);
        person.insert(QStringLiteral("avatar"), avatar);
        person.insert(QStringLiteral("organizer"), !organizerJid.isEmpty() && whoJid == organizerJid);
        return person;
    };

    bool organizerSeen = false;
    const QJsonObject responses = obj.value(QStringLiteral("responses")).toObject();
    for (auto it = responses.constBegin(); it != responses.constEnd(); ++it) {
        const QString status = it.value().toString();
        QString whoJid = normalizedJid(it.key());
        if (m_waLidToPn.contains(whoJid))
            whoJid = m_waLidToPn.value(whoJid);
        if (whoJid == m_jid)
            myStatus = status;
        if (!organizerJid.isEmpty() && whoJid == organizerJid)
            organizerSeen = true;
        const QVariantMap person = makePerson(whoJid);
        if (status == QLatin1String("going"))
            goingList.append(person);
        else if (status == QLatin1String("maybe"))
            maybeList.append(person);
        else if (status == QLatin1String("not_going"))
            notGoingList.append(person);
    }
    if (!organizerSeen && !organizerJid.isEmpty()) {
        if (organizerJid == m_jid && myStatus.isEmpty())
            myStatus = QStringLiteral("going");
        goingList.prepend(makePerson(organizerJid));
    }
    result.insert(QStringLiteral("my_status"), myStatus);
    QVariantList groups;
    groups.append(QVariantMap{{QStringLiteral("status"), QStringLiteral("going")},
                              {QStringLiteral("label"), tr("Going")},
                              {QStringLiteral("people"), goingList}});
    groups.append(QVariantMap{{QStringLiteral("status"), QStringLiteral("maybe")},
                              {QStringLiteral("label"), tr("Maybe")},
                              {QStringLiteral("people"), maybeList}});
    groups.append(QVariantMap{{QStringLiteral("status"), QStringLiteral("not_going")},
                              {QStringLiteral("label"), tr("Not going")},
                              {QStringLiteral("people"), notGoingList}});
    result.insert(QStringLiteral("groups"), groups);
    result.insert(QStringLiteral("total_responses"),
                  goingList.size() + maybeList.size() + notGoingList.size());
    return result;
}

void Backend::addWhatsAppEventToCalendar(qint64 messageId) {
    const HistoryEntry entry = m_history.byId(messageId);
    if (entry.id == 0 || !entry.url.startsWith(QLatin1String("wa-card:")))
        return;
    const QJsonObject obj = QJsonDocument::fromJson(entry.url.mid(8).toUtf8()).object();
    if (obj.value(QStringLiteral("type")).toString() != QLatin1String("event"))
        return;

    const QString name = obj.value(QStringLiteral("name")).toString(tr("Event"));
    const QString desc = obj.value(QStringLiteral("description")).toString();
    const qint64 startSec = obj.value(QStringLiteral("start")).toInteger(0);
    if (startSec <= 0)
        return;
    const qint64 endSec = obj.value(QStringLiteral("end")).toInteger(0) > startSec
        ? obj.value(QStringLiteral("end")).toInteger(0)
        : startSec + 3600;
    const QString locName = obj.value(QStringLiteral("location_name")).toString();
    const QString locAddr = obj.value(QStringLiteral("location_address")).toString();
    const QString location = (!locName.isEmpty() && !locAddr.isEmpty())
        ? (locName + QStringLiteral(" - ") + locAddr)
        : (!locName.isEmpty() ? locName : locAddr);
    const QString link = obj.value(QStringLiteral("join_link")).toString();

    auto esc = [](QString s) {
        s.replace(QLatin1Char('\\'), QLatin1String("\\\\"));
        s.replace(QLatin1Char(';'), QLatin1String("\\;"));
        s.replace(QLatin1Char(','), QLatin1String("\\,"));
        s.replace(QLatin1String("\r\n"), QLatin1String("\\n"));
        s.replace(QLatin1Char('\n'), QLatin1String("\\n"));
        return s;
    };
    const QString fmt = QStringLiteral("yyyyMMdd'T'HHmmss'Z'");
    const QString dtStart = QDateTime::fromSecsSinceEpoch(startSec, QTimeZone::utc()).toString(fmt);
    const QString dtEnd = QDateTime::fromSecsSinceEpoch(endSec, QTimeZone::utc()).toString(fmt);
    const QString dtStamp = QDateTime::currentDateTimeUtc().toString(fmt);
    const QString uid = (entry.xmppId.isEmpty() ? QString::number(entry.id) : entry.xmppId)
        + QStringLiteral("@omajim");

    QString ics;
    ics += QStringLiteral("BEGIN:VCALENDAR\r\n");
    ics += QStringLiteral("VERSION:2.0\r\n");
    ics += QStringLiteral("PRODID:-//Omajim//WhatsApp Event//EN\r\n");
    ics += QStringLiteral("BEGIN:VEVENT\r\n");
    ics += QStringLiteral("UID:") + uid + QStringLiteral("\r\n");
    ics += QStringLiteral("DTSTAMP:") + dtStamp + QStringLiteral("\r\n");
    ics += QStringLiteral("DTSTART:") + dtStart + QStringLiteral("\r\n");
    ics += QStringLiteral("DTEND:") + dtEnd + QStringLiteral("\r\n");
    ics += QStringLiteral("SUMMARY:") + esc(name) + QStringLiteral("\r\n");
    if (!desc.isEmpty())
        ics += QStringLiteral("DESCRIPTION:") + esc(desc) + QStringLiteral("\r\n");
    if (!location.isEmpty())
        ics += QStringLiteral("LOCATION:") + esc(location) + QStringLiteral("\r\n");
    if (!link.isEmpty())
        ics += QStringLiteral("URL:") + link + QStringLiteral("\r\n");
    ics += QStringLiteral("END:VEVENT\r\n");
    ics += QStringLiteral("END:VCALENDAR\r\n");

    const QString dir = QStandardPaths::writableLocation(QStandardPaths::TempLocation);
    const QString safeId = entry.xmppId.isEmpty() ? QString::number(entry.id) : entry.xmppId;
    const QString filePath = QDir(dir).filePath(QStringLiteral("omajim-event-") + safeId + QStringLiteral(".ics"));
    QFile f(filePath);
    if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        f.write(ics.toUtf8());
        f.close();
        QDesktopServices::openUrl(QUrl::fromLocalFile(filePath));
    }
}
