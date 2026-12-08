// SPDX-FileCopyrightText: 2026 The Atoll contributors
// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import Atoll

/**
 * One live activity: what it is, how far along, and its buttons. Shared by
 * the island's pop-up and the dashboard, so an activity looks the same
 * wherever it is met.
 */
Item {
    id: row

    property var activity: ({})
    /** Thumbnails are a privacy question on the lock screen. */
    property bool showThumbnail: true

    readonly property string state_: activity.state ?? "running"
    readonly property int progress: activity.progress ?? -1
    readonly property real endsAt: activity.endsAt ?? 0
    readonly property bool counting: endsAt > 0 && state_ === "running"
    readonly property bool alarm: state_ === "alarm"
    readonly property bool failed: state_ === "failed"
    readonly property string thumbnail: showThumbnail ? (activity.thumbnail ?? "") : ""
    readonly property color tint: failed || alarm ? Theme.critical : (state_ === "done" ? Theme.positive : Theme.accent)

    property real now: Date.now()

    implicitWidth: layout.implicitWidth
    implicitHeight: Math.max(40, layout.implicitHeight)

    Timer {
        interval: 1000
        repeat: true
        running: row.counting
        triggeredOnStart: true
        onTriggered: row.now = Date.now()
    }

    function countdown() {
        const left = Math.max(0, Math.round((row.endsAt - row.now) / 1000))
        const h = Math.floor(left / 3600)
        const m = Math.floor((left % 3600) / 60)
        const s = left % 60
        const pad = n => (n < 10 ? "0" : "") + n
        return h > 0 ? h + ":" + pad(m) + ":" + pad(s) : m + ":" + pad(s)
    }

    Row {
        id: layout
        anchors.verticalCenter: parent.verticalCenter
        spacing: 10

        // A screenshot is its own icon, and can be dragged out of the island
        // into whatever wants it.
        Item {
            width: row.thumbnail.length > 0 ? 64 : 34
            height: row.thumbnail.length > 0 ? 40 : 34
            anchors.verticalCenter: parent.verticalCenter

            Rectangle {
                anchors.fill: parent
                visible: row.thumbnail.length === 0
                radius: 9
                // A picked colour shows itself instead of an icon.
                color: (row.activity.swatch ?? "").length > 0 ? row.activity.swatch : Qt.rgba(1, 1, 1, 0.08)
                border.width: (row.activity.swatch ?? "").length > 0 ? 1 : 0
                border.color: Qt.rgba(1, 1, 1, 0.25)

                IconImage {
                    anchors.centerIn: parent
                    visible: (row.activity.swatch ?? "").length === 0
                    width: 20
                    height: 20
                    names: [row.activity.icon ?? "", "dialog-information"]
                }

                SequentialAnimation on scale {
                    running: row.alarm
                    loops: Animation.Infinite
                    NumberAnimation { to: 1.12; duration: 260; easing.type: Easing.OutQuad }
                    NumberAnimation { to: 1.0; duration: 260; easing.type: Easing.InQuad }
                    PauseAnimation { duration: 400 }
                }
            }

            Image {
                id: thumb
                anchors.fill: parent
                visible: row.thumbnail.length > 0
                source: row.thumbnail
                sourceSize.width: 160
                fillMode: Image.PreserveAspectCrop
                asynchronous: true
                smooth: true

                Drag.active: dragArea.drag.active
                Drag.dragType: Drag.Automatic
                Drag.supportedActions: Qt.CopyAction
                Drag.mimeData: ({ "text/uri-list": row.thumbnail })
                Drag.imageSource: row.thumbnail

                MouseArea {
                    id: dragArea
                    anchors.fill: parent
                    drag.target: thumb
                    cursorShape: Qt.OpenHandCursor
                    // Draggable, but it stays where it is: the copy is what moves.
                    onReleased: { thumb.x = 0; thumb.y = 0 }
                }
            }
        }

        Column {
            width: Math.min(230, Math.max(130, title.implicitWidth, detail.implicitWidth))
            anchors.verticalCenter: parent.verticalCenter
            spacing: 2

            Text {
                id: title
                width: parent.width
                text: row.activity.title ?? ""
                color: row.alarm || row.failed ? Theme.critical : Theme.foreground
                font.family: Theme.fontFamily
                font.pixelSize: Theme.size(12)
                font.weight: Font.DemiBold
                elide: Text.ElideRight
                maximumLineCount: 1
            }

            Text {
                id: detail
                width: parent.width
                visible: text.length > 0
                text: row.activity.text ?? ""
                color: Theme.muted
                font.family: Theme.fontFamily
                font.pixelSize: Theme.size(10)
                elide: Text.ElideRight
                maximumLineCount: 1
            }

            LevelBar {
                visible: row.progress >= 0 && row.state_ === "running"
                width: parent.width
                height: 4
                value: Math.max(0, row.progress) / 100
                fillColor: row.tint
            }
        }

        Text {
            visible: row.counting
            anchors.verticalCenter: parent.verticalCenter
            text: row.countdown()
            color: Theme.foreground
            font.family: Theme.fontFamily
            font.pixelSize: Theme.size(15)
            font.weight: Font.DemiBold
            font.features: { "tnum": 1 }
        }

        Text {
            visible: row.progress >= 0 && row.state_ === "running" && !row.counting
            anchors.verticalCenter: parent.verticalCenter
            text: row.progress + "%"
            color: Theme.muted
            font.family: Theme.fontFamily
            font.pixelSize: Theme.size(11)
            font.weight: Font.Medium
            font.features: { "tnum": 1 }
        }

        Repeater {
            model: row.activity.actions ?? []
            delegate: PillButton {
                required property var modelData
                required property int index
                anchors.verticalCenter: parent.verticalCenter
                height: 26
                label: modelData.label
                // The first button is the one the activity is for.
                accented: index === 0 && modelData.id !== "dismiss"
                accentColor: row.tint
                onClicked: App.activities.trigger(row.activity.id, modelData.id)
            }
        }

        RoundButton {
            anchors.verticalCenter: parent.verticalCenter
            width: 22
            height: 22
            visible: !(row.activity.actions ?? []).some(a => a.id === "dismiss")
            icon: ["window-close", "dialog-close"]
            opacity: 0.6
            onClicked: App.activities.dismiss(row.activity.id)
        }
    }
}
