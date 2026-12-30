import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Right-hand search across every conversation, like Gajim's Ctrl+G sidebar.
Rectangle {
    id: panel

    readonly property var ui: theme.colors
    property bool open: false
    property var hits: []
    readonly property string query: (field.text + field.preeditText).trim()
    // What's highlighted in the results: the words, not the filters.
    readonly property string words: backend.searchWords(query)

    signal resultChosen(string peer, var messageId, string term)

    color: ui.glassPanel
    clip: true

    function openPanel() {
        open = true
        field.forceActiveFocus()
        field.selectAll()
    }

    function closePanel() {
        open = false
        if (field.activeFocus)
            field.focus = false
    }

    // Shortcut behavior: open and focus; if already open, focus the field,
    // or close it when the field already has focus.
    function toggleShortcut() {
        if (!open)
            openPanel()
        else if (!field.activeFocus) {
            field.forceActiveFocus()
            field.selectAll()
        } else {
            closePanel()
        }
    }

    function toggleButton() {
        if (open)
            closePanel()
        else
            openPanel()
    }

    function runSearch() {
        searchDelay.stop()
        hits = query === "" ? [] : backend.searchAll(query)
        list.currentIndex = hits.length > 0 ? 0 : -1
    }

    function activateCurrent() {
        if (list.currentIndex < 0 || list.currentIndex >= hits.length)
            return
        const hit = hits[list.currentIndex]
        resultChosen(hit.peer, hit.id, query)
    }

    function escapeHtml(text) {
        return text.replace(/&/g, "&amp;").replace(/</g, "&lt;").replace(/>/g, "&gt;")
    }

    function foldText(text) {
        return text.normalize("NFD").replace(/[\u0300-\u036f]/g, "").toLowerCase()
    }

    // Builds a compact snippet around the first match, highlighting the term.
    function snippetHtml(body, term) {
        const flat = String(body || "").replace(/\s+/g, " ").trim()
        const wanted = foldText(term)
        if (wanted === "")
            return escapeHtml(flat)

        // Map folded indices back to original character indices so accents
        // don't shift the highlight offsets.
        let folded = ""
        const map = []
        for (let i = 0; i < flat.length; ++i) {
            const piece = foldText(flat[i])
            for (let k = 0; k < piece.length; ++k) {
                folded += piece[k]
                map.push(i)
            }
        }
        const at = folded.indexOf(wanted)
        if (at < 0)
            return escapeHtml(flat)

        const matchStart = map[at]
        const matchEnd = map[Math.min(map.length - 1, at + wanted.length - 1)] + 1
        let start = 0
        let prefix = ""
        if (matchStart > 40) {
            start = Math.max(0, matchStart - 28)
            prefix = "…"
        }
        const sliceEnd = Math.min(flat.length, start + 180)
        const suffix = sliceEnd < flat.length ? "…" : ""

        const before = escapeHtml(flat.slice(start, matchStart))
        const hit = escapeHtml(flat.slice(matchStart, matchEnd))
        const after = escapeHtml(flat.slice(matchEnd, sliceEnd))
        return prefix + before
             + "<span style=\"color:" + ui.accent + "; font-weight:600\">" + hit + "</span>"
             + after + suffix
    }

    Connections {
        target: accounts
        function onCurrentChanged() {
            if (panel.open && panel.query !== "")
                panel.runSearch()
            else
                panel.hits = []
        }
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        // Header: title, hit count, close button.
        RowLayout {
            Layout.fillWidth: true
            Layout.leftMargin: 16
            Layout.rightMargin: 10
            Layout.topMargin: 12
            Layout.bottomMargin: 8
            spacing: 8

            Label {
                Layout.fillWidth: true
                text: qsTr("Search messages")
                color: panel.ui.foreground
                font.pixelSize: 14
                font.bold: true
                elide: Text.ElideRight
            }

            Label {
                visible: panel.query !== "" && panel.hits.length > 0
                text: panel.hits.length >= 200 ? "200+" : String(panel.hits.length)
                color: panel.ui.muted
                font.pixelSize: 12
            }

            SearchFilters {
                field: field
            }

            IconButton {
                iconName: "close"
                description: qsTr("Close the search (Esc)")
                onClicked: panel.closePanel()
            }
        }

        // Search input.
        AppTextField {
            id: field
            objectName: "globalSearchField"
            Layout.fillWidth: true
            Layout.leftMargin: 14
            Layout.rightMargin: 14
            Layout.bottomMargin: 10
            implicitHeight: 36
            leftPadding: 34
            rightPadding: text !== "" ? 34 : 12
            placeholderText: qsTr("Search all conversations (from:, during:…)")
            inputMethodHints: Qt.platform.os === "android" ? Qt.ImhNoPredictiveText : Qt.ImhNone
            onTextChanged: searchDelay.restart()
            onPreeditTextChanged: searchDelay.restart()
            Keys.onEscapePressed: panel.closePanel()
            Keys.onDownPressed: {
                if (panel.hits.length > 0)
                    list.currentIndex = Math.min(panel.hits.length - 1, list.currentIndex + 1)
            }
            Keys.onUpPressed: {
                if (panel.hits.length > 0)
                    list.currentIndex = Math.max(0, list.currentIndex - 1)
            }
            Keys.onReturnPressed: {
                if (searchDelay.running)
                    panel.runSearch()
                else
                    panel.activateCurrent()
            }
            Keys.onEnterPressed: {
                if (searchDelay.running)
                    panel.runSearch()
                else
                    panel.activateCurrent()
            }

            Timer {
                id: searchDelay
                interval: 180
                onTriggered: panel.runSearch()
            }

            AppIcon {
                anchors.left: parent.left
                anchors.leftMargin: 10
                anchors.verticalCenter: parent.verticalCenter
                width: 16
                height: 16
                name: "search"
                color: panel.ui.muted
            }

            IconButton {
                visible: field.text !== ""
                anchors.right: parent.right
                anchors.rightMargin: 4
                anchors.verticalCenter: parent.verticalCenter
                implicitWidth: 26
                implicitHeight: 26
                iconName: "close"
                description: qsTr("Clear the search (Esc)")
                onClicked: {
                    field.text = ""
                    panel.hits = []
                    field.forceActiveFocus()
                }
            }
        }

        Rectangle {
            Layout.fillWidth: true
            height: 1
            color: panel.ui.border
        }

        // Results list.
        Item {
            Layout.fillWidth: true
            Layout.fillHeight: true

            ListView {
                id: list
                anchors.fill: parent
                anchors.topMargin: 6
                anchors.bottomMargin: 6
                clip: true
                spacing: 2
                boundsBehavior: Flickable.StopAtBounds
                model: panel.hits

                ScrollBar.vertical: ScrollBar {}
                SmoothWheel { view: list }

                delegate: Item {
                    id: row
                    required property var modelData
                    required property int index

                    width: list.width
                    implicitHeight: card.implicitHeight + 16

                    Rectangle {
                        anchors.fill: parent
                        anchors.leftMargin: 8
                        anchors.rightMargin: 8
                        radius: theme.radius
                        color: rowHover.hovered || list.currentIndex === row.index
                             ? panel.ui.hover : "transparent"
                    }

                    ColumnLayout {
                        id: card
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.verticalCenter: parent.verticalCenter
                        anchors.leftMargin: 16
                        anchors.rightMargin: 16
                        spacing: 3

                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 6

                            Label {
                                Layout.fillWidth: true
                                text: row.modelData.peerName
                                color: panel.ui.foreground
                                font.pixelSize: 13
                                font.bold: true
                                elide: Text.ElideRight
                            }

                            Label {
                                text: row.modelData.day + " · " + row.modelData.time
                                color: panel.ui.muted
                                font.pixelSize: 11
                            }
                        }

                        Label {
                            visible: row.modelData.isRoom || row.modelData.outgoing
                            Layout.fillWidth: true
                            text: row.modelData.sender
                            color: panel.ui.muted
                            font.pixelSize: 11
                            elide: Text.ElideRight
                        }

                        Label {
                            Layout.fillWidth: true
                            textFormat: Text.StyledText
                            text: panel.snippetHtml(row.modelData.body, panel.words)
                            color: panel.ui.foreground
                            opacity: 0.9
                            font.pixelSize: 12
                            wrapMode: Text.Wrap
                            maximumLineCount: 3
                            elide: Text.ElideRight
                        }
                    }

                    HoverHandler {
                        id: rowHover
                        cursorShape: Qt.PointingHandCursor
                    }

                    TapHandler {
                        onTapped: {
                            list.currentIndex = row.index
                            panel.resultChosen(row.modelData.peer, row.modelData.id, panel.query)
                        }
                    }
                }
            }

            Label {
                anchors.centerIn: parent
                width: parent.width - 40
                visible: panel.hits.length === 0
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
                color: panel.ui.muted
                font.pixelSize: 13
                text: panel.query === ""
                    ? qsTr("Type to search across all conversations.")
                    : qsTr("Nothing found")
            }
        }
    }
}
