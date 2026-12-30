#pragma once

#include <functional>

#include <QColor>
#include <QDate>
#include <QDateTime>
#include <QHash>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QSettings>
#include <QSslCertificate>
#include <QSslError>
#include <QUrl>
#include <QTimer>
#include <QStringList>
#include <QVariantList>
#include <memory>

#include <QXmppTask.h>
#include <QXmppError.h>

#include "avatarstore.h"
#include "contactmodel.h"
#include "history.h"
#include "linkpreview.h"
#include "messagemodel.h"
#include "smileys.h"

class FilePicker;
class Notifier;
class QFileInfo;
class QNetworkAccessManager;
class QNetworkReply;
class QXmppVCardIq;
class QXmppClient;
class QXmppHttpUpload;
class QXmppHttpUploadManager;
class QXmppMamManager;
class QXmppMucManagerV2;
class QXmppPepBookmarkManager;
class QXmppPubSubManager;
class QXmppMessage;
class QXmppMessageReaction;
class QXmppPresence;
class QXmppRosterManager;
class QXmppSocksServer;
class QXmppTransferJob;
class QXmppTransferManager;
class QXmppVCardManager;
class SecretStore;
class WhatsAppClient;

// One XMPP account: its connection, roster, conversations, and file
// transfers, handed to QML as `backend`.
class Backend : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool starting READ starting NOTIFY signedInChanged)
    Q_PROPERTY(bool signedIn READ signedIn NOTIFY signedInChanged)
    Q_PROPERTY(QString jid READ jid NOTIFY signedInChanged)
    Q_PROPERTY(QString protocol READ protocol NOTIFY protocolChanged)
    Q_PROPERTY(bool whatsappAvailable READ whatsappAvailable CONSTANT)
    Q_PROPERTY(QString pairingQr READ pairingQr NOTIFY pairingChanged)
    Q_PROPERTY(QString pairingCode READ pairingCode NOTIFY pairingChanged)
    Q_PROPERTY(QString pairingStatus READ pairingStatus NOTIFY pairingChanged)
    Q_PROPERTY(QString playingVoiceId READ playingVoiceId NOTIFY voicePlaybackChanged)
    Q_PROPERTY(QString playingVoiceState READ playingVoiceState NOTIFY voicePlaybackChanged)
    Q_PROPERTY(qint64 playingVoicePosition READ playingVoicePosition NOTIFY voicePlaybackChanged)
    Q_PROPERTY(qint64 playingVoiceDuration READ playingVoiceDuration NOTIFY voicePlaybackChanged)
    Q_PROPERTY(double voiceSpeed READ voiceSpeed NOTIFY voicePlaybackChanged)
    Q_PROPERTY(int voiceRevision READ voiceRevision NOTIFY voiceRevisionChanged)
    Q_PROPERTY(QString host READ host NOTIFY signedInChanged)
    Q_PROPERTY(bool enabled READ enabled NOTIFY enabledChanged)
    Q_PROPERTY(bool savePassword READ savePassword WRITE setSavePassword NOTIFY savePasswordChanged)
    Q_PROPERTY(int awayMinutes READ awayMinutes WRITE setAwayMinutes NOTIFY idleTimesChanged)
    Q_PROPERTY(int xaMinutes READ xaMinutes WRITE setXaMinutes NOTIFY idleTimesChanged)
    Q_PROPERTY(bool notifications READ notifications WRITE setNotifications NOTIFY notificationsChanged)
    Q_PROPERTY(bool soundOnMessage READ soundOnMessage WRITE setSoundOnMessage NOTIFY soundOnMessageChanged)
    Q_PROPERTY(bool openOnMessage READ openOnMessage WRITE setOpenOnMessage NOTIFY openOnMessageChanged)
    Q_PROPERTY(bool notifyReactions READ notifyReactions WRITE setNotifyReactions NOTIFY notifyReactionsChanged)
    Q_PROPERTY(bool textSmileys READ textSmileys WRITE setTextSmileys NOTIFY textSmileysChanged)
    // A card with the title and picture of the page a message links to.
    Q_PROPERTY(bool linkPreviews READ linkPreviews WRITE setLinkPreviews NOTIFY linkPreviewsChanged)
    Q_PROPERTY(bool autoDownloadImages READ autoDownloadImages WRITE setAutoDownloadImages NOTIFY autoDownloadChanged)
    Q_PROPERTY(bool autoDownloadVideos READ autoDownloadVideos WRITE setAutoDownloadVideos NOTIFY autoDownloadChanged)
    Q_PROPERTY(QString closeAction READ closeAction WRITE setCloseAction NOTIFY closeActionChanged)
    // Empty for the system's own format.
    Q_PROPERTY(QString dateFormat READ dateFormat WRITE setDateFormat NOTIFY dateFormatChanged)
    Q_PROPERTY(QDate today READ today NOTIFY todayChanged)
    // Telling contacts when we've read their messages (XEP-0333).
    Q_PROPERTY(bool sendReadMarkers READ sendReadMarkers WRITE setSendReadMarkers NOTIFY sendReadMarkersChanged)
    Q_PROPERTY(bool historySyncing READ historySyncing NOTIFY historySyncChanged)
    Q_PROPERTY(int historySyncCount READ historySyncCount NOTIFY historySyncChanged)
    Q_PROPERTY(QString connectionState READ connectionState NOTIFY connectionStateChanged)
    Q_PROPERTY(QString status READ status NOTIFY statusChanged)
    // What contacts read beside our status; empty for none.
    Q_PROPERTY(QString statusMessage READ statusMessage NOTIFY statusChanged)
    // Custom statuses kept to pick again: {status, message} each, oldest first.
    Q_PROPERTY(QVariantList customStatuses READ customStatuses NOTIFY customStatusesChanged)
    Q_PROPERTY(QString errorText READ errorText NOTIFY errorTextChanged)
    Q_PROPERTY(QString certificateFingerprint READ certificateFingerprint NOTIFY certificateChanged)
    Q_PROPERTY(QStringList subscriptionRequests READ subscriptionRequests NOTIFY subscriptionRequestsChanged)
    Q_PROPERTY(QString currentChat READ currentChat NOTIFY currentChatChanged)
    Q_PROPERTY(QString currentChatName READ currentChatName NOTIFY currentChatChanged)
    Q_PROPERTY(QString currentChatPresence READ currentChatPresence NOTIFY currentChatChanged)
    Q_PROPERTY(QString currentChatStatusText READ currentChatStatusText NOTIFY currentChatChanged)
    Q_PROPERTY(QString currentChatAvatar READ currentChatAvatar NOTIFY currentChatChanged)
    // When the person was last around: "last seen today at 14:30" while
    // offline (XEP-0012, or seen going here), "idle since 14:30" while away
    // from their computer (XEP-0319); empty when unknown.
    Q_PROPERTY(QString currentChatLastSeen READ currentChatLastSeen NOTIFY lastSeenChanged)
    // Our own picture, as a file URL for QML, or empty.
    Q_PROPERTY(QString ownAvatar READ ownAvatar NOTIFY ownAvatarChanged)
    // Our nickname, as our vCard has it; empty when we have none.
    Q_PROPERTY(QString ownNickname READ ownNickname NOTIFY ownNicknameChanged)
    Q_PROPERTY(bool currentChatTyping READ currentChatTyping NOTIFY typingChanged)
    Q_PROPERTY(bool currentChatIsRoom READ currentChatIsRoom NOTIFY currentChatChanged)
    Q_PROPERTY(QStringList currentRoomParticipants READ currentRoomParticipants NOTIFY participantsChanged)
    // The server's room service (conference.*), where new rooms go.
    Q_PROPERTY(QString roomService READ roomService NOTIFY roomServiceChanged)
    Q_PROPERTY(QVariantList invitations READ invitations NOTIFY invitationsChanged)
    Q_PROPERTY(bool serverUploadAvailable READ serverUploadAvailable NOTIFY uploadSupportChanged)
    Q_PROPERTY(bool editing READ editing NOTIFY editingChanged)
    Q_PROPERTY(QString editingText READ editingText NOTIFY editingChanged)
    Q_PROPERTY(QString replyingTo READ replyingTo NOTIFY replyChanged)
    // The sidebar's mode, remembered: every contact by group, or only the
    // open conversations.
    Q_PROPERTY(bool showAllContacts READ showAllContacts WRITE setShowAllContacts NOTIFY showAllContactsChanged)
    // The sidebar narrowed to the conversations' pictures, as in ZapFast.
    Q_PROPERTY(bool sidebarCollapsed READ sidebarCollapsed WRITE setSidebarCollapsed NOTIFY sidebarCollapsedChanged)
    Q_PROPERTY(bool windowActive READ windowActive WRITE setWindowActive NOTIFY windowActiveChanged)
    Q_PROPERTY(ContactModel *contacts READ contacts CONSTANT)
    Q_PROPERTY(MessageModel *messages READ messages CONSTANT)
    Q_PROPERTY(SmileyStore *smileys READ smileys CONSTANT)

