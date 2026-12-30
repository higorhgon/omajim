#include "contactmodel.h"

#include <QCollator>
#include <QUrl>
#include <algorithm>

ContactModel::ContactModel(QObject *parent) : QAbstractListModel(parent) {
    // The archived list's counts follow the unread ones, and the rows.
    connect(this, &ContactModel::totalUnreadChanged, this, &ContactModel::archivedChanged);
}

int ContactModel::rowCount(const QModelIndex &parent) const {
    return parent.isValid() ? 0 : m_rows.size();
}

QVariant ContactModel::data(const QModelIndex &index, int role) const {
    if (!index.isValid() || index.row() >= m_rows.size())
        return {};
    const Contact &contact = m_contacts[m_rows.at(index.row())];
    switch (role) {
    case JidRole: return contact.jid;
    case NameRole: return nameOf(contact.jid);
    case AliasRole: return contact.alias;
    case RosterNameRole: return displayName(contact.jid, contact.name);
    case PresenceRole: return contact.presence;
    case StatusTextRole: return contact.statusText;
    case UnreadRole: return contact.unread;
    case MutedRole: return contact.muted;
    case AvatarRole: return contact.avatar;
    case IsRoomRole: return contact.isRoom;
    case LastActivityRole: return contact.lastActivity.toLocalTime();
    case LastMessageRole: return contact.lastMessage;
    case LastOutgoingRole: return contact.lastOutgoing;
    case DraftRole: return contact.draft;
    case PinnedRole: return contact.pinned > 0;
    case ArchivedRole: return contact.archived;
    // The section a contact is listed under: "#rooms" for group chats, the
    // first group, or empty for none (the window names those two).
    case GroupRole: return contact.isRoom ? QStringLiteral("#rooms") : contact.groups.value(0);
    }
    return {};
}

QHash<int, QByteArray> ContactModel::roleNames() const {
    return {{JidRole, "jid"}, {NameRole, "name"}, {PresenceRole, "presence"},
            {StatusTextRole, "statusText"}, {UnreadRole, "unread"}, {MutedRole, "muted"}, {AvatarRole, "avatar"}, {IsRoomRole, "isRoom"}, {AliasRole, "alias"}, {RosterNameRole, "rosterName"},
            {LastActivityRole, "lastActivity"}, {LastMessageRole, "lastMessage"}, {LastOutgoingRole, "lastOutgoing"},
            {GroupRole, "group"}, {DraftRole, "draft"}, {PinnedRole, "pinned"}, {ArchivedRole, "archived"}};
}

QString ContactModel::displayName(const QString &jid, const QString &name) {
    if (!name.trimmed().isEmpty())
        return name.trimmed();
    const qsizetype at = jid.indexOf('@');
    return at > 0 ? jid.left(at) : jid;
}

void ContactModel::setFilter(const QString &filter) {
    if (filter == m_filter)
        return;
    m_filter = filter;
    emit filterChanged();
    rebuild();
}

int ContactModel::totalUnread() const {
    int total = 0;
    for (const Contact &contact : m_contacts) {
        if (!contact.muted && !contact.archived)
            total += contact.unread;
    }
    return total;
}

int ContactModel::pinnedCount() const {
    int count = 0;
    for (const Contact &contact : m_contacts) {
        if (contact.pinned > 0)
            ++count;
    }
    return count;
}

int ContactModel::archivedCount() const {
    int count = 0;
    for (const Contact &contact : m_contacts) {
        if (contact.archived && contact.open)
            ++count;
    }
    return count;
}

int ContactModel::archivedUnread() const {
    int count = 0;
    for (const Contact &contact : m_contacts) {
        if (contact.archived && contact.open && contact.unread > 0)
            ++count;
    }
    return count;
}

void ContactModel::setShowArchived(bool show) {
    if (show == m_showArchived)
        return;
    m_showArchived = show;
    emit showArchivedChanged();
    rebuild();
}

void ContactModel::setArchived(const QString &jid, bool archived) {
    auto it = m_contacts.find(jid);
    if (it == m_contacts.end() || it->archived == archived)
        return;
    it->archived = archived;
    rebuild();
    if (it->unread > 0)
        emit totalUnreadChanged();
}

void ContactModel::setPinned(const QString &jid, qint64 pinnedAt) {
    auto it = m_contacts.find(jid);
    const qint64 value = qMax<qint64>(0, pinnedAt);
    if (it == m_contacts.end() || it->pinned == value)
        return;
    it->pinned = value;
    rebuild();
}

