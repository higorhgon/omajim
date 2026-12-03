import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// What used to need omajim.conf, by section; Save keeps it, Cancel drops
// what changed here. Synchronizing the history is done at once.
AppDialog {
    id: dialog

    title: qsTr("Preferences")
    width: Math.min(540, parent ? parent.width - 48 : 540)
    acceptText: qsTr("Save")
    acceptEnabled: awayRow.field.acceptableInput && xaRow.field.acceptableInput

    onAboutToShow: {
        awayRow.field.text = backend.awayMinutes
        xaRow.field.text = backend.xaMinutes
        notificationsBox.checked = backend.notifications
        textSmileysBox.checked = backend.textSmileys
        readMarkersBox.checked = backend.sendReadMarkers
        closeChoice.value = backend.closeAction
        dateChoice.value = backend.dateFormat
        schemeChoice.value = theme.scheme
        updatesBox.checked = updater.enabled
        if (tray.iconColor !== undefined)
            trayColorChoice.value = tray.iconColor
        syncChoice.value = [30, 90, 365, -1].find(days => !backend.historyReaches(days)) ?? -1
    }
    onAccepted: {
        backend.awayMinutes = parseInt(awayRow.field.text)
        backend.xaMinutes = parseInt(xaRow.field.text)
        backend.notifications = notificationsBox.checked
        backend.textSmileys = textSmileysBox.checked
        backend.sendReadMarkers = readMarkersBox.checked
        backend.closeAction = closeChoice.value
        backend.dateFormat = dateChoice.value
        if (updater.supported)
            updater.enabled = updatesBox.checked
        if (tray.iconColor !== undefined)
            tray.iconColor = trayColorChoice.value
        if (!theme.followsOmarchy)
            theme.scheme = schemeChoice.value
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
        Layout.preferredHeight: Math.min(contentHeight, (dialog.parent ? dialog.parent.height : 720) - 196)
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
            Rectangle {
                id: schemeChoice
                property string value: "system"
                function labelOf(scheme) {
                    return scheme.value === "system" ? qsTr("System") : scheme.value === "light" ? qsTr("Light")
                         : scheme.value === "dark" ? qsTr("Dark") : scheme.label
                }
                readonly property var current: theme.schemes.find(scheme => scheme.value === value) ?? theme.schemes[0]

                visible: !theme.followsOmarchy
                Layout.fillWidth: true
                implicitHeight: 32
                radius: Math.min(4, theme.radius)
                color: schemeMouse.containsMouse ? dialog.ui.hover : dialog.ui.background
                border.color: dialog.ui.border

                Rectangle {
                    id: schemeSwatch
                    visible: !!schemeChoice.current.swatch
                    anchors.left: parent.left
                    anchors.leftMargin: 12
                    anchors.verticalCenter: parent.verticalCenter
                    width: 10
                    height: 10
                    radius: 2
                    color: schemeChoice.current.swatch ?? "transparent"
                }
                Label {
                    anchors.left: schemeSwatch.visible ? schemeSwatch.right : parent.left
                    anchors.leftMargin: schemeSwatch.visible ? 8 : 12
                    anchors.right: schemeArrow.left
                    anchors.verticalCenter: parent.verticalCenter
                    text: schemeChoice.labelOf(schemeChoice.current)
                    color: dialog.ui.foreground
                    font.pixelSize: 13
                    elide: Text.ElideRight
                }
                AppIcon {
                    id: schemeArrow
                    anchors.right: parent.right
                    anchors.rightMargin: 10
                    anchors.verticalCenter: parent.verticalCenter
                    width: 14
                    height: 14
                    name: "chevron-down"
                    color: dialog.ui.muted
                }
                MouseArea {
                    id: schemeMouse
                    anchors.fill: parent
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onClicked: schemeMenu.toggle(schemeChoice, 0, schemeChoice.height + 4)
                }
                AppMenu {
                    id: schemeMenu
                    hasChecks: true
                    width: schemeChoice.width
                    // The list is longer than the window: open it at the
                    // scheme in use.
                    onOpened: {
                        const index = theme.schemes.findIndex(scheme => scheme.value === schemeChoice.value)
                        if (index >= 0)
                            contentItem.positionViewAtIndex(index, ListView.Center)
                    }
                    Instantiator {
                        model: theme.schemes
                        delegate: AppMenuItem {
                            required property var modelData
                            text: schemeChoice.labelOf(modelData)
                            swatch: modelData.swatch ?? ""
                            checkable: true
                            checked: schemeChoice.value === modelData.value
                            onTriggered: schemeChoice.value = modelData.value
                        }
                        onObjectAdded: (index, object) => schemeMenu.insertItem(index, object)
                        onObjectRemoved: (index, object) => schemeMenu.removeItem(object)
                    }
                }
            }

            Section { text: qsTr("Automatic away").toUpperCase() }
            MinutesRow {
                id: awayRow
                label: qsTr("Away after")
            }
            MinutesRow {
                id: xaRow
                label: qsTr("Not available after")
            }
            Label {
                Layout.fillWidth: true
                text: qsTr("Minutes without using the computer; 0 turns a step off.")
                color: dialog.ui.muted
                font.pixelSize: 12
                wrapMode: Text.Wrap
            }

            Section { text: qsTr("Closing the window").toUpperCase() }
            AppSegmented {
                id: closeChoice
                Layout.fillWidth: true
                options: [{label: qsTr("To the tray"), value: "tray", enabled: tray.available},
                          {label: qsTr("Minimize"), value: "minimize"},
                          {label: qsTr("Quit"), value: "quit"}]
            }
            Label {
                Layout.fillWidth: true
                text: closeChoice.value === "tray" ? qsTr("Omajim stays connected; the tray icon brings it back.")
                    : closeChoice.value === "minimize" ? qsTr("Stays connected, minimized; only shows on a floating layout with a dock.")
                    : qsTr("Disconnects and closes Omajim.")
                color: dialog.ui.muted
                font.pixelSize: 12
                wrapMode: Text.Wrap
            }

            // Linux trays only: on Windows and macOS the system draws it.
            Section {
                visible: tray.iconColor !== undefined
                text: qsTr("Tray icon").toUpperCase()
            }
            AppSegmented {
                id: trayColorChoice
                visible: tray.iconColor !== undefined
                Layout.fillWidth: true
                options: [{label: qsTr("Automatic"), value: "auto"},
                          {label: qsTr("White"), value: "white"},
                          {label: qsTr("Dark"), value: "dark"}]
            }
            Label {
                visible: tray.iconColor !== undefined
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
                Layout.fillWidth: true
                options: backend.dateFormats().map(format => ({
                    label: format === "" ? qsTr("System") : backend.dateExample(format),
                    value: format
                }))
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

            Section { text: qsTr("History on the server").toUpperCase() }
            RowLayout {
                Layout.fillWidth: true
                spacing: 10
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
            // Looks now, even with the daily check off, and updates from here.
            RowLayout {
                visible: updater.supported
                Layout.fillWidth: true
                spacing: 10
                readonly property bool busy: updater.checkState === "checking"
                    || updater.state === "downloading" || updater.state === "installing"
                readonly property bool found: updater.latestVersion !== ""
                Label {
                    Layout.fillWidth: true
                    text: updater.state === "downloading" ? qsTr("Downloading Omajim %1… %2%").arg(updater.latestVersion).arg(Math.round(updater.progress * 100))
                        : updater.state === "installing" ? qsTr("Installing Omajim %1…").arg(updater.latestVersion)
                        : updater.state === "failed" ? qsTr("Omajim %1 couldn't be installed: %2").arg(updater.latestVersion).arg(updater.errorText)
                        : parent.found ? qsTr("Omajim %1 is available.").arg(updater.latestVersion)
                        : updater.checkState === "checking" ? qsTr("Looking for a new version…")
                        : updater.checkState === "current" ? qsTr("Omajim %1 is the latest version.").arg(updater.currentVersion)
                        : updater.checkState === "failed" ? qsTr("Couldn't look for a new version: %1").arg(updater.checkError)
                        : qsTr("This is Omajim %1.").arg(updater.currentVersion)
                    color: dialog.ui.muted
                    font.pixelSize: 12
                    wrapMode: Text.Wrap
                }
                AppButton {
                    enabled: !parent.busy
                    text: !parent.found ? qsTr("Check for updates")
                        : !updater.canInstall ? qsTr("Download")
                        : updater.state === "failed" ? qsTr("Try again") : qsTr("Update and restart")
                    onClicked: parent.found ? updater.update() : updater.checkNow()
                }
            }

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
        }
    }
}
