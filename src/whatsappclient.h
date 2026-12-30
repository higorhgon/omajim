#pragma once

#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariantMap>

struct OmajimWaHandle;

// Thread-safe Qt wrapper around the Rust whatsapp-rust staticlib (omajim_wa).
// All signals are emitted on the Qt thread that owns this QObject.
class WhatsAppClient : public QObject {
    Q_OBJECT

public:
    explicit WhatsAppClient(QObject *parent = nullptr);
    ~WhatsAppClient() override;

    static bool isAvailable();

    void start(const QString &dataDir, const QString &deviceName = {});
    void stop();
    void logout();
    void pairPhone(const QString &phone);

    void sendText(const QString &clientId, const QString &chat, const QString &text,
                  const QString &replyId = {}, const QString &replySender = {},
                  const QString &replyBody = {});
    void editText(const QString &chat, const QString &messageId, const QString &text);
    // Deletes one of ours for everyone; comes back as messageRevoked, or a
    // chatActionFailed of "revoke".
    void revokeMessage(const QString &chat, const QString &messageId);
    void sendReaction(const QString &chat, const QString &messageId, bool fromMe,
                      const QString &sender, const QString &emoji);
    void sendFile(const QString &clientId, const QString &chat, const QString &path,
                  const QString &caption, bool isImage, bool isSticker = false);
    void downloadMedia(const QString &messageId, const QString &chat, const QString &mediaJson,
                       const QString &destPath, bool fromMe = false, const QString &sender = {});
    void fetchPreview(const QString &messageId, const QString &chat, const QString &mediaJson,
                      const QString &destPath);
    void sendTyping(const QString &chat, bool composing);
    void markRead(const QString &chat, const QStringList &messageIds, const QString &sender = {});
    void markPlayed(const QString &chat, const QString &messageId, const QString &sender = {});
    void playVoice(const QString &id, const QString &path, double speed);
    void seekVoice(const QString &id, const QString &path, double fraction, double speed);
    void setVoiceSpeed(double speed);
    void stopVoice();
    void analyzeVoice(const QString &id, const QString &chat, const QString &path);
    void fetchAvatar(const QString &jid, const QString &destPath);
    void setPresence(bool available);
    // Archives or pins a conversation (or undoes it) on every device.
    void setChatArchived(const QString &chat, bool archived);
    void setChatPinned(const QString &chat, bool pinned);
    void fetchGroupInfo(const QString &chat);
    void startChat(const QString &phone);
    void votePoll(const QString &chat, const QString &pollId, const QString &creator,
                  const QString &secretB64, const QStringList &options,
                  const QList<int> &selectedIndices);
    void decryptPollVote(const QString &chat, const QString &pollId, const QString &creator,
                         const QString &voter, const QString &secretB64, const QStringList &options,
                         const QString &encPayloadB64, const QString &encIvB64, qint64 stamp);
    void fetchHistory(const QString &chat, const QString &anchorId, bool anchorFromMe,
                      qint64 anchorTimestamp, int count = 25,
                      const QString &messageId = {}, bool messageFromMe = false,
                      const QString &messageSender = {});
    void respondEvent(const QString &chat, const QString &eventId, const QString &creator,
                      const QString &secretB64, const QString &status);
    void decryptEventResponse(const QString &chat, const QString &eventId, const QString &creator,
                              const QString &responder, const QString &secretB64,
                              const QString &encPayloadB64, const QString &encIvB64);

signals:
    void statusChanged(const QString &state, const QString &qr, const QString &pairCode,
                       const QString &ownJid, const QString &ownName, const QString &error);
    void chatReceived(const QString &jid, const QString &name, bool isGroup,
                      qint64 lastActivity, int unread);
    void contactReceived(const QString &jid, const QString &name, bool isBook);
    void avatarReceived(const QString &jid, const QString &path);
    void messageReceived(const QVariantMap &msg);
    void messageSent(const QString &clientId, const QString &id, const QString &chat, qint64 stamp);
    void messageFailed(const QString &clientId, const QString &chat, const QString &error);
    void messageEdited(const QString &chat, const QString &id, const QString &body);
    void messageRevoked(const QString &chat, const QString &id);
    void reactionReceived(const QString &chat, const QString &messageId,
                          const QString &sender, const QString &emoji, bool outgoing, bool live);
    void receiptReceived(const QString &chat, const QStringList &messageIds, const QString &kind,
                         qint64 until, const QString &reader);
    void typingReceived(const QString &chat, const QString &sender, bool composing);
    void presenceReceived(const QString &jid, bool online, qint64 lastSeen);
    void mediaDownloaded(const QString &id, const QString &chat, const QString &path,
                         bool ok, const QString &error);
    void groupParticipantsReceived(const QString &chat, const QString &subject,
                                   const QStringList &participants);
    void chatStarted(const QString &phone, const QString &jid, const QString &error);
    void historyBatchReceived(const QVariantList &contacts, const QVariantList &chats,
                              const QVariantList &messages);
    void lidMappingReceived(const QString &lid, const QString &pn);
    void previewReady(const QString &id, const QString &chat, const QString &path);
    void voiceStateChanged(const QString &id, const QString &state, qint64 positionMs,
                           qint64 durationMs, double speed, const QVariantList &waveform);
    void voiceAnalyzed(const QString &id, const QString &chat, int seconds,
                       const QVariantList &waveform);
    // muted / archived: -1 = unchanged, 0 = false, 1 = true. pinned: -1 =
    // unchanged, 0 = unpinned, else when it was pinned (seconds).
    void chatFlagsChanged(const QString &chat, int muted, int archived, qint64 pinned);
    // setChatArchived / setChatPinned didn't reach WhatsApp; action is
    // "archive" or "pin", value what was asked.
    void chatActionFailed(const QString &chat, const QString &action, bool value, const QString &error);
    void pollVoteRawReceived(const QString &chat, const QString &pollId, const QString &voter,
                             const QString &encPayloadB64, const QString &encIvB64, qint64 stamp);
    void pollVoteDecrypted(const QString &chat, const QString &pollId, const QString &voter,
                           const QList<int> &choices, qint64 stamp);
    void pollVoted(const QString &chat, const QString &pollId, const QString &voter,
                   const QList<int> &choices, bool ok, const QString &error);
    void eventResponseRawReceived(const QString &chat, const QString &eventId,
                                  const QString &responder, const QString &encPayloadB64,
                                  const QString &encIvB64);
    void eventResponseDecrypted(const QString &chat, const QString &eventId,
                                const QString &responder, const QString &status);
    void eventResponded(const QString &chat, const QString &eventId, const QString &responder,
                        const QString &status, bool ok, const QString &error);
    void eventCoverReceived(const QString &chat, const QString &eventId,
                            const QString &thumbnailB64, const QString &mediaJson);

private:
    void sendCommand(const QVariantMap &cmd);
    void handleEventJson(const QByteArray &json);
    static void eventTrampoline(void *userdata, const char *jsonUtf8);

    OmajimWaHandle *m_handle = nullptr;
};
