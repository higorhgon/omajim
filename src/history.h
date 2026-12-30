#pragma once

#include "searchquery.h"

#include <functional>

#include <QDateTime>
#include <QHash>
#include <QList>
#include <QSet>
#include <QString>
#include <QStringList>

// One line of a conversation: a text message or a file sent either way.
struct HistoryEntry {
    qint64 id = 0;
    QString peer;
    bool outgoing = false;
    QString kind = QStringLiteral("text");
    QString body;
    QDateTime stamp;
    // Only for kind "file": where it is on disk, its size, and how the
    // transfer went (offered, active, done, failed, refused, canceled).
    QString filePath;
    qint64 fileSize = 0;
    QString state;
    QString xmppId;
    // The id the server's archive gave it (XEP-0359), to recognize the same
    // message when it comes back from the archive.
    QString archiveId;
    // An outgoing message the other side confirmed (XEP-0184).
    bool delivered = false;
    // How far one of ours got, as ZapFast shows it: waiting to go out
    // (Pending, kept to send once connected), taken by the server (Sent,
    // XEP-0198), on the other side (Delivered, XEP-0184), read there (Read,
    // XEP-0333).
    enum SendState { Pending = 0, Sent = 1, Delivered = 2, Read = 3 };
    int sendState = Sent;
    // In a group chat, the nickname of whoever wrote it.
    QString sender;
    // A file shared through the server (XEP-0363/0066): where it can be fetched.
    QString url;
    // Corrected after it was sent (XEP-0308), and the id of the newest
    // correction, which later corrections may point to instead.
    bool edited = false;
    QString correctionId;
    // The message this one answers (XEP-0461), by its id.
    QString replyId;
    // Forwarded with Omajim, whose "[when] who:" header starts the text.
    bool forwarded = false;
    // The formatted text (XHTML-IM, as Pidgin sends colors and the like),
    // as it came; shown, filtered, instead of the body.
    QString xhtml;
    // Custom smileys in the text, Pidgin's way: the text each one stands
    // for, to its picture's cid (XEP-0231).
    QHash<QString, QString> smileys;
};

// One person's reactions to a message (XEP-0444): they always come as the
// whole set, which replaces the one before.
// How far someone in a group read: the line, by its id, and when that
// line was written, to tell which of two is further on.
struct ReadMarker {
    QString reader;
    QString messageId;
    QDateTime stamp;
};

struct Reaction {
    QString sender;
    QStringList emojis;
};

// A contact as the server's roster lists it, kept so the list shows at once
// on the next start and the server only sends what changed since (RFC 6121
// roster versioning).
struct RosterRow {
    QString jid;
    QString name;
    QStringList groups;
    QString subscription;
    bool approved = false;
};

// Conversations kept in SQLite, one database per account.
class History {
public:
    History();
    ~History();
    History(const History &) = delete;
    History &operator=(const History &) = delete;

    bool open(const QString &path);
    bool isOpen() const;
    QString errorString() const { return m_error; }

    qint64 add(HistoryEntry &entry);
    QList<HistoryEntry> recent(const QString &peer, int limit) const;
    // Whether a message is here already: the same archive id (the server's,
    // unique), or the same id with the same text. Ids alone repeat: QXmpp
    // numbers them per run (qx1, qx2…), so after a restart a new message
    // can carry an old one's id. Without a text, the id alone.
    bool contains(const QString &peer, const QString &xmppId, const QString &archiveId = {},
                  const QString &body = {}) const;
    // The same text at the same moment, for messages that came without ids.
    bool containsExact(const QString &peer, const QDateTime &stamp, const QString &body) const;
    // Many writes as one transaction, for imports.
    void beginBatch();
    void commitBatch();
    void updateFile(qint64 id, const QString &state, const QString &filePath);
    bool markDelivered(const QString &peer, const QString &xmppId);
    void setSendState(qint64 id, int state);
    // The other side read one of ours: it and every one before it are read.
    // The stamp of that line, or invalid when it isn't here.
    QDateTime markReadUpTo(const QString &peer, const QString &xmppId);
    // Ours still waiting to go out, oldest first.
    QList<HistoryEntry> pending() const;
    // The line a correction points to, by its own id or its last
    // correction's; id 0 when there's none.
    HistoryEntry findCorrectable(const QString &peer, const QString &xmppId) const;
    void applyCorrection(qint64 id, const QString &body, const QString &correctionId, const QString &xhtml = {});
    // Our newest text line in a conversation, to correct; id 0 when none.
    HistoryEntry lastOwnText(const QString &peer) const;
    // An uploaded file gets its link, and the id of the message carrying
    // it, once the upload is done.
    void setLink(qint64 id, const QString &url, const QString &xmppId);
    void setSender(qint64 id, const QString &sender);
    // Replaces a message with a deleted-for-everyone placeholder and drops its
    // local attachment metadata and reactions.
    void revoke(qint64 id, const QString &peer, const QString &messageId,
                const QString &body, const QString &url);
    // Takes a line out of the history, with its reactions: deleted here
    // only, the others still have it.
    void remove(qint64 id, const QString &peer, const QStringList &messageIds);
    // Someone in a group read up to a line written then; kept only when
    // it's further on than what they had read. Whether it changed.
    bool setReadMarker(const QString &peer, const QString &reader, const QString &messageId, const QDateTime &stamp);
    QList<ReadMarker> readMarkers(const QString &peer) const;
    // The server's id of one of our room lines, from its echo: the room's
    // id for it is what retractions and replies point at.
    void rememberArchiveId(const QString &peer, const QString &xmppId, const QString &archiveId);
    // When the newest line of a conversation was written, or invalid.
    QDateTime lastStamp(const QString &peer) const;

