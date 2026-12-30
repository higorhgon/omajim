import QtQuick
import QtQuick.Controls

// The filters a search takes (SearchQuery), put in the field from a menu,
// as Gajim's search offers them: who wrote it, a day, before or after one,
// with a file or a link. The days come from a calendar.
IconButton {
    id: filters

    // The search field the filters go into.
    property Item field
    property string dayKey

    iconName: "filter"
    description: qsTr("Filters")
    onClicked: menu.toggle(filters, 0, filters.height)

    // At the end of what's typed, and the field ready for more.
    function insert(token, spaceAfter) {
        const text = field.text
        field.text = text + (text === "" || text.endsWith(" ") ? "" : " ") + token + (spaceAfter ? " " : "")
        field.forceActiveFocus()
        field.cursorPosition = field.text.length
    }
    function pickDay(key) {
        dayKey = key
        dayPicker.openAt(filters)
    }

    AppMenu {
        id: menu
        AppMenuItem {
            text: qsTr("From someone…")
            onTriggered: filters.insert(qsTr("from:"), false)
        }
        AppMenuItem {
            text: qsTr("On a day…")
            onTriggered: filters.pickDay(qsTr("during:"))
        }
        AppMenuItem {
            text: qsTr("Before a day…")
            onTriggered: filters.pickDay(qsTr("before:"))
        }
        AppMenuItem {
            text: qsTr("After a day…")
            onTriggered: filters.pickDay(qsTr("after:"))
        }
        AppMenuItem {
            text: qsTr("With a file")
            onTriggered: filters.insert(qsTr("has:file"), true)
        }
        AppMenuItem {
            text: qsTr("With a link")
            onTriggered: filters.insert(qsTr("has:link"), true)
        }
    }

    HistoryCalendar {
        id: dayPicker
        parent: Overlay.overlay
        browsing: false
        onPicked: (year, month, day) => {
            const pad = n => (n < 10 ? "0" : "") + n
            filters.insert(filters.dayKey + year + "-" + pad(month) + "-" + pad(day), true)
        }
    }
}
