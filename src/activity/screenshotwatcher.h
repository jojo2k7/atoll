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
 * A preview of the screenshot just taken: a thumbnail on the island that can
 * be dragged straight into a chat or a document, copied, sent to a nearby
 * device or opened - the moment after pressing Print is when all of that is
 * wanted, and the file manager is the last place anybody wants to go for it.
 *
 * It watches the folder Spectacle saves into (or the one in the settings), so
 * it works for any tool that saves there and costs nothing in between.
 */
class ScreenshotWatcher : public QObject
{
    Q_OBJECT

public:
    ScreenshotWatcher(Config *config, ActivityModel *activities, ShareService *share, PhoneService *phone,
                      QObject *parent = nullptr);

    void start();
    /** Where screenshots land: the setting, else Spectacle's, else ~/Pictures/Screenshots. */
    QString folder() const;

private:
    void rewatch();
    void scan();
    void offer(const QString &path);
    void onAction(const QString &id, const QString &source, const QString &action);

    Config *m_config;
    ActivityModel *m_activities;
    ShareService *m_share;
    PhoneService *m_phone;
    QFileSystemWatcher m_watcher;
    QString m_watching;
    QSet<QString> m_known;
    /** Files seen growing, with their last size, until they settle. */
    QHash<QString, qint64> m_settling;
    QTimer m_settle;
    QTimer m_retry;
};