void ContactModel::upsert(const QString &jid, const QString &name) {
    Contact &contact = m_contacts[jid];
    contact.jid = jid;
    contact.name = name;
    contact.foldedValid = false;
    rebuild();
    emit contactChanged(jid);
}

void ContactModel::upsertRoom(const QString &jid, const QString &name) {
    Contact &room = m_contacts[jid];
    room.jid = jid;
    room.name = name;
    room.isRoom = true;
    room.foldedValid = false;
    rebuild();
    emit contactChanged(jid);
}

void ContactModel::remove(const QString &jid) {
    if (m_contacts.remove(jid)) {
        rebuild();
        emit totalUnreadChanged();
    }
}

void ContactModel::clear() {
    m_contacts.clear();
    rebuild();
    emit totalUnreadChanged();
}

void ContactModel::setPresence(const QString &jid, const QString &presence, const QString &statusText) {
    auto it = m_contacts.find(jid);
    if (it == m_contacts.end())
        return;
    const bool wasOnline = it->presence != "offline";
    it->presence = presence;
    it->statusText = statusText;
    // Going on or offline moves the contact between the two groups; any
    // other change only repaints its row.
    if (wasOnline != (presence != "offline"))
        rebuild();
    else
        refreshRow(jid);
    emit contactChanged(jid);
}

void ContactModel::setAllOffline() {
    for (Contact &contact : m_contacts) {
        contact.presence = "offline";
        contact.statusText.clear();
    }
    rebuild();
}

void ContactModel::setAvatar(const QString &jid, const QString &path) {
    auto it = m_contacts.find(jid);
    const QString url = path.isEmpty() ? QString() : QUrl::fromLocalFile(path).toString();
    if (it == m_contacts.end() || it->avatar == url)
        return;
    it->avatar = url;
    refreshRow(jid);
    emit contactChanged(jid);
}

void ContactModel::setActivity(const QString &jid, const QDateTime &stamp, const QString &text, bool outgoing) {
    Contact &contact = m_contacts[jid];
    contact.jid = jid;
    contact.open = true;
    if (!contact.lastActivity.isValid() || stamp >= contact.lastActivity) {
        contact.lastActivity = stamp;
        contact.lastMessage = text;
        contact.lastOutgoing = outgoing;
    }
    rebuild();
    emit contactChanged(jid);
}

void ContactModel::replaceActivity(const QString &jid, const QDateTime &stamp, const QString &text, bool outgoing) {
    if (!m_contacts.contains(jid))
        return;
    Contact &contact = m_contacts[jid];
    contact.lastActivity = stamp;
    contact.lastMessage = text;
    contact.lastOutgoing = outgoing;
    rebuild();
    emit contactChanged(jid);
}

void ContactModel::ensure(const QString &jid) {
    if (m_contacts.contains(jid))
        return;
    m_contacts[jid].jid = jid;
    m_contacts[jid].foldedValid = false;
    rebuild();
}

void ContactModel::setAlias(const QString &jid, const QString &alias) {
    Contact &contact = m_contacts[jid];
    contact.jid = jid;
    contact.alias = alias.trimmed();
    contact.foldedValid = false;
    rebuild();
    emit contactChanged(jid);
}

void ContactModel::setDraft(const QString &jid, const QString &draft) {
    Contact &contact = m_contacts[jid];
    contact.jid = jid;
    if (contact.draft == draft)
        return;
    contact.draft = draft;
    // Only its row repaints: it changes as one types.
    refreshRow(jid);
}

QString ContactModel::nameOf(const QString &jid) const {
    const Contact contact = m_contacts.value(jid);
    return contact.alias.isEmpty() ? displayName(jid, contact.name) : contact.alias;
}

void ContactModel::setShowOffline(bool show) {
    if (show == m_showOffline)
        return;
    m_showOffline = show;
    emit showOfflineChanged();
    rebuild();
}

void ContactModel::setWhatsAppMode(bool on) {
    if (on == m_whatsAppMode)
        return;
    m_whatsAppMode = on;
    rebuild();
}

void ContactModel::beginBatch() {
    ++m_batchDepth;
}

void ContactModel::endBatch() {
    if (m_batchDepth <= 0)
        return;
    --m_batchDepth;
    if (m_batchDepth == 0 && m_batchDirty) {
        m_batchDirty = false;
        rebuild();
    }
}

