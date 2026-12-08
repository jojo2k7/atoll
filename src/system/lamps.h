/*
 * SPDX-FileCopyrightText: 2026 The Atoll contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include <QColor>
#include <QElapsedTimer>
#include <QHash>
#include <QJsonObject>
#include <QNetworkAccessManager>

class QNetworkReply;
#include <QObject>
#include <QPointer>
#include <QTimer>
#include <QtQml/qqmlregistration.h>

class Config;
class MprisManager;
class MprisPlayer;
class NotificationModel;
class PrivacyMonitor;

/**
 * Makes the room's lamps react to the desktop, through a Zigbeeee bridge's
 * effects API (`/api/fx`):
 *
 *  - a notification flashes them in the sending app's colour (red for urgent);
 *  - while music plays they take the colour of the album art;
 *  - while the camera (or, optionally, the microphone) is live they glow
 *    "on air" red, over the music colour.
 *
 * Zigbeeee remembers what the lamps looked like and restores it when a flash
 * ends or the last colour layer is removed, so Atoll only ever says *what
 * happened*, never has to know the room's own lighting.
 *
 * Everything lives under `lamps.*` in the config. Nothing is sent unless
 * `lamps.enabled` is on.
 */
class LampService : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Accessed through App.lamps")

    /** Whether the last request reached the bridge. */
    Q_PROPERTY(bool reachable READ reachable NOTIFY statusChanged)
    Q_PROPERTY(QString lastError READ lastError NOTIFY statusChanged)

public:
    LampService(Config *config,
                NotificationModel *notifications,
                MprisManager *media,
                PrivacyMonitor *privacy,
                QObject *parent = nullptr);
    ~LampService() override;

    /** Start reacting to events. Only the island does this, never the settings window. */
    void start();

    bool reachable() const
    {
        return m_reachable;
    }
    QString lastError() const
    {
        return m_lastError;
    }

    /** One flash in the given colour (default: the notification colour), for the settings page. */
    Q_INVOKABLE void test(const QString &color = {});
    Q_INVOKABLE void flash(const QColor &color, int count = 1);

Q_SIGNALS:
    void statusChanged();

private:
    QVariant cfg(const QString &key, const QVariant &fallback = {}) const;
    bool enabled() const;
    QString target() const;

    /** The reply, or null when there is nowhere to send it. */
    QNetworkReply *request(const QByteArray &verb, const QString &target, const QString &path,
                           const QJsonObject &body = {});
    void setLayer(const QString &name, const QColor &color, int priority, double transition);
    QNetworkReply *removeLayer(const QString &name, const QString &target = {});
    void clearOwnLayers(const QString &target, bool blocking);

    void onNotification(const QVariantMap &notification);
    QColor notificationColor(const QVariantMap &notification) const;
    void bindPlayer();
    void syncMusic();
    void syncOnAir();
    void onConfigChanged();
    void setStatus(bool reachable, const QString &error);

    static QColor vivid(const QColor &color);
    static QString hex(const QColor &color);

    Config *m_config;
    NotificationModel *m_notifications;
    MprisManager *m_media;
    PrivacyMonitor *m_privacy;
    QNetworkAccessManager m_net;

    QPointer<MprisPlayer> m_player;
    QTimer m_musicDebounce;
    QTimer m_musicRelease;
    QString m_musicShown; //!< hex currently on the "music" layer, "" for none, "?" unknown
    bool m_onAirShown = false;
    bool m_onAirKnown = false;
    bool m_started = false;
    bool m_wasEnabled = false;
    QString m_activeTarget;

    QHash<QString, qint64> m_recentFlashes; //!< app+summary -> ms, to swallow repeats
    QElapsedTimer m_clock;

    bool m_reachable = true;
    QString m_lastError;
};
