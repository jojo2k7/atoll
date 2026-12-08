// SPDX-FileCopyrightText: 2026 The Atoll contributors
// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Shapes
import Atoll

/**
 * The island itself: a body whose size is dictated by whichever view currently
 * has the floor, plus a satellite that buds off it when something is playing.
 *
 * There is no background here. The bodies are drawn behind by the stage's goo
 * layers, so that two shapes can visually fuse; this item only carries content,
 * geometry and interaction.
 */
Item {
    id: island

    /** The surface this island lives on, needed to ask for the keyboard. */
    property var targetWindow: null

    // ---- what the stage needs to draw ------------------------------------
    readonly property rect mainGeometry: Qt.rect(x, y, width, height)
    readonly property rect satelliteGeometry: Qt.rect(x + width + satelliteGap,
                                                      y + (height - satelliteSize) / 2,
                                                      satelliteSize,
                                                      satelliteSize)
    /**
     * How round the corners are, worked out from what the island is currently
     * holding rather than from which view is on it.
     *
     * The lozenge - half the height, the shape everybody recognises - is right
     * for an island holding one row: a pill, an OSD, a line of text. It is
     * wrong the moment there are rows stacked above each other, and wrong in a
     * way that is easy to miss, because the corner then curves through the
     * outermost row rather than around it. A 160px panel with an 80px corner
     * has its bottom row of buttons hanging in mid air.
     *
     * So the test is the number of rows, not the aspect ratio: past one row
     * the corner is a card's, proportional to the height and capped, and
     * nothing is ever rounder than half the shorter side.
     */
    readonly property real cornerRadius: {
        const ceiling = Math.min(width, height) / 2
        const configured = Cfg.island.cornerRadius ?? 0
        if (configured > 0) {
            return Math.min(configured, ceiling)
        }
        if (height <= Cfg.collapsedHeight * 1.5) {
            return ceiling
        }
        return Math.min(ceiling, Math.max(20, Math.min(height * 0.3, 32)))
    }

    /**
     * How far the corner curve reaches in at the height where content actually
     * sits - a dozen pixels from the edge, which is where the outermost row of
     * a view ends up - rather than at the 45 degrees where the curve is easiest
     * to reason about and least relevant.
     *
     * The difference is not academic: on an 80px corner the diagonal is 24px in
     * and the row twelve pixels from the edge is 38px in. Views keep at least
     * this much clear, which is what makes "inside the black" a property of the
     * layout instead of something to be checked by eye afterwards.
     */
    readonly property real edgeInset: {
        const r = cornerRadius
        const row = 12
        if (r <= row) {
            return 0
        }
        return Math.ceil(r - Math.sqrt(r * r - (r - row) * (r - row)))
    }

    /**
     * A notch grows out of the screen edge: the two corners touching the edge
     * are square, so there is no seam between the island and the bezel. A pill
     * is rounded all the way around and floats below the edge instead.
     */
    readonly property bool notch: Cfg.shape === "notch"
    readonly property real topRadius: notch ? (Cfg.atBottom ? cornerRadius : 0) : cornerRadius
    readonly property real bottomRadius: notch ? (Cfg.atBottom ? 0 : cornerRadius) : cornerRadius

    // ---- state -----------------------------------------------------------
    property bool expanded: false
    property bool focusExpanded: false
    property bool notificationSticky: false
    property var currentNotification: ({})
    /** The activity that last asked for attention, and whether it is an alarm that waits. */
    property string announcedActivity: ""
    property bool activitySticky: false
    /** Clipboard history, opened on purpose by an action. */
    property bool clipboardOpen: false
    /** What was copied, handed to the assistant along with the next question. */
    property string aiAttachment: ""

    // ---- hands-free ----------------------------------------------------
    /** The name was heard: show that the island is listening. */
    property bool voiceShowing: false
    /** Music paused so the island could hear; played again afterwards. */
    property bool voicePausedMedia: false
    /** The assistant was asked by voice: its answers may be followed up by voice. */
    property bool voiceConversation: false

    function voiceContext() {
        const current = currentNotification
        return {
            aiState: aiActive ? App.ai.state : "",
            aiBusy: App.ai.busy,
            choices: aiActive && App.ai.state === "choosing" ? App.ai.choiceOptions : [],
            alarm: App.activities.front && App.activities.front.state === "alarm",
            canReply: mode === "notification" && current && (current.canReply ?? false)
        }
    }

    function resumeVoiceMedia() {
        if (voicePausedMedia && hasMedia && !App.media.active.playing) App.media.active.play()
        voicePausedMedia = false
    }

    /** "Stop" / "close": quiet, and every open thing put away. */
    function closeEverything() {
        App.speech.stop()
        voiceConversation = false
        voiceShowing = false
        App.listener.stopExpecting()
        if (aiActive) {
            if (App.ai.state === "permission") App.ai.deny()
            else if (App.ai.state === "choosing") App.ai.choose("")
            if (App.ai.busy) App.ai.cancel()
            App.ai.dismiss()
        }
        if (officeActive) App.office.hide()
        const front = App.activities.front
        if (front && front.state === "alarm") App.activities.dismiss(front.id)
        notificationSticky = false
        notificationTimer.stop()
        dismissActivity()
        clipboardOpen = false
        focusExpanded = false
        expanded = false
        resumeVoiceMedia()
    }

    /** Say something back, when the question came by voice (or always, if wanted). */
    function speak(text) {
        if (Cfg.get("tts.enabled", true)) App.speech.say(text)
    }

    /** Views that "close" or "stop" can put away without the name. */
    readonly property bool voiceClosable: ["ai", "office", "expanded", "clipboard", "focusDetail"].includes(mode)
                                          || (mode === "notification" && notificationSticky)
                                          || (mode === "activity" && (activitySticky || activityHeld))
    property bool holdingQuickClose: false
    onVoiceClosableChanged: {
        if (voiceClosable !== holdingQuickClose) {
            App.listener.holdQuickClose(voiceClosable)
            holdingQuickClose = voiceClosable
        }
    }

    function voiceSaid(text) {
        const ctx = voiceContext()
        const command = App.listener.interpret(text, ctx)
        voiceShowing = false
        const media = ["play", "pause", "next", "previous"].includes(command.intent)
        if (!media) resumeVoiceMedia()
        else voicePausedMedia = false
        const front = App.activities.front
        switch (command.intent) {
        case "nothing":
            return
        case "allow":
            App.ai.allow(command.remember)
            return
        case "deny":
            App.ai.deny()
            return
        case "choose":
            App.ai.choose(command.id)
            return
        case "snooze":
            App.activities.trigger(front.id, front.source === "reminder" ? "snooze" : "plus1")
            return
        case "dismissAlarm":
            App.activities.dismiss(front.id)
            return
        case "close":
            closeEverything()
            return
        case "startOver":
            App.ai.startOver()
            return
        case "background":
            App.ai.continueInBackground()
            return
        case "stopListening":
            App.listener.setEnabled(false)
            App.osd.showText("audio-input-microphone-muted", qsTr("Stopped listening"))
            return
        case "play":
            if (hasMedia) App.media.active.play()
            return
        case "pause":
            if (hasMedia) App.media.active.pause()
            return
        case "next":
        case "previous":
        case "volumeUp":
        case "volumeDown":
            runAction(command.intent, "voice")
            return
        case "mute":
            App.toggleMute()
            return
        case "timer": {
            App.timers.start(command.seconds, command.label)
            const m = Math.floor(command.seconds / 60), sec = command.seconds % 60
            speak(m > 0 && sec === 0 ? qsTr("Timer set for %n minute(s).", "", m)
                  : m > 0 ? qsTr("Timer set for %1 minutes and %2 seconds.").arg(m).arg(sec)
                  : qsTr("Timer set for %n second(s).", "", sec))
            return
        }
        case "cancelTimers":
            for (const line of App.timers.list().split("\n")) {
                const id = line.split("\t")[0]
                if (id.startsWith("timer:")) App.timers.cancel(id)
            }
            App.osd.showText("chronometer", qsTr("Timers cancelled"))
            return
        case "remind": {
            const result = App.timers.remind(command.when, command.text)
            const said = result.startsWith("error") ? qsTr("Could not set that reminder") : qsTr("I'll remind you")
            App.osd.showText("appointment-reminder", said)
            speak(said + ".")
            return
        }
        case "dnd":
            App.notifications.doNotDisturb = command.on
            return
        case "ringPhone":
        case "colorPicker":
        case "clipboard":
            runAction(command.intent, "voice")
            return
        case "dashboard":
            expanded = canExpand
            // Opened by voice, so "close" right after needs no name either.
            App.listener.expectReply(Cfg.get("voice.followUpSeconds", 8))
            return
        case "reply":
            if (currentNotification) App.notifications.reply(currentNotification.uid ?? 0, command.text)
            notificationSticky = false
            notificationTimer.stop()
            return
        case "askClipboard": {
            if (!aiEnabled || locked) return
            const latest = App.clipboard.recent(1)
            if (latest.length > 0) {
                const clip = latest[0].text.length > 12000 ? latest[0].text.slice(0, 12000) + "\n…" : latest[0].text
                voiceConversation = true
                App.speech.resetStream()
                if (!aiActive) App.ai.engage()
                expanded = false
                App.ai.ask(command.text + "\n\n" + qsTr("This is what I copied:") + "\n```\n" + clip + "\n```")
            }
            return
        }
        default: // "ask": a question for the assistant
            if (!aiEnabled || locked) {
                App.osd.showText("dialog-question", qsTr("The assistant is not available here"))
                speak(qsTr("The assistant is not available here."))
                return
            }
            voiceConversation = true
            App.speech.resetStream()
            if (!aiActive) App.ai.engage()
            expanded = false
            App.ai.ask(command.text)
        }
    }

    Connections {
        target: App.listener
        function onWoke() {
            island.voiceShowing = true
            if (Cfg.get("voice.pauseMedia", true) && island.hasMedia && App.media.active.playing) {
                App.media.active.pause()
                island.voicePausedMedia = true
            }
        }
        function onHeard(text) { island.voiceSaid(text) }
        function onListeningEnded() {
            island.voiceShowing = false
            island.resumeVoiceMedia()
        }
        function onStateChanged() {
            // Back to waiting for the name without a command (the big model
            // did not hear the name after all, or the mic went away).
            if (island.voiceShowing && ["sleeping", "off", "paused"].includes(App.listener.state)) {
                island.voiceShowing = false
                island.resumeVoiceMedia()
            }
        }
    }

    // Questions on screen are answered by voice without the name first; an
    // answer to a spoken question can be followed up the same way.
    Connections {
        target: App.ai
        function onStateChanged() {
            const s = App.ai.state
            const aloud = island.voiceConversation || Cfg.get("tts.always", false)
            if (!App.ai.engaged) {
                island.voiceConversation = false
                App.speech.stop()
                App.listener.stopExpecting()
                return
            }
            if (aloud && s === "done") {
                App.speech.streamDone(App.ai.answer)
            } else if (aloud && s === "failed") {
                App.speech.say(App.ai.error.length > 0 ? App.ai.error : qsTr("Something went wrong."))
            } else if (aloud && s === "permission") {
                const what = App.ai.pendingSummary
                App.speech.say(qsTr("May I %1? Yes or no.").arg(what.charAt(0).toLowerCase() + what.slice(1)))
            } else if (aloud && s === "choosing") {
                const labels = App.ai.choiceOptions.map(o => o.label)
                const last = labels.pop()
                App.speech.say(App.ai.choiceQuestion + " "
                               + (labels.length > 0 ? labels.join(", ") + " " + qsTr("or") + " " + last : last) + "?")
            }
            if (!App.listener.enabled) return
            if (s === "permission" || s === "choosing") {
                App.listener.expectReply(60)
            } else if (s === "done" && island.voiceConversation) {
                App.listener.expectReply(Cfg.get("voice.followUpSeconds", 8))
            }
        }
        function onAnswerChanged() {
            if ((island.voiceConversation || Cfg.get("tts.always", false)) && App.ai.state !== "done")
                App.speech.stream(App.ai.answer)
        }
        function onConversationChanged() {
            if (island.voiceConversation || Cfg.get("tts.always", false)) App.speech.resetStream()
        }
    }
    Connections {
        target: App.activities
        function onAnnounced(item) {
            if (App.listener.enabled && App.activities.front && App.activities.front.state === "alarm")
                App.listener.expectReply(30)
        }
    }

    /**
     * The assistant has the island to itself while it is in front. It is not
     * one more thing competing for the pill: it was opened deliberately, by a
     * long press, and anything that interrupted it would interrupt the user
     * mid-sentence.
     */
    readonly property bool aiEnabled: Cfg.aiEnabled && !locked
    readonly property bool aiActive: aiEnabled && App.ai.engaged && !App.ai.background
    /** Still working, but out of the way: only the pill reports it. */
    readonly property bool aiInBackground: aiEnabled && App.ai.background && App.ai.busy

    /** The Claude Code office (docs/office-v2.md): right below the assistant. */
    readonly property bool officeActive: App.office.open && !locked

    readonly property bool hasMedia: App.media.active !== null && (Cfg.modules.media ?? true)
    /** A drag hovering the island, or a transfer in either direction. */
    readonly property bool sharingEnabled: Cfg.modules.sharing ?? true
    readonly property bool dragActive: dropZone.containsDrag
    readonly property bool sharing: sharingEnabled && (dragActive || App.share.state !== "idle")
    readonly property bool mediaPlaying: hasMedia && App.media.active.playing
    readonly property bool hovered: hoverHandler.hovered
    readonly property bool cleanSurface: mode === "focusDetail" || (mode === "media" && hovered) || mode === "office"

    // ---- lock screen -----------------------------------------------------
    //
    // The island can be allowed to outlive the lock screen, which makes what it
    // shows there a privacy question rather than a layout one: a notification
    // body or a backlog of them is exactly what a locked machine should not be
    // handing out. What is on by default there is what a passer-by may read.
    readonly property bool locked: App.lock.locked
    readonly property bool lockedQuiet: locked && !(Cfg.lockScreen.showNotifications ?? false)
    readonly property bool lockedNoMedia: locked && !(Cfg.lockScreen.showMedia ?? true)
    readonly property bool canExpand: !locked || (Cfg.lockScreen.allowExpanding ?? false)
    /** Views with buttons of their own, which the pointer triggers stay out of. */
    readonly property bool ownButtons: mode === "ai" || mode === "office" || mode === "share" || mode === "focusDetail"
                                       || mode === "activity" || mode === "clipboard"

    /**
     * Priority order, highest first. An OSD outranks a notification because it
     * is a direct response to something the user just did.
     */
    readonly property string mode: {
        // The assistant outranks everything, including sharing: the user
        // opened it on purpose and is very likely typing into it.
        if (aiActive) {
            return "ai"
        }
        if (officeActive) {
            return "office"
        }
        // Sharing is next: it is either a drag the user is holding over the
        // island right now, or a stranger waiting for an answer.
        if (sharing) {
            return "share"
        }
        if (voiceShowing) return "voice"
        if (clipboardOpen && !locked) return "clipboard"
        if (focusExpanded && !locked) return "focusDetail"
        if (expanded) {
            return "expanded"
        }
        if (!App.busTapActive && busWarning.running) {
            return "warning"
        }
        if (osdTimer.running) {
            return "osd"
        }
        if ((notificationTimer.running || notificationSticky) && !lockedQuiet) {
            return "notification"
        }
        if ((activityTimer.running || activitySticky || activityHeld) && App.activities.count > 0) {
            return "activity"
        }
        if (mediaTimer.running && !lockedNoMedia) {
            return "media"
        }
        if (hovered && hasMedia && !lockedNoMedia && Cfg.control("hover") === "peek") {
            return "media"
        }
        if (App.focus.state.active) return "focus"
        return "idle"
    }

    readonly property bool satelliteVisible: mode === "idle" && mediaPlaying && !lockedNoMedia
                                             && (Cfg.modules.media ?? true)
    property real satelliteSize: satelliteVisible ? Cfg.collapsedHeight : 0
    // A negative gap keeps the satellite tucked inside the body until it is
    // ready to emerge, which is what makes the separation read as budding off.
    property real satelliteGap: satelliteVisible ? 9 : -Cfg.collapsedHeight

    width: Math.max(0, Math.min(mode === "office" ? officeMaxWidth
                                : (mode === "ai" ? Cfg.maxAiWidth : Cfg.maxWidth), stack.contentWidth))
    readonly property real officeMaxWidth: 0.94 * (targetWindow && targetWindow.screen ? targetWindow.screen.width : 1920)
    height: Math.max(0, stack.contentHeight)

    Behavior on width {
        SpringAnimation {
            spring: Cfg.spring
            damping: island.cleanSurface ? 0.86 : Cfg.damping
            mass: 1.0
            epsilon: 0.25
        }
    }
    Behavior on height {
        SpringAnimation {
            spring: Cfg.spring
            damping: island.cleanSurface ? 0.86 : Cfg.damping
            mass: 1.0
            epsilon: 0.25
        }
    }
    Behavior on satelliteSize {
        SpringAnimation {
            spring: Cfg.spring
            damping: 0.5
            epsilon: 0.2
        }
    }
    Behavior on satelliteGap {
        SpringAnimation {
            spring: Cfg.spring
            damping: 0.5
            epsilon: 0.2
        }
    }

    Component.onCompleted: if (App.debugState) {
        console.warn("atoll: island ready; osd=" + App.osd + " notif=" + App.notifications
                     + " media=" + App.media + " ipc=" + App.ipc + " busTap=" + App.busTapActive)
    }

    onModeChanged: if (App.debugState) {
        console.warn("atoll: mode ->", mode, "size", Math.round(width) + "x" + Math.round(height))
    }

    // ---- event plumbing --------------------------------------------------
    Timer {
        id: osdTimer
        interval: Cfg.osdTimeout
    }
    Timer {
        id: notificationTimer
        interval: Cfg.notificationTimeout
    }
    Timer {
        id: mediaTimer
        interval: Cfg.mediaPeekDuration
    }
    Timer {
        id: activityTimer
        interval: Cfg.get("activities.showSeconds", 5) * 1000
    }
    /** The pointer is resting on an activity: it stays until the pointer leaves. */
    property bool activityHeld: false
    Timer {
        id: busWarning
        interval: 9000
    }
    Timer {
        id: leaveTimer
        interval: 420
        onTriggered: {
            if (island.clipboardOpen && !island.hovered) {
                island.clipboardOpen = false
            }
            if ((island.expanded || island.focusExpanded) && !island.hovered && Cfg.collapseOnLeave
                    && !(island.targetWindow && island.targetWindow.activeFocusItem
                         && island.targetWindow.activeFocusItem.objectName === "focusThought")) {
                island.expanded = false
                island.focusExpanded = false
            }
        }
    }

    // Resting the pointer runs the hover action once; "peek" is not an action
    // but a mode of its own, worked out in `mode` above.
    Timer {
        id: hoverTimer
        interval: Cfg.hoverDelay
        onTriggered: {
            const action = Cfg.control("hover")
            if (!island.hovered || island.ownButtons) {
                return
            }
            if (action === "expand") {
                island.expanded = island.expanded || island.canExpand
                return
            }
            island.runAction(action, "hover")
        }
    }

    onHoveredChanged: {
        const hoverAction = Cfg.control("hover")
        if (hovered && hoverAction !== "none" && hoverAction !== "peek") {
            hoverTimer.restart()
        } else {
            hoverTimer.stop()
        }
        if (hovered) {
            leaveTimer.stop()
            // Touching the island acknowledges whatever it was showing.
            notificationSticky = false
        } else if (expanded || focusExpanded || clipboardOpen) {
            leaveTimer.restart()
        }
        // Resting on an activity keeps it open; leaving lets it go after the usual time.
        if (hovered && mode === "activity") {
            activityHeld = true
        } else if (!hovered && activityHeld) {
            activityHeld = false
            activityTimer.restart()
        }
    }

    Connections {
        target: App.osd

        function onTriggered() {
            if (island.expanded) {
                return // The dashboard already shows the same information.
            }
            osdTimer.restart()
        }

        function onDismissed() {
            osdTimer.stop()
        }
    }

    Connections {
        target: App.notifications

        function onArrived(notification) {
            if (App.debugState) {
                console.warn("atoll: notification from", notification.appName, "-", notification.summary)
            }
            if (island.expanded || (notification.transient ?? false)) {
                return
            }
            if (App.focus.state.quiet && !((notification.urgency ?? 1) >= 2 && Cfg.get("focus.allowCritical", true))) return
            island.currentNotification = notification
            island.notificationSticky = (notification.urgency ?? 1) >= 2
                    && (Cfg.notifications.criticalStaysOpen ?? true)
            notificationTimer.restart()
        }
    }

    Connections {
        target: App.activities

        function onAnnounced(item) {
            if (island.expanded) {
                return // The dashboard lists them already.
            }
            // On the lock screen only what the user is waiting for: alarms and meetings.
            if (island.locked && !["timer", "reminder", "meeting", "phone"].includes(item.source)) {
                return
            }
            if (App.focus.state.quiet && item.state !== "alarm") {
                return
            }
            island.announcedActivity = item.id
            island.activitySticky = item.state === "alarm"
            activityTimer.restart()
        }

        function onRemoved(id) {
            if (id === island.announcedActivity) {
                island.activitySticky = false
            }
        }
    }

    Connections {
        target: App.voice

        // Spoken from outside the assistant - a shortcut, say - so open it and ask.
        function onTranscribed(text) {
            if (!island.aiActive && island.aiEnabled) {
                App.ai.engage()
                if (Cfg.get("ai.voice.autoSend", true)) {
                    App.ai.ask(text)
                }
            }
        }
    }

    Connections {
        target: App.updates

        function onUpdateRequested(count) {
            // The assistant asks before anything runs as root; without it, a terminal does.
            if (island.aiEnabled && Cfg.get("updates.viaAssistant", true)) {
                App.ai.engage()
                App.ai.ask(qsTr("Please update the system - %1 package update(s) are waiting.").arg(count))
            } else {
                App.updates.runInTerminal()
            }
        }
    }

    Connections {
        target: App.media

        function onTrackChanged() {
            if (!(Cfg.media.showOnPlay ?? true) || island.expanded || !island.mediaPlaying) {
                return
            }
            mediaTimer.restart()
        }
    }

    Connections {
        target: App.ipc

        function onExpandRequested() {
            island.focusExpanded = false
            if (App.debugState) {
                console.warn("atoll: ipc expand")
            }
            island.expanded = island.canExpand
        }
        function onCollapseRequested() {
            island.focusExpanded = false
            island.expanded = false
        }
        function onToggleRequested() {
            if (island.focusExpanded) { island.focusExpanded = false; island.expanded = false; return }
            island.expanded = !island.expanded
        }
        function onActionRequested(id) {
            island.runAction(id, "ipc")
        }
        function onDismissRequested() {
            island.focusExpanded = false
            if (island.aiActive) {
                App.ai.dismiss()
            }
            island.expanded = false
            island.notificationSticky = false
            notificationTimer.stop()
            island.dismissActivity()
        }
    }

    Connections {
        target: App.shortcuts

        function onActivated(id) {
            island.runAction(id, "shortcut")
        }
    }

    Connections {
        target: App.lock

        function onLockedChanged() {
            if (island.locked) island.focusExpanded = false
            // Whatever was on screen belongs to the session that just went away.
            if (!island.canExpand) {
                island.expanded = false
            }
            if (island.lockedQuiet) {
                island.notificationSticky = false
                notificationTimer.stop()
            }
        }
    }

    Connections {
        target: App

        function onBusTapChanged() {
            if (!App.busTapActive) {
                busWarning.restart()
            }
        }
    }

    // Views are loaded rather than nested, so they cannot see the island they
    // are sitting in. The inset the corners demand is published where they can
    // read it, the same way the accent is.
    Binding {
        target: Theme
        property: "edgeInset"
        value: island.edgeInset
        restoreMode: Binding.RestoreNone
    }

    // The accent follows the current cover art unless the user pinned a colour.
    Binding {
        target: Theme
        property: "dynamicAccent"
        value: App.media.active && App.media.active.artUrl.length > 0 && App.media.active.accent.a > 0
               ? App.media.active.accent
               : Theme.accentFallback
        restoreMode: Binding.RestoreNone
    }

    // ---- content ---------------------------------------------------------
    Item {
        id: stack

        // The island tracks whichever loader is currently in front.
        property bool frontIsA: true
        property Item frontItem: frontIsA ? loaderA.item : loaderB.item
        property real contentWidth: frontItem ? Math.max(frontItem.implicitWidth, 0) : Cfg.collapsedWidth
        property real contentHeight: frontItem ? Math.max(frontItem.implicitHeight, 0) : Cfg.collapsedHeight

        property Component target: {
            switch (island.mode) {
            case "focusDetail":
                return focusDetailComponent
            case "focus":
                return focusComponent
            case "ai":
                return aiComponent
            case "office":
                return officeComponent
            case "share":
                return shareComponent
            case "expanded":
                return expandedComponent
            case "warning":
                return warningComponent
            case "osd":
                return osdComponent
            case "notification":
                return notificationComponent
            case "activity":
                return activityComponent
            case "clipboard":
                return clipboardComponent
            case "voice":
                return voiceComponent
            case "media":
                return island.hovered ? mediaHoverComponent : mediaComponent
            default:
                return idleComponent
            }
        }

        anchors.fill: parent
        clip: true

        onTargetChanged: {
            // Ping-pong the two loaders so the outgoing view can fade out
            // while the incoming one fades in.
            if (frontIsA) {
                loaderB.sourceComponent = target
            } else {
                loaderA.sourceComponent = target
            }
            frontIsA = !frontIsA
        }

        Component.onCompleted: loaderA.sourceComponent = target

        Loader {
            id: loaderA
            anchors.centerIn: parent
            width: parent.width
            height: parent.height
            opacity: stack.frontIsA ? 1 : 0
            visible: opacity > 0
            scale: stack.frontIsA ? 1 : 0.94

            Behavior on opacity {
                NumberAnimation {
                    duration: Theme.fast
                }
            }
            Behavior on scale {
                NumberAnimation {
                    duration: Theme.normal
                    easing.type: Easing.OutCubic
                }
            }
        }

        Loader {
            id: loaderB
            anchors.centerIn: parent
            width: parent.width
            height: parent.height
            opacity: stack.frontIsA ? 0 : 1
            visible: opacity > 0
            scale: stack.frontIsA ? 0.94 : 1

            Behavior on opacity {
                NumberAnimation {
                    duration: Theme.fast
                }
            }
            Behavior on scale {
                NumberAnimation {
                    duration: Theme.normal
                    easing.type: Easing.OutCubic
                }
            }
        }
    }

    // Concave shoulders let the hover panel grow out of the screen edge.
    Shape {
        x: -20
        y: Cfg.atBottom ? island.height - 20 : 0
        width: island.width + 40
        height: 20
        rotation: Cfg.atBottom ? 180 : 0
        opacity: island.notch && island.cleanSurface ? 1 : 0
        visible: opacity > 0
        antialiasing: true
        Behavior on opacity { NumberAnimation { duration: Theme.fast } }
        ShapePath {
            strokeWidth: -1
            fillColor: "#000000"
            startX: 0; startY: 0
            PathLine { x: 20; y: 0 }
            PathLine { x: 20; y: 20 }
            PathCubic { x: 0; y: 0; control1X: 20; control1Y: 6; control2X: 14; control2Y: 0 }
        }
        ShapePath {
            strokeWidth: -1
            fillColor: "#000000"
            startX: island.width + 40; startY: 0
            PathLine { x: island.width + 20; y: 0 }
            PathLine { x: island.width + 20; y: 20 }
            PathCubic { x: island.width + 40; y: 0; control1X: island.width + 20; control1Y: 6; control2X: island.width + 26; control2Y: 0 }
        }
    }

    // Optional hairline, drawn on top of the goo so it traces the real shape.
    Rectangle {
        anchors.fill: parent
        visible: Theme.border && !island.cleanSurface
        radius: island.cornerRadius
        topLeftRadius: island.topRadius
        topRightRadius: island.topRadius
        bottomLeftRadius: island.bottomRadius
        bottomRightRadius: island.bottomRadius
        color: "transparent"
        border.width: 1
        border.color: Theme.borderColor
        antialiasing: true
    }

    // ---- satellite -------------------------------------------------------
    Item {
        x: island.width + island.satelliteGap
        y: (island.height - island.satelliteSize) / 2
        width: island.satelliteSize
        height: island.satelliteSize
        visible: island.satelliteSize > 4
        opacity: island.satelliteVisible ? 1 : 0

        Behavior on opacity {
            NumberAnimation {
                duration: Theme.fast
            }
        }

        Spectrum {
            anchors.centerIn: parent
            height: parent.height * 0.42
            barWidth: 2
            spacing: 2
            limit: 4
        }
    }

    // ---- interaction -----------------------------------------------------
    //
    // A layer surface gets no keyboard unless it asks, and asking for one
    // permanently would swallow every shortcut in the session. So the island
    // takes the keyboard only while there is a text field on it, and gives it
    // straight back afterwards.
    onAiActiveChanged: if (targetWindow) {
        App.shell.setKeyboardFocus(targetWindow, aiActive || officeActive)
    }
    onOfficeActiveChanged: if (targetWindow) {
        App.shell.setKeyboardFocus(targetWindow, aiActive || officeActive)
    }

    Component.onDestruction: {
        if (targetWindow) App.shell.setKeyboardFocus(targetWindow, false)
        if (holdingQuickClose) App.listener.holdQuickClose(false)
    }

    HoverHandler {
        id: hoverHandler
    }

    // Files dragged onto the island are offered to whoever is nearby. The
    // island itself is the drop target, so it has to be the thing that grows
    // under the pointer - which is what turning the mode into "share" does.
    DropArea {
        id: dropZone
        anchors.fill: parent
        enabled: island.sharingEnabled
        keys: ["text/uri-list"]

        onEntered: drag => {
            if (!drag.hasUrls) {
                drag.accepted = false
                return
            }
            App.share.probe()
        }

        onDropped: drop => {
            if (!drop.hasUrls) {
                return
            }
            App.share.offer(drop.urls)
            drop.accept(Qt.CopyAction)
        }
    }

    /**
     * Run one action from Actions.qml. Every trigger ends up here - pointer,
     * global shortcut and `atollctl action` - so the mode guards stay with
     * the handlers and this only does what the action says.
     */
    /** Close the activity pop-up; an alarm on it is answered by closing it. */
    function dismissActivity() {
        clipboardOpen = false
        if (mode === "activity") {
            const front = App.activities.front
            if (front.state === "alarm") {
                App.activities.dismiss(front.id)
            }
        }
        activitySticky = false
        activityHeld = false
        activityTimer.stop()
    }

    function runAction(id, source) {
        if (App.debugState) {
            console.warn("atoll: action", id, "from", source)
        }
        switch (id) {
        case "none":
        case "peek":
            return
        case "expand":
            if (focusExpanded) {
                focusExpanded = false
                expanded = false
                return
            }
            expanded = !expanded && canExpand
            return
        case "collapse":
            focusExpanded = false
            expanded = false
            return
        case "dismiss":
            focusExpanded = false
            if (aiActive) {
                App.ai.dismiss()
            } else if (officeActive) {
                App.office.hide()
            } else if (mode === "share") {
                App.share.dismiss()
            }
            expanded = false
            notificationSticky = false
            notificationTimer.stop()
            dismissActivity()
            return
        case "clipboard":
            clipboardOpen = !clipboardOpen && !locked && (Cfg.modules.clipboard ?? true)
            if (clipboardOpen) expanded = false
            return
        case "voice":
            if (aiEnabled) {
                if (!aiActive) App.ai.engage()
                App.voice.toggle()
            }
            return
        case "timer":
            App.timers.start(Cfg.get("timers.defaultMinutes", 5) * 60, "")
            return
        case "askClipboard": {
            if (!aiEnabled || locked) return
            const latest = App.clipboard.recent(1)
            if (latest.length === 0) {
                App.osd.showText("edit-paste", qsTr("Nothing copied yet"))
                return
            }
            aiAttachment = latest[0].text
            expanded = false
            clipboardOpen = false
            App.ai.engage()
            return
        }
        case "colorPicker":
            expanded = false
            App.pickColor()
            return
        case "ringPhone": {
            const phone = App.phone.devices.find(d => d.reachable && d.canRing)
            if (phone) {
                App.phone.ring(phone.id)
                App.osd.showText("smartphone", qsTr("Ringing %1").arg(phone.name))
            } else {
                App.osd.showText("smartphone", qsTr("No phone in reach"))
            }
            return
        }
        case "powerProfile":
            App.quick.cycleProfile()
            return
        case "settings":
            App.openSettings()
            expanded = false
            return
        case "office":
            App.office.toggle()
            return
        case "officeOrPlayPause":
            if (App.office.active) {
                App.office.toggle()
            } else if (hasMedia) {
                App.media.active.playPause()
            }
            return
        case "assistant":
            if (aiEnabled) {
                App.ai.engage()
                expanded = false // The assistant takes the dashboard's place.
            }
            return
        case "playPause":
            if (hasMedia) App.media.active.playPause()
            return
        case "next":
            if (hasMedia) App.media.active.next()
            return
        case "previous":
            if (hasMedia) App.media.active.previous()
            return
        case "volumeUp":
            App.adjustVolume(Cfg.volumeStep)
            return
        case "volumeDown":
            App.adjustVolume(-Cfg.volumeStep)
            return
        case "focus":
            if (App.focus.state.active) {
                App.focus.stop()
            } else {
                App.focus.start()
            }
            return
        case "dnd":
            App.notifications.doNotDisturb = !App.notifications.doNotDisturb
            return
        case "handsFree":
            App.listener.setEnabled(!App.listener.enabled)
            App.osd.showText(App.listener.enabled ? "audio-input-microphone-muted" : "audio-input-microphone",
                             App.listener.enabled ? qsTr("Stopped listening")
                                                  : qsTr("Listening for “%1”").arg(Cfg.get("voice.wakeName", "Atoll")))
            return
        default:
            console.warn("atoll: unknown action", id)
        }
    }

    /** Actions that leave the island's layout alone, allowed over its own buttons. */
    function passive(id) {
        return ["office", "officeOrPlayPause", "playPause", "next", "previous",
                "volumeUp", "volumeDown", "dnd", "none"].includes(id)
    }

    TapHandler {
        id: leftTap
        acceptedButtons: Qt.LeftButton
        // With nothing on the long press, a held click is still not a click
        // after the usual hold interval.
        longPressThreshold: Cfg.control("longPress") === "none"
                            ? Qt.styleHints.mousePressAndHoldInterval / 1000
                            : Cfg.longPressMs / 1000

        onLongPressed: {
            clickTimer.stop()
            const action = Cfg.control("longPress")
            if (island.ownButtons && action !== "assistant") {
                return
            }
            island.runAction(action, "longPress")
        }

        /** True when the tap went to whatever the island is showing. */
        function claimed() {
            if (island.aiInBackground) {
                // Whatever it is doing, the user wants to see it again.
                App.ai.bringToFront()
                return true
            }
            if (island.ownButtons) {
                return true // Those views have their own buttons.
            }
            if (island.mode === "notification") {
                island.notificationSticky = false
                notificationTimer.stop()
                return true
            }
            return false
        }

        onTapped: {
            if (claimed()) {
                clickTimer.stop()
                return
            }
            // A single click only waits for a second one when the second one
            // means something; otherwise it acts on release.
            if (Cfg.control("doubleClick") === "none") {
                island.runAction(Cfg.control("click"), "click")
            } else if (clickTimer.running) {
                clickTimer.stop()
                island.runAction(Cfg.control("doubleClick"), "doubleClick")
            } else {
                clickTimer.restart()
            }
        }
    }

    Timer {
        id: clickTimer
        interval: Qt.styleHints.mouseDoubleClickInterval
        onTriggered: if (!island.ownButtons) {
            island.runAction(Cfg.control("click"), "click")
        }
    }

    TapHandler {
        acceptedButtons: Qt.MiddleButton

        // Whether this press/release pair was routed to the office rather
        // than to the configured action, decided fresh each press.
        property bool officeHandled: false
        // When the office was opened by this press, so release can tell a
        // quick toggle-click from a long peek-hold.
        property real pressedAt: 0

        function officeAction() {
            const action = Cfg.control("middleClick")
            return action === "office" || (action === "officeOrPlayPause" && App.office.active)
        }

        onPressedChanged: {
            if (!pressed) {
                if (officeHandled && pressedAt > 0 && Date.now() - pressedAt > 350) {
                    App.office.hide() // held past the peek threshold
                }
                officeHandled = false
                pressedAt = 0
                return
            }
            officeHandled = officeAction()
            if (!officeHandled) {
                return
            }
            if (App.office.open) {
                App.office.hide() // pressing again while it is already open
            } else {
                App.office.show()
                pressedAt = Date.now()
            }
        }

        onTapped: {
            if (officeAction()) {
                return // already handled on press/release above
            }
            const action = Cfg.control("middleClick")
            if (island.ownButtons && !island.passive(action)) {
                return
            }
            island.runAction(action, "middleClick")
        }
    }

    TapHandler {
        acceptedButtons: Qt.RightButton
        onTapped: {
            if (island.mode === "ai") {
                App.ai.dismiss()
                return
            }
            if (island.mode === "share") {
                App.share.dismiss()
                return
            }
            if (island.mode === "office") {
                return
            }
            island.runAction(Cfg.control("rightClick"), "rightClick")
        }
    }

    WheelHandler {
        // Anything but a volume step fires once per flick of the wheel: a
        // gesture ends after this long without another wheel event.
        readonly property int gestureGap: 400
        property real lastEvent: 0
        property string lastAction: ""

        enabled: (Cfg.control("scrollUp") !== "none" || Cfg.control("scrollDown") !== "none")
                 && island.mode !== "ai" && island.mode !== "office"
                 && island.mode !== "expanded" && island.mode !== "focusDetail"
        acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
        onWheel: event => {
            if (event.angleDelta.y === 0) {
                return
            }
            const action = Cfg.control(event.angleDelta.y > 0 ? "scrollUp" : "scrollDown")
            if (action === "volumeUp" || action === "volumeDown") {
                island.runAction(action, "scroll")
                return
            }
            const now = Date.now()
            const fresh = now - lastEvent > gestureGap || action !== lastAction
            lastEvent = now
            lastAction = action
            if (fresh) {
                island.runAction(action, "scroll")
            }
        }
    }

    // ---- view components -------------------------------------------------
    Component {
        id: focusDetailComponent
        FocusView {
            keyboardWindow: island.targetWindow
            onBackRequested: { island.expanded = true; island.focusExpanded = false }
        }
    }
    Component {
        id: focusComponent
        FocusView { compact: true }
    }

    Component {
        id: idleComponent
        IdleView {}
    }

    Component {
        id: osdComponent
        OsdView {}
    }

    Component {
        id: mediaHoverComponent
        MediaHoverView {}
    }

    Component {
        id: mediaComponent
        MediaView {
            interactive: island.hovered
        }
    }

    Component {
        id: notificationComponent
        NotificationView {
            notification: island.currentNotification
            keyboardWindow: island.targetWindow
            onHoldRequested: island.notificationSticky = true
            onDismissRequested: {
                island.notificationSticky = false
                notificationTimer.stop()
            }
        }
    }

    Component {
        id: activityComponent
        ActivityView {
            leading: island.announcedActivity
        }
    }

    Component {
        id: voiceComponent
        VoiceView {}
    }

    Component {
        id: clipboardComponent
        ClipboardView {
            onCloseRequested: island.clipboardOpen = false
        }
    }

    Component {
        id: expandedComponent
        ExpandedView {
            onCollapseRequested: island.expanded = false
            onFocusRequested: { island.focusExpanded = true; island.expanded = false }
        }
    }

    Component {
        id: shareComponent
        ShareView {
            dragging: island.dragActive
        }
    }

    Component {
        id: aiComponent
        AiView {
            attachment: island.aiAttachment
            onAttachmentUsed: island.aiAttachment = ""
            onDismissRequested: App.ai.dismiss()
        }
    }

    Component {
        id: warningComponent
        CallToActionView {}
    }

    Component {
        id: officeComponent
        OfficeView {}
    }

    // ---- "you can answer" ---------------------------------------------
    // A soft ring in the assistant's colour while the island listens without
    // waiting for its name: a question is up, or an answer may be followed up.
    Rectangle {
        id: talkBackRing
        readonly property bool on: App.listener.state === "listening" && island.mode !== "voice"
        anchors.fill: parent
        radius: island.cornerRadius
        color: "transparent"
        border.width: 2
        border.color: Theme.assistantTint
        visible: opacity > 0
        opacity: on ? 0.35 + 0.65 * glow : 0
        z: 100

        property real glow: 0.5
        SequentialAnimation on glow {
            running: talkBackRing.on
            loops: Animation.Infinite
            NumberAnimation { to: 1; duration: 700; easing.type: Easing.InOutSine }
            NumberAnimation { to: 0.3; duration: 700; easing.type: Easing.InOutSine }
        }
        Behavior on opacity {
            NumberAnimation { duration: Theme.fast }
        }

        // A small microphone at the edge, so the ring reads as "talk to me".
        Rectangle {
            anchors.right: parent.right
            anchors.rightMargin: Math.max(6, island.cornerRadius * 0.45)
            anchors.top: parent.top
            anchors.topMargin: 4
            width: 18
            height: 18
            radius: 9
            color: Theme.assistantTint

            IconImage {
                anchors.centerIn: parent
                width: 11
                height: 11
                names: ["audio-input-microphone-symbolic", "audio-input-microphone"]
            }
        }
    }
}
