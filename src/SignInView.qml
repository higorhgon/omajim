import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Signing in, as a card in the middle of the window, laid out like Hype's
// dialogs: a title, a muted line, the fields, and the accent action. Also
// for adding another account, which starts empty and can be called off.
Item {
    id: view

    readonly property var ui: theme.colors
    // An account Omajim already knows, back without its saved password (it
    // isn't kept, or the keyring had none): only the password is asked for.
    // "Other details" opens the whole form.
    property bool showDetails: false
    readonly property bool passwordOnly: !accounts.adding && backend.jid !== "" && backend.protocol !== "whatsapp" && !showDetails
    property string chosenProtocol: "xmpp"
    property bool pairByPhone: false
    readonly property bool whatsappMode: !passwordOnly && pendingLink === "" && chosenProtocol === "whatsapp"
    // A login link from the computer (scanned, opened or pasted), waiting
    // for the code shown beside its QR, without which it can't be read.
    property string pendingLink: ""
    property bool openingLink: false

    function takeLink(uri) {
        if (!backend.isLoginLink(uri)) {
            backend.signInWithLink(uri, "")
            return
        }
        pendingLink = uri.trim()
        codeField.text = ""
        Qt.callLater(() => codeField.forceActiveFocus())
    }
    function openLink() {
        if (codeField.text.trim() === "" || openingLink)
            return
        // The key takes a moment to derive: the button says so first.
        openingLink = true
        openLinkTimer.start()
    }
    Timer {
        id: openLinkTimer
        interval: 60
        onTriggered: {
            const ok = backend.signInWithLink(view.pendingLink, codeField.text)
            view.openingLink = false
            if (ok) {
                view.pendingLink = ""
                codeField.text = ""
            } else {
                codeField.selectAll()
                codeField.forceActiveFocus()
            }
        }
    }

    function submit() {
        if (!signInButton.enabled)
            return
        // Only the password asked for: the account's own address and server,
        // whatever the hidden fields hold.
        backend.signIn(passwordOnly ? backend.jid : jidField.text, passwordField.text,
                       passwordOnly ? backend.host : serverField.text, rememberBox.checked)
        passwordField.text = ""
        // As the account had it; a new one keeps it.
        rememberBox.checked = backend.jid === "" || backend.savePassword
    }

    // The account in use, or nothing for a new one.
    function fill() {
        showDetails = false
        pendingLink = ""
        chosenProtocol = backend.protocol === "whatsapp" ? "whatsapp" : "xmpp"
        pairByPhone = false
        jidField.text = backend.jid
        serverField.text = backend.host
        passwordField.text = ""
        phoneField.text = ""
        // As the account had it: someone who doesn't keep the password
        // isn't asked to again by a box already ticked.
        rememberBox.checked = backend.jid === "" || backend.savePassword
        if (chosenProtocol === "xmpp") {
            if (jidField.text === "")
                jidField.forceActiveFocus()
            else
                passwordField.forceActiveFocus()
        }
    }

    onVisibleChanged: if (visible) fill()
    // Shown from the start (Omajim opening on an account without its saved
    // password), it never becomes visible, so it fills itself here too.
    Component.onCompleted: if (visible) fill()
    Connections {
        target: backend
        function onSignedInChanged() { if (view.visible) view.fill() }
    }
    Connections {
        target: accounts
        function onAddingChanged() { if (view.visible) view.fill() }
        function onCurrentChanged() { if (view.visible) view.fill() }
    }
    Connections {
        target: qrScanner
        function onScanned(data) {
            if (view.visible)
                view.takeLink(data)
        }
    }

    Flickable {
        id: flick
        anchors.fill: parent
        clip: true
        contentWidth: width
        contentHeight: Math.max(height, card.height + 32)
        boundsBehavior: Flickable.StopAtBounds

        Rectangle {
            id: card
            x: Math.round((flick.width - width) / 2)
            y: Math.round(Math.max(16, (flick.height - height) / 2))
            width: Math.min(420, flick.width - 32)
            height: form.implicitHeight + 48
            radius: theme.radius
            color: view.ui.panel
            border.color: view.ui.border

        ColumnLayout {
            id: form
            anchors.fill: parent
            anchors.margins: 24
            spacing: 18

            ColumnLayout {
                Layout.fillWidth: true
                spacing: 6
                Label {
                    text: view.pendingLink !== "" ? qsTr("Code from the computer")
                        : accounts.adding ? qsTr("Add an account")
                        : view.passwordOnly ? qsTr("Enter your password") : qsTr("Sign in")
                    color: view.ui.foreground
                    font.pixelSize: 20
                    font.weight: Font.DemiBold
                }
                Label {
                    Layout.fillWidth: true
                    text: view.pendingLink !== "" ? qsTr("Type the code shown next to the QR code on the computer.")
                        : view.whatsappMode ? qsTr("Link your WhatsApp account as a companion device.")
                        : accounts.adding ? qsTr("Sign in to another account. To switch accounts, click your address at the top of the window.")
                        : view.passwordOnly ? qsTr("To sign in as %1.").arg(backend.jid)
                        : qsTr("Sign in to your XMPP or WhatsApp account.")
                    color: view.ui.muted
                    font.pixelSize: 14
                    wrapMode: Text.Wrap
                }
            }

            AppSegmented {
                visible: !view.passwordOnly && view.pendingLink === "" && backend.whatsappAvailable
                Layout.fillWidth: true
                value: view.chosenProtocol
                options: [
                    { label: "XMPP", value: "xmpp" },
                    { label: "WhatsApp", value: "whatsapp" }
                ]
                onPicked: next => {
                    view.chosenProtocol = next
                    if (next === "whatsapp") {
                        view.pairByPhone = false
                        backend.startWhatsAppPairing()
                    } else {
                        backend.cancelWhatsAppPairing()
                        jidField.forceActiveFocus()
                    }
                }
            }

            AppTextField {
                id: codeField
                visible: view.pendingLink !== ""
                Layout.fillWidth: true
                placeholderText: "ABCD-EFGH"
                font.capitalization: Font.AllUppercase
                inputMethodHints: Qt.ImhNoPredictiveText | Qt.ImhPreferUppercase | Qt.ImhNoAutoUppercase
                onAccepted: view.openLink()
            }
            RowLayout {
                visible: view.pendingLink !== ""
                Layout.fillWidth: true
                Item { Layout.fillWidth: true }
                AppButton {
                    text: qsTr("Cancel")
                    enabled: !view.openingLink
                    onClicked: {
                        view.pendingLink = ""
                        codeField.text = ""
                    }
                }
                AppButton {
                    primary: true
                    text: view.openingLink ? qsTr("Checking…") : qsTr("Sign in")
                    enabled: codeField.text.trim() !== "" && !view.openingLink
                    onClicked: view.openLink()
                }
            }

            ColumnLayout {
                visible: view.pendingLink === "" && !view.whatsappMode
                Layout.fillWidth: true
                spacing: 10
                AppTextField {
                    id: jidField
                    visible: !view.passwordOnly
                    Layout.fillWidth: true
                    placeholderText: qsTr("Address (name@server)")
                    inputMethodHints: Qt.ImhEmailCharactersOnly | Qt.ImhNoAutoUppercase
                    onTextChanged: {
                        const uri = text.trim()
                        if (uri.toLowerCase().startsWith("omajim://login?")) {
                            text = ""
                            view.takeLink(uri)
                        }
                    }
                    onAccepted: passwordField.forceActiveFocus()
                }
                AppTextField {
                    id: passwordField
                    Layout.fillWidth: true
                    placeholderText: qsTr("Password")
                    echoMode: TextInput.Password
                    onAccepted: view.submit()
                }
                AppTextField {
                    id: serverField
                    visible: !view.passwordOnly
                    Layout.fillWidth: true
                    placeholderText: qsTr("Server (optional, host:port)")
                    inputMethodHints: Qt.ImhNoAutoUppercase
                    onAccepted: view.submit()
                }
                AppCheckBox {
                    id: rememberBox
                    Layout.leftMargin: -6
                    checked: true
                    text: qsTr("Remember the password in the keyring")
                }
            }

            RowLayout {
                visible: view.pendingLink === "" && !view.whatsappMode
                Layout.fillWidth: true
                AppButton {
                    visible: qrScanner.available && !view.passwordOnly
                    text: qsTr("Scan QR")
                    onClicked: qrScanner.scan()
                }
                AppButton {
                    visible: view.passwordOnly
                    text: qsTr("Other details")
                    onClicked: {
                        view.showDetails = true
                        jidField.forceActiveFocus()
                    }
                }
                Item { Layout.fillWidth: true }
                AppButton {
                    visible: accounts.adding
                    text: qsTr("Cancel")
                    onClicked: accounts.cancelAdding()
                }
                AppButton {
                    id: signInButton
                    primary: true
                    text: qsTr("Sign in")
                    enabled: (view.passwordOnly || jidField.text.indexOf("@") > 0) && passwordField.text !== ""
                    onClicked: view.submit()
                }
            }

            // WhatsApp companion pairing (QR code or 8-character phone code).
            ColumnLayout {
                visible: view.whatsappMode
                Layout.fillWidth: true
                spacing: 14

                Rectangle {
                    visible: !view.pairByPhone
                    Layout.alignment: Qt.AlignHCenter
                    width: 240
                    height: 240
                    radius: Math.min(8, theme.radius)
                    color: "#ffffff"
                    border.color: view.ui.border

                    Image {
                        anchors.fill: parent
                        anchors.margins: 10
                        visible: backend.pairingQr !== ""
                        source: backend.pairingQr !== "" ? "image://qr/" + encodeURIComponent(backend.pairingQr) : ""
                        fillMode: Image.PreserveAspectFit
                        smooth: false
                        cache: false
                    }
                    Label {
                        anchors.centerIn: parent
                        width: parent.width - 24
                        visible: backend.pairingQr === ""
                        text: backend.pairingStatus === "connecting"
                              ? qsTr("Connecting to WhatsApp…")
                              : qsTr("Waiting for QR code…")
                        color: "#333333"
                        horizontalAlignment: Text.AlignHCenter
                        wrapMode: Text.Wrap
                        font.pixelSize: 13
                    }
                }

                Label {
                    visible: !view.pairByPhone
                    Layout.fillWidth: true
                    text: qsTr("On your phone, open WhatsApp → Settings → Linked devices → Link a device, and scan the QR code.")
                    color: view.ui.muted
                    font.pixelSize: 13
                    wrapMode: Text.Wrap
                }

                ColumnLayout {
                    visible: view.pairByPhone
                    Layout.fillWidth: true
                    spacing: 10

                    AppTextField {
                        id: phoneField
                        Layout.fillWidth: true
                        placeholderText: qsTr("Phone with country code (e.g. +55 11 99999-9999)")
                        inputMethodHints: Qt.ImhDialableCharactersOnly
                        onAccepted: backend.requestWhatsAppPairCode(phoneField.text)
                    }

                    Rectangle {
                        visible: backend.pairingCode !== ""
                        Layout.fillWidth: true
                        implicitHeight: 64
                        radius: Math.min(6, theme.radius)
                        color: view.ui.background
                        border.color: view.ui.border
                        Label {
                            anchors.centerIn: parent
                            text: backend.pairingCode
                            color: view.ui.foreground
                            font.pixelSize: 26
                            font.weight: Font.Bold
                            font.letterSpacing: 4
                        }
                    }

                    Label {
                        Layout.fillWidth: true
                        text: backend.pairingCode !== ""
                              ? qsTr("Enter this code on your phone in WhatsApp → Linked devices → Link with phone number.")
                              : qsTr("Enter your WhatsApp phone number including country code to receive an 8-character code.")
                        color: view.ui.muted
                        font.pixelSize: 13
                        wrapMode: Text.Wrap
                    }
                }

                RowLayout {
                    Layout.fillWidth: true
                    spacing: 8
                    AppButton {
                        text: view.pairByPhone ? qsTr("Use QR code") : qsTr("Link with phone number")
                        onClicked: {
                            view.pairByPhone = !view.pairByPhone
                            if (view.pairByPhone)
                                phoneField.forceActiveFocus()
                        }
                    }
                    Item { Layout.fillWidth: true }
                    AppButton {
                        visible: accounts.adding
                        text: qsTr("Cancel")
                        onClicked: {
                            backend.cancelWhatsAppPairing()
                            accounts.cancelAdding()
                        }
                    }
                    AppButton {
                        visible: view.pairByPhone
                        primary: true
                        text: qsTr("Get code")
                        enabled: phoneField.text.trim().length >= 8
                        onClicked: backend.requestWhatsAppPairCode(phoneField.text)
                    }
                }
            }
        }
    }
    }
}
