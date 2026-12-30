#include "whatsappclient.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMetaObject>

#ifdef OMAJIM_HAS_WHATSAPP
#include "omajim_wa.h"
#endif

WhatsAppClient::WhatsAppClient(QObject *parent) : QObject(parent) {}

WhatsAppClient::~WhatsAppClient() {
    stop();
}

bool WhatsAppClient::isAvailable() {
#ifdef OMAJIM_HAS_WHATSAPP
    return true;
#else
    return false;
#endif
}

void WhatsAppClient::eventTrampoline(void *userdata, const char *jsonUtf8) {
    if (!userdata || !jsonUtf8)
        return;
    auto *self = static_cast<WhatsAppClient *>(userdata);
    QByteArray copy(jsonUtf8);
    QMetaObject::invokeMethod(
        self,
        [self, copy = std::move(copy)]() { self->handleEventJson(copy); },
        Qt::QueuedConnection);
}

void WhatsAppClient::start(const QString &dataDir, const QString &deviceName) {
#ifdef OMAJIM_HAS_WHATSAPP
    if (!m_handle) {
        const QByteArray dirBytes = dataDir.toUtf8();
        const QByteArray nameBytes = deviceName.toUtf8();
        m_handle = omajim_wa_create(dirBytes.constData(), nameBytes.constData(),
                                    &WhatsAppClient::eventTrampoline, this);
        if (!m_handle) {
            emit statusChanged(QStringLiteral("failed"), {}, {}, {}, {},
                               QStringLiteral("Could not initialize WhatsApp runtime"));
            return;
        }
    }
    sendCommand({{QStringLiteral("cmd"), QStringLiteral("start")}});
#else
    Q_UNUSED(dataDir);
    Q_UNUSED(deviceName);
    emit statusChanged(QStringLiteral("failed"), {}, {}, {}, {},
                       QStringLiteral("WhatsApp support was not compiled into this build"));
#endif
}

void WhatsAppClient::stop() {
#ifdef OMAJIM_HAS_WHATSAPP
    if (m_handle) {
        OmajimWaHandle *handle = m_handle;
        m_handle = nullptr;
        omajim_wa_destroy(handle);
    }
#endif
}

void WhatsAppClient::logout() {
    sendCommand({{QStringLiteral("cmd"), QStringLiteral("logout")}});
}

void WhatsAppClient::pairPhone(const QString &phone) {
    sendCommand({{QStringLiteral("cmd"), QStringLiteral("pair_phone")},
                 {QStringLiteral("phone"), phone}});
}

void WhatsAppClient::sendText(const QString &clientId, const QString &chat, const QString &text,
                              const QString &replyId, const QString &replySender,
                              const QString &replyBody) {
    QVariantMap cmd{{QStringLiteral("cmd"), QStringLiteral("send_text")},
                    {QStringLiteral("client_id"), clientId},
                    {QStringLiteral("chat"), chat},
                    {QStringLiteral("text"), text}};
    if (!replyId.isEmpty()) {
        cmd.insert(QStringLiteral("reply_id"), replyId);
        if (!replySender.isEmpty())
            cmd.insert(QStringLiteral("reply_sender"), replySender);
        if (!replyBody.isEmpty())
            cmd.insert(QStringLiteral("reply_body"), replyBody);
    }
    sendCommand(cmd);
}

void WhatsAppClient::revokeMessage(const QString &chat, const QString &messageId) {
    sendCommand({{QStringLiteral("cmd"), QStringLiteral("revoke_message")},
                 {QStringLiteral("chat"), chat},
                 {QStringLiteral("message_id"), messageId}});
}

void WhatsAppClient::editText(const QString &chat, const QString &messageId, const QString &text) {
    sendCommand({{QStringLiteral("cmd"), QStringLiteral("edit_text")},
                 {QStringLiteral("chat"), chat},
                 {QStringLiteral("message_id"), messageId},
                 {QStringLiteral("text"), text}});
}

void WhatsAppClient::sendReaction(const QString &chat, const QString &messageId, bool fromMe,
                                  const QString &sender, const QString &emoji) {
    QVariantMap cmd{{QStringLiteral("cmd"), QStringLiteral("send_reaction")},
                    {QStringLiteral("chat"), chat},
                    {QStringLiteral("message_id"), messageId},
                    {QStringLiteral("from_me"), fromMe},
                    {QStringLiteral("emoji"), emoji}};
    if (!sender.isEmpty())
        cmd.insert(QStringLiteral("sender"), sender);
    sendCommand(cmd);
}

