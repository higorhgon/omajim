#pragma once

#include <functional>

#include <QAbstractListModel>
#include <QHash>
#include <QSet>

#include "history.h"

// The open conversation, oldest first. File transfers keep their live
// progress here, beside what the history stores.
class MessageModel : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(int count READ rowCount NOTIFY countChanged)
    Q_PROPERTY(int selectedCount READ selectedCount NOTIFY selectionChanged)

public:
    enum Role {
        IdRole = Qt::UserRole + 1,
        BodyRole,
        OutgoingRole,
        StampRole,
        KindRole,
        FilePathRole,
        FileSizeRole,
        StateRole,
        ProgressRole,
        DeliveredRole,
        SenderRole,
        UrlRole,
        EditedRole,
        PreviewRole,
        RouteRole,
        SelectedRole,
        ReplyRole,
        ReactionsRole,
        SmileysRole,
        ForwardedRole,
        XhtmlRole,
        SendStateRole,
        DayRole,
        LinkPreviewRole,
        ReadersRole,
    };

    explicit MessageModel(QObject *parent = nullptr);

    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    void reset(const QList<HistoryEntry> &entries);
    void append(const HistoryEntry &entry);
    void updateFile(qint64 id, const QString &state, const QString &filePath);
    void setProgress(qint64 id, double progress);
    void markDelivered(const QString &xmppId);
    void setSendState(qint64 id, int state);
    // Ours up to that moment, read on the other side.
    void markReadUpTo(const QDateTime &stamp);
    void setLink(qint64 id, const QString &url, const QString &xmppId);
    void applyCorrection(qint64 id, const QString &body, const QString &xhtml = {});
    void revoke(qint64 id, const QString &body, const QString &url);
    // A line deleted from this computer's history.
    void remove(qint64 id);
    void setArchiveId(qint64 id, const QString &archiveId);
    // A picture to show for a file line, as a local path; not kept in the
    // history, since it's rebuilt from the files on disk.
    void setPreview(qint64 id, const QString &path);
    void setRoute(qint64 id, const QString &route);
    // The card for the link in a text line ({url, title, description,
    // site, image}); empty for none. Rebuilt from the cache, like pictures.
    void setLinkPreview(qint64 id, const QVariantMap &preview);
    void clearLinkPreviews();
    // Who in a group read up to each line, [{name, avatar, key}]: all at
    // once, since each reader moves from one line to another.
    void setReaders(const QHash<qint64, QVariantList> &readers);
    // What a line answers ({name, text, id}) and its reactions
    // ([{emoji, count, mine, who}]), worked out by the backend.
    void setReply(qint64 id, const QVariantMap &reply);
    void setReactions(qint64 id, const QVariantList &reactions);
    void setSenderFormatter(std::function<QString(const QString &)> formatter);
    void refreshSenders();
    HistoryEntry entry(qint64 id) const;
    // The line with this message id or server id, for jumping to it; -1 if none.
    Q_INVOKABLE int rowOfMessage(const QString &messageId) const;

    // Whole messages picked with Shift+click, to copy them together.
    int selectedCount() const { return m_selected.size(); }
    // Selects every line from one message to another, in either order.
    Q_INVOKABLE void selectRange(qint64 from, qint64 to);
    Q_INVOKABLE void toggleSelected(qint64 id);
    // Shift+drag across messages: the selection as it was when the drag
    // began, plus every line from where it began to where the pointer is.
    Q_INVOKABLE void holdSelection();
    Q_INVOKABLE void dragRange(qint64 from, qint64 to);
    Q_INVOKABLE void clearSelection();
    QList<HistoryEntry> selectedEntries() const;
    const QList<HistoryEntry> &entries() const { return m_entries; }
    // What the model knows of a line, for lines on screen; empty otherwise.
    QString url(qint64 id) const;
    QString filePath(qint64 id) const;

signals:
    void countChanged();
    void selectionChanged();

private:
    int rowOf(qint64 id) const;

    QList<HistoryEntry> m_entries;
    QHash<qint64, double> m_progress;
    QHash<qint64, QString> m_previews;
    QHash<qint64, QString> m_routes;
    QHash<qint64, QVariantMap> m_linkPreviews;
    QHash<qint64, QVariantList> m_readers;
    QSet<qint64> m_selected;
    QSet<qint64> m_held;
    QHash<qint64, QVariantMap> m_replies;
    QHash<qint64, QVariantList> m_reactions;
    std::function<QString(const QString &)> m_senderFormatter;
};
