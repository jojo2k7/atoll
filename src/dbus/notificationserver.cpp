/*
 * SPDX-FileCopyrightText: 2026 The Atoll contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "notificationserver.h"

#include "config/config.h"

#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusMetaType>
#include <QDBusServiceWatcher>
#include <QDBusVariant>
#include <QTimer>

using namespace Qt::StringLiterals;

namespace
{
const QString ServiceName = u"org.freedesktop.Notifications"_s;
const QString ObjectPath = u"/org/freedesktop/Notifications"_s;

QVariant flatten(const QVariant &value);

/**
 * QtDBus hands nested containers over as QDBusArgument. The notification
 * parser was written for the bus monitor, which turns them into plain lists
 * and maps, so do the same here: structures become QVariantList, dicts
 * QVariantMap, `ay` a QByteArray.
 */
QVariant flattenArgument(const QDBusArgument &arg)
{
    switch (arg.currentType()) {
    case QDBusArgument::BasicType:
    case QDBusArgument::VariantType:
        return flatten(arg.asVariant());
    case QDBusArgument::ArrayType: {
        if (arg.currentSignature() == u"ay"_s) {
            QByteArray bytes;
            arg >> bytes;
            return bytes;
        }
        QVariantList list;
        arg.beginArray();
        while (!arg.atEnd()) {
            list << flattenArgument(arg);
        }
        arg.endArray();
        return list;
    }
    case QDBusArgument::StructureType: {
        QVariantList fields;
        arg.beginStructure();
        while (!arg.atEnd()) {
            fields << flattenArgument(arg);
        }
        arg.endStructure();
        return fields;
    }
    case QDBusArgument::MapType: {
        QVariantMap map;
        arg.beginMap();
        while (!arg.atEnd()) {
            arg.beginMapEntry();
            const QString key = flattenArgument(arg).toString();
            map.insert(key, flattenArgument(arg));
            arg.endMapEntry();
        }
        arg.endMap();
        return map;
    }
    default:
        return {};
    }
}

QVariant flatten(const QVariant &value)
{
    if (value.canConvert<QDBusVariant>() && value.userType() == qMetaTypeId<QDBusVariant>()) {
        return flatten(value.value<QDBusVariant>().variant());
    }
    if (value.userType() == qMetaTypeId<QDBusArgument>()) {
        return flattenArgument(value.value<QDBusArgument>());
    }
    return value;
}
}

NotificationServer::NotificationServer(Config *config, QObject *parent)
    : QObject(parent)
    , m_config(config)
{
}

QString NotificationServer::mode() const
{
    const QString m = m_config->value(u"notifications.server"_s, u"auto"_s).toString();
    return (m == u"always"_s || m == u"never"_s) ? m : u"auto"_s;
}

void NotificationServer::start()
{
    auto bus = QDBusConnection::sessionBus();
    if (!bus.isConnected() || mode() == u"never"_s) {
        return;
    }

    if (!m_registered) {
        m_registered = bus.registerObject(ObjectPath,
                                          this,
                                          QDBusConnection::ExportScriptableSlots | QDBusConnection::ExportScriptableSignals);
        if (!m_registered) {
            qWarning("atoll: could not export %s; notifications stay mirrored", qUtf8Printable(ObjectPath));
            return;
        }
    }

    m_watcher = new QDBusServiceWatcher(ServiceName, bus, QDBusServiceWatcher::WatchForOwnerChange, this);
    connect(m_watcher, &QDBusServiceWatcher::serviceOwnerChanged, this, [this](const QString &, const QString &, const QString &newOwner) {
        setActive(!newOwner.isEmpty() && newOwner == QDBusConnection::sessionBus().baseService());
        // In auto mode a name that comes free (the other daemon quit) is ours to take.
        if (newOwner.isEmpty() && mode() != u"never"_s) {
            QTimer::singleShot(250, this, &NotificationServer::requestName);
        }
    });

    // Changing the mode in the settings window takes effect without a restart.
    connect(m_config, &Config::changed, this, [this] {
        auto *iface = QDBusConnection::sessionBus().interface();
        if (mode() == u"never"_s) {
            if (m_active && iface) {
                iface->unregisterService(ServiceName);
            }
        } else if (!m_active) {
            requestName();
        }
    });

    requestName();
}

void NotificationServer::requestName()
{
    auto *iface = QDBusConnection::sessionBus().interface();
    if (!iface || m_active || mode() == u"never"_s) {
        return;
    }
    const bool takeOver = mode() == u"always"_s;
    const QDBusReply<QDBusConnectionInterface::RegisterServiceReply> reply = iface->registerService(
        ServiceName,
        takeOver ? QDBusConnectionInterface::ReplaceExistingService : QDBusConnectionInterface::DontQueueService,
        takeOver ? QDBusConnectionInterface::DontAllowReplacement : QDBusConnectionInterface::AllowReplacement);

    if (reply.isValid() && reply.value() == QDBusConnectionInterface::ServiceRegistered) {
        setActive(true);
    } else {
        const QString owner = iface->serviceOwner(ServiceName).value();
        qInfo("atoll: %s is held by %s; mirroring it instead",
              qUtf8Printable(ServiceName),
              owner.isEmpty() ? "nobody (request refused)" : qUtf8Printable(owner));
        setActive(false);
    }
}

