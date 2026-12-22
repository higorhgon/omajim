#include "backend.h"
#include "files.h"
#include "whatsappclient.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMimeDatabase>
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
        handleWhatsAppChat(c.value(QStringLiteral("jid")).toString(),
                           c.value(QStringLiteral("name")).toString(),
                           c.value(QStringLiteral("is_group")).toBool(),
                           c.value(QStringLiteral("last_activity")).toLongLong(),
                           c.value(QStringLiteral("unread")).toInt());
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
    if (unread > 0 && lastActivity > 0 && bare != m_currentChat) {
        m_contacts.setUnread(bare, unread);
        m_history.setUnread(bare, unread);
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

    if (m_history.contains(chat, id, id, body)) {
        const bool upgradeSender = isGroup && !outgoing && sender.contains(QLatin1Char('@'));
        const bool upgradeThumb = !media.isEmpty()
            && media.value(QStringLiteral("media_json")).toString().contains(QLatin1String("\"thumbnail\""));
        if (upgradeSender || upgradeThumb) {
            const HistoryEntry existing = m_history.findByAnyId(chat, id);
            if (existing.id != 0) {
                if (upgradeSender && !existing.sender.contains(QLatin1Char('@'))) {
                    m_history.setSender(existing.id, sender);
                    if (chat == m_currentChat)
                        m_reloadCurrentChat = true;
                }
                if (upgradeThumb && !existing.url.contains(QLatin1String("\"thumbnail\""))) {
                    const QString newUrl = QStringLiteral("wa-media:") + media.value(QStringLiteral("media_json")).toString();
                    m_history.setLink(existing.id, newUrl, id);
                    if (chat == m_currentChat) {
                        m_messages.setLink(existing.id, newUrl, id);
                        HistoryEntry updated = existing;
                        updated.url = newUrl;
                        ensurePreview(updated);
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
    }

    const Delivery delivery = isHistory ? Delivery::ArchivedSilently : Delivery::Live;
    addEntry(entry, delivery);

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
    if (bare == m_currentChat)
        m_messages.applyCorrection(target.id, body);
}

void Backend::handleWhatsAppReaction(const QString &chat, const QString &messageId,
                                     const QString &sender, const QString &emoji) {
    const QString bare = normalizedJid(chat);
    const QString from = normalizedJid(sender);
    if (bare.isEmpty() || messageId.isEmpty())
        return;
    QStringList emojis;
    if (!emoji.isEmpty())
        emojis << emoji;
    m_history.setReaction(bare, messageId, from, emojis);
    if (bare == m_currentChat) {
        const HistoryEntry entry = m_history.findByAnyId(bare, messageId);
        if (entry.id != 0)
            decorate(entry);
    }
}

void Backend::handleWhatsAppReceipt(const QString &chat, const QStringList &messageIds,
                                    const QString &kind) {
    const QString bare = normalizedJid(chat);
    if (kind == QLatin1String("read_self")) {
        clearUnread(bare);
        m_waUnreadIds.remove(bare);
        return;
    }
    for (const QString &id : messageIds) {
        if (kind == QLatin1String("read")) {
            QDateTime upto = m_history.markReadUpTo(bare, id);
            if (upto.isValid()) {
                if (bare == m_currentChat)
                    m_messages.markReadUpTo(upto);
            } else if (!m_currentChat.isEmpty() && bare != m_currentChat) {
                upto = m_history.markReadUpTo(m_currentChat, id);
                if (upto.isValid())
                    m_messages.markReadUpTo(upto);
            }
        } else {
            if (m_history.markDelivered(bare, id)) {
                if (bare == m_currentChat)
                    m_messages.markDelivered(id);
            } else if (!m_currentChat.isEmpty() && bare != m_currentChat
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
    if (entry.id == 0 || !entry.url.startsWith(QLatin1String("wa-media:")))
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
    if (histId == 0)
        return;
    if (ok) {
        m_messages.setProgress(histId, 1.0);
        updateTransfer(histId, QStringLiteral("done"), path);
        const HistoryEntry updated = m_history.byId(histId);
        if (updated.id != 0 && updated.peer == m_currentChat)
            ensurePreview(updated);
    } else {
        updateTransfer(histId, QStringLiteral("failed"), {});
        if (!error.isEmpty())
            setError(tr("Media download failed: %1").arg(error));
    }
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

void Backend::downloadWhatsAppFile(qint64 messageId) {
    if (!m_wa || m_waState != QLatin1String("connected")) {
        setError(tr("You're offline, so the file couldn't be downloaded."));
        return;
    }
    const HistoryEntry entry = m_history.byId(messageId);
    if (entry.id == 0 || !entry.url.startsWith(QLatin1String("wa-media:")))
        return;
    if (m_waDownloads.contains(entry.xmppId))
        return;

    const QString directory = downloadDirectory();
    if (!QDir().mkpath(directory)) {
        setError(tr("The download folder %1 can't be created.").arg(directory));
        return;
    }
    const QString suggested = Files::safeFileName(entry.body.isEmpty() ? QStringLiteral("file") : entry.body);
    const QString path = Files::uniquePath(directory, suggested);
    const QString mediaJson = entry.url.mid(9); // strip "wa-media:"

    m_waDownloads.insert(entry.xmppId, messageId);
    updateTransfer(messageId, QStringLiteral("downloading"), path);
    m_wa->downloadMedia(entry.xmppId, entry.peer, mediaJson, path);
}
