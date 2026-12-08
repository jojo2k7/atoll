// SPDX-FileCopyrightText: 2026 The Atoll contributors
// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import Atoll

SettingsPage {
    title: qsTr("Lamps")
    description: qsTr("Let the room react to the desktop through a Zigbeeee bridge: notifications flash the lamps, music tints them with the album art and a live camera turns them red. The bridge remembers how the lamps looked and puts them back afterwards.")

    SettingsGroup {
        title: qsTr("Bridge")

        BoolSetting {
            label: qsTr("Control lamps")
            key: "lamps.enabled"
            defaultValue: false
        }

        TextSetting {
            label: qsTr("Bridge address")
            description: qsTr("Where Zigbeeee's web UI runs.")
            key: "lamps.url"
            defaultValue: "http://127.0.0.1:8080"
            placeholder: "http://127.0.0.1:8080"
        }

        TextSetting {
            label: qsTr("Lamps")
            description: qsTr("A group name, a device name, \"group:<id>\" or an IEEE address. A group switches every lamp at the same instant.")
            key: "lamps.target"
            defaultValue: "Ceiling"
            placeholder: "Ceiling"
        }

        BoolSetting {
            label: qsTr("Only when they are on")
            description: qsTr("Effects never switch on lamps that are off, so a message at night does not light up the room.")
            key: "lamps.onlyIfOn"
            defaultValue: true
        }

        SettingRow {
            label: qsTr("Try it")
            description: App.lamps.reachable
                         ? (App.lamps.lastError === "" ? qsTr("Flashes the lamps twice.") : App.lamps.lastError)
                         : qsTr("Bridge not reachable: %1").arg(App.lamps.lastError)
            last: true

            PushButton {
                text: qsTr("Flash")
                onClicked: App.lamps.test("")
            }
        }
    }

    SettingsGroup {
        title: qsTr("Notifications")

        BoolSetting {
            label: qsTr("Flash on notifications")
            description: qsTr("Silent while Do not disturb is on. Progress updates and the music player's own track announcements never flash.")
            key: "lamps.notifications"
            defaultValue: true
        }

        ChoiceSetting {
            label: qsTr("Colour")
            description: qsTr("\"From the app\" uses the app's brand colour (Discord blurple, WhatsApp green...), then the colour of the notification's picture.")
            key: "lamps.notificationColor"
            defaultValue: "auto"
            options: [
                { value: "auto", label: qsTr("From the app") },
                { value: "#5aa2ff", label: qsTr("Blue") },
                { value: "#bf5af2", label: qsTr("Violet") },
                { value: "#ffd60a", label: qsTr("Yellow") },
                { value: "#ffffff", label: qsTr("White") }
            ]
        }

        ColorSetting {
            label: qsTr("Urgent")
            description: qsTr("Critical notifications flash at least three times in this colour.")
            key: "lamps.criticalColor"
            defaultValue: "#ff2d55"
        }

        NumberSetting {
            label: qsTr("Flashes")
            key: "lamps.flashCount"
            defaultValue: 1
            from: 1
            to: 5
        }

        NumberSetting {
            label: qsTr("Flash brightness")
            description: qsTr("0 keeps the lamps' current brightness.")
            key: "lamps.flashBrightness"
            defaultValue: 0
            from: 0
            to: 254
            step: 10
        }

        ListSetting {
            label: qsTr("Never flash for")
            description: qsTr("Application names, comma separated.")
            key: "lamps.ignoredApps"
            placeholder: qsTr("Steam, KDE Connect")
            last: true
        }
    }

    SettingsGroup {
        title: qsTr("Music")

        BoolSetting {
            label: qsTr("Colour from the album art")
            description: qsTr("While something plays, the lamps take the cover's dominant colour and change with every track.")
            key: "lamps.music"
            defaultValue: true
        }

        SliderSetting {
            label: qsTr("Fade")
            key: "lamps.musicTransition"
            defaultValue: 1.5
            from: 0
            to: 5
            step: 0.1
            decimals: 1
            suffix: " s"
        }

        NumberSetting {
            label: qsTr("Back to normal after")
            description: qsTr("How long playback has to stay paused before the lamps return to how they were.")
            key: "lamps.musicReleaseDelay"
            defaultValue: 8
            from: 0
            to: 300
            suffix: " s"
            last: true
        }
    }

    SettingsGroup {
        title: qsTr("On air")

        ChoiceSetting {
            label: qsTr("Glow while recording")
            key: "lamps.onAir"
            defaultValue: "camera"
            options: [
                { value: "off", label: qsTr("Off") },
                { value: "camera", label: qsTr("Camera") },
                { value: "any", label: qsTr("Camera or mic") }
            ]
        }

        ColorSetting {
            label: qsTr("Colour")
            key: "lamps.onAirColor"
            defaultValue: "#ff3b30"
            last: true
        }
    }
}
