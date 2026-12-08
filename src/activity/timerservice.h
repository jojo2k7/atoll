/*
 * SPDX-FileCopyrightText: 2026 The Atoll contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include <QAudioOutput>
#include <QDateTime>
#include <QHash>
#include <QMediaPlayer>
#include <QObject>
#include <QSet>
#include <QTimer>
#include <QtQml/qqmlregistration.h>

class ActivityModel;
class Config;

/**
 * Kitchen timers: as many as are wanted, each a countdown on the island and an
 * alarm at the end that stays until somebody answers it. Separate from focus
 * sessions on purpose - the pasta does not care about the pomodoro.
 *
 * Reminders are the same alarm at a time of day rather than after a while.
 * They stay out of sight until they are due, and they are written to disk, so
 * one set for tomorrow morning survives a restart tonight.
 */
class TimerService : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Accessed through App.timers")

public:
    TimerService(Config *config, ActivityModel *activities, QObject *parent = nullptr);

    /** Start one; returns its id ("timer:3"). */
    Q_INVOKABLE QString start(int seconds, const QString &label = {});
    /** "10m", "90s", "1h30m", "5" (minutes) or "12:30" (minutes:seconds). */
    Q_INVOKABLE QString startText(const QString &duration, const QString &label = {});
    Q_INVOKABLE void cancel(const QString &id);
    Q_INVOKABLE void extend(const QString &id, int seconds);
    /** One line per timer and reminder, for `atollctl timer list`. */
    Q_INVOKABLE QString list() const;

    /** "15:30", "3pm", "in 20m", "tomorrow 9:00", "2026-12-24 18:00". Answers the id or "error: ...". */
    Q_INVOKABLE QString remind(const QString &when, const QString &label);
    /** Load the saved reminders and start their clocks; only the island does this. */
    void startReminders();

    /** Seconds, or -1 when the text is not a duration. */
    static int parseDuration(const QString &text);
    /** When "when" means, seen from now; invalid when it means nothing. */
    static QDateTime parseWhen(const QString &when, const QDateTime &now);

private:
    struct Running {
        QString label;
        int seconds = 0;
        qint64 endsAt = 0;
        QTimer *timer = nullptr;
    };

    struct Reminder {
        QString label;
        QDateTime at;
    };

    void publish(const QString &id);
    void ring(const QString &id);
    void playAlarm();
    void fireDueReminders();
    void scheduleReminders();
    void saveReminders() const;
    QString remindersFile() const;
    void silence();
    void onAction(const QString &id, const QString &source, const QString &action);

    Config *m_config;
    ActivityModel *m_activities;
    QHash<QString, Running> m_timers;
    QHash<QString, Reminder> m_reminders;
    QTimer m_reminderClock;
    bool m_remindersLoaded = false;
    /** Alarms still ringing, by id: the sound stops when the last is answered. */
    QSet<QString> m_ringing;
    int m_next = 1;
    QMediaPlayer m_player;
    QAudioOutput m_output;
    QTimer m_soundLimit;
};
