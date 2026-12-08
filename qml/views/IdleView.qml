// SPDX-FileCopyrightText: 2026 The Atoll contributors
// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import Atoll

/**
 * The resting state, and the one the island spends its day in - so it is never
 * empty. "auto" shows the clock, plus the cover of whatever is playing and a
 * dot for anything waiting; "notch" keeps the bare pill; "clock" is the time on
 * its own. Only "hidden" collapses it to nothing, and only when the island is
 * explicitly allowed to disappear.
 *
 * Which of those things appear at all is the user's call: every element gates
 * on its own switch under "idle.*" in the config.
 */
Item {
    id: view

    readonly property bool autoMode: Cfg.idleMode === "auto"
    readonly property bool clockAllowed: (autoMode || Cfg.idleMode === "clock") && (Cfg.modules.clock ?? true)
    readonly property bool showClock: clockAllowed && (Cfg.get("idle.showClock", true))
    /** The day and the date beside the time, using the configured date format. */
    readonly property bool showDate: clockAllowed && Cfg.get("idle.showDate", false)
    readonly property bool playing: App.media.active !== null && App.media.active.playing
                                    && (Cfg.modules.media ?? true)
    // "media.idleBadge" is the older spelling of the same switch; either off wins.
    readonly property bool showCover: autoMode && playing && (Cfg.media.idleBadge ?? true)
                                      && (Cfg.get("idle.showMediaBadge", true))
                                      && (!App.lock.locked || (Cfg.lockScreen.showMedia ?? true))
    readonly property bool hasUnread: App.notifications.count > 0 && !App.notifications.doNotDisturb
                                      && (Cfg.modules.notifications ?? true)
                                      && (Cfg.get("idle.showNotificationDot", true))
    readonly property bool lowBattery: (Cfg.modules.battery ?? true) && App.battery.present
                                       && App.battery.percent <= 15 && !App.battery.charging
                                       && (Cfg.get("idle.showBatteryDot", true))
    readonly property bool showPrivacy: (Cfg.modules.privacy ?? true)
                                        && (Cfg.get("idle.showPrivacyIndicators", true))
    /**
     * One light instead of three. Each live capture pushes its colour onto
     * the same dot - microphone orange, camera red, screen share violet -
     * blended into a gradient when more than one holds at once. Read straight
     * off the PipeWire graph, so it is about capture in progress - not about
     * hardware being present.
     */
    readonly property var privacyStops: {
        const colors = []
        if (App.privacy.microphoneActive) colors.push("#ff9f0a")
        if (App.privacy.cameraActive) colors.push("#ff453a")
        if (App.privacy.shareActive) colors.push("#bf5af2")
        // One active kind is a solid dot, two a plain fade; repeating the
        // last colour into the free stops keeps every stop defined either way.
        while (colors.length > 0 && colors.length < 3) {
            colors.push(colors[colors.length - 1])
        }
        return colors
    }
    /**
     * A job the user sent away is still theirs, so the pill keeps a face on it.
     * This is the whole of "continue in background": no window, no taskbar
     * entry, just the island quietly getting on with it.
     */
    readonly property bool assistantBusy: Cfg.aiEnabled && App.ai.background && App.ai.busy

    /**
     * A live activity keeps a small face on the pill while it runs: a timer's
     * countdown, a copy's ring, or just its icon. The lock screen shows only
     * timers - they are the one thing somebody may be waiting on there.
     */
    readonly property var activity: App.activities.front
    readonly property bool showActivity: App.activities.count > 0 && Cfg.get("idle.showActivities", true)
                                         && (!App.lock.locked || activity.source === "timer")
    readonly property bool activityCounting: (activity.endsAt ?? 0) > 0 && activity.state === "running"
    readonly property bool activityBar: (activity.progress ?? -1) >= 0 && activity.state === "running"
    property real now: Date.now()

    Timer {
        interval: 1000
        repeat: true
        running: view.showActivity && view.activityCounting
        triggeredOnStart: true
        onTriggered: view.now = Date.now()
    }

    function countdown() {
        const left = Math.max(0, Math.round(((view.activity.endsAt ?? 0) - view.now) / 1000))
        const h = Math.floor(left / 3600)
        const m = Math.floor((left % 3600) / 60)
        const sec = left % 60
        const pad = n => (n < 10 ? "0" : "") + n
        return h > 0 ? h + ":" + pad(m) + ":" + pad(sec) : m + ":" + pad(sec)
    }

    readonly property bool showCalendarHint: autoMode
        && (Cfg.modules.calendar ?? true)
        && (Cfg.get("idle.showCalendarHint", true))
        && (Cfg.get("calendar.showInIdle", true))
        && App.calendar !== null
        && App.calendar !== undefined
        && App.calendar.hasEvents
        && (App.calendar.nextEvent.minutesUntil ?? 999) <= 60

    implicitHeight: Cfg.collapsedHeight
    implicitWidth: Cfg.idleMode === "hidden"
                   ? 0
                   : Math.max(Cfg.fitCollapsedContent ? Cfg.collapsedHeight : Cfg.collapsedWidth,
                              content.implicitWidth + Math.max(Cfg.collapsedPadding * 2, Theme.edgeInset * 2))

    Row {
        id: content
        anchors.centerIn: parent
        spacing: 8

        BloubBot {
            anchors.verticalCenter: parent.verticalCenter
            visible: view.assistantBusy && Cfg.get("ai.avatar", true)
            size: 18
            mood: App.ai.state === "permission" ? "alert" : "working"
            // The assistant's own colour, not the album art's: it is the one
            // thing on the pill that has nothing to do with what is playing.
            bodyColor: App.ai.state === "permission" ? Theme.critical : Theme.assistantTint
        }

        Row {
            visible: view.showActivity
            anchors.verticalCenter: parent.verticalCenter
            spacing: 5

            Item {
                width: 16
                height: 16
                anchors.verticalCenter: parent.verticalCenter

                ProgressRing {
                    anchors.fill: parent
                    visible: view.activityBar
                    thickness: 2
                    value: Math.max(0, view.activity.progress ?? 0) / 100
                }

                IconImage {
                    anchors.centerIn: parent
                    width: view.activityBar ? 8 : 15
                    height: width
                    names: [view.activity.icon ?? "", "dialog-information"]
                }

                // An alarm is waiting to be answered.
                Rectangle {
                    visible: view.activity.state === "alarm"
                    anchors.right: parent.right
                    anchors.top: parent.top
                    anchors.margins: -2
                    width: 7
                    height: 7
                    radius: 3.5
                    color: Theme.critical

                    SequentialAnimation on opacity {
                        running: view.activity.state === "alarm"
                        loops: Animation.Infinite
                        NumberAnimation { to: 0.3; duration: 450 }
                        NumberAnimation { to: 1.0; duration: 450 }
                    }
                }
            }

            Text {
                visible: view.activityCounting
                anchors.verticalCenter: parent.verticalCenter
                text: view.countdown()
                color: Theme.foreground
                font.family: Theme.fontFamily
                font.pixelSize: Theme.size(12)
                font.weight: Font.DemiBold
                font.features: { "tnum": 1 }
            }
        }

        AlbumArt {
            anchors.verticalCenter: parent.verticalCenter
            width: 20
            height: 20
            cornerRadius: width * 0.3
            visible: view.showCover
            source: view.playing ? App.media.active.artUrl : ""
            fallbackIcon: view.playing ? App.media.active.iconName : "media-optical-audio"
        }

        Text {
            visible: view.showClock
            anchors.verticalCenter: parent.verticalCenter
            text: App.clock.time
            color: Theme.foreground
            font.family: Theme.fontFamily
            font.pixelSize: Theme.size(13)
            font.weight: Font.DemiBold
        }

        Text {
            visible: view.showDate
            anchors.verticalCenter: parent.verticalCenter
            text: App.clock.date
            color: Theme.muted
            font.family: Theme.fontFamily
            font.pixelSize: Theme.size(11)
            font.weight: Font.Medium
        }

        WeatherWidget {
            anchors.verticalCenter: parent.verticalCenter
        }

        // Opt-in: the machine's load on the resting pill. Sampling runs only
        // while this is on screen.
        Text {
            id: pillStats
            readonly property bool wanted: Cfg.get("stats.onPill", false)
            readonly property var gpu: App.stats.gpu
            visible: wanted && App.stats.memTotal > 0
            anchors.verticalCenter: parent.verticalCenter
            text: {
                const parts = [qsTr("CPU %1%").arg(Math.round(App.stats.cpu)),
                               qsTr("RAM %1%").arg(Math.round(100 * App.stats.memUsed / Math.max(1, App.stats.memTotal)))]
                if (Cfg.get("stats.pillGpu", true) && gpu && gpu.util !== undefined)
                    parts.push(qsTr("GPU %1%").arg(Math.round(gpu.util)))
                return parts.join("  ")
            }
            color: Theme.muted
            font.family: Theme.fontFamily
            font.pixelSize: Theme.size(9)
            font.weight: Font.Medium
            font.features: { "tnum": 1 }

            property bool holding: false
            function sync() {
                if (wanted !== holding) {
                    App.stats.hold(wanted)
                    holding = wanted
                }
            }
            onWantedChanged: sync()
            Component.onCompleted: sync()
            Component.onDestruction: if (holding) App.stats.hold(false)
        }

        Text {
            visible: view.showCalendarHint
            anchors.verticalCenter: parent.verticalCenter
            width: Math.min(80, implicitWidth)
            text: {
                if (!App.calendar || !App.calendar.hasEvents) return ""
                const ev = App.calendar.nextEvent
                if (!ev || !ev.title) return ""
                const mins = ev.minutesUntil ?? 0
                if (mins < 1) return ev.title
                return ev.title + " · " + mins + " min"
            }
            color: Theme.muted
            font.family: Theme.fontFamily
            font.pixelSize: Theme.size(9)
            elide: Text.ElideRight
        }

        Rectangle {
            visible: view.showPrivacy && view.privacyStops.length > 0
            anchors.verticalCenter: parent.verticalCenter
            width: 10
            height: 10
            radius: width / 2

            gradient: Gradient {
                orientation: Gradient.Vertical
                GradientStop { position: 0.0; color: view.privacyStops[0] ?? "transparent" }
                GradientStop { position: 0.55; color: view.privacyStops[1] ?? "transparent" }
                GradientStop { position: 1.0; color: view.privacyStops[2] ?? "transparent" }
            }
        }

        Rectangle {
            visible: view.hasUnread
            anchors.verticalCenter: parent.verticalCenter
            width: 6
            height: 6
            radius: 3
            color: Theme.accent

            SequentialAnimation on opacity {
                running: view.hasUnread
                loops: Animation.Infinite
                NumberAnimation { to: 0.35; duration: 900; easing.type: Easing.InOutSine }
                NumberAnimation { to: 1.0; duration: 900; easing.type: Easing.InOutSine }
            }
        }

        Rectangle {
            visible: view.lowBattery
            anchors.verticalCenter: parent.verticalCenter
            width: 6
            height: 6
            radius: 3
            color: Theme.critical
        }
    }
}