void ContactModel::setSeen(const QString &jid, const QDateTime &seen) {
    auto it = m_contacts.find(jid);
    if (it == m_contacts.end() || !seen.isValid() || (it->seen.isValid() && it->seen >= seen))
        return;
    const bool wasInactive = isInactive(*it);
    it->seen = seen;
    if (wasInactive != isInactive(*it))
        rebuild();
}

bool ContactModel::isInactive(const Contact &contact) const {
    if (contact.isRoom || contact.open || contact.presence != "offline" || !contact.seen.isValid())
        return false;
    // A message counts as being around too.
    QDateTime last = contact.seen;
    if (contact.lastActivity.isValid() && contact.lastActivity > last)
        last = contact.lastActivity;
    const QDateTime now = m_now.isValid() ? m_now : QDateTime::currentDateTimeUtc();
    return last.addDays(InactiveDays) < now;
}

void ContactModel::setBrowsing(bool browsing) {
    if (browsing == m_browsing)
        return;
    m_browsing = browsing;
    emit browsingChanged();
    rebuild();
}

void ContactModel::setGroups(const QString &jid, const QStringList &groups) {
    auto it = m_contacts.find(jid);
    if (it == m_contacts.end())
        return;
    QStringList sorted = groups;
    sorted.sort(Qt::CaseInsensitive);
    if (sorted == it->groups)
        return;
    it->groups = sorted;
    it->foldedValid = false;
    rebuild();
    emit contactChanged(jid);
}

QStringList ContactModel::allGroups() const {
    QStringList groups;
    for (const Contact &contact : m_contacts)
        for (const QString &group : contact.groups)
            if (!groups.contains(group))
                groups << group;
    groups.sort(Qt::CaseInsensitive);
    return groups;
}

void ContactModel::setOpen(const QString &jid, bool open) {
    auto it = m_contacts.find(jid);
    if (it == m_contacts.end() || it->open == open)
        return;
    it->open = open;
    rebuild();
}

void ContactModel::addUnread(const QString &jid) {
    auto it = m_contacts.find(jid);
    if (it == m_contacts.end())
        return;
    ++it->unread;
    refreshRow(jid);
    emit totalUnreadChanged();
}

void ContactModel::setUnread(const QString &jid, int count) {
    auto it = m_contacts.find(jid);
    const int value = qMax(0, count);
    if (it == m_contacts.end() || it->unread == value)
        return;
    it->unread = value;
    refreshRow(jid);
    emit totalUnreadChanged();
}

void ContactModel::clearUnread(const QString &jid) {
    auto it = m_contacts.find(jid);
    if (it == m_contacts.end() || it->unread == 0)
        return;
    it->unread = 0;
    refreshRow(jid);
    emit totalUnreadChanged();
}

void ContactModel::setMuted(const QString &jid, bool muted) {
    auto it = m_contacts.find(jid);
    if (it == m_contacts.end() || it->muted == muted)
        return;
    it->muted = muted;
    refreshRow(jid);
    if (it->unread > 0)
        emit totalUnreadChanged();
}

QString ContactModel::jidAt(int row) const {
    return row >= 0 && row < m_rows.size() ? m_rows.at(row) : QString();
}

int ContactModel::rowOf(const QString &jid) const {
    return m_rows.indexOf(jid);
}

// Lowercase, without accents, so "joao" finds "João".
static QString folded(const QString &text) {
    QString plain;
    plain.reserve(text.size());
    const QString decomposed = text.normalized(QString::NormalizationForm_D);
    for (const QChar c : decomposed)
        if (c.category() != QChar::Mark_NonSpacing)
            plain += c.toLower();
    return plain;
}

static int fuzzyScorePreFolded(const QString &n, const QString &h) {
    if (n.isEmpty())
        return 0;
    auto startsWord = [&h](qsizetype at) { return at == 0 || !h.at(at - 1).isLetterOrNumber(); };

    // Typed as it appears in the name: the best kind of match, better still
    // at the start of a word.
    const qsizetype at = h.indexOf(n);
    if (at >= 0)
        return 50 + 6 * int(n.size()) + (startsWord(at) ? 20 : 0);

    // Otherwise each typed letter in order, not necessarily together: "jcp"
    // finds "Jean Carlos Pereira". Letters starting a word and letters in a
    // row count more.
    int score = 0, previous = -2;
    qsizetype from = 0;
    for (const QChar c : n) {
        if (c.isSpace())
            continue;
        const qsizetype found = h.indexOf(c, from);
        if (found < 0)
            return -1;
        score += 1 + (startsWord(found) ? 8 : 0) + (found == previous + 1 ? 5 : 0);
        previous = int(found);
        from = found + 1;
    }
    return score;
}

