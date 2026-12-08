/*
 * SPDX-FileCopyrightText: 2026 The Atoll contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include <QHash>
#include <QObject>
#include <QTimer>

class ActivityModel;
class Config;
class SystemMonitor;

/**
 * Says so when the machine is in trouble: a disk nearly full, memory nearly
 * gone, a CPU or GPU running too hot for too long. One alert per problem,
 * and not again until it has cleared - nobody needs to be told twice that the
 * disk is full.
 */
class HealthMonitor : public QObject
{
    Q_OBJECT

public:
    HealthMonitor(Config *config, SystemMonitor *stats, ActivityModel *activities, QObject *parent = nullptr);

    void start();

private:
    void check();
    /** Raise or clear one alert. `hot` must hold for `sustainFor` checks in a row. */
    void judge(const QString &key, bool bad, bool clear, int sustainFor, const QString &icon, const QString &title,
               const QString &text);

    Config *m_config;
    SystemMonitor *m_stats;
    ActivityModel *m_activities;
    QTimer m_tick;
    /** How many checks in a row each problem has been there; -1 once announced. */
    QHash<QString, int> m_streak;
};
