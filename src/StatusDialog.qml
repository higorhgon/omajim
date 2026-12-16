import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// A custom status: one of the usual ones and a message of our own, as in
// Gajim's status message. Set, it's kept in the status menu to pick again;
// the kept ones are listed here too, to take one up or remove it.
AppDialog {
    id: dialog

    // The status the message goes with.
    property string kind: "online"
    readonly property var kinds: ["online", "chat", "away", "xa", "dnd"]

    title: qsTr("Custom status")
    subtitle: qsTr("Pick a status and write what your contacts see beside it.")
    acceptText: qsTr("Set status")
    acceptEnabled: message.text.trim() !== ""
    onAboutToShow: {
        kind = kinds.indexOf(backend.status) >= 0 ? backend.status : "online"
        message.text = backend.statusMessage
        message.forceActiveFocus()
        message.selectAll()
    }
    onAccepted: accounts.setStatus(kind, message.text)

    Flow {
        Layout.fillWidth: true
        spacing: 6
        Repeater {
            model: dialog.kinds
            delegate: AbstractButton {
                id: chip
                required property string modelData
                readonly property bool active: dialog.kind === modelData
                implicitHeight: 30
                implicitWidth: chipRow.implicitWidth + 20
                focusPolicy: Qt.TabFocus
                checkable: true
                checked: active
                Accessible.role: Accessible.RadioButton
                Accessible.name: text
                text: win.presenceLabel(modelData)
                onClicked: dialog.kind = modelData

                background: Rectangle {
                    radius: Math.min(4, theme.radius)
                    color: chip.active ? dialog.ui.selection : chip.hovered ? dialog.ui.hover : dialog.ui.background
                    border.color: chip.visualFocus ? dialog.ui.accent : dialog.ui.border
                }
                contentItem: Item {
                    Row {
                        id: chipRow
                        anchors.centerIn: parent
                        spacing: 8
                        PresenceDot {
                            anchors.verticalCenter: parent.verticalCenter
                            width: 8
                            height: 8
                            presence: chip.modelData
                        }
                        Label {
                            anchors.verticalCenter: parent.verticalCenter
                            text: chip.text
                            font.pixelSize: 13
                            font.weight: chip.active ? Font.DemiBold : Font.Normal
                            color: chip.active ? dialog.ui.selectionText : dialog.ui.foreground
                        }
                    }
                }
                HoverHandler { cursorShape: Qt.PointingHandCursor }
            }
        }
    }

    AppTextField {
        id: message
        Layout.fillWidth: true
        maximumLength: 100
        placeholderText: qsTr("What are you up to?")
        onAccepted: dialog.accept()
    }

    Label {
        Layout.topMargin: 8
        visible: backend.customStatuses.length > 0
        text: qsTr("Saved statuses")
        color: dialog.ui.muted
        font.pixelSize: 12
        font.weight: Font.DemiBold
    }

    Rectangle {
        Layout.fillWidth: true
        visible: backend.customStatuses.length > 0
        implicitHeight: Math.min(200, saved.implicitHeight + 2)
        radius: Math.min(4, theme.radius)
        color: dialog.ui.background
        border.color: dialog.ui.border

        Flickable {
            anchors.fill: parent
            anchors.margins: 1
            clip: true
            contentHeight: saved.implicitHeight
            boundsBehavior: Flickable.StopAtBounds

            ColumnLayout {
                id: saved
                width: parent.width
                spacing: 0
                Repeater {
                    model: backend.customStatuses
                    ItemDelegate {
                        id: row
                        required property var modelData
                        Layout.fillWidth: true
                        implicitHeight: 40
                        leftPadding: 12
                        rightPadding: 4
                        focusPolicy: Qt.NoFocus
                        // Takes it up, to set it again or change it.
                        onClicked: {
                            dialog.kind = modelData.status
                            message.text = modelData.message
                            message.forceActiveFocus()
                        }
                        background: Rectangle {
                            color: row.hovered ? dialog.ui.hover : "transparent"
                        }
                        contentItem: RowLayout {
                            spacing: 10
                            PresenceDot {
                                Layout.alignment: Qt.AlignVCenter
                                implicitWidth: 8
                                implicitHeight: 8
                                presence: row.modelData.status
                            }
                            Label {
                                Layout.fillWidth: true
                                text: row.modelData.message
                                color: dialog.ui.foreground
                                elide: Text.ElideRight
                            }
                            Label {
                                text: win.presenceLabel(row.modelData.status)
                                color: dialog.ui.muted
                                font.pixelSize: 12
                            }
                            IconButton {
                                implicitWidth: 30
                                implicitHeight: 30
                                iconName: "close"
                                description: qsTr("Remove")
                                onClicked: backend.removeCustomStatus(row.modelData.status, row.modelData.message)
                            }
                        }
                    }
                }
            }
        }
    }
}
