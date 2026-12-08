/*
 * SPDX-FileCopyrightText: 2026 The Atoll contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "downloadwatcher.h"

#include "activity/activitymodel.h"
#include "config/config.h"
#include "share/shareservice.h"
#include "system/phone.h"

#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QLocale>
#include <QStandardPaths>
#include <QUrl>

using namespace Qt::StringLiterals;

namespace
{
/** Name endings browsers write to while a download is in flight. */
const QStringList &temporarySuffixes()
{
    static const QStringList list = {u".part"_s, u".crdownload"_s, u".download"_s, u".opdownload"_s};
    return list;
}

QString finalNameOf(const QString &name)
{
    for (const QString &suffix : temporarySuffixes()) {
        if (name.endsWith(suffix)) {
            return name.chopped(suffix.size());
        }
    }
    return {};
}

bool isTemporary(const QString &name)
{
    // Chromium's ".com.google.Chrome.XXXXXX" and anything hidden are scratch, not downloads.
    return name.startsWith(u'.') || !finalNameOf(name).isEmpty();
}

QString growingId(const QString &path)
{
    return u"download:"_s + path;
}
}

DownloadWatcher::DownloadWatcher(Config *config, ActivityModel *activities, ShareService *share,
                                 PhoneService *phone, QObject *parent)
    : QObject(parent)
    , m_config(config)
    , m_activities(activities)
    , m_share(share)
    , m_phone(phone)
{
    connect(&m_watcher, &QFileSystemWatcher::directoryChanged, this, &DownloadWatcher::scan);
    // Growth inside a file is not a directory change, so a slow look while
    // something is downloading keeps the size current.
    m_poll.setInterval(1500);
    connect(&m_poll, &QTimer::timeout, this, &DownloadWatcher::scan);
    connect(m_activities, &ActivityModel::actionTriggered, this, &DownloadWatcher::onAction);
}

void DownloadWatcher::start()
{
    connect(m_config, &Config::changed, this, &DownloadWatcher::rewatch);
    rewatch();
}

QString DownloadWatcher::folder() const
{
    QString configured = m_config->value(u"downloads.folder"_s, QString()).toString().trimmed();
    if (configured.startsWith(u"~/"_s)) {
        configured = QDir::homePath() + configured.mid(1);
    }
    return configured.isEmpty() ? QStandardPaths::writableLocation(QStandardPaths::DownloadLocation)
                                : QDir::cleanPath(configured);
}

void DownloadWatcher::rewatch()
{
    const QString wanted = m_config->value(u"downloads.watch"_s, true).toBool() ? folder() : QString();
    if (wanted == m_watching) {
        return;
    }
    if (!m_watcher.directories().isEmpty()) {
        m_watcher.removePaths(m_watcher.directories());
    }
    for (auto it = m_growing.cbegin(); it != m_growing.cend(); ++it) {
        m_activities->remove(growingId(it.key()));
    }
    m_growing.clear();
    m_known.clear();
    m_watching.clear();
    if (wanted.isEmpty() || !QFileInfo(wanted).isDir()) {
        return;
    }
    m_watching = wanted;
    m_watcher.addPath(wanted);
    const QDir dir(wanted);
    for (const QString &name : dir.entryList(QDir::Files | QDir::Hidden)) {
        m_known.insert(dir.filePath(name));
    }
}

