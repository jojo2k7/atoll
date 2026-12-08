/*
 * SPDX-FileCopyrightText: 2026 The Atoll contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "quicksettings.h"

#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDBusVariant>
#include <QProcess>
#include <QStandardPaths>

using namespace Qt::StringLiterals;

namespace
{
const QString Properties = u"org.freedesktop.DBus.Properties"_s;
const QString NightService = u"org.kde.KWin.NightLight"_s;
const QString NightPath = u"/org/kde/KWin/NightLight"_s;
const QString NightInterface = u"org.kde.KWin.NightLight"_s;
const QString NmService = u"org.freedesktop.NetworkManager"_s;
const QString NmPath = u"/org/freedesktop/NetworkManager"_s;
/** NM_STATE_CONNECTED_GLOBAL: there is a way out to the internet. */
constexpr uint NmConnectedGlobal = 70;

QVariantMap getAll(const QDBusConnection &bus, const QString &service, const QString &path, const QString &interface)
{
    auto call = QDBusMessage::createMethodCall(service, path, Properties, u"GetAll"_s);
    call << interface;
    const QDBusMessage reply = bus.call(call, QDBus::Block, 1500);
    if (reply.type() != QDBusMessage::ReplyMessage || reply.arguments().isEmpty()) {
        return {};
    }
    QVariantMap out;
    reply.arguments().first().value<QDBusArgument>() >> out;
    return out;
}

QString profileLabel(const QString &profile)
{
    if (profile == u"power-saver"_s) {
        return QuickSettings::tr("Power saver");
    }
    if (profile == u"performance"_s) {
        return QuickSettings::tr("Performance");
    }
    return QuickSettings::tr("Balanced");
}
}

QuickSettings::QuickSettings(QObject *parent)
    : QObject(parent)
{
    m_vpnDebounce.setSingleShot(true);
    m_vpnDebounce.setInterval(400);
    connect(&m_vpnDebounce, &QTimer::timeout, this, &QuickSettings::readVpn);
}

void QuickSettings::start()
{
    auto system = QDBusConnection::systemBus();
    // The newer name first; older systems only have the original one.
    for (const auto &[service, path] : {std::pair{u"org.freedesktop.UPower.PowerProfiles"_s,
                                                  u"/org/freedesktop/UPower/PowerProfiles"_s},
                                        std::pair{u"net.hadess.PowerProfiles"_s, u"/net/hadess/PowerProfiles"_s}}) {
        if (system.interface() && system.interface()->isServiceRegistered(service)) {
            m_profileService = service;
            m_profilePath = path;
            m_profileInterface = service;
            break;
        }
    }
    if (!m_profileService.isEmpty()) {
        system.connect(m_profileService, m_profilePath, Properties, u"PropertiesChanged"_s, this,
                       SLOT(onProfileChanged(QString, QVariantMap, QStringList)));
    }
    QDBusConnection::sessionBus().connect(NightService, NightPath, Properties, u"PropertiesChanged"_s, this,
                                          SLOT(onNightLightChanged(QString, QVariantMap, QStringList)));
    system.connect(NmService, NmPath, Properties, u"PropertiesChanged"_s, this,
                   SLOT(onNetworkChanged(QString, QVariantMap, QStringList)));
    refresh();
}

void QuickSettings::refresh()
{
    readProfile();
    readNightLight();
    readNetwork();
    readVpn();
}

void QuickSettings::readProfile()
{
    if (m_profileService.isEmpty()) {
        return;
    }
    const QVariantMap props = getAll(QDBusConnection::systemBus(), m_profileService, m_profilePath, m_profileInterface);
    m_profile = props.value(u"ActiveProfile"_s).toString();
    m_profiles.clear();
    // Profiles is aa{sv}; each entry names one profile.
    const QDBusArgument list = props.value(u"Profiles"_s).value<QDBusArgument>();
    if (list.currentType() == QDBusArgument::ArrayType) {
        list.beginArray();
        while (!list.atEnd()) {
            QVariantMap entry;
            list >> entry;
            m_profiles.append(entry.value(u"Profile"_s).toString());
        }
        list.endArray();
    }
    if (m_profiles.isEmpty() && !m_profile.isEmpty()) {
        m_profiles = {u"power-saver"_s, u"balanced"_s, u"performance"_s};
    }
    Q_EMIT changed();
}

void QuickSettings::readNightLight()
{
    const QVariantMap props = getAll(QDBusConnection::sessionBus(), NightService, NightPath, NightInterface);
    m_nightAvailable = props.value(u"available"_s).toBool();
    m_nightEnabled = props.value(u"enabled"_s).toBool();
    m_nightInhibited = props.value(u"inhibited"_s).toBool();
    Q_EMIT changed();
}

void QuickSettings::readNetwork()
{
    const QVariantMap props = getAll(QDBusConnection::systemBus(), NmService, NmPath, NmService);
    if (props.isEmpty()) {
        return;
    }
    const bool online = props.value(u"State"_s).toUInt() >= NmConnectedGlobal;
    const bool was = m_online;
    m_online = online;
    if (m_networkKnown && was != online) {
        Q_EMIT announce(u"network"_s, online ? u"network-connect"_s : u"network-disconnect"_s,
                        online ? tr("Back online") : tr("Offline"));
    }
    m_networkKnown = true;
    Q_EMIT changed();
}

