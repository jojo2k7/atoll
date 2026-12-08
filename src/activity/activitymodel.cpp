/*
 * SPDX-FileCopyrightText: 2026 The Atoll contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "activitymodel.h"

#include <QDateTime>

using namespace Qt::StringLiterals;

namespace
{
/** A script that started something and then died should not haunt the pill. */
constexpr qint64 StaleScriptMs = 30 * 60 * 1000;
}

ActivityModel::ActivityModel(QObject *parent)
    : QObject(parent)
{
    m_staleTimer.setInterval(60'000);
    connect(&m_staleTimer, &QTimer::timeout, this, &ActivityModel::dropStale);
    m_staleTimer.start();
}

QVariantList ActivityModel::items() const
{
    QVariantList out;
    out.reserve(m_items.size());
    for (const QVariantMap &item : m_items) {
        out.append(item);
    }
    return out;
}

QVariantMap ActivityModel::front() const
{
    if (m_items.isEmpty()) {
        return {};
    }
    const auto first = [this](auto predicate) -> const QVariantMap * {
        for (const QVariantMap &item : m_items) {
            if (predicate(item)) {
                return &item;
            }
        }
        return nullptr;
    };
    const auto running = [](const QVariantMap &i) {
        return i.value(u"state"_s).toString() == u"running"_s;
    };
    if (const auto *alarm = first([](const QVariantMap &i) {
            return i.value(u"state"_s).toString() == u"alarm"_s;
        })) {
        return *alarm;
    }
    // The countdown closest to its end is the one most likely to matter next.
    const QVariantMap *soonest = nullptr;
    for (const QVariantMap &item : m_items) {
        const qint64 ends = item.value(u"endsAt"_s).toLongLong();
        if (running(item) && ends > 0
            && (!soonest || ends < soonest->value(u"endsAt"_s).toLongLong())) {
            soonest = &item;
        }
    }
    if (soonest) {
        return *soonest;
    }
    if (const auto *bar = first([&running](const QVariantMap &i) {
            return running(i) && i.value(u"progress"_s).toInt() >= 0;
        })) {
        return *bar;
    }
    return m_items.first();
}

qsizetype ActivityModel::indexOf(const QString &id) const
{
    for (qsizetype i = 0; i < m_items.size(); ++i) {
        if (m_items.at(i).value(u"id"_s).toString() == id) {
            return i;
        }
    }
    return -1;
}

bool ActivityModel::contains(const QString &id) const
{
    return indexOf(id) >= 0;
}

QVariantMap ActivityModel::item(const QString &id) const
{
    const qsizetype i = indexOf(id);
    return i >= 0 ? m_items.at(i) : QVariantMap{};
}

QVariantMap ActivityModel::button(const QString &id, const QString &label)
{
    return {{u"id"_s, id}, {u"label"_s, label}};
}

void ActivityModel::upsert(const QString &id, const QVariantMap &fields, bool announce)
{
    if (id.isEmpty()) {
        return;
    }
    qsizetype i = indexOf(id);
    if (i < 0) {
        m_items.prepend(QVariantMap{
            {u"id"_s, id},
            {u"source"_s, u"script"_s},
            {u"icon"_s, u"dialog-information"_s},
            {u"title"_s, QString()},
            {u"text"_s, QString()},
            {u"progress"_s, -1},
            {u"endsAt"_s, qint64(0)},
            {u"state"_s, u"running"_s},
            {u"actions"_s, QVariantList()},
            {u"thumbnail"_s, QString()},
            {u"path"_s, QString()},
        });
        i = 0;
    }
    QVariantMap &item = m_items[i];
    for (auto it = fields.cbegin(); it != fields.cend(); ++it) {
        item.insert(it.key(), it.value());
    }
    item.insert(u"updated"_s, QDateTime::currentMSecsSinceEpoch());
    if (item.value(u"state"_s).toString() == u"running"_s) {
        // Back to work: whatever was going to clear it away no longer applies.
        cancelRemoval(id);
    }
    const QVariantMap snapshot = item;
    Q_EMIT itemsChanged();
    if (announce) {
        Q_EMIT announced(snapshot);
    }
}

void ActivityModel::post(const QString &id, const QVariantMap &fields, int lingerMs)
{
    upsert(id, fields, true);
    scheduleRemoval(id, lingerMs);
}

bool ActivityModel::notice(const QString &id, const QVariantMap &fields, int lingerMs, int cooldownMs)
{
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (now - m_noticed.value(id, 0) < cooldownMs) {
        return false;
    }
    m_noticed.insert(id, now);
    post(id, fields, lingerMs);
    return true;
}

void ActivityModel::finish(const QString &id, const QString &state, const QString &text, int lingerMs,
                           const QVariantList &actions)
{
    if (!contains(id)) {
        return;
    }
    QVariantMap fields{{u"state"_s, state}, {u"actions"_s, actions}};
    if (!text.isEmpty()) {
        fields.insert(u"text"_s, text);
    }
    if (state == u"done"_s && item(id).value(u"progress"_s).toInt() >= 0) {
        fields.insert(u"progress"_s, 100);
    }
    upsert(id, fields, true);
    scheduleRemoval(id, lingerMs);
}

void ActivityModel::remove(const QString &id)
{
    const qsizetype i = indexOf(id);
    if (i < 0) {
        return;
    }
    cancelRemoval(id);
    const QString source = m_items.at(i).value(u"source"_s).toString();
    m_items.removeAt(i);
    Q_EMIT itemsChanged();
    Q_EMIT removed(id, source);
}

void ActivityModel::dismiss(const QString &id)
{
    const QString source = item(id).value(u"source"_s).toString();
    if (source.isEmpty()) {
        return;
    }
    remove(id);
    Q_EMIT dismissed(id, source);
}

void ActivityModel::trigger(const QString &id, const QString &action)
{
    const QString source = item(id).value(u"source"_s).toString();
    if (source.isEmpty()) {
        return;
    }
    if (action == u"dismiss"_s) {
        dismiss(id);
        return;
    }
    Q_EMIT actionTriggered(id, source, action);
}

void ActivityModel::scheduleRemoval(const QString &id, int lingerMs)
{
    cancelRemoval(id);
    if (lingerMs <= 0) {
        return;
    }
    auto *timer = new QTimer(this);
    timer->setSingleShot(true);
    connect(timer, &QTimer::timeout, this, [this, id] {
        remove(id);
    });
    timer->start(lingerMs);
    m_linger.insert(id, timer);
}

void ActivityModel::cancelRemoval(const QString &id)
{
    if (QTimer *timer = m_linger.take(id)) {
        timer->stop();
        timer->deleteLater();
    }
}

void ActivityModel::dropStale()
{
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    QStringList stale;
    for (const QVariantMap &item : std::as_const(m_items)) {
        if (item.value(u"source"_s).toString() == u"script"_s
            && item.value(u"state"_s).toString() == u"running"_s
            && now - item.value(u"updated"_s).toLongLong() > StaleScriptMs) {
            stale.append(item.value(u"id"_s).toString());
        }
    }
    for (const QString &id : std::as_const(stale)) {
        remove(id);
    }
}
