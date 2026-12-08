/*
 * SPDX-FileCopyrightText: 2026 The Atoll contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "healthmonitor.h"

#include "activity/activitymodel.h"
#include "config/config.h"
#include "office/systemmonitor.h"

#include <QDir>
#include <QLocale>
#include <QStorageInfo>

using namespace Qt::StringLiterals;

namespace
{
constexpr int CheckSeconds = 30;
}

HealthMonitor::HealthMonitor(Config *config, SystemMonitor *stats, ActivityModel *activities, QObject *parent)
    : QObject(parent)
    , m_config(config)
    , m_stats(stats)
    , m_activities(activities)
{
    m_tick.setInterval(CheckSeconds * 1000);
    connect(&m_tick, &QTimer::timeout, this, &HealthMonitor::check);
}

void HealthMonitor::start()
{
    m_tick.start();
    QTimer::singleShot(20'000, this, &HealthMonitor::check);
}

void HealthMonitor::judge(const QString &key, bool bad, bool clear, int sustainFor, const QString &icon,
                          const QString &title, const QString &text)
{
    const QString id = u"health:"_s + key;
    int streak = m_streak.value(key, 0);
    if (clear) {
        // Below the line with some margin: the alert can come back next time.
        m_streak.remove(key);
        m_activities->remove(id);
        return;
    }
    if (!bad || streak < 0) {
        if (!bad && streak > 0) {
            m_streak.insert(key, 0);
        }
        return;
    }
    if (++streak < sustainFor) {
        m_streak.insert(key, streak);
        return;
    }
    m_streak.insert(key, -1);
    m_activities->post(id,
                       {
                           {u"source"_s, u"health"_s},
                           {u"icon"_s, icon},
                           {u"title"_s, title},
                           {u"text"_s, text},
                           {u"state"_s, u"failed"_s},
                           {u"actions"_s, QVariantList()},
                       },
                       0);
}

void HealthMonitor::check()
{
    if (!m_config->value(u"health.enabled"_s, true).toBool()) {
        return;
    }
    // The dashboard may already be sampling; otherwise take one reading.
    if (!m_stats->active()) {
        m_stats->sampleOnce();
    }
    const QLocale locale;

    // Disks: the root and the home, which are the ones that stop a session.
    const int diskPercent = m_config->value(u"health.diskFreePercent"_s, 5).toInt();
    QSet<QString> seen;
    for (const QString &path : {u"/"_s, QDir::homePath()}) {
        const QStorageInfo volume(path);
        if (!volume.isValid() || volume.isReadOnly() || seen.contains(volume.rootPath()) || volume.bytesTotal() <= 0) {
            continue;
        }
        seen.insert(volume.rootPath());
        const double freePercent = 100.0 * double(volume.bytesAvailable()) / double(volume.bytesTotal());
        const bool low = freePercent < diskPercent || volume.bytesAvailable() < 2LL * 1024 * 1024 * 1024;
        judge(u"disk:"_s + volume.rootPath(), low, freePercent > diskPercent * 2, 1, u"drive-harddisk"_s,
              tr("Disk almost full"),
              tr("%1 left on %2").arg(locale.formattedDataSize(volume.bytesAvailable()), volume.rootPath()));
    }

    // Memory: what is left after the cache the kernel can give back.
    const qint64 total = m_stats->memTotal();
    if (total > 0) {
        const double used = 100.0 * double(m_stats->memUsed()) / double(total);
        const int limit = m_config->value(u"health.memoryPercent"_s, 92).toInt();
        judge(u"memory"_s, used >= limit, used < limit - 10, 2, u"memory"_s, tr("Memory almost full"),
              tr("%1% in use").arg(qRound(used)));
    }

    // Heat: only when it lasts, so a compile spike does not count.
    const int hot = m_config->value(u"health.hotCelsius"_s, 90).toInt();
    const double cpuTemp = m_stats->cpuTemp();
    if (cpuTemp > 0) {
        judge(u"cpu-heat"_s, cpuTemp >= hot, cpuTemp < hot - 10, 4, u"temperature-high"_s,
              tr("CPU running hot"), tr("%1 °C").arg(qRound(cpuTemp)));
    }
    const double gpuTemp = m_stats->gpu().value(u"temp"_s).toDouble();
    if (gpuTemp > 0) {
        judge(u"gpu-heat"_s, gpuTemp >= hot, gpuTemp < hot - 10, 4, u"temperature-high"_s,
              tr("GPU running hot"), tr("%1 °C").arg(qRound(gpuTemp)));
    }
}