void WhatsAppClient::sendFile(const QString &clientId, const QString &chat, const QString &path,
                              const QString &caption, bool isImage, bool isSticker) {
    QVariantMap cmd{{QStringLiteral("cmd"), QStringLiteral("send_file")},
                    {QStringLiteral("client_id"), clientId},
                    {QStringLiteral("chat"), chat},
                    {QStringLiteral("path"), path},
                    {QStringLiteral("is_image"), isImage},
                    {QStringLiteral("is_sticker"), isSticker}};
    if (!caption.isEmpty())
        cmd.insert(QStringLiteral("caption"), caption);
    sendCommand(cmd);
}

void WhatsAppClient::downloadMedia(const QString &messageId, const QString &chat,
                                   const QString &mediaJson, const QString &destPath,
                                   bool fromMe, const QString &sender) {
    QVariantMap cmd{{QStringLiteral("cmd"), QStringLiteral("download_media")},
                    {QStringLiteral("message_id"), messageId},
                    {QStringLiteral("chat"), chat},
                    {QStringLiteral("media_json"), mediaJson},
                    {QStringLiteral("dest_path"), destPath},
                    {QStringLiteral("from_me"), fromMe}};
    if (!sender.isEmpty())
        cmd.insert(QStringLiteral("sender"), sender);
    sendCommand(cmd);
}

void WhatsAppClient::fetchPreview(const QString &messageId, const QString &chat,
                                  const QString &mediaJson, const QString &destPath) {
    sendCommand({{QStringLiteral("cmd"), QStringLiteral("fetch_preview")},
                 {QStringLiteral("message_id"), messageId},
                 {QStringLiteral("chat"), chat},
                 {QStringLiteral("media_json"), mediaJson},
                 {QStringLiteral("dest_path"), destPath}});
}

void WhatsAppClient::sendTyping(const QString &chat, bool composing) {
    sendCommand({{QStringLiteral("cmd"), QStringLiteral("send_typing")},
                 {QStringLiteral("chat"), chat},
                 {QStringLiteral("composing"), composing}});
}

void WhatsAppClient::markRead(const QString &chat, const QStringList &messageIds,
                              const QString &sender) {
    QVariantMap cmd{{QStringLiteral("cmd"), QStringLiteral("mark_read")},
                    {QStringLiteral("chat"), chat},
                    {QStringLiteral("message_ids"), messageIds}};
    if (!sender.isEmpty())
        cmd.insert(QStringLiteral("sender"), sender);
    sendCommand(cmd);
}

void WhatsAppClient::markPlayed(const QString &chat, const QString &messageId,
                                const QString &sender) {
    QVariantMap cmd{{QStringLiteral("cmd"), QStringLiteral("mark_played")},
                    {QStringLiteral("chat"), chat},
                    {QStringLiteral("message_id"), messageId}};
    if (!sender.isEmpty())
        cmd.insert(QStringLiteral("sender"), sender);
    sendCommand(cmd);
}

void WhatsAppClient::playVoice(const QString &id, const QString &path, double speed) {
    sendCommand({{QStringLiteral("cmd"), QStringLiteral("play_voice")},
                 {QStringLiteral("id"), id},
                 {QStringLiteral("path"), path},
                 {QStringLiteral("speed"), speed}});
}

void WhatsAppClient::seekVoice(const QString &id, const QString &path, double fraction, double speed) {
    sendCommand({{QStringLiteral("cmd"), QStringLiteral("seek_voice")},
                 {QStringLiteral("id"), id},
                 {QStringLiteral("path"), path},
                 {QStringLiteral("fraction"), fraction},
                 {QStringLiteral("speed"), speed}});
}

void WhatsAppClient::setVoiceSpeed(double speed) {
    sendCommand({{QStringLiteral("cmd"), QStringLiteral("set_voice_speed")},
                 {QStringLiteral("speed"), speed}});
}

void WhatsAppClient::stopVoice() {
    sendCommand({{QStringLiteral("cmd"), QStringLiteral("stop_voice")}});
}

