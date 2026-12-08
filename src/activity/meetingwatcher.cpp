/*
 * SPDX-FileCopyrightText: 2026 The Atoll contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "meetingwatcher.h"

#include "activity/activitymodel.h"
#include "calendar/calendarservice.h"
#include "config/config.h"

#include <QDateTime>
#include <QDesktopServices>
#include <QUrl>

using namespace Qt::StringLiterals;

namespace
{
/** How long after the start the button stays: people are late. */
constexpr qint64 GraceMs = 10 * 60 * 1000;
}

MeetingWatcher::MeetingWatcher(Config *config, CalendarService *calendar, ActivityModel *activities,
                               QObject *parent)
    : QObject(parent)
    , m_config(config)
    , m_calendar(calendar)
    , m_activities(activities)
{
    m_tick.setInterval(20'000);
    connect(&m_tick, &QTimer::timeout, this, &MeetingWatcher::check);
    connect(m_activities, &ActivityModel::actionTriggered, this, &MeetingWatcher::onAction);
}

void MeetingWatcher::start()
{
    m_tick.start();
    connect(m_calendar, &CalendarService::changed, this, &MeetingWatcher::check);
    check();
}

void MeetingWatcher::check()
{
    if (!m_config->value(u"calendar.joinButton"_s, true).toBool()) {
        return;
    }
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    const qint64 lead = qBound(0, m_config->value(u"calendar.joinLeadMinutes"_s, 2).toInt(), 60) * 60'000LL;

    for (const QVariant &entry : m_calendar->upcomingEvents()) {
        const QVariantMap event = entry.toMap();
        const QString url = event.value(u"joinUrl"_s).toString();
        const qint64 start = event.value(u"startMs"_s).toLongLong();
        if (url.isEmpty() || start <= 0) {
            continue;
        }
        const QString key = event.value(u"title"_s).toString() + u'@' + QString::number(start);
        if (m_offered.contains(key) || now < start - lead || now > start + GraceMs) {
            continue;
        }
        m_offered.insert(key);
        const QString id = u"meet:"_s + key;
        m_urls.insert(id, url);
        // The countdown runs to the start; after it, the button stays for the
        // latecomers and then quietly goes.
        m_activities->post(id,
                           {
                               {u"source"_s, u"meeting"_s},
                               {u"icon"_s, u"camera-web"_s},
                               {u"title"_s, event.value(u"title"_s).toString()},
                               {u"text"_s, QUrl(url).host()},
                               {u"endsAt"_s, start},
                               {u"state"_s, u"running"_s},
                               {u"actions"_s,
                                QVariantList{ActivityModel::button(u"join"_s, tr("Join")),
                                             ActivityModel::button(u"dismiss"_s, tr("Not now"))}},
                           },
                           int(start + GraceMs - now));
    }
}

void MeetingWatcher::onAction(const QString &id, const QString &source, const QString &action)
{
    if (source != u"meeting"_s || action != u"join"_s) {
        return;
    }
    const QString url = m_urls.take(id);
    if (!url.isEmpty()) {
        QDesktopServices::openUrl(QUrl(url));
    }
    m_activities->remove(id);
}
