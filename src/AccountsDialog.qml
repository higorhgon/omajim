import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Pidgin's Accounts window: every account, the box that turns it on or off
// (all that are on stay connected at once), and adding, setting up or
// removing one.
AppDialog {
    id: dialog

    property string selected: ""
    property int dragFrom: -1
    property int dragTarget: -1
    readonly property var chosen: accounts.list.find(account => account.jid === selected) || null
    readonly property int enabledCount: accounts.list.filter(account => account.enabled).length

    function stateOf(account) {
        if (!account.enabled)
            return qsTr("Off")
        if (!account.signedIn)
            return account.protocol === "whatsapp" ? qsTr("Not linked") : qsTr("Needs the password")
        switch (account.connection) {
        case "online": return qsTr("Connected")
        case "connecting": return qsTr("Connecting…")
        }
        return qsTr("Disconnected")
    }
    function displayJid(account) {
        if (account.protocol === "whatsapp" && account.jid.endsWith("@s.whatsapp.net"))
            return "+" + account.jid.slice(0, account.jid.indexOf("@"))
        return account.jid
    }

    title: qsTr("Accounts")
    subtitle: qsTr("Every account that's on stays connected at the same time.")
    width: Math.min(560, parent ? parent.width - 48 : 560)
    acceptText: qsTr("Close")
    showCancel: false
    onAboutToShow: {
        if (!chosen)
            selected = accounts.list.length > 0 ? accounts.list[0].jid : ""
    }

    Rectangle {
        Layout.fillWidth: true
        implicitHeight: Math.min(280, list.implicitHeight + 2)
        radius: Math.min(4, theme.radius)
        color: dialog.ui.background
        border.color: dialog.ui.border

        Flickable {
            id: listFlick
            anchors.fill: parent
            anchors.margins: 1
            clip: true
            contentHeight: list.implicitHeight
            boundsBehavior: Flickable.StopAtBounds
            interactive: dialog.dragFrom < 0

            ColumnLayout {
                id: list
                width: parent.width
                spacing: 0
                Repeater {
                    model: accounts.list
                    Item {
                        id: row
                        required property var modelData
                        required property int index
                        readonly property bool picked: modelData.jid === dialog.selected
                        readonly property bool dragging: dialog.dragFrom === index
                        Layout.fillWidth: true
                        implicitHeight: 52

                        Rectangle {
                            anchors.fill: parent
                            color: row.dragging ? Qt.alpha(dialog.ui.accent, 0.22)
                                 : row.picked ? dialog.ui.selection
                                 : rowMouse.containsMouse && dialog.dragFrom < 0 ? dialog.ui.hover : "transparent"
                            opacity: row.dragging ? 0.78 : 1.0
                        }

                        // Drop target insertion indicator line while reordering.
                        Rectangle {
                            visible: dialog.dragFrom >= 0 && dialog.dragTarget === row.index && dialog.dragTarget !== dialog.dragFrom
                            anchors.left: parent.left
                            anchors.right: parent.right
                            y: dialog.dragTarget < dialog.dragFrom ? 0 : parent.height - height
                            height: 2
                            color: dialog.ui.accent
                            z: 3
                        }

                        MouseArea {
                            id: rowMouse
                            anchors.fill: parent
                            hoverEnabled: true
                            preventStealing: dialog.dragFrom >= 0
                            cursorShape: accounts.list.length > 1
                                         ? (dialog.dragFrom >= 0 ? Qt.ClosedHandCursor : Qt.OpenHandCursor)
                                         : Qt.ArrowCursor
                            property real pressY: 0
                            onPressed: mouse => {
                                dialog.selected = row.modelData.jid
                                pressY = mouse.y
                                dialog.dragFrom = -1
                                dialog.dragTarget = -1
                            }
                            onPositionChanged: mouse => {
                                if (!pressed || accounts.list.length <= 1)
                                    return
                                if (dialog.dragFrom < 0 && Math.abs(mouse.y - pressY) >= 6) {
                                    dialog.dragFrom = row.index
                                    dialog.dragTarget = row.index
                                }
                                if (dialog.dragFrom >= 0) {
                                    const pt = mapToItem(list, 0, mouse.y)
                                    const idx = Math.floor(pt.y / 52)
                                    dialog.dragTarget = Math.max(0, Math.min(accounts.list.length - 1, idx))
                                }
                            }
                            onReleased: {
                                if (dialog.dragFrom >= 0 && dialog.dragTarget >= 0 && dialog.dragFrom !== dialog.dragTarget)
                                    accounts.moveAccount(dialog.dragFrom, dialog.dragTarget)
                                dialog.dragFrom = -1
                                dialog.dragTarget = -1
                            }
                            onCanceled: {
                                dialog.dragFrom = -1
                                dialog.dragTarget = -1
                            }
                            onDoubleClicked: {
                                if (row.modelData.protocol !== "whatsapp")
                                    settingsDialog.openFor(row.modelData)
                            }
                        }

                        RowLayout {
                            anchors.fill: parent
                            anchors.leftMargin: 10
                            anchors.rightMargin: 12
                            spacing: 10

                            AppIcon {
                                visible: accounts.list.length > 1
                                Layout.alignment: Qt.AlignVCenter
                                implicitWidth: 16
                                implicitHeight: 16
                                name: "grip"
                                color: row.picked ? Qt.alpha(dialog.ui.selectionText, 0.65) : dialog.ui.muted
                            }

                            // On or off; the last one on stays on.
                            AppCheckBox {
                                Layout.alignment: Qt.AlignVCenter
                                checkable: false
                                checked: row.modelData.enabled
                                enabled: !(row.modelData.enabled && dialog.enabledCount <= 1)
                                onClicked: accounts.setEnabled(row.modelData.jid, !row.modelData.enabled)
                                ToolTip.visible: hovered
                                ToolTip.delay: 500
                                ToolTip.text: row.modelData.enabled ? qsTr("Turn this account off") : qsTr("Turn this account on")
                            }
                            // Protocol badge matching omapass's vault list tag style.
                            Rectangle {
                                Layout.alignment: Qt.AlignVCenter
                                implicitWidth: dlgProtoLabel.implicitWidth + 14
                                implicitHeight: 20
                                radius: Math.min(3, theme.radius)
                                color: "transparent"
                                border.width: 1
                                border.color: row.picked
                                              ? Qt.alpha(dialog.ui.selectionText, 0.4) : dialog.ui.border
                                Label {
                                    id: dlgProtoLabel
                                    anchors.centerIn: parent
                                    text: row.modelData.protocol === "whatsapp" ? "WhatsApp" : "XMPP"
                                    color: row.picked ? dialog.ui.selectionText : dialog.ui.muted
                                    font.pixelSize: 11
                                }
                            }
                            ColumnLayout {
                                Layout.fillWidth: true
                                Layout.alignment: Qt.AlignVCenter
                                spacing: 2
                                Label {
                                    Layout.fillWidth: true
                                    text: dialog.displayJid(row.modelData)
                                    elide: Text.ElideRight
                                    color: row.picked ? dialog.ui.selectionText : dialog.ui.foreground
                                    font.pixelSize: 14
                                }
                                Label {
                                    Layout.fillWidth: true
                                    text: dialog.stateOf(row.modelData)
                                    elide: Text.ElideRight
                                    color: row.picked ? dialog.ui.selectionText : dialog.ui.muted
                                    font.pixelSize: 12
                                }
                            }
                            Label {
                                visible: row.index < 9
                                Layout.alignment: Qt.AlignVCenter
                                text: "Ctrl+" + (row.index + 1)
                                color: row.picked ? Qt.alpha(dialog.ui.selectionText, 0.75) : dialog.ui.muted
                                font.pixelSize: 12
                            }
                        }
                    }
                }
            }
        }
    }

    RowLayout {
        Layout.fillWidth: true
        spacing: 8
        AppButton {
            text: qsTr("Add…")
            enabled: !accounts.adding
            onClicked: {
                dialog.close()
                accounts.addAccount()
            }
        }
        AppButton {
            text: qsTr("Set up…")
            enabled: dialog.chosen !== null && dialog.chosen.protocol !== "whatsapp"
            onClicked: settingsDialog.openFor(dialog.chosen)
        }
        AppButton {
            text: qsTr("Remove…")
            destructive: true
            enabled: dialog.chosen !== null
            onClicked: {
                removeDialog.jid = dialog.selected
                removeDialog.open()
            }
        }
        Item { Layout.fillWidth: true }
    }

    // An account's settings.
    AppDialog {
        id: settingsDialog
        property string jid

        function openFor(account) {
            jid = account.jid
            hostField.text = account.host
            saveBox.checked = account.savePassword
            open()
        }

        title: qsTr("Account settings")
        subtitle: jid
        acceptText: qsTr("Save")
        onAccepted: accounts.configure(jid, hostField.text, saveBox.checked)

        AppTextField {
            id: hostField
            Layout.fillWidth: true
            placeholderText: qsTr("Server (optional, host:port)")
            inputMethodHints: Qt.ImhNoAutoUppercase
            onAccepted: settingsDialog.accept()
        }
        AppCheckBox {
            id: saveBox
            Layout.leftMargin: -6
            Layout.fillWidth: true
            text: qsTr("Save the password in the keyring")
        }
        Label {
            Layout.fillWidth: true
            text: saveBox.checked ? qsTr("Omajim signs in by itself.")
                                  : qsTr("Omajim asks for the password when it opens, and when the account is turned back on.")
            color: dialog.ui.muted
            font.pixelSize: 12
            wrapMode: Text.Wrap
        }
    }

    // Removing an account is for good: it asks first.
    AppDialog {
        id: removeDialog
        property string jid
        title: qsTr("Remove %1?").arg(jid)
        subtitle: accounts.list.length > 1
                  ? qsTr("Its password leaves the keyring and it leaves the list; its conversations stay on this computer.")
                  : qsTr("Its password leaves the keyring and Omajim asks to sign in again; its conversations stay on this computer.")
        acceptText: qsTr("Remove")
        onAccepted: {
            accounts.signOut(jid)
            dialog.selected = accounts.list.length > 0 ? accounts.list[0].jid : ""
            if (accounts.list.length === 0)
                dialog.close()
        }
    }
}