void WhatsAppClient::analyzeVoice(const QString &id, const QString &chat, const QString &path) {
    sendCommand({{QStringLiteral("cmd"), QStringLiteral("analyze_voice")},
                 {QStringLiteral("id"), id},
                 {QStringLiteral("chat"), chat},
                 {QStringLiteral("path"), path}});
}

void WhatsAppClient::fetchAvatar(const QString &jid, const QString &destPath) {
    sendCommand({{QStringLiteral("cmd"), QStringLiteral("fetch_avatar")},
                 {QStringLiteral("jid"), jid},
                 {QStringLiteral("dest_path"), destPath}});
}

void WhatsAppClient::setPresence(bool available) {
    sendCommand({{QStringLiteral("cmd"), QStringLiteral("set_presence")},
                 {QStringLiteral("available"), available}});
}

void WhatsAppClient::setChatArchived(const QString &chat, bool archived) {
    sendCommand({{QStringLiteral("cmd"), QStringLiteral("set_archived")},
                 {QStringLiteral("chat"), chat},
                 {QStringLiteral("archived"), archived}});
}

void WhatsAppClient::setChatPinned(const QString &chat, bool pinned) {
    sendCommand({{QStringLiteral("cmd"), QStringLiteral("set_pinned")},
                 {QStringLiteral("chat"), chat},
                 {QStringLiteral("pinned"), pinned}});
}

void WhatsAppClient::fetchGroupInfo(const QString &chat) {
    sendCommand({{QStringLiteral("cmd"), QStringLiteral("fetch_group_info")},
                 {QStringLiteral("chat"), chat}});
}

void WhatsAppClient::startChat(const QString &phone) {
    sendCommand({{QStringLiteral("cmd"), QStringLiteral("start_chat")},
                 {QStringLiteral("phone"), phone}});
}

void WhatsAppClient::votePoll(const QString &chat, const QString &pollId, const QString &creator,
                              const QString &secretB64, const QStringList &options,
                              const QList<int> &selectedIndices) {
    QVariantList idxList;
    idxList.reserve(selectedIndices.size());
    for (int i : selectedIndices)
        idxList << i;
    sendCommand({{QStringLiteral("cmd"), QStringLiteral("vote_poll")},
                 {QStringLiteral("chat"), chat},
                 {QStringLiteral("poll_id"), pollId},
                 {QStringLiteral("creator"), creator},
                 {QStringLiteral("secret_b64"), secretB64},
                 {QStringLiteral("options"), options},
                 {QStringLiteral("selected_indices"), idxList}});
}

void WhatsAppClient::decryptPollVote(const QString &chat, const QString &pollId,
                                     const QString &creator, const QString &voter,
                                     const QString &secretB64, const QStringList &options,
                                     const QString &encPayloadB64, const QString &encIvB64,
                                     qint64 stamp) {
    sendCommand({{QStringLiteral("cmd"), QStringLiteral("decrypt_poll_vote")},
                 {QStringLiteral("chat"), chat},
                 {QStringLiteral("poll_id"), pollId},
                 {QStringLiteral("creator"), creator},
                 {QStringLiteral("voter"), voter},
                 {QStringLiteral("secret_b64"), secretB64},
                 {QStringLiteral("options"), options},
                 {QStringLiteral("enc_payload_b64"), encPayloadB64},
                 {QStringLiteral("enc_iv_b64"), encIvB64},
                 {QStringLiteral("stamp"), stamp}});
}

void WhatsAppClient::fetchHistory(const QString &chat, const QString &anchorId, bool anchorFromMe,
                                  qint64 anchorTimestamp, int count,
                                  const QString &messageId, bool messageFromMe,
                                  const QString &messageSender) {
    QVariantMap cmd{{QStringLiteral("cmd"), QStringLiteral("fetch_history")},
                    {QStringLiteral("chat"), chat},
                    {QStringLiteral("anchor_id"), anchorId},
                    {QStringLiteral("anchor_from_me"), anchorFromMe},
                    {QStringLiteral("anchor_timestamp"), anchorTimestamp},
                    {QStringLiteral("count"), count}};
    if (!messageId.isEmpty()) {
        cmd.insert(QStringLiteral("message_id"), messageId);
        cmd.insert(QStringLiteral("message_from_me"), messageFromMe);
        if (!messageSender.isEmpty())
            cmd.insert(QStringLiteral("message_sender"), messageSender);
    }
    sendCommand(cmd);
}

