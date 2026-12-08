/*
 * SPDX-FileCopyrightText: 2026 The Atoll contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "jobmonitor.h"

#include "activity/activitymodel.h"
#include "config/config.h"
#include "dbus/dbusmonitor.h"

#include <QDesktopServices>
#include <QFileInfo>
#include <QLocale>

using namespace Qt::StringLiterals;

namespace
{
constexpr QLatin1StringView ServerV2{"org.kde.JobViewServerV2"};
constexpr QLatin1StringView ViewV3{"org.kde.JobViewV3"};
constexpr QLatin1StringView ViewV2{"org.kde.JobViewV2"};
/** KJob::KilledJobError: the user pressed cancel, which needs no announcement. */
constexpr uint Killed = 1;

QString activityId(const QString &key)
{
    return u"job:"_s + key;
}
}

JobMonitor::JobMonitor(Config *config, ActivityModel *activities, QObject *parent)
    : QObject(parent)
    , m_config(config)
    , m_activities(activities)
{
    connect(m_activities, &ActivityModel::actionTriggered, this, &JobMonitor::onAction);
}

QStringList JobMonitor::matchRules()
{
    return {
        u"type='method_call',interface='org.kde.JobViewServerV2',member='requestView'"_s,
        u"type='method_call',interface='org.kde.JobViewV3'"_s,
        u"type='method_call',interface='org.kde.JobViewV2'"_s,
    };
}

bool JobMonitor::handleMessage(const DBusMessageInfo &message)
{
    if (message.kind != DBusMessageInfo::MethodCall) {
        return false;
    }
    const QString &iface = message.interface;
    if (iface != ServerV2 && iface != ViewV3 && iface != ViewV2) {
        return false;
    }
    if (!m_config->value(u"activities.jobs"_s, true).toBool()) {
        return true;
    }
    const QVariantList &args = message.arguments;

    if (iface == ServerV2) {
        // requestView(desktopEntry, capabilities, hints): the path comes back in
        // the reply, but the same client's next update names it.
        m_pendingApp.insert(message.sender, args.value(0).toString());
        return true;
    }

    const QString key = message.sender + message.path;
    if (!m_jobs.contains(key)) {
        Job job;
        job.app = m_pendingApp.take(message.sender);
        m_jobs.insert(key, job);
    }

    const QString &member = message.member;
    if (iface == ViewV3) {
        if (member == u"update"_s) {
            apply(key, args.value(0).toMap());
        } else if (member == u"terminate"_s) {
            terminate(key, args.value(0).toUInt(), args.value(1).toString());
        }
        return true;
    }

    // The older interface: one setter per field.
    if (member == u"setPercent"_s) {
        apply(key, {{u"percent"_s, args.value(0)}});
    } else if (member == u"setInfoMessage"_s) {
        apply(key, {{u"infoMessage"_s, args.value(0)}});
    } else if (member == u"setDescriptionField"_s) {
        apply(key, {{u"descriptionValue%1"_s.arg(args.value(0).toUInt() + 1), args.value(2)}});
    } else if (member == u"setTotalAmount"_s && args.value(1).toString() == u"bytes"_s) {
        apply(key, {{u"totalBytes"_s, args.value(0)}});
    } else if (member == u"setProcessedAmount"_s && args.value(1).toString() == u"bytes"_s) {
        apply(key, {{u"processedBytes"_s, args.value(0)}});
    } else if (member == u"setSpeed"_s) {
        apply(key, {{u"speed"_s, args.value(0)}});
    } else if (member == u"setDestUrl"_s) {
        apply(key, {{u"destUrl"_s, args.value(0)}});
    } else if (member == u"terminate"_s) {
        const QString error = args.value(0).toString();
        terminate(key, error.isEmpty() ? 0 : 100, error);
    }
    return true;
}

