#include "messagemodel.h"

#include "files.h"

#include <QUrl>

MessageModel::MessageModel(QObject *parent) : QAbstractListModel(parent) {}

int MessageModel::rowCount(const QModelIndex &parent) const {
    return parent.isValid() ? 0 : m_entries.size();
}

QVariant MessageModel::data(const QModelIndex &index, int role) const {
    if (!index.isValid() || index.row() >= m_entries.size())
        return {};
    const HistoryEntry &entry = m_entries.at(index.row());
    switch (role) {
    case IdRole: return entry.id;
    case BodyRole: return entry.body;
    case OutgoingRole: return entry.outgoing;
    case StampRole: return entry.stamp.toLocalTime();
    case KindRole: return entry.kind;
    case FilePathRole: return entry.filePath;
    case FileSizeRole: return entry.fileSize > 0 ? Files::formatSize(entry.fileSize) : QString();
    case StateRole: return entry.state;
    case ProgressRole: return m_progress.value(entry.id, entry.state == "done" ? 1.0 : 0.0);
    case DeliveredRole: return entry.delivered;
    case SenderRole: return m_senderFormatter ? m_senderFormatter(entry.sender) : entry.sender;
    case UrlRole: return entry.url;
    case EditedRole: return entry.edited;
    case ForwardedRole: return entry.forwarded;
    case XhtmlRole: return entry.xhtml;
    case SendStateRole: return entry.sendState;
    // The local day, which the conversation's day separators group by.
    case DayRole: return entry.stamp.toLocalTime().date().toString(Qt::ISODate);
    case SelectedRole: return m_selected.contains(entry.id);
    case ReplyRole: return m_replies.value(entry.id);
    case ReactionsRole: return m_reactions.value(entry.id);
    case SmileysRole: {
        QVariantMap smileys;
        for (auto it = entry.smileys.cbegin(); it != entry.smileys.cend(); ++it)
            smileys.insert(it.key(), it.value());
        return smileys;
    }
    case RouteRole: return m_routes.value(entry.id);
    case LinkPreviewRole: return m_linkPreviews.value(entry.id);
    case ReadersRole: return m_readers.value(entry.id);
    case PreviewRole: return m_previews.contains(entry.id) ? QUrl::fromLocalFile(m_previews.value(entry.id)).toString() : QString();
    }
    return {};
}

QHash<int, QByteArray> MessageModel::roleNames() const {
    return {{IdRole, "messageId"}, {BodyRole, "body"}, {OutgoingRole, "outgoing"},
            {StampRole, "stamp"}, {KindRole, "kind"}, {FilePathRole, "filePath"},
            {FileSizeRole, "fileSize"}, {StateRole, "transferState"}, {ProgressRole, "progress"},
            {DeliveredRole, "delivered"}, {SenderRole, "sender"},
            {UrlRole, "url"}, {EditedRole, "edited"},
            {PreviewRole, "preview"}, {RouteRole, "route"}, {SelectedRole, "selected"},
            {ReplyRole, "reply"}, {ReactionsRole, "reactions"}, {SmileysRole, "smileys"}, {ForwardedRole, "forwarded"}, {XhtmlRole, "xhtml"}, {SendStateRole, "sendState"}, {DayRole, "day"},
            {LinkPreviewRole, "linkPreview"}, {ReadersRole, "readers"}};
}

void MessageModel::reset(const QList<HistoryEntry> &entries) {
    const bool countChanges = entries.size() != m_entries.size();
    // Another conversation: nothing of it is selected.
    if (!m_selected.isEmpty()) {
        m_selected.clear();
        emit selectionChanged();
    }
    beginResetModel();
    m_entries = entries;
    endResetModel();
    if (countChanges)
        emit countChanged();
}

void MessageModel::append(const HistoryEntry &entry) {
    beginInsertRows({}, m_entries.size(), m_entries.size());
    m_entries.append(entry);
    endInsertRows();
    emit countChanged();
}

void MessageModel::updateFile(qint64 id, const QString &state, const QString &filePath) {
    const int row = rowOf(id);
    if (row < 0)
        return;
    m_entries[row].state = state;
    m_entries[row].filePath = filePath;
    emit dataChanged(index(row), index(row), {StateRole, FilePathRole, ProgressRole});
}

void MessageModel::setProgress(qint64 id, double progress) {
    m_progress.insert(id, progress);
    const int row = rowOf(id);
    if (row >= 0)
        emit dataChanged(index(row), index(row), {ProgressRole});
}

