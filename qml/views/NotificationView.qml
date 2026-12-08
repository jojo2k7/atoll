// SPDX-FileCopyrightText: 2026 The Atoll contributors
// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import Atoll

/**
 * A single notification, morphed into. The island mirrors what the real
 * notification daemon received, so this is a second, glanceable surface rather
 * than a replacement popup.
 */
Item {
    id: view

    property var notification: ({})

    readonly property bool critical: (notification.urgency ?? 1) >= 2
    readonly property string image: notification.image ?? ""
    readonly property bool hasProgress: (notification.progress ?? -1) >= 0

    /** The window to ask keyboard focus for when replying. */
    property var keyboardWindow: null
    property bool replying: false

    /**
     * The app's own buttons, minus the default (that is a click on the
     * notification) and the reply (that has a box of its own).
     */
    readonly property var buttons: {
        const flat = notification.actions ?? []
        const out = []
        for (let i = 0; i + 1 < flat.length; i += 2) {
            if (flat[i] !== "default" && flat[i] !== "inline-reply" && flat[i + 1].length > 0) {
                out.push({ key: flat[i], label: flat[i + 1] })
            }
        }
        return out.slice(0, 3)
    }
    readonly property bool canReply: notification.canReply ?? false
    readonly property bool hasExtras: !App.lock.locked && (buttons.length > 0 || canReply)

    signal dismissRequested()
    /** Keep it on screen: the user is busy with it. */
    signal holdRequested()

    function startReply() {
        replying = true
        holdRequested()
        if (keyboardWindow) App.shell.setKeyboardFocus(keyboardWindow, true)
        replyField.forceActiveFocus()
    }

    function sendReply() {
        if (replyField.text.trim().length === 0) return
        App.notifications.reply(notification.uid ?? 0, replyField.text)
        dismissRequested()
    }

    Component.onDestruction: if (replying && keyboardWindow && !App.ai.engaged) App.shell.setKeyboardFocus(keyboardWindow, false)

    implicitHeight: 74 + (hasExtras ? extras.height + 2 : 0)
    implicitWidth: Math.min(Cfg.maxWidth,
                            Math.max(320, layout.implicitWidth + Math.max(34, Theme.edgeInset * 2)))

    Row {
        id: layout
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.leftMargin: Math.max(15, Theme.edgeInset)
        anchors.rightMargin: Math.max(15, Theme.edgeInset)
        anchors.top: parent.top
        anchors.topMargin: 17
        spacing: 12

        Item {
            width: 40
            height: 40
            anchors.verticalCenter: parent.verticalCenter

            AlbumArt {
                anchors.fill: parent
                visible: view.image.length > 0
                source: view.image
                cornerRadius: 10
            }

            Rectangle {
                anchors.fill: parent
                visible: view.image.length === 0
                radius: 10
                color: Qt.rgba(1, 1, 1, 0.08)

                IconImage {
                    anchors.centerIn: parent
                    width: 22
                    height: 22
                    names: [view.notification.appIcon ?? "",
                            view.notification.desktopEntry ?? "",
                            "dialog-information"]
                }
            }

            Rectangle {
                visible: view.critical
                anchors.right: parent.right
                anchors.top: parent.top
                anchors.margins: -2
                width: 10
                height: 10
                radius: 5
                color: Theme.critical
                border.width: 2
                border.color: Theme.background
            }
        }

        Column {
            width: Math.min(320, Math.max(180, summary.implicitWidth, body.implicitWidth))
            anchors.verticalCenter: parent.verticalCenter
            spacing: 2

            Text {
                id: appLabel
                width: parent.width
                text: view.notification.appName ?? ""
                visible: text.length > 0
                color: view.critical ? Theme.critical : Theme.accent
                font.family: Theme.fontFamily
                font.pixelSize: Theme.size(10)
                font.weight: Font.DemiBold
                font.capitalization: Font.AllUppercase
                font.letterSpacing: 0.6
                elide: Text.ElideRight
                maximumLineCount: 1
            }

            Text {
                id: summary
                width: parent.width
                text: view.notification.summary ?? ""
                color: Theme.foreground
                font.family: Theme.fontFamily
                font.pixelSize: Theme.size(13)
                font.weight: Font.DemiBold
                elide: Text.ElideRight
                maximumLineCount: 1
            }

            Text {
                id: body
                width: parent.width
                text: (view.notification.body ?? "").replace(/<[^>]*>/g, "")
                visible: text.length > 0 && !view.hasProgress
                color: Theme.muted
                font.family: Theme.fontFamily
                font.pixelSize: Theme.size(11)
                wrapMode: Text.WordWrap
                elide: Text.ElideRight
                maximumLineCount: Cfg.notifications.maxBodyLines ?? 2
            }

            LevelBar {
                visible: view.hasProgress
                width: parent.width
                height: 5
                value: (view.notification.progress ?? 0) / 100
                fillColor: Theme.accent
            }
        }
    }

    MouseArea {
        anchors.fill: parent
        acceptedButtons: Qt.LeftButton | Qt.MiddleButton
        cursorShape: Qt.PointingHandCursor
        onClicked: mouse => {
            if (mouse.button === Qt.MiddleButton) {
                App.notifications.close(view.notification.uid ?? 0)
            } else {
                // Hand the app its default action and bring it forward, the
                // way a Plasma popup does.
                App.notifications.open(view.notification.uid ?? 0)
            }
            view.dismissRequested()
        }
    }

    Item {
        id: extras
        visible: view.hasExtras
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.leftMargin: Math.max(15, Theme.edgeInset) + 52
        anchors.rightMargin: Math.max(15, Theme.edgeInset)
        anchors.top: layout.bottom
        anchors.topMargin: 2
        height: 30

        Row {
            visible: !view.replying
            anchors.verticalCenter: parent.verticalCenter
            spacing: 6

            PillButton {
                visible: view.canReply
                height: 26
                icon: ["mail-reply-sender", "document-send"]
                label: qsTr("Reply")
                accented: true
                onClicked: view.startReply()
            }

            Repeater {
                model: view.buttons
                delegate: PillButton {
                    id: actionButton
                    required property var modelData
                    height: 26
                    label: actionButton.modelData.label
                    onClicked: {
                        App.notifications.invokeAction(view.notification.uid ?? 0, actionButton.modelData.key)
                        view.dismissRequested()
                    }
                }
            }
        }

        Rectangle {
            visible: view.replying
            anchors.fill: parent
            radius: height / 2
            color: Qt.rgba(1, 1, 1, 0.08)
            border.width: 1
            border.color: Qt.rgba(Theme.accent.r, Theme.accent.g, Theme.accent.b, 0.5)

            TextInput {
                id: replyField
                anchors.left: parent.left
                anchors.right: send.left
                anchors.leftMargin: 12
                anchors.rightMargin: 6
                anchors.verticalCenter: parent.verticalCenter
                color: Theme.foreground
                font.family: Theme.fontFamily
                font.pixelSize: Theme.size(12)
                clip: true
                onAccepted: view.sendReply()
                Keys.onEscapePressed: {
                    view.replying = false
                    text = ""
                }
            }

            Text {
                anchors.left: replyField.left
                anchors.verticalCenter: parent.verticalCenter
                visible: replyField.text.length === 0
                text: (view.notification.replyPlaceholder ?? "").length > 0
                      ? view.notification.replyPlaceholder : qsTr("Write a reply…")
                color: Theme.muted
                font.family: Theme.fontFamily
                font.pixelSize: Theme.size(12)
            }

            RoundButton {
                id: send
                anchors.right: parent.right
                anchors.rightMargin: 3
                anchors.verticalCenter: parent.verticalCenter
                width: 24
                height: 24
                enabled: replyField.text.trim().length > 0
                icon: ["go-up", "document-send", "mail-send"]
                tint: Theme.accent
                onClicked: view.sendReply()
            }
        }
    }
}
