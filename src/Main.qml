import QtCore
import QtQml
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

ApplicationWindow {
    id: win
    width: 1100
    height: 720
    minimumWidth: Qt.platform.os === "android" ? 0 : 720
    minimumHeight: Qt.platform.os === "android" ? 0 : 480
    readonly property bool compact: Qt.platform.os === "android"
                                    ? Math.min(width, height) < 600
                                    : width < 600
    readonly property bool showShortcuts: Qt.platform.os !== "android" || !compact
    property bool mobileChatOpen: false
    property string lastOpenedChat: ""
    readonly property bool inCompactChat: compact && backend.signedIn && backend.currentChat !== "" && mobileChatOpen
    Timer {
        id: closeChatDelay
        interval: 240
        onTriggered: {
            if (win.compact && !win.mobileChatOpen && backend.currentChat !== "") {
                win.lastOpenedChat = ""
                backend.closeChat()
            }
        }
    }
    function closeCompactChat() {
        chatPane.closePopups()
        chatPane.clearPickedLine()
        mobileChatOpen = false
        Qt.inputMethod.hide()
        closeChatDelay.restart()
    }
    function handleAndroidBack() {
        if (chatPane.closePopups())
            return true
        if (chatPane.clearPickedLine())
            return true
        if (contactPane.clearPickedContact())
            return true
        for (const d of [preferencesDialog, accountsDialog, roomSettingsDialog, addContactDialog, joinRoomDialog, aboutDialog]) {
            if (d && d.visible) {
                d.close()
                Qt.inputMethod.hide()
                return true
            }
        }
        if (win.compact && searchPanel.open) {
            searchPanel.open = false
            Qt.inputMethod.hide()
            return true
        }
        if (win.inCompactChat) {
            win.closeCompactChat()
            return true
        }
        return false
    }
    visible: true
    title: accounts.totalUnread > 0 ? "(%1) Omajim".arg(accounts.totalUnread) : "Omajim"

    // The whole window takes the Omarchy theme's palette, as Hype does.
    readonly property var ui: theme.colors
    readonly property int inset: compact ? 12 : 20
    // Under Omarchy's Glassy or Transparent windows the window's surfaces are see-through (glassPanel,
    // glassBackground) and Hyprland blurs the desktop behind them. Each part of
    // the window carries its own glass (the top bar, the sidebar, the
    // conversation, or the backdrop behind signing in), so the window itself
    // stays clear rather than doubling it up.
    color: theme.translucent ? "transparent" : ui.panel
    palette.window: ui.panel
    palette.base: ui.background
    palette.text: ui.foreground
    palette.windowText: ui.foreground
    palette.placeholderText: ui.muted
    palette.button: ui.button
    palette.buttonText: ui.foreground
    palette.highlight: ui.selection
    palette.highlightedText: ui.selectionText
    palette.mid: ui.hover
    palette.light: ui.border
    palette.dark: ui.button
    palette.toolTipBase: ui.panel
    palette.toolTipText: ui.foreground

    // Typing goes to a visible text field, so single-key shortcuts stand down.
    readonly property bool typing: activeFocusItem !== null && activeFocusItem.visible && activeFocusItem.cursorPosition !== undefined

    Settings {
        id: layoutSettings
        location: (Qt.platform.os === "android"
            ? StandardPaths.writableLocation(StandardPaths.AppConfigLocation)
            : StandardPaths.writableLocation(StandardPaths.GenericConfigLocation) + "/omajim") + "/omajim.conf"
        category: "layout"
        property int contactPaneWidth: 300
        property int searchPanelWidth: 320
    }
    readonly property string ownPresence: backend.connectionState === "online" ? backend.status
                                         : backend.connectionState === "connecting" ? "connecting" : "offline"

    function presenceLabel(presence) {
        switch (presence) {
        case "online": return qsTr("Available")
        case "chat": return qsTr("Free to chat")
        case "away": return qsTr("Away")
        case "xa": return qsTr("Not available")
        case "dnd": return qsTr("Busy")
        case "connecting": return qsTr("Connecting…")
        }
        return qsTr("Offline")
    }

    function moveChat(step) {
        const contacts = backend.contacts
        if (contacts.count === 0)
            return
        const row = contacts.rowOf(backend.currentChat)
        const next = row < 0 ? (step > 0 ? 0 : contacts.count - 1)
                             : Math.max(0, Math.min(contacts.count - 1, row + step))
        backend.openChat(contacts.jidAt(next))
    }

    onActiveChanged: accounts.windowActive = active && Qt.application.state === Qt.ApplicationActive
    Component.onCompleted: accounts.windowActive = active && Qt.application.state === Qt.ApplicationActive
    Connections {
        target: Qt.application
        function onStateChanged() {
            accounts.windowActive = win.active && Qt.application.state === Qt.ApplicationActive
        }
    }

    // Closing the window does what the preferences say, as Gajim's
    // action_on_close: to the tray (connected in the background, like other
    // chat apps), minimized, or quit. Ctrl+Q always quits.
    onClosing: close => {
        if (Qt.platform.os === "android" && win.compact && searchPanel.open) {
            close.accepted = false
            searchPanel.open = false
            Qt.inputMethod.hide()
            return
        }
        if (Qt.platform.os === "android" && win.inCompactChat) {
            close.accepted = false
            win.closeCompactChat()
            return
        }
        if (backend.closeAction === "minimize") {
            close.accepted = false
            win.showMinimized()
        } else if (backend.closeAction === "tray" && tray.available && backend.signedIn) {
            close.accepted = false
            win.hide()
        } else {
            win.quit()
        }
    }

    // Qt.quit() asks the window to close first, and closing it only hides
    // it, which calls the quit off; exit() leaves without asking.
    function quit() {
        Qt.exit(0)
    }

    // A notification clicked, of whichever account (it comes up first).
    Connections {
        target: accounts
        function onRaiseRequested() {
            if (win.visibility === Window.Minimized)
                win.showNormal()
            else
                win.show()
            win.raise()
            win.requestActivate()
        }
    }

    // An xmpp: link asks before joining a room or adding someone, with the
    // address (and the room's password) already filled in.
    Connections {
        target: backend
        function onCurrentChatChanged() {
            const chat = backend.currentChat
            if (chat === "") {
                win.lastOpenedChat = ""
                win.mobileChatOpen = false
                return
            }
            if (chat !== win.lastOpenedChat) {
                closeChatDelay.stop()
                win.lastOpenedChat = chat
                win.mobileChatOpen = true
            }
        }
        function onCurrentChatReselected() {
            if (backend.currentChat !== "") {
                closeChatDelay.stop()
                win.lastOpenedChat = backend.currentChat
                chatPane.clearPickedLine()
                win.mobileChatOpen = true
            }
        }
        function onSignedInChanged() {
            if (!backend.signedIn)
                win.mobileChatOpen = false
        }
        function onJoinRoomRequested(jid, password) {
            joinRoomDialog.preset = {jid: jid, password: password}
            joinRoomDialog.open()
        }
        function onAddContactRequested(jid, name) {
            addContactDialog.preset = {jid: jid, name: name}
            addContactDialog.open()
        }
    }

    // ? opens the shortcuts like in Omarchy's other apps, except while
    // typing, where it's a character; F1 and Ctrl+/ work everywhere.
    Shortcut { sequences: ["?", "Shift+?"]; enabled: !win.typing; onActivated: shortcutsOverlay.open() }
    Shortcut { sequences: ["F1", "Ctrl+/"]; context: Qt.ApplicationShortcut; onActivated: shortcutsOverlay.visible ? shortcutsOverlay.close() : shortcutsOverlay.open() }
    Shortcut { sequence: "Ctrl+Q"; context: Qt.ApplicationShortcut; onActivated: win.quit() }
    Shortcut { sequence: "Ctrl+Shift+K"; context: Qt.ApplicationShortcut; enabled: backend.signedIn; onActivated: backend.showAllContacts = !backend.showAllContacts }
    Shortcut { sequences: ["Ctrl+K", "Ctrl+T"]; context: Qt.ApplicationShortcut; enabled: backend.signedIn; onActivated: contactPane.focusSearch() }
    Shortcut { sequence: "Ctrl+G"; context: Qt.ApplicationShortcut; enabled: backend.signedIn; onActivated: searchPanel.toggleShortcut() }
    Shortcut { sequence: "Ctrl+B"; context: Qt.ApplicationShortcut; enabled: backend.signedIn; onActivated: contactPane.setCollapsed(!contactPane.collapsed) }
    // Ctrl+1, Ctrl+2…: the accounts, in the order of their menu.
    Instantiator {
        model: Math.min(9, accounts.list.length)
        delegate: Shortcut {
            required property int index
            sequence: "Ctrl+" + (index + 1)
            context: Qt.ApplicationShortcut
            onActivated: accounts.selectIndex(index)
        }
    }
    Shortcut { sequence: "Ctrl+,"; context: Qt.ApplicationShortcut; onActivated: preferencesDialog.open() }
    Shortcut { sequence: "Ctrl+N"; context: Qt.ApplicationShortcut; enabled: backend.signedIn; onActivated: addContactDialog.open() }
    Shortcut { sequence: "Ctrl+J"; context: Qt.ApplicationShortcut; enabled: backend.signedIn && backend.protocol !== "whatsapp"; onActivated: joinRoomDialog.open() }
    Shortcut {
        sequence: "Ctrl+O"
        context: Qt.ApplicationShortcut
        enabled: backend.signedIn && backend.currentChat !== ""
        onActivated: backend.chooseFileToSend("server")
    }
    Shortcut {
        sequence: "Ctrl+Shift+O"
        context: Qt.ApplicationShortcut
        enabled: backend.signedIn && backend.currentChat !== "" && !backend.currentChatIsRoom && backend.protocol !== "whatsapp"
        onActivated: backend.chooseFileToSend("direct")
    }
    Shortcut { sequence: "Ctrl+W"; context: Qt.ApplicationShortcut; enabled: backend.currentChat !== ""; onActivated: backend.closeConversation(backend.currentChat) }
    Shortcut { sequences: ["Alt+Down", "Ctrl+Tab"]; context: Qt.ApplicationShortcut; enabled: backend.signedIn; onActivated: win.moveChat(1) }
    Shortcut { sequences: ["Alt+Up", "Ctrl+Shift+Tab"]; context: Qt.ApplicationShortcut; enabled: backend.signedIn; onActivated: win.moveChat(-1) }

    // Vi keys, while no field has the cursor (Esc leaves them): j/k and the
    // rest move in the sidebar's list when it has the focus, or else scroll
    // the conversation; h and l go from one to the other.
    readonly property bool viKeys: backend.signedIn && !typing
    // Opening a conversation puts the cursor in its field; from the vi keys
    // the focus stays where it was, to go on through conversations.
    function moveChatKeepingFocus(step) {
        const before = activeFocusItem
        const inList = contactPane.listFocused
        moveChat(step)
        if (inList)
            contactPane.focusList()
        else if (before)
            before.forceActiveFocus()
        else
            chatPane.focusConversation()
    }
    Shortcut { sequence: "J"; enabled: win.viKeys; onActivated: contactPane.listFocused ? contactPane.moveInList(1) : chatPane.scrollLines(1) }
    Shortcut { sequence: "K"; enabled: win.viKeys; onActivated: contactPane.listFocused ? contactPane.moveInList(-1) : chatPane.scrollLines(-1) }
    Shortcut { sequence: "D"; enabled: win.viKeys; onActivated: contactPane.listFocused ? contactPane.moveInList(8) : chatPane.scrollPages(0.5) }
    Shortcut { sequence: "U"; enabled: win.viKeys; onActivated: contactPane.listFocused ? contactPane.moveInList(-8) : chatPane.scrollPages(-0.5) }
    Shortcut { sequence: "G, G"; enabled: win.viKeys; onActivated: contactPane.listFocused ? contactPane.moveInList(-backend.contacts.count) : chatPane.toStart() }
    Shortcut { sequence: "Shift+G"; enabled: win.viKeys; onActivated: contactPane.listFocused ? contactPane.moveInList(backend.contacts.count) : chatPane.toEnd() }
    Shortcut { sequence: "Shift+J"; enabled: win.viKeys; onActivated: win.moveChatKeepingFocus(1) }
    Shortcut { sequence: "Shift+K"; enabled: win.viKeys; onActivated: win.moveChatKeepingFocus(-1) }
    Shortcut { sequence: "H"; enabled: win.viKeys; onActivated: contactPane.focusList() }
    Shortcut {
        sequence: "L"
        enabled: win.viKeys
        onActivated: {
            if (contactPane.listFocused)
                contactPane.openPicked()
            // Opening a conversation puts the cursor in its field; l stays out.
            chatPane.focusConversation()
        }
    }
    Shortcut { sequences: ["I", "A"]; enabled: win.viKeys; onActivated: chatPane.focusComposer() }
    Shortcut { sequence: "/"; enabled: win.viKeys && backend.currentChat !== ""; onActivated: chatPane.openSearch() }
    Shortcut { sequence: "O"; enabled: win.viKeys; onActivated: contactPane.focusSearch() }
    // Over a popup too (the window's own shortcuts wait while one is open):
    // then its buttons get the labels.
    Shortcut { sequence: "F"; context: Qt.ApplicationShortcut; enabled: win.viKeys; onActivated: hintLayer.start() }

    // On the window's root, over the header too, so its buttons get labels.
    HintLayer {
        id: hintLayer
        parent: {
            let item = win.contentItem
            while (item.parent)
                item = item.parent
            return item
        }
    }

    header: ToolBar {
        id: topBar
        visible: !win.inCompactChat
        height: visible ? 60 : 0
        background: Rectangle {
            color: win.ui.glassPanel
            Rectangle {
                x: win.inset
                width: parent.width - 2 * win.inset
                height: 1
                anchors.bottom: parent.bottom
                color: win.ui.border
            }
        }

        Label {
            id: logo
            visible: !(win.compact && backend.signedIn && accounts.list.length > 0)
            anchors.left: parent.left
            anchors.leftMargin: win.inset
            anchors.verticalCenter: parent.verticalCenter
            text: "Omajim"
            font.pixelSize: 22
            font.bold: true
            color: logoHover.hovered ? win.ui.accentHover : win.ui.accent
            Accessible.role: Accessible.Button
            Accessible.name: qsTr("Keyboard shortcuts")
            ToolTip.visible: win.showShortcuts && logoHover.hovered
            ToolTip.delay: 400
            ToolTip.text: qsTr("Keyboard shortcuts (?)")
            HoverHandler { id: logoHover; cursorShape: win.showShortcuts ? Qt.PointingHandCursor : Qt.ArrowCursor }
            TapHandler { enabled: win.showShortcuts; onTapped: shortcutsOverlay.open() }
        }

        // The account on screen, in the middle like Hype's deck title; a
        // click lists them all, each connected on its own. Our status is at
        // the foot of the sidebar.
        RowLayout {
            id: accountSwitcher
            visible: accounts.list.length > 0
            readonly property real desktopRoom: Math.max(0, topBar.width - 2 * (Math.max(actions.width, logo.width) + win.inset + 20))
            readonly property real compactRoom: Math.max(0, (actions.visible ? actions.x - 8 : topBar.width - win.inset) - win.inset)
            readonly property var unreadOthers: accounts.list.filter(a => !a.current && (a.unread || 0) > 0)
            readonly property int othersUnreadTotal: {
                let sum = 0
                for (let i = 0; i < unreadOthers.length; ++i)
                    sum += unreadOthers[i].unread || 0
                return sum
            }
            function protocolTag(proto) {
                return proto === "whatsapp" ? "WhatsApp" : "XMPP"
            }
            function accountDisplay(jid, proto) {
                if (jid === "")
                    return qsTr("New account")
                if (proto === "whatsapp" && jid.endsWith("@s.whatsapp.net"))
                    return "+" + jid.slice(0, jid.indexOf("@"))
                return jid
            }

            anchors.verticalCenter: parent.verticalCenter
            anchors.horizontalCenter: win.compact ? undefined : parent.horizontalCenter
            anchors.left: win.compact ? parent.left : undefined
            anchors.leftMargin: win.compact ? win.inset : 0
            width: Math.min(implicitWidth, win.compact ? compactRoom : desktopRoom)
            spacing: 8

            ItemDelegate {
                id: accountButton
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                implicitHeight: 40
                leftPadding: win.compact ? 4 : 10
                rightPadding: 8
                // The style's own vertical padding would push the row off center.
                topPadding: 0
                bottomPadding: 0
                focusPolicy: Qt.NoFocus
                Accessible.name: qsTr("Accounts")
                onClicked: accountMenu.toggle(accountButton, 0, accountButton.height + 4)
                background: Rectangle {
                    radius: theme.radius
                    color: accountButton.hovered || accountMenu.visible ? win.ui.hover : "transparent"
                }
                contentItem: RowLayout {
                    spacing: 8
                    // Protocol badge matching omapass's vault list tag style.
                    Rectangle {
                        visible: backend.jid !== ""
                        Layout.alignment: Qt.AlignVCenter
                        implicitWidth: activeProtoLabel.implicitWidth + 14
                        implicitHeight: 20
                        radius: Math.min(3, theme.radius)
                        color: "transparent"
                        border.width: 1
                        border.color: win.ui.border
                        Label {
                            id: activeProtoLabel
                            anchors.centerIn: parent
                            text: accountSwitcher.protocolTag(backend.protocol)
                            color: win.ui.muted
                            font.pixelSize: 11
                        }
                    }
                    Label {
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        Layout.alignment: Qt.AlignVCenter
                        elide: Text.ElideRight
                        text: accountSwitcher.accountDisplay(backend.jid, backend.protocol)
                        color: win.ui.foreground
                    }
                    AppIcon {
                        Layout.alignment: Qt.AlignVCenter
                        implicitWidth: 16
                        implicitHeight: 16
                        name: "chevron-down"
                        color: win.ui.muted
                    }
                }

                // A popup, not a Menu: a Menu re-adds the lines of a changed
                // list at its end, below "Add another account".
                Popup {
                    id: accountMenu
                    property double closedAt: 0
                    // As AppMenu's: the press that closed it doesn't reopen it.
                    function toggle(button, x, y) {
                        if (visible)
                            close()
                        else if (Date.now() - closedAt > 300) {
                            accountMenu.x = x
                            accountMenu.y = y
                            open()
                        }
                    }
                    onClosed: closedAt = Date.now()
                    padding: 6
                    margins: 8
                    modal: true
                    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
                    Overlay.modal: Rectangle { color: "transparent" }
                    enter: Transition {
                        ParallelAnimation {
                            NumberAnimation { property: "opacity"; from: 0.0; to: 1.0; duration: 140; easing.type: Easing.OutCubic }
                            NumberAnimation { property: "scale"; from: 0.94; to: 1.0; duration: 140; easing.type: Easing.OutCubic }
                        }
                    }
                    exit: Transition {
                        ParallelAnimation {
                            NumberAnimation { property: "opacity"; from: 1.0; to: 0.0; duration: 100; easing.type: Easing.InCubic }
                            NumberAnimation { property: "scale"; from: 1.0; to: 0.96; duration: 100; easing.type: Easing.InCubic }
                        }
                    }
                    background: Rectangle {
                        color: win.ui.panel
                        border.color: win.ui.border
                        radius: theme.radius
                    }
                    contentItem: ColumnLayout {
                    spacing: 0
                    Repeater {
                        model: accounts.list
                        // Protocol badge, address, unread count and shortcut; a click switches account.
                        ItemDelegate {
                            id: accountItem
                            required property var modelData
                            required property int index
                            Layout.fillWidth: true
                            implicitHeight: 34
                            leftPadding: 10
                            rightPadding: 12
                            topPadding: 0
                            bottomPadding: 0
                            focusPolicy: Qt.NoFocus
                            implicitWidth: leftPadding + accountRow.implicitWidth + rightPadding
                            onClicked: {
                                accountMenu.close()
                                accounts.select(modelData.jid)
                            }
                            background: Rectangle {
                                radius: Math.min(4, theme.radius)
                                color: accountItem.modelData.current ? Qt.alpha(win.ui.accent, 0.15)
                                     : accountItem.hovered ? win.ui.hover : "transparent"
                            }
                            contentItem: RowLayout {
                                id: accountRow
                                spacing: 10
                                Rectangle {
                                    Layout.alignment: Qt.AlignVCenter
                                    implicitWidth: itemProtoLabel.implicitWidth + 14
                                    implicitHeight: 20
                                    radius: Math.min(3, theme.radius)
                                    color: "transparent"
                                    border.width: 1
                                    border.color: accountItem.modelData.current
                                                  ? Qt.alpha(win.ui.accent, 0.55) : win.ui.border
                                    Label {
                                        id: itemProtoLabel
                                        anchors.centerIn: parent
                                        text: accountSwitcher.protocolTag(accountItem.modelData.protocol)
                                        color: accountItem.modelData.current ? win.ui.foreground : win.ui.muted
                                        font.pixelSize: 11
                                    }
                                }
                                Label {
                                    Layout.fillWidth: true
                                    Layout.alignment: Qt.AlignVCenter
                                    text: accountSwitcher.accountDisplay(accountItem.modelData.jid, accountItem.modelData.protocol)
                                    color: accountItem.modelData.enabled ? win.ui.foreground : win.ui.muted
                                    font.pixelSize: 13
                                    font.weight: accountItem.modelData.current ? Font.DemiBold : Font.Normal
                                }
                                Rectangle {
                                    visible: (accountItem.modelData.unread || 0) > 0
                                    Layout.alignment: Qt.AlignVCenter
                                    implicitWidth: Math.max(18, acctUnreadLabel.implicitWidth + 8)
                                    implicitHeight: 18
                                    radius: 9
                                    color: win.ui.accent
                                    Label {
                                        id: acctUnreadLabel
                                        anchors.centerIn: parent
                                        text: accountItem.modelData.unread || 0
                                        color: win.ui.accentText
                                        font.pixelSize: 11
                                        font.weight: Font.DemiBold
                                    }
                                }
                                Label {
                                    visible: accountItem.index < 9
                                    Layout.alignment: Qt.AlignVCenter
                                    text: "Ctrl+" + (accountItem.index + 1)
                                    color: win.ui.muted
                                    font.pixelSize: 12
                                }
                            }
                        }
                    }
                    Rectangle {
                        Layout.fillWidth: true
                        Layout.topMargin: 5
                        Layout.bottomMargin: 5
                        Layout.leftMargin: 6
                        Layout.rightMargin: 6
                        implicitHeight: 1
                        color: win.ui.border
                    }
                    ItemDelegate {
                        id: manageItem
                        Layout.fillWidth: true
                        implicitHeight: 32
                        leftPadding: 12
                        topPadding: 0
                        bottomPadding: 0
                        focusPolicy: Qt.NoFocus
                        onClicked: {
                            accountMenu.close()
                            accountsDialog.open()
                        }
                        background: Rectangle {
                            radius: Math.min(4, theme.radius)
                            color: manageItem.hovered ? win.ui.hover : "transparent"
                        }
                        contentItem: Label {
                            text: qsTr("Manage accounts…")
                            color: win.ui.foreground
                            font.pixelSize: 13
                            verticalAlignment: Text.AlignVCenter
                        }
                    }
                    ItemDelegate {
                        id: addItem
                        Layout.fillWidth: true
                        implicitHeight: 32
                        leftPadding: 12
                        topPadding: 0
                        bottomPadding: 0
                        focusPolicy: Qt.NoFocus
                        enabled: !accounts.adding
                        onClicked: {
                            accountMenu.close()
                            accounts.addAccount()
                        }
                        background: Rectangle {
                            radius: Math.min(4, theme.radius)
                            color: addItem.hovered && addItem.enabled ? win.ui.hover : "transparent"
                        }
                        contentItem: Label {
                            text: qsTr("Add another account…")
                            color: win.ui.foreground
                            opacity: addItem.enabled ? 1 : 0.4
                            font.pixelSize: 13
                            verticalAlignment: Text.AlignVCenter
                        }
                    }
                    }
                }
            }

            // Separate quick-switch pill showing unread messages in OTHER accounts,
            // explicitly labeled so it is never confused with the active account.
            Rectangle {
                id: othersBadge
                visible: accountSwitcher.othersUnreadTotal > 0
                Layout.alignment: Qt.AlignVCenter
                implicitWidth: othersRow.implicitWidth + 14
                implicitHeight: 26
                radius: Math.min(4, theme.radius)
                color: othersMouse.containsMouse ? win.ui.hover : win.ui.button
                border.width: 1
                border.color: othersMouse.containsMouse ? win.ui.accent : win.ui.border

                RowLayout {
                    id: othersRow
                    anchors.centerIn: parent
                    spacing: 6
                    Label {
                        visible: !win.compact
                        text: accountSwitcher.unreadOthers.length === 1
                              ? accountSwitcher.protocolTag(accountSwitcher.unreadOthers[0].protocol)
                              : qsTr("%n accounts", "", accountSwitcher.unreadOthers.length)
                        color: win.ui.muted
                        font.pixelSize: 11
                    }
                    Rectangle {
                        implicitWidth: Math.max(18, othersLabel.implicitWidth + 8)
                        implicitHeight: 18
                        radius: 9
                        color: win.ui.accent
                        Label {
                            id: othersLabel
                            anchors.centerIn: parent
                            text: accountSwitcher.othersUnreadTotal
                            color: win.ui.accentText
                            font.pixelSize: 11
                            font.weight: Font.DemiBold
                        }
                    }
                }
                MouseArea {
                    id: othersMouse
                    anchors.fill: parent
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onClicked: {
                        if (accountSwitcher.unreadOthers.length === 1)
                            accounts.select(accountSwitcher.unreadOthers[0].jid)
                        else
                            accountMenu.toggle(accountButton, 0, accountButton.height + 4)
                    }
                }
                ToolTip.visible: othersMouse.containsMouse
                ToolTip.delay: 250
                ToolTip.text: accountSwitcher.unreadOthers.length === 1
                              ? qsTr("Switch to %1 (%n unread)", "", accountSwitcher.othersUnreadTotal)
                                    .arg(accountSwitcher.protocolTag(accountSwitcher.unreadOthers[0].protocol))
                              : qsTr("%n unread message(s) in other accounts", "", accountSwitcher.othersUnreadTotal)
            }
        }

        RowLayout {
            id: actions
            visible: backend.signedIn
            anchors.right: parent.right
            anchors.rightMargin: win.inset
            anchors.verticalCenter: parent.verticalCenter
            spacing: 6

            IconButton {
                iconName: "search"
                description: qsTr("Search all conversations (Ctrl+G)")
                checked: searchPanel.open
                onClicked: searchPanel.toggleButton()
            }
            IconButton {
                iconName: "user-add"
                description: backend.protocol === "whatsapp" ? qsTr("New WhatsApp chat (Ctrl+N)") : qsTr("Add a contact (Ctrl+N)")
                onClicked: addContactDialog.open()
            }
            // Group chats: joining one, or creating one of ours.
            IconButton {
                id: roomsButton
                visible: backend.protocol !== "whatsapp"
                iconName: "users"
                description: qsTr("Group chats")
                checked: roomsMenu.visible
                onClicked: roomsMenu.toggle(roomsButton, 0, roomsButton.height + 4)

                AppMenu {
                    id: roomsMenu
                    AppMenuItem { text: qsTr("Join a group chat…"); hint: "Ctrl+J"; onTriggered: joinRoomDialog.open() }
                    AppMenuItem {
                        text: qsTr("Create a group chat…")
                        enabled: backend.roomService !== ""
                        onTriggered: roomSettingsDialog.openToCreate()
                    }
                }
            }
            IconButton {
                id: moreButton
                iconName: "more"
                description: qsTr("More")
                checked: moreMenu.visible
                onClicked: moreMenu.toggle(moreButton, 0, moreButton.height + 4)

                AppMenu {
                    id: moreMenu
                    objectName: "moreMenu"
                    AppMenuItem { text: qsTr("Preferences…"); hint: "Ctrl+,"; onTriggered: preferencesDialog.open() }
                    AppMenuItem {
                        visible: Qt.platform.os !== "android" && backend.signedIn
                        height: visible ? implicitHeight : 0
                        text: qsTr("Connect mobile (QR code)…")
                        onTriggered: mobileQrDialog.open()
                    }
                    AppMenuItem {
                        visible: Qt.platform.os !== "android"
                        height: visible ? implicitHeight : 0
                        text: qsTr("Download for Android (QR code)…")
                        onTriggered: downloadQrDialog.open()
                    }
                    AppMenuItem {
                        visible: win.showShortcuts
                        height: visible ? implicitHeight : 0
                        text: qsTr("Keyboard shortcuts")
                        hint: "?"
                        onTriggered: shortcutsOverlay.open()
                    }
                    AppMenuItem {
                        text: qsTr("About…")
                        onTriggered: aboutDialog.open()
                    }
                    AppMenuSeparator {}
                    AppMenuItem { text: qsTr("Quit"); hint: "Ctrl+Q"; destructive: true; onTriggered: win.quit() }
                }
            }
        }
    }

    // Right-to-left languages mirror the window; the Translator sets the
    // application's layout direction.
    Item {
        anchors.fill: parent
        LayoutMirroring.enabled: Qt.application.layoutDirection === Qt.RightToLeft
        LayoutMirroring.childrenInherit: true

        // Under Glassy or Transparent, the glass behind signing in and starting up, where
        // the sidebar and the conversation aren't there to carry it.
        Rectangle {
            anchors.fill: parent
            visible: theme.translucent && !backend.signedIn
            color: win.ui.glassPanel
        }

        ColumnLayout {
            anchors.fill: parent
            spacing: 0

            // A new version on GitHub: a line in the accent, with the button
            // that installs it (or opens its page, for the portable build).
            Rectangle {
                Layout.fillWidth: true
                visible: updater.available
                implicitHeight: updateRow.implicitHeight + 20
                color: Qt.tint(win.ui.panel, Qt.alpha(win.ui.accent, 0.10))

                Rectangle {
                    width: 3
                    height: parent.height
                    color: win.ui.accent
                }

                RowLayout {
                    id: updateRow
                    anchors.fill: parent
                    anchors.leftMargin: win.inset
                    anchors.rightMargin: win.inset - 8
                    spacing: 10

                    Label {
                        Layout.fillWidth: true
                        text: updater.state === "downloading" ? qsTr("Downloading Omajim %1… %2%").arg(updater.latestVersion).arg(Math.round(updater.progress * 100))
                            : updater.state === "installing" ? qsTr("Installing Omajim %1…").arg(updater.latestVersion)
                            : updater.state === "failed" ? qsTr("Omajim %1 couldn't be installed: %2").arg(updater.latestVersion).arg(updater.errorText)
                            : qsTr("Omajim %1 is available.").arg(updater.latestVersion)
                        color: win.ui.foreground
                        wrapMode: Text.Wrap
                    }
                    AppButton {
                        visible: updater.state === "idle" || updater.state === "failed"
                        primary: true
                        text: !updater.canInstall ? qsTr("Download")
                            : updater.state === "failed" ? qsTr("Try again") : qsTr("Update and restart")
                        onClicked: updater.update()
                    }
                    IconButton {
                        visible: updater.state === "idle" || updater.state === "failed"
                        iconName: "close"
                        description: qsTr("Not now")
                        onClicked: updater.dismiss()
                    }
                }
            }

            // What went wrong, in the window: a line in the theme's error
            // color, with the action that fixes it when there is one.
            Rectangle {
                Layout.fillWidth: true
                visible: backend.errorText !== ""
                implicitHeight: bannerRow.implicitHeight + 20
                color: Qt.tint(win.ui.panel, Qt.alpha(win.ui.error, 0.14))

                Rectangle {
                    width: 3
                    height: parent.height
                    color: win.ui.error
                }

                RowLayout {
                    id: bannerRow
                    anchors.fill: parent
                    anchors.leftMargin: win.inset
                    anchors.rightMargin: win.inset - 8
                    spacing: 10

                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 2
                        Label {
                            Layout.fillWidth: true
                            text: backend.errorText
                            color: win.ui.foreground
                            wrapMode: Text.Wrap
                        }
                        Label {
                            Layout.fillWidth: true
                            visible: backend.certificateFingerprint !== ""
                            text: qsTr("SHA-256 fingerprint: %1").arg(backend.certificateFingerprint)
                            color: win.ui.muted
                            font.family: "monospace"
                            font.pixelSize: 11
                            wrapMode: Text.WrapAnywhere
                        }
                    }
                    AppButton {
                        visible: backend.certificateFingerprint !== ""
                        text: qsTr("Stay offline")
                        onClicked: backend.rejectCertificate()
                    }
                    AppButton {
                        visible: backend.certificateFingerprint !== ""
                        primary: true
                        text: qsTr("Trust this certificate")
                        onClicked: backend.trustCertificate()
                    }
                    IconButton {
                        visible: backend.certificateFingerprint === ""
                        iconName: "close"
                        description: qsTr("Dismiss")
                        onClicked: backend.dismissError()
                    }
                }
            }

            BusyIndicator {
                Layout.alignment: Qt.AlignCenter
                Layout.fillHeight: true
                visible: backend.starting
                running: visible
            }

            SignInView {
                Layout.fillWidth: true
                Layout.fillHeight: true
                visible: !backend.starting && !backend.signedIn
            }

            Item {
                id: workspace
                Layout.fillWidth: true
                Layout.fillHeight: true
                visible: backend.signedIn
                clip: true

                // Transições slide suaves no mobile (Contatos ↔ Chat ↔ Busca).
                property real chatSlide: win.inCompactChat ? 1 : 0
                Behavior on chatSlide {
                    enabled: win.compact
                    NumberAnimation { duration: 220; easing.type: Easing.OutCubic }
                }
                property real searchSlide: (win.compact && searchPanel.open) ? 1 : 0
                Behavior on searchSlide {
                    enabled: win.compact
                    NumberAnimation { duration: 220; easing.type: Easing.OutCubic }
                }

                readonly property real desktopSearchW: searchPanel.open
                    ? Math.max(220, Math.min(layoutSettings.searchPanelWidth, workspace.width - (contactPane.collapsed ? 68 : layoutSettings.contactPaneWidth) - 240))
                    : 0
                readonly property real desktopContactW: contactPane.collapsed ? 68
                    : Math.max(200, Math.min(layoutSettings.contactPaneWidth, workspace.width - desktopSearchW - 240))

                ContactPane {
                    id: contactPane
                    visible: win.compact ? (workspace.chatSlide < 1 && workspace.searchSlide < 1) : true
                    enabled: win.compact ? (workspace.chatSlide === 0 && workspace.searchSlide === 0) : true
                    clip: true
                    x: win.compact ? -workspace.chatSlide * workspace.width * 0.25 : 0
                    y: 0
                    width: win.compact ? workspace.width : workspace.desktopContactW
                    height: workspace.height
                    z: 0
                    onAliasRequested: (jid, alias, rosterName) => {
                        aliasDialog.jid = jid
                        aliasDialog.rosterName = rosterName
                        aliasField.text = alias
                        aliasDialog.open()
                    }
                }
                Rectangle {
                    id: leftDivider
                    visible: !win.compact
                    x: contactPane.width
                    y: 0
                    width: 1
                    height: workspace.height
                    color: leftHandle.containsMouse || leftHandle.pressed ? win.ui.accent : win.ui.border
                    z: 2

                    MouseArea {
                        id: leftHandle
                        enabled: !contactPane.collapsed
                        anchors.centerIn: parent
                        width: 9
                        height: parent.height
                        hoverEnabled: true
                        cursorShape: enabled ? Qt.SplitHCursor : Qt.ArrowCursor
                        property real startX: 0
                        property int startWidth: 0
                        onPressed: mouse => {
                            startX = mapToItem(win.contentItem, mouse.x, 0).x
                            startWidth = layoutSettings.contactPaneWidth
                        }
                        onPositionChanged: mouse => {
                            if (!pressed)
                                return
                            const x = mapToItem(win.contentItem, mouse.x, 0).x
                            const rtl = Qt.application.layoutDirection === Qt.RightToLeft
                            const delta = rtl ? (startX - x) : (x - startX)
                            const rightReserved = searchPanel.open ? layoutSettings.searchPanelWidth : 0
                            const maxW = Math.max(200, Math.min(520, win.width - rightReserved - 240))
                            layoutSettings.contactPaneWidth = Math.round(Math.max(200, Math.min(maxW, startWidth + delta)))
                        }
                    }
                }
                ChatPane {
                    id: chatPane
                    onAliasRequested: (jid, alias, rosterName) => {
                        aliasDialog.jid = jid
                        aliasDialog.rosterName = rosterName
                        aliasField.text = alias
                        aliasDialog.open()
                    }
                    visible: win.compact ? (workspace.chatSlide > 0 && workspace.searchSlide < 1) : true
                    enabled: win.compact ? (workspace.chatSlide === 1 && workspace.searchSlide === 0) : true
                    x: win.compact ? (1 - workspace.chatSlide) * workspace.width : (contactPane.width + 1)
                    y: 0
                    width: win.compact ? workspace.width : Math.max(0, workspace.width - contactPane.width - 1 - (searchPanel.open ? workspace.desktopSearchW + 1 : 0))
                    height: workspace.height
                    z: 1
                }
                Rectangle {
                    id: rightDivider
                    visible: searchPanel.open && !win.compact
                    x: chatPane.x + chatPane.width
                    y: 0
                    width: 1
                    height: workspace.height
                    color: rightHandle.containsMouse || rightHandle.pressed ? win.ui.accent : win.ui.border
                    z: 2

                    MouseArea {
                        id: rightHandle
                        anchors.centerIn: parent
                        width: 9
                        height: parent.height
                        hoverEnabled: true
                        cursorShape: Qt.SplitHCursor
                        property real startX: 0
                        property int startWidth: 0
                        onPressed: mouse => {
                            startX = mapToItem(win.contentItem, mouse.x, 0).x
                            startWidth = layoutSettings.searchPanelWidth
                        }
                        onPositionChanged: mouse => {
                            if (!pressed)
                                return
                            const x = mapToItem(win.contentItem, mouse.x, 0).x
                            const rtl = Qt.application.layoutDirection === Qt.RightToLeft
                            const delta = rtl ? (x - startX) : (startX - x)
                            const leftReserved = contactPane.collapsed ? 68 : layoutSettings.contactPaneWidth
                            const maxW = Math.max(220, Math.min(560, win.width - leftReserved - 240))
                            layoutSettings.searchPanelWidth = Math.round(Math.max(220, Math.min(maxW, startWidth + delta)))
                        }
                    }
                }
                SearchPanel {
                    id: searchPanel
                    visible: win.compact ? (workspace.searchSlide > 0) : open
                    x: win.compact ? (1 - workspace.searchSlide) * workspace.width : (workspace.width - workspace.desktopSearchW)
                    y: 0
                    width: win.compact ? workspace.width : workspace.desktopSearchW
                    height: workspace.height
                    z: 3
                    onResultChosen: (peer, messageId, term) => {
                        if (win.compact)
                            searchPanel.open = false
                        backend.openChat(peer)
                        chatPane.jumpToMessage(messageId, term)
                    }
                }
            }
        }

        PreferencesDialog {
            id: preferencesDialog
        }

        RoomSettingsDialog {
            id: roomSettingsDialog
        }

        AccountsDialog {
            id: accountsDialog
        }

        AboutDialog {
            id: aboutDialog
        }

        AppDialog {
            id: mobileQrDialog
            title: qsTr("Connect mobile")
            subtitle: unlocked
                ? qsTr("In Omajim on your phone, tap \"Scan QR\" and type the code below to sign in as %1.").arg(backend.jid)
                : qsTr("Enter the password for %1 to show the QR code.").arg(backend.jid)
            showCancel: false
            acceptText: qsTr("Close")
            acceptOnEnter: false
            property string link: ""
            // Shown beside the QR and never in it: the link is sealed with it.
            property string code: ""
            property bool copied: false
            property bool unlocked: false
            property string authError: ""
            function unlock() {
                if (backend.verifyPassword(qrPasswordField.text)) {
                    unlocked = true
                    authError = ""
                    qrPasswordField.text = ""
                    const login = backend.mobileLogin()
                    link = login.link || ""
                    code = login.code || ""
                } else {
                    authError = qsTr("Incorrect password.")
                    qrPasswordField.selectAll()
                    qrPasswordField.forceActiveFocus()
                }
            }
            onAboutToShow: {
                unlocked = false
                link = ""
                code = ""
                copied = false
                authError = ""
                qrPasswordField.text = ""
                Qt.callLater(() => qrPasswordField.forceActiveFocus())
            }
            onClosed: {
                link = ""
                code = ""
                unlocked = false
                authError = ""
                qrPasswordField.text = ""
            }

            ColumnLayout {
                visible: !mobileQrDialog.unlocked
                Layout.fillWidth: true
                spacing: 8

                AppTextField {
                    id: qrPasswordField
                    Layout.fillWidth: true
                    echoMode: TextInput.Password
                    placeholderText: qsTr("Password")
                    onTextChanged: mobileQrDialog.authError = ""
                    onAccepted: mobileQrDialog.unlock()
                }
                Label {
                    visible: mobileQrDialog.authError !== ""
                    Layout.fillWidth: true
                    text: mobileQrDialog.authError
                    color: win.ui.error
                    font.pixelSize: 12
                    wrapMode: Text.Wrap
                }
                AppButton {
                    Layout.alignment: Qt.AlignRight
                    primary: true
                    text: qsTr("Show QR code")
                    enabled: qrPasswordField.text.length > 0
                    onClicked: mobileQrDialog.unlock()
                }
            }

            Rectangle {
                visible: mobileQrDialog.unlocked && mobileQrDialog.link !== ""
                Layout.alignment: Qt.AlignHCenter
                implicitWidth: 244
                implicitHeight: 244
                radius: Math.max(8, theme.radius)
                color: "white"

                Image {
                    anchors.centerIn: parent
                    width: 220
                    height: 220
                    smooth: false
                    cache: false
                    source: mobileQrDialog.link !== ""
                            ? "image://qr/" + encodeURIComponent(mobileQrDialog.link) : ""
                }
            }
            Label {
                visible: mobileQrDialog.unlocked && mobileQrDialog.link === ""
                Layout.fillWidth: true
                text: qsTr("Sign in with a password first to generate a mobile link. A very long address, password or server may not fit in a QR code.")
                color: win.ui.muted
                wrapMode: Text.Wrap
            }
            Label {
                visible: mobileQrDialog.unlocked && mobileQrDialog.link !== ""
                Layout.fillWidth: true
                text: qsTr("Code to type on the phone:")
                color: win.ui.muted
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
            }
            Label {
                visible: mobileQrDialog.unlocked && mobileQrDialog.link !== ""
                Layout.alignment: Qt.AlignHCenter
                text: mobileQrDialog.code
                color: win.ui.foreground
                font.family: "monospace"
                font.pixelSize: 28
                font.weight: Font.DemiBold
                font.letterSpacing: 2
            }
            Label {
                visible: mobileQrDialog.unlocked && mobileQrDialog.link !== ""
                Layout.fillWidth: true
                text: qsTr("This QR code and code are for your own phone only: together they sign in to your account. To give someone the app, use \"Download for Android\" instead.")
                color: win.ui.muted
                font.pixelSize: 12
                wrapMode: Text.Wrap
            }
            AppButton {
                visible: mobileQrDialog.unlocked && mobileQrDialog.link !== ""
                Layout.alignment: Qt.AlignHCenter
                flat: true
                text: mobileQrDialog.copied ? qsTr("Link copied") : qsTr("Copy login link")
                onClicked: {
                    backend.copyText(mobileQrDialog.link)
                    mobileQrDialog.copied = true
                }
            }
        }

        // Only the APK's address, with nothing of the account: the one to
        // show someone who wants the app.
        AppDialog {
            id: downloadQrDialog
            title: qsTr("Download for Android")
            subtitle: qsTr("Scan with the phone's camera to download Omajim for Android.")
            showCancel: false
            acceptText: qsTr("Close")
            acceptOnEnter: false
            readonly property string link: "https://github.com/higorhgon/omajim/releases/latest/download/omajim-android-arm64.apk"

            // Full width, so the QR sits in the middle: alone in the body,
            // the column would shrink to it and keep it at the left.
            Item {
                Layout.fillWidth: true
                implicitHeight: 244

                Rectangle {
                    anchors.horizontalCenter: parent.horizontalCenter
                    width: 244
                    height: 244
                    radius: Math.max(8, theme.radius)
                    color: "white"

                    Image {
                        anchors.centerIn: parent
                        width: 220
                        height: 220
                        smooth: false
                        source: "image://qr/" + encodeURIComponent(downloadQrDialog.link)
                    }
                }
            }
        }

        AppDialog {
            id: addContactDialog
            objectName: "addContactDialog"
            readonly property bool wa: backend.protocol === "whatsapp"
            title: wa ? qsTr("New WhatsApp chat") : qsTr("Add contact")
            subtitle: wa ? qsTr("Enter the phone number with country code.") : qsTr("They'll be asked to share their status with you.")
            acceptText: wa ? qsTr("Open chat") : qsTr("Add")
            acceptEnabled: wa ? newJid.text.replace(/\D/g, "").length >= 8 : newJid.text.indexOf("@") > 0
            // Filled in by an xmpp: link, for the next opening only.
            property var preset: ({})
            onOpened: {
                newJid.text = preset.jid || ""
                newName.text = preset.name || ""
                preset = {}
                if (newJid.text === "" || wa)
                    newJid.forceActiveFocus()
                else
                    newName.forceActiveFocus()
            }
            onAccepted: {
                if (wa)
                    backend.openWhatsAppPhone(newJid.text)
                else
                    backend.addContact(newJid.text, newName.text)
            }

            AppTextField {
                id: newJid
                Layout.fillWidth: true
                placeholderText: addContactDialog.wa ? qsTr("Phone (+55 19 99999-9999)") : qsTr("Address (name@server)")
                inputMethodHints: addContactDialog.wa ? Qt.ImhDialableCharactersOnly : (Qt.ImhEmailCharactersOnly | Qt.ImhNoAutoUppercase)
                onAccepted: addContactDialog.accept()
            }
            AppTextField {
                id: newName
                visible: !addContactDialog.wa
                Layout.fillWidth: true
                placeholderText: qsTr("Name (optional)")
                onAccepted: addContactDialog.accept()
            }
        }

        AppDialog {
            id: joinRoomDialog
            title: qsTr("Join a group chat")
            subtitle: qsTr("The room is saved on your server, so it comes back on your other devices and next time.")
            acceptText: qsTr("Join")
            acceptEnabled: roomJid.text.indexOf("@") > 0
            property var preset: ({})
            onOpened: {
                roomJid.text = preset.jid || ""
                roomNick.text = ""
                roomPassword.text = preset.password || ""
                preset = {}
                if (roomJid.text === "")
                    roomJid.forceActiveFocus()
                else
                    roomNick.forceActiveFocus()
            }
            onAccepted: backend.joinRoom(roomJid.text, roomNick.text, roomPassword.text)

            AppTextField {
                id: roomJid
                Layout.fillWidth: true
                placeholderText: qsTr("Room address (room@server)")
                inputMethodHints: Qt.ImhEmailCharactersOnly | Qt.ImhNoAutoUppercase
                onAccepted: joinRoomDialog.accept()
            }
            AppTextField {
                id: roomNick
                Layout.fillWidth: true
                placeholderText: qsTr("Nickname (optional)")
                onAccepted: joinRoomDialog.accept()
            }
            AppTextField {
                id: roomPassword
                Layout.fillWidth: true
                placeholderText: qsTr("Room password (optional)")
                echoMode: TextInput.Password
                onAccepted: joinRoomDialog.accept()
            }
        }

        // A name for a contact on this computer only, like the Python
        // Omajim's local nickname; the roster keeps its own.
        AppDialog {
            id: aliasDialog
            property string jid
            property string rosterName
            title: qsTr("Nickname for %1").arg(rosterName)
            subtitle: qsTr("Only on this computer: the name on your server, %1, stays as it is.").arg(rosterName)
            acceptText: qsTr("Save")
            onOpened: {
                aliasField.forceActiveFocus()
                aliasField.selectAll()
            }
            onAccepted: backend.setAlias(jid, aliasField.text)

            AppTextField {
                id: aliasField
                Layout.fillWidth: true
                placeholderText: qsTr("Leave empty to use %1").arg(aliasDialog.rosterName)
                onAccepted: aliasDialog.accept()
            }
        }

        ShortcutsOverlay {
            id: shortcutsOverlay
            objectName: "shortcutsOverlay"
        }
    }
}
