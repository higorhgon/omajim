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
    // The picture, when the message is one custom smiley and nothing else.
    readonly property string sticker: {
        backend.smileys.revision
        const texts = Object.keys(smileys || {})
        if (kind !== "text" || texts.length !== 1 || body.trim() !== texts[0])
            return ""
        const path = backend.smileys.pathOf(smileys[texts[0]])
        return backend.fileUrl(path)
    }

    readonly property var ui: theme.colors

    // The link under the pointer when the line's menu was opened, so the
    // menu can offer to copy it.
    property string pressLink: ""

    width: ListView.view.width
    height: bubble.height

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
        font.pixelSize: 14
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
        width: Math.min(line.width * 0.72, line.kind === "file"
                        ? (line.url.indexOf("wa-media:") === 0 && line.url.indexOf("\"kind\":\"audio\"") >= 0 ? 340 : 420)
                        : line.sticker !== "" ? Math.max(stickerLoader.Layout.preferredWidth,
                                                         (reactionLoader.item ? reactionLoader.item.implicitWidth + 8 : 0) + Math.ceil(stampRow.implicitWidth) + 2) + 28
                        : measure.implicitWidth <= 0 ? line.width * 0.72
                        : Math.max(Math.ceil(measure.implicitWidth) + 2, Math.ceil(senderMeasure.implicitWidth) + 2,
                                   line.reply && line.reply.id ? 220 : 64,
                                   (reactionLoader.item ? reactionLoader.item.implicitWidth + 8 : 0) + Math.ceil(stampRow.implicitWidth) + 2) + 28)
        height: content.implicitHeight + 20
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
            anchors.margins: 10
            anchors.leftMargin: 14
            anchors.rightMargin: 14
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
                }
            }

            // Escaped and linkified in C++; a link opens in the browser.
            TextEdit {
                id: bodyText
                Layout.fillWidth: true
                visible: line.kind === "text" && line.sticker === ""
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
                font.pixelSize: 14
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
                    readonly property alias pictureBar: pictureBar
                    readonly property alias fileBadge: fileBadge
                    readonly property alias fileName: fileName
                    readonly property alias voicePlayBtn: voicePlayBtn
                    readonly property alias waveArea: waveArea
                    readonly property alias voiceSpeedBtn: voiceSpeedBtn
                    readonly property bool hasCaption: line.body.indexOf("\n") >= 0
                        || (line.body.indexOf(" ") >= 0 && !/\.[a-zA-Z0-9]{1,5}$/.test(line.body))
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
                    readonly property bool isActiveVoice: isVoiceCard && backend.playingVoiceId === voiceKey
                    readonly property string activeVoiceState: isActiveVoice ? backend.playingVoiceState : "idle"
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

                    // A picture as a file: the picture fills the bubble, with the
                    // name, size, and actions over its lower edge, as in Gajim.
                    Item {
                        id: pictureCard
                        visible: line.preview !== "" && picture.status === Image.Ready
                        Layout.fillWidth: true
                        Layout.preferredHeight: Math.min(260, picture.implicitWidth > 0
                                                ? width * picture.implicitHeight / picture.implicitWidth : 0)

                        Image {
                            id: picture
                            anchors.fill: parent
                            source: line.preview
                            sourceSize.width: 700
                            fillMode: Image.PreserveAspectCrop
                            asynchronous: true
                            smooth: true
                            mipmap: Qt.platform.os !== "android"
                            TapHandler {
                                onTapped: {
                                    if (line.localPath !== "")
                                        backend.openFile(line.localPath)
                                    else if (line.transferState === "remote" || line.transferState === "failed")
                                        backend.downloadFile(line.messageId)
                                }
                            }
                        }

                        // Centered download button over blurred WhatsApp previews before download.
                        Rectangle {
                            visible: line.localPath === "" && (line.transferState === "remote" || line.transferState === "failed")
                            anchors.centerIn: parent
                            anchors.verticalCenterOffset: -18
                            width: 48
                            height: 48
                            radius: 24
                            color: Qt.rgba(0, 0, 0, 0.62)
                            border.color: Qt.rgba(1, 1, 1, 0.25)
                            AppIcon {
                                anchors.centerIn: parent
                                implicitWidth: 22
                                implicitHeight: 22
                                name: "download"
                                color: "white"
                            }
                            TapHandler { onTapped: backend.downloadFile(line.messageId) }
                        }

                        Rectangle {
                            id: pictureBar
                            anchors.left: parent.left
                            anchors.right: parent.right
                            anchors.bottom: parent.bottom
                            height: 46
                            clip: true
                            color: Qt.rgba(0, 0, 0, 0.6)

                            RowLayout {
                                anchors.fill: parent
                                anchors.leftMargin: 10
                                anchors.rightMargin: 4
                                spacing: 4
                                ColumnLayout {
                                    Layout.fillWidth: true
                                    Layout.minimumWidth: 0
                                    spacing: 0
                                    Label {
                                        visible: !hasCaption
                                        Layout.fillWidth: true
                                        text: line.body
                                        color: "white"
                                        font.pixelSize: 12
                                        maximumLineCount: 1
                                        elide: Text.ElideMiddle
                                    }
                                    Label {
                                        Layout.fillWidth: true
                                        text: line.fileDetails
                                        color: Qt.rgba(1, 1, 1, hasCaption ? 0.9 : 0.75)
                                        font.pixelSize: hasCaption ? 12 : 11
                                        maximumLineCount: 1
                                        elide: Text.ElideRight
                                    }
                                }
                                Repeater {
                                    model: line.fileActions
                                    delegate: IconButton {
                                        id: pictureAction
                                        required property var modelData
                                        implicitWidth: 34
                                        implicitHeight: 34
                                        pointerOver: line.pointerOver(pictureAction)
                                        iconName: modelData.icon
                                        description: modelData.label
                                        ink: "white"
                                        framed: true
                                        frameColor: Qt.rgba(1, 1, 1, 0.14)
                                        onClicked: line.runFileAction(modelData.action)
                                    }
                                }
                            }
                            // Progress along the very bottom while it moves.
                            Rectangle {
                                anchors.bottom: parent.bottom
                                visible: line.busy
                                width: parent.width * line.progress
                                height: 3
                                color: line.ui.accent
                            }
                        }
                    }

                    // Multi-line or sentence caption sits neatly below the picture,
                    // wrapped inside the bubble instead of overflowing the overlay bar.
                    Label {
                        visible: pictureCard.visible && hasCaption
                        Layout.fillWidth: true
                        Layout.topMargin: 6
                        text: line.body
                        color: line.ui.foreground
                        font.pixelSize: 14
                        wrapMode: Text.Wrap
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
                        visible: !pictureCard.visible && !voiceCard.visible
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
                                implicitWidth: chipLabel.implicitWidth + 16
                                implicitHeight: 24
                                radius: Math.min(4, theme.radius)
                                readonly property bool lit: line.pointerOver(chip)
                                color: modelData.mine ? Qt.alpha(line.ui.accent, lit ? 0.4 : 0.25) : lit ? line.ui.hover : line.ui.background
                                border.color: modelData.mine ? line.ui.accent : line.ui.border
                                Label {
                                    id: chipLabel
                                    anchors.centerIn: parent
                                    text: "%1 %2".arg(chip.modelData.emoji).arg(chip.modelData.count)
                                    color: line.ui.foreground
                                    font.pixelSize: 12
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
                            implicitHeight: 24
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
                // Not while dragging a selection across it.
                readonly property bool shown: lineHover.hovered && !pointer.pressed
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
                if (over(quoteLoader.item))
                    return Qt.PointingHandCursor
                const point = mapToItem(bodyText, x, y)
                return over(bodyText) && bodyText.linkAt(point.x, point.y) !== "" ? Qt.PointingHandCursor : Qt.IBeamCursor
            }
            const fl = fileLoader.item
            if (fl) {
                if (over(fl.voicePlayBtn) || over(fl.voiceSpeedBtn)
                    || (line.localPath !== "" && over(fl.waveArea)))
                    return Qt.PointingHandCursor
                if (over(fl.pictureCard) && !over(fl.pictureBar)
                    && (line.localPath !== "" || line.transferState === "remote" || line.transferState === "failed"))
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

    // Right-click / long-press: answer, react, edit, copy, keep a smiley.
    // Loaded lazily on first open so scrolling never instantiates ~35 menu objects per bubble.
    Loader {
        id: lineMenuLoader
        active: false
        sourceComponent: AppMenu {
            id: lineMenu
            readonly property var quick: ["👍", "❤️", "😂", "😮", "😢", "🙏"]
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
                            font.pixelSize: 18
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
