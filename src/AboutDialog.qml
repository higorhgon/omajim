import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Who made Omajim, what it stands on, and its updates: a few facts as label
// and value, the credits under them, and the links as links, not buttons.
AppDialog {
    id: dialog

    title: qsTr("About Omajim")
    subtitle: qsTr("Version %1").arg(updater.currentVersion)
    showCancel: false
    acceptText: qsTr("Close")

    readonly property string sourceUrl: "https://github.com/higorhgon/omajim"

    // What the credits name, with where to find each (no link where there
    // is no public page to send to).
    readonly property var credits: [
        { name: "QXmpp", url: "https://github.com/qxmpp-project/qxmpp", role: qsTr("XMPP protocol") },
        { name: "Qt", url: "https://www.qt.io", role: qsTr("interface and toolkit") },
        { name: qsTr("Hype, Omacut and Monologue"), url: "", role: qsTr("look, theme and translations, by David Heinemeier Hansson") },
        { name: "Lucide", url: "https://lucide.dev", role: qsTr("icons") },
        { name: "ZXing", url: "https://github.com/zxing/zxing", role: qsTr("QR code reader on Android") },
        { name: "Pidgin", url: "https://pidgin.im", role: qsTr("text smileys") },
        { name: "Unicode CLDR", url: "https://cldr.unicode.org", role: qsTr("emoji names") }
    ]

    function link(url, text) {
        return url === "" ? text : "<a href=\"" + url + "\">" + text + "</a>"
    }

    // A heading over a group: bigger and bolder than the lines under it,
    // in the text's own color (Preferences, with many groups, uses small
    // capitals instead; here there are only one or two).
    component Section: Label {
        Layout.fillWidth: true
        Layout.topMargin: 12
        font.pixelSize: 15
        font.weight: Font.DemiBold
        color: dialog.ui.foreground
    }
    // A name in the left column.
    component Key: Label {
        Layout.alignment: Qt.AlignTop
        color: dialog.ui.muted
        font.pixelSize: 13
    }
    // Text that may hold links: they open in the browser, with the hand
    // over them.
    component LinkText: Label {
        Layout.fillWidth: true
        textFormat: Text.StyledText
        linkColor: dialog.ui.accent
        color: dialog.ui.foreground
        font.pixelSize: 13
        wrapMode: Text.Wrap
        onLinkActivated: url => Qt.openUrlExternally(url)
        HoverHandler {
            cursorShape: parent.hoveredLink !== "" ? Qt.PointingHandCursor : Qt.ArrowCursor
        }
    }

    // Scrolls when the window is too short (a phone held sideways), so
    // Close stays in reach.
    Flickable {
        Layout.fillWidth: true
        Layout.preferredHeight: Math.min(contentHeight, (dialog.parent ? dialog.parent.height : 720) - (dialog.compact ? 156 : 196))
        contentHeight: about.implicitHeight
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: ScrollBar {}

        ColumnLayout {
            id: about
            width: parent.width
            spacing: 8

            Label {
                Layout.fillWidth: true
                text: qsTr("XMPP chat client for desktop and Android.")
                color: dialog.ui.foreground
                wrapMode: Text.Wrap
            }

            GridLayout {
                Layout.fillWidth: true
                Layout.topMargin: 8
                columns: 2
                columnSpacing: 16
                rowSpacing: 6

                Key { text: qsTr("Developed by") }
                LinkText { text: "Higor Henrique Prata Gonçalves" }

                Key { text: qsTr("Based on") }
                LinkText { text: dialog.link("https://gajim.org", "Gajim") }

                Key { text: qsTr("License") }
                LinkText { text: dialog.link(dialog.sourceUrl + "/blob/main/LICENSE", "MIT") }

                Key { text: qsTr("Source code") }
                LinkText { text: dialog.link(dialog.sourceUrl, "github.com/higorhgon/omajim") }
            }

            Section { text: qsTr("Credits") }
            // One line each: the name (a link where there's a page) and,
            // muted, what it gives Omajim.
            Repeater {
                model: dialog.credits
                delegate: LinkText {
                    required property var modelData
                    text: dialog.link(modelData.url, modelData.name)
                        + "<font color=\"" + dialog.ui.muted + "\"> — " + modelData.role + "</font>"
                }
            }

            // Only where Omajim updates itself; a package comes from pacman.
            Section {
                visible: updater.supported
                text: qsTr("Updates")
            }
            GridLayout {
                visible: updater.supported
                Layout.fillWidth: true
                columns: dialog.compact ? 1 : 2
                columnSpacing: 10
                rowSpacing: 8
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
                    Layout.fillWidth: dialog.compact
                    enabled: !parent.busy
                    text: !parent.found ? qsTr("Check for updates")
                        : !updater.canInstall ? qsTr("Download")
                        : updater.state === "failed" ? qsTr("Try again") : qsTr("Update and restart")
                    onClicked: parent.found ? updater.update() : updater.checkNow()
                }
            }
        }
    }
}
