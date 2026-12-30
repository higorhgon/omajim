import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// What used to need omajim.conf, by section; Save keeps it, Cancel drops
// what changed here. Synchronizing the history is done at once.
AppDialog {
    id: dialog

    title: qsTr("Preferences")
    readonly property bool android: Qt.platform.os === "android"
    width: Math.min(540, parent ? parent.width - (compact ? 24 : 48) : 540)
    acceptText: qsTr("Save")
    acceptEnabled: android || (awayRow.field.acceptableInput && xaRow.field.acceptableInput)

    // The quick reactions as being changed here, kept on Save.
    property var quickDraft: []
    // One in a slot, or added at the end (index -1); one already there
    // trades places instead of showing twice.
    function setQuick(index, emoji) {
        const next = quickDraft.slice()
        const already = next.indexOf(emoji)
        if (index < 0) {
            if (already < 0)
                next.push(emoji)
        } else {
            if (already >= 0)
                next[already] = next[index]
            next[index] = emoji
        }
        quickDraft = next.slice(0, 8)
    }
    function removeQuick(index) {
        const next = quickDraft.slice()
        next.splice(index, 1)
        quickDraft = next
    }

    onAboutToShow: {
        quickDraft = Array.from(emojis.quickReactions)
        awayRow.field.text = backend.awayMinutes
        xaRow.field.text = backend.xaMinutes
        notificationsBox.checked = backend.notifications
        soundOnMessageBox.checked = backend.soundOnMessage
        openOnMessageBox.checked = backend.openOnMessage
        notifyReactionsBox.checked = backend.notifyReactions
        textSmileysBox.checked = backend.textSmileys
        linkPreviewsBox.checked = backend.linkPreviews
        readMarkersBox.checked = backend.sendReadMarkers
        autoDownloadImagesBox.checked = backend.autoDownloadImages
        autoDownloadVideosBox.checked = backend.autoDownloadVideos
        closeChoice.value = backend.closeAction
        dateChoice.value = backend.dateFormat
        dateSelect.value = backend.dateFormat
        schemeChoice.value = theme.scheme
        languageChoice.value = translator.choice
        updatesBox.checked = updater.enabled
        if (tray.iconColor !== undefined)
            trayColorChoice.value = tray.iconColor
        syncChoice.value = [30, 90, 365, -1].find(days => !backend.historyReaches(days)) ?? -1
    }
    onAccepted: {
        backend.awayMinutes = parseInt(awayRow.field.text)
        backend.xaMinutes = parseInt(xaRow.field.text)
        backend.notifications = notificationsBox.checked
        backend.soundOnMessage = soundOnMessageBox.checked
        backend.openOnMessage = openOnMessageBox.checked
        backend.notifyReactions = notifyReactionsBox.checked
        backend.textSmileys = textSmileysBox.checked
        backend.linkPreviews = linkPreviewsBox.checked
        backend.sendReadMarkers = readMarkersBox.checked
        backend.autoDownloadImages = autoDownloadImagesBox.checked
        backend.autoDownloadVideos = autoDownloadVideosBox.checked
        backend.closeAction = closeChoice.value
        backend.dateFormat = dateChoice.value
        if (updater.supported)
            updater.enabled = updatesBox.checked
        if (tray.iconColor !== undefined)
            tray.iconColor = trayColorChoice.value
        if (!theme.followsOmarchy)
            theme.scheme = schemeChoice.value
        translator.choice = languageChoice.value
        emojis.quickReactions = dialog.quickDraft
    }

    component Section: Label {
        Layout.topMargin: 10
        font.pixelSize: 11
        font.letterSpacing: 1
        color: dialog.ui.accent
    }

    // A number of minutes after a label, as one line.
    component MinutesRow: RowLayout {
        property alias label: rowLabel.text
        property alias field: minutes
        Layout.fillWidth: true
        spacing: 10
        Label {
            id: rowLabel
            Layout.fillWidth: true
            color: dialog.ui.foreground
            font.pixelSize: 13
            wrapMode: Text.Wrap
        }
        AppTextField {
            id: minutes
            implicitWidth: 64
            implicitHeight: 34
            horizontalAlignment: TextInput.AlignHCenter
            validator: IntValidator { bottom: 0; top: 999 }
            onAccepted: dialog.accept()
        }
        Label {
            text: qsTr("minutes")
            color: dialog.ui.muted
            font.pixelSize: 13
        }
    }

    // Scrolls when the window is too short for it all, so Save stays in
    // reach; the room left out is the dialog's title, buttons and margins.
    Flickable {
        Layout.fillWidth: true
        Layout.preferredHeight: Math.min(contentHeight, (dialog.parent ? dialog.parent.height : 720) - (dialog.compact ? 156 : 196))
        contentHeight: sections.implicitHeight
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: ScrollBar {}

        ColumnLayout {
            id: sections
            width: parent.width
            spacing: 10

            // Omarchy's theme decides the colors when there is one; elsewhere
            // (Windows, other distributions) the scheme picked here does:
            // System, Light, Dark, or one of Omarchy's themes.
            Section {
                visible: !theme.followsOmarchy
                text: qsTr("Appearance").toUpperCase()
            }
            AppSelect {
                id: schemeChoice
                visible: !theme.followsOmarchy
                Layout.fillWidth: true
                value: "system"
                options: theme.schemes
                labelOf: scheme => scheme.value === "system" ? qsTr("System") : scheme.value === "light" ? qsTr("Light")
                                 : scheme.value === "dark" ? qsTr("Dark") : scheme.label
            }

            // Automatic follows Omarchy's language, or else the system's.
            Section { text: qsTr("Language").toUpperCase() }
            AppSelect {
                id: languageChoice
                Layout.fillWidth: true
                value: "auto"
                options: translator.languages
                labelOf: language => language.value === "auto" ? qsTr("Automatic") : language.label
            }

            Section {
                visible: !dialog.android
                text: qsTr("Automatic away").toUpperCase()
            }
            MinutesRow {
                id: awayRow
                visible: !dialog.android
                label: qsTr("Away after")
            }
            MinutesRow {
                id: xaRow
                visible: !dialog.android
                label: qsTr("Not available after")
            }
            Label {
                visible: !dialog.android
                Layout.fillWidth: true
                text: qsTr("Minutes without using the computer; 0 turns a step off.")
                color: dialog.ui.muted
                font.pixelSize: 12
                wrapMode: Text.Wrap
            }

            Section {
                visible: !dialog.android
                text: qsTr("Closing the window").toUpperCase()
            }
            AppSegmented {
                id: closeChoice
                visible: !dialog.android
                Layout.fillWidth: true
                options: [{label: qsTr("To the tray"), value: "tray", enabled: tray.available},
                          {label: qsTr("Minimize"), value: "minimize"},
                          {label: qsTr("Quit"), value: "quit"}]
            }
            Label {
                visible: !dialog.android
                Layout.fillWidth: true
                text: closeChoice.value === "tray" ? qsTr("Omajim stays connected; the tray icon brings it back.")
                    : closeChoice.value === "minimize" ? qsTr("Stays connected, minimized; only shows on a floating layout with a dock.")
                    : qsTr("Disconnects and closes Omajim.")
                color: dialog.ui.muted
                font.pixelSize: 12
                wrapMode: Text.Wrap
            }

            // Linux trays only: on Windows, macOS and Android the system handles it.
            Section {
                visible: !dialog.android && tray.iconColor !== undefined
                text: qsTr("Tray icon").toUpperCase()
            }
            AppSegmented {
                id: trayColorChoice
                visible: !dialog.android && tray.iconColor !== undefined
                Layout.fillWidth: true
                options: [{label: qsTr("Automatic"), value: "auto"},
                          {label: qsTr("White"), value: "white"},
                          {label: qsTr("Dark"), value: "dark"}]
            }
            Label {
                visible: !dialog.android && tray.iconColor !== undefined
                Layout.fillWidth: true
                text: trayColorChoice.value === "auto"
                    ? qsTr("Follows the panel's color, or the system theme's.")
                    : qsTr("For when the automatic color doesn't show on your panel.")
                color: dialog.ui.muted
                font.pixelSize: 12
                wrapMode: Text.Wrap
            }

            Section { text: qsTr("Date format").toUpperCase() }
            AppSegmented {
                id: dateChoice
                visible: !dialog.compact
                Layout.fillWidth: true
                options: backend.dateFormats().map(format => ({
                    label: format === "" ? qsTr("System") : backend.dateExample(format),
                    value: format
                }))
            }
            AppSelect {
                id: dateSelect
                visible: dialog.compact
                Layout.fillWidth: true
                options: dateChoice.options
                onValueChanged: dateChoice.value = value
            }
            Label {
                Layout.fillWidth: true
                text: qsTr("System follows this computer's language and region: %1.").arg(backend.dateExample(""))
                color: dialog.ui.muted
                font.pixelSize: 12
                wrapMode: Text.Wrap
            }

            Section { text: qsTr("Notifications").toUpperCase() }
            AppCheckBox {
                id: notificationsBox
                Layout.leftMargin: -6
                Layout.fillWidth: true
                text: qsTr("Notify me of new messages (never while Busy)")
            }
            AppCheckBox {
                id: notifyReactionsBox
                Layout.leftMargin: -6
                Layout.fillWidth: true
                enabled: notificationsBox.checked
                text: qsTr("Also when someone reacts to my messages")
            }
            AppCheckBox {
                id: soundOnMessageBox
                visible: !dialog.android
                Layout.leftMargin: -6
                Layout.fillWidth: true
                text: qsTr("Play a sound when a message arrives")
            }
            AppCheckBox {
                id: openOnMessageBox
                visible: !dialog.android
                Layout.leftMargin: -6
                Layout.fillWidth: true
                text: qsTr("Open the window when a message arrives")
            }

            Section { text: qsTr("History on the server").toUpperCase() }
            GridLayout {
                Layout.fillWidth: true
                columns: dialog.compact ? 1 : 2
                columnSpacing: 10
                rowSpacing: 8
                AppSegmented {
                    id: syncChoice
                    Layout.fillWidth: true
                    // Gajim's choices; those the history already reaches are off.
                    options: [30, 90, 365, -1].map(days => ({
                        label: days === 30 ? qsTr("1 month") : days === 90 ? qsTr("3 months")
                             : days === 365 ? qsTr("1 year") : qsTr("Everything"),
                        value: days,
                        enabled: !backend.historySyncing && !backend.historyReaches(days)
                    }))
                }
                AppButton {
                    Layout.fillWidth: dialog.compact
                    text: qsTr("Synchronize")
                    enabled: backend.connectionState === "online" && !backend.historySyncing
                             && !backend.historyReaches(syncChoice.value)
                    onClicked: backend.syncHistory(syncChoice.value)
                }
            }
            Label {
                Layout.fillWidth: true
                text: backend.historySyncing ? qsTr("Synchronizing… %n messages so far.", "", backend.historySyncCount)
                    : backend.historyReaches(-1) ? qsTr("All of the server's history is here.")
                    : backend.connectionState !== "online" ? qsTr("Only while connected.")
                    : qsTr("Brings older messages from the server's archive. The first sign-in brings the last week.")
                color: dialog.ui.muted
                font.pixelSize: 12
                wrapMode: Text.Wrap
            }

            // Only where Omajim updates itself; a package comes from pacman.
            Section {
                visible: updater.supported
                text: qsTr("Updates").toUpperCase()
            }
            AppCheckBox {
                id: updatesBox
                visible: updater.supported
                Layout.leftMargin: -6
                Layout.fillWidth: true
                text: qsTr("Look for new versions on GitHub once a day")
            }
            // Looking now, and updating, are in About.
            Section { text: qsTr("Messages").toUpperCase() }
            AppCheckBox {
                id: readMarkersBox
                Layout.leftMargin: -6
                Layout.fillWidth: true
                text: qsTr("Let contacts know when I've read their messages")
            }
            AppCheckBox {
                id: textSmileysBox
                Layout.leftMargin: -6
                Layout.fillWidth: true
                text: qsTr("Show text smileys like :) and :beer: as emoji")
            }
            AppCheckBox {
                id: linkPreviewsBox
                Layout.leftMargin: -6
                Layout.fillWidth: true
                text: qsTr("Show previews of links (from contacts and rooms only)")
            }

            Section { text: qsTr("Quick reactions").toUpperCase() }
            Label {
                Layout.fillWidth: true
                text: qsTr("In a message's menu, to react in one click. Click one to change it.")
                color: dialog.ui.muted
                font.pixelSize: 12
                wrapMode: Text.Wrap
            }
            Flow {
                objectName: "quickReactions"
                Layout.fillWidth: true
                spacing: 6
                Repeater {
                    model: dialog.quickDraft
                    delegate: Item {
                        id: quickSlot
                        required property string modelData
                        required property int index
                        width: 40
                        height: 40
                        HoverHandler { id: quickHover }
                        ToolButton {
                            id: quickButton
                            anchors.fill: parent
                            text: quickSlot.modelData
                            font.pixelSize: 20
                            ToolTip.visible: hovered
                            ToolTip.text: qsTr("Change")
                            background: Rectangle {
                                radius: Math.min(6, theme.radius)
                                color: quickButton.hovered ? dialog.ui.hover : "transparent"
                                border.color: dialog.ui.border
                            }
                            onClicked: reactionPicker.openAt(quickButton, emoji => dialog.setQuick(quickSlot.index, emoji))
                        }
                        // Taken out with the corner's ×; one at least stays.
                        IconButton {
                            visible: (quickHover.hovered || dialog.android) && dialog.quickDraft.length > 1
                            anchors.right: parent.right
                            anchors.top: parent.top
                            anchors.margins: -6
                            implicitWidth: 18
                            implicitHeight: 18
                            iconName: "close"
                            description: qsTr("Remove")
                            onClicked: dialog.removeQuick(quickSlot.index)
                        }
                    }
                }
                IconButton {
                    id: addQuick
                    visible: dialog.quickDraft.length < 8
                    implicitWidth: 40
                    implicitHeight: 40
                    iconName: "plus"
                    description: qsTr("Add a reaction")
                    onClicked: reactionPicker.openAt(addQuick, emoji => dialog.setQuick(-1, emoji))
                }
            }
            AppButton {
                flat: true
                implicitHeight: 30
                visible: dialog.quickDraft.join(" ") !== emojis.defaultReactions().join(" ")
                text: qsTr("Back to the default ones")
                onClicked: dialog.quickDraft = Array.from(emojis.defaultReactions())
            }

            Section { text: qsTr("Auto-download media").toUpperCase() }
            AppCheckBox {
                id: autoDownloadImagesBox
                Layout.leftMargin: -6
                Layout.fillWidth: true
                text: qsTr("Download images automatically")
            }
            AppCheckBox {
                id: autoDownloadVideosBox
                Layout.leftMargin: -6
                Layout.fillWidth: true
                text: qsTr("Download videos automatically")
            }
        }
    }

    // Opened over the dialog, from its emoji.
    EmojiPicker {
        id: reactionPicker
        parent: Overlay.overlay
    }
}
