// SPDX-FileCopyrightText: 2026 The Atoll contributors
// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import Atoll

/**
 * The island heard its name: a microphone, a few bars that move with the
 * voice, and what it is doing - listening, or writing down what was said.
 */
Item {
    id: view

    readonly property var listener: App.listener
    readonly property bool writing: listener.state === "transcribing"

    implicitHeight: 46
    implicitWidth: Math.min(Cfg.maxWidth, row.implicitWidth + Math.max(36, Theme.edgeInset * 2))

    Row {
        id: row
        anchors.centerIn: parent
        spacing: 12

        Rectangle {
            anchors.verticalCenter: parent.verticalCenter
            width: 26
            height: 26
            radius: 13
            color: view.writing ? Qt.rgba(1, 1, 1, 0.12) : Theme.assistantTint

            IconImage {
                anchors.centerIn: parent
                width: 15
                height: 15
                names: ["audio-input-microphone-symbolic", "audio-input-microphone", "microphone-sensitivity-high"]
            }

            SequentialAnimation on scale {
                running: !view.writing
                loops: Animation.Infinite
                NumberAnimation { to: 1.1; duration: 500; easing.type: Easing.InOutQuad }
                NumberAnimation { to: 1.0; duration: 500; easing.type: Easing.InOutQuad }
            }
        }

        Text {
            anchors.verticalCenter: parent.verticalCenter
            text: view.writing ? qsTr("Got it…") : qsTr("Listening…")
            color: Theme.foreground
            font.family: Theme.fontFamily
            font.pixelSize: Theme.size(13)
            font.weight: Font.DemiBold
        }

        // Five bars that follow the voice level while listening.
        Row {
            anchors.verticalCenter: parent.verticalCenter
            spacing: 3
            visible: !view.writing

            Repeater {
                model: 5
                delegate: Rectangle {
                    required property int index
                    readonly property real shape: [0.5, 0.8, 1.0, 0.8, 0.5][index]
                    anchors.verticalCenter: parent.verticalCenter
                    width: 3
                    radius: 1.5
                    height: 4 + 16 * shape * view.listener.level
                    color: Theme.assistantTint

                    Behavior on height {
                        NumberAnimation { duration: 90 }
                    }
                }
            }
        }
    }
}
