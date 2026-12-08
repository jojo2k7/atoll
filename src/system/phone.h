/*
 * SPDX-FileCopyrightText: 2026 The Atoll contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include <QDBusMessage>
#include <QObject>
#include <QSet>
#include <QTimer>
#include <QVariantList>
#include <QtQml/qqmlregistration.h>

class ActivityModel;
class Config;

/**
 * Phones paired through KDE Connect: their battery, a way to make one ring,
 * a way to send it a file, and - for phones that report calls - a live
 * activity when one comes in.
 *
 * Everything goes through kdeconnectd on the session bus; with KDE Connect not
 * installed or not running, the list is simply empty.
 */
class PhoneService : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Accessed through App.phone")

    /** [{id, name, type, reachable, battery, charging, canRing, canShare}], reachable ones first. */
    Q_PROPERTY(QVariantList devices READ devices NOTIFY changed)
    Q_PROPERTY(bool available READ available NOTIFY changed)

public:
    PhoneService(Config *config, ActivityModel *activities, QObject *parent = nullptr);

    QVariantList devices() const
    {
        return m_devices;
    }
    bool available() const
    {
        return !m_devices.isEmpty();
    }
    /** Whether any reachable phone takes files right now. */
    bool canShare() const;

    void start();

    Q_INVOKABLE void refresh();
    Q_INVOKABLE void ring(const QString &id);
    Q_INVOKABLE void share(const QString &id, const QString &path);
    /** Send a file to the first phone that can take it. */
    Q_INVOKABLE void shareToPhone(const QString &path);

Q_SIGNALS:
    void changed();
    void batteryLow(const QString &name, int charge);

private Q_SLOTS:
    void onDeviceSignal(const QDBusMessage &message);
    void onCall(const QString &event, const QString &number, const QString &contact, const QDBusMessage &message);

private:
    QString deviceIdFromPath(const QString &path) const;
    QString nameOf(const QString &id) const;
    void onAction(const QString &id, const QString &source, const QString &action);

    Config *m_config;
    ActivityModel *m_activities;
    QVariantList m_devices;
    QTimer m_debounce;
    QTimer m_poll;
    QSet<QString> m_lowWarned;
};
