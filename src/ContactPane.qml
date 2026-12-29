import QtQml
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtCore

// The sidebar: a search field, requests and invitations waiting for an
// answer, then rooms and people. Collapsed, as in ZapFast, only the open
// conversations' pictures, and the button to bring it back.
Rectangle {
    id: pane

    readonly property var ui: theme.colors
    readonly property bool collapsed: backend.sidebarCollapsed
    // The Contacts tab, if it was on, comes back with the whole sidebar.
    property bool browsedBefore: false
    signal aliasRequested(string jid, string alias, string rosterName)
    // A search lists every contact and room; otherwise only the open
    // conversations show.
    readonly property bool searching: (search.text + search.preeditText).trim() !== ""
    // Contato selecionado no mobile via toque longo (barra contextual estilo WhatsApp).
    property var pickedContact: null
    property bool suppressNextClick: false
    function clearPickedContact() {
        if (pickedContact === null)
            return false
        pickedContact = null
        return true
    }
    Timer {
        id: contactHoldTimer
        interval: 380
        property var target: null
        onTriggered: {
            if (!target || list.moving)
                return
            Qt.inputMethod.hide()
            pane.suppressNextClick = true
            pane.pickedContact = target
            target = null
        }
    }
    color: ui.glassPanel

    // The sidebar's search field belongs to the window while the filter belongs
    // to each account's ContactModel, so switching accounts keeps them in sync.
    Connections {
        target: accounts
        function onCurrentChanged() {
            pane.clearPickedContact()
            search.syncFromModel()
        }
    }

    // The roster's groups folded away, kept in omajim.conf across starts.
    Settings {
        id: groupState
        location: StandardPaths.writableLocation(StandardPaths.GenericConfigLocation) + "/omajim/omajim.conf"
        category: "contactList"
        // As JSON: an INI list of one comes back as a plain string.
        property string collapsedGroups: "[]"
        readonly property var collapsed: {
            try { return JSON.parse(collapsedGroups) } catch (e) { return [] }
        }
        function toggle(group) {
            const list = collapsed.slice()
            const at = list.indexOf(group)
            if (at >= 0)
                list.splice(at, 1)
            else
                list.push(group)
            collapsedGroups = JSON.stringify(list)
        }
    }

    function sectionName(group) {
        return group === "#rooms" ? qsTr("Group chats") : group === "" ? qsTr("No group") : group
    }

    function editNickname() {
        nicknameField.text = backend.ownNickname
        nicknameDialog.open()
    }

    function editStatus() {
        statusDialog.open()
    }

    function focusSearch() {
        setCollapsed(false)
        search.forceActiveFocus()
        search.selectAll()
    }

    // Vi keys (Main.qml): h comes to the list, on the open conversation,
    // j/k move in it and l opens the one picked.
    readonly property bool listFocused: list.activeFocus
    function focusList() {
        setCollapsed(false)
        const row = backend.contacts.rowOf(backend.currentChat)
        if (row >= 0)
            list.currentIndex = row
        else if (list.currentIndex < 0)
            list.currentIndex = 0
        list.forceActiveFocus()
    }
    function moveInList(step) {
        if (list.count > 0)
            list.currentIndex = Math.max(0, Math.min(list.count - 1, list.currentIndex + step))
    }
    function openPicked() {
        if (list.currentIndex >= 0)
            backend.openChat(backend.contacts.jidAt(list.currentIndex))
    }

    // Collapsed, it lists the conversations, whatever was searched or
    // browsed.
    function setCollapsed(collapsed) {
        if (collapsed === pane.collapsed)
            return
        if (collapsed) {
            search.text = ""
            backend.contacts.filter = ""
            browsedBefore = backend.showAllContacts
            backend.showAllContacts = false
        }
        backend.sidebarCollapsed = collapsed
        if (!collapsed && browsedBefore)
            backend.showAllContacts = true
    }

    // Our own picture at the foot of the sidebar, as in ZapFast; a click
    // sets our status, or changes our picture or nickname. Expanded, our name and status beside it,
    // like Discord's user panel; the full address in the tooltip.
    component OwnAvatar: ItemDelegate {
        id: own
        property bool compact: false

        Layout.fillWidth: true
        implicitHeight: 52
        leftPadding: compact ? 0 : 20
        rightPadding: compact ? 0 : 18
        // The style's own vertical padding would push the row off center.
        topPadding: 0
        bottomPadding: 0
        focusPolicy: Qt.NoFocus
        Accessible.name: qsTr("Your avatar")
        // Above it; expanded, its right edge under the arrow's.
        onClicked: avatarMenu.toggle(own, own.compact ? 0 : own.width - avatarMenu.implicitWidth - 8,
                                     -avatarMenu.implicitHeight - 4)

        readonly property bool lit: own.hovered || avatarMenu.visible
        // Inset and rounded, like the line above it, not edge to edge.
        background: Rectangle {
            anchors.fill: parent
            anchors.leftMargin: own.compact ? 10 : 8
            anchors.rightMargin: own.compact ? 10 : 8
            radius: Math.min(6, theme.radius)
            color: own.lit ? pane.ui.hover : "transparent"
        }
        contentItem: RowLayout {
            spacing: 12
            ContactAvatar {
                Layout.alignment: own.compact ? Qt.AlignCenter : Qt.AlignVCenter
                Layout.fillWidth: own.compact
                implicitWidth: 34
                implicitHeight: 34
                Layout.maximumWidth: 34
                jid: backend.jid
                name: backend.jid
                source: backend.ownAvatar
                presence: win.ownPresence
                ringColor: own.lit ? pane.ui.hover : pane.ui.panel
            }
            ColumnLayout {
                visible: !own.compact
                Layout.fillWidth: true
                Layout.alignment: Qt.AlignVCenter
                spacing: 1
                Label {
                    Layout.fillWidth: true
                    text: backend.ownNickname !== "" ? backend.ownNickname : backend.jid.split("@")[0]
                    color: pane.ui.foreground
                    font.weight: Font.DemiBold
                    elide: Text.ElideRight
                }
                // A custom status shows its message.
                Label {
                    Layout.fillWidth: true
                    text: win.ownPresence === backend.status && backend.statusMessage !== ""
                          ? backend.statusMessage : win.presenceLabel(win.ownPresence)
                    color: pane.ui.muted
                    font.pixelSize: 12
                    elide: Text.ElideRight
                }
            }
            // It opens a menu above it.
            AppIcon {
                visible: !own.compact
                Layout.alignment: Qt.AlignVCenter
                implicitWidth: 16
                implicitHeight: 16
                name: "chevron-up"
                color: own.lit ? pane.ui.foreground : pane.ui.muted
            }
        }
        // Collapsed, beside the column like the conversations' names.
        ToolTip {
            visible: own.hovered && !avatarMenu.visible
            delay: 600
            text: backend.jid
            x: own.compact ? own.width + 4 : (own.width - width) / 2
            y: own.compact ? (own.height - height) / 2 : -height - 4
        }

        AppMenu {
            id: avatarMenu
            hasChecks: true
            // The menu sorts its items again as the statuses' Repeater fills
            // it, so the custom ones come in only once it's whole.
            Component.onCompleted: customStatuses.active = true
            function customIndex() {
                for (let i = 0; i < count; ++i)
                    if (itemAt(i) === customStatusItem)
                        return i
                return count
            }
            Repeater {
                model: ["online", "chat", "away", "xa", "dnd", "offline"]
                delegate: AppMenuItem {
                    required property string modelData
                    text: win.presenceLabel(modelData)
                    presence: modelData
                    checkable: true
                    checked: backend.status === modelData && backend.statusMessage === ""
                    onTriggered: accounts.setStatus(modelData)
                }
            }
            AppMenuSeparator {}
            // The custom statuses kept, after the line, above "Custom status…".
            Instantiator {
                id: customStatuses
                active: false
                model: backend.customStatuses
                delegate: AppMenuItem {
                    required property var modelData
                    readonly property string message: modelData.message
                    text: message.length > 40 ? message.slice(0, 39) + "…" : message
                    presence: modelData.status
                    checkable: true
                    checked: backend.status === modelData.status && backend.statusMessage === message
                    onTriggered: accounts.setStatus(modelData.status, message)
                }
                onObjectAdded: (index, object) => avatarMenu.insertItem(avatarMenu.customIndex(), object)
                onObjectRemoved: (index, object) => avatarMenu.removeItem(object)
            }
            AppMenuItem {
                id: customStatusItem
                text: qsTr("Custom status…")
                enabled: backend.signedIn
                onTriggered: pane.editStatus()
            }
            AppMenuSeparator {}
            AppMenuItem {
                text: qsTr("Change nickname…")
                enabled: backend.connectionState === "online"
                onTriggered: pane.editNickname()
            }
            AppMenuSeparator {}
            AppMenuItem {
                text: qsTr("Change avatar…")
                enabled: backend.connectionState === "online"
                onTriggered: backend.chooseAvatar()
            }
            AppMenuItem {
                text: qsTr("Remove avatar")
                enabled: backend.connectionState === "online" && backend.ownAvatar !== ""
                destructive: true
                onTriggered: backend.removeAvatar()
            }
        }
    }

    // A pending question (a contact request or a room invitation), as a
    // card with its two answers.
    component RequestCard: Rectangle {
        id: card
        property string message
        property string detail
        property string acceptText
        signal accept()
        signal decline()

        Layout.fillWidth: true
        Layout.leftMargin: 12
        Layout.rightMargin: 12
        implicitHeight: cardColumn.implicitHeight + 24
        radius: theme.radius
        color: pane.ui.background
        border.color: pane.ui.border

        ColumnLayout {
            id: cardColumn
            anchors.fill: parent
            anchors.margins: 12
            spacing: 6
            Label {
                Layout.fillWidth: true
                text: card.message
                color: pane.ui.foreground
                wrapMode: Text.WrapAtWordBoundaryOrAnywhere
            }
            Label {
                Layout.fillWidth: true
                visible: text !== ""
                text: card.detail
                color: pane.ui.muted
                font.pixelSize: 12
                wrapMode: Text.Wrap
            }
            RowLayout {
                Layout.topMargin: 4
                spacing: 8
                Item { Layout.fillWidth: true }
                AppButton {
                    flat: true
                    implicitHeight: 32
                    text: qsTr("Decline")
                    onClicked: card.decline()
                }
                AppButton {
                    primary: true
                    implicitHeight: 32
                    text: card.acceptText
                    onClicked: card.accept()
                }
            }
        }
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.topMargin: 12
        spacing: 10
        visible: !pane.collapsed

        // Barra contextual no topo ao segurar um contato no mobile (estilo WhatsApp).
        Rectangle {
            id: contactActionBar
            visible: pane.pickedContact !== null
            Layout.fillWidth: true
            Layout.leftMargin: 12
            Layout.rightMargin: 12
            implicitHeight: 44
            radius: Math.min(6, theme.radius)
            color: Qt.tint(pane.ui.panel, Qt.alpha(pane.ui.accent, 0.16))
            border.color: Qt.alpha(pane.ui.accent, 0.4)

            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 4
                anchors.rightMargin: 4
                spacing: 4

                IconButton {
                    implicitWidth: 36
                    implicitHeight: 36
                    iconName: "chevron-left"
                    description: qsTr("Cancel")
                    onClicked: pane.clearPickedContact()
                }
                Label {
                    Layout.fillWidth: true
                    text: pane.pickedContact ? pane.pickedContact.name : ""
                    color: pane.ui.foreground
                    font.pixelSize: 14
                    font.weight: Font.DemiBold
                    elide: Text.ElideRight
                }
                IconButton {
                    implicitWidth: 36
                    implicitHeight: 36
                    iconName: "edit"
                    description: qsTr("Set a nickname…")
                    onClicked: {
                        const c = pane.pickedContact
                        pane.clearPickedContact()
                        if (c)
                            pane.aliasRequested(c.jid, c.alias, c.rosterName)
                    }
                }
                IconButton {
                    visible: !pane.searching
                    implicitWidth: 36
                    implicitHeight: 36
                    iconName: "close"
                    description: qsTr("Close conversation")
                    onClicked: {
                        const c = pane.pickedContact
                        pane.clearPickedContact()
                        if (c)
                            backend.closeConversation(c.jid)
                    }
                }
                IconButton {
                    visible: pane.pickedContact !== null && pane.pickedContact.isRoom
                    implicitWidth: 36
                    implicitHeight: 36
                    iconName: "logout"
                    ink: pane.ui.error
                    description: pane.pickedContact ? qsTr("Leave %1").arg(pane.pickedContact.name) : ""
                    onClicked: {
                        const c = pane.pickedContact
                        pane.clearPickedContact()
                        if (c)
                            backend.leaveRoom(c.jid)
                    }
                }
            }
        }

        // Em paisagem no celular, busca e abas ficam lado a lado (50%/50%)
        // para liberar espaço vertical para a lista.
        GridLayout {
            visible: pane.pickedContact === null
            Layout.fillWidth: true
            Layout.leftMargin: 12
            Layout.rightMargin: 12
            readonly property bool horizontal: win.compact && pane.width > pane.height
            columns: horizontal ? 2 : 1
            columnSpacing: 10
            rowSpacing: 10

            RowLayout {
                Layout.fillWidth: true
                Layout.preferredWidth: 0
                spacing: 6

                AppTextField {
                    id: search
                    objectName: "searchField"
                    Layout.fillWidth: true
                    Layout.preferredWidth: 0
                    implicitHeight: 36
                    leftPadding: 34
                    rightPadding: displayText !== "" ? 34 : 12
                    placeholderText: qsTr("Search contacts")
                    inputMethodHints: Qt.platform.os === "android" ? Qt.ImhNoPredictiveText : Qt.ImhNone
                    property bool syncingFilter: false
                    function syncFromModel() {
                        filterDelay.stop()
                        syncingFilter = true
                        if (preeditText !== "")
                            Qt.inputMethod.reset()
                        const current = accounts.current
                        text = current ? current.contacts.filter : ""
                        syncingFilter = false
                    }
                    function scheduleFilter() {
                        if (syncingFilter)
                            return
                        const value = text + preeditText
                        if (Qt.platform.os !== "android" || value.trim() === "") {
                            filterDelay.stop()
                            backend.contacts.filter = value
                        } else {
                            filterDelay.restart()
                        }
                    }
                    Component.onCompleted: syncFromModel()
                    Timer {
                        id: filterDelay
                        interval: 30
                        onTriggered: backend.contacts.filter = search.text + search.preeditText
                    }
                    onTextChanged: scheduleFilter()
                    onPreeditTextChanged: scheduleFilter()
                    Keys.onDownPressed: {
                        list.forceActiveFocus()
                        list.currentIndex = 0
                    }
                    // Esc clears the search; empty, it leaves the field for the list.
                    Keys.onEscapePressed: {
                        if (text !== "")
                            text = ""
                        else
                            pane.focusList()
                    }
                    function looksLikePhone(raw) {
                        if (backend.protocol !== "whatsapp")
                            return false
                        const s = raw.trim()
                        if (!/^[+\d\s\-()]+$/.test(s))
                            return false
                        return s.replace(/\D/g, "").length >= 8
                    }
                    // Enter opens the first match on desktop; on mobile it just dismisses
                    // the keyboard so the user can pick from the filtered list.
                    onAccepted: {
                        if (Qt.platform.os === "android") {
                            Qt.inputMethod.hide()
                            search.focus = false
                            return
                        }
                        if (backend.contacts.count > 0)
                            backend.openChat(backend.contacts.jidAt(0))
                        else if (looksLikePhone(text))
                            backend.openWhatsAppPhone(text)
                        else if (/^[^@\s]+@[^@\s]+$/.test(text.trim()))
                            backend.openChat(text.trim())
                        else
                            return
                        text = ""
                    }

                    AppIcon {
                        x: 10
                        anchors.verticalCenter: parent.verticalCenter
                        width: 16
                        height: 16
                        name: "search"
                        color: pane.ui.muted
                    }
                    // The search cleared at a click, as in ZapFast.
                    IconButton {
                        visible: search.text !== "" || search.preeditText !== ""
                        anchors.right: parent.right
                        anchors.rightMargin: 4
                        anchors.verticalCenter: parent.verticalCenter
                        implicitWidth: 28
                        implicitHeight: 28
                        focusPolicy: Qt.NoFocus
                        iconName: "close"
                        description: qsTr("Clear the search (Esc)")
                        onClicked: {
                            search.text = ""
                            backend.contacts.filter = ""
                            search.forceActiveFocus()
                        }
                    }
                }

                IconButton {
                    visible: !win.compact
                    Layout.alignment: Qt.AlignVCenter
                    implicitWidth: 36
                    implicitHeight: 36
                    focusPolicy: Qt.NoFocus
                    framed: true
                    frameColor: pane.ui.background
                    iconName: "sidebar"
                    description: qsTr("Hide the sidebar (Ctrl+B)")
                    onClicked: pane.setCollapsed(true)
                }
            }

            // Conversations | Contacts: what the list shows while nothing is
            // searched. Arrows and Alt+Up/Down move within it.
            Rectangle {
                id: modeSwitch
                Layout.fillWidth: true
                Layout.preferredWidth: 0
                implicitHeight: parent.horizontal ? 36 : 32
                radius: Math.min(4, theme.radius)
                color: pane.ui.background
                border.color: pane.ui.border

                Row {
                    anchors.fill: parent
                    anchors.margins: 3
                    Repeater {
                        model: [{label: qsTr("Conversations"), all: false}, {label: qsTr("Contacts"), all: true}]
                        delegate: Rectangle {
                            id: segment
                            required property var modelData
                            readonly property bool active: backend.showAllContacts === modelData.all
                            width: (modeSwitch.width - 6) / 2
                            height: parent.height
                            radius: Math.min(3, theme.radius)
                            color: active ? pane.ui.selection : segmentHover.hovered ? pane.ui.hover : "transparent"
                            Label {
                                anchors.centerIn: parent
                                text: segment.modelData.label
                                font.pixelSize: 13
                                font.weight: segment.active ? Font.DemiBold : Font.Normal
                                color: segment.active ? pane.ui.selectionText : pane.ui.muted
                            }
                            HoverHandler { id: segmentHover; cursorShape: Qt.PointingHandCursor }
                            TapHandler { onTapped: backend.showAllContacts = segment.modelData.all }
                            Accessible.role: Accessible.RadioButton
                            Accessible.name: segment.modelData.label
                            Accessible.checked: segment.active
                        }
                    }
                }
                ToolTip.visible: switchHover.hovered
                ToolTip.delay: 600
                ToolTip.text: qsTr("Ctrl+Shift+K switches")
                HoverHandler { id: switchHover }
            }
        }
        // The whole roster hides who's offline unless asked, as Pidgin does.
        AppCheckBox {
            visible: backend.showAllContacts && !pane.searching && !backend.sidebarCollapsed && backend.protocol !== "whatsapp"
            Layout.leftMargin: 6
            Layout.topMargin: -4
            Layout.bottomMargin: -6
            text: qsTr("Show offline")
            font.pixelSize: 12
            focusPolicy: Qt.NoFocus
            checked: backend.contacts.showOffline
            onToggled: backend.contacts.showOffline = checked
        }

        Repeater {
            model: backend.subscriptionRequests
            delegate: RequestCard {
                required property string modelData
                message: qsTr("%1 wants to add you as a contact.").arg(modelData)
                acceptText: qsTr("Accept")
                onAccept: backend.acceptRequest(modelData)
                onDecline: backend.refuseRequest(modelData)
            }
        }

        Repeater {
            model: backend.invitations
            delegate: RequestCard {
                required property var modelData
                required property int index
                message: qsTr("%1 invites you to %2").arg(modelData.from).arg(modelData.room)
                detail: modelData.reason
                acceptText: qsTr("Join")
                onAccept: backend.acceptInvitation(index)
                onDecline: backend.declineInvitation(index)
            }
        }

        AppButton {
            visible: pane.searching && backend.contacts.count === 0 && search.looksLikePhone(search.text)
            Layout.fillWidth: true
            Layout.leftMargin: 12
            Layout.rightMargin: 12
            primary: true
            text: qsTr("Start chat with %1").arg(search.text.trim())
            onClicked: {
                backend.openWhatsAppPhone(search.text)
                search.text = ""
            }
        }

        // WhatsApp's Archived: a row that opens the archived conversations
        // in place of the others, and leads back from them.
        ItemDelegate {
            id: archivedRow
            objectName: "archivedRow"
            readonly property bool inside: backend.contacts.showArchived
            visible: backend.protocol === "whatsapp" && !backend.showAllContacts && !pane.searching
                     && !backend.sidebarCollapsed && (inside || backend.contacts.archivedCount > 0)
            Layout.fillWidth: true
            implicitHeight: 44
            leftPadding: 20
            rightPadding: 16
            focusPolicy: Qt.NoFocus
            onClicked: backend.contacts.showArchived = !inside
            background: Rectangle {
                color: archivedRow.hovered ? pane.ui.hover : "transparent"
            }
            contentItem: RowLayout {
                spacing: 12
                AppIcon {
                    implicitWidth: 18
                    implicitHeight: 18
                    name: archivedRow.inside ? "chevron-left" : "archive"
                    color: pane.ui.muted
                }
                Label {
                    Layout.fillWidth: true
                    text: qsTr("Archived")
                    color: pane.ui.foreground
                    font.weight: archivedRow.inside ? Font.DemiBold : Font.Normal
                    elide: Text.ElideRight
                }
                // How many have something unread, as WhatsApp counts them;
                // or how many there are.
                Label {
                    visible: !archivedRow.inside
                    text: backend.contacts.archivedUnread > 0 ? backend.contacts.archivedUnread : backend.contacts.archivedCount
                    color: backend.contacts.archivedUnread > 0 ? pane.ui.accent : pane.ui.muted
                    font.pixelSize: 12
                    font.weight: backend.contacts.archivedUnread > 0 ? Font.DemiBold : Font.Normal
                }
            }
            Accessible.name: archivedRow.inside ? qsTr("Back from the archived conversations") : qsTr("Archived")
        }

        ListView {
            id: list
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            model: backend.contacts
            keyNavigationEnabled: true
            // The list follows the current row at once; by default it glides
            // there at 400 px/s, slow from one end to the other.
            highlightMoveDuration: 0
            reuseItems: true
            cacheBuffer: Qt.platform.os === "android" ? 800 : 1200
            pixelAligned: true
            boundsBehavior: Qt.platform.os === "android" ? Flickable.DragAndOvershootBounds : Flickable.StopAtBounds
            flickDeceleration: Qt.platform.os === "android" ? 1000 : 1500
            maximumFlickVelocity: Qt.platform.os === "android" ? 8000 : 2500
            ScrollBar.vertical: ScrollBar { interactive: Qt.platform.os !== "android" }
            SmoothWheel { view: list }

            Keys.onReturnPressed: backend.openChat(backend.contacts.jidAt(currentIndex))

            section.property: backend.contacts.browsing && !pane.searching && backend.protocol !== "whatsapp" ? "group" : ""
            section.criteria: ViewSection.FullString
            // A click on a group's name folds its people away, or back.
            section.delegate: ItemDelegate {
                id: header
                required property string section
                readonly property bool folded: groupState.collapsed.indexOf(section) >= 0
                width: ListView.view.width
                leftPadding: 20
                rightPadding: 16
                topPadding: 14
                bottomPadding: 6
                focusPolicy: Qt.NoFocus
                onClicked: groupState.toggle(section)
                background: Item {}
                contentItem: RowLayout {
                    spacing: 6
                    Label {
                        Layout.fillWidth: true
                        text: pane.sectionName(header.section).toUpperCase()
                        font.pixelSize: 11
                        font.letterSpacing: 1
                        color: header.hovered ? pane.ui.foreground : pane.ui.accent
                        elide: Text.ElideRight
                    }
                    AppIcon {
                        implicitWidth: 14
                        implicitHeight: 14
                        name: header.folded ? "chevron-right" : "chevron-down"
                        color: header.hovered ? pane.ui.foreground : pane.ui.muted
                    }
                }
            }

            delegate: ItemDelegate {
                id: row
                required property int index
                required property string jid
                required property string name
                required property string presence
                required property string statusText
                required property int unread
                required property bool muted
                required property string avatar
                required property bool isRoom
                required property var lastActivity
                required property string lastMessage
                required property bool lastOutgoing
                required property string alias
                required property string rosterName
                required property string group
                required property string draft
                required property bool pinned
                required property bool archived
                // Left written in a conversation other than the open one.
                readonly property bool showsDraft: !pane.searching && draft !== "" && !selected
                function displayAddress(raw) {
                    if (backend.protocol === "whatsapp" && raw.endsWith("@s.whatsapp.net"))
                        return "+" + raw.slice(0, raw.indexOf("@"))
                    return raw
                }
                Component.onCompleted: if (backend.protocol === "whatsapp" && avatar === "") backend.requestAvatar(jid)
                onJidChanged: if (backend.protocol === "whatsapp" && avatar === "") backend.requestAvatar(jid)

                readonly property bool selected: !win.compact && jid === backend.currentChat
                readonly property bool picked: pane.pickedContact !== null && pane.pickedContact.jid === jid
                // In a folded group, while the whole roster is shown.
                readonly property bool folded: backend.contacts.browsing && !pane.searching
                                               && groupState.collapsed.indexOf(group) >= 0
                visible: !folded
                readonly property bool focusedRow: Qt.platform.os !== "android" && list.activeFocus && ListView.isCurrentItem
                readonly property color ink: selected ? pane.ui.selectionText : pane.ui.foreground

                width: ListView.view.width
                height: folded ? 0 : 56
                // Taking focus would end browsing before the click opens the chat.
                focusPolicy: Qt.NoFocus
                leftPadding: 20
                rightPadding: 16
                topPadding: 0
                bottomPadding: 0
                onDownChanged: {
                    if (Qt.platform.os !== "android")
                        return
                    if (down && !list.moving) {
                        contactHoldTimer.target = {
                            jid: row.jid,
                            name: row.name,
                            alias: row.alias,
                            rosterName: row.rosterName,
                            isRoom: row.isRoom
                        }
                        contactHoldTimer.restart()
                    } else if (!down && contactHoldTimer.target && contactHoldTimer.target.jid === row.jid) {
                        contactHoldTimer.stop()
                        contactHoldTimer.target = null
                    }
                }
                onClicked: {
                    if (pane.suppressNextClick) {
                        pane.suppressNextClick = false
                        return
                    }
                    if (pane.pickedContact !== null) {
                        pane.clearPickedContact()
                        return
                    }
                    backend.openChat(jid)
                    search.text = ""
                }
                onPressAndHold: {
                    if (Qt.platform.os !== "android")
                        contactMenu.openFor(row)
                }

                scale: (Qt.platform.os === "android" && row.down) ? 0.985 : 1.0
                Behavior on scale {
                    enabled: Qt.platform.os === "android"
                    NumberAnimation { duration: 120; easing.type: Easing.OutCubic }
                }

                background: Rectangle {
                    color: row.picked ? Qt.alpha(pane.ui.accent, 0.22)
                         : (Qt.platform.os === "android" && row.down) ? Qt.alpha(pane.ui.accent, 0.12)
                         : row.selected ? pane.ui.selection
                         : row.hovered || row.focusedRow ? pane.ui.hover : "transparent"
                    Behavior on color {
                        enabled: Qt.platform.os === "android"
                        ColorAnimation { duration: 120 }
                    }
                }

                TapHandler {
                    enabled: Qt.platform.os !== "android"
                    acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
                    acceptedButtons: Qt.RightButton
                    onTapped: contactMenu.openFor(row)
                }

                contentItem: RowLayout {
                    spacing: 12
                    ContactAvatar {
                        jid: row.jid
                        name: row.name
                        source: row.avatar
                        presence: backend.protocol === "whatsapp"
                                  ? (row.presence === "online" ? "online" : "")
                                  : row.presence
                        isRoom: row.isRoom
                        // The ring takes the row's color, so the dot stands apart.
                        ringColor: row.background.color.a > 0 ? row.background.color : pane.ui.panel
                    }
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 1
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 8
                            Label {
                                Layout.fillWidth: true
                                text: row.name
                                color: row.ink
                                elide: Text.ElideRight
                                font.weight: row.unread > 0 ? Font.DemiBold : Font.Normal
                            }
                            // When the newest line was written: the time
                            // today, the date before.
                            Label {
                                visible: !pane.searching && text !== ""
                                text: {
                                    translator.language
                                    backend.dateFormat
                                    const stamp = row.lastActivity
                                    if (!stamp || isNaN(stamp.getTime()) || row.lastMessage === "")
                                        return ""
                                    return new Date().toDateString() === stamp.toDateString()
                                           ? stamp.toLocaleTimeString(Qt.locale(), Locale.ShortFormat)
                                           : backend.dateText(stamp)
                                }
                                color: row.selected ? row.ink : pane.ui.muted
                                opacity: row.selected ? 0.75 : 1
                                font.pixelSize: 11
                            }
                            // Pinned on WhatsApp, as there: on top, with a pin.
                            AppIcon {
                                visible: row.pinned && !pane.searching && !backend.contacts.browsing
                                implicitWidth: 13
                                implicitHeight: 13
                                name: "pushpin"
                                color: row.selected ? row.ink : pane.ui.muted
                                Accessible.name: qsTr("Pinned")
                            }
                        }
                        // The newest line in the list of conversations; the
                        // status or address while searching.
                        Label {
                            Layout.fillWidth: true
                            textFormat: row.showsDraft ? Text.StyledText : Text.PlainText
                            text: row.showsDraft
                                  ? "<font color=\"" + pane.ui.accent + "\">" + qsTr("Draft:") + "</font> "
                                    + row.draft.replace(/&/g, "&amp;").replace(/</g, "&lt;").replace(/>/g, "&gt;")
                                  : !pane.searching && !(backend.contacts.browsing && backend.protocol === "whatsapp") && row.lastMessage !== ""
                                  ? (row.lastOutgoing ? qsTr("You: %1").arg(row.lastMessage) : row.lastMessage)
                                  : [pane.searching && row.group !== "" && row.group !== "#rooms" ? row.group : "",
                                     row.statusText !== "" ? row.statusText : row.displayAddress(row.jid)].filter(part => part !== "").join(" · ")
                            color: row.selected ? row.ink : pane.ui.muted
                            opacity: row.selected ? 0.75 : 1
                            font.pixelSize: 12
                            maximumLineCount: 1
                            elide: Text.ElideRight
                        }
                    }
                    Rectangle {
                        visible: row.unread > 0
                        implicitWidth: Math.max(20, unreadLabel.implicitWidth + 10)
                        implicitHeight: 20
                        radius: 10
                        color: row.muted ? Qt.alpha(pane.ui.muted, 0.35) : pane.ui.accent
                        Label {
                            id: unreadLabel
                            anchors.centerIn: parent
                            text: translator.language, row.unread.toLocaleString(Qt.locale(), 'f', 0)
                            color: row.muted ? pane.ui.foreground : pane.ui.accentText
                            font.pixelSize: 11
                            font.weight: Font.DemiBold
                        }
                    }
                }
            }

            Label {
                anchors.centerIn: parent
                width: parent.width - 40
                visible: list.count === 0
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
                color: pane.ui.muted
                text: /^[^@\s]+@[^@\s]+$/.test(search.text.trim()) ? qsTr("Enter starts a conversation with %1.").arg(search.text.trim())
                    : search.text !== "" ? qsTr("No contact matches “%1”.").arg(search.text)
                    : backend.showAllContacts && !backend.contacts.showOffline ? qsTr("Nobody is online right now.")
                    : backend.showAllContacts ? qsTr("No contacts yet. Ctrl+N adds one.")
                    : qsTr("No open conversations. Search for a contact to start one (Ctrl+K).")
            }
        }

        Rectangle {
            Layout.fillWidth: true
            Layout.leftMargin: 12
            Layout.rightMargin: 12
            Layout.preferredHeight: 1
            color: pane.ui.border
        }
        // As much room above as below (the column's spacing is 10).
        OwnAvatar {
            Layout.topMargin: -2
            Layout.bottomMargin: 8
        }
    }

    // Collapsed: the open conversations as pictures, the one shown marked
    // at the edge, as in ZapFast.
    ColumnLayout {
        anchors.fill: parent
        anchors.topMargin: 12
        spacing: 8
        visible: pane.collapsed

        IconButton {
            Layout.alignment: Qt.AlignHCenter
            framed: true
            frameColor: pane.ui.background
            iconName: "sidebar"
            description: qsTr("Show the sidebar (Ctrl+B)")
            onClicked: pane.setCollapsed(false)
        }
        Rectangle {
            Layout.alignment: Qt.AlignHCenter
            Layout.preferredWidth: 32
            Layout.preferredHeight: 1
            color: pane.ui.border
        }

        AppButton {
            visible: pane.searching && backend.contacts.count === 0 && search.looksLikePhone(search.text)
            Layout.fillWidth: true
            Layout.leftMargin: 12
            Layout.rightMargin: 12
            primary: true
            text: qsTr("Start chat with %1").arg(search.text.trim())
            onClicked: {
                backend.openWhatsAppPhone(search.text)
                search.text = ""
            }
        }

        ListView {
            id: rail
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            spacing: 4
            model: pane.collapsed ? backend.contacts : null
            boundsBehavior: Flickable.StopAtBounds
            SmoothWheel { view: rail }

            delegate: Item {
                id: railItem
                required property string jid
                required property string name
                required property string presence
                required property int unread
                required property bool muted
                required property string avatar
                required property bool isRoom
                readonly property bool selected: jid === backend.currentChat
                readonly property bool picked: pane.pickedContact !== null && pane.pickedContact.jid === jid

                width: ListView.view.width
                height: 48

                Rectangle {
                    visible: railItem.selected
                    width: 3
                    height: 26
                    radius: 1.5
                    anchors.verticalCenter: parent.verticalCenter
                    color: pane.ui.accent
                }
                Rectangle {
                    anchors.centerIn: parent
                    width: 46
                    height: 46
                    radius: Math.min(8, theme.radius)
                    color: railItem.selected ? pane.ui.selection : railHover.hovered ? pane.ui.hover : "transparent"
                }
                ContactAvatar {
                    anchors.centerIn: parent
                    implicitWidth: 38
                    implicitHeight: 38
                    jid: railItem.jid
                    name: railItem.name
                    source: railItem.avatar
                    presence: railItem.presence
                    isRoom: railItem.isRoom
                    ringColor: railItem.selected ? pane.ui.selection : railHover.hovered ? pane.ui.hover : pane.ui.panel
                }
                // New lines waiting, over the picture's corner.
                Rectangle {
                    visible: railItem.unread > 0 && !railItem.muted
                    x: parent.width / 2 + 8
                    y: 2
                    implicitWidth: Math.max(18, railUnread.implicitWidth + 8)
                    implicitHeight: 18
                    radius: 9
                    color: pane.ui.accent
                    border.color: pane.ui.panel
                    Label {
                        id: railUnread
                        anchors.centerIn: parent
                        text: translator.language, railItem.unread.toLocaleString(Qt.locale(), 'f', 0)
                        color: pane.ui.accentText
                        font.pixelSize: 10
                        font.weight: Font.DemiBold
                    }
                }

                HoverHandler { id: railHover; cursorShape: Qt.PointingHandCursor }
                // The name beside the column, not over the next picture.
                ToolTip {
                    visible: railHover.hovered
                    delay: 300
                    text: railItem.name
                    x: railItem.width + 4
                    y: (railItem.height - height) / 2
                }
                TapHandler { onTapped: backend.openChat(railItem.jid) }
            }
        }

        Rectangle {
            Layout.alignment: Qt.AlignHCenter
            Layout.preferredWidth: 32
            Layout.preferredHeight: 1
            color: pane.ui.border
        }
        // As much room above as below (the column's spacing is 8).
        OwnAvatar {
            compact: true
            Layout.bottomMargin: 8
        }
    }

    // Um único menu compartilhado para todas as linhas de contatos/conversas,
    // evitando instanciar um Popup + itens por delegado durante o scroll.
    AppMenu {
        id: contactMenu
        property string targetJid: ""
        property string targetName: ""
        property string targetAlias: ""
        property string targetRosterName: ""
        property bool targetIsRoom: false
        property bool targetSelected: false
        property bool targetPinned: false
        property bool targetArchived: false
        // Pinning and archiving are WhatsApp's, for its conversations.
        readonly property bool whatsAppChat: backend.protocol === "whatsapp" && !pane.searching
                                             && !backend.contacts.browsing

        function openFor(rowItem) {
            targetJid = rowItem.jid
            targetName = rowItem.name
            targetAlias = rowItem.alias
            targetRosterName = rowItem.rosterName
            targetIsRoom = rowItem.isRoom
            targetSelected = rowItem.selected
            targetPinned = rowItem.pinned
            targetArchived = rowItem.archived
            popup()
        }

        AppMenuItem {
            text: qsTr("Set a nickname…")
            onTriggered: pane.aliasRequested(contactMenu.targetJid, contactMenu.targetAlias, contactMenu.targetRosterName)
        }
        AppMenuItem {
            visible: contactMenu.whatsAppChat && !contactMenu.targetArchived
            height: visible ? implicitHeight : 0
            text: contactMenu.targetPinned ? qsTr("Unpin") : qsTr("Pin")
            onTriggered: backend.setChatPinned(contactMenu.targetJid, !contactMenu.targetPinned)
        }
        AppMenuItem {
            visible: contactMenu.whatsAppChat
            height: visible ? implicitHeight : 0
            text: contactMenu.targetArchived ? qsTr("Unarchive") : qsTr("Archive")
            onTriggered: backend.setChatArchived(contactMenu.targetJid, !contactMenu.targetArchived)
        }
        // No moving people between groups: here they're the
        // company's departments, set on the server.
        AppMenuItem {
            visible: !pane.searching
            height: visible ? implicitHeight : 0
            text: qsTr("Close conversation")
            hint: contactMenu.targetSelected ? "Ctrl+W" : ""
            onTriggered: backend.closeConversation(contactMenu.targetJid)
        }
        // Contacts aren't removed from here: in a company the
        // list is everyone's, not one person's to trim.
        AppMenuItem {
            visible: contactMenu.targetIsRoom
            height: visible ? implicitHeight : 0
            text: qsTr("Leave %1").arg(contactMenu.targetName)
            destructive: true
            onTriggered: backend.leaveRoom(contactMenu.targetJid)
        }
    }

    StatusDialog {
        id: statusDialog
    }

    AppDialog {
        id: nicknameDialog
        title: qsTr("Your nickname")
        subtitle: qsTr("How contacts see you when they haven't named you themselves.")
        acceptText: qsTr("Save")
        onAboutToShow: nicknameField.forceActiveFocus()
        onAccepted: backend.setNickname(nicknameField.text)

        AppTextField {
            id: nicknameField
            Layout.fillWidth: true
            placeholderText: backend.jid.split("@")[0]
            onAccepted: nicknameDialog.accept()
        }
    }
}
