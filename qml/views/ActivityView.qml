// SPDX-FileCopyrightText: 2026 The Atoll contributors
// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import Atoll

/**
 * Live activities, popped open: the one that just changed on top, and up to
 * two more under it, each with its own buttons. It opens when something
 * starts or finishes, stays while the pointer is on it, and an alarm keeps it
 * open until it is answered.
 */
Item {
    id: view

    /** Shown first: the activity that opened the view. */
    property string leading: ""

    readonly property var shown: {
        const all = App.activities.items
        const first = all.filter(a => a.id === view.leading)
        const rest = all.filter(a => a.id !== view.leading)
        return first.concat(rest).slice(0, 3)
    }

    implicitHeight: column.implicitHeight + 24
    implicitWidth: Math.min(Cfg.maxWidth, Math.max(320, column.implicitWidth + Math.max(34, Theme.edgeInset * 2)))

    Column {
        id: column
        anchors.centerIn: parent
        spacing: 8

        Repeater {
            model: view.shown
            delegate: ActivityRow {
                required property var modelData
                activity: modelData
                showThumbnail: !App.lock.locked
            }
        }
    }
}