void WhatsAppClient::respondEvent(const QString &chat, const QString &eventId,
                                  const QString &creator, const QString &secretB64,
                                  const QString &status) {
    sendCommand({{QStringLiteral("cmd"), QStringLiteral("respond_event")},
                 {QStringLiteral("chat"), chat},
                 {QStringLiteral("event_id"), eventId},
                 {QStringLiteral("creator"), creator},
                 {QStringLiteral("secret_b64"), secretB64},
                 {QStringLiteral("status"), status}});
}

void WhatsAppClient::decryptEventResponse(const QString &chat, const QString &eventId,
                                          const QString &creator, const QString &responder,
                                          const QString &secretB64, const QString &encPayloadB64,
                                          const QString &encIvB64) {
    sendCommand({{QStringLiteral("cmd"), QStringLiteral("decrypt_event_response")},
                 {QStringLiteral("chat"), chat},
                 {QStringLiteral("event_id"), eventId},
                 {QStringLiteral("creator"), creator},
                 {QStringLiteral("responder"), responder},
                 {QStringLiteral("secret_b64"), secretB64},
                 {QStringLiteral("enc_payload_b64"), encPayloadB64},
                 {QStringLiteral("enc_iv_b64"), encIvB64}});
}

void WhatsAppClient::sendCommand(const QVariantMap &cmd) {
#ifdef OMAJIM_HAS_WHATSAPP
    if (!m_handle)
        return;
    const QByteArray payload = QJsonDocument::fromVariant(cmd).toJson(QJsonDocument::Compact);
    omajim_wa_send_command(m_handle, payload.constData());
#else
    Q_UNUSED(cmd);
#endif
}

