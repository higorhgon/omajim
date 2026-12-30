import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// A month to pick a day from, as Gajim's history calendar: the days the
// open conversation has lines on stand out, when it's for browsing it.
Popup {
    id: calendar

    readonly property var ui: theme.colors
    // Marks the days with lines of the open conversation (and only lets
    // those be picked); off, any day goes, as for a search filter.
    property bool browsing: true
    property int year: new Date().getFullYear()
    // 0 to 11, as MonthGrid counts.
    property int month: new Date().getMonth()
    property var days: []
    signal picked(int year, int month, int day)

    // Opens on a month (today's by default), under or over an item.
    function openAt(item, date) {
        const when = date || new Date()
        year = when.getFullYear()
        month = when.getMonth()
        refresh()
        const point = item.mapToItem(parent, 0, 0)
        x = Math.max(8, Math.min(point.x + item.width - width, parent.width - width - 8))
        y = point.y + item.height + 6 + height <= parent.height - 8 ? point.y + item.height + 6
                                                                    : Math.max(8, point.y - height - 6)
        open()
    }
    function step(delta) {
        const next = new Date(year, month + delta, 1)
        year = next.getFullYear()
        month = next.getMonth()
        refresh()
    }
    function refresh() {
        days = browsing ? backend.daysWithMessages(year, month + 1) : []
    }

    padding: 10
    modal: true
    focus: true
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
    Overlay.modal: Rectangle { color: "transparent" }
    background: Rectangle {
        color: calendar.ui.panel
        border.color: calendar.ui.border
        radius: theme.radius
    }

    contentItem: ColumnLayout {
        spacing: 6

        RowLayout {
            Layout.fillWidth: true
            IconButton {
                iconName: "chevron-left"
                description: qsTr("Previous month")
                onClicked: calendar.step(-1)
            }
            Label {
                Layout.fillWidth: true
                horizontalAlignment: Text.AlignHCenter
                text: {
                    const name = Qt.locale().standaloneMonthName(calendar.month, Locale.LongFormat)
                    return name.charAt(0).toLocaleUpperCase() + name.slice(1) + " " + calendar.year
                }
                color: calendar.ui.foreground
                font.weight: Font.DemiBold
            }
            IconButton {
                iconName: "chevron-right"
                description: qsTr("Next month")
                onClicked: calendar.step(1)
            }
        }

        DayOfWeekRow {
            Layout.fillWidth: true
            locale: Qt.locale()
            delegate: Label {
                required property string shortName
                horizontalAlignment: Text.AlignHCenter
                text: shortName
                color: calendar.ui.muted
                font.pixelSize: 11
            }
        }

        MonthGrid {
            id: grid
            objectName: "historyCalendarGrid"
            Layout.fillWidth: true
            implicitWidth: 7 * 34
            year: calendar.year
            month: calendar.month
            locale: Qt.locale()
            delegate: Rectangle {
                id: cell
                required property var model
                readonly property bool inMonth: model.month === calendar.month
                readonly property bool hasLines: inMonth && calendar.days.indexOf(model.day) >= 0
                readonly property bool pickable: inMonth && (!calendar.browsing || hasLines)
                implicitWidth: 34
                implicitHeight: 30
                radius: Math.min(6, theme.radius)
                color: cellArea.containsMouse && pickable ? calendar.ui.hover
                     : hasLines ? Qt.alpha(calendar.ui.accent, 0.18) : "transparent"
                border.color: model.today ? calendar.ui.accent : "transparent"
                Label {
                    anchors.centerIn: parent
                    text: cell.model.day
                    color: !cell.inMonth ? "transparent"
                         : cell.pickable ? calendar.ui.foreground : calendar.ui.muted
                    font.weight: cell.hasLines ? Font.DemiBold : Font.Normal
                }
                MouseArea {
                    id: cellArea
                    anchors.fill: parent
                    hoverEnabled: true
                    enabled: cell.pickable
                    cursorShape: cell.pickable ? Qt.PointingHandCursor : Qt.ArrowCursor
                    onClicked: {
                        calendar.close()
                        calendar.picked(cell.model.year, cell.model.month + 1, cell.model.day)
                    }
                }
            }
        }
    }
}