public:
    Backend(const QString &configDirectory, const QString &dataDirectory, FilePicker *filePicker,
            SecretStore *secrets, Notifier *notifier = nullptr, QObject *parent = nullptr,
            const QString &downloadDirectory = {});
    ~Backend() override;

    // Signs in with the saved account, if there is one.
    void start();

    bool starting() const { return m_starting; }
    bool signedIn() const { return m_signedIn; }
    QString jid() const { return m_jid; }
    QString protocol() const { return m_protocol; }
    bool isWhatsApp() const { return m_protocol == QLatin1String("whatsapp"); }
    bool whatsappAvailable() const;
    QString pairingQr() const { return m_waQr; }
    QString pairingCode() const { return m_waPairCode; }
    QString pairingStatus() const { return m_waState; }
    QString playingVoiceId() const { return m_playingVoiceId; }
    QString playingVoiceState() const { return m_playingVoiceState; }
    qint64 playingVoicePosition() const { return m_playingVoicePosMs; }
    qint64 playingVoiceDuration() const { return m_playingVoiceDurMs; }
    double voiceSpeed() const { return m_voiceSpeed; }
    int voiceRevision() const { return m_voiceRevision; }
    QString host() const;
    // The account this one is for, set before start(); a new one stays
    // empty until someone signs in.
    void setAccount(const QString &jid);
    // Off, the account stays in the list, offline, its history readable.
    bool enabled() const { return m_enabled; }
    void setEnabled(bool enabled);
    // Kept in the keyring; if not, asked for on every start, and again
    // after the account is turned off and on.
    bool savePassword() const;
    void setSavePassword(bool save);
    Q_INVOKABLE void setHost(const QString &host);
    int awayMinutes() const;
    void setAwayMinutes(int minutes);
    int xaMinutes() const;
    void setXaMinutes(int minutes);
    bool notifications() const;
    void setNotifications(bool on);
    bool soundOnMessage() const;
    void setSoundOnMessage(bool on);
    bool openOnMessage() const;
    void setOpenOnMessage(bool on);
    bool notifyReactions() const;
    void setNotifyReactions(bool on);
    bool textSmileys() const;
    void setTextSmileys(bool on);
    bool linkPreviews() const;
    void setLinkPreviews(bool on);
    bool autoDownloadImages() const;
    void setAutoDownloadImages(bool on);
    bool autoDownloadVideos() const;
    void setAutoDownloadVideos(bool on);
    QString closeAction() const;
    void setCloseAction(const QString &action);
    QString dateFormat() const;
    void setDateFormat(const QString &format);
    QDate today() const { return m_today; }
    // A local path as a file: URL and back, right on Windows too
    // ("file:///C:/…"), where gluing "file://" to the path is not a URL.
    Q_INVOKABLE static QString fileUrl(const QString &path);
    Q_INVOKABLE static QString localPath(const QString &url);
    // Reads WhatsApp WebP EXIF metadata (pack name & publisher) from a sticker file.
    Q_INVOKABLE static QVariantMap stickerInfo(const QString &path);
    // Copies a local image file to the system clipboard.
    Q_INVOKABLE void copyImage(const QString &path) const;
    // All image & video messages in the open chat, for the ZapFast-style media viewer.
    Q_INVOKABLE QVariantList chatMediaItems() const;
    // Contact or group profile details (avatar, phone/JID, recent media, common groups).
    Q_INVOKABLE QVariantMap contactDetails(const QString &jid) const;
    Q_INVOKABLE void toggleMute(const QString &jid);
    // WhatsApp: archives or pins a conversation (or undoes it) here and on
    // every device. Archiving unpins; at most MaxPinnedChats are pinned.
    Q_INVOKABLE void setChatArchived(const QString &jid, bool archived);
    Q_INVOKABLE void setChatPinned(const QString &jid, bool pinned);
    static constexpr int MaxPinnedChats = 3;
    Q_INVOKABLE QStringList dateFormats() const;
    // A date as the preferences show it, in the format given.
    Q_INVOKABLE QString dateExample(const QString &format) const;
    Q_INVOKABLE QString dateText(const QDateTime &stamp) const;
    // The separator of a day (yyyy-MM-dd): "Today", "Yesterday", the
    // weekday for the rest of the week, then the date.
    Q_INVOKABLE QString dayLabel(const QString &day) const;
    static QString formatDate(const QDate &date, const QString &format);
    static QString relativeDay(const QDate &day, const QDate &today, const QString &format);
    bool sendReadMarkers() const;
    void setSendReadMarkers(bool on);
    bool historySyncing() const { return m_historySyncing; }
    int historySyncCount() const { return m_historySyncCount; }
    // Where Gajim (and the Python Omajim) keep settings and history, to
    // take them over on the first run.
    void setGajimSources(const QStringList &settings, const QStringList &histories);
    QString connectionState() const;
    QString status() const { return m_status; }
    QString statusMessage() const { return m_statusMessage; }
    QVariantList customStatuses() const;
    QString errorText() const { return m_errorText; }
    QString certificateFingerprint() const;
    QStringList subscriptionRequests() const { return m_requests; }
    QString currentChat() const { return m_currentChat; }
    QString currentChatName() const;
    QString currentChatPresence() const;
    QString currentChatStatusText() const;
    QString currentChatAvatar() const;
    QString currentChatLastSeen() const;
    // The text for currentChatLastSeen, from what's known of a person.
    static QString lastSeenText(const QDateTime &lastSeen, const QDateTime &idleSince, bool online,
                                const QDateTime &now, const QString &dateFormat);
    QString ownAvatar() const;
    QString ownNickname() const { return m_ownNickname; }
    bool currentChatTyping() const { return m_typing.contains(m_currentChat); }
    bool currentChatIsRoom() const { return m_rooms.contains(m_currentChat); }
    QStringList currentRoomParticipants() const;
    QString roomService() const { return m_roomService; }
    QVariantList invitations() const { return m_invitations; }
    bool serverUploadAvailable() const;
    bool editing() const { return m_editing.id != 0; }
    // The line being corrected, as it was.
    QString editingText() const { return m_editing.body; }
    QString replyingTo() const;
    bool showAllContacts() const { return m_contacts.browsing(); }
    void setShowAllContacts(bool show);
    bool sidebarCollapsed() const { return m_sidebarCollapsed; }
    void setSidebarCollapsed(bool collapsed);
    bool windowActive() const { return m_windowActive; }
    void setWindowActive(bool active);
    ContactModel *contacts() { return &m_contacts; }
    quint16 directTransferPort() const;
    QXmppClient *client() const { return m_client.get(); }
    MessageModel *messages() { return &m_messages; }
    SmileyStore *smileys() { return m_smileys; }

    Q_INVOKABLE void signIn(const QString &jid, const QString &password, const QString &host, bool remember);
    Q_INVOKABLE void startWhatsAppPairing();
    Q_INVOKABLE void requestWhatsAppPairCode(const QString &phone);
    Q_INVOKABLE void cancelWhatsAppPairing();
    Q_INVOKABLE void openWhatsAppPhone(const QString &phone);
    Q_INVOKABLE void requestAvatar(const QString &jid);
    Q_INVOKABLE void voteWhatsAppPoll(qint64 messageId, int optionIndex);
    Q_INVOKABLE void refreshWhatsAppPoll(qint64 messageId);
    Q_INVOKABLE QVariantMap pollVoteDetails(qint64 messageId) const;
    Q_INVOKABLE void respondWhatsAppEvent(qint64 messageId, const QString &status);
    Q_INVOKABLE QVariantMap whatsAppEventDetails(qint64 messageId) const;
    Q_INVOKABLE void addWhatsAppEventToCalendar(qint64 messageId);
    Q_INVOKABLE void toggleVoice(qint64 messageId);
    Q_INVOKABLE void seekVoice(qint64 messageId, double fraction);
    Q_INVOKABLE void cycleVoiceSpeed();
    Q_INVOKABLE void stopVoice();
    Q_INVOKABLE bool isVoicePlayed(qint64 messageId) const;
    // The signed-in account for the phone, as {link, code}: an
    // omajim://login?… link sealed with the code (see LoginLink), empty
    // when there's no password or the account doesn't fit in a QR code.
    Q_INVOKABLE QVariantMap mobileLogin() const;
    Q_INVOKABLE bool verifyPassword(const QString &password) const;
    Q_INVOKABLE bool isLoginLink(const QString &uri) const;
    // Opens an omajim://login?… link (scanned or pasted) with the code the
    // computer showed, and signs in.
    Q_INVOKABLE bool signInWithLink(const QString &uri, const QString &code);
    Q_INVOKABLE void signOut();
    // Brings the server's archive back to some days ago (-1: all of it),
    // as Gajim's "Synchronize Chat History"; whether that's already here.
    Q_INVOKABLE void syncHistory(int days);
    Q_INVOKABLE bool historyReaches(int days) const;
    // A status, with a message for a custom one; a plain status has none.
    // A new custom one is kept in customStatuses.
    Q_INVOKABLE void setStatus(const QString &status, const QString &message = {});
    Q_INVOKABLE void removeCustomStatus(const QString &status, const QString &message);
    // How long the user has been away from the computer: 0 back, 1 a while
    // (away), 2 long (not available). Fed by the IdleMonitor.
    void setIdleLevel(int level);
    Q_INVOKABLE void dismissError();
    Q_INVOKABLE void trustCertificate();
    Q_INVOKABLE void rejectCertificate();

    Q_INVOKABLE void openChat(const QString &jid);
    Q_INVOKABLE void closeChat();
    // Takes a conversation off the sidebar; its history stays, and a new
    // message opens it again.
    Q_INVOKABLE void closeConversation(const QString &jid);
    Q_INVOKABLE bool sendMessage(const QString &text, const QString &xhtml = {});
    // The message field's text, in runs of one formatting each.
    Q_INVOKABLE bool sendComposed(const QVariantList &runs);
    // Up in an empty message field: our last line comes back to be
    // corrected (XEP-0308), and the next send replaces it.
    Q_INVOKABLE QString startEditingLast();
    // Any of our text lines from the last hour, as Gajim allows (XEP-0308);
    // its text to put in the message field, or empty when it can't be.
    Q_INVOKABLE bool canEdit(qint64 messageId) const;
    Q_INVOKABLE QString startEditing(qint64 messageId);
    // Sends the picked messages again to another conversation, and opens
    // it: texts as they are, files by their link on the server, or from
    // this computer when they have none.
    Q_INVOKABLE void forwardSelected(const QString &jid);
    // Our picture (XEP-0153): picked in the desktop's dialog, or from a
    // file; it goes in our vCard, and our presence tells contacts.
    Q_INVOKABLE void chooseAvatar();
    Q_INVOKABLE void setAvatar(const QString &path);
    Q_INVOKABLE void removeAvatar();
    // Our nickname, in our vCard and as XEP-0172 for clients that show it.
    Q_INVOKABLE void setNickname(const QString &nickname);
    Q_INVOKABLE void chooseSmileyPicture();
    Q_INVOKABLE void cancelEditing();
    // Answering a line (XEP-0461): the next message quotes it.
    Q_INVOKABLE void startReply(qint64 messageId);
    // Deleting messages: {everyone, moderate} says whether the lines can go
    // for everyone (ours: XEP-0424 or WhatsApp's revoke) and whether that
    // takes removing them as a room's moderator (XEP-0425). Without
    // everyone, they go from this computer's history only.
    Q_INVOKABLE QVariantMap deleteOptions(const QVariantList &ids) const;
    Q_INVOKABLE void deleteMessages(const QVariantList &ids, bool everyone, const QString &reason = {});
    Q_INVOKABLE QVariantList selectedMessageIds() const;
    Q_INVOKABLE void cancelReply();
    // Adds or takes back one of our reactions to a line (XEP-0444).
    Q_INVOKABLE void toggleReaction(qint64 messageId, const QString &emoji);
    // Adds one from the emoji picker; one we already gave stays.
    Q_INVOKABLE void addReaction(qint64 messageId, const QString &emoji);
    // The message field has text (or was just cleared); the contact sees
    // "typing" while it does.
    Q_INVOKABLE void setComposing(bool composing);
    // What was left written in a conversation's message field, as the
    // composer's runs, kept per conversation and across restarts, as
    // Gajim's drafts. Runs with no text take it away.
    Q_INVOKABLE QVariantList draft(const QString &jid) const { return m_drafts.value(jid); }
    Q_INVOKABLE void setDraft(const QString &jid, const QVariantList &runs);

    // How a file travels: "server" uploads it (XEP-0363) and sends the link,
    // which works for rooms and offline contacts; "direct" streams it to the
    // contact's device over SI (XEP-0096), as Pidgin expects.
    Q_INVOKABLE void chooseFileToSend(const QString &method = QStringLiteral("server"));
    Q_INVOKABLE void sendFile(const QString &path, const QString &method = QStringLiteral("server"));
    Q_INVOKABLE void downloadFile(qint64 messageId);
    Q_INVOKABLE void acceptFile(qint64 messageId);
    Q_INVOKABLE void refuseFile(qint64 messageId);
    Q_INVOKABLE void cancelTransfer(qint64 messageId);
    Q_INVOKABLE void openFile(const QString &path);
    // The file manager at a file's folder, with the file picked out.
    Q_INVOKABLE void openFolder(const QString &path);
    // The system's "Open with" chooser for a file: the desktop portal's on
    // Linux, the shell's on Windows. Elsewhere, the default app.
    Q_INVOKABLE void openFileWith(const QString &path);
    // Whether openFileWith asks which app, rather than opening the default.
    Q_INVOKABLE bool canChooseApp() const;
    // A copy of a file wherever the user picks, from the save dialog.
    Q_INVOKABLE void saveFileAs(const QString &path, const QString &suggestedName);
    // A message as rich text with clickable links, and opening one of them.
    Q_INVOKABLE QString formatMessage(const QString &body, const QString &linkColor, const QString &quoteColor,
                                      const QVariantMap &smileys = {}, bool forwarded = false,
                                      const QString &xhtml = {}, const QColor &bubble = {},
                                      const QColor &foreground = {}) const;
    Q_INVOKABLE int emojiOnlyCount(const QString &text) const;
    Q_INVOKABLE void openLink(const QString &url);
    // An xmpp: address (RFC 5122, XEP-0147), from a link in a message or
    // handed over by the desktop. A person's opens the conversation; ?join,
    // or an address that turns out to be a room, offers to join it with the
    // password the link carries; ?roster and ?subscribe offer to add the
    // contact; ?message also puts its text in an empty message field.
    // Nothing is joined or added without asking. False when it isn't one.
    Q_INVOKABLE bool openUri(const QString &uri);
    // What the word being typed may become, as Gajim's completion: "@ana"
    // the room's nicknames, those who wrote last first; "xmpp:jo" the
    // addresses of contacts and rooms. [{label, detail, insert}], best first.
    Q_INVOKABLE QVariantList completions(const QString &word, bool lineStart) const;
    // Nicknames matching what's typed: starting with it first, then those
    // in recent (who wrote last first), then the order given.
    static QStringList rankNicknames(const QString &typed, const QStringList &people, const QStringList &recent);
    // The selected messages as "[date time] Name: text" lines, to the clipboard.
    Q_INVOKABLE void copySelectedMessages();
    Q_INVOKABLE void copyText(const QString &text);
    // Searching the open conversation (Ctrl+F): the matching lines' ids,
    // oldest first, and the row of one on screen, loading older lines when
    // it's further back than what's shown; -1 when it's gone.
    Q_INVOKABLE QVariantList searchConversation(const QString &text) const;
    // Searching every conversation (Ctrl+G): newest matches first, with the
    // conversation's name, sender, body and time for the right sidebar.
    Q_INVOKABLE QVariantList searchAll(const QString &text) const;
    // Both take Gajim's filters (SearchQuery): from:, during:, before:,
    // after:, has:file, has:link. The words a search looks for, without
    // them, to mark in the line found.
    Q_INVOKABLE QString searchWords(const QString &text) const;
    // The calendar of the open conversation: the days of a month (1 to 31)
    // with lines, and the first line of a day or after it; 0 for none.
    Q_INVOKABLE QVariantList daysWithMessages(int year, int month) const;
    Q_INVOKABLE qint64 firstMessageFrom(int year, int month, int day) const;
    // What Ctrl+V would bring that isn't text: {kind: "files", paths} for
    // files copied in a file manager, {kind: "image"} for a picture such as
    // a screenshot, or an empty map.
    Q_INVOKABLE QVariantMap clipboardContent() const;
    Q_INVOKABLE QString clipboardText() const;
    // Saves the clipboard's picture as a PNG to send, and returns its path.
    Q_INVOKABLE QString savePastedImage();
    Q_INVOKABLE int revealMessage(qint64 id);
    // Copies text selected across messages: [{row, text}] in order, text
    // null for a line scrolled away (taken whole). Within one message just
    // its text; across several, a "[time, date] Name: text" line each, as
    // ZapFast copies.
    Q_INVOKABLE void copyTranscript(const QVariantList &parts);
    QString transcriptText(const QVariantList &parts) const;
    QString selectedMessagesText() const;
    // Gajim's history for this account: where it is and how many messages
    // it holds ({path, found, error}), and bringing them over.

    Q_INVOKABLE bool addContact(const QString &jid, const QString &name);
    // A name for a contact on this computer only; empty goes back to the
    // roster's name.
    Q_INVOKABLE void setAlias(const QString &jid, const QString &alias);
    Q_INVOKABLE void acceptRequest(const QString &jid);
    // Joins a group chat and keeps it as a bookmark on the server, so it's
    // there on the next sign-in too.
    Q_INVOKABLE bool joinRoom(const QString &jid, const QString &nickname, const QString &password = {});
    Q_INVOKABLE void leaveRoom(const QString &jid);
    // A room of ours on the server's service: {name, address, description,
    // access: open|members|password, password, listed, persistent}.
    Q_INVOKABLE bool createRoom(const QVariantMap &settings);
    Q_INVOKABLE QString roomAddressFor(const QString &name) const;
    // The open room's people, {nickname, jid, role, affiliation, self}, and
    // what we may do there, {setRoles, setAffiliations, configure,
    // changeSubject}.
    Q_INVOKABLE QVariantList roomParticipants() const;
    Q_INVOKABLE QVariantMap roomPowers() const;
    Q_INVOKABLE void kickParticipant(const QString &nickname, const QString &reason);
    Q_INVOKABLE void banParticipant(const QString &nickname, const QString &reason);
    Q_INVOKABLE void setModerator(const QString &nickname, bool moderator);
    Q_INVOKABLE void setMember(const QString &nickname, bool member);
    // The open room's settings, answered by roomSettingsRead; and changed.
    Q_INVOKABLE void requestRoomSettings();
    Q_INVOKABLE void configureRoom(const QVariantMap &settings);
    Q_INVOKABLE void inviteToRoom(const QString &jid, const QString &reason);
    Q_INVOKABLE void destroyRoom(const QString &reason);
    Q_INVOKABLE void acceptInvitation(int index);
    Q_INVOKABLE void declineInvitation(int index);
    Q_INVOKABLE void refuseRequest(const QString &jid);

    static QString presenceName(const QXmppPresence &presence);
    static QString normalizedJid(const QString &jid);