void NotificationServer::setActive(bool active)
{
    if (m_active == active) {
        return;
    }
    m_active = active;
    if (active) {
        qInfo("atoll: serving %s", qUtf8Printable(ServiceName));
    } else {
        m_live.clear();
        qDeleteAll(m_expiry);
        m_expiry.clear();
    }
    Q_EMIT activeChanged(active);
}

QStringList NotificationServer::GetCapabilities() const
{
    // No "body-markup": the island shows bodies as plain text, so asking
    // senders for markup would only get escaped entities shown literally.
    // "inline-reply" is KDE's extension: messengers that see it add a reply
    // action and listen for NotificationReplied instead of opening a window.
    return {u"actions"_s, u"body"_s, u"icon-static"_s, u"persistence"_s, u"inline-reply"_s};
}

QString NotificationServer::GetServerInformation(QString &vendor, QString &version, QString &specVersion) const
{
    vendor = u"Atoll"_s;
    version = QStringLiteral(ATOLL_VERSION);
    specVersion = u"1.2"_s;
    return u"Atoll"_s;
}

uint NotificationServer::Notify(const QString &appName,
                                uint replacesId,
                                const QString &appIcon,
                                const QString &summary,
                                const QString &body,
                                const QStringList &actions,
                                const QVariantMap &hints,
                                int expireTimeout)
{
    quint32 id = replacesId;
    if (id == 0 || !m_live.contains(id)) {
        id = m_nextId++;
        if (m_nextId == 0) {
            m_nextId = 1;
        }
    }
    m_live.insert(id);

    QVariantMap plainHints;
    for (auto it = hints.cbegin(); it != hints.cend(); ++it) {
        plainHints.insert(it.key(), flatten(it.value()));
    }

    scheduleExpiry(id, expireTimeout, plainHints);

    // The same shape a Notify call has on the wire; replaces_id carries the
    // id we just handed out so the model can update in place.
    const QVariantList arguments{appName, id, appIcon, summary, body, actions, plainHints, expireTimeout};
    // Answer the sender first; building the toast can wait a turn.
    QTimer::singleShot(0, this, [this, arguments, id] {
        Q_EMIT notified(arguments, id);
    });
    return id;
}

void NotificationServer::scheduleExpiry(quint32 id, int expireTimeout, const QVariantMap &hints)
{
    // A replacement starts a clock of its own.
    delete m_expiry.take(id);

    // Spec: 0 means never, and critical notifications wait for the user.
    if (expireTimeout == 0 || hints.value(u"urgency"_s).toInt() >= 2) {
        return;
    }
    // -1 leaves it to the server: as long as the island shows it.
    const int ms = expireTimeout > 0 ? expireTimeout
                                     : m_config->value(u"notifications.timeout"_s, 5000).toInt();
    auto *timer = new QTimer(this);
    timer->setSingleShot(true);
    connect(timer, &QTimer::timeout, this, [this, id] {
        expire(id);
    });
    timer->start(qMax(ms, 0));
    m_expiry.insert(id, timer);
}

void NotificationServer::expire(quint32 id)
{
    // The island keeps it in its history; the sender is told it is gone from
    // the screen, which is when most apps let go of the callback behind it.
    if (forget(id)) {
        Q_EMIT NotificationClosed(id, Expired);
    }
}

bool NotificationServer::forget(quint32 id)
{
    if (QTimer *timer = m_expiry.take(id)) {
        timer->deleteLater();
    }
    return m_live.remove(id);
}

void NotificationServer::CloseNotification(uint id)
{
    if (!forget(id)) {
        return;
    }
    Q_EMIT NotificationClosed(id, ClosedByCall);
    Q_EMIT closedByApp(id);
}

void NotificationServer::dismiss(quint32 id)
{
    if (!m_active || !forget(id)) {
        return;
    }
    Q_EMIT NotificationClosed(id, Dismissed);
}

void NotificationServer::reply(quint32 id, const QString &text)
{
    if (!m_active || !m_live.contains(id)) {
        return;
    }
    Q_EMIT NotificationReplied(id, text);
    // Answered is done, the way Plasma's own popup treats it.
    forget(id);
    Q_EMIT NotificationClosed(id, Dismissed);
}

void NotificationServer::invokeAction(quint32 id, const QString &actionKey, bool resident)
{
    if (!m_active || !m_live.contains(id)) {
        return;
    }
    Q_EMIT ActionInvoked(id, actionKey);
    // Spec: once an action has been invoked, a non-resident notification is done.
    if (!resident) {
        forget(id);
        Q_EMIT NotificationClosed(id, Dismissed);
    }
}