// In WhatsApp mode a name starting with "~" is one the person chose for
// themselves (a push name), not one saved in the phone's address book;
// those come after the saved ones, as in WhatsApp itself. A local alias
// counts as saved, and so does a group.
static bool isSavedWhatsAppContact(const Contact &contact) {
    if (contact.isRoom || !contact.alias.isEmpty())
        return true;
    const QString name = contact.name.trimmed();
    return !name.isEmpty() && !name.startsWith(QLatin1Char('~'));
}

static void ensureFolded(const Contact &contact) {
    if (contact.foldedValid)
        return;
    const QString roster = ContactModel::displayName(contact.jid, contact.name);
    const QString shown = contact.alias.isEmpty() ? roster : contact.alias;
    contact.foldedShown = folded(shown);
    contact.foldedRoster = contact.alias.isEmpty() ? contact.foldedShown : folded(roster);
    contact.foldedJid = folded(contact.jid);
    contact.foldedGroups.clear();
    contact.foldedGroups.reserve(contact.groups.size());
    for (const QString &group : contact.groups)
        contact.foldedGroups << folded(group);
    contact.foldedValid = true;
}

int ContactModel::fuzzyScore(const QString &needle, const QString &haystack) {
    return fuzzyScorePreFolded(folded(needle), folded(haystack));
}

void ContactModel::rebuild() {
    if (m_batchDepth > 0) {
        m_batchDirty = true;
        return;
    }
    const QStringList rows = ordered(m_filter, m_browsing, m_showArchived);
    emit archivedChanged();
    if (rows == m_rows) {
        for (const QString &jid : rows)
            refreshRow(jid);
        return;
    }
    const bool countChanges = rows.size() != m_rows.size();
    beginResetModel();
    m_rows = rows;
    endResetModel();
    if (countChanges)
        emit countChanged();
}

QVariantList ContactModel::destinations(const QString &text) const {
    QVariantList list;
    for (const QString &jid : ordered(text, false)) {
        const Contact &contact = *m_contacts.constFind(jid);
        list << QVariantMap{{"jid", jid}, {"name", nameOf(jid)}, {"presence", contact.presence},
                            {"avatar", contact.avatar}, {"isRoom", contact.isRoom}};
    }
    return list;
}