void DownloadWatcher::scan()
{
    if (m_watching.isEmpty()) {
        return;
    }
    const QDir dir(m_watching);
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    const QLocale locale;
    QSet<QString> present;
    QStringList landed;
    QStringList appeared;

    for (const QFileInfo &info : dir.entryInfoList(QDir::Files | QDir::Hidden)) {
        const QString path = info.absoluteFilePath();
        const QString name = info.fileName();
        present.insert(path);

        const QString finalName = finalNameOf(name);
        if (!finalName.isEmpty()) {
            Growing &g = m_growing[path];
            const bool fresh = g.finalName.isEmpty();
            g.finalName = finalName;
            if (info.size() != g.size) {
                g.size = info.size();
                g.lastGrowth = now;
            }
            if (fresh) {
                g.lastGrowth = now;
            }
            m_activities->upsert(growingId(path),
                                 {
                                     {u"source"_s, u"download"_s},
                                     {u"icon"_s, u"download"_s},
                                     {u"title"_s, tr("Downloading")},
                                     {u"text"_s, u"%1 · %2"_s.arg(finalName, locale.formattedDataSize(g.size))},
                                     {u"state"_s, u"running"_s},
                                 });
            continue;
        }
        if (m_known.contains(path)) {
            continue;
        }
        m_known.insert(path);
        if (isTemporary(name) || info.size() == 0) {
            // Firefox reserves the final name with an empty file first.
            m_known.remove(path);
            continue;
        }
        // Something new under its final name: if a temporary file of that
        // name was being followed, the download just landed.
        bool wasDownloading = false;
        for (auto it = m_growing.begin(); it != m_growing.end(); ++it) {
            if (it->finalName == name) {
                wasDownloading = true;
            }
        }
        // A file that appears whole and recent was most likely saved by a
        // browser that writes in place; anything older was copied in.
        if (wasDownloading) {
            landed.append(path);
        } else if (info.lastModified().msecsTo(QDateTime::currentDateTime()) < 60'000) {
            appeared.append(path);
        }
    }

    // An archive unpacked into the folder is not a dozen downloads: files that
    // turn up in a crowd are only announced when a download was seen arriving.
    if (appeared.size() <= 2) {
        landed += appeared;
    }
    for (const QString &path : std::as_const(landed)) {
        finished(path);
    }

    // Temporary files that went away are either done (the final file is
    // there, handled above) or cancelled.
    for (auto it = m_growing.begin(); it != m_growing.end();) {
        if (!present.contains(it.key())) {
            m_activities->remove(growingId(it.key()));
            it = m_growing.erase(it);
        } else {
            ++it;
        }
    }
    m_known.intersect(present);

    if (m_growing.isEmpty()) {
        m_poll.stop();
    } else if (!m_poll.isActive()) {
        m_poll.start();
    }
}

void DownloadWatcher::finished(const QString &path)
{
    const QFileInfo info(path);
    QVariantList actions{ActivityModel::button(u"open"_s, tr("Open")),
                         ActivityModel::button(u"show"_s, tr("Show")),
                         ActivityModel::button(u"share"_s, tr("Send"))};
    if (m_phone && m_phone->canShare()) {
        actions.append(ActivityModel::button(u"phone"_s, tr("To phone")));
    }
    m_activities->post(u"downloaded:"_s + path,
                       {
                           {u"source"_s, u"download"_s},
                           {u"icon"_s, u"download"_s},
                           {u"title"_s, tr("Downloaded")},
                           {u"text"_s, u"%1 · %2"_s.arg(info.fileName(), QLocale().formattedDataSize(info.size()))},
                           {u"path"_s, path},
                           {u"state"_s, u"done"_s},
                           {u"actions"_s, actions},
                       },
                       m_config->value(u"downloads.showSeconds"_s, 10).toInt() * 1000);
}

void DownloadWatcher::onAction(const QString &id, const QString &source, const QString &action)
{
    if (source != u"download"_s) {
        return;
    }
    const QString path = m_activities->item(id).value(u"path"_s).toString();
    m_activities->remove(id);
    if (path.isEmpty() || !QFileInfo::exists(path)) {
        return;
    }
    if (action == u"open"_s) {
        QDesktopServices::openUrl(QUrl::fromLocalFile(path));
    } else if (action == u"show"_s) {
        QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(path).absolutePath()));
    } else if (action == u"share"_s) {
        m_share->offerPaths({path});
    } else if (action == u"phone"_s && m_phone) {
        m_phone->shareToPhone(path);
    }
}
