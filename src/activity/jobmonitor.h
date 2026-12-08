/*
 * SPDX-FileCopyrightText: 2026 The Atoll contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include <QHash>
#include <QObject>
#include <QStringList>
#include <QUrl>

struct DBusMessageInfo;
class ActivityModel;
class Config;

/**
 * Copies, moves, downloads and other long jobs, as Plasma hears about them.
 *
 * KIO (Dolphin, Discover, the browser integration and anything else built on
 * KJob) reports progress to plasmashell's JobViewServer, one object per job,
 * by calling update() on it. Watching those calls on the bus tap gives the
 * island the same jobs Plasma's own popup shows, without owning the service
 * or asking anybody to report twice.
 */
class JobMonitor : public QObject
{
    Q_OBJECT

public:
    JobMonitor(Config *config, ActivityModel *activities, QObject *parent = nullptr);

    static QStringList matchRules();
    /** Feed a message from the bus tap. Returns true if it was ours. */
    bool handleMessage(const DBusMessageInfo &message);

private:
    struct Job {
        QString app;
        QString title;
        QString info;
        QString item;
        int percent = -1;
        qulonglong processedBytes = 0;
        qulonglong totalBytes = 0;
        qulonglong speed = 0;
        QUrl destination;
        bool suspended = false;
        bool published = false;
    };

    void apply(const QString &key, const QVariantMap &properties);
    void publish(const QString &key);
    void terminate(const QString &key, uint errorCode, const QString &message);
    void onAction(const QString &id, const QString &source, const QString &action);

    Config *m_config;
    ActivityModel *m_activities;
    /** By "sender path": the object a job's updates go to. */
    QHash<QString, Job> m_jobs;
    /** The app a client last asked for a view for, until its first update names the path. */
    QHash<QString, QString> m_pendingApp;
    /** Where a finished job put its files, for the "Open" button. */
    QHash<QString, QUrl> m_finishedAt;
};
