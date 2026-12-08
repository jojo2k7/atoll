// SPDX-FileCopyrightText: 2026 The Atoll contributors
// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import Atoll

SettingsPage {
    title: qsTr("Live Activities")
    description: qsTr("Things that are happening right now keep a face on the island until they are over: copies and downloads, timers, a screenshot just taken, a meeting about to start, and anything a script reports with atollctl live.")

    SettingsGroup {
        title: qsTr("On the island")

        NumberSetting {
            label: qsTr("Pop-up time")
            description: qsTr("How long the island opens when an activity starts or finishes. Resting the pointer on it keeps it open.")
            key: "activities.showSeconds"
            defaultValue: 5
            from: 2
            to: 30
            step: 1
            suffix: " s"
        }

        BoolSetting {
            label: qsTr("Show on the resting pill")
            description: qsTr("A countdown, a progress ring or the activity's icon beside the clock.")
            key: "idle.showActivities"
            defaultValue: true
        }

        BoolSetting {
            label: qsTr("Show in the dashboard")
            key: "activities.inDashboard"
            defaultValue: true
            last: true
        }
    }

    SettingsGroup {
        title: qsTr("Copies and downloads")

        BoolSetting {
            label: qsTr("Follow file jobs")
            description: qsTr("Copies, moves and downloads that Dolphin, Discover and other KDE apps report to Plasma.")
            key: "activities.jobs"
            defaultValue: true
        }

        BoolSetting {
            label: qsTr("Announce when they finish")
            key: "activities.announceJobs"
            defaultValue: true
        }

        BoolSetting {
            label: qsTr("Browser downloads")
            description: qsTr("Firefox and Chrome do not tell Plasma about their downloads. Atoll watches the downloads folder for them instead, and offers Open, Show and Send when one lands.")
            key: "downloads.watch"
            defaultValue: true
        }

        TextSetting {
            label: qsTr("Downloads folder")
            description: qsTr("Empty means the one set in System Settings.")
            key: "downloads.folder"
            defaultValue: ""
            placeholder: "~/Downloads"
            last: true
        }
    }

    SettingsGroup {
        title: qsTr("Timers")

        NumberSetting {
            label: qsTr("Default length")
            description: qsTr("For the \"Start a timer\" action. `atollctl timer 10m pasta` starts any other, and `atollctl remind 15:30 call the dentist` sets a reminder for a time of day.")
            key: "timers.defaultMinutes"
            defaultValue: 5
            from: 1
            to: 240
            step: 1
            suffix: " min"
        }

        BoolSetting {
            label: qsTr("Ring when done")
            key: "timers.sound"
            defaultValue: true
        }

        NumberSetting {
            label: qsTr("Alarm volume")
            key: "timers.volume"
            defaultValue: 70
            from: 0
            to: 100
            step: 5
            suffix: " %"
        }

        TextSetting {
            label: qsTr("Alarm sound")
            description: qsTr("A sound file. Empty plays the desktop's alarm clock sound.")
            key: "timers.soundFile"
            defaultValue: ""
            placeholder: "/usr/share/sounds/freedesktop/stereo/alarm-clock-elapsed.oga"
            last: true
        }
    }

    SettingsGroup {
        title: qsTr("Screenshots")

        BoolSetting {
            label: qsTr("Preview new screenshots")
            description: qsTr("A thumbnail to drag into a chat or a document, with Copy, Send and Open.")
            key: "screenshots.preview"
            defaultValue: true
        }

        TextSetting {
            label: qsTr("Folder")
            description: qsTr("Empty uses the folder Spectacle saves into.")
            key: "screenshots.folder"
            defaultValue: ""
            placeholder: "~/Pictures/Screenshots"
        }

        NumberSetting {
            label: qsTr("Preview time")
            key: "screenshots.previewSeconds"
            defaultValue: 8
            from: 3
            to: 60
            step: 1
            suffix: " s"
            last: true
        }
    }

    SettingsGroup {
        title: qsTr("Meetings")

        BoolSetting {
            label: qsTr("Join button")
            description: qsTr("Before an event with a Meet, Zoom, Teams, Webex or Jitsi link, the island offers to join it.")
            key: "calendar.joinButton"
            defaultValue: true
        }

        NumberSetting {
            label: qsTr("How early")
            key: "calendar.joinLeadMinutes"
            defaultValue: 2
            from: 0
            to: 30
            step: 1
            suffix: " min"
            last: true
        }
    }

    SettingsGroup {
        title: qsTr("System updates")

        BoolSetting {
            label: qsTr("Check for updates")
            description: qsTr("Asks the package mirrors (and the AUR, with paru or yay) what is new, using a separate copy of the package database. Off by default because it is a network request Atoll would not make otherwise.")
            key: "updates.enabled"
            defaultValue: false
        }

        NumberSetting {
            label: qsTr("Every")
            key: "updates.intervalHours"
            defaultValue: 6
            from: 1
            to: 48
            step: 1
            suffix: " h"
        }

        BoolSetting {
            label: qsTr("Include the AUR")
            key: "updates.aur"
            defaultValue: true
        }

        BoolSetting {
            label: qsTr("Update through the assistant")
            description: qsTr("\"Update\" asks the assistant, which still asks you before anything runs as root. Off, or with the assistant turned off, it opens a terminal instead.")
            key: "updates.viaAssistant"
            defaultValue: true
            last: true
        }
    }

    SettingsGroup {
        title: qsTr("Small announcements")

        BoolSetting {
            label: qsTr("Charger plugged in or out")
            key: "osd.charger"
            defaultValue: true
        }

        BoolSetting {
            label: qsTr("Bluetooth devices")
            description: qsTr("When headphones or a mouse connect, with their battery level, and when it runs low.")
            key: "osd.bluetoothDevices"
            defaultValue: true
        }

        BoolSetting {
            label: qsTr("Caps Lock")
            key: "osd.capsLock"
            defaultValue: true
        }

        BoolSetting {
            label: qsTr("Num Lock")
            key: "osd.numLock"
            defaultValue: false
            last: true
        }
    }

    SettingsGroup {
        title: qsTr("Weather")

        BoolSetting {
            label: qsTr("Rain alerts")
            description: qsTr("When it is dry now but rain is due within the hour. Needs the weather on the resting pill (Content), which is what fetches the forecast.")
            key: "weather.rainAlerts"
            defaultValue: true
            last: true
        }
    }

    SettingsGroup {
        title: qsTr("Clipboard")

        BoolSetting {
            label: qsTr("Clipboard history")
            description: qsTr("The \"Clipboard history\" action shows the last few things copied, from Plasma's own history. Bind it to a click or a shortcut under Controls.")
            key: "modules.clipboard"
            defaultValue: true
        }

        NumberSetting {
            label: qsTr("Entries")
            key: "clipboard.entries"
            defaultValue: 6
            from: 3
            to: 15
            step: 1
            last: true
        }
    }
}
