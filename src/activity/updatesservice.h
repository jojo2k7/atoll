/*
 * SPDX-FileCopyrightText: 2026 The Atoll contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include <QDateTime>
#include <QObject>
#include <QPointer>
#include <QProcess>
#include <QStringList>
#include <QTimer>
#include <QtQml/qqmlregistration.h>

class ActivityModel;
class Config;

/**
 * How many package updates are waiting.
 *
 * Off by default, because it is a request to the mirrors (and, with AUR
 * helpers, to the AUR) that Atoll would otherwise never make. checkupdates
 * syncs a throwaway copy of the package databases, so the system's own are
 * never touched and no root is needed. Installing is somebody else's job: the
 * "Update" button hands it to the assistant, which asks before it runs
 * anything as root, or to a terminal.
 */
class UpdatesService : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Accessed through App.updates")

    Q_PROPERTY(int count READ count NOTIFY changed)
    Q_PROPERTY(QStringList packages READ packages NOTIFY changed)
    Q_PROPERTY(bool checking READ checking NOTIFY changed)
    Q_PROPERTY(QString error READ error NOTIFY changed)
    Q_PROPERTY(QDateTime lastChecked READ lastChecked NOTIFY changed)

public:
    UpdatesService(Config *config, ActivityModel *activities, QObject *parent = nullptr);

    int count() const
    {
        return int(m_packages.size());
    }
    QStringList packages() const
    {
        return m_packages;
    }
    bool checking() const
    {
        return m_checking;
    }
    QString error() const
    {
        return m_error;
    }
    QDateTime lastChecked() const
    {
        return m_lastChecked;
    }

    /** Begin the periodic checks; only the island does this. */
    void start();
    Q_INVOKABLE void check();
    /** Install them in a terminal, for when the assistant is turned off. */
    Q_INVOKABLE void runInTerminal();

Q_SIGNALS:
    void changed();
    /** The "Update" button: the island decides who does it. */
    void updateRequested(int count);

private:
    void tick();
    void runNext();
    void finished();
    void onAction(const QString &id, const QString &source, const QString &action);

    Config *m_config;
    ActivityModel *m_activities;
    QTimer m_tick;
    QPointer<QProcess> m_process;
    QStringList m_queue;
    QStringList m_found;
    QStringList m_packages;
    QString m_error;
    QDateTime m_lastChecked;
    bool m_checking = false;
    int m_announced = 0;
};