    // Conversations shown in the sidebar, kept open between runs like
    // Gajim's chat list. A first run opens every conversation with history.
    QStringList openChats();
    // Whether the conversation was ever opened or closed, so a room joined
    // again stays closed if the user closed it.
    bool isKnownChat(const QString &peer) const;
    // Everyone with a conversation here, open or closed, for searching.
    QStringList knownChats() const;
    void setChatOpen(const QString &peer, bool open);
    // Unread message counts per conversation, kept across restarts.
    QHash<QString, int> unreadCounts() const;
    void setUnread(const QString &peer, int count);
    // Conversations muted on WhatsApp (excluded from unread totals & alerts).
    QSet<QString> mutedChats() const;
    void setMuted(const QString &peer, bool muted);
    // Conversations archived on WhatsApp, out of the list of conversations.
    QSet<QString> archivedChats() const;
    void setArchived(const QString &peer, bool archived);
    // Conversations pinned on WhatsApp, with when (seconds); 0 unpins.
    QHash<QString, qint64> pinnedChats() const;
    void setPinned(const QString &peer, qint64 pinnedAt);
    // The newest line of a conversation; id 0 when there's none.
    HistoryEntry lastLine(const QString &peer) const;
    // The text lines of a conversation that contain a search, oldest first,
    // ignoring case and accents.
    QList<qint64> search(const QString &peer, const QString &needle) const;
    // The text lines across every conversation that contain a search, newest
    // first, ignoring case and accents.
    QList<HistoryEntry> searchAll(const QString &needle, int limit = 200) const;
    // Lines of a conversation, or of all with no peer, that a search with
    // filters finds: its words in the text or a file's name (only files,
    // with has:file), a link with has:link, in its time span. Whoever wrote each
    // is checked with the given test, since names live elsewhere. Oldest or
    // newest first, up to a limit (0 for all).
    QList<HistoryEntry> find(const QString &peer, const SearchQuery &query,
                             const std::function<bool(const HistoryEntry &)> &fromMatches,
                             bool newestFirst, int limit = 0) const;
    // When a conversation's lines were written in a span, for the calendar.
    QList<QDateTime> stampsBetween(const QString &peer, const QDateTime &from, const QDateTime &to) const;
    // The first line of a conversation from a moment on; id 0 if none.
    qint64 firstFrom(const QString &peer, const QDateTime &from) const;
    // Lower case, without accents: how searches compare.
    static QString fold(const QString &text);
    // Every line from a moment on, oldest first, to show an older match.
    QList<HistoryEntry> since(const QString &peer, const QDateTime &stamp) const;
    HistoryEntry byId(qint64 id) const;
    // A line by its own id or the server's (rooms answer and react to the
    // latter); id 0 when it isn't here.
    HistoryEntry findByAnyId(const QString &peer, const QString &id) const;
    // The server's id (XEP-0359) of a chat's newest line that has one, for
    // telling our other devices how far it was read (XEP-0490).
    QString lastArchiveId(const QString &peer) const;
    // How many of their lines came after a line of a chat.
    int incomingAfter(const QString &peer, const HistoryEntry &line) const;
    QList<Reaction> reactions(const QString &peer, const QString &messageId) const;
    void setReaction(const QString &peer, const QString &messageId, const QString &sender, const QStringList &emojis);

    // Names the user gave contacts here, never sent to the server.
    QHash<QString, QString> aliases() const;
    void setAlias(const QString &jid, const QString &alias);

    // What was left written in each conversation's message field, as the
    // composer's runs in JSON; an empty one takes it away.
    QHash<QString, QString> drafts() const;
    void setDraft(const QString &peer, const QString &runs);

    QString rosterVersion() const;
    QList<RosterRow> roster() const;
    void replaceRoster(const QString &version, const QList<RosterRow> &rows);
    void upsertRosterRow(const QString &version, const RosterRow &row);
    void removeRosterRow(const QString &version, const QString &jid);
    void clearRoster();
    // Replaces a raw phone/JID sender in group messages once a contact name is known.
    void renameSender(const QString &jid, const QString &name);

    // A transfer can't continue after the app quits, so anything still
    // offered or running from the last session is marked as failed, and a
    // download from the server goes back to waiting for a click.
    void failInterruptedTransfers();

private:
    QString m_connection;
    QString m_error;
};
