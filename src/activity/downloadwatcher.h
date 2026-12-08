/*
 * SPDX-FileCopyrightText: 2026 The Atoll contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include <QFileSystemWatcher>
#include <QHash>
#include <QObject>
#include <QSet>
#include <QTimer>

class ActivityModel;
class Config;
class PhoneService;
class ShareService;

/**
 * Downloads from browsers that do not tell Plasma about them.
 *
 * Firefox and Chromium write to a temporary name (".part", ".crdownload")
 * and rename it when they are done. Watching the downloads folder for those
 * names gives the island a "Downloading" activity while one grows and a
 * "Downloaded" one with Open, Show and Send buttons when it lands.
 */
class DownloadWatcher : public QObject
{
    Q_OBJECT

public:
    DownloadWatcher(Config *config, ActivityModel *activities, ShareService *share, PhoneService *phone,
                    QObject *parent = nullptr);

    void start();

private:
    struct Growing {
        QString finalName;
        qint64 size = 0;
        qint64 lastGrowth = 0;
    };

    void rewatch();
    void scan();
    void finished(const QString &path);
    void onAction(const QString &id, const QString &source, const QString &action);
    QString folder() const;

    Config *m_config;
    ActivityModel *m_activities;
    ShareService *m_share;
    PhoneService *m_phone;
    QFileSystemWatcher m_watcher;
    QString m_watching;
    QSet<QString> m_known;
    /** Temporary files being written, by their own path. */
    QHash<QString, Growing> m_growing;
    QTimer m_poll;
};
