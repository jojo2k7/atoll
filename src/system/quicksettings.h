/*
 * SPDX-FileCopyrightText: 2026 The Atoll contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include <QObject>
#include <QStringList>
#include <QTimer>
#include <QVariantMap>
#include <QtQml/qqmlregistration.h>

/**
 * The switches people reach for most, one tap from the dashboard: the power
 * profile, Night Light and a VPN. Each talks to the service that owns it -
 * power-profiles-daemon, KWin and NetworkManager - so Plasma's own controls
 * stay in step. It also notices the network dropping and coming back.
 */
class QuickSettings : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Accessed through App.quick")

    /** power-saver, balanced or performance; empty without power-profiles-daemon. */
    Q_PROPERTY(QString powerProfile READ powerProfile NOTIFY changed)
    Q_PROPERTY(QStringList powerProfiles READ powerProfiles NOTIFY changed)
    /** Night Light is set up in System Settings; this can only pause it. */
    Q_PROPERTY(bool nightLightAvailable READ nightLightAvailable NOTIFY changed)
    Q_PROPERTY(bool nightLightOn READ nightLightOn NOTIFY changed)
    /** The first VPN or WireGuard profile, and whether any is up. */
    Q_PROPERTY(QString vpnName READ vpnName NOTIFY changed)
    Q_PROPERTY(bool vpnActive READ vpnActive NOTIFY changed)
    Q_PROPERTY(bool online READ online NOTIFY changed)

public:
    explicit QuickSettings(QObject *parent = nullptr);

    QString powerProfile() const
    {
        return m_profile;
    }
    QStringList powerProfiles() const
    {
        return m_profiles;
    }
    bool nightLightAvailable() const
    {
        return m_nightAvailable && m_nightEnabled;
    }
    bool nightLightOn() const
    {
        return m_nightEnabled && !m_nightInhibited;
    }
    QString vpnName() const
    {
        return m_vpnName;
    }
    bool vpnActive() const
    {
        return m_vpnActive;
    }
    bool online() const
    {
        return m_online;
    }

    void start();

    Q_INVOKABLE void cycleProfile();
    Q_INVOKABLE void setProfile(const QString &profile);
    Q_INVOKABLE void toggleNightLight();
    Q_INVOKABLE void toggleVpn();
    Q_INVOKABLE void refresh();

Q_SIGNALS:
    void changed();
    /** For the OSD: something the user may want to know happened. */
    void announce(const QString &kind, const QString &icon, const QString &label);

private Q_SLOTS:
    void onProfileChanged(const QString &interface, const QVariantMap &changed, const QStringList &invalidated);
    void onNightLightChanged(const QString &interface, const QVariantMap &changed, const QStringList &invalidated);
    void onNetworkChanged(const QString &interface, const QVariantMap &changed, const QStringList &invalidated);

private:
    void readProfile();
    void readNightLight();
    void readNetwork();
    void readVpn();

    QString m_profileService;
    QString m_profilePath;
    QString m_profileInterface;
    QString m_profile;
    QStringList m_profiles;
    /** Set by our own switch; Plasma announces the changes it makes itself. */
    bool m_announceProfile = false;
    bool m_nightAvailable = false;
    bool m_nightEnabled = false;
    bool m_nightInhibited = false;
    uint m_nightCookie = 0;
    QString m_vpnName;
    QString m_vpnUuid;
    bool m_vpnActive = false;
    bool m_online = true;
    bool m_networkKnown = false;
    QTimer m_vpnDebounce;
};
