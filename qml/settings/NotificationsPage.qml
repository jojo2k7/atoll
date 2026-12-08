// SPDX-FileCopyrightText: 2026 The Atoll contributors
// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import Atoll

SettingsPage {
    title: qsTr("Notifications")
    id: page

    property string daemon: App.notificationDaemon()

    description: qsTr("Atoll is your notification daemon when nothing else is: apps talk to it directly, and actions and replies reach them. When another daemon runs, Atoll mirrors it instead.")

    SettingsGroup {
        title: qsTr("Daemon")

        ChoiceSetting {
            label: qsTr("Be the notification daemon")
            description: qsTr("\"When free\" takes over only if no other daemon runs and steps aside for one that starts later. \"Always\" takes the job from a running daemon. \"Never\" only mirrors.")
            key: "notifications.server"
            defaultValue: "auto"
            options: [
                { value: "auto", label: qsTr("When free") },
                { value: "always", label: qsTr("Always") },
                { value: "never", label: qsTr("Never") }
            ]
        }

        SettingRow {
            label: qsTr("Currently answering")
            description: page.daemon === "" ? qsTr("Nobody - notifications are being lost. Start the island, or pick \"When free\".")
                         : page.daemon === "Atoll" ? qsTr("Atoll. Notifications come straight to the island.")
                         : qsTr("%1. Atoll is mirroring it.").arg(page.daemon)
            last: true

            PushButton {
                text: qsTr("Check")
                onClicked: page.daemon = App.notificationDaemon()
            }
        }
    }

    SettingsGroup {
        title: qsTr("On the island")

        NumberSetting {
            label: qsTr("On screen for")
            key: "notifications.timeout"
            defaultValue: 5000
            from: 500
            to: 60000
            step: 500
            suffix: " ms"
        }

        BoolSetting {
            label: qsTr("Keep urgent ones open")
            description: qsTr("Critical notifications stay until they are acknowledged.")
            key: "notifications.criticalStaysOpen"
            defaultValue: true
        }

        NumberSetting {
            label: qsTr("Body lines")
            key: "notifications.maxBodyLines"
            defaultValue: 3
            from: 0
            to: 10
        }

        BoolSetting {
            label: qsTr("Show actions")
            description: qsTr("Buttons a notification offers. They always work while Atoll is the daemon; when mirroring, Atoll can only re-broadcast them and some senders ignore that.")
            key: "notifications.showActions"
            defaultValue: true
        }


        BoolSetting {
            label: qsTr("Do not disturb")
            description: qsTr("The island collects notifications silently. The same switch sits in the dashboard.")
            key: "notifications.dnd"
            defaultValue: false
            last: true
        }
    }

    SettingsGroup {
        title: qsTr("Filtering")

        ListSetting {
            label: qsTr("Ignored apps")
            description: qsTr("Application names as they appear in the notification, comma separated.")
            key: "notifications.ignoredApps"
            placeholder: qsTr("Spotify, Steam")
            last: true
        }
    }

    SettingsGroup {
        title: qsTr("Plumbing")

        BoolSetting {
            label: qsTr("Track notification ids")
            description: qsTr("Only matters while mirroring another daemon: pairs each observed call with its reply so notifications can be closed from the island. Takes effect on restart.")
            key: "notifications.trackIds"
            defaultValue: true
            last: true
        }
    }
}
