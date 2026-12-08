/*
 * SPDX-FileCopyrightText: 2026 The Atoll contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "timerservice.h"

#include "activity/activitymodel.h"
#include "config/config.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>
#include <QUrl>

using namespace Qt::StringLiterals;

TimerService::TimerService(Config *config, ActivityModel *activities, QObject *parent)
    : QObject(parent)
    , m_config(config)
    , m_activities(activities)
{
    m_player.setAudioOutput(&m_output);
    m_player.setLoops(QMediaPlayer::Infinite);
    // An alarm nobody is there to hear should not ring all afternoon.
    m_soundLimit.setSingleShot(true);
    m_soundLimit.setInterval(60'000);
    connect(&m_soundLimit, &QTimer::timeout, &m_player, &QMediaPlayer::stop);

    m_reminderClock.setSingleShot(true);
    connect(&m_reminderClock, &QTimer::timeout, this, &TimerService::fireDueReminders);

    connect(m_activities, &ActivityModel::actionTriggered, this, &TimerService::onAction);
    connect(m_activities, &ActivityModel::dismissed, this, [this](const QString &id, const QString &source) {
        if (source == u"timer"_s) {
            cancel(id);
        } else if (source == u"reminder"_s) {
            m_ringing.remove(id);
            if (m_ringing.isEmpty()) {
                silence();
            }
        }
    });
}

QDateTime TimerService::parseWhen(const QString &input, const QDateTime &now)
{
    QString text = input.trimmed().toLower();
    if (text.isEmpty()) {
        return {};
    }
    // "in 20 minutes", or a bare duration: a while from now.
    if (text.startsWith(u"in "_s)) {
        const int seconds = parseDuration(text.mid(3));
        return seconds > 0 ? now.addSecs(seconds) : QDateTime();
    }
    static const QRegularExpression full(u"^(\\d{4}-\\d{2}-\\d{2})[ t](\\d{1,2}:\\d{2})$"_s);
    if (const auto m = full.match(text); m.hasMatch()) {
        const QDate date = QDate::fromString(m.captured(1), Qt::ISODate);
        const QTime time = QTime::fromString(m.captured(2).rightJustified(5, u'0'), u"HH:mm"_s);
        return date.isValid() && time.isValid() ? QDateTime(date, time) : QDateTime();
    }
    bool tomorrow = false;
    if (text.startsWith(u"tomorrow"_s)) {
        tomorrow = true;
        text = text.mid(8).trimmed();
        if (text.startsWith(u"at "_s)) {
            text = text.mid(3);
        }
        if (text.isEmpty()) {
            text = u"9:00"_s;
        }
    } else if (text.startsWith(u"at "_s)) {
        text = text.mid(3);
    }
    // 15:30, 3:30pm, 3pm, 15h
    static const QRegularExpression clock(u"^(\\d{1,2})(?::(\\d{2}))?\\s*(am|pm|h)?$"_s);
    if (const auto m = clock.match(text); m.hasMatch() && (m.capturedLength(2) > 0 || m.capturedLength(3) > 0)) {
        int hour = m.captured(1).toInt();
        const int minute = m.captured(2).toInt();
        const QString suffix = m.captured(3);
        if (suffix == u"pm"_s && hour < 12) {
            hour += 12;
        } else if (suffix == u"am"_s && hour == 12) {
            hour = 0;
        }
        const QTime time(hour, minute);
        if (!time.isValid()) {
            return {};
        }
        QDateTime at(now.date(), time);
        if (tomorrow) {
            at = at.addDays(1);
        } else if (at <= now) {
            at = at.addDays(1); // 9:00 said at noon means tomorrow morning
        }
        return at;
    }
    if (tomorrow) {
        return {};
    }
    const int seconds = parseDuration(text);
    return seconds > 0 ? now.addSecs(seconds) : QDateTime();
}

QString TimerService::remind(const QString &when, const QString &label)
{
    const QDateTime at = parseWhen(when, QDateTime::currentDateTime());
    if (!at.isValid()) {
        return u"error: not a time: %1 (try 15:30, 3pm, in 20m, tomorrow 9:00)"_s.arg(when);
    }
    int n = 1;
    while (m_reminders.contains(u"remind:%1"_s.arg(n))) {
        ++n;
    }
    const QString id = u"remind:%1"_s.arg(n);
    m_reminders.insert(id, {label.trimmed().isEmpty() ? tr("Reminder") : label.trimmed(), at});
    saveReminders();
    scheduleReminders();
    return id;
}

QString TimerService::remindersFile() const
{
    return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + u"/atoll/reminders.json"_s;
}

void TimerService::startReminders()
{
    m_remindersLoaded = true;
    QFile file(remindersFile());
    if (file.open(QIODevice::ReadOnly)) {
        const QJsonArray list = QJsonDocument::fromJson(file.readAll()).array();
        for (const QJsonValue &value : list) {
            const QJsonObject entry = value.toObject();
            const QDateTime at = QDateTime::fromString(entry.value(u"at"_s).toString(), Qt::ISODate);
            const QString id = entry.value(u"id"_s).toString();
            if (at.isValid() && id.startsWith(u"remind:"_s)) {
                m_reminders.insert(id, {entry.value(u"label"_s).toString(), at});
            }
        }
    }
    // Anything that fell due while Atoll was not running rings now, late
    // rather than never.
    scheduleReminders();
}

void TimerService::saveReminders() const
{
    if (!m_remindersLoaded) {
        return; // the settings process never owns the list
    }
    QJsonArray list;
    for (auto it = m_reminders.cbegin(); it != m_reminders.cend(); ++it) {
        list.append(QJsonObject{{u"id"_s, it.key()}, {u"label"_s, it->label},
                                {u"at"_s, it->at.toString(Qt::ISODate)}});
    }
    QDir().mkpath(QFileInfo(remindersFile()).absolutePath());
    QSaveFile file(remindersFile());
    if (file.open(QIODevice::WriteOnly)) {
        file.write(QJsonDocument(list).toJson(QJsonDocument::Compact));
        file.commit();
    }
}

void TimerService::scheduleReminders()
{
    const QDateTime now = QDateTime::currentDateTime();
    qint64 soonest = -1;
    for (const Reminder &r : std::as_const(m_reminders)) {
        const qint64 ms = qMax<qint64>(0, now.msecsTo(r.at));
        soonest = soonest < 0 ? ms : qMin(soonest, ms);
    }
    if (soonest < 0) {
        m_reminderClock.stop();
        return;
    }
    // A QTimer cannot wait weeks, and a suspended laptop makes long waits
    // drift: look again at least every few minutes.
    m_reminderClock.start(int(qMin<qint64>(soonest, 5 * 60 * 1000)));
}

void TimerService::fireDueReminders()
{
    const QDateTime now = QDateTime::currentDateTime();
    QStringList due;
    for (auto it = m_reminders.cbegin(); it != m_reminders.cend(); ++it) {
        if (it->at <= now.addSecs(1)) {
            due.append(it.key());
        }
    }
    for (const QString &id : std::as_const(due)) {
        const Reminder r = m_reminders.take(id);
        const qint64 late = r.at.secsTo(now);
        m_activities->post(id,
                           {
                               {u"source"_s, u"reminder"_s},
                               {u"icon"_s, u"appointment-reminder"_s},
                               {u"title"_s, r.label},
                               {u"text"_s, late > 300 ? tr("Due at %1").arg(QLocale().toString(r.at, QLocale::ShortFormat))
                                                      : tr("Reminder")},
                               {u"state"_s, u"alarm"_s},
                               {u"actions"_s,
                                QVariantList{ActivityModel::button(u"snooze"_s, tr("In 10 min")),
                                             ActivityModel::button(u"dismiss"_s, tr("Done"))}},
                           },
                           0);
        m_ringing.insert(id);
        playAlarm();
    }
    if (!due.isEmpty()) {
        saveReminders();
    }
    scheduleReminders();
}

int TimerService::parseDuration(const QString &input)
{
    const QString text = input.trimmed().toLower();
    if (text.isEmpty()) {
        return -1;
    }
    bool ok = false;
    const double minutes = text.toDouble(&ok);
    if (ok) {
        return minutes > 0 ? qRound(minutes * 60) : -1;
    }
    static const QRegularExpression clock(u"^(\\d+):(\\d{1,2})$"_s);
    if (const auto m = clock.match(text); m.hasMatch()) {
        return m.captured(1).toInt() * 60 + m.captured(2).toInt();
    }
    static const QRegularExpression parts(u"(\\d+(?:\\.\\d+)?)\\s*(h|hr|hrs|hours?|m|min|mins|minutes?|s|sec|secs|seconds?)"_s);
    static const QRegularExpression whole(
        u"^(\\s*\\d+(?:\\.\\d+)?\\s*(h|hr|hrs|hours?|m|min|mins|minutes?|s|sec|secs|seconds?)\\s*)+$"_s);
    if (!whole.match(text).hasMatch()) {
        return -1;
    }
    double seconds = 0;
    for (auto it = parts.globalMatch(text); it.hasNext();) {
        const auto m = it.next();
        const double value = m.captured(1).toDouble();
        const QChar unit = m.captured(2).at(0);
        seconds += value * (unit == u'h' ? 3600 : unit == u'm' ? 60 : 1);
    }
    return seconds > 0 ? qRound(seconds) : -1;
}

QString TimerService::startText(const QString &duration, const QString &label)
{
    const int seconds = parseDuration(duration);
    if (seconds <= 0) {
        return u"error: not a duration: %1 (try 10m, 90s, 1h30m or 12:30)"_s.arg(duration);
    }
    return start(seconds, label);
}

QString TimerService::start(int seconds, const QString &label)
{
    seconds = qBound(1, seconds, 24 * 3600);
    const QString id = u"timer:%1"_s.arg(m_next++);
    Running running;
    running.label = label.trimmed();
    running.seconds = seconds;
    running.endsAt = QDateTime::currentMSecsSinceEpoch() + qint64(seconds) * 1000;
    running.timer = new QTimer(this);
    running.timer->setSingleShot(true);
    connect(running.timer, &QTimer::timeout, this, [this, id] {
        ring(id);
    });
    running.timer->start(seconds * 1000);
    m_timers.insert(id, running);
    publish(id);
    return id;
}

void TimerService::publish(const QString &id)
{
    const Running running = m_timers.value(id);
    const QString title = running.label.isEmpty() ? tr("Timer") : running.label;
    m_activities->upsert(id,
                         {
                             {u"source"_s, u"timer"_s},
                             {u"icon"_s, u"chronometer"_s},
                             {u"title"_s, title},
                             {u"text"_s, QString()},
                             {u"endsAt"_s, running.endsAt},
                             {u"state"_s, u"running"_s},
                             {u"actions"_s,
                              QVariantList{ActivityModel::button(u"plus1"_s, tr("+1 min")),
                                           ActivityModel::button(u"dismiss"_s, tr("Cancel"))}},
                         },
                         true);
}

void TimerService::extend(const QString &id, int seconds)
{
    auto it = m_timers.find(id);
    if (it == m_timers.end()) {
        return;
    }
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    it->endsAt = qMax(it->endsAt, now) + qint64(seconds) * 1000;
    it->timer->start(int(it->endsAt - now));
    m_ringing.remove(id);
    if (m_ringing.isEmpty()) {
        silence();
    }
    publish(id);
}

void TimerService::ring(const QString &id)
{
    if (!m_timers.contains(id)) {
        return;
    }
    m_activities->finish(id, u"alarm"_s, tr("Time's up"), 0,
                         {ActivityModel::button(u"plus1"_s, tr("+1 min")),
                          ActivityModel::button(u"again"_s, tr("Again")),
                          ActivityModel::button(u"dismiss"_s, tr("Stop"))});
    m_activities->upsert(id, {{u"endsAt"_s, qint64(0)}});
    m_ringing.insert(id);
    playAlarm();
}

void TimerService::playAlarm()
{
    if (!m_config->value(u"timers.sound"_s, true).toBool()) {
        return;
    }
    QString file = m_config->value(u"timers.soundFile"_s, QString()).toString();
    if (file.isEmpty() || !QFile::exists(QUrl(file).isLocalFile() ? QUrl(file).toLocalFile() : file)) {
        file = u"/usr/share/sounds/freedesktop/stereo/alarm-clock-elapsed.oga"_s;
    }
    const QUrl url = file.startsWith(u"file:"_s) ? QUrl(file) : QUrl::fromLocalFile(file);
    if (m_player.source() != url) {
        m_player.setSource(url);
    }
    m_output.setVolume(qBound(0, m_config->value(u"timers.volume"_s, 70).toInt(), 100) / 100.0);
    m_player.play();
    m_soundLimit.start();
}

void TimerService::silence()
{
    m_player.stop();
    m_soundLimit.stop();
}

void TimerService::cancel(const QString &id)
{
    if (m_reminders.remove(id) > 0) {
        saveReminders();
        scheduleReminders();
        return;
    }
    auto it = m_timers.find(id);
    if (it == m_timers.end()) {
        return;
    }
    it->timer->deleteLater();
    m_timers.erase(it);
    m_ringing.remove(id);
    if (m_ringing.isEmpty()) {
        silence();
    }
    m_activities->remove(id);
}

void TimerService::onAction(const QString &id, const QString &source, const QString &action)
{
    if (source == u"reminder"_s && action == u"snooze"_s) {
        const QString label = m_activities->item(id).value(u"title"_s).toString();
        m_activities->dismiss(id);
        remind(u"in 10m"_s, label);
        return;
    }
    if (source != u"timer"_s) {
        return;
    }
    if (action == u"plus1"_s) {
        extend(id, 60);
    } else if (action == u"again"_s) {
        const Running running = m_timers.value(id);
        cancel(id);
        start(running.seconds, running.label);
    }
}

QString TimerService::list() const
{
    QStringList lines;
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    for (auto it = m_timers.cbegin(); it != m_timers.cend(); ++it) {
        const qint64 left = qMax<qint64>(0, (it->endsAt - now) / 1000);
        const QString remaining = m_ringing.contains(it.key())
            ? u"ringing"_s
            : u"%1:%2"_s.arg(left / 60).arg(left % 60, 2, 10, QLatin1Char('0'));
        lines.append(u"%1\t%2\t%3"_s.arg(it.key(), remaining,
                                          it->label.isEmpty() ? tr("Timer") : it->label));
    }
    const QLocale locale;
    for (auto it = m_reminders.cbegin(); it != m_reminders.cend(); ++it) {
        const QString when = it->at.date() == QDate::currentDate() ? locale.toString(it->at.time(), QLocale::ShortFormat)
                                                                   : locale.toString(it->at, QLocale::ShortFormat);
        lines.append(u"%1\t%2\t%3"_s.arg(it.key(), when, it->label));
    }
    lines.sort();
    return lines.join(u'\n');
}
