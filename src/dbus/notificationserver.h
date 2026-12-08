/*
 * SPDX-FileCopyrightText: 2026 The Atoll contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include <QDBusContext>
#include <QObject>
#include <QHash>
#include <QSet>
#include <QStringList>
#include <QVariantList>
#include <QVariantMap>

class Config;
class QDBusServiceWatcher;
class QTimer;

/**
 * A real freedesktop notification daemon: Atoll owns
 * `org.freedesktop.Notifications`, hands out ids, and emits ActionInvoked and
 * NotificationClosed from the well-known name, so actions and "click to open
 * the conversation" work for every sender, not only those that accept a
 * re-broadcast.
 *
 * `notifications.server` decides whether it does so:
 *  - "auto"   take the name when nobody else holds it, and give it up to a
 *             daemon that asks (Plasma's applet, dunst, ...). Atoll then
 *             falls back to mirroring that daemon, as before.
 *  - "always" take the name even from a running daemon, and keep it.
 *  - "never"  only ever mirror.
 */
class NotificationServer : public QObject, protected QDBusContext
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.freedesktop.Notifications")

public:
    /** Why a notification went away, as the spec numbers them. */
    enum CloseReason : uint { Expired = 1, Dismissed = 2, ClosedByCall = 3, Undefined = 4 };

    explicit NotificationServer(Config *config, QObject *parent = nullptr);

    /** Registers the object and, depending on the mode, asks for the name. */
    void start();
    bool isActive() const
    {
        return m_active;
    }

    /** The user closed it on the island. */
    void dismiss(quint32 id);
    /** The user typed an answer into a notification's reply box. */
    void reply(quint32 id, const QString &text);
    /** The user clicked an action (or the notification itself, for "default"). */
    void invokeAction(quint32 id, const QString &actionKey, bool resident = false);

    // ---- org.freedesktop.Notifications -----------------------------------
public Q_SLOTS:
    Q_SCRIPTABLE QStringList GetCapabilities() const;
    Q_SCRIPTABLE uint Notify(const QString &appName,
                             uint replacesId,
                             const QString &appIcon,
                             const QString &summary,
                             const QString &body,
                             const QStringList &actions,
                             const QVariantMap &hints,
                             int expireTimeout);
    Q_SCRIPTABLE void CloseNotification(uint id);
    Q_SCRIPTABLE QString GetServerInformation(QString &vendor, QString &version, QString &specVersion) const;

Q_SIGNALS:
    Q_SCRIPTABLE void NotificationClosed(uint id, uint reason);
    Q_SCRIPTABLE void ActionInvoked(uint id, const QString &actionKey);
    /** KDE's inline-reply extension: what the user typed. */
    Q_SCRIPTABLE void NotificationReplied(uint id, const QString &text);
    Q_SCRIPTABLE void ActivationToken(uint id, const QString &activationToken);

    // ---- to the rest of Atoll (not exported) -----------------------------
    /** Same argument list a Notify call carries, with hints flattened to plain Qt types. */
    void notified(const QVariantList &notifyArguments, quint32 id);
    void closedByApp(quint32 id);
    void activeChanged(bool active);

private:
    void requestName();
    void setActive(bool active);
    /** Starts the clock the sender asked for, or the user's default. */
    void scheduleExpiry(quint32 id, int expireTimeout, const QVariantMap &hints);
    void expire(quint32 id);
    /** Drops the id and its clock; false when it was not live. */
    bool forget(quint32 id);
    QString mode() const;

    Config *m_config;
    QDBusServiceWatcher *m_watcher = nullptr;
    QSet<quint32> m_live;
    QHash<quint32, QTimer *> m_expiry;
    quint32 m_nextId = 1;
    bool m_registered = false;
    bool m_active = false;
};
