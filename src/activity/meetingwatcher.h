/*
 * SPDX-FileCopyrightText: 2026 The Atoll contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include <QHash>
#include <QObject>
#include <QSet>
#include <QTimer>

class ActivityModel;
class CalendarService;
class Config;

/**
 * A Join button just before a call starts. The calendar already knows when
 * the meeting is and, for most invitations, where it happens; this turns the
 * minute before it into one tap instead of a hunt through an email.
 */
class MeetingWatcher : public QObject
{
    Q_OBJECT

public:
    MeetingWatcher(Config *config, CalendarService *calendar, ActivityModel *activities, QObject *parent = nullptr);

    void start();

private:
    void check();
    void onAction(const QString &id, const QString &source, const QString &action);

    Config *m_config;
    CalendarService *m_calendar;
    ActivityModel *m_activities;
    QTimer m_tick;
    /** Meetings already offered, so a dismissed one stays dismissed. */
    QSet<QString> m_offered;
    QHash<QString, QString> m_urls;
};
