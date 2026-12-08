// SPDX-FileCopyrightText: 2026 The Atoll contributors
// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import Atoll

/**
 * The last few things copied, from Plasma's clipboard history. One click puts
 * an entry back on the clipboard and closes the view. Read when it opens and
 * not before, and never on the lock screen.
 */
Item {
    id: view

    property var entries: []

    signal closeRequested()

    Component.onCompleted: entries = App.clipboard.recent(Cfg.get("clipboard.entries", 6))

    implicitHeight: column.implicitHeight + 24
    implicitWidth: Math.min(Cfg.maxWidth, 380)

    Column {
        id: column
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.leftMargin: Math.max(16, Theme.edgeInset)
        anchors.rightMargin: Math.max(16, Theme.edgeInset)
        anchors.verticalCenter: parent.verticalCenter
        spacing: 4

        Text {
            text: qsTr("Clipboard")
            color: Theme.muted
            font.family: Theme.fontFamily
            font.pixelSize: Theme.size(10)
            font.weight: Font.DemiBold
            bottomPadding: 2
        }

        Text {
            visible: view.entries.length === 0
            width: parent.width
            text: App.clipboard.available ? qsTr("Nothing copied yet.")
                                          : qsTr("Plasma's clipboard history is not available.")
            color: Theme.foreground
            font.family: Theme.fontFamily
            font.pixelSize: Theme.size(12)
            wrapMode: Text.Wrap
        }

        Repeater {
            model: view.entries
            delegate: Rectangle {
                id: entry
                required property var modelData
                required property int index
                width: column.width
                height: label.implicitHeight + 12
                radius: 8
                color: hover.containsMouse ? Qt.rgba(1, 1, 1, 0.12) : Qt.rgba(1, 1, 1, index === 0 ? 0.07 : 0.04)

                Text {
                    id: label
                    anchors.left: parent.left
                    anchors.right: star.left
                    anchors.leftMargin: 10
                    anchors.rightMargin: 6
                    anchors.verticalCenter: parent.verticalCenter
                    // Whitespace runs folded so a copied block of code still reads as one line.
                    text: entry.modelData.text.replace(/\s+/g, " ").trim()
                    color: Theme.foreground
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.size(12)
                    elide: Text.ElideRight
                    maximumLineCount: 2
                    wrapMode: Text.WrapAnywhere
                }

                Text {
                    id: star
                    anchors.right: parent.right
                    anchors.rightMargin: 10
                    anchors.verticalCenter: parent.verticalCenter
                    text: entry.modelData.starred ? "★" : (entry.index === 0 ? qsTr("current") : "")
                    color: Theme.muted
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.size(9)
                }

                MouseArea {
                    id: hover
                    anchors.fill: parent
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onClicked: {
                        App.clipboard.copy(entry.modelData.text)
                        view.closeRequested()
                    }
                }
            }
        }
    }
}
