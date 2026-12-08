/*
 * SPDX-FileCopyrightText: 2026 The Atoll contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "phone.h"

#include "activity/activitymodel.h"
#include "config/config.h"

#include <QDBusConnection>
#include <QDBusServiceWatcher>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDBusVariant>
#include <QUrl>

using namespace Qt::StringLiterals;

namespace
{
const QString Service = u"org.kde.kdeconnect"_s;
const QString DaemonPath = u"/modules/kdeconnect"_s;
const QString DevicesPath = u"/modules/kdeconnect/devices/"_s;

/** Properties of one object, synchronously: kdeconnectd answers locally and fast. */
QVariantMap properties(const QString &path, const QString &interface)
{
    auto call = QDBusMessage::createMethodCall(Service, path, u"org.freedesktop.DBus.Properties"_s, u"GetAll"_s);
    call << interface;
    const QDBusMessage reply = QDBusConnection::sessionBus().call(call, QDBus::Block, 1500);
    if (reply.type() != QDBusMessage::ReplyMessage || reply.arguments().isEmpty()) {
        return {};
    }
    QVariantMap out;
    const QDBusArgument arg = reply.arguments().first().value<QDBusArgument>();
    arg >> out;
    return out;
}

void callAsync(const QString &path, const QString &interface, const QString &method, const QVariantList &args = {})
{
    auto call = QDBusMessage::createMethodCall(Service, path, interface, method);
    call.setArguments(args);
    QDBusConnection::sessionBus().asyncCall(call);
}
}

PhoneService::PhoneService(Config *config, ActivityModel *activities, QObject *parent)
    : QObject(parent)
    , m_config(config)
    , m_activities(activities)
{
    m_debounce.setSingleShot(true);
    m_debounce.setInterval(300);
    connect(&m_debounce, &QTimer::timeout, this, &PhoneService::refresh);
    // Battery levels arrive by signal, but a phone that drifts out of range
    // does not always say so.
    m_poll.setInterval(60'000);
    connect(&m_poll, &QTimer::timeout, this, &PhoneService::refresh);
    connect(m_activities, &ActivityModel::actionTriggered, this, &PhoneService::onAction);
}

void PhoneService::start()
{
    auto bus = QDBusConnection::sessionBus();
    // Any change on any device - reachability, plugins, battery - is a reason
    // to read the list again; the path says which device it was.
    for (const auto &[interface, member] : {std::pair{u"org.kde.kdeconnect.daemon"_s, u"deviceAdded"_s},
                                            std::pair{u"org.kde.kdeconnect.daemon"_s, u"deviceRemoved"_s},
                                            std::pair{u"org.kde.kdeconnect.daemon"_s, u"deviceVisibilityChanged"_s},
                                            std::pair{u"org.kde.kdeconnect.device"_s, u"reachableChanged"_s},
                                            std::pair{u"org.kde.kdeconnect.device"_s, u"pluginsChanged"_s},
                                            std::pair{u"org.kde.kdeconnect.device"_s, u"nameChanged"_s},
                                            std::pair{u"org.kde.kdeconnect.device.battery"_s, u"refreshed"_s}}) {
        bus.connect(Service, QString(), interface, member, this, SLOT(onDeviceSignal(QDBusMessage)));
    }
    bus.connect(Service, QString(), u"org.kde.kdeconnect.device.telephony"_s, u"callReceived"_s, this,
                SLOT(onCall(QString, QString, QString, QDBusMessage)));
    // kdeconnectd starting late, or restarting, brings the devices back.
    auto *watcher = new QDBusServiceWatcher(Service, bus, QDBusServiceWatcher::WatchForOwnerChange, this);
    connect(watcher, &QDBusServiceWatcher::serviceOwnerChanged, &m_debounce, qOverload<>(&QTimer::start));
    m_poll.start();
    refresh();
}

void PhoneService::onDeviceSignal(const QDBusMessage &)
{
    m_debounce.start();
}

QString PhoneService::deviceIdFromPath(const QString &path) const
{
    if (!path.startsWith(DevicesPath)) {
        return {};
    }
    return path.mid(DevicesPath.size()).section(u'/', 0, 0);
}

QString PhoneService::nameOf(const QString &id) const
{
    for (const QVariant &entry : m_devices) {
        const QVariantMap device = entry.toMap();
        if (device.value(u"id"_s).toString() == id) {
            return device.value(u"name"_s).toString();
        }
    }
    return tr("Phone");
}

void PhoneService::refresh()
{
    if (!m_config->value(u"phone.enabled"_s, true).toBool()) {
        if (!m_devices.isEmpty()) {
            m_devices.clear();
            Q_EMIT changed();
        }
        return;
    }
    auto call = QDBusMessage::createMethodCall(Service, DaemonPath, u"org.kde.kdeconnect.daemon"_s, u"devices"_s);
    call << false << true; // all devices, paired only
    auto *watcher = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(call), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this](QDBusPendingCallWatcher *self) {
        self->deleteLater();
        const QDBusPendingReply<QStringList> reply = *self;
        QVariantList devices;
        for (const QString &id : reply.isError() ? QStringList{} : reply.value()) {
            const QString path = DevicesPath + id;
            const QVariantMap info = properties(path, u"org.kde.kdeconnect.device"_s);
            if (info.isEmpty()) {
                continue;
            }
            const bool reachable = info.value(u"isReachable"_s).toBool();
            int battery = -1;
            bool charging = false;
            if (reachable) {
                const QVariantMap power = properties(path + u"/battery"_s, u"org.kde.kdeconnect.device.battery"_s);
                if (power.contains(u"charge"_s)) {
                    battery = power.value(u"charge"_s).toInt();
                    charging = power.value(u"isCharging"_s).toBool();
                }
            }
            // Plugins only exist while the phone is connected, so an
            // unreachable one can do nothing.
            auto has = [&](const QString &plugin) {
                const QDBusMessage r = QDBusConnection::sessionBus().call(
                    QDBusMessage::createMethodCall(Service, path, u"org.kde.kdeconnect.device"_s, u"hasPlugin"_s)
                        << plugin,
                    QDBus::Block, 1500);
                return reachable && !r.arguments().isEmpty() && r.arguments().first().toBool();
            };
            const QString name = info.value(u"name"_s).toString();
            devices.append(QVariantMap{
                {u"id"_s, id},
                {u"name"_s, name},
                {u"type"_s, info.value(u"type"_s).toString()},
                {u"reachable"_s, reachable},
                {u"battery"_s, battery},
                {u"charging"_s, charging},
                {u"canRing"_s, has(u"kdeconnect_findmyphone"_s)},
                {u"canShare"_s, has(u"kdeconnect_share"_s)},
            });
            // Once per discharge, the island says the phone is getting low.
            if (battery >= 0 && battery <= 15 && !charging && !m_lowWarned.contains(id)) {
                m_lowWarned.insert(id);
                Q_EMIT batteryLow(name, battery);
            } else if (battery > 25 || charging) {
                m_lowWarned.remove(id);
            }
        }
        std::stable_sort(devices.begin(), devices.end(), [](const QVariant &a, const QVariant &b) {
            return a.toMap().value(u"reachable"_s).toBool() && !b.toMap().value(u"reachable"_s).toBool();
        });
        if (devices != m_devices) {
            m_devices = devices;
            Q_EMIT changed();
        }
    });
}