signals:
    void signedInChanged();
    void protocolChanged();
    void pairingChanged();
    void voicePlaybackChanged();
    void voiceRevisionChanged();
    void connectionStateChanged();
    void statusChanged();
    void customStatusesChanged();
    void errorTextChanged();
    void certificateChanged();
    void subscriptionRequestsChanged();
    void currentChatChanged();
    void windowActiveChanged();
    void typingChanged();
    void participantsChanged();
    void invitationsChanged();
    void uploadSupportChanged();
    void editingChanged();
    void replyChanged();
    void showAllContactsChanged();
    void sidebarCollapsedChanged();
    void ownAvatarChanged();
    void ownNicknameChanged();
    // A notification was clicked; the window should come forward.
    void raiseRequested();
    // openOnMessage is enabled and a new message arrived while this account wasn't active.
    void openOnMessageRequested();
    // An incoming message worth alerting on (not Busy, not group-chat noise).
    void messageAlerted(bool playSound);
    void roomServiceChanged();
    void roomSettingsRead(const QVariantMap &settings);
    void currentChatReselected();
    void accountsChanged();
    void enabledChanged();
    void savePasswordChanged();
    void idleTimesChanged();
    void notificationsChanged();
    void soundOnMessageChanged();
    void openOnMessageChanged();
    void notifyReactionsChanged();
    void textSmileysChanged();
    void linkPreviewsChanged();
    void autoDownloadChanged();
    void closeActionChanged();
    void dateFormatChanged();
    void todayChanged();
    void sendReadMarkersChanged();
    void historySyncChanged();
    void smileyPicturePicked(const QString &path);
    void lastSeenChanged();
    // From an xmpp: link: the window asks before joining or adding.
    void joinRoomRequested(const QString &jid, const QString &password);
    void addContactRequested(const QString &jid, const QString &name);
    // Text for the open conversation's message field, if it's empty.
    void composeRequested(const QString &text);

