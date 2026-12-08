// SPDX-FileCopyrightText: 2026 The Atoll contributors
// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import Atoll

/** One number from the machine - CPU, memory, GPU - with a bar and a footnote. */
Item {
    id: tile

    property string label: ""
    /** 0-100 */
    property real percent: 0
    property string detail: ""
    /** The bar turns amber past this, red past `critical`. */
    property real warning: 75
    property real critical: 90

    readonly property color level: percent >= critical ? Theme.critical
                                   : percent >= warning ? "#ff9f0a" : Theme.accent

    implicitHeight: 52

    Column {
        anchors.fill: parent
        spacing: 4

        Row {
            width: parent.width
            spacing: 4

            Text {
                text: tile.label
                color: Theme.muted
                font.family: Theme.fontFamily
                font.pixelSize: Theme.size(10)
                font.weight: Font.DemiBold
                font.capitalization: Font.AllUppercase
                font.letterSpacing: 0.5
            }
        }

        Text {
            text: Math.round(tile.percent) + "%"
            color: Theme.foreground
            font.family: Theme.fontFamily
            font.pixelSize: Theme.size(15)
            font.weight: Font.DemiBold
            font.features: { "tnum": 1 }
        }

        LevelBar {
            width: parent.width
            height: 4
            value: tile.percent / 100
            fillColor: tile.level
        }

        Text {
            width: parent.width
            text: tile.detail
            visible: text.length > 0
            color: Theme.muted
            font.family: Theme.fontFamily
            font.pixelSize: Theme.size(9)
            elide: Text.ElideRight
        }
    }
}