void MessageModel::markDelivered(const QString &xmppId) {
    for (int row = m_entries.size() - 1; row >= 0; --row) {
        if (m_entries.at(row).outgoing && m_entries.at(row).xmppId == xmppId) {
            m_entries[row].delivered = true;
            m_entries[row].sendState = std::max(m_entries.at(row).sendState, int(HistoryEntry::Delivered));
            emit dataChanged(index(row), index(row), {DeliveredRole, SendStateRole});
            return;
        }
    }
}

void MessageModel::setSendState(qint64 id, int state) {
    const int row = rowOf(id);
    if (row < 0 || m_entries.at(row).sendState == state)
        return;
    m_entries[row].sendState = state;
    emit dataChanged(index(row), index(row), {SendStateRole});
}

void MessageModel::markReadUpTo(const QDateTime &stamp) {
    for (int row = 0; row < m_entries.size(); ++row) {
        HistoryEntry &entry = m_entries[row];
        if (entry.outgoing && entry.stamp <= stamp && entry.sendState >= HistoryEntry::Sent &&
            entry.sendState < HistoryEntry::Read) {
            entry.sendState = HistoryEntry::Read;
            entry.delivered = true;
            emit dataChanged(index(row), index(row), {DeliveredRole, SendStateRole});
        }
    }
}

void MessageModel::setLink(qint64 id, const QString &url, const QString &xmppId) {
    const int row = rowOf(id);
    if (row < 0)
        return;
    m_entries[row].url = url;
    m_entries[row].xmppId = xmppId;
    emit dataChanged(index(row), index(row), {UrlRole});
}

void MessageModel::applyCorrection(qint64 id, const QString &body, const QString &xhtml) {
    const int row = rowOf(id);
    if (row < 0)
        return;
    m_entries[row].body = body;
    m_entries[row].xhtml = xhtml;
    m_entries[row].edited = true;
    // The link may be another now; the backend looks for its card again.
    m_linkPreviews.remove(id);
    emit dataChanged(index(row), index(row), {BodyRole, EditedRole, XhtmlRole, LinkPreviewRole});
}

void MessageModel::remove(qint64 id) {
    const int row = rowOf(id);
    if (row < 0)
        return;
    beginRemoveRows({}, row, row);
    m_entries.removeAt(row);
    endRemoveRows();
    m_progress.remove(id);
    m_previews.remove(id);
    m_linkPreviews.remove(id);
    m_routes.remove(id);
    m_replies.remove(id);
    m_reactions.remove(id);
    m_held.remove(id);
    if (m_selected.remove(id))
        emit selectionChanged();
    emit countChanged();
}

void MessageModel::setArchiveId(qint64 id, const QString &archiveId) {
    const int row = rowOf(id);
    if (row >= 0)
        m_entries[row].archiveId = archiveId;
}

void MessageModel::revoke(qint64 id, const QString &body, const QString &url) {
    const int row = rowOf(id);
    if (row < 0)
        return;
    HistoryEntry &e = m_entries[row];
    e.kind = QStringLiteral("text");
    e.body = body;
    e.url = url;
    e.filePath.clear();
    e.fileSize = 0;
    e.state.clear();
    e.edited = false;
    e.xhtml.clear();
    e.smileys.clear();
    m_previews.remove(id);
    m_linkPreviews.remove(id);
    m_progress.remove(id);
    m_reactions.remove(id);
    emit dataChanged(index(row), index(row),
                     {KindRole, BodyRole, UrlRole, FilePathRole, FileSizeRole, StateRole,
                      ProgressRole, EditedRole, PreviewRole, ReactionsRole, SmileysRole, XhtmlRole, LinkPreviewRole});
}

void MessageModel::setPreview(qint64 id, const QString &path) {
    m_previews.insert(id, path);
    const int row = rowOf(id);
    if (row >= 0)
        emit dataChanged(index(row), index(row), {PreviewRole});
}

void MessageModel::setLinkPreview(qint64 id, const QVariantMap &preview) {
    if (m_linkPreviews.value(id) == preview)
        return;
    if (preview.isEmpty())
        m_linkPreviews.remove(id);
    else
        m_linkPreviews.insert(id, preview);
    const int row = rowOf(id);
    if (row >= 0)
        emit dataChanged(index(row), index(row), {LinkPreviewRole});
}

