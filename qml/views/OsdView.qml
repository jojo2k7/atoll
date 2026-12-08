// SPDX-FileCopyrightText: 2026 The Atoll contributors
// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import Atoll

/**
 * Volume, brightness, keyboard layout - whatever Plasma just announced.
 * Progress-less events (a power profile switch, Wi-Fi toggling) collapse to a
 * plain icon and label instead of showing an empty bar.
 */
Item {
    id: view

    readonly property var osd: App.osd
    readonly property bool withBar: osd.hasProgress
    readonly property real ratio: Math.min(1, osd.percent / Math.max(100, osd.maxPercent))
    // Plasma reports over-amplification by raising maxPercent above 100.
    readonly property bool boosted: osd.percent > 100
    /** Plugging the charger in fills the bar up from nothing, in green. */
    readonly property bool charging: osd.kind === "charging"
    readonly property bool lowDevice: osd.kind === "bluetoothLow"
    property real fill: charging ? 0 : ratio
    /** The island's own events name what they are about: "Charging", the headset. */
    readonly property bool named: withBar && ["charging", "unplugged", "bluetooth", "bluetoothLow"].includes(osd.kind)

    function replay() {
        if (charging) {
            fillUp.restart()
            pulse.restart()
        }
    }

    Component.onCompleted: replay()

    Connections {
        target: App.osd
        function onTriggered() { view.replay() }
    }

    NumberAnimation {
        id: fillUp
        target: view
        property: "fill"
        from: 0
        to: view.ratio
        duration: Cfg.ms(700)
        easing.type: Easing.OutCubic
    }

    implicitHeight: 46
    implicitWidth: Math.min(Cfg.maxWidth, row.implicitWidth + Math.max(36, Theme.edgeInset * 2))

    Row {
        id: row
        anchors.centerIn: parent
        spacing: 12

        IconImage {
            id: glyph
            anchors.verticalCenter: parent.verticalCenter
            width: 20
            height: 20
            names: [view.osd.icon, "dialog-information"]

            SequentialAnimation {
                id: pulse
                NumberAnimation { target: glyph; property: "scale"; to: 1.3; duration: Cfg.ms(180); easing.type: Easing.OutQuad }
                NumberAnimation { target: glyph; property: "scale"; to: 1.0; duration: Cfg.ms(320); easing.type: Easing.OutBack }
            }
        }

        Text {
            visible: view.named && view.osd.label.length > 0
            anchors.verticalCenter: parent.verticalCenter
            width: Math.min(implicitWidth, 150)
            text: view.osd.label
            color: Theme.foreground
            font.family: Theme.fontFamily
            font.pixelSize: Theme.size(12)
            font.weight: Font.Medium
            elide: Text.ElideRight
        }

        Item {
            visible: view.withBar
            anchors.verticalCenter: parent.verticalCenter
            width: view.named ? 110 : 168
            height: 20

            LevelBar {
                id: level
                anchors.verticalCenter: parent.verticalCenter
                width: parent.width
                height: 6
                value: view.charging ? view.fill : view.ratio
                fillColor: view.charging ? Theme.positive
                           : view.lowDevice ? Theme.critical
                           : view.osd.percent <= 0
                             ? Theme.muted
                             : (view.boosted ? Theme.critical : Theme.foreground)
            }
        }

        Text {
            visible: view.withBar
            anchors.verticalCenter: parent.verticalCenter
            text: view.osd.percent + "%"
            color: Theme.foreground
            font.family: Theme.fontFamily
            font.pixelSize: Theme.size(12)
            font.weight: Font.DemiBold
            horizontalAlignment: Text.AlignRight
            width: 38
        }

        Text {
            visible: !view.withBar
            anchors.verticalCenter: parent.verticalCenter
            text: view.osd.label.length > 0
                  ? view.osd.label
                  : view.osd.icon.split("-").map(w => w.charAt(0).toUpperCase() + w.slice(1)).join(" ")
            color: Theme.foreground
            font.family: Theme.fontFamily
            font.pixelSize: Theme.size(13)
            font.weight: Font.Medium
            elide: Text.ElideRight
            maximumLineCount: 1
        }
    }
}