private:
    struct Transfer {
        QPointer<QXmppTransferJob> job;
        QString peer;
        QString finalPath;
        QString partPath;
        bool canceledHere = false;
        // How the bytes travel, shown on the file's card: direct, proxy,
        // ibb, or socks for incoming, with -ufw when ufw forced the choice.
        QString route;
    };

    void connectToServer();
    void ensureWhatsAppClient();
    QString whatsAppDataDir() const;
    void handleWhatsAppStatus(const QString &state, const QString &qr, const QString &pairCode,
                              const QString &ownJid, const QString &ownName, const QString &error);
    void handleWhatsAppChat(const QString &jid, const QString &name, bool isGroup,
                            qint64 lastActivity, int unread);
    void handleWhatsAppContact(const QString &jid, const QString &name, bool isBook);
    void handleWhatsAppAvatar(const QString &jid, const QString &path);
    void handleWhatsAppMessage(const QVariantMap &msg);
    void handleWhatsAppMessageSent(const QString &clientId, const QString &id,
                                   const QString &chat, qint64 stamp);
    void handleWhatsAppMessageFailed(const QString &clientId, const QString &chat,
                                     const QString &error);
    void handleWhatsAppMessageEdited(const QString &chat, const QString &id, const QString &body);
    void handleWhatsAppMessageRevoked(const QString &chat, const QString &id);
    void handleWhatsAppReaction(const QString &chat, const QString &messageId,
                                const QString &sender, const QString &emoji, bool outgoing, bool live);
    void handleWhatsAppReceipt(const QString &chat, const QStringList &messageIds,
                               const QString &kind, qint64 until, const QString &reader = {});
    void handleWhatsAppTyping(const QString &chat, const QString &sender, bool composing);
    void handleWhatsAppPresence(const QString &jid, bool online, qint64 lastSeen);
    void handleWhatsAppMediaDownloaded(const QString &id, const QString &chat,
                                       const QString &path, bool ok, const QString &error);
    void handleWhatsAppGroupParticipants(const QString &chat, const QString &subject,
                                         const QStringList &participants);
    void handleWhatsAppChatStarted(const QString &phone, const QString &jid, const QString &error);
    void handleWhatsAppHistoryBatch(const QVariantList &contacts, const QVariantList &chats,
                                    const QVariantList &messages);
    void handleWhatsAppLidMapping(const QString &lid, const QString &pn);
    void handleWhatsAppPreviewReady(const QString &id, const QString &chat, const QString &path);
    void handleWhatsAppVoiceState(const QString &id, const QString &state, qint64 positionMs,
                                  qint64 durationMs, double speed, const QVariantList &waveform);
    void handleWhatsAppVoiceAnalyzed(const QString &id, const QString &chat, int seconds,
                                     const QVariantList &waveform);
    void handleWhatsAppChatFlags(const QString &chat, int muted, int archived, qint64 pinned = -1);
    void handleWhatsAppChatActionFailed(const QString &chat, const QString &action, bool value, const QString &error);
    void handleWhatsAppPollVoteRaw(const QString &chat, const QString &pollId, const QString &voter,
                                   const QString &encPayloadB64, const QString &encIvB64, qint64 stamp);
    void handleWhatsAppPollVoteDecrypted(const QString &chat, const QString &pollId,
                                         const QString &voter, const QList<int> &choices, qint64 stamp);
    void handleWhatsAppPollVoted(const QString &chat, const QString &pollId, const QString &voter,
                                 const QList<int> &choices, bool ok, const QString &error);
    void applyWhatsAppPollVote(const QString &chat, const QString &pollId,
                               const QString &voter, const QList<int> &choices);
    void handleWhatsAppEventResponseRaw(const QString &chat, const QString &eventId,
                                        const QString &responder, const QString &encPayloadB64,
                                        const QString &encIvB64);
    void handleWhatsAppEventResponseDecrypted(const QString &chat, const QString &eventId,
                                              const QString &responder, const QString &status);
    void handleWhatsAppEventResponded(const QString &chat, const QString &eventId,
                                      const QString &responder, const QString &status,
                                      bool ok, const QString &error);
    void applyWhatsAppEventResponse(const QString &chat, const QString &eventId,
                                    const QString &responder, const QString &status);
    void handleWhatsAppEventCover(const QString &chat, const QString &eventId,
                                  const QString &thumbnailB64, const QString &mediaJson);
    void requestWhatsAppCardRecovery(const HistoryEntry &entry, bool force = false);
    void downloadWhatsAppVoice(qint64 messageId, bool silent = true);
    void downloadWhatsAppSticker(qint64 messageId, bool silent = true);
    void downloadWhatsAppStickerAudio(qint64 messageId, bool silent = true);
    void markVoicePlayedLocal(qint64 messageId, bool sendReceipt);
    bool sendWhatsAppMessage(const QString &body);
    void sendWhatsAppFile(const QFileInfo &info);
    void downloadWhatsAppFile(qint64 messageId, bool silent = false);
    // Changes the status; remember false leaves the saved one as it was.
    void applyStatus(const QString &status, const QString &message, bool remember);
    // An empty server follows the domain's SRV records.
    void connectTo(const QString &server, int port);
    void openHistory();
    void leaveAccount();
    void adoptGajim();
    void importGajimHistory(const QString &jid, History &history);
    // A stretch of the server's archive, page after page; reach records how
    // far back the history goes now.
    void fetchHistoryPage(const QString &account, const QDateTime &start, const QDateTime &end, const QString &after,
                          bool reach);
    void recoverDroppedMessages();
    void notify(const QString &key, const QString &title, const QString &body);
    void pickFile(const QString &method, const QString &title);
    void setError(const QString &text);
    void setSignedIn(bool signedIn);
    // How a message reached us: as it was sent, or later from the server's
    // archive. Archived ones count as unread but don't notify one by one,
    // and the first sync of an account fills the history without either.
    enum class Delivery { Live, Archived, ArchivedSilently };

    bool ingest(const QXmppMessage &message, Delivery delivery);
    void syncArchive(bool firstPage);
    void finishArchiveSync();
    // Message Displayed Synchronization (XEP-0490): how far each chat was
    // read on our devices. Fetched after the archive's catch-up, so what was
    // read elsewhere neither counts as unread nor is announced.
    void fetchDisplayed(std::function<void()> done = {});
    // Another device read up to that line: what's before it isn't unread
    // here either. Returns how many stopped being unread.
    int applyDisplayed(const QString &chat, const QString &stanzaId);
    // Whether a line just added was read elsewhere already.
    bool readElsewhere(const HistoryEntry &entry);
    void queueDisplayed(const QString &chat);
    // Who read how far in a group (XEP-0333 markers in rooms, WhatsApp's
    // receipts from each participant), shown under the line.
    void noteRead(const QString &peer, const QString &reader, const QString &messageId);
    void refreshReaders();
    QVariantMap readerInfo(const QString &peer, const QString &reader) const;
    // Ours in a room, for the others' read markers: the newest line seen.
    void sendRoomMarker(const QString &room);
    void publishDisplayed(const QString &chat);
    void handleChatState(const QString &peer, int state);
    void sendChatState(int state);

    struct Room {
        QString name;
        QString nickname;
        QString password;
        bool autojoin = true;
        // Taken in this session when the chosen one was in use; the
        // bookmark keeps the chosen one.
        QString fallbackNickname;
    };
    void addRoom(const QString &jid, const Room &room);
    void enterRoom(const QString &jid);
    void refreshRoom(const QString &jid);
    // Enters a room again after it threw us out on an error or its service
    // restarted, waiting longer after each failure (Gajim 2.7's rejoin).
    void scheduleRejoin(const QString &jid);
    void ingestRoomMessage(const QString &roomJid, const QXmppMessage &message, Delivery delivery);
    QString roomNickname(const QString &jid) const;
    void saveBookmark(const QString &jid);
    void addInvitation(const QString &room, const QString &from, const QString &reason, const QString &password,
                       bool mediated);
    void refreshPresence(const QString &bareJid);
    // Asks the server when an offline contact was last around (XEP-0012).
    void requestLastActivity(const QString &bareJid);
    void loadSeen(const QString &jid);
    void noteSeen(const QString &jid);
    void syncRoster();
    void showContact(const QString &jid);
    // Puts a conversation in the sidebar with its newest line, or at the
    // top when it has none yet.
    void openConversation(const QString &jid);
    QString previewOf(const HistoryEntry &entry) const;
    void handleAvatarHash(const QXmppPresence &presence);
    void fetchAvatar(const QString &jid);
    // Our presence for a status, with our picture's hash once known.
    QXmppPresence ownPresence(const QString &status) const;
    void refreshOwnVCard();
    // Reads our vCard, changes it, and writes it back; done runs once the
    // server took it.
    void updateOwnVCard(std::function<void(QXmppVCardIq &)> change, std::function<void()> done);
    void adoptOwnPhoto(const QByteArray &photo);
    void adoptOwnNickname(const QString &nickname);
    QString bestResource(const QString &bareJid) const;
    qint64 addEntry(HistoryEntry &entry, Delivery delivery = Delivery::Live);
    void updateTransfer(qint64 id, const QString &state, const QString &path);
    void watchTransfer(qint64 id, QXmppTransferJob *job);
    // Finds the server's SOCKS5 proxy (XEP-0065) for direct transfers.
    void discoverProxy();
    void sendFileDirect(const QFileInfo &info);
    void uploadFile(const QFileInfo &info);
    // Sends the link of an uploaded file and returns the message's id.
    QString sendFileLink(const QString &peer, const QUrl &url);
    void applyOutOfBand(HistoryEntry &entry, const QXmppMessage &message) const;
    // Applies a correction to the line it replaces, if its author wrote it.
    bool applyCorrection(const HistoryEntry &correction, const QString &replaceId);
    bool sendCorrection(const QString &body, const QString &xhtml = {});
    QString beginEditing(const HistoryEntry &entry);
    QString senderDisplayName(const QString &sender) const;
    QString authorOf(const HistoryEntry &entry) const;
    // Fills in a line's quote and reactions on screen.
    void decorate(const HistoryEntry &entry);
    void react(qint64 messageId, const QString &emoji, bool toggle);
    // Reactions and replies point at a message by its id, or in a room by
    // the id the room gave it.
    QString targetId(const HistoryEntry &entry) const;
    // Whether a line's writer is one a from: filter names.
    bool writtenBy(const HistoryEntry &entry, const QStringList &names) const;
    bool canRetract(const HistoryEntry &entry) const;
    bool canModerate(const HistoryEntry &entry) const;
    void retract(const HistoryEntry &entry);
    void moderate(const HistoryEntry &entry, const QString &reason);
    // A line shown as deleted, for everyone: by whoever wrote it, or a
    // room's moderator.
    void markRevoked(const HistoryEntry &entry, bool moderated = false, const QString &reason = {});
    // A retraction that came: only whoever wrote the line may take it back.
    void applyRetraction(const QString &peer, const QString &id, bool outgoing, const QString &sender);
    void removeLocally(const HistoryEntry &entry);
    // After a line is gone or changed: the chat's preview in the list.
    void refreshActivity(const QString &peer);
    QString ownReactionKey(const QString &peer) const;
    void applyReaction(const QString &peer, const QString &sender, const QXmppMessageReaction &reaction,
                       bool live = false);
    // Someone reacting to one of our lines, as it happens: a notification,
    // as for a message, unless the chat is on screen, quiet or Busy.
    void notifyReaction(const QString &peer, const QString &messageId, const QString &who,
                        const QStringList &before, const QStringList &after);
    void quoteReply(QXmppMessage &message, HistoryEntry &entry);
    void attachSmileys(QXmppMessage &message, HistoryEntry &entry, const QString &xhtml = {}) const;
    void sendTracked(QXmppMessage &&message, qint64 id);
    void setSendState(qint64 id, int state);
    void sendPending();
    void markRead(const QString &peer);
    void clearUnread(const QString &peer);
    void reportModeration(QXmppTask<QXmpp::Result<>> &&task, const QString &what);
    QHash<QString, QString> receivedSmileys(const QXmppMessage &message, const QString &body);
    void fetchSmileys(const HistoryEntry &entry, const QString &from);
    void syncStickers();
    void publishAllStickers();
    void applyRemoteSticker(const QString &shortcut, const QString &cid,
                            const QString &url, const QByteArray &inlineData);
    bool trustsCertificateOf(const QList<QSslError> &errors) const;
    // Shows a picture for an image file line: the file itself when it's on
    // disk, or a copy fetched into the preview cache from a known contact.
    void ensurePreview(const HistoryEntry &entry);
    void showPreview(qint64 id, const QString &path);
    QString previewPath(const QString &url) const;
    // The card for a text line's link, from the cache; a page from a known
    // contact or room is fetched for it (WhatsApp's come with the message).
    void ensureLinkPreview(const HistoryEntry &entry);
    // Where a link's card is kept: <base>.json, and its picture <base>.jpg.
    QString linkPreviewBase(const QString &link) const;
    void fetchLinkPreview(const QString &link);
    void fetchLinkPreviewImage(const QString &link, const LinkPreview::Info &info);
    void saveLinkPreview(const QString &link, LinkPreview::Info info, const QImage &image);
    void finishTransfer(qint64 id);
    QList<QSslCertificate> trustedCertificates() const;
    QString downloadDirectory() const;

    QSettings m_settings;
    QString m_dataDirectory;
    QString m_downloadDirectory;
    FilePicker *m_filePicker;
    SecretStore *m_secrets;
    Notifier *m_notifier;

    std::unique_ptr<QXmppClient> m_client;
    QXmppRosterManager *m_roster = nullptr;
    QXmppTransferManager *m_transfers = nullptr;
    QXmppSocksServer *m_socks = nullptr;
    QXmppMamManager *m_mam = nullptr;
    QXmppVCardManager *m_vcards = nullptr;
    std::unique_ptr<AvatarStore> m_avatars;
    QSet<QString> m_fetchingAvatars;
    SmileyStore *m_smileys = nullptr;
    // Ours on the way to the server, by history id.
    QSet<qint64> m_sending;
    // The newest message of theirs that asks to be told when read, by peer.
    QHash<QString, QString> m_markable;
    QSet<QString> m_fetchingSmileys;
    QXmppMucManagerV2 *m_muc = nullptr;
    QXmppPepBookmarkManager *m_bookmarks = nullptr;
    QXmppPubSubManager *m_pubsub = nullptr;
    QSet<QString> m_downloadingStickers;
    QSet<QString> m_uploadingStickers;
    QHash<QString, QString> m_stickerUrls;
    QHash<QString, Room> m_rooms;
    QSet<QString> m_joiningRooms;
    QHash<QString, int> m_rejoinAttempts;
    QSet<QString> m_rejoinPending;
    // Last seen: when a contact went offline, as seen or as the server
    // says; and since when one online hasn't touched their computer.
    QHash<QString, QDateTime> m_lastSeen;
    QHash<QString, QDateTime> m_idleSince;
    QSet<QString> m_askedLastActivity;
    // Since when we're away from the computer, for our own presence
    // (XEP-0319); invalid while we're here.
    QDateTime m_ownIdleSince;
    QVariantList m_invitations;

    // Files through the server: uploads and downloads by history line.
    QNetworkAccessManager *m_network = nullptr;
    QXmppHttpUploadManager *m_uploads = nullptr;
    QHash<qint64, std::shared_ptr<QXmppHttpUpload>> m_uploadJobs;
    QHash<qint64, QNetworkReply *> m_downloads;
    QHash<QString, QNetworkReply *> m_previewDownloads;
    // Links whose page is being fetched for a card, with the lines waiting
    // for it, and those that failed this session, not to try them again.
    QHash<QString, QList<qint64>> m_linkPreviewWaiting;
    QSet<QString> m_linkPreviewFailed;
    // Contacts in the roster, cached or from the server: whose links are
    // fetched for previews.
    QSet<QString> m_knownContacts;
    // Drafts as typed, and the ones not yet written to the history, which
    // waits for a pause in the typing.
    QHash<QString, QVariantList> m_drafts;
    QSet<QString> m_unsavedDrafts;
    QTimer *m_draftTimer = nullptr;
    void saveDrafts();
    QString m_pickMethod = QStringLiteral("server");
    QString m_proxy;
    QString m_roomService;
    QString m_saveSource;
    HistoryEntry m_editing;
    bool m_sidebarCollapsed = false;
    // Our picture's hash as our vCard has it; known once the vCard was read
    // or written in this session, empty for no picture.
    bool m_ownAvatarKnown = false;
    QString m_ownAvatarHash;
    QString m_ownNickname;
    qint64 m_replyId = 0;
    // The status before automatic away, to come back to; empty when not away.
    QString m_statusBeforeIdle;
    QString m_messageBeforeIdle;
    bool m_syncing = false;
    int m_archivedUnread = 0;
    bool m_reloadCurrentChat = false;

    // Chat states (XEP-0085): who is typing to us, until when, and who sends
    // states at all, since the spec asks to send them only to those.
    QHash<QString, QDateTime> m_typing;
    QSet<QString> m_chatStatePeers;
    QTimer *m_typingExpiry = nullptr;
    QTimer *m_pauseTimer = nullptr;
    QTimer *m_displayedTimer = nullptr;
    QSet<QString> m_displayedQueue;
    // Per chat: the line our devices last said was read, the one awaited
    // when it isn't here yet, and the time up to which all is read.
    QHash<QString, QString> m_displayedPublished;
    QHash<QString, QString> m_displayedPending;
    QHash<QString, QDateTime> m_displayedUntil;
    QHash<QString, QString> m_roomMarked;
    QTimer *m_reconnectTimer = nullptr;
    int m_reconnectFailures = 0;
    QDate m_today = QDate::currentDate();
    int m_sentState = 0;

    History m_history;
    ContactModel m_contacts;
    MessageModel m_messages;
    QHash<qint64, Transfer> m_jobs;

    bool m_starting = false;
    bool m_resolving = false;
    bool m_signedIn = false;
    bool m_enabled = true;
    // This account asked the shared file picker for something.
    bool m_picking = false;
    bool m_silentSync = false;
    bool m_forwarding = false;
    bool m_historySyncing = false;
    int m_historySyncCount = 0;
    QStringList m_gajimSettings;
    QStringList m_gajimHistories;
    QString m_jid;
    QString m_protocol = QStringLiteral("xmpp");
    std::unique_ptr<WhatsAppClient> m_wa;
    QString m_waState;
    QString m_waQr;
    QString m_waPairCode;
    QString m_waPendingDir;
    QHash<QString, qint64> m_waPendingSends;
    QHash<QString, qint64> m_waDownloads;
    QSet<QString> m_waSilentDownloads;
    QHash<QString, qint64> m_waPreviewFetching;
    QSet<QString> m_waVoiceAnalyzing;
    QString m_playingVoiceId;
    QString m_playingVoiceState = QStringLiteral("idle");
    qint64 m_playingVoicePosMs = 0;
    qint64 m_playingVoiceDurMs = 0;
    double m_voiceSpeed = 1.0;
    qint64 m_waAutoPlayVoiceId = 0;
    QSet<qint64> m_waPlayedVoiceIds;
    int m_voiceRevision = 0;
    QHash<QString, QStringList> m_waGroupParticipants;
    QHash<QString, QStringList> m_waUnreadIds;
    QHash<QString, QString> m_waLidToPn;
    QSet<QString> m_waAvatarRequested;
    struct PendingPollVote {
        QString voter;
        QString encPayloadB64;
        QString encIvB64;
        qint64 stamp = 0;
    };
    QHash<QString, QList<PendingPollVote>> m_waPendingPollVotes;
    struct PendingEventCover {
        QString thumbnailB64;
        QString mediaJson;
    };
    QHash<QString, PendingEventCover> m_waPendingEventCovers;
    QSet<QString> m_waPollVoting;
    QSet<qint64> m_waCardRecoveryRequested;
    struct PendingWaContact { QString jid; QString name; bool isBook; };
    QList<PendingWaContact> m_waContactQueue;
    QTimer *m_waContactTimer = nullptr;
    QVariantList m_waHistoryQueue;
    QTimer *m_waHistoryTimer = nullptr;
    void flushWhatsAppContacts();
    void drainWhatsAppHistory();
    QString m_password;
    QString m_status = QStringLiteral("online");
    QString m_statusMessage;
    QString m_errorText;
    QSslCertificate m_pendingCertificate;
    QStringList m_requests;
    QString m_currentChat;
    bool m_windowActive = true;
};