void WhatsAppClient::handleEventJson(const QByteArray &json) {
    const QJsonDocument doc = QJsonDocument::fromJson(json);
    if (!doc.isObject())
        return;
    const QJsonObject obj = doc.object();
    const QString ev = obj.value(QStringLiteral("event")).toString();

    if (ev == QLatin1String("status")) {
        emit statusChanged(obj.value(QStringLiteral("state")).toString(),
                           obj.value(QStringLiteral("qr")).toString(),
                           obj.value(QStringLiteral("pair_code")).toString(),
                           obj.value(QStringLiteral("own_jid")).toString(),
                           obj.value(QStringLiteral("own_name")).toString(),
                           obj.value(QStringLiteral("error")).toString());
    } else if (ev == QLatin1String("chat")) {
        emit chatReceived(obj.value(QStringLiteral("jid")).toString(),
                          obj.value(QStringLiteral("name")).toString(),
                          obj.value(QStringLiteral("is_group")).toBool(),
                          obj.value(QStringLiteral("last_activity")).toInteger(0),
                          obj.value(QStringLiteral("unread")).toInt(0));
    } else if (ev == QLatin1String("contact")) {
        emit contactReceived(obj.value(QStringLiteral("jid")).toString(),
                             obj.value(QStringLiteral("name")).toString(),
                             obj.value(QStringLiteral("is_book")).toBool());
    } else if (ev == QLatin1String("avatar")) {
        emit avatarReceived(obj.value(QStringLiteral("jid")).toString(),
                            obj.value(QStringLiteral("path")).toString());
    } else if (ev == QLatin1String("message")) {
        emit messageReceived(obj.toVariantMap());
    } else if (ev == QLatin1String("message_sent")) {
        emit messageSent(obj.value(QStringLiteral("client_id")).toString(),
                         obj.value(QStringLiteral("id")).toString(),
                         obj.value(QStringLiteral("chat")).toString(),
                         obj.value(QStringLiteral("stamp")).toInteger(0));
    } else if (ev == QLatin1String("message_failed")) {
        emit messageFailed(obj.value(QStringLiteral("client_id")).toString(),
                           obj.value(QStringLiteral("chat")).toString(),
                           obj.value(QStringLiteral("error")).toString());
    } else if (ev == QLatin1String("message_edited")) {
        emit messageEdited(obj.value(QStringLiteral("chat")).toString(),
                           obj.value(QStringLiteral("id")).toString(),
                           obj.value(QStringLiteral("body")).toString());
    } else if (ev == QLatin1String("message_revoked")) {
        emit messageRevoked(obj.value(QStringLiteral("chat")).toString(),
                            obj.value(QStringLiteral("id")).toString());
    } else if (ev == QLatin1String("reaction")) {
        emit reactionReceived(obj.value(QStringLiteral("chat")).toString(),
                              obj.value(QStringLiteral("message_id")).toString(),
                              obj.value(QStringLiteral("sender")).toString(),
                              obj.value(QStringLiteral("emoji")).toString(),
                              obj.value(QStringLiteral("outgoing")).toBool(),
                              obj.value(QStringLiteral("live")).toBool());
    } else if (ev == QLatin1String("receipt")) {
        QStringList ids;
        const QJsonArray arr = obj.value(QStringLiteral("message_ids")).toArray();
        ids.reserve(arr.size());
        for (const QJsonValue &v : arr)
            ids << v.toString();
        emit receiptReceived(obj.value(QStringLiteral("chat")).toString(), ids,
                             obj.value(QStringLiteral("kind")).toString(),
                             obj.value(QStringLiteral("until")).toInteger(0),
                             obj.value(QStringLiteral("reader")).toString());
    } else if (ev == QLatin1String("typing")) {
        emit typingReceived(obj.value(QStringLiteral("chat")).toString(),
                            obj.value(QStringLiteral("sender")).toString(),
                            obj.value(QStringLiteral("composing")).toBool());
    } else if (ev == QLatin1String("presence")) {
        emit presenceReceived(obj.value(QStringLiteral("jid")).toString(),
                              obj.value(QStringLiteral("online")).toBool(),
                              obj.value(QStringLiteral("last_seen")).toInteger(0));
    } else if (ev == QLatin1String("media_downloaded")) {
        emit mediaDownloaded(obj.value(QStringLiteral("id")).toString(),
                             obj.value(QStringLiteral("chat")).toString(),
                             obj.value(QStringLiteral("path")).toString(),
                             obj.value(QStringLiteral("ok")).toBool(),
                             obj.value(QStringLiteral("error")).toString());
    } else if (ev == QLatin1String("group_participants")) {
        QStringList people;
        const QJsonArray arr = obj.value(QStringLiteral("participants")).toArray();
        people.reserve(arr.size());
        for (const QJsonValue &v : arr)
            people << v.toString();
        emit groupParticipantsReceived(obj.value(QStringLiteral("chat")).toString(),
                                       obj.value(QStringLiteral("subject")).toString(), people);
    } else if (ev == QLatin1String("chat_started")) {
        emit chatStarted(obj.value(QStringLiteral("phone")).toString(),
                         obj.value(QStringLiteral("jid")).toString(),
                         obj.value(QStringLiteral("error")).toString());
    } else if (ev == QLatin1String("history_batch")) {
        emit historyBatchReceived(obj.value(QStringLiteral("contacts")).toArray().toVariantList(),
                                  obj.value(QStringLiteral("chats")).toArray().toVariantList(),
                                  obj.value(QStringLiteral("messages")).toArray().toVariantList());
    } else if (ev == QLatin1String("lid_mapping")) {
        emit lidMappingReceived(obj.value(QStringLiteral("lid")).toString(),
                                obj.value(QStringLiteral("pn")).toString());
    } else if (ev == QLatin1String("preview_ready")) {
        emit previewReady(obj.value(QStringLiteral("id")).toString(),
                          obj.value(QStringLiteral("chat")).toString(),
                          obj.value(QStringLiteral("path")).toString());
    } else if (ev == QLatin1String("voice_state")) {
        QVariantList bars;
        const QJsonArray arr = obj.value(QStringLiteral("waveform")).toArray();
        bars.reserve(arr.size());
        for (const QJsonValue &v : arr)
            bars << v.toInt();
        emit voiceStateChanged(obj.value(QStringLiteral("id")).toString(),
                               obj.value(QStringLiteral("state")).toString(),
                               obj.value(QStringLiteral("position_ms")).toInteger(0),
                               obj.value(QStringLiteral("duration_ms")).toInteger(0),
                               obj.value(QStringLiteral("speed")).toDouble(1.0),
                               bars);
    } else if (ev == QLatin1String("voice_analyzed")) {
        QVariantList bars;
        const QJsonArray arr = obj.value(QStringLiteral("waveform")).toArray();
        bars.reserve(arr.size());
        for (const QJsonValue &v : arr)
            bars << v.toInt();
        emit voiceAnalyzed(obj.value(QStringLiteral("id")).toString(),
                           obj.value(QStringLiteral("chat")).toString(),
                           obj.value(QStringLiteral("seconds")).toInt(0),
                           bars);
    } else if (ev == QLatin1String("chat_flags")) {
        const int muted = obj.contains(QStringLiteral("muted"))
            ? (obj.value(QStringLiteral("muted")).toBool() ? 1 : 0) : -1;
        const int archived = obj.contains(QStringLiteral("archived"))
            ? (obj.value(QStringLiteral("archived")).toBool() ? 1 : 0) : -1;
        const qint64 pinned = obj.contains(QStringLiteral("pinned"))
            ? qMax<qint64>(0, obj.value(QStringLiteral("pinned")).toInteger()) : -1;
        emit chatFlagsChanged(obj.value(QStringLiteral("chat")).toString(), muted, archived, pinned);
    } else if (ev == QLatin1String("chat_action_failed")) {
        emit chatActionFailed(obj.value(QStringLiteral("chat")).toString(),
                              obj.value(QStringLiteral("action")).toString(),
                              obj.value(QStringLiteral("value")).toBool(),
                              obj.value(QStringLiteral("error")).toString());
    } else if (ev == QLatin1String("poll_vote_raw")) {
        emit pollVoteRawReceived(obj.value(QStringLiteral("chat")).toString(),
                                 obj.value(QStringLiteral("poll_id")).toString(),
                                 obj.value(QStringLiteral("voter")).toString(),
                                 obj.value(QStringLiteral("enc_payload_b64")).toString(),
                                 obj.value(QStringLiteral("enc_iv_b64")).toString(),
                                 obj.value(QStringLiteral("stamp")).toInteger(0));
    } else if (ev == QLatin1String("poll_vote_decrypted")) {
        QList<int> choices;
        for (const QJsonValue &v : obj.value(QStringLiteral("choices")).toArray())
            choices << v.toInt();
        emit pollVoteDecrypted(obj.value(QStringLiteral("chat")).toString(),
                               obj.value(QStringLiteral("poll_id")).toString(),
                               obj.value(QStringLiteral("voter")).toString(),
                               choices,
                               obj.value(QStringLiteral("stamp")).toInteger(0));
    } else if (ev == QLatin1String("poll_voted")) {
        QList<int> choices;
        for (const QJsonValue &v : obj.value(QStringLiteral("choices")).toArray())
            choices << v.toInt();
        emit pollVoted(obj.value(QStringLiteral("chat")).toString(),
                       obj.value(QStringLiteral("poll_id")).toString(),
                       obj.value(QStringLiteral("voter")).toString(),
                       choices,
                       obj.value(QStringLiteral("ok")).toBool(),
                       obj.value(QStringLiteral("error")).toString());
    } else if (ev == QLatin1String("event_response_raw")) {
        emit eventResponseRawReceived(obj.value(QStringLiteral("chat")).toString(),
                                      obj.value(QStringLiteral("event_id")).toString(),
                                      obj.value(QStringLiteral("responder")).toString(),
                                      obj.value(QStringLiteral("enc_payload_b64")).toString(),
                                      obj.value(QStringLiteral("enc_iv_b64")).toString());
    } else if (ev == QLatin1String("event_response_decrypted")) {
        emit eventResponseDecrypted(obj.value(QStringLiteral("chat")).toString(),
                                    obj.value(QStringLiteral("event_id")).toString(),
                                    obj.value(QStringLiteral("responder")).toString(),
                                    obj.value(QStringLiteral("status")).toString());
    } else if (ev == QLatin1String("event_responded")) {
        emit eventResponded(obj.value(QStringLiteral("chat")).toString(),
                            obj.value(QStringLiteral("event_id")).toString(),
                            obj.value(QStringLiteral("responder")).toString(),
                            obj.value(QStringLiteral("status")).toString(),
                            obj.value(QStringLiteral("ok")).toBool(),
                            obj.value(QStringLiteral("error")).toString());
    } else if (ev == QLatin1String("event_cover")) {
        emit eventCoverReceived(obj.value(QStringLiteral("chat")).toString(),
                                obj.value(QStringLiteral("event_id")).toString(),
                                obj.value(QStringLiteral("thumbnail_b64")).toString(),
                                obj.value(QStringLiteral("media_json")).toString());
    }
}