void MessageModel::setReaders(const QHash<qint64, QVariantList> &readers) {
    QSet<qint64> changed;
    for (auto it = m_readers.cbegin(); it != m_readers.cend(); ++it)
        if (readers.value(it.key()) != it.value())
            changed.insert(it.key());
    for (auto it = readers.cbegin(); it != readers.cend(); ++it)
        if (m_readers.value(it.key()) != it.value())
            changed.insert(it.key());
    m_readers = readers;
    for (const qint64 id : std::as_const(changed)) {
        const int row = rowOf(id);
        if (row >= 0)
            emit dataChanged(index(row), index(row), {ReadersRole});
    }
}

void MessageModel::clearLinkPreviews() {
    if (m_linkPreviews.isEmpty())
        return;
    m_linkPreviews.clear();
    if (!m_entries.isEmpty())
        emit dataChanged(index(0), index(m_entries.size() - 1), {LinkPreviewRole});
}

void MessageModel::setRoute(qint64 id, const QString &route) {
    m_routes.insert(id, route);
    const int row = rowOf(id);
    if (row >= 0)
        emit dataChanged(index(row), index(row), {RouteRole});
}

QString MessageModel::url(qint64 id) const {
    const int row = rowOf(id);
    return row < 0 ? QString() : m_entries.at(row).url;
}

QString MessageModel::filePath(qint64 id) const {
    const int row = rowOf(id);
    return row < 0 ? QString() : m_entries.at(row).filePath;
}

int MessageModel::rowOf(qint64 id) const {
    // Transfers are nearly always among the newest lines.
    for (int row = m_entries.size() - 1; row >= 0; --row)
        if (m_entries.at(row).id == id)
            return row;
    return -1;
}

void MessageModel::selectRange(qint64 from, qint64 to) {
    int first = rowOf(from), last = rowOf(to);
    if (first < 0 || last < 0)
        return;
    if (first > last)
        std::swap(first, last);
    for (int row = first; row <= last; ++row)
        m_selected.insert(m_entries.at(row).id);
    emit dataChanged(index(first), index(last), {SelectedRole});
    emit selectionChanged();
}

void MessageModel::toggleSelected(qint64 id) {
    const int row = rowOf(id);
    if (row < 0)
        return;
    if (!m_selected.remove(id))
        m_selected.insert(id);
    emit dataChanged(index(row), index(row), {SelectedRole});
    emit selectionChanged();
}

void MessageModel::holdSelection() {
    m_held = m_selected;
}

void MessageModel::dragRange(qint64 from, qint64 to) {
    int first = rowOf(from), last = rowOf(to);
    if (first < 0 || last < 0)
        return;
    if (first > last)
        std::swap(first, last);
    QSet<qint64> selected = m_held;
    for (int row = first; row <= last; ++row)
        selected.insert(m_entries.at(row).id);
    if (selected == m_selected)
        return;
    m_selected = selected;
    emit dataChanged(index(0), index(m_entries.size() - 1), {SelectedRole});
    emit selectionChanged();
}

void MessageModel::clearSelection() {
    if (m_selected.isEmpty())
        return;
    m_selected.clear();
    emit dataChanged(index(0), index(m_entries.size() - 1), {SelectedRole});
    emit selectionChanged();
}

QList<HistoryEntry> MessageModel::selectedEntries() const {
    QList<HistoryEntry> entries;
    for (const HistoryEntry &entry : m_entries)
        if (m_selected.contains(entry.id))
            entries << entry;
    return entries;
}

void MessageModel::setReply(qint64 id, const QVariantMap &reply) {
    m_replies.insert(id, reply);
    const int row = rowOf(id);
    if (row >= 0)
        emit dataChanged(index(row), index(row), {ReplyRole});
}

void MessageModel::setReactions(qint64 id, const QVariantList &reactions) {
    m_reactions.insert(id, reactions);
    const int row = rowOf(id);
    if (row >= 0)
        emit dataChanged(index(row), index(row), {ReactionsRole});
}

void MessageModel::setSenderFormatter(std::function<QString(const QString &)> formatter) {
    m_senderFormatter = std::move(formatter);
}

void MessageModel::refreshSenders() {
    if (!m_entries.isEmpty())
        emit dataChanged(index(0), index(m_entries.size() - 1), {SenderRole});
}

HistoryEntry MessageModel::entry(qint64 id) const {
    const int row = rowOf(id);
    return row < 0 ? HistoryEntry{} : m_entries.at(row);
}

int MessageModel::rowOfMessage(const QString &messageId) const {
    if (messageId.isEmpty())
        return -1;
    for (int row = m_entries.size() - 1; row >= 0; --row)
        if (m_entries.at(row).xmppId == messageId || m_entries.at(row).archiveId == messageId)
            return row;
    return -1;
}