void JobMonitor::apply(const QString &key, const QVariantMap &p)
{
    Job &job = m_jobs[key];
    if (p.contains(u"title"_s)) {
        job.title = p.value(u"title"_s).toString();
    }
    if (p.contains(u"infoMessage"_s)) {
        job.info = p.value(u"infoMessage"_s).toString();
    }
    // The first description field is what is being worked on - the file, or
    // the source of a copy - and it makes the best second line.
    for (const QString &field : {u"descriptionValue1"_s, u"descriptionValue2"_s}) {
        if (p.contains(field) && job.item.isEmpty()) {
            job.item = p.value(field).toString();
        }
    }
    if (p.contains(u"descriptionValue1"_s)) {
        job.item = p.value(u"descriptionValue1"_s).toString();
    }
    if (p.contains(u"percent"_s)) {
        job.percent = qBound(0, p.value(u"percent"_s).toInt(), 100);
    }
    if (p.contains(u"processedBytes"_s)) {
        job.processedBytes = p.value(u"processedBytes"_s).toULongLong();
    }
    if (p.contains(u"totalBytes"_s)) {
        job.totalBytes = p.value(u"totalBytes"_s).toULongLong();
    }
    if (p.contains(u"speed"_s)) {
        job.speed = p.value(u"speed"_s).toULongLong();
    }
    if (p.contains(u"suspended"_s)) {
        job.suspended = p.value(u"suspended"_s).toBool();
    }
    if (p.contains(u"destUrl"_s)) {
        const QVariant dest = p.value(u"destUrl"_s);
        job.destination = dest.canConvert<QUrl>() && !dest.toUrl().isEmpty() ? dest.toUrl()
                                                                              : QUrl(dest.toString());
    }
    publish(key);
}

void JobMonitor::publish(const QString &key)
{
    Job &job = m_jobs[key];
    const QLocale locale;
    QStringList parts;
    if (!job.item.isEmpty()) {
        parts.append(QFileInfo(job.item).fileName().isEmpty() ? job.item : QFileInfo(job.item).fileName());
    } else if (!job.info.isEmpty()) {
        parts.append(job.info);
    }
    if (job.totalBytes > 0) {
        parts.append(tr("%1 of %2").arg(locale.formattedDataSize(qint64(job.processedBytes)),
                                        locale.formattedDataSize(qint64(job.totalBytes))));
    }
    if (job.suspended) {
        parts.append(tr("paused"));
    } else if (job.speed > 0) {
        parts.append(tr("%1/s").arg(locale.formattedDataSize(qint64(job.speed))));
    }

    int percent = job.percent;
    if (percent < 0 && job.totalBytes > 0) {
        percent = int(100 * job.processedBytes / job.totalBytes);
    }

    m_activities->upsert(activityId(key), {
        {u"source"_s, u"job"_s},
        {u"icon"_s, job.app.isEmpty() ? u"document-save"_s : job.app},
        {u"title"_s, job.title.isEmpty() ? tr("Working") : job.title},
        {u"text"_s, parts.join(u" · "_s)},
        {u"progress"_s, percent},
        {u"state"_s, u"running"_s},
    });
    job.published = true;
}

void JobMonitor::terminate(const QString &key, uint errorCode, const QString &message)
{
    const Job job = m_jobs.take(key);
    const QString id = activityId(key);
    if (!m_activities->contains(id)) {
        return;
    }
    if (errorCode == Killed) {
        m_activities->remove(id);
        return;
    }
    if (errorCode != 0) {
        m_activities->finish(id, u"failed"_s, message.isEmpty() ? tr("Failed") : message, 12'000);
        return;
    }
    if (!m_config->value(u"activities.announceJobs"_s, true).toBool()) {
        m_activities->remove(id);
        return;
    }
    QVariantList actions;
    if (job.destination.isValid() && !job.destination.isEmpty()) {
        m_finishedAt.insert(id, job.destination);
        actions.append(ActivityModel::button(u"open"_s, tr("Show")));
    }
    m_activities->finish(id, u"done"_s, job.item.isEmpty() ? tr("Finished")
                                                         : tr("%1 - finished").arg(QFileInfo(job.item).fileName()),
                         8'000, actions);
}

void JobMonitor::onAction(const QString &id, const QString &source, const QString &action)
{
    if (source != u"job"_s || action != u"open"_s) {
        return;
    }
    QUrl where = m_finishedAt.take(id);
    // A file's folder is more useful than opening the file itself.
    if (where.isLocalFile() && QFileInfo(where.toLocalFile()).isFile()) {
        where = QUrl::fromLocalFile(QFileInfo(where.toLocalFile()).absolutePath());
    }
    if (where.isValid()) {
        QDesktopServices::openUrl(where);
    }
    m_activities->remove(id);
}
