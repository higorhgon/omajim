#pragma once

#include <QAbstractListModel>
#include <QDateTime>
#include <QHash>
#include <QStringList>

struct Contact {
    QString jid;
    QString name;
    // A name given here only, which wins over the roster's.
    QString alias;
    // online, chat, away, xa, dnd, or offline.
    QString presence = QStringLiteral("offline");
    QString statusText;
    // A round picture on disk, as a file URL for QML, or empty.
    QString avatar;
    int unread = 0;
    // Muted conversations stay quiet and do not inflate account unread totals.
    bool muted = false;
    // A group chat (XEP-0045) rather than a person.
    bool isRoom = false;
    // The roster's groups for a person.
    QStringList groups;
    // In the list of open conversations, and its newest line for the
    // preview under the name.
    bool open = false;
    QDateTime lastActivity;
    QString lastMessage;
    bool lastOutgoing = false;
    // Text left in its message field, in one line, shown in place of the
    // newest line while the conversation isn't the open one.
    QString draft;
    // The last time Omajim saw them around, or first met them in the roster.
    QDateTime seen;
    // Cached lowercase accent-free strings for instant fuzzy search.
    mutable QString foldedShown;
    mutable QString foldedRoster;
    mutable QString foldedJid;
    mutable QStringList foldedGroups;
    mutable bool foldedValid = false;
};

// The sidebar. Without a search it lists the open conversations, newest
// first, like Gajim's chat list; a search goes through every contact and
// room, people who are around first, then alphabetically.
class ContactModel : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(QString filter READ filter WRITE setFilter NOTIFY filterChanged)
    Q_PROPERTY(int count READ rowCount NOTIFY countChanged)
    Q_PROPERTY(int totalUnread READ totalUnread NOTIFY totalUnreadChanged)
    // Browsing (the search field focused, nothing typed): every contact and
    // room, in sections by group, as Gajim's roster.
    Q_PROPERTY(bool browsing READ browsing WRITE setBrowsing NOTIFY browsingChanged)
    // While browsing, whether people who are offline show too, as Pidgin's
    // Show Offline Buddies; off by default. People not seen for
    // InactiveDays (an account the server disabled never comes back) never
    // show, in the roster or a search; an open conversation always does.
    Q_PROPERTY(bool showOffline READ showOffline WRITE setShowOffline NOTIFY showOfflineChanged)

public:
    enum Role { JidRole = Qt::UserRole + 1, NameRole, PresenceRole, StatusTextRole, UnreadRole, MutedRole, AvatarRole, IsRoomRole, AliasRole, RosterNameRole,
                LastActivityRole, LastMessageRole, LastOutgoingRole, GroupRole, DraftRole };

    explicit ContactModel(QObject *parent = nullptr);

    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    QString filter() const { return m_filter; }
    void setFilter(const QString &filter);
    bool browsing() const { return m_browsing; }
    void setBrowsing(bool browsing);
    int totalUnread() const;
    bool showOffline() const { return m_showOffline; }
    void setShowOffline(bool show);
    void setWhatsAppMode(bool on);
    void beginBatch();
    void endBatch();
    static constexpr int InactiveDays = 30;
    // When they were last around (or first known); only moves forward.
    void setSeen(const QString &jid, const QDateTime &seen);
    // Gone for InactiveDays, and not in an open conversation.
    bool isInactive(const Contact &contact) const;
    // For tests: the time "now" is.
    void setNow(const QDateTime &now) { m_now = now; rebuild(); }

    void upsert(const QString &jid, const QString &name);
    void upsertRoom(const QString &jid, const QString &name);
    void remove(const QString &jid);
    void clear();
    void setPresence(const QString &jid, const QString &presence, const QString &statusText);
    void setAllOffline();
    void setAvatar(const QString &jid, const QString &path);
    // Opens the conversation and moves it up if the line is its newest.
    void setActivity(const QString &jid, const QDateTime &stamp, const QString &text, bool outgoing);
    void setOpen(const QString &jid, bool open);
    // Known for searching, without touching a name already there.
    void ensure(const QString &jid);
    void setGroups(const QString &jid, const QStringList &groups);
    // Every group in the roster, sorted, to offer when moving a contact.
    Q_INVOKABLE QStringList allGroups() const;
    void setAlias(const QString &jid, const QString &alias);
    void setDraft(const QString &jid, const QString &draft);
    // How a contact is called everywhere: the alias, the roster name, or
    // the address's user part.
    QString nameOf(const QString &jid) const;
    bool isOpen(const QString &jid) const { return m_contacts.value(jid).open; }
    void addUnread(const QString &jid);
    void setUnread(const QString &jid, int count);
    void clearUnread(const QString &jid);
    void setMuted(const QString &jid, bool muted);
    bool isMuted(const QString &jid) const { return m_contacts.value(jid).muted; }

    bool contains(const QString &jid) const { return m_contacts.contains(jid); }
    Contact contact(const QString &jid) const { return m_contacts.value(jid); }

    Q_INVOKABLE QString jidAt(int row) const;
    // Where to send something, apart from the sidebar's own search: the
    // open conversations, or what matches the text, in the sidebar's order,
    // as {jid, name, presence, avatar, isRoom}.
    Q_INVOKABLE QVariantList destinations(const QString &text) const;
    Q_INVOKABLE int rowOf(const QString &jid) const;

    static QString displayName(const QString &jid, const QString &name);
    // How well a search matches a name, or -1 when it doesn't.
    static int fuzzyScore(const QString &needle, const QString &haystack);

signals:
    void filterChanged();
    void browsingChanged();
    void showOfflineChanged();
    void countChanged();
    void totalUnreadChanged();
    void contactChanged(const QString &jid);

private:
    void rebuild();
    // The rows for a search, or for none: the open conversations, or with
    // browsing every contact and room.
    QStringList ordered(const QString &filter, bool browsing) const;
    void refreshRow(const QString &jid);

    QHash<QString, Contact> m_contacts;
    QStringList m_rows;
    QString m_filter;
    bool m_browsing = false;
    bool m_showOffline = false;
    bool m_whatsAppMode = false;
    int m_batchDepth = 0;
    bool m_batchDirty = false;
    QDateTime m_now;
};