void QuickSettings::readVpn()
{
    const QString nmcli = QStandardPaths::findExecutable(u"nmcli"_s);
    if (nmcli.isEmpty()) {
        return;
    }
    // nmcli rather than walking every profile's settings over D-Bus: one call,
    // and it already knows which ones are VPNs.
    auto *process = new QProcess(this);
    connect(process, &QProcess::finished, this, [this, process] {
        process->deleteLater();
        QString name;
        QString uuid;
        bool active = false;
        QString activeName;
        for (const QString &line : QString::fromUtf8(process->readAllStandardOutput()).split(u'\n', Qt::SkipEmptyParts)) {
            // NAME:UUID:TYPE:ACTIVE, with ":" inside names escaped as "\:".
            QStringList fields;
            QString field;
            for (qsizetype i = 0; i < line.size(); ++i) {
                if (line.at(i) == u'\\' && i + 1 < line.size()) {
                    field.append(line.at(++i));
                } else if (line.at(i) == u':') {
                    fields.append(field);
                    field.clear();
                } else {
                    field.append(line.at(i));
                }
            }
            fields.append(field);
            if (fields.size() < 4) {
                continue;
            }
            const QString type = fields.at(2);
            if (type != u"vpn"_s && type != u"wireguard"_s) {
                continue;
            }
            const bool up = fields.at(3) == u"yes"_s;
            if (name.isEmpty() || up) {
                name = fields.at(0);
                uuid = fields.at(1);
            }
            if (up) {
                active = true;
                activeName = fields.at(0);
            }
        }
        const bool wasActive = m_vpnActive;
        const bool known = !m_vpnName.isEmpty() || !name.isEmpty();
        m_vpnName = name;
        m_vpnUuid = uuid;
        m_vpnActive = active;
        if (known && m_networkKnown && wasActive != active) {
            Q_EMIT announce(u"vpn"_s, active ? u"network-vpn"_s : u"network-vpn-disconnected"_s,
                            active ? tr("%1 connected").arg(activeName) : tr("VPN disconnected"));
        }
        Q_EMIT changed();
    });
    process->start(nmcli, {u"-t"_s, u"-f"_s, u"NAME,UUID,TYPE,ACTIVE"_s, u"connection"_s, u"show"_s});
}

void QuickSettings::cycleProfile()
{
    if (m_profiles.isEmpty()) {
        return;
    }
    const qsizetype i = m_profiles.indexOf(m_profile);
    setProfile(m_profiles.at((i + 1) % m_profiles.size()));
}

void QuickSettings::setProfile(const QString &profile)
{
    if (m_profileService.isEmpty() || !m_profiles.contains(profile)) {
        return;
    }
    auto call = QDBusMessage::createMethodCall(m_profileService, m_profilePath, Properties, u"Set"_s);
    call << m_profileInterface << u"ActiveProfile"_s << QVariant::fromValue(QDBusVariant(profile));
    // Active local sessions may switch without a password; polkit asks otherwise.
    call.setInteractiveAuthorizationAllowed(true);
    m_announceProfile = true;
    QDBusConnection::systemBus().asyncCall(call);
}

void QuickSettings::toggleNightLight()
{
    auto bus = QDBusConnection::sessionBus();
    if (m_nightCookie != 0) {
        auto call = QDBusMessage::createMethodCall(NightService, NightPath, NightInterface, u"uninhibit"_s);
        call << m_nightCookie;
        bus.asyncCall(call);
        m_nightCookie = 0;
        return;
    }
    if (!nightLightOn()) {
        return; // paused by someone else, or off in System Settings
    }
    // KWin holds the pause for as long as this connection lives.
    auto *watcher = new QDBusPendingCallWatcher(
        bus.asyncCall(QDBusMessage::createMethodCall(NightService, NightPath, NightInterface, u"inhibit"_s)), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this](QDBusPendingCallWatcher *self) {
        self->deleteLater();
        const QDBusPendingReply<uint> reply = *self;
        if (!reply.isError()) {
            m_nightCookie = reply.value();
        }
    });
}

void QuickSettings::toggleVpn()
{
    const QString nmcli = QStandardPaths::findExecutable(u"nmcli"_s);
    if (nmcli.isEmpty() || m_vpnUuid.isEmpty()) {
        return;
    }
    auto *process = new QProcess(this);
    connect(process, &QProcess::finished, this, [this, process] {
        process->deleteLater();
        m_vpnDebounce.start();
    });
    process->start(nmcli, {u"connection"_s, m_vpnActive ? u"down"_s : u"up"_s, u"uuid"_s, m_vpnUuid});
}

void QuickSettings::onProfileChanged(const QString &, const QVariantMap &changed, const QStringList &)
{
    const QString before = m_profile;
    readProfile();
    if (changed.contains(u"ActiveProfile"_s) && m_profile != before && m_announceProfile) {
        m_announceProfile = false;
        Q_EMIT announce(u"powerProfile"_s,
                        m_profile == u"power-saver"_s   ? u"battery-profile-powersave"_s
                        : m_profile == u"performance"_s ? u"battery-profile-performance"_s
                                                        : u"battery-profile-balanced"_s,
                        profileLabel(m_profile));
    }
}

void QuickSettings::onNightLightChanged(const QString &, const QVariantMap &, const QStringList &)
{
    readNightLight();
}

void QuickSettings::onNetworkChanged(const QString &interface, const QVariantMap &changed, const QStringList &)
{
    if (interface != NmService) {
        return;
    }
    if (changed.contains(u"State"_s)) {
        readNetwork();
    }
    if (changed.contains(u"ActiveConnections"_s)) {
        m_vpnDebounce.start();
    }
}
