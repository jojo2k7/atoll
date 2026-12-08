/*
 * SPDX-FileCopyrightText: 2026 The Atoll contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include <QHash>
#include <QObject>
#include <QTimer>
#include <QVariantList>
#include <QVariantMap>
#include <QtQml/qqmlregistration.h>

/**
 * Live activities: things happening right now that keep a face on the island
 * until they are over - a copy, a timer, a script's backup, a meeting about to
 * start, a screenshot that was just taken.
 *
 * Every source writes into this one list, so the island has one way of showing
 * them and the user one way of acting on them. An activity is a plain map:
 *
 *   id         unique, prefixed by its source ("timer:3", "job:/org/...")
 *   source     who owns it: script, job, timer, updates, screenshot, meeting
 *   icon       a theme icon name
 *   title      one short line
 *   text       the line under it
 *   progress   0-100, or -1 for none
 *   endsAt     ms since the epoch the island counts down to, or 0
 *   state      running, done, failed or alarm (an alarm stays until answered)
 *   actions    [{id, label}] - buttons; the owner hears about a tap
 *   thumbnail  an image URL, for screenshots
 *   path       a local file the thumbnail can be dragged out as
 */
class ActivityModel : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Accessed through App.activities")

    Q_PROPERTY(QVariantList items READ items NOTIFY itemsChanged)
    Q_PROPERTY(int count READ count NOTIFY itemsChanged)
    /** The one worth the pill's attention: an alarm, a countdown, a bar, the newest. */
    Q_PROPERTY(QVariantMap front READ front NOTIFY itemsChanged)

public:
    explicit ActivityModel(QObject *parent = nullptr);

    QVariantList items() const;
    int count() const
    {
        return int(m_items.size());
    }
    QVariantMap front() const;

    bool contains(const QString &id) const;
    QVariantMap item(const QString &id) const;

    /** Create or update. Fields not given keep their value. */
    void upsert(const QString &id, const QVariantMap &fields, bool announce = false);
    /** Create or update, show it, and take it away again after lingerMs (0 keeps it). */
    void post(const QString &id, const QVariantMap &fields, int lingerMs);
    /** It is over: say how, show it once more, and take it away after lingerMs. */
    void finish(const QString &id, const QString &state, const QString &text, int lingerMs,
                const QVariantList &actions = {});
    /** Gone without ceremony - the owner already knows. */
    void remove(const QString &id);

    /** The user closed it. */
    Q_INVOKABLE void dismiss(const QString &id);
    /**
     * For QML: post it, unless the same id was posted less than cooldownMs ago.
     * Several views can notice the same thing (a weather fetch per screen);
     * only the first one gets to say so.
     */
    Q_INVOKABLE bool notice(const QString &id, const QVariantMap &fields, int lingerMs, int cooldownMs);

    /** The user tapped one of its buttons. */
    Q_INVOKABLE void trigger(const QString &id, const QString &action);

    static QVariantMap button(const QString &id, const QString &label);

Q_SIGNALS:
    void itemsChanged();
    /** Something new or finished that is worth popping the island open for. */
    void announced(const QVariantMap &item);
    void actionTriggered(const QString &id, const QString &source, const QString &action);
    /** The user dismissed it; the owner should stop whatever it was doing. */
    void dismissed(const QString &id, const QString &source);
    /** It left the list, for whatever reason. */
    void removed(const QString &id, const QString &source);

private:
    qsizetype indexOf(const QString &id) const;
    void scheduleRemoval(const QString &id, int lingerMs);
    void cancelRemoval(const QString &id);
    void dropStale();

    QList<QVariantMap> m_items;
    QHash<QString, QTimer *> m_linger;
    QHash<QString, qint64> m_noticed;
    QTimer m_staleTimer;
};