QStringList ContactModel::ordered(const QString &filter, bool browsing, bool archived) const {
    struct Entry {
        QString jid;
        QString name;
        QString section;
        QDateTime lastActivity;
        bool online = false;
        bool named = false;
        int score = 0;
        // Saved in the phone (WhatsApp mode); always true otherwise.
        bool saved = true;
        // The search appears as typed in a name, the address or a group.
        bool direct = false;
        // When it was pinned; 0 when not.
        qint64 pinned = 0;
    };
    QList<Entry> entries;
    entries.reserve(m_contacts.size());
    const QString needle = filter.trimmed();
    const QString foldedNeedle = needle.isEmpty() ? QString() : folded(needle);
    for (const Contact &contact : std::as_const(m_contacts)) {
        if (isInactive(contact))
            continue;
        ensureFolded(contact);
#ifdef Q_OS_ANDROID
        const QString &sortName = contact.foldedShown;
#else
        const QString sortName = contact.alias.isEmpty() ? displayName(contact.jid, contact.name) : contact.alias;
#endif
        if (needle.isEmpty()) {
            if (browsing && m_whatsAppMode) {
                if (contact.isRoom
                    || contact.jid.endsWith(QLatin1String("@lid"))
                    || contact.jid.endsWith(QLatin1String("@broadcast"))
                    || contact.jid.endsWith(QLatin1String("@newsletter"))
                    || contact.jid == QLatin1String("0@s.whatsapp.net"))
                    continue;
                const QString shown = contact.alias.isEmpty() ? contact.name.trimmed() : contact.alias;
                bool hasLetter = false;
                for (const QChar c : shown) {
                    if (c.isLetter()) {
                        hasLetter = true;
                        break;
                    }
                }
                entries.push_back({contact.jid, sortName, {}, contact.lastActivity, false, hasLetter, 0,
                                   isSavedWhatsAppContact(contact)});
                continue;
            }
            const bool hiddenOffline = !m_showOffline && !contact.isRoom && contact.presence == "offline";
            // The open conversations go in one list or the other, archived
            // or not.
            if (browsing ? !hiddenOffline : contact.open && contact.archived == archived) {
                QString sec;
                if (browsing)
                    sec = contact.isRoom ? QStringLiteral("0") : contact.groups.isEmpty() ? QStringLiteral("2") : "1" + contact.groups.first();
                Entry entry{contact.jid, sortName, sec, contact.lastActivity, contact.presence != "offline", false, 0};
                entry.pinned = browsing ? 0 : contact.pinned;
                entries.push_back(entry);
            }
            continue;
        }
        if (m_whatsAppMode && (contact.jid.endsWith(QLatin1String("@lid"))
                               || contact.jid.endsWith(QLatin1String("@broadcast"))
                               || contact.jid.endsWith(QLatin1String("@newsletter"))
                               || contact.jid == QLatin1String("0@s.whatsapp.net")))
            continue;
        int score = std::max(fuzzyScorePreFolded(foldedNeedle, contact.foldedShown),
                             fuzzyScorePreFolded(foldedNeedle, contact.foldedJid));
        if (!contact.alias.isEmpty())
            score = std::max(score, fuzzyScorePreFolded(foldedNeedle, contact.foldedRoster));
        bool direct = contact.foldedShown.contains(foldedNeedle) || contact.foldedJid.contains(foldedNeedle)
                      || (!contact.alias.isEmpty() && contact.foldedRoster.contains(foldedNeedle));
        // A group's name lists its people, a little after direct matches.
        for (const QString &group : contact.foldedGroups) {
            score = std::max(score, fuzzyScorePreFolded(foldedNeedle, group) - 5);
            direct = direct || group.contains(foldedNeedle);
        }
        if (score >= 0)
            entries.push_back({contact.jid, sortName, {}, contact.lastActivity, contact.presence != "offline", false, score,
                               !m_whatsAppMode || isSavedWhatsAppContact(contact), direct});
    }

#ifdef Q_OS_ANDROID
    auto cmpText = [](const QString &a, const QString &b) {
        return a.compare(b, Qt::CaseInsensitive);
    };
#else
    static thread_local QCollator collator = [] {
        QCollator c;
        c.setCaseSensitivity(Qt::CaseInsensitive);
        c.setNumericMode(true);
        return c;
    }();
    auto cmpText = [&](const QString &a, const QString &b) {
        return collator.compare(a, b);
    };
#endif
    if (needle.isEmpty() && browsing) {
        // The whole roster in sections: rooms, the groups in order, then
        // people without one; within each, who's around first.
        // In WhatsApp mode, saved contacts come first (A–Z), then the "~"
        // names, then unnamed numbers.
        std::sort(entries.begin(), entries.end(), [&](const Entry &a, const Entry &b) {
            if (m_whatsAppMode && a.named != b.named)
                return a.named;
            if (m_whatsAppMode && a.saved != b.saved)
                return a.saved;
            const int bySection = cmpText(a.section, b.section);
            if (bySection != 0)
                return bySection < 0;
            if (a.online != b.online)
                return a.online;
            return cmpText(a.name, b.name) < 0;
        });
    } else if (needle.isEmpty()) {
        // Open conversations: the pinned ones on top, the latest pin first,
        // as in WhatsApp; then the latest activity first, as in Gajim.
        std::sort(entries.begin(), entries.end(), [&](const Entry &a, const Entry &b) {
            if (a.pinned != b.pinned)
                return a.pinned > b.pinned;
            if (a.lastActivity != b.lastActivity)
                return a.lastActivity > b.lastActivity;
            return cmpText(a.name, b.name) < 0;
        });
    } else {
        // A name typed as it appears beats letters scattered through one;
        // within each kind, saved contacts first.
        std::sort(entries.begin(), entries.end(), [&](const Entry &a, const Entry &b) {
            if (a.direct != b.direct)
                return a.direct;
            if (a.saved != b.saved)
                return a.saved;
            // The closest match first; among equals, people who are around.
            if (a.score != b.score)
                return a.score > b.score;
            if (a.online != b.online)
                return a.online;
            const int order = cmpText(a.name, b.name);
            return order != 0 ? order < 0 : a.jid < b.jid;
        });
    }

    QStringList rows;
    rows.reserve(entries.size());
    for (const Entry &entry : entries)
        rows << entry.jid;
    return rows;
}

void ContactModel::refreshRow(const QString &jid) {
    const int row = m_rows.indexOf(jid);
    if (row >= 0)
        emit dataChanged(index(row), index(row));
}