bool PhoneService::canShare() const
{
    for (const QVariant &entry : m_devices) {
        if (entry.toMap().value(u"canShare"_s).toBool()) {
            return true;
        }
    }
    return false;
}

void PhoneService::ring(const QString &id)
{
    callAsync(DevicesPath + id + u"/findmyphone"_s, u"org.kde.kdeconnect.device.findmyphone"_s, u"ring"_s);
}

void PhoneService::share(const QString &id, const QString &path)
{
    const QString url = path.contains(u"://"_s) ? path : QUrl::fromLocalFile(path).toString();
    callAsync(DevicesPath + id + u"/share"_s, u"org.kde.kdeconnect.device.share"_s, u"shareUrl"_s, {url});
}

void PhoneService::shareToPhone(const QString &path)
{
    for (const QVariant &entry : std::as_const(m_devices)) {
        const QVariantMap device = entry.toMap();
        if (device.value(u"canShare"_s).toBool()) {
            share(device.value(u"id"_s).toString(), path);
            return;
        }
    }
}

void PhoneService::onCall(const QString &event, const QString &number, const QString &contact,
                          const QDBusMessage &message)
{
    if (!m_config->value(u"phone.calls"_s, true).toBool()) {
        return;
    }
    const QString device = deviceIdFromPath(message.path());
    const QString id = u"phone:call:"_s + device;
    const QString who = contact.isEmpty() ? (number.isEmpty() ? tr("Unknown caller") : number) : contact;

    if (event == u"ringing"_s) {
        // KDE Connect cannot answer, but it can silence the ringer.
        m_activities->post(id,
                           {
                               {u"source"_s, u"phone"_s},
                               {u"icon"_s, u"call-start"_s},
                               {u"title"_s, who},
                               {u"text"_s, tr("Calling %1").arg(nameOf(device))},
                               {u"state"_s, u"alarm"_s},
                               {u"device"_s, device},
                               {u"actions"_s,
                                QVariantList{ActivityModel::button(u"mute"_s, tr("Silence")),
                                             ActivityModel::button(u"dismiss"_s, tr("Ignore"))}},
                           },
                           45'000);
    } else if (event == u"talking"_s) {
        m_activities->remove(id);
    } else if (event == u"missedCall"_s) {
        m_activities->post(id,
                           {
                               {u"source"_s, u"phone"_s},
                               {u"icon"_s, u"call-missed"_s},
                               {u"title"_s, who},
                               {u"text"_s, tr("Missed call")},
                               {u"state"_s, u"failed"_s},
                               {u"actions"_s, QVariantList()},
                           },
                           5 * 60'000);
    }
}

void PhoneService::onAction(const QString &id, const QString &source, const QString &action)
{
    if (source != u"phone"_s || action != u"mute"_s) {
        return;
    }
    const QString device = m_activities->item(id).value(u"device"_s).toString();
    callAsync(DevicesPath + device + u"/telephony"_s, u"org.kde.kdeconnect.device.telephony"_s, u"sendMutePacket"_s);
    m_activities->finish(id, u"done"_s, tr("Silenced"), 3000);
}
