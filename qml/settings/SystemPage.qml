// SPDX-FileCopyrightText: 2026 The Atoll contributors
// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import Atoll

SettingsPage {
    title: qsTr("System & Phone")
    description: qsTr("How the machine is doing, the switches people reach for most, a volume for every app, and a paired phone through KDE Connect.")

    SettingsGroup {
        title: qsTr("Live stats")

        BoolSetting {
            label: qsTr("In the dashboard")
            description: qsTr("CPU, memory and GPU load with temperatures. Read once a second while the dashboard is open, and not at all otherwise.")
            key: "stats.inDashboard"
            defaultValue: true
        }

        BoolSetting {
            label: qsTr("On the resting pill")
            description: qsTr("A small CPU / RAM line beside the clock. Keeps sampling once a second for as long as it shows.")
            key: "stats.onPill"
            defaultValue: false
        }

        BoolSetting {
            label: qsTr("Include the GPU on the pill")
            key: "stats.pillGpu"
            defaultValue: true
            last: true
        }
    }

    SettingsGroup {
        title: qsTr("Health alerts")

        BoolSetting {
            label: qsTr("Warn when something is wrong")
            description: qsTr("A disk nearly full, memory nearly gone, or the CPU or GPU hot for two minutes. Once per problem, again only after it has cleared.")
            key: "health.enabled"
            defaultValue: true
        }

        NumberSetting {
            label: qsTr("Disk space below")
            key: "health.diskFreePercent"
            defaultValue: 5
            from: 1
            to: 30
            step: 1
            suffix: " %"
        }

        NumberSetting {
            label: qsTr("Memory use above")
            key: "health.memoryPercent"
            defaultValue: 92
            from: 70
            to: 99
            step: 1
            suffix: " %"
        }

        NumberSetting {
            label: qsTr("Too hot at")
            key: "health.hotCelsius"
            defaultValue: 90
            from: 60
            to: 110
            step: 1
            suffix: " °C"
            last: true
        }
    }

    SettingsGroup {
        title: qsTr("Dashboard switches")

        BoolSetting {
            label: qsTr("Power profile")
            description: qsTr("Saver, balanced or performance, through power-profiles-daemon.")
            key: "toggles.powerProfile"
            defaultValue: true
        }

        BoolSetting {
            label: qsTr("Night Light")
            description: qsTr("Pauses and resumes it. Its schedule and warmth stay in System Settings.")
            key: "toggles.nightLight"
            defaultValue: true
        }

        BoolSetting {
            label: qsTr("VPN")
            description: qsTr("Connects or disconnects the first VPN or WireGuard profile NetworkManager knows.")
            key: "toggles.vpn"
            defaultValue: true
        }

        BoolSetting {
            label: qsTr("Colour picker")
            description: qsTr("Click any pixel on screen; its hex code is copied. Also an action under Controls.")
            key: "toggles.colorPicker"
            defaultValue: true
        }

        BoolSetting {
            label: qsTr("Volume for each app")
            description: qsTr("A slider for every app playing sound.")
            key: "audio.appVolumes"
            defaultValue: true
        }

        BoolSetting {
            label: qsTr("Announce network changes")
            description: qsTr("Going offline, coming back, and a VPN connecting or dropping.")
            key: "osd.network"
            defaultValue: true
            last: true
        }
    }

    SettingsGroup {
        title: qsTr("Phone")

        BoolSetting {
            label: qsTr("Use KDE Connect")
            description: qsTr("The paired phone's battery, a button to make it ring, and \"To phone\" on screenshots and downloads. Needs KDE Connect on both sides.")
            key: "phone.enabled"
            defaultValue: true
        }

        BoolSetting {
            label: qsTr("Show in the dashboard")
            key: "phone.inDashboard"
            defaultValue: true
        }

        BoolSetting {
            label: qsTr("Incoming calls")
            description: qsTr("Who is calling, with a button to silence the ringer. Android only: the iPhone app does not pass calls on.")
            key: "phone.calls"
            defaultValue: true
        }

        BoolSetting {
            label: qsTr("Low battery")
            key: "phone.lowBattery"
            defaultValue: true
            last: true
        }
    }
}
