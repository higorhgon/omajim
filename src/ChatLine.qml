import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// One line of the conversation: a message bubble, or a file with its
// transfer state. A full-width item, since ListView pins delegates to x: 0.
Item {
    id: line

    required property int index
    required property var messageId
    required property string body
    required property bool outgoing
    required property var stamp
    required property string kind
    required property string filePath
    required property string fileSize
    required property string transferState
    required property double progress
    required property bool delivered
    // 0 waiting, 1 sent, 2 delivered, 3 read (HistoryEntry::SendState).
    required property int sendState
    required property string sender
    required property string url
    required property bool edited
    required property bool forwarded
    required property string xhtml
    required property string preview
    required property string route
    required property bool selected
    required property var reply
    required property var reactions
    required property var smileys
    // The card of the page the text links to: {url, title, description,
    // site, image}; empty for none.
    required property var linkPreview
    // In a group, who read up to this line: [{key, name, avatar}].
    required property var readers
    readonly property bool hasReaders: !!(readers && readers.length > 0)
    readonly property bool hasLinkPreview: kind === "text" && sticker === "" && !hasWaCard
        && !!(linkPreview && linkPreview.url)
    // The picture, when the message is one custom smiley and nothing else.
    readonly property string sticker: {
        backend.smileys.revision
        const texts = Object.keys(smileys || {})
        if (kind !== "text" || texts.length !== 1 || body.trim() !== texts[0])
            return ""
        const path = backend.smileys.pathOf(smileys[texts[0]])
        return backend.fileUrl(path)
    }
    readonly property bool isWaSticker: kind === "file"
        && url.indexOf("wa-media:") === 0
        && url.indexOf("\"kind\":\"sticker\"") >= 0
    readonly property bool isMediaVisual: kind === "file" && !isWaSticker
        && (preview !== "" || (url.indexOf("wa-media:") === 0
            && (url.indexOf("\"kind\":\"image\"") >= 0 || url.indexOf("\"kind\":\"video\"") >= 0)))

    // Structured WhatsApp card (poll, location, live_location, contact).
    // Parses `wa-card:{...}` JSON when present, and falls back gracefully for
    // older plain-text messages already stored in history.sqlite.
    readonly property var waCard: {
        if (kind !== "text")
            return null
        if (url.indexOf("wa-card:") === 0) {
            try {
                const parsed = JSON.parse(url.slice(8))
                if (parsed && parsed.type)
                    return parsed
            } catch (e) {}
        }
        const trimmed = body.trim()
        if (trimmed.indexOf("📍 ") === 0) {
            const lines = trimmed.split("\n")
            const title = lines[0].slice(3).trim()
            let lat = 0, lon = 0, hasCoords = false
            const extra = []
            for (let i = 1; i < lines.length; ++i) {
                const m = lines[i].match(/maps\.google\.com\/\?q=([-\d.]+),([-\d.]+)/)
                if (m) {
                    lat = parseFloat(m[1])
                    lon = parseFloat(m[2])
                    hasCoords = true
                } else if (lines[i].trim() !== "") {
                    extra.push(lines[i].trim())
                }
            }
            if (hasCoords) {
                if (title === "Localização em tempo real") {
                    return {
                        type: "live_location",
                        lat: lat,
                        lon: lon,
                        caption: extra.join("\n"),
                        updated: Math.floor(stamp.getTime() / 1000),
                        ended: false,
                        newer_on_phone: true
                    }
                }
                return {
                    type: "location",
                    lat: lat,
                    lon: lon,
                    name: title === "Localização" ? "" : title,
                    address: extra.join("\n")
                }
            }
        }
        if (trimmed.indexOf("👤 ") === 0) {
            const blocks = trimmed.split("\n\n")
            const contacts = []
            for (let b = 0; b < blocks.length; ++b) {
                const lines = blocks[b].split("\n")
                if (lines.length === 0 || lines[0].indexOf("👤 ") !== 0)
                    continue
                const name = lines[0].slice(3).trim()
                const phones = []
                for (let i = 1; i < lines.length; ++i) {
                    const p = lines[i].trim()
                    if (p !== "")
                        phones.push(p)
                }
                contacts.push({name: name || qsTr("Contact"), phones: phones})
            }
            if (contacts.length > 0)
                return {type: "contact", contacts: contacts}
        }
        if (trimmed.indexOf("📊 ") === 0) {
            const lines = trimmed.split("\n")
            const question = lines[0].slice(3).trim()
            const opts = []
            for (let i = 1; i < lines.length; ++i) {
                const l = lines[i].trim()
                if (l.indexOf("• ") === 0)
                    opts.push(l.slice(2).trim())
            }
            if (question !== "" && opts.length > 0) {
                return {
                    type: "poll",
                    question: question,
                    options: opts,
                    selectable: 0,
                    votes: {},
                    legacy: true
                }
            }
        }
        if (trimmed.indexOf("📅 ") === 0) {
            const lines = trimmed.split("\n")
            const name = lines[0].slice(3).trim()
            const desc = lines.slice(1).join("\n").trim()
            if (name !== "")
                return {type: "event", name: name, description: desc, responses: {}, legacy: true}
        }
        if (trimmed.indexOf("💳 ") === 0) {
            const title = trimmed.slice(3).trim()
            return {type: "pix", title: title || qsTr("Payment")}
        }
        return null
    }
    readonly property bool hasWaCard: waCard !== null
    readonly property bool isRevokedCard: hasWaCard && waCard.type === "revoked"
    readonly property bool isPassiveCard: hasWaCard
        && (waCard.type === "revoked" || waCard.type === "view_once"
            || waCard.type === "live_location_phone" || waCard.type === "phone_only"
            || waCard.type === "waiting" || waCard.type === "unsupported")
    // ZapFast jumbo emoji rule: 1 to 3 emojis alone render at 2.4x body size (35px).
    readonly property int emojiOnlyCount: (kind === "text" && sticker === "" && !hasWaCard && xhtml === "")
        ? backend.emojiOnlyCount(body) : 0
    readonly property bool isBigEmoji: emojiOnlyCount >= 1 && emojiOnlyCount <= 3

    readonly property var ui: theme.colors

    // The link under the pointer when the line's menu was opened, so the
    // menu can offer to copy it.
    property string pressLink: ""

    width: ListView.view.width
    height: bubble.height + (hasReaders ? readersRow.height + 4 : 0)

    readonly property string stateLabel: {
        switch (transferState) {
        case "offered": return outgoing ? qsTr("Waiting for them to accept") : qsTr("Wants to send you this file")
        case "active": return qsTr("%1% transferred").arg(Math.round(progress * 100))
        case "uploading": return qsTr("%1% uploaded").arg(Math.round(progress * 100))
        case "downloading": return qsTr("%1% downloaded").arg(Math.round(progress * 100))
        case "remote": return qsTr("On the server")
        case "done": return outgoing ? qsTr("Sent") : qsTr("Saved")
        case "refused": return outgoing ? qsTr("They declined") : qsTr("Declined")
        case "canceled": return qsTr("Canceled")
        }
        return qsTr("Failed")
    }
    readonly property bool busy: ["active", "uploading", "downloading"].indexOf(transferState) >= 0

    // A copy of the file on this computer: the file itself once it's here,
    // or the preview of a picture still on the server.
    readonly property string localPath: transferState === "done" && filePath !== "" ? filePath
                                      : backend.localPath(preview)

    // Size, and how it's going while it isn't done.
    readonly property string fileDetails: [fileSize,
        transferState === "done" ? "" : stateLabel,
        busy || transferState === "offered" ? routeLabel : ""].filter(part => part !== "").join(" · ")

    readonly property string fileIcon: {
        const suffix = body.split(".").pop().toLowerCase()
        if (["png", "jpg", "jpeg", "gif", "webp", "bmp", "svg"].indexOf(suffix) >= 0) return "file-image"
        if (["mp4", "mkv", "webm", "mov", "avi"].indexOf(suffix) >= 0) return "file-video"
        if (["mp3", "ogg", "opus", "flac", "wav", "m4a"].indexOf(suffix) >= 0) return "file-audio"
        if (["zip", "tar", "gz", "xz", "bz2", "7z", "rar", "zst"].indexOf(suffix) >= 0) return "file-archive"
        if (["html", "htm", "css", "js", "ts", "json", "xml", "py", "php", "c", "cpp", "h", "rs", "sh", "sql", "qml"].indexOf(suffix) >= 0) return "file-code"
        if (["txt", "md", "pdf", "doc", "docx", "odt", "rtf", "csv", "xls", "xlsx", "ods"].indexOf(suffix) >= 0) return "file-text"
        return "file"
    }

    // The icon buttons a file's line offers, as {icon, label, action}.
    readonly property var fileActions: {
        const actions = []
        if (kind !== "file")
            return actions
        if (!outgoing && url !== "" && ["remote", "failed", "canceled"].indexOf(transferState) >= 0)
            actions.push({icon: "download", label: transferState === "remote" ? qsTr("Download") : qsTr("Try again"), action: "download"})
        if (busy || (outgoing && transferState === "offered"))
            actions.push({icon: "close", label: qsTr("Cancel"), action: "cancel"})
        if (transferState === "done" && filePath !== "")
            actions.push({icon: "folder", label: qsTr("Open the folder"), action: "folder"})
        if (localPath !== "" && !busy)
            actions.push({icon: "save", label: qsTr("Save as…"), action: "save"})
        return actions
    }

    function runFileAction(action) {
        switch (action) {
        case "download": backend.downloadFile(line.messageId); break
        case "cancel": backend.cancelTransfer(line.messageId); break
        case "folder": backend.openFolder(line.filePath); break
        case "save": backend.saveFileAs(line.localPath, line.body); break
        }
    }
    // The way a direct transfer goes, as the Python Omajim showed it.
    readonly property string routeLabel: {
        switch (route) {
        case "direct": return qsTr("direct connection")
        case "socks": return qsTr("SOCKS5 connection")
        case "proxy-ufw": return qsTr("through the server's proxy, port blocked by ufw")
        case "ibb": return qsTr("through the server (IBB)")
        case "ibb-ufw": return qsTr("through the server (IBB), port blocked by ufw")
        }
        return ""
    }

    Text {
        id: senderMeasure
        visible: false
        text: line.sender
        font.pixelSize: 12
        font.weight: Font.DemiBold
    }

    // Measured as it will show, styling included: code is wider than the
    // plain text with its markers.
    Text {
        id: measure
        visible: false
        text: line.kind === "text" ? bodyText.text : line.body
        textFormat: Text.RichText
        font.pixelSize: line.isBigEmoji ? 35 : 14
    }

    Rectangle {
        id: bubble
        x: line.outgoing ? line.width - width - 20 : 20
        // Sized from the text laid out on one line, so short messages get a
        // snug bubble and long ones wrap at the maximum width. Until the
        // measure is laid out (Text only does it once the line is complete)
        // the widest: born narrow, a long link would wrap into a line many
        // times its height, and the list, placing it at the end, would keep
        // recreating it as it shrinks, without end.
        readonly property bool isMediaCard: !!(fileLoader.item && fileLoader.item.pictureCard && fileLoader.item.pictureCard.visible)
        readonly property bool overlayStamp: isMediaCard
            && !(fileLoader.item && fileLoader.item.hasCaption)
            && !(line.reactions && line.reactions.length > 0)
            && !line.forwarded && !line.edited
        readonly property bool tightMedia: overlayStamp && line.sender === "" && !(line.reply && line.reply.id)
        width: Math.min(line.width * 0.72, line.kind === "file"
                        ? (line.isWaSticker
                           ? Math.max(160, (reactionLoader.item ? reactionLoader.item.implicitWidth + 8 : 0) + Math.ceil(stampRow.implicitWidth) + 2) + 28
                           : line.url.indexOf("wa-media:") === 0 && line.url.indexOf("\"kind\":\"audio\"") >= 0 ? 340
                           : line.isMediaVisual ? 320 : 420)
                        : line.hasWaCard
                        ? (line.waCard.type === "revoked" ? 236
                           : (line.waCard.type === "view_once" || line.waCard.type === "live_location_phone"
                              || line.waCard.type === "phone_only" || line.waCard.type === "waiting"
                              || line.waCard.type === "unsupported" || line.waCard.type === "pix") ? 316
                           : line.waCard.type === "contact" ? 296 : 324)
                        : line.sticker !== "" ? Math.max(stickerLoader.Layout.preferredWidth,
                                                         (reactionLoader.item ? reactionLoader.item.implicitWidth + 8 : 0) + Math.ceil(stampRow.implicitWidth) + 2) + 28
                        : measure.implicitWidth <= 0 ? line.width * 0.72
                        : Math.max(Math.ceil(measure.implicitWidth) + 2, Math.ceil(senderMeasure.implicitWidth) + 2,
                                   line.reply && line.reply.id ? 220 : 64,
                                   line.hasLinkPreview ? 300 : 0,
                                   (reactionLoader.item ? reactionLoader.item.implicitWidth + 8 : 0) + Math.ceil(stampRow.implicitWidth) + 2) + 28)
        height: content.implicitHeight + (tightMedia ? 8 : 20)
        radius: theme.radius
        // Ours in a tint of the accent, theirs on the theme's button color.
        readonly property bool holding: Qt.platform.os === "android" && androidBubbleTap.pressed
        scale: holding ? 0.975 : 1.0
        Behavior on scale {
            enabled: Qt.platform.os === "android"
            NumberAnimation { duration: 120; easing.type: Easing.OutCubic }
        }
        color: line.selected ? Qt.tint(line.ui.background, Qt.alpha(line.ui.accent, 0.3))
             : holding ? Qt.tint(line.ui.background, Qt.alpha(line.ui.accent, 0.22))
             : line.outgoing ? Qt.tint(line.ui.background, Qt.alpha(line.ui.accent, 0.16)) : line.ui.button
        Behavior on color {
            enabled: Qt.platform.os === "android"
            ColorAnimation { duration: 120 }
        }
        border.color: line.selected ? line.ui.accent : line.outgoing ? Qt.alpha(line.ui.accent, 0.4) : "transparent"
        border.width: line.selected ? 2 : 1

        // On Android, TapHandler lives inside bubble (not full-width line) so
        // system edge-swipe Back gestures never trigger press/long-press on a bubble,
        // and never steals vertical scroll drags from the ListView.
        TapHandler {
            id: androidBubbleTap
            enabled: Qt.platform.os === "android"
            gesturePolicy: TapHandler.DragThreshold
            longPressThreshold: 0.38
            onTapped: eventPoint => {
                const view = line.ListView.view
                if (view && view.mobileSelecting) {
                    view.toggleMobilePick({
                        messageId: line.messageId,
                        body: line.body,
                        kind: line.kind,
                        editable: backend.canEdit(line.messageId),
                        link: line.linkUnder(eventPoint.position.x, eventPoint.position.y)
                    })
                    return
                }
                if (line.kind !== "text")
                    return
                const point = bubble.mapToItem(bodyText, eventPoint.position.x, eventPoint.position.y)
                const link = bodyText.linkAt(point.x, point.y)
                if (link !== "")
                    backend.openLink(link)
            }
            onLongPressed: {
                Qt.inputMethod.hide()
                const view = line.ListView.view
                if (view) {
                    view.toggleMobilePick({
                        messageId: line.messageId,
                        body: line.body,
                        kind: line.kind,
                        editable: backend.canEdit(line.messageId),
                        // The handler keeps the pressed point, and the
                        // long press fires while the finger is still down.
                        link: line.linkUnder(androidBubbleTap.point.position.x, androidBubbleTap.point.position.y)
                    })
                }
            }
        }

        ColumnLayout {
            id: content
            anchors.fill: parent
            anchors.topMargin: bubble.tightMedia ? 4 : 10
            anchors.bottomMargin: bubble.tightMedia ? 4 : 10
            anchors.leftMargin: bubble.tightMedia ? 4 : 14
            anchors.rightMargin: bubble.tightMedia ? 4 : 14
            spacing: 4

            // In a group chat, who wrote it, in a color that stays theirs;
            // our own nickname too, as Gajim shows it.
            Label {
                visible: line.sender !== ""
                text: line.sender
                font.pixelSize: 12
                font.weight: Font.DemiBold
                color: {
                    let hash = 0
                    for (let i = 0; i < line.sender.length; ++i)
                        hash = (hash * 31 + line.sender.charCodeAt(i)) >>> 0
                    return Qt.hsla((hash % 360) / 360, 0.6, 0.68, 1)
                }
            }

            // The line this one answers; a click scrolls to it.
            Loader {
                id: quoteLoader
                Layout.fillWidth: true
                active: !!(line.reply && line.reply.id)
                visible: active
                sourceComponent: Rectangle {
                    id: quote
                    implicitHeight: quoteColumn.implicitHeight + 12
                    radius: Math.min(4, theme.radius)
                    color: Qt.alpha(line.ui.background, 0.6)

                    Rectangle {
                        width: 3
                        height: parent.height
                        color: line.ui.accent
                    }
                    ColumnLayout {
                        id: quoteColumn
                        anchors.fill: parent
                        anchors.margins: 6
                        anchors.leftMargin: 12
                        spacing: 1
                        Label {
                            Layout.fillWidth: true
                            visible: text !== ""
                            text: line.reply ? line.reply.name || "" : ""
                            color: line.ui.accent
                            font.pixelSize: 12
                            font.weight: Font.DemiBold
                            elide: Text.ElideRight
                        }
                        Label {
                            Layout.fillWidth: true
                            text: line.reply ? line.reply.text || "" : ""
                            color: line.ui.muted
                            font.pixelSize: 12
                            elide: Text.ElideRight
                            maximumLineCount: 2
                            wrapMode: Text.Wrap
                        }
                    }
                    TapHandler {
                        onTapped: {
                            const row = backend.messages.rowOfMessage(line.reply.id)
                            if (row >= 0)
                                line.ListView.view.showRow(row)
                        }
                    }
                }
            }

            // A message that's a custom smiley alone, large, as ZapFast shows
            // a sticker; a GIF or WebP plays.
            Loader {
                id: stickerLoader
                active: line.sticker !== ""
                visible: active
                Layout.preferredWidth: item ? item.fitWidth : 0
                Layout.preferredHeight: item ? item.fitHeight : 0
                sourceComponent: AnimatedImage {
                    id: stickerImage
                    source: line.sticker
                    // Up to 160 a side, keeping its shape (from the picture's own
                    // size: an Image's implicit one follows what it's given).
                    readonly property real fit: sourceSize.width > 0
                                                ? Math.min(160 / sourceSize.width, 160 / sourceSize.height) : 0
                    readonly property int fitWidth: Math.round(sourceSize.width * fit)
                    readonly property int fitHeight: Math.round(sourceSize.height * fit)
                    fillMode: Image.PreserveAspectFit
                    smooth: true
                    mipmap: Qt.platform.os !== "android"
                    TapHandler {
                        onTapped: line.ListView.view.openStickerViewer({
                            messageId: line.messageId,
                            preview: line.sticker,
                            localPath: backend.localPath(line.sticker),
                            hasAudio: false
                        })
                    }
                }
            }

            // Escaped and linkified in C++; a link opens in the browser.
            TextEdit {
                id: bodyText
                Layout.fillWidth: true
                visible: line.kind === "text" && line.sticker === "" && !line.hasWaCard
                text: {
                    // Again when a custom smiley's picture arrives.
                    backend.smileys.revision
                    return backend.formatMessage(line.body, line.ui.accent, line.ui.muted, line.smileys, line.forwarded,
                                                 line.xhtml, bubble.color, line.ui.foreground)
                }
                textFormat: TextEdit.RichText
                readOnly: true
                // Selection is the conversation's, so it can run across
                // messages; the pointer below drives it. On Android, disable
                // input handling on TextEdit completely so touches never focus
                // it or steal drags from the ListView.
                selectByMouse: false
                activeFocusOnPress: false
                enabled: Qt.platform.os !== "android"
                persistentSelection: true
                wrapMode: TextEdit.Wrap
                color: line.ui.foreground
                // The accent, as text selections go in most apps: the theme's
                // own selection color is a gray for terminals, close to the
                // bubbles' and lost on them.
                selectionColor: line.ui.accent
                selectedTextColor: line.ui.accentText
                font.pixelSize: line.isBigEmoji ? 35 : 14
            }

            // The card of the page the text links to; a click opens it.
            Loader {
                id: linkCardLoader
                Layout.fillWidth: true
                active: line.hasLinkPreview
                visible: active
                sourceComponent: Rectangle {
                    objectName: "linkPreviewCard"
                    implicitHeight: linkColumn.implicitHeight + 16
                    radius: Math.min(6, theme.radius)
                    color: Qt.alpha(line.ui.background, 0.6)
                    clip: true

                    Rectangle {
                        width: 3
                        height: parent.height
                        color: line.ui.accent
                    }
                    ColumnLayout {
                        id: linkColumn
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.top: parent.top
                        anchors.margins: 8
                        anchors.leftMargin: 12
                        spacing: 3
                        Image {
                            id: linkImage
                            Layout.fillWidth: true
                            visible: source.toString() !== "" && status === Image.Ready
                            Layout.preferredHeight: visible && sourceSize.width > 0
                                                    ? Math.min(180, width * sourceSize.height / sourceSize.width) : 0
                            Layout.bottomMargin: visible ? 3 : 0
                            source: line.linkPreview.image || ""
                            fillMode: Image.PreserveAspectCrop
                            asynchronous: true
                            smooth: true
                        }
                        Label {
                            Layout.fillWidth: true
                            visible: text !== ""
                            text: line.linkPreview.site || ""
                            color: line.ui.muted
                            font.pixelSize: 11
                            elide: Text.ElideRight
                        }
                        Label {
                            Layout.fillWidth: true
                            visible: text !== ""
                            text: line.linkPreview.title || ""
                            color: line.ui.foreground
                            font.pixelSize: 13
                            font.weight: Font.DemiBold
                            wrapMode: Text.Wrap
                            maximumLineCount: 2
                            elide: Text.ElideRight
                        }
                        Label {
                            Layout.fillWidth: true
                            visible: text !== ""
                            text: line.linkPreview.description || ""
                            color: line.ui.muted
                            font.pixelSize: 12
                            wrapMode: Text.Wrap
                            maximumLineCount: 3
                            elide: Text.ElideRight
                        }
                    }
                    TapHandler {
                        onTapped: backend.openLink(line.linkPreview.url)
                    }
                }
            }

            // Rich WhatsApp cards: interactive polls, location & live location
            // with map previews, and contact cards with Chat & Copy actions.
            Loader {
                id: waCardLoader
                Layout.fillWidth: true
                active: line.hasWaCard
                visible: active
                sourceComponent: ColumnLayout {
                    id: waCardRoot
                    spacing: 0
                    readonly property var card: line.waCard || ({})
                    readonly property string cardType: card.type || ""

                    // Poll computed state
                    readonly property var pollOptions: cardType === "poll" && card.options ? card.options : []
                    readonly property var pollVotesMap: cardType === "poll" && card.votes ? card.votes : ({})
                    readonly property bool pollCanVote: cardType === "poll" && !card.legacy && !!(card.secret && card.creator)
                    readonly property int pollSelectable: cardType === "poll" && card.selectable ? Number(card.selectable) : 0
                    readonly property var pollStats: {
                        const counts = []
                        for (let i = 0; i < pollOptions.length; ++i)
                            counts.push(0)
                        let totalVoters = 0
                        let maxCount = 0
                        const myVotes = []
                        const own = (backend.jid || "").toLowerCase()
                        const keys = Object.keys(pollVotesMap)
                        for (let k = 0; k < keys.length; ++k) {
                            const voter = keys[k]
                            const chosen = pollVotesMap[voter]
                            if (!chosen || !chosen.length)
                                continue
                            totalVoters += 1
                            const isMe = voter.toLowerCase() === own
                            for (let j = 0; j < chosen.length; ++j) {
                                const idx = Number(chosen[j])
                                if (idx >= 0 && idx < counts.length) {
                                    counts[idx] += 1
                                    if (counts[idx] > maxCount)
                                        maxCount = counts[idx]
                                    if (isMe && myVotes.indexOf(idx) < 0)
                                        myVotes.push(idx)
                                }
                            }
                        }
                        return {counts: counts, totalVoters: totalVoters, maxCount: maxCount, myVotes: myVotes}
                    }

                    // Live location state (expires 8 hours after start, matching WhatsApp & ZapFast)
                    readonly property bool liveEnded: {
                        if (cardType !== "live_location")
                            return false
                        if (card.ended)
                            return true
                        const started = Math.floor(line.stamp.getTime() / 1000)
                        const nowSec = Math.floor(Date.now() / 1000)
                        return nowSec - started > 8 * 60 * 60
                    }

                    function formatClock(unixSec) {
                        if (!unixSec || unixSec <= 0)
                            return ""
                        const d = new Date(unixSec * 1000)
                        return d.toLocaleTimeString(Qt.locale(), Locale.ShortFormat)
                    }

                    // Revoked / deleted-for-everyone message (ZapFast style)
                    RowLayout {
                        visible: cardType === "revoked"
                        Layout.fillWidth: true
                        spacing: 7

                        AppIcon {
                            Layout.alignment: Qt.AlignVCenter
                            implicitWidth: 15
                            implicitHeight: 15
                            name: "ban"
                            color: line.ui.muted
                        }
                        Label {
                            Layout.fillWidth: true
                            // A room's moderator's removal says so, and why.
                            text: !card.moderated ? qsTr("This message was deleted")
                                  : card.reason ? qsTr("Removed by a moderator: %1").arg(card.reason)
                                  : qsTr("Removed by a moderator")
                            color: line.ui.muted
                            font.pixelSize: 13
                            font.italic: true
                            wrapMode: Text.Wrap
                        }
                    }

                    // View-once media placeholder (ZapFast style: circular badge with
                    // smartphone icon, bold title, and muted privacy note).
                    RowLayout {
                        visible: cardType === "view_once"
                        Layout.fillWidth: true
                        spacing: 12

                        Rectangle {
                            Layout.alignment: Qt.AlignVCenter
                            implicitWidth: 42
                            implicitHeight: 42
                            radius: 21
                            color: Qt.alpha(line.ui.accent, 0.16)

                            AppIcon {
                                anchors.centerIn: parent
                                implicitWidth: 20
                                implicitHeight: 20
                                name: "smartphone"
                                color: line.ui.accent
                            }
                        }
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 2
                            Label {
                                Layout.fillWidth: true
                                text: {
                                    switch (card.media) {
                                    case "photo": return qsTr("View once photo")
                                    case "video": return qsTr("View once video")
                                    case "voice": return qsTr("View once voice message")
                                    case "audio": return qsTr("View once audio")
                                    default: return qsTr("View once message")
                                    }
                                }
                                color: line.ui.foreground
                                font.pixelSize: 14
                                font.weight: Font.DemiBold
                                wrapMode: Text.Wrap
                            }
                            Label {
                                Layout.fillWidth: true
                                text: qsTr("For your privacy, it opens only on your phone.")
                                color: line.ui.muted
                                font.pixelSize: 12
                                wrapMode: Text.Wrap
                            }
                        }
                    }

                    // Masked live-location / phone-only / waiting / unsupported placeholders.
                    RowLayout {
                        visible: cardType === "live_location_phone" || cardType === "phone_only"
                                 || cardType === "waiting" || cardType === "unsupported"
                        Layout.fillWidth: true
                        spacing: 12

                        Rectangle {
                            Layout.alignment: Qt.AlignVCenter
                            implicitWidth: 42
                            implicitHeight: 42
                            radius: 21
                            color: Qt.alpha(cardType === "live_location_phone" || cardType === "unsupported"
                                            ? line.ui.accent : line.ui.muted, 0.16)

                            AppIcon {
                                anchors.centerIn: parent
                                implicitWidth: 20
                                implicitHeight: 20
                                name: cardType === "live_location_phone" ? "pin"
                                    : cardType === "waiting" ? "clock"
                                    : cardType === "unsupported" ? "alert-circle" : "smartphone"
                                color: (cardType === "live_location_phone" || cardType === "unsupported")
                                       ? line.ui.accent : line.ui.muted
                            }
                        }
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 2
                            Label {
                                Layout.fillWidth: true
                                text: cardType === "live_location_phone" ? qsTr("Live location")
                                    : cardType === "waiting" ? qsTr("Waiting for this message")
                                    : cardType === "unsupported" ? qsTr("Unsupported message")
                                    : qsTr("Phone-only message")
                                color: line.ui.foreground
                                font.pixelSize: 14
                                font.weight: Font.DemiBold
                                wrapMode: Text.Wrap
                            }
                            Label {
                                Layout.fillWidth: true
                                text: cardType === "live_location_phone"
                                      ? qsTr("Open WhatsApp on your phone to follow it.")
                                      : cardType === "waiting"
                                      ? qsTr("Open WhatsApp on your phone to receive it.")
                                      : cardType === "unsupported"
                                      ? qsTr("Open WhatsApp on your phone to view it.")
                                      : qsTr("This message can only be seen on your phone.")
                                color: line.ui.muted
                                font.pixelSize: 12
                                wrapMode: Text.Wrap
                            }
                        }
                    }

                    // Pix / Payment request card
                    ColumnLayout {
                        id: pixCardCol
                        visible: cardType === "pix"
                        Layout.fillWidth: true
                        spacing: 8
                        property bool pixCopied: false
                        Timer {
                            id: pixCopyTimer
                            interval: 1800
                            onTriggered: pixCardCol.pixCopied = false
                        }

                        function pixEmvTlv(id, val) {
                            const len = String(val.length)
                            return id + (len.length < 2 ? "0" + len : len) + val
                        }
                        function pixSanitizeAscii(str, maxLen) {
                            if (!str) return ""
                            const stripped = str.normalize("NFD").replace(/[\u0300-\u036f]/g, "")
                                                .replace(/[^\x20-\x7E]/g, "").replace(/\s+/g, " ").trim()
                            return stripped.slice(0, maxLen).trim()
                        }
                        function pixCrc16(str) {
                            let crc = 0xFFFF
                            for (let i = 0; i < str.length; ++i) {
                                crc ^= (str.charCodeAt(i) & 0xFF) << 8
                                for (let b = 0; b < 8; ++b)
                                    crc = (crc & 0x8000) ? (((crc << 1) ^ 0x1021) & 0xFFFF) : ((crc << 1) & 0xFFFF)
                            }
                            return ("0000" + crc.toString(16).toUpperCase()).slice(-4)
                        }
                        function buildPixBrCode(key, merchant, amountLabel, txid) {
                            const k = (key || "").trim()
                            if (k === "")
                                return ""
                            const acct = pixEmvTlv("26", pixEmvTlv("00", "BR.GOV.BCB.PIX") + pixEmvTlv("01", k))
                            const merch = pixSanitizeAscii(merchant, 25) || "PIX"
                            const cleanTx = (txid || "").replace(/[^A-Za-z0-9]/g, "").slice(0, 25) || "***"
                            let amtDec = ""
                            if (amountLabel) {
                                const m = String(amountLabel).match(/R\$\s*([\d.]+),(\d{2})/)
                                if (m)
                                    amtDec = m[1].replace(/\./g, "") + "." + m[2]
                            }
                            let p = pixEmvTlv("00", "01") + acct + pixEmvTlv("52", "0000") + pixEmvTlv("53", "986")
                            if (amtDec !== "")
                                p += pixEmvTlv("54", amtDec)
                            p += pixEmvTlv("58", "BR")
                               + pixEmvTlv("59", merch)
                               + pixEmvTlv("60", "SAO PAULO")
                               + pixEmvTlv("62", pixEmvTlv("05", cleanTx))
                               + "6304"
                            return p + pixCrc16(p)
                        }

                        readonly property string pixQrPayload: {
                            if (cardType !== "pix")
                                return ""
                            if (card.qr && card.qr !== "")
                                return card.qr
                            if (card.key && card.key !== "")
                                return buildPixBrCode(card.key, card.merchant, card.amount, card.txid)
                            return ""
                        }

                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 12

                            Rectangle {
                                Layout.alignment: Qt.AlignVCenter
                                implicitWidth: 42
                                implicitHeight: 42
                                radius: 21
                                color: Qt.alpha(line.ui.accent, 0.16)

                                AppIcon {
                                    anchors.centerIn: parent
                                    implicitWidth: 20
                                    implicitHeight: 20
                                    name: "alert-circle"
                                    color: line.ui.accent
                                }
                            }
                            ColumnLayout {
                                Layout.fillWidth: true
                                spacing: 2
                                Label {
                                    Layout.fillWidth: true
                                    text: card.title || qsTr("Pix request")
                                    color: line.ui.foreground
                                    font.pixelSize: 14
                                    font.weight: Font.DemiBold
                                    wrapMode: Text.Wrap
                                }
                                Label {
                                    visible: !!(card.amount && card.amount !== "")
                                    Layout.fillWidth: true
                                    text: card.amount || ""
                                    color: line.ui.accent
                                    font.pixelSize: 15
                                    font.weight: Font.Bold
                                }
                                Label {
                                    visible: !!(card.merchant && card.merchant !== "")
                                    Layout.fillWidth: true
                                    text: card.merchant || ""
                                    color: line.ui.foreground
                                    font.pixelSize: 12
                                    wrapMode: Text.Wrap
                                }
                                Label {
                                    visible: !!(card.note && card.note !== "")
                                    Layout.fillWidth: true
                                    text: card.note || ""
                                    color: line.ui.foreground
                                    font.pixelSize: 13
                                    wrapMode: Text.Wrap
                                }
                                Label {
                                    Layout.fillWidth: true
                                    text: qsTr("Open WhatsApp on your phone to view or pay.")
                                    color: line.ui.muted
                                    font.pixelSize: 12
                                    wrapMode: Text.Wrap
                                }
                            }
                        }

                        Flow {
                            visible: !!(card.key && card.key !== "") || pixCardCol.pixQrPayload !== ""
                            Layout.fillWidth: true
                            spacing: 8

                            Rectangle {
                                id: copyPixBtn
                                visible: !!(card.key && card.key !== "")
                                implicitWidth: copyPixRow.implicitWidth + 20
                                implicitHeight: 30
                                radius: 15
                                readonly property bool lit: line.pointerOver(copyPixBtn)
                                color: pixCardCol.pixCopied
                                       ? Qt.alpha(line.ui.accent, 0.28)
                                       : Qt.alpha(line.ui.accent, lit ? 0.26 : 0.16)
                                border.color: Qt.alpha(line.ui.accent, lit || pixCardCol.pixCopied ? 0.9 : 0.45)
                                border.width: 1
                                RowLayout {
                                    id: copyPixRow
                                    anchors.centerIn: parent
                                    spacing: 5
                                    AppIcon {
                                        implicitWidth: 13
                                        implicitHeight: 13
                                        name: pixCardCol.pixCopied ? "check" : "copy"
                                        color: line.ui.accent
                                    }
                                    Label {
                                        text: pixCardCol.pixCopied ? qsTr("Copied!") : qsTr("Copy Pix key")
                                        color: line.ui.accent
                                        font.pixelSize: 12
                                        font.weight: Font.Medium
                                    }
                                }
                                TapHandler {
                                    onTapped: {
                                        backend.copyText(card.key || "")
                                        pixCardCol.pixCopied = true
                                        pixCopyTimer.restart()
                                    }
                                }
                            }

                            Rectangle {
                                id: viewPixQrBtn
                                visible: pixCardCol.pixQrPayload !== ""
                                implicitWidth: viewPixQrRow.implicitWidth + 20
                                implicitHeight: 30
                                radius: 15
                                readonly property bool lit: line.pointerOver(viewPixQrBtn)
                                color: lit ? line.ui.hover : Qt.alpha(line.ui.background, 0.55)
                                border.color: lit ? line.ui.accent : line.ui.border
                                border.width: 1
                                RowLayout {
                                    id: viewPixQrRow
                                    anchors.centerIn: parent
                                    spacing: 5
                                    AppIcon {
                                        implicitWidth: 13
                                        implicitHeight: 13
                                        name: "qr-code"
                                        color: viewPixQrBtn.lit ? line.ui.accent : line.ui.foreground
                                    }
                                    Label {
                                        text: qsTr("View QR code")
                                        color: viewPixQrBtn.lit ? line.ui.accent : line.ui.foreground
                                        font.pixelSize: 12
                                        font.weight: Font.Medium
                                    }
                                }
                                TapHandler {
                                    onTapped: line.ListView.view.openPixQr({
                                        title: card.title || qsTr("Pix QR Code"),
                                        amount: card.amount || "",
                                        merchant: card.merchant || "",
                                        key: card.key || "",
                                        note: card.note || "",
                                        qr: pixCardCol.pixQrPayload
                                    })
                                }
                            }
                        }
                    }

                    // WhatsApp Event card (calendar date/time, location, join link, RSVP)
                    ColumnLayout {
                        id: eventCardCol
                        visible: cardType === "event"
                        Layout.fillWidth: true
                        spacing: 8
                        readonly property bool evCanceled: !!card.canceled
                        readonly property bool evInvite: !!card.invite
                        readonly property bool evCanRespond: cardType === "event" && !evCanceled && !evInvite && !card.legacy && !!(card.secret && card.creator)
                        readonly property var evStats: {
                            let going = 0, maybe = 0, notGoing = 0
                            let myStatus = ""
                            const own = (backend.jid || "").toLowerCase()
                            const map = card.responses || ({})
                            const keys = Object.keys(map)
                            for (let i = 0; i < keys.length; ++i) {
                                const who = keys[i]
                                const st = map[who]
                                if (st === "going") going += 1
                                else if (st === "maybe") maybe += 1
                                else if (st === "not_going") notGoing += 1
                                if (who.toLowerCase() === own)
                                    myStatus = st
                            }
                            return {going: going, maybe: maybe, notGoing: notGoing, myStatus: myStatus}
                        }
                        function formatEventTime(startSec, endSec) {
                            if (!startSec || startSec <= 0)
                                return ""
                            const s = new Date(startSec * 1000)
                            const now = new Date()
                            const today = new Date(now.getFullYear(), now.getMonth(), now.getDate())
                            const sDay = new Date(s.getFullYear(), s.getMonth(), s.getDate())
                            const diffDays = Math.round((sDay.getTime() - today.getTime()) / 86400000)
                            const dayMonth = Qt.formatDate(s, "d MMM")
                            let dateStr = dayMonth
                            if (diffDays === 0)
                                dateStr = qsTr("Today, %1").arg(dayMonth)
                            else if (diffDays === 1)
                                dateStr = qsTr("Tomorrow, %1").arg(dayMonth)
                            else if (s.getFullYear() !== now.getFullYear())
                                dateStr = s.toLocaleDateString(Qt.locale(), Locale.ShortFormat)
                            const startClock = Qt.formatTime(s, "HH:mm")
                            if (endSec && endSec > startSec) {
                                const e = new Date(endSec * 1000)
                                const endClock = Qt.formatTime(e, "HH:mm")
                                if (s.toDateString() === e.toDateString())
                                    return dateStr + " · " + startClock + " – " + endClock
                                return dateStr + " " + startClock + " – "
                                     + Qt.formatDate(e, "d MMM") + " " + endClock
                            }
                            return dateStr + " · " + startClock
                        }

                        // Optional event cover banner (WhatsApp event_cover_image / EventInviteMessage)
                        Rectangle {
                            id: eventCoverCard
                            visible: line.preview !== "" && eventCoverImg.status === Image.Ready
                            Layout.fillWidth: true
                            Layout.preferredHeight: 156
                            radius: Math.max(4, theme.radius - 2)
                            color: Qt.rgba(0, 0, 0, 0.2)
                            clip: true

                            Image {
                                id: eventCoverImg
                                anchors.fill: parent
                                source: cardType === "event" ? line.preview : ""
                                fillMode: Image.PreserveAspectCrop
                                asynchronous: true
                                smooth: true
                            }
                        }

                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 12

                            Rectangle {
                                Layout.alignment: Qt.AlignTop
                                implicitWidth: 42
                                implicitHeight: 42
                                radius: 21
                                color: Qt.alpha(eventCardCol.evCanceled ? line.ui.muted : line.ui.accent, 0.16)

                                AppIcon {
                                    anchors.centerIn: parent
                                    implicitWidth: 20
                                    implicitHeight: 20
                                    name: "calendar"
                                    color: eventCardCol.evCanceled ? line.ui.muted : line.ui.accent
                                }
                            }

                            ColumnLayout {
                                Layout.fillWidth: true
                                spacing: 3

                                Label {
                                    Layout.fillWidth: true
                                    text: card.name || qsTr("Event")
                                    color: eventCardCol.evCanceled ? line.ui.muted : line.ui.foreground
                                    font.pixelSize: 15
                                    font.weight: Font.DemiBold
                                    font.strikeout: eventCardCol.evCanceled
                                    wrapMode: Text.Wrap
                                }

                                Label {
                                    visible: eventCardCol.evCanceled
                                    text: qsTr("Event canceled")
                                    color: line.ui.error
                                    font.pixelSize: 12
                                    font.weight: Font.Medium
                                }

                                Label {
                                    visible: text !== ""
                                    Layout.fillWidth: true
                                    text: eventCardCol.formatEventTime(Number(card.start || 0), Number(card.end || 0))
                                    color: line.ui.muted
                                    font.pixelSize: 12
                                    wrapMode: Text.Wrap
                                }

                                Label {
                                    visible: !!(card.description && card.description !== "")
                                    Layout.fillWidth: true
                                    text: card.description || ""
                                    color: line.ui.foreground
                                    font.pixelSize: 13
                                    wrapMode: Text.Wrap
                                }

                                RowLayout {
                                    visible: !!(card.location_name || card.location_address)
                                    Layout.fillWidth: true
                                    spacing: 5
                                    AppIcon {
                                        implicitWidth: 13
                                        implicitHeight: 13
                                        name: "pin"
                                        color: line.ui.muted
                                    }
                                    Label {
                                        Layout.fillWidth: true
                                        text: [card.location_name || "", card.location_address || ""]
                                              .filter(p => p !== "").join(" — ")
                                        color: line.ui.muted
                                        font.pixelSize: 12
                                        wrapMode: Text.Wrap
                                    }
                                }
                            }
                        }

                        // Action links (join call / open location in map)
                        Flow {
                            visible: !!(card.join_link && card.join_link !== "")
                                     || (card.lat !== undefined && card.lon !== undefined)
                            Layout.fillWidth: true
                            spacing: 8

                            Rectangle {
                                id: eventJoinBtn
                                visible: !!(card.join_link && card.join_link !== "")
                                implicitWidth: eventJoinRow.implicitWidth + 20
                                implicitHeight: 28
                                radius: 14
                                readonly property bool lit: line.pointerOver(eventJoinBtn)
                                color: Qt.alpha(line.ui.accent, lit ? 0.28 : 0.16)
                                border.color: Qt.alpha(line.ui.accent, lit ? 0.85 : 0.45)
                                border.width: 1
                                RowLayout {
                                    id: eventJoinRow
                                    anchors.centerIn: parent
                                    spacing: 5
                                    AppIcon {
                                        implicitWidth: 12
                                        implicitHeight: 12
                                        name: "external-link"
                                        color: line.ui.accent
                                    }
                                    Label {
                                        text: card.is_call ? qsTr("Join call") : qsTr("Open link")
                                        color: line.ui.accent
                                        font.pixelSize: 12
                                        font.weight: Font.Medium
                                    }
                                }
                                TapHandler { onTapped: backend.openLink(card.join_link) }
                            }

                            Rectangle {
                                id: eventMapBtn
                                visible: card.lat !== undefined && card.lon !== undefined
                                implicitWidth: eventMapRow.implicitWidth + 20
                                implicitHeight: 28
                                radius: 14
                                readonly property bool lit: line.pointerOver(eventMapBtn)
                                color: lit ? line.ui.hover : Qt.alpha(line.ui.background, 0.55)
                                border.color: line.ui.border
                                border.width: 1
                                RowLayout {
                                    id: eventMapRow
                                    anchors.centerIn: parent
                                    spacing: 5
                                    AppIcon {
                                        implicitWidth: 12
                                        implicitHeight: 12
                                        name: "pin"
                                        color: line.ui.foreground
                                    }
                                    Label {
                                        text: qsTr("Open in a map")
                                        color: line.ui.foreground
                                        font.pixelSize: 12
                                    }
                                }
                                TapHandler {
                                    onTapped: backend.openLink("https://maps.google.com/?q=" + card.lat + "," + card.lon)
                                }
                            }
                        }

                        // RSVP summary + interactive buttons
                        Label {
                            visible: eventCardCol.evStats.going > 0 || eventCardCol.evStats.maybe > 0 || eventCardCol.evStats.notGoing > 0
                            Layout.fillWidth: true
                            text: {
                                const parts = []
                                if (eventCardCol.evStats.going > 0)
                                    parts.push(qsTr("%1 going").arg(eventCardCol.evStats.going))
                                if (eventCardCol.evStats.maybe > 0)
                                    parts.push(qsTr("%1 maybe").arg(eventCardCol.evStats.maybe))
                                if (eventCardCol.evStats.notGoing > 0)
                                    parts.push(qsTr("%1 not going").arg(eventCardCol.evStats.notGoing))
                                return parts.join(" · ")
                            }
                            color: line.ui.muted
                            font.pixelSize: 12
                        }

                        RowLayout {
                            visible: eventCardCol.evCanRespond
                            Layout.fillWidth: true
                            spacing: 6

                            Repeater {
                                model: [
                                    {status: "going", label: qsTr("Going")},
                                    {status: "maybe", label: qsTr("Maybe")},
                                    {status: "not_going", label: qsTr("Not going")}
                                ]
                                delegate: Rectangle {
                                    id: rsvpBtn
                                    required property var modelData
                                    readonly property bool active: eventCardCol.evStats.myStatus === modelData.status
                                    readonly property bool lit: line.pointerOver(rsvpBtn)
                                    Layout.fillWidth: true
                                    implicitHeight: 30
                                    radius: 15
                                    color: active
                                           ? Qt.alpha(line.ui.accent, 0.28)
                                           : (lit ? line.ui.hover : Qt.alpha(line.ui.background, 0.55))
                                    border.color: active ? line.ui.accent : line.ui.border
                                    border.width: 1
                                    Label {
                                        anchors.centerIn: parent
                                        text: rsvpBtn.modelData.label
                                        color: rsvpBtn.active ? line.ui.accent : line.ui.foreground
                                        font.pixelSize: 12
                                        font.weight: rsvpBtn.active ? Font.DemiBold : Font.Normal
                                    }
                                    TapHandler {
                                        onTapped: backend.respondWhatsAppEvent(line.messageId, rsvpBtn.modelData.status)
                                    }
                                }
                            }
                        }

                        // WhatsApp-style bottom actions: Show event + Add to calendar
                        Rectangle {
                            Layout.fillWidth: true
                            Layout.topMargin: 2
                            implicitHeight: 1
                            color: Qt.alpha(line.ui.border, 0.7)
                        }

                        Rectangle {
                            id: showEventBtn
                            Layout.fillWidth: true
                            implicitHeight: 34
                            radius: Math.min(6, theme.radius)
                            readonly property bool lit: line.pointerOver(showEventBtn)
                            color: lit ? Qt.alpha(line.ui.foreground, 0.08) : "transparent"

                            Label {
                                anchors.centerIn: parent
                                text: qsTr("Show event")
                                color: line.ui.accent
                                font.pixelSize: 13
                                font.weight: Font.Medium
                            }

                            TapHandler {
                                onTapped: line.ListView.view.openEventDetails(line.messageId, line.preview)
                            }
                        }

                        Rectangle {
                            visible: !eventCardCol.evCanceled && Number(card.start || 0) > 0
                            Layout.fillWidth: true
                            implicitHeight: 1
                            color: Qt.alpha(line.ui.border, 0.7)
                        }

                        Rectangle {
                            id: addCalendarBtn
                            visible: !eventCardCol.evCanceled && Number(card.start || 0) > 0
                            Layout.fillWidth: true
                            implicitHeight: 34
                            radius: Math.min(6, theme.radius)
                            readonly property bool lit: line.pointerOver(addCalendarBtn)
                            color: lit ? Qt.alpha(line.ui.foreground, 0.08) : "transparent"

                            Label {
                                anchors.centerIn: parent
                                text: qsTr("Add to calendar")
                                color: line.ui.accent
                                font.pixelSize: 13
                                font.weight: Font.Medium
                            }

                            TapHandler {
                                onTapped: backend.addWhatsAppEventToCalendar(line.messageId)
                            }
                        }
                    }

                    // Interactive Poll Card (modeled after ZapFast)
                    ColumnLayout {
                        visible: cardType === "poll"
                        Layout.fillWidth: true
                        spacing: 8

                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 2
                            Label {
                                Layout.fillWidth: true
                                text: card.question || qsTr("Poll")
                                color: line.ui.foreground
                                font.pixelSize: 15
                                font.weight: Font.DemiBold
                                wrapMode: Text.Wrap
                            }
                            Label {
                                Layout.fillWidth: true
                                text: pollSelectable === 1 ? qsTr("Select one answer") : qsTr("Select answers")
                                color: line.ui.muted
                                font.pixelSize: 12
                            }
                        }

                        Repeater {
                            model: pollOptions
                            delegate: Item {
                                id: pollOptRow
                                required property string modelData
                                required property int index
                                readonly property int count: pollStats.counts[index] || 0
                                readonly property bool chosen: pollStats.myVotes.indexOf(index) >= 0
                                readonly property real ratio: pollStats.maxCount > 0 ? count / pollStats.maxCount : 0
                                readonly property bool lit: pollCanVote && line.pointerOver(pollOptRow)
                                Layout.fillWidth: true
                                implicitHeight: optCol.implicitHeight + 8

                                Rectangle {
                                    anchors.fill: parent
                                    anchors.leftMargin: -6
                                    anchors.rightMargin: -6
                                    radius: Math.min(6, theme.radius)
                                    color: pollOptRow.lit ? Qt.alpha(line.ui.foreground, 0.06) : "transparent"
                                }

                                ColumnLayout {
                                    id: optCol
                                    anchors.left: parent.left
                                    anchors.right: parent.right
                                    anchors.verticalCenter: parent.verticalCenter
                                    spacing: 6

                                    RowLayout {
                                        Layout.fillWidth: true
                                        spacing: 10

                                        Rectangle {
                                            Layout.alignment: Qt.AlignVCenter
                                            implicitWidth: 20
                                            implicitHeight: 20
                                            radius: 10
                                            color: pollOptRow.chosen ? line.ui.accent : "transparent"
                                            border.width: pollOptRow.chosen ? 0 : 2
                                            border.color: pollOptRow.lit ? line.ui.accent : line.ui.muted
                                            opacity: pollCanVote ? 1.0 : 0.55

                                            AppIcon {
                                                visible: pollOptRow.chosen
                                                anchors.centerIn: parent
                                                implicitWidth: 13
                                                implicitHeight: 13
                                                name: "check"
                                                color: line.ui.accentText
                                            }
                                        }

                                        Label {
                                            Layout.fillWidth: true
                                            text: pollOptRow.modelData
                                            color: line.ui.foreground
                                            font.pixelSize: 14
                                            wrapMode: Text.Wrap
                                        }

                                        Label {
                                            Layout.alignment: Qt.AlignVCenter
                                            text: String(pollOptRow.count)
                                            color: pollOptRow.chosen ? line.ui.accent : line.ui.muted
                                            font.pixelSize: 13
                                            font.weight: pollOptRow.chosen ? Font.DemiBold : Font.Normal
                                        }
                                    }

                                    // Progress bar aligned with option text (indented past the circle)
                                    Rectangle {
                                        Layout.fillWidth: true
                                        Layout.leftMargin: 30
                                        implicitHeight: 6
                                        radius: 3
                                        color: Qt.alpha(line.ui.muted, 0.25)

                                        Rectangle {
                                            width: parent.width * pollOptRow.ratio
                                            height: parent.height
                                            radius: parent.radius
                                            color: pollOptRow.chosen ? line.ui.accent : Qt.alpha(line.ui.accent, 0.65)
                                            Behavior on width { NumberAnimation { duration: 180; easing.type: Easing.OutCubic } }
                                        }
                                    }
                                }

                                TapHandler {
                                    onTapped: {
                                        if (pollCanVote)
                                            backend.voteWhatsAppPoll(line.messageId, pollOptRow.index)
                                        else
                                            backend.refreshWhatsAppPoll(line.messageId)
                                    }
                                }
                            }
                        }

                        Label {
                            Layout.fillWidth: true
                            Layout.topMargin: 2
                            text: qsTr("%n voter(s)", "", pollStats.totalVoters)
                            color: line.ui.muted
                            font.pixelSize: 12
                        }

                        Rectangle {
                            Layout.fillWidth: true
                            Layout.topMargin: 2
                            implicitHeight: 1
                            color: Qt.alpha(line.ui.border, 0.7)
                        }

                        Rectangle {
                            id: showVotesBtn
                            Layout.fillWidth: true
                            implicitHeight: 34
                            radius: Math.min(6, theme.radius)
                            readonly property bool lit: line.pointerOver(showVotesBtn)
                            color: lit ? Qt.alpha(line.ui.foreground, 0.08) : "transparent"

                            Label {
                                anchors.centerIn: parent
                                text: pollCanVote ? qsTr("Show votes") : qsTr("Sync poll")
                                color: showVotesBtn.lit ? line.ui.accent : line.ui.muted
                                font.pixelSize: 13
                                font.weight: Font.Medium
                            }

                            TapHandler {
                                onTapped: {
                                    if (pollCanVote)
                                        line.ListView.view.openPollVotes(line.messageId)
                                    else
                                        backend.refreshWhatsAppPoll(line.messageId)
                                }
                            }
                        }
                    }

                    // Location & Live Location Card
                    ColumnLayout {
                        visible: cardType === "location" || cardType === "live_location"
                        Layout.fillWidth: true
                        spacing: 6

                        Rectangle {
                            id: mapThumbCard
                            visible: line.preview !== "" && mapThumbImg.status === Image.Ready
                            Layout.fillWidth: true
                            Layout.preferredHeight: 162
                            radius: Math.max(2, theme.radius - 2)
                            color: Qt.rgba(0, 0, 0, 0.2)
                            clip: true

                            Image {
                                id: mapThumbImg
                                anchors.fill: parent
                                source: (cardType === "location" || cardType === "live_location") ? line.preview : ""
                                fillMode: Image.PreserveAspectCrop
                                asynchronous: true
                                smooth: true
                            }

                            // "Live" pill badge over active live-location thumbnails
                            Rectangle {
                                visible: cardType === "live_location" && !liveEnded
                                anchors.left: parent.left
                                anchors.top: parent.top
                                anchors.margins: 8
                                implicitWidth: liveBadgeRow.implicitWidth + 14
                                implicitHeight: 22
                                radius: 11
                                color: Qt.rgba(0, 0, 0, 0.65)
                                RowLayout {
                                    id: liveBadgeRow
                                    anchors.centerIn: parent
                                    spacing: 5
                                    Rectangle {
                                        implicitWidth: 7
                                        implicitHeight: 7
                                        radius: 3.5
                                        color: "#38d39f"
                                    }
                                    Label {
                                        text: qsTr("Live")
                                        color: "white"
                                        font.pixelSize: 11
                                        font.weight: Font.DemiBold
                                    }
                                }
                            }

                            TapHandler {
                                onTapped: {
                                    if (card.lat !== undefined && card.lon !== undefined)
                                        backend.openLink("https://maps.google.com/?q=" + card.lat + "," + card.lon)
                                }
                            }
                        }

                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 6

                            AppIcon {
                                Layout.alignment: Qt.AlignTop
                                Layout.topMargin: 2
                                implicitWidth: 16
                                implicitHeight: 16
                                name: "pin"
                                color: cardType === "live_location" && !liveEnded ? "#38d39f" : line.ui.accent
                            }

                            ColumnLayout {
                                Layout.fillWidth: true
                                spacing: 2

                                Label {
                                    Layout.fillWidth: true
                                    text: cardType === "live_location"
                                          ? (liveEnded ? qsTr("Live location ended") : qsTr("Live location"))
                                          : (card.name && card.name !== "" ? card.name : qsTr("Location"))
                                    color: line.ui.foreground
                                    font.pixelSize: 14
                                    font.weight: Font.DemiBold
                                    wrapMode: Text.Wrap
                                }

                                Label {
                                    Layout.fillWidth: true
                                    visible: text !== ""
                                    text: {
                                        if (cardType === "live_location") {
                                            const parts = []
                                            if (!liveEnded) {
                                                const at = card.updated ? formatClock(Number(card.updated)) : ""
                                                if (at !== "")
                                                    parts.push(qsTr("Updated %1").arg(at))
                                                if (card.speed !== undefined && Number(card.speed) >= 0.5)
                                                    parts.push(Math.round(Number(card.speed) * 3.6) + " km/h")
                                                if (card.accuracy !== undefined && Number(card.accuracy) > 0)
                                                    parts.push("±" + Math.round(Number(card.accuracy)) + " m")
                                            }
                                            return parts.join(" · ")
                                        }
                                        if (card.address && card.address !== "")
                                            return card.address
                                        if (card.lat !== undefined && card.lon !== undefined)
                                            return Number(card.lat).toFixed(5) + ", " + Number(card.lon).toFixed(5)
                                        return ""
                                    }
                                    color: line.ui.muted
                                    font.pixelSize: 12
                                    wrapMode: Text.Wrap
                                }

                                Label {
                                    Layout.fillWidth: true
                                    visible: cardType === "live_location" && !!(card.caption && card.caption !== "")
                                    text: card.caption || ""
                                    color: line.ui.foreground
                                    font.pixelSize: 13
                                    wrapMode: Text.Wrap
                                }

                                Label {
                                    Layout.fillWidth: true
                                    visible: cardType === "live_location" && !liveEnded
                                    text: qsTr("Open WhatsApp on your phone to follow it.")
                                    color: line.ui.muted
                                    font.pixelSize: 12
                                    font.italic: true
                                    wrapMode: Text.Wrap
                                }
                            }
                        }

                        Rectangle {
                            id: openMapBtn
                            visible: card.lat !== undefined && card.lon !== undefined && (Number(card.lat) !== 0 || Number(card.lon) !== 0)
                            Layout.topMargin: 2
                            implicitWidth: openMapRow.implicitWidth + 22
                            implicitHeight: 30
                            radius: 15
                            readonly property bool lit: line.pointerOver(openMapBtn)
                            color: Qt.alpha(line.ui.accent, lit ? 0.28 : 0.16)
                            border.color: Qt.alpha(line.ui.accent, lit ? 0.85 : 0.45)
                            border.width: 1

                            RowLayout {
                                id: openMapRow
                                anchors.centerIn: parent
                                spacing: 6
                                AppIcon {
                                    implicitWidth: 13
                                    implicitHeight: 13
                                    name: "external-link"
                                    color: line.ui.accent
                                }
                                Label {
                                    text: qsTr("Open in a map")
                                    color: line.ui.accent
                                    font.pixelSize: 12
                                    font.weight: Font.Medium
                                }
                            }

                            TapHandler {
                                onTapped: backend.openLink("https://maps.google.com/?q=" + card.lat + "," + card.lon)
                            }
                        }
                    }

                    // Contact / ContactsArray Card
                    ColumnLayout {
                        visible: cardType === "contact"
                        Layout.fillWidth: true
                        spacing: 10

                        Repeater {
                            model: cardType === "contact" && card.contacts ? card.contacts : []
                            delegate: ColumnLayout {
                                id: contactEntry
                                required property var modelData
                                required property int index
                                readonly property string cName: modelData.name || qsTr("Contact")
                                readonly property var cPhones: modelData.phones || []
                                readonly property string primaryPhone: cPhones.length > 0 ? String(cPhones[0]) : (modelData.waid ? "+" + modelData.waid : "")
                                readonly property string chatTarget: modelData.waid ? String(modelData.waid) : primaryPhone
                                property bool copied: false
                                Layout.fillWidth: true
                                spacing: 8

                                Timer {
                                    id: copyResetTimer
                                    interval: 1800
                                    onTriggered: contactEntry.copied = false
                                }

                                Rectangle {
                                    visible: contactEntry.index > 0
                                    Layout.fillWidth: true
                                    implicitHeight: 1
                                    color: Qt.alpha(line.ui.border, 0.7)
                                }

                                RowLayout {
                                    Layout.fillWidth: true
                                    spacing: 10

                                    ContactAvatar {
                                        implicitWidth: 38
                                        implicitHeight: 38
                                        name: contactEntry.cName
                                        jid: contactEntry.chatTarget || contactEntry.cName
                                        presence: ""
                                    }

                                    ColumnLayout {
                                        Layout.fillWidth: true
                                        spacing: 2
                                        Label {
                                            Layout.fillWidth: true
                                            text: contactEntry.cName
                                            color: line.ui.foreground
                                            font.pixelSize: 14
                                            font.weight: Font.DemiBold
                                            elide: Text.ElideRight
                                        }
                                        Label {
                                            Layout.fillWidth: true
                                            visible: text !== ""
                                            text: contactEntry.cPhones.length > 0
                                                  ? contactEntry.cPhones.join(" · ")
                                                  : contactEntry.primaryPhone
                                            color: line.ui.muted
                                            font.pixelSize: 12
                                            wrapMode: Text.Wrap
                                        }
                                    }
                                }

                                Flow {
                                    visible: contactEntry.chatTarget !== ""
                                    Layout.fillWidth: true
                                    spacing: 8

                                    Rectangle {
                                        id: chatContactBtn
                                        visible: backend.protocol === "whatsapp"
                                        implicitWidth: chatBtnRow.implicitWidth + 20
                                        implicitHeight: 30
                                        radius: 15
                                        readonly property bool lit: line.pointerOver(chatContactBtn)
                                        color: Qt.alpha(line.ui.accent, lit ? 0.30 : 0.18)
                                        border.color: Qt.alpha(line.ui.accent, lit ? 0.9 : 0.5)
                                        border.width: 1
                                        RowLayout {
                                            id: chatBtnRow
                                            anchors.centerIn: parent
                                            spacing: 5
                                            AppIcon {
                                                implicitWidth: 13
                                                implicitHeight: 13
                                                name: "message"
                                                color: line.ui.accent
                                            }
                                            Label {
                                                text: qsTr("Chat")
                                                color: line.ui.accent
                                                font.pixelSize: 12
                                                font.weight: Font.Medium
                                            }
                                        }
                                        TapHandler {
                                            onTapped: backend.openWhatsAppPhone(contactEntry.chatTarget)
                                        }
                                    }

                                    Rectangle {
                                        id: copyContactBtn
                                        implicitWidth: copyBtnRow.implicitWidth + 20
                                        implicitHeight: 30
                                        radius: 15
                                        readonly property bool lit: line.pointerOver(copyContactBtn)
                                        color: contactEntry.copied
                                               ? Qt.alpha(line.ui.accent, 0.22)
                                               : (lit ? line.ui.hover : Qt.alpha(line.ui.background, 0.55))
                                        border.color: contactEntry.copied ? line.ui.accent : line.ui.border
                                        border.width: 1
                                        RowLayout {
                                            id: copyBtnRow
                                            anchors.centerIn: parent
                                            spacing: 5
                                            AppIcon {
                                                implicitWidth: 13
                                                implicitHeight: 13
                                                name: contactEntry.copied ? "check" : "copy"
                                                color: contactEntry.copied ? line.ui.accent : line.ui.foreground
                                            }
                                            Label {
                                                text: contactEntry.copied ? qsTr("Copied!") : qsTr("Copy number")
                                                color: contactEntry.copied ? line.ui.accent : line.ui.foreground
                                                font.pixelSize: 12
                                            }
                                        }
                                        TapHandler {
                                            onTapped: {
                                                backend.copyText(contactEntry.primaryPhone || contactEntry.chatTarget)
                                                contactEntry.copied = true
                                                copyResetTimer.restart()
                                            }
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }

            // File attachment UI (picture card or generic file row), loaded
            // lazily only for file messages to keep text bubbles lightweight.
            Loader {
                id: fileLoader
                Layout.fillWidth: true
                active: line.kind === "file"
                visible: active
                sourceComponent: ColumnLayout {
                    spacing: 0
                    readonly property alias pictureCard: pictureCard
                    readonly property alias fileBadge: fileBadge
                    readonly property alias fileName: fileName
                    readonly property alias voicePlayBtn: voicePlayBtn
                    readonly property alias waveArea: waveArea
                    readonly property alias voiceSpeedBtn: voiceSpeedBtn
                    readonly property alias waStickerCard: waStickerCard
                    readonly property alias stickerAudioBtn: stickerAudioBtn
                    readonly property bool hasCaption: line.body.indexOf("\n") >= 0
                        || (line.body.indexOf(" ") >= 0 && !/\.[a-zA-Z0-9]{1,5}$/.test(line.body))
                        || backend.emojiOnlyCount(line.body) > 0
                    readonly property var waMediaObj: {
                        if (line.url.indexOf("wa-media:") !== 0)
                            return null
                        try {
                            return JSON.parse(line.url.slice(9))
                        } catch (e) {}
                        return null
                    }
                    readonly property bool isVideoMedia: (waMediaObj && waMediaObj.kind === "video")
                        || /\.(mp4|mkv|webm|mov|avi)$/i.test(line.filePath !== "" ? line.filePath : line.body)
                    readonly property int videoSeconds: (waMediaObj && waMediaObj.seconds) ? Number(waMediaObj.seconds) : 0
                    readonly property var waStickerMeta: {
                        if (!line.isWaSticker)
                            return null
                        return (waMediaObj && waMediaObj.kind === "sticker") ? waMediaObj : null
                    }
                    readonly property bool hasStickerAudio: waStickerMeta !== null && !!waStickerMeta.audio
                    readonly property var waAudioMeta: {
                        backend.voiceRevision
                        if (line.url.indexOf("wa-media:") !== 0)
                            return null
                        try {
                            const obj = JSON.parse(line.url.slice(9))
                            if (obj && obj.kind === "audio")
                                return obj
                        } catch (e) {}
                        return null
                    }
                    readonly property bool isVoiceCard: waAudioMeta !== null
                    readonly property string voiceKey: String(line.messageId)
                    readonly property bool isActiveVoice: (isVoiceCard || hasStickerAudio) && backend.playingVoiceId === voiceKey
                    readonly property string activeVoiceState: isActiveVoice ? backend.playingVoiceState : "idle"
                    onActiveVoiceStateChanged: {
                        if (hasStickerAudio && activeVoiceState === "playing")
                            waStickerImage.restart()
                    }
                    readonly property real voiceProgress: {
                        if (!isActiveVoice || backend.playingVoiceDuration <= 0)
                            return 0
                        return Math.max(0, Math.min(1, backend.playingVoicePosition / backend.playingVoiceDuration))
                    }
                    readonly property bool voicePlayed: {
                        backend.voiceRevision
                        if (!isVoiceCard)
                            return true
                        if (waAudioMeta && waAudioMeta.played)
                            return true
                        return backend.isVoicePlayed(line.messageId)
                    }
                    function formatDuration(totalSeconds) {
                        const s = Math.max(0, Math.floor(totalSeconds))
                        const m = Math.floor(s / 60)
                        const r = s % 60
                        return m + ":" + (r < 10 ? "0" + r : r)
                    }
                    function speedLabel(sp) {
                        if (sp >= 1.75) return "2x"
                        if (sp >= 1.25) return "1.5x"
                        return "1x"
                    }

                    // WhatsApp sticker (static WebP, animated WebP, or audio sticker):
                    // auto-downloaded as crisp WebP and played via AnimatedImage.
                    Item {
                        id: waStickerCard
                        visible: line.isWaSticker
                        Layout.alignment: Qt.AlignHCenter
                        Layout.preferredWidth: waStickerImage.status === Image.Ready && waStickerImage.fitWidth > 0
                                               ? waStickerImage.fitWidth : 156
                        Layout.preferredHeight: waStickerImage.status === Image.Ready && waStickerImage.fitHeight > 0
                                                ? waStickerImage.fitHeight : 156

                        AnimatedImage {
                            id: waStickerImage
                            property bool restarting: false
                            function restart() {
                                restarting = true
                                currentFrame = 0
                                Qt.callLater(() => { waStickerImage.restarting = false })
                            }
                            anchors.centerIn: parent
                            source: line.isWaSticker ? line.preview : ""
                            readonly property real fit: sourceSize.width > 0
                                ? Math.min(160 / sourceSize.width, 160 / sourceSize.height) : 0
                            readonly property int fitWidth: Math.round(sourceSize.width * fit)
                            readonly property int fitHeight: Math.round(sourceSize.height * fit)
                            width: fitWidth > 0 ? fitWidth : 156
                            height: fitHeight > 0 ? fitHeight : 156
                            fillMode: Image.PreserveAspectFit
                            playing: visible && status === Image.Ready && !restarting
                            asynchronous: true
                            smooth: true
                            TapHandler {
                                onTapped: {
                                    if (line.preview !== "") {
                                        line.ListView.view.openStickerViewer({
                                            messageId: line.messageId,
                                            preview: line.preview,
                                            localPath: line.localPath,
                                            hasAudio: hasStickerAudio
                                        })
                                    } else if (line.transferState === "failed" || line.transferState === "remote") {
                                        backend.downloadFile(line.messageId)
                                    }
                                }
                            }
                        }

                        BusyIndicator {
                            anchors.centerIn: parent
                            width: 28
                            height: 28
                            running: line.isWaSticker && waStickerImage.status !== Image.Ready
                                     && line.transferState !== "failed"
                            visible: running
                        }

                        Rectangle {
                            visible: line.isWaSticker && waStickerImage.status !== Image.Ready
                                     && line.transferState === "failed"
                            anchors.centerIn: parent
                            width: 44
                            height: 44
                            radius: 22
                            color: Qt.alpha(line.ui.background, 0.8)
                            border.color: line.ui.border
                            AppIcon {
                                anchors.centerIn: parent
                                implicitWidth: 20
                                implicitHeight: 20
                                name: "download"
                                color: line.ui.foreground
                            }
                            TapHandler { onTapped: backend.downloadFile(line.messageId) }
                        }

                        // Sound button for animated stickers with audio.
                        Rectangle {
                            id: stickerAudioBtn
                            visible: hasStickerAudio
                            anchors.right: parent.right
                            anchors.bottom: parent.bottom
                            anchors.margins: 4
                            width: 30
                            height: 30
                            radius: 15
                            readonly property bool lit: line.pointerOver(stickerAudioBtn)
                            readonly property bool playingNow: activeVoiceState === "playing"
                            color: playingNow
                                   ? line.ui.accent
                                   : Qt.rgba(0, 0, 0, lit ? 0.78 : 0.62)
                            border.color: playingNow ? line.ui.accent : Qt.rgba(1, 1, 1, lit ? 0.55 : 0.25)
                            border.width: 1
                            AppIcon {
                                anchors.centerIn: parent
                                implicitWidth: 16
                                implicitHeight: 16
                                name: "volume"
                                color: stickerAudioBtn.playingNow ? line.ui.accentText : "white"
                            }
                            TapHandler { onTapped: backend.toggleVoice(line.messageId) }
                        }
                    }

                    // ZapFast-style image & video card: clean rounded media with no
                    // filename bar; blurred preview + download button before download,
                    // crisp full image or video thumbnail + play button once downloaded,
                    // and compact translucent timestamp pill in the bottom-right corner.
                    Rectangle {
                        id: pictureCard
                        visible: !line.isWaSticker && line.preview !== "" && picture.status === Image.Ready
                        Layout.fillWidth: true
                        Layout.preferredHeight: Math.min(360, Math.max(120, picture.implicitWidth > 0
                                                ? width * picture.implicitHeight / picture.implicitWidth : 180))
                        radius: Math.max(2, theme.radius - 2)
                        color: Qt.rgba(0, 0, 0, 0.2)
                        clip: true

                        Image {
                            id: picture
                            anchors.fill: parent
                            source: line.preview
                            sourceSize.width: 720
                            fillMode: Image.PreserveAspectCrop
                            asynchronous: true
                            smooth: true
                            mipmap: Qt.platform.os !== "android"
                            TapHandler {
                                onTapped: {
                                    if (line.transferState === "done")
                                        line.ListView.view.openMediaViewer(line.messageId)
                                    else if (line.transferState === "remote" || line.transferState === "failed")
                                        backend.downloadFile(line.messageId)
                                }
                            }
                        }

                        // Centered download button over blurred previews before download.
                        Rectangle {
                            visible: line.transferState === "remote" || line.transferState === "failed"
                            anchors.centerIn: parent
                            width: 50
                            height: 50
                            radius: 25
                            color: Qt.rgba(0, 0, 0, 0.62)
                            border.color: Qt.rgba(1, 1, 1, 0.28)
                            border.width: 1
                            AppIcon {
                                anchors.centerIn: parent
                                implicitWidth: 22
                                implicitHeight: 22
                                name: "download"
                                color: "white"
                            }
                        }

                        // Centered play button over downloaded videos.
                        Rectangle {
                            visible: isVideoMedia && line.transferState === "done"
                            anchors.centerIn: parent
                            width: 52
                            height: 52
                            radius: 26
                            color: Qt.rgba(0, 0, 0, 0.62)
                            border.color: Qt.rgba(1, 1, 1, 0.32)
                            border.width: 1
                            AppIcon {
                                anchors.centerIn: parent
                                anchors.horizontalCenterOffset: 2
                                implicitWidth: 22
                                implicitHeight: 22
                                name: "play"
                                color: "white"
                            }
                        }

                        // Centered spinner while downloading or uploading.
                        Rectangle {
                            visible: line.busy
                            anchors.centerIn: parent
                            width: 48
                            height: 48
                            radius: 24
                            color: Qt.rgba(0, 0, 0, 0.62)
                            BusyIndicator {
                                anchors.centerIn: parent
                                width: 26
                                height: 26
                                running: line.busy
                            }
                        }

                        // Bottom-left info pill (file size before download, or video duration).
                        Rectangle {
                            readonly property string infoText: {
                                const parts = []
                                if (isVideoMedia && videoSeconds > 0)
                                    parts.push(formatDuration(videoSeconds))
                                if ((line.transferState === "remote" || line.transferState === "failed") && line.fileSize !== "")
                                    parts.push(line.fileSize)
                                return parts.join(" · ")
                            }
                            visible: infoText !== ""
                            anchors.left: parent.left
                            anchors.bottom: parent.bottom
                            anchors.margins: 6
                            implicitWidth: mediaInfoLabel.implicitWidth + 14
                            implicitHeight: 20
                            radius: 10
                            color: Qt.rgba(0, 0, 0, 0.60)
                            Label {
                                id: mediaInfoLabel
                                anchors.centerIn: parent
                                text: parent.infoText
                                color: "white"
                                font.pixelSize: 11
                            }
                        }

                        // Bottom-right translucent timestamp pill (ZapFast style) when
                        // there is no caption or reaction row below the media.
                        Rectangle {
                            visible: bubble.overlayStamp
                            anchors.right: parent.right
                            anchors.bottom: parent.bottom
                            anchors.margins: 6
                            implicitWidth: mediaStampRow.implicitWidth + 12
                            implicitHeight: 20
                            radius: 10
                            color: Qt.rgba(0, 0, 0, 0.60)
                            RowLayout {
                                id: mediaStampRow
                                anchors.centerIn: parent
                                spacing: 3
                                Label {
                                    text: translator.language, line.stamp.toLocaleTimeString(Qt.locale(), Locale.ShortFormat)
                                    color: "white"
                                    font.pixelSize: 11
                                }
                                AppIcon {
                                    visible: line.outgoing
                                    implicitWidth: 14
                                    implicitHeight: 14
                                    name: line.sendState === 0 ? "delivery-pending" : line.sendState === 1 ? "delivery-tick" : "delivery-ticks"
                                    color: line.sendState === 3 ? "#62b5ff" : Qt.rgba(1, 1, 1, 0.9)
                                }
                            }
                        }

                        // Thin progress bar along the bottom edge while transferring.
                        Rectangle {
                            anchors.left: parent.left
                            anchors.bottom: parent.bottom
                            visible: line.busy
                            width: parent.width * line.progress
                            height: 3
                            color: line.ui.accent
                        }
                    }

                    // Multi-line or sentence caption sits neatly below the picture,
                    // wrapped inside the bubble instead of overflowing the overlay bar.
                    Label {
                        visible: pictureCard.visible && hasCaption
                        Layout.fillWidth: true
                        Layout.topMargin: 6
                        text: backend.formatMessage(line.body, line.ui.accent, line.ui.muted)
                        textFormat: Text.RichText
                        color: line.ui.foreground
                        font.pixelSize: {
                            const c = backend.emojiOnlyCount(line.body)
                            return (c >= 1 && c <= 3) ? 35 : 14
                        }
                        wrapMode: Text.Wrap
                        onLinkActivated: link => backend.openLink(link)
                    }

                    // WhatsApp voice / audio message player (ZapFast-style): play/pause
                    // button, scrubbable waveform bars, duration + unplayed dot, and speed chip.
                    RowLayout {
                        id: voiceCard
                        visible: isVoiceCard
                        Layout.fillWidth: true
                        spacing: 10

                        Rectangle {
                            id: voicePlayBtn
                            Layout.alignment: Qt.AlignVCenter
                            implicitWidth: 38
                            implicitHeight: 38
                            radius: 19
                            readonly property bool lit: line.pointerOver(voicePlayBtn)
                            color: Qt.alpha(line.ui.accent, lit ? 0.38 : 0.22)
                            border.color: lit ? Qt.alpha(line.ui.accent, 0.75) : "transparent"
                            border.width: 1
                            TapHandler {
                                onTapped: backend.toggleVoice(line.messageId)
                            }

                            BusyIndicator {
                                anchors.centerIn: parent
                                width: 22
                                height: 22
                                running: line.transferState === "downloading" || activeVoiceState === "loading"
                                visible: running
                            }

                            // Pause bars
                            Row {
                                anchors.centerIn: parent
                                spacing: 4
                                visible: activeVoiceState === "playing" && line.transferState !== "downloading"
                                Rectangle { width: 3.5; height: 14; radius: 1.5; color: line.ui.accent }
                                Rectangle { width: 3.5; height: 14; radius: 1.5; color: line.ui.accent }
                            }

                            // Play triangle (drawn crisp on Canvas)
                            Canvas {
                                id: playIconCanvas
                                anchors.centerIn: parent
                                anchors.horizontalCenterOffset: 1
                                width: 16
                                height: 16
                                visible: activeVoiceState !== "playing" && activeVoiceState !== "loading"
                                         && line.transferState !== "downloading"
                                property color strokeColor: line.ui.accent
                                onStrokeColorChanged: requestPaint()
                                onVisibleChanged: if (visible) requestPaint()
                                onPaint: {
                                    const ctx = getContext("2d")
                                    ctx.clearRect(0, 0, width, height)
                                    ctx.beginPath()
                                    ctx.moveTo(3, 2)
                                    ctx.lineTo(14, 8)
                                    ctx.lineTo(3, 14)
                                    ctx.closePath()
                                    ctx.lineWidth = 1.8
                                    ctx.lineJoin = "round"
                                    ctx.strokeStyle = strokeColor
                                    ctx.stroke()
                                }
                            }
                        }

                        ColumnLayout {
                            Layout.fillWidth: true
                            Layout.minimumWidth: 0
                            spacing: 2

                            Item {
                                id: waveArea
                                Layout.fillWidth: true
                                implicitHeight: 30

                                Canvas {
                                    id: waveCanvas
                                    anchors.fill: parent
                                    property var bars: waAudioMeta && waAudioMeta.waveform && waAudioMeta.waveform.length > 0
                                                       ? waAudioMeta.waveform : null
                                    property real progress: voiceProgress
                                    property string state: activeVoiceState
                                    property color activeColor: line.ui.accent
                                    property color idleColor: Qt.alpha(line.ui.muted, 0.72)
                                    onBarsChanged: requestPaint()
                                    onProgressChanged: requestPaint()
                                    onStateChanged: requestPaint()
                                    onWidthChanged: requestPaint()
                                    onActiveColorChanged: requestPaint()
                                    onIdleColorChanged: requestPaint()
                                    onPaint: {
                                        const ctx = getContext("2d")
                                        ctx.clearRect(0, 0, width, height)
                                        if (width <= 2 || height <= 2)
                                            return
                                        const pitch = 3.0
                                        const count = Math.floor(width / pitch)
                                        if (count <= 0)
                                            return
                                        const midY = height / 2.0
                                        const playedX = progress * width
                                        const active = state !== "idle"
                                        for (let i = 0; i < count; ++i) {
                                            const raw = bars ? Number(bars[Math.floor(i * bars.length / count)]) : 14
                                            const level = Math.max(0, Math.min(100, isNaN(raw) ? 14 : raw)) / 100.0
                                            const h = Math.max(2.0, 2.0 + level * (height - 4.0))
                                            const x = i * pitch + 0.5
                                            ctx.fillStyle = (active && x <= playedX) ? activeColor : idleColor
                                            ctx.beginPath()
                                            ctx.roundedRect(x, midY - h / 2.0, 2.0, h, 1.0, 1.0)
                                            ctx.fill()
                                        }
                                        if ((state === "playing" || state === "paused") && width >= 10) {
                                            const knobX = Math.max(5, Math.min(width - 5, playedX))
                                            ctx.fillStyle = activeColor
                                            ctx.beginPath()
                                            ctx.arc(knobX, midY, 4.5, 0, Math.PI * 2)
                                            ctx.fill()
                                        }
                                    }
                                }

                                MouseArea {
                                    anchors.fill: parent
                                    cursorShape: Qt.PointingHandCursor
                                    enabled: line.localPath !== ""
                                    onClicked: mouse => {
                                        if (width > 0)
                                            backend.seekVoice(line.messageId, mouse.x / width)
                                    }
                                    onPositionChanged: mouse => {
                                        if (pressed && width > 0)
                                            backend.seekVoice(line.messageId, mouse.x / width)
                                    }
                                }
                            }

                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 6
                                Label {
                                    text: {
                                        if (line.transferState === "failed")
                                            return qsTr("Failed — click to retry")
                                        if (activeVoiceState === "playing" || activeVoiceState === "paused")
                                            return formatDuration(backend.playingVoicePosition / 1000.0)
                                        if (waAudioMeta && waAudioMeta.seconds > 0)
                                            return formatDuration(waAudioMeta.seconds)
                                        if (isActiveVoice && backend.playingVoiceDuration > 0)
                                            return formatDuration(backend.playingVoiceDuration / 1000.0)
                                        return line.fileSize !== "" ? line.fileSize : "0:00"
                                    }
                                    color: line.transferState === "failed" ? line.ui.error : line.ui.muted
                                    font.pixelSize: 11
                                }
                                Rectangle {
                                    visible: !line.outgoing && !voicePlayed && line.transferState !== "failed"
                                    implicitWidth: 6
                                    implicitHeight: 6
                                    radius: 3
                                    color: line.ui.accent
                                }
                                Item { Layout.fillWidth: true }
                            }
                        }

                        Rectangle {
                            id: voiceSpeedBtn
                            visible: line.localPath !== ""
                            Layout.alignment: Qt.AlignVCenter
                            implicitWidth: 42
                            implicitHeight: 22
                            radius: 11
                            readonly property bool lit: line.pointerOver(voiceSpeedBtn)
                            color: backend.voiceSpeed > 1.0
                                   ? Qt.alpha(line.ui.accent, lit ? 0.44 : 0.28)
                                   : Qt.alpha(line.ui.foreground, lit ? 0.20 : 0.08)
                            border.color: lit ? Qt.alpha(backend.voiceSpeed > 1.0 ? line.ui.accent : line.ui.foreground, 0.35) : "transparent"
                            border.width: 1
                            TapHandler { onTapped: backend.cycleVoiceSpeed() }
                            Label {
                                anchors.centerIn: parent
                                text: speedLabel(backend.voiceSpeed)
                                color: backend.voiceSpeed > 1.0 ? line.ui.accent : (voiceSpeedBtn.lit ? line.ui.foreground : line.ui.muted)
                                font.pixelSize: 11
                                font.weight: Font.DemiBold
                            }
                        }
                    }

                    // Any other file: its kind, name, and size, with the actions on
                    // the right, as in Gajim.
                    RowLayout {
                        visible: !pictureCard.visible && !voiceCard.visible && !waStickerCard.visible
                        Layout.fillWidth: true
                        spacing: 12

                        Rectangle {
                            id: fileBadge
                            Layout.alignment: Qt.AlignTop
                            implicitWidth: 48
                            implicitHeight: 48
                            radius: Math.min(4, theme.radius)
                            color: line.ui.background
                            border.color: line.ui.border
                            AppIcon {
                                anchors.centerIn: parent
                                width: 26
                                height: 26
                                name: line.fileIcon
                                color: line.ui.accent
                            }
                            TapHandler { onTapped: if (line.localPath !== "") backend.openFile(line.localPath) }
                        }

                        ColumnLayout {
                            Layout.fillWidth: true
                            Layout.alignment: Qt.AlignVCenter
                            spacing: 3

                            // The whole name, as Gajim shows it, over two lines at most.
                            Label {
                                id: fileName
                                Layout.fillWidth: true
                                text: line.body
                                color: line.ui.foreground
                                wrapMode: Text.WrapAtWordBoundaryOrAnywhere
                                maximumLineCount: 2
                                elide: Text.ElideMiddle
                                TapHandler { onTapped: if (line.localPath !== "") backend.openFile(line.localPath) }
                            }
                            Label {
                                Layout.fillWidth: true
                                text: line.fileDetails
                                wrapMode: Text.Wrap
                                color: line.transferState === "failed" ? line.ui.error : line.ui.muted
                                font.pixelSize: 12
                            }
                            // A thin bar in the accent, like Hype's export progress.
                            Rectangle {
                                Layout.fillWidth: true
                                Layout.topMargin: 2
                                visible: line.busy
                                implicitHeight: 3
                                radius: 1.5
                                color: line.ui.border
                                Rectangle {
                                    width: parent.width * line.progress
                                    height: parent.height
                                    radius: parent.radius
                                    color: line.ui.accent
                                }
                            }
                            // A direct transfer waits for an answer.
                            RowLayout {
                                Layout.topMargin: 4
                                visible: !line.outgoing && line.transferState === "offered"
                                spacing: 8
                                AppButton {
                                    id: acceptButton
                                    primary: true
                                    implicitHeight: 32
                                    pointerOver: line.pointerOver(acceptButton)
                                    text: qsTr("Accept")
                                    onClicked: backend.acceptFile(line.messageId)
                                }
                                AppButton {
                                    id: declineButton
                                    flat: true
                                    implicitHeight: 32
                                    pointerOver: line.pointerOver(declineButton)
                                    text: qsTr("Decline")
                                    onClicked: backend.refuseFile(line.messageId)
                                }
                            }
                        }

                        Repeater {
                            model: line.fileActions
                            delegate: IconButton {
                                id: fileAction
                                required property var modelData
                                Layout.alignment: Qt.AlignVCenter
                                pointerOver: line.pointerOver(fileAction)
                                iconName: modelData.icon
                                description: modelData.label
                                framed: true
                                frameColor: line.ui.background
                                onClicked: line.runFileAction(modelData.action)
                            }
                        }
                    }
                }
            }

            // Footer: reactions on the left, timestamp & delivery state always
            // aligned to the bottom-right corner on the same row.
            RowLayout {
                id: footerRow
                visible: !bubble.overlayStamp
                Layout.fillWidth: true
                spacing: 8

                // Reactions, one chip per emoji; a click adds or takes back ours.
                Loader {
                    id: reactionLoader
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    Layout.alignment: Qt.AlignBottom
                    active: !!(line.reactions && line.reactions.length > 0)
                    visible: active
                    sourceComponent: Flow {
                        id: reactionRow
                        spacing: 6
                        Repeater {
                            model: line.reactions || []
                            delegate: Rectangle {
                                id: chip
                                required property var modelData
                                implicitWidth: chipRow.implicitWidth + 14
                                implicitHeight: 26
                                radius: Math.min(4, theme.radius)
                                readonly property bool lit: line.pointerOver(chip)
                                color: modelData.mine ? Qt.alpha(line.ui.accent, lit ? 0.4 : 0.25) : lit ? line.ui.hover : line.ui.background
                                border.color: modelData.mine ? line.ui.accent : line.ui.border
                                Row {
                                    id: chipRow
                                    anchors.centerIn: parent
                                    spacing: 4
                                    Label {
                                        anchors.verticalCenter: parent.verticalCenter
                                        text: chip.modelData.emoji
                                        font.pixelSize: 15
                                    }
                                    Label {
                                        anchors.verticalCenter: parent.verticalCenter
                                        text: String(chip.modelData.count)
                                        color: line.ui.foreground
                                        font.pixelSize: 12
                                    }
                                }
                                ToolTip.visible: lit
                                ToolTip.text: chip.modelData.who
                                TapHandler { onTapped: backend.toggleReaction(line.messageId, chip.modelData.emoji) }
                            }
                        }
                        // Any other emoji, from the picker, as Gajim's reactions bar.
                        Rectangle {
                            id: addChip
                            implicitWidth: 34
                            implicitHeight: 26
                            radius: Math.min(4, theme.radius)
                            readonly property bool lit: line.pointerOver(addChip)
                            color: lit ? line.ui.hover : line.ui.background
                            border.color: line.ui.border
                            AppIcon {
                                anchors.centerIn: parent
                                width: 15
                                height: 15
                                name: "smile-plus"
                                color: line.ui.muted
                            }
                            ToolTip.visible: lit
                            ToolTip.text: qsTr("Add a reaction")
                            TapHandler { onTapped: line.ListView.view.pickReaction(addChip, line.messageId) }
                        }
                    }
                }

                Item {
                    visible: !reactionLoader.active
                    Layout.fillWidth: true
                }

                // When it was written, and whether it was forwarded, edited or
                // delivered — always on the bottom-right corner of the bubble.
                RowLayout {
                    id: stampRow
                    Layout.alignment: Qt.AlignRight | Qt.AlignBottom
                    Layout.bottomMargin: reactionLoader.active ? 3 : 0
                    spacing: 4

                    Label {
                        // The date is in the day's separator.
                        // Reading translator.language re-renders on a language switch.
                        text: translator.language, line.stamp.toLocaleTimeString(Qt.locale(), Locale.ShortFormat)
                        color: line.ui.muted
                        font.pixelSize: 11
                    }
                    Label {
                        visible: line.forwarded
                        text: qsTr("(forwarded)")
                        color: line.ui.muted
                        font.pixelSize: 11
                        font.italic: true
                    }
                    Label {
                        visible: line.edited
                        text: qsTr("(edited)")
                        color: line.ui.muted
                        font.pixelSize: 11
                        font.italic: true
                    }
                    // How far ours got, as ZapFast shows it: a clock while it
                    // waits to go out, one check once the server has it, two
                    // once the other side does, two in the accent once read.
                    AppIcon {
                        id: deliveredMark
                        visible: line.outgoing
                        implicitWidth: 15
                        implicitHeight: 15
                        name: line.sendState === 0 ? "delivery-pending" : line.sendState === 1 ? "delivery-tick" : "delivery-ticks"
                        // Read in ZapFast's blue, for dark themes or light ones.
                        color: line.sendState === 3 ? (line.ui.background.hslLightness < 0.5 ? "#53bdeb" : "#027eb5")
                                                    : line.ui.muted
                        ToolTip.visible: line.pointerOver(deliveredMark)
                        ToolTip.text: line.sendState === 0 ? qsTr("Waiting to be sent")
                                    : line.sendState === 1 ? qsTr("Sent to the server")
                                    : line.sendState === 2 ? qsTr("Received") : qsTr("Read")
                    }
                }
            }
        }
    }

    // Answer and react, beside the bubble while the pointer is over it or
    // them, as in ZapFast: on the side facing the middle, centered on the
    // bubble, the reaction next to it. Disabled on Android (no hover).
    Loader {
        id: hoverZoneLoader
        active: Qt.platform.os !== "android"
        sourceComponent: Item {
            id: hoverZone
            readonly property bool hovered: lineHover.hovered
            readonly property point hoverPos: lineHover.point.position
            readonly property real gap: 6
            x: line.outgoing ? bubble.x - quickActions.width - gap : bubble.x
            width: bubble.width + quickActions.width + gap
            height: bubble.height
            HoverHandler { id: lineHover }

            Row {
                id: quickActions
                x: line.outgoing ? 0 : bubble.width + hoverZone.gap
                anchors.verticalCenter: parent.verticalCenter
                layoutDirection: line.outgoing ? Qt.RightToLeft : Qt.LeftToRight
                spacing: 2
                // Not while dragging a selection across it, or on deleted messages.
                readonly property bool shown: lineHover.hovered && !pointer.pressed && !line.isRevokedCard
                opacity: shown ? 1 : 0
                enabled: shown
                Behavior on opacity { NumberAnimation { duration: 90 } }

                IconButton {
                    id: reactButton
                    implicitWidth: 30
                    implicitHeight: 30
                    iconName: "smile"
                    description: qsTr("React")
                    onClicked: line.ListView.view.pickReaction(reactButton, line.messageId)
                }
                IconButton {
                    implicitWidth: 30
                    implicitHeight: 30
                    iconName: "reply"
                    description: qsTr("Reply")
                    onClicked: backend.startReply(line.messageId)
                }
            }
        }
    }

    // Whether the pointer is over a part of the bubble. The click area over
    // the bubble keeps hover from reaching what's under it, so its buttons
    // and chips light up from this instead.
    function pointerOver(item) {
        const hz = hoverZoneLoader.item
        if (!hz || !hz.hovered || !item || !item.visible)
            return false
        const point = hz.mapToItem(item, hz.hoverPos.x, hz.hoverPos.y)
        return item.contains(point)
    }

    // Where a point of this line falls in its text: a character position,
    // the start above the text and the end below it. Lines without text
    // count as wholly inside a selection that runs across them.
    function textPosition(x, y) {
        if (line.kind !== "text")
            return 0
        const point = line.mapToItem(bodyText, x, y)
        if (point.y < 0)
            return 0
        if (point.y > bodyText.height)
            return bodyText.length
        return bodyText.positionAt(point.x, point.y)
    }

    // The link under a point of the bubble, "" when the point is not over
    // the message's text or the text has no link there.
    function linkUnder(x, y) {
        if (line.kind !== "text" || line.sticker !== "")
            return ""
        const point = bubble.mapToItem(bodyText, x, y)
        if (point.x < 0 || point.x > bodyText.width || point.y < 0 || point.y > bodyText.height)
            return ""
        return bodyText.linkAt(point.x, point.y)
    }

    // Where a search term is in the text, ignoring case and accents, as
    // {start, end}; null when it isn't (or the line isn't text).
    function findText(term) {
        if (line.kind !== "text" || term.trim() === "")
            return null
        // One character in, one out, so positions stay those of the text.
        const fold = text => Array.from(text, c => c.normalize("NFD").charAt(0).toLowerCase()).join("")
        const at = fold(bodyText.getText(0, bodyText.length)).indexOf(fold(term.trim()))
        return at < 0 ? null : {start: at, end: at + term.trim().length}
    }

    // The word around a position, as {start, end}: letters, digits, and _
    // in a run; anything else counts as a word of its own.
    function wordAt(pos) {
        if (line.kind !== "text")
            return {start: pos, end: pos}
        const text = bodyText.getText(0, bodyText.length)
        const isWord = c => /[\p{L}\p{N}\p{M}_]/u.test(c)
        // The character after the position, or the one before at the end.
        const at = pos < text.length ? pos : pos - 1
        if (at < 0)
            return {start: 0, end: 0}
        if (!isWord(text[at]))
            return {start: at, end: at + 1}
        let start = at, end = at + 1
        while (start > 0 && isWord(text[start - 1]))
            --start
        while (end < text.length && isWord(text[end]))
            ++end
        return {start: start, end: end}
    }

    // The line around a position, as {start, end}: from the break before it
    // to the one after, not counting the breaks; a long line that wraps
    // stays one line, as in ZapFast.
    function lineAt(pos) {
        if (line.kind !== "text")
            return {start: pos, end: pos}
        const text = bodyText.getText(0, bodyText.length)
        // Rich text breaks lines and paragraphs with separators of its own.
        const isBreak = c => c === "\n" || c === " " || c === " "
        let start = pos, end = pos
        while (start > 0 && !isBreak(text[start - 1]))
            --start
        while (end < text.length && !isBreak(text[end]))
            ++end
        return {start: start, end: end}
    }

    // The plain text between two positions; end -1 runs to the end.
    function textBetween(start, end) {
        return line.kind === "text" ? bodyText.getText(start, end < 0 ? bodyText.length : end) : ""
    }

    function syncTextSelection() {
        const view = line.ListView.view
        if (!view || !view.textStart || line.kind !== "text") {
            bodyText.deselect()
            return
        }
        const range = view.orderedTextSelection()
        if (line.index < range.first.row || line.index > range.last.row) {
            bodyText.deselect()
            return
        }
        bodyText.select(line.index === range.first.row ? range.first.pos : 0,
                        line.index === range.last.row ? range.last.pos : bodyText.length)
    }

    Component.onCompleted: syncTextSelection()
    Connections {
        target: line.ListView.view
        function onTextSelectionChanged() { line.syncTextSelection() }
    }

    // A double click on the message's line, beside its bubble, answers it,
    // as in ZapFast and WhatsApp Web; on the bubble it picks a word. The
    // bubble's own area takes its clicks first, but lets those on pictures
    // and buttons through, hence the check.
    TapHandler {
        objectName: "lineReplyTap"
        enabled: Qt.platform.os !== "android" && !line.isRevokedCard
        acceptedButtons: Qt.LeftButton
        onDoubleTapped: eventPoint => {
            if (!bubble.contains(line.mapToItem(bubble, eventPoint.position)))
                backend.startReply(line.messageId)
        }
    }

    MouseArea {
        id: pointer
        anchors.fill: bubble
        enabled: Qt.platform.os !== "android"
        acceptedButtons: Qt.LeftButton | Qt.RightButton
        // Otherwise the list takes the drag over after a few pixels to scroll.
        preventStealing: true
        property point pressedAt
        property bool dragged: false
        // Shift held at the press: this drag picks whole messages, not text.
        property bool picking: false
        property bool wasSelected: false
        // When and where the last double click was, so a press right after
        // it, close by, makes a triple click.
        property real doubleClickedTime: 0
        property point doubleClickedAt

        function isTripleClick(mouse) {
            const quick = Date.now() - doubleClickedTime <= Qt.styleHints.mouseDoubleClickInterval
            const near = Math.abs(mouse.x - doubleClickedAt.x) + Math.abs(mouse.y - doubleClickedAt.y)
                         <= Qt.styleHints.mouseDoubleClickDistance
            doubleClickedTime = 0
            return quick && near
        }

        // Over a part of the bubble with a click of its own.
        function onControl(x, y) {
            if (line.kind !== "text")
                return true
            const over = item => item && item.visible && item.contains(mapToItem(item, x, y))
            return over(quoteLoader.item) || over(reactionLoader.item)
                || over(stickerLoader.item) || over(waCardLoader.item)
                || over(linkCardLoader.item)
        }

        // Covering the bubble, this area's cursor is the one that shows, so
        // it picks it for what's under the pointer: the text cursor on a
        // text's bubble, as in ZapFast, wherever a drag would select; a hand
        // on links and on what opens or reacts.
        function cursorAt(x, y) {
            const over = item => item && item.visible && item.contains(mapToItem(item, x, y))
            const rx = reactionLoader.item
            if (over(rx)) {
                const point = mapToItem(rx, x, y)
                return rx.childAt(point.x, point.y) ? Qt.PointingHandCursor : Qt.ArrowCursor
            }
            if (line.kind === "text") {
                if (over(quoteLoader.item) || over(stickerLoader.item) || over(linkCardLoader.item))
                    return Qt.PointingHandCursor
                if (over(waCardLoader.item))
                    return line.isPassiveCard ? Qt.ArrowCursor : Qt.PointingHandCursor
                const point = mapToItem(bodyText, x, y)
                return over(bodyText) && bodyText.linkAt(point.x, point.y) !== "" ? Qt.PointingHandCursor : Qt.IBeamCursor
            }
            const fl = fileLoader.item
            if (fl) {
                if (over(fl.voicePlayBtn) || over(fl.voiceSpeedBtn)
                    || over(fl.stickerAudioBtn)
                    || over(fl.waStickerCard)
                    || (line.localPath !== "" && over(fl.waveArea)))
                    return Qt.PointingHandCursor
                if (over(fl.pictureCard)
                    && (line.localPath !== "" || line.transferState === "done"
                        || line.transferState === "remote" || line.transferState === "failed"))
                    return Qt.PointingHandCursor
                if (line.localPath !== "" && (over(fl.fileBadge) || over(fl.fileName)))
                    return Qt.PointingHandCursor
            }
            return Qt.ArrowCursor
        }
        cursorShape: {
            if (pressed && !picking && line.kind === "text")
                return Qt.IBeamCursor
            const hz = hoverZoneLoader.item
            if (!hz || !hz.hovered)
                return Qt.ArrowCursor
            const point = hz.mapToItem(pointer, hz.hoverPos.x, hz.hoverPos.y)
            return cursorAt(point.x, point.y)
        }

        onPressed: mouse => {
            if (mouse.button === Qt.RightButton) {
                line.pressLink = line.linkUnder(mouse.x, mouse.y)
                line.openLineMenu()
                mouse.accepted = true
                return
            }
            const view = line.ListView.view
            pressedAt = Qt.point(mouse.x, mouse.y)
            dragged = false
            // Shift+click picks whole messages: from the last one clicked to
            // this, or, on one already picked, just leaves it out (on
            // release, as a drag from it keeps it). Dragging on picks every
            // message the pointer passes, as in ZapFast.
            picking = (mouse.modifiers & Qt.ShiftModifier) !== 0
            if (picking) {
                view.clearTextSelection()
                wasSelected = line.selected
                // A range only from a message already picked; the first
                // Shift+click picks just this one.
                const from = view.selectionAnchor >= 0 && backend.messages.selectedCount > 0
                           ? view.selectionAnchor : line.messageId
                if (!line.selected)
                    backend.messages.selectRange(from, line.messageId)
                view.selectionAnchor = line.messageId
                backend.messages.holdSelection()
                view.startPicking(line.messageId)
                mouse.accepted = true
                return
            }
            // A plain click picks nothing, so it starts no range.
            view.selectionAnchor = -1
            backend.messages.clearSelection()
            if (onControl(mouse.x, mouse.y)) {
                // Buttons, files, quotes: theirs to handle.
                view.clearTextSelection()
                mouse.accepted = false
                return
            }
            if (Qt.platform.os === "android") {
                // On mobile touchscreens, dragging scrolls the list; long-press
                // opens the message menu and tap opens links.
                view.clearTextSelection()
                return
            }
            const atLine = mapToItem(line, mouse.x, mouse.y)
            const pos = line.textPosition(atLine.x, atLine.y)
            // The third click picks the whole line under it, as in ZapFast;
            // a drag on goes by whole words, as after a double click.
            if (isTripleClick(mouse)) {
                const whole = line.lineAt(pos)
                view.startWordSelection(line.index, whole.start, whole.end)
                return
            }
            // Anywhere else on a text's bubble: the start of a selection that
            // may run on into other messages, as in ZapFast. Beside or around
            // the text it starts at the nearest character.
            view.startTextSelection(line.index, pos)
        }
        onPositionChanged: mouse => {
            if (!pressed || mouse.buttons !== Qt.LeftButton)
                return
            const threshold = Qt.platform.os === "android" ? 8 : 4
            dragged = dragged || Math.abs(mouse.x - pressedAt.x) + Math.abs(mouse.y - pressedAt.y) > threshold
            if (dragged && Qt.platform.os !== "android")
                line.ListView.view.extendSelection(mapToItem(line.ListView.view, mouse.x, mouse.y))
        }
        onPressAndHold: {
            if (Qt.platform.os === "android" && !dragged) {
                dragged = true
                line.openLineMenu()
            }
        }
        onReleased: mouse => {
            const view = line.ListView.view
            view.stopAutoScroll()
            view.stopPicking()
            if (picking) {
                if (!dragged && wasSelected)
                    backend.messages.toggleSelected(line.messageId)
                return
            }
            // A drag, or the double click's own release keeping its word.
            if (dragged || mouse.button !== Qt.LeftButton || view.wordAnchor !== null)
                return
            // A click, not a drag: open the link under it, or drop the selection.
            const point = mapToItem(bodyText, mouse.x, mouse.y)
            const link = bodyText.linkAt(point.x, point.y)
            view.clearTextSelection()
            if (link !== "")
                backend.openLink(link)
        }
        onDoubleClicked: mouse => {
            if (Qt.platform.os === "android" || line.kind !== "text")
                return
            const atLine = mapToItem(line, mouse.x, mouse.y)
            bodyText.cursorPosition = line.textPosition(atLine.x, atLine.y)
            bodyText.selectWord()
            line.ListView.view.startWordSelection(line.index, bodyText.selectionStart, bodyText.selectionEnd)
            doubleClickedTime = Date.now()
            doubleClickedAt = Qt.point(mouse.x, mouse.y)
        }
    }

    // An item of the line's menu keeping a smiley it has as ours.
    component KeepSmiley: AppMenuItem {
        property var ownerMenu
        property int slot
        readonly property var smiley: ownerMenu ? ownerMenu.received[slot] : undefined
        visible: smiley !== undefined
        height: visible ? implicitHeight : 0
        text: smiley ? qsTr("Add %1 to your smileys").arg(smiley.text) : ""
        onTriggered: line.ListView.view.addToSmileys(smiley.path, smiley.text)
    }

    function openLineMenu() {
        lineMenuLoader.active = true
        if (lineMenuLoader.item)
            lineMenuLoader.item.popup()
    }

    // Who read up to here, under the bubble on its outer side, as Gajim
    // shows them: a few faces, then how many more; their names on hover.
    Row {
        id: readersRow
        objectName: "readersRow"
        visible: line.hasReaders
        readonly property int shown: 6
        y: bubble.height + 4
        x: line.outgoing ? bubble.x + bubble.width - width : bubble.x
        height: 16
        spacing: -4
        layoutDirection: line.outgoing ? Qt.RightToLeft : Qt.LeftToRight
        HoverHandler { id: readersHover }
        ToolTip.visible: readersHover.hovered
        ToolTip.text: line.hasReaders
                      ? qsTr("Read by %1").arg(line.readers.map(reader => reader.name).join(", ")) : ""
        Repeater {
            model: line.hasReaders ? line.readers.slice(0, readersRow.shown) : []
            delegate: ContactAvatar {
                required property var modelData
                width: 16
                height: 16
                jid: modelData.key
                name: modelData.name
                source: modelData.avatar || ""
                presence: ""
            }
        }
        Label {
            visible: line.hasReaders && line.readers.length > readersRow.shown
            leftPadding: 6
            rightPadding: 6
            anchors.verticalCenter: parent.verticalCenter
            text: "+" + (line.hasReaders ? line.readers.length - readersRow.shown : 0)
            color: line.ui.muted
            font.pixelSize: 11
        }
    }

    // Right-click / long-press: answer, react, edit, copy, keep a smiley.
    // Loaded lazily on first open so scrolling never instantiates ~35 menu objects per bubble.
    Loader {
        id: lineMenuLoader
        active: false
        sourceComponent: AppMenu {
            id: lineMenu
            readonly property var quick: emojis.quickReactions
            // Ours, text, and recent enough; asked as it opens, since it expires.
            property bool editable: false
            // Custom smileys in it, with their picture here, not ours yet.
            property var received: []
            onAboutToShow: {
                editable = backend.canEdit(line.messageId)
                const smileys = line.smileys || {}
                received = Object.keys(smileys)
                    .map(text => ({text: text, path: backend.smileys.pathOf(smileys[text]), own: backend.smileys.isOwn(smileys[text])}))
                    .filter(smiley => smiley.path !== "" && !smiley.own)
            }

            Item {
                implicitWidth: emojiRow.implicitWidth + 12
                implicitHeight: 40
                Row {
                    id: emojiRow
                    anchors.centerIn: parent
                    spacing: 2
                    Repeater {
                        model: lineMenu.quick
                        delegate: ToolButton {
                            required property string modelData
                            width: 34
                            height: 34
                            text: modelData
                            font.pixelSize: 20
                            background: Rectangle {
                                radius: Math.min(4, theme.radius)
                                color: parent.hovered ? line.ui.hover : "transparent"
                            }
                            onClicked: {
                                backend.toggleReaction(line.messageId, modelData)
                                lineMenu.close()
                            }
                        }
                    }
                    // The rest, from the emoji picker.
                    IconButton {
                        width: 34
                        height: 34
                        iconName: "smile-plus"
                        description: qsTr("More reactions")
                        onClicked: {
                            lineMenu.close()
                            line.ListView.view.pickReaction(bubble, line.messageId)
                        }
                    }
                }
            }
            AppMenuSeparator {}
            AppMenuItem {
                text: qsTr("Reply")
                onTriggered: backend.startReply(line.messageId)
            }
            AppMenuItem {
                text: qsTr("Edit")
                visible: lineMenu.editable
                height: visible ? implicitHeight : 0
                onTriggered: line.ListView.view.editMessage(line.messageId)
            }
            AppMenuItem {
                text: qsTr("Copy text")
                enabled: line.kind === "text"
                onTriggered: backend.copyText(line.body)
            }
            AppMenuItem {
                text: qsTr("Copy URL")
                visible: line.pressLink !== ""
                height: visible ? implicitHeight : 0
                onTriggered: backend.copyText(line.pressLink)
            }
            AppMenuItem {
                objectName: "deleteMessageItem"
                text: qsTr("Delete…")
                onTriggered: line.ListView.view.askDelete([line.messageId])
            }
            AppMenuSeparator {
                visible: lineMenu.received.length > 0
                height: visible ? implicitHeight : 0
            }
            // One per smiley (up to three), fixed items shown as needed: items a
            // Menu gets afterwards draw but don't take the pointer.
            KeepSmiley { ownerMenu: lineMenu; slot: 0 }
            KeepSmiley { ownerMenu: lineMenu; slot: 1 }
            KeepSmiley { ownerMenu: lineMenu; slot: 2 }
        }
    }
}
