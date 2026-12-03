import QtQuick
import QtQuick.Controls

// One choice among many, as a field that opens a menu of them: options are
// {value, label}, with an optional swatch (a color shown before the label).
// labelOf can translate a label; the menu opens at the option in use.
Rectangle {
    id: control

    property var options: []
    property var value
    property var labelOf: option => option.label
    readonly property var ui: theme.colors
    readonly property var current: options.find(option => option.value === value) ?? options[0] ?? ({})

    implicitWidth: 360
    implicitHeight: 32
    radius: Math.min(4, theme.radius)
    color: mouse.containsMouse ? ui.hover : ui.background
    border.color: ui.border

    Rectangle {
        id: swatch
        visible: !!control.current.swatch
        anchors.left: parent.left
        anchors.leftMargin: 12
        anchors.verticalCenter: parent.verticalCenter
        width: 10
        height: 10
        radius: 2
        color: control.current.swatch ?? "transparent"
    }
    Label {
        anchors.left: swatch.visible ? swatch.right : parent.left
        anchors.leftMargin: swatch.visible ? 8 : 12
        anchors.right: arrow.left
        anchors.verticalCenter: parent.verticalCenter
        text: control.current.label !== undefined ? control.labelOf(control.current) : ""
        color: control.ui.foreground
        font.pixelSize: 13
        elide: Text.ElideRight
    }
    AppIcon {
        id: arrow
        anchors.right: parent.right
        anchors.rightMargin: 10
        anchors.verticalCenter: parent.verticalCenter
        width: 14
        height: 14
        name: "chevron-down"
        color: control.ui.muted
    }
    MouseArea {
        id: mouse
        anchors.fill: parent
        hoverEnabled: true
        cursorShape: Qt.PointingHandCursor
        onClicked: menu.toggle(control, 0, control.height + 4)
    }
    AppMenu {
        id: menu
        hasChecks: true
        width: control.width
        // A list longer than the window opens at the option in use.
        onOpened: {
            const index = control.options.findIndex(option => option.value === control.value)
            if (index >= 0)
                contentItem.positionViewAtIndex(index, ListView.Center)
        }
        Instantiator {
            model: control.options
            delegate: AppMenuItem {
                required property var modelData
                text: control.labelOf(modelData)
                swatch: modelData.swatch ?? ""
                checkable: true
                checked: control.value === modelData.value
                onTriggered: control.value = modelData.value
            }
            onObjectAdded: (index, object) => menu.insertItem(index, object)
            onObjectRemoved: (index, object) => menu.removeItem(object)
        }
    }
}
