/*
 * SPDX-FileCopyrightText: 2026 The Atoll contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "updatesservice.h"

#include "activity/activitymodel.h"
#include "config/config.h"

#include <QRegularExpression>
#include <QStandardPaths>

using namespace Qt::StringLiterals;

namespace
{
constexpr auto ActivityId = "updates";

QString helper()
{
    for (const QString &name : {u"paru"_s, u"yay"_s}) {
        if (!QStandardPaths::findExecutable(name).isEmpty()) {
            return name;
        }
    }
    return {};
}
}

UpdatesService::UpdatesService(Config *config, ActivityModel *activities, QObject *parent)
    : QObject(parent)
    , m_config(config)
    , m_activities(activities)
{
    // A cheap tick that decides whether a check is due, so turning the
    // feature on or changing the interval takes effect without a restart.
    m_tick.setInterval(5 * 60 * 1000);
    connect(&m_tick, &QTimer::timeout, this, &UpdatesService::tick);
    connect(m_activities, &ActivityModel::actionTriggered, this, &UpdatesService::onAction);
}

void UpdatesService::start()
{
    // Switching the feature on is the moment somebody wants to know.
    connect(m_config, &Config::changed, this, [this] {
        if (m_config->value(u"updates.enabled"_s, false).toBool() && !m_lastChecked.isValid() && !m_checking) {
            QTimer::singleShot(5'000, this, &UpdatesService::tick);
        }
    });
    m_tick.start();
    // The first look waits for the session to settle and the network to come up.
    QTimer::singleShot(90'000, this, &UpdatesService::tick);
}

void UpdatesService::tick()
{
    if (!m_config->value(u"updates.enabled"_s, false).toBool() || m_checking) {
        return;
    }
    const int hours = qMax(1, m_config->value(u"updates.intervalHours"_s, 6).toInt());
    if (m_lastChecked.isValid() && m_lastChecked.secsTo(QDateTime::currentDateTime()) < hours * 3600) {
        return;
    }
    check();
}

void UpdatesService::check()
{
    if (m_checking) {
        return;
    }
    m_queue.clear();
    m_found.clear();
    m_error.clear();
    if (QStandardPaths::findExecutable(u"checkupdates"_s).isEmpty()) {
        m_error = tr("checkupdates is missing - it comes with the pacman-contrib package.");
        Q_EMIT changed();
        return;
    }
    m_queue.append(u"checkupdates"_s);
    const QString aur = helper();
    if (!aur.isEmpty() && m_config->value(u"updates.aur"_s, true).toBool()) {
        m_queue.append(aur);
    }
    m_checking = true;
    Q_EMIT changed();
    runNext();
}

void UpdatesService::runNext()
{
    if (m_queue.isEmpty()) {
        finished();
        return;
    }
    const QString program = m_queue.takeFirst();
    // checkupdates syncs into a temporary database; `-Qua` asks the AUR
    // about foreign packages. Neither needs root or changes anything.
    const QStringList args = program == u"checkupdates"_s ? QStringList{} : QStringList{u"-Qua"_s};
    auto *process = new QProcess(this);
    m_process = process;
    process->setProcessChannelMode(QProcess::SeparateChannels);
    connect(process, &QProcess::finished, this, [this, process, program](int code, QProcess::ExitStatus status) {
        process->deleteLater();
        static const QRegularExpression ansi(u"\\x1b\\[[0-9;]*m"_s);
        // checkupdates: 0 updates found, 2 none, 1 failed. paru/yay -Qua: 1 can mean none.
        if (status == QProcess::NormalExit && (code == 0 || code == 2 || program != u"checkupdates"_s)) {
            const QString out = QString::fromUtf8(process->readAllStandardOutput()).remove(ansi);
            for (const QString &line : out.split(u'\n', Qt::SkipEmptyParts)) {
                const QString name = line.section(u' ', 0, 0).trimmed();
                if (!name.isEmpty() && !line.contains(u"[ignored]"_s) && !m_found.contains(name)) {
                    m_found.append(name);
                }
            }
        } else if (program == u"checkupdates"_s) {
            m_error = QString::fromUtf8(process->readAllStandardError()).trimmed().section(u'\n', 0, 0);
            if (m_error.isEmpty()) {
                m_error = tr("Could not reach the package mirrors.");
            }
        }
        runNext();
    });
    // A mirror that never answers should not leave the check stuck forever.
    QTimer::singleShot(5 * 60 * 1000, process, [process] {
        process->kill();
    });
    process->start(program, args);
}

void UpdatesService::finished()
{
    m_checking = false;
    m_lastChecked = QDateTime::currentDateTime();
    if (m_error.isEmpty() || !m_found.isEmpty()) {
        m_packages = m_found;
    }
    Q_EMIT changed();

    const int n = int(m_packages.size());
    if (n == 0) {
        m_announced = 0;
        m_activities->remove(QString::fromLatin1(ActivityId));
        return;
    }
    // Only news is worth popping the island open for: more than last time.
    if (n <= m_announced || n < m_config->value(u"updates.minimum"_s, 1).toInt()) {
        return;
    }
    m_announced = n;
    QStringList shown = m_packages.mid(0, 4);
    QString text = shown.join(u", "_s);
    if (n > shown.size()) {
        text += tr(" and %1 more").arg(n - shown.size());
    }
    m_activities->post(QString::fromLatin1(ActivityId),
                       {
                           {u"source"_s, u"updates"_s},
                           {u"icon"_s, u"system-software-update"_s},
                           {u"title"_s, tr("%n update(s) available", nullptr, n)},
                           {u"text"_s, text},
                           {u"state"_s, u"done"_s},
                           {u"actions"_s,
                            QVariantList{ActivityModel::button(u"update"_s, tr("Update")),
                                         ActivityModel::button(u"dismiss"_s, tr("Later"))}},
                       },
                       30'000);
}

void UpdatesService::onAction(const QString &id, const QString &source, const QString &action)
{
    if (source != u"updates"_s || action != u"update"_s) {
        return;
    }
    m_activities->remove(id);
    Q_EMIT updateRequested(count());
}

void UpdatesService::runInTerminal()
{
    const QString aur = helper();
    const QString command = aur.isEmpty() ? u"sudo pacman -Syu"_s : aur + u" -Syu"_s;
    const QString script = command + u"; echo; read -r -p 'Press Enter to close' _"_s;
    struct Terminal {
        QString program;
        QStringList args;
    };
    const QList<Terminal> terminals = {
        {u"konsole"_s, {u"-e"_s, u"bash"_s, u"-c"_s, script}},
        {u"xdg-terminal-exec"_s, {u"bash"_s, u"-c"_s, script}},
        {u"kitty"_s, {u"bash"_s, u"-c"_s, script}},
        {u"alacritty"_s, {u"-e"_s, u"bash"_s, u"-c"_s, script}},
        {u"foot"_s, {u"bash"_s, u"-c"_s, script}},
    };
    for (const Terminal &t : terminals) {
        if (!QStandardPaths::findExecutable(t.program).isEmpty()) {
            QProcess::startDetached(t.program, t.args);
            // The count is stale the moment the user starts installing.
            QTimer::singleShot(10 * 60 * 1000, this, [this] {
                m_lastChecked = {};
                tick();
            });
            return;
        }
    }
    m_error = tr("No terminal found to run the update in.");
    Q_EMIT changed();
}
