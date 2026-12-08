/*
 * SPDX-FileCopyrightText: 2026 The Atoll contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include <QString>
#include <QStringList>
#include <QVariantMap>

/**
 * What a spoken sentence means, without any audio involved.
 *
 * Two questions: did somebody call the island by its name (and what did they
 * say after it), and is what they said something the island does itself -
 * "pause", "yes", "the second one", "timer for ten minutes" - or a question
 * for the assistant. English and German; anything not recognised goes to the
 * assistant unchanged, which understands everything else.
 */
namespace VoiceCommands
{
struct Wake {
    bool woke = false;
    /** What followed the name, as it was written: the command, if any. */
    QString rest;
};

/** Lower case, punctuation gone, whisper's "(music)" and "[BLANK_AUDIO]" gone. */
QString normalize(const QString &text);

/** Whether `text` opens with one of `names` (allowing "hey", small misspellings). */
Wake wake(const QString &text, const QStringList &names);

/**
 * "Stop", "close", "close the menu", "that's all", "schließen", "danke": a
 * short sentence that only means "put it away". Heard without the name while
 * something is open or the island is talking.
 */
bool isClose(const QString &text);

/** Seconds in "ten minutes", "zehn Minuten", "1 hour and a half"; -1 if not a duration. */
int spokenDuration(const QString &text);

/**
 * What to do. `context`: aiState, aiBusy, choices [{id,label}], alarm,
 * canReply. The answer always has "intent"; the rest depends on it:
 *   allow {remember}, deny, choose {id}, snooze, dismissAlarm, close {cancel},
 *   startOver, background, play, pause, next, previous, volumeUp, volumeDown,
 *   mute, timer {seconds, label}, cancelTimers, remind {when, text},
 *   dnd {on}, ringPhone, colorPicker, dashboard, clipboard, askClipboard {text},
 *   reply {text}, stopListening, ask {text}
 */
QVariantMap interpret(const QString &text, const QVariantMap &context);
}
