/*
 * SPDX-FileCopyrightText: 2026 The Atoll contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "screenshotwatcher.h"

#include "activity/activitymodel.h"
#include "config/config.h"
#include "share/shareservice.h"
#include "system/phone.h"

#include <QClipboard>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QGuiApplication>
#include <QImage>
#include <QMimeData>
#include <QSettings>
#include <QStandardPaths>
#include <QUrl>

using namespace Qt::StringLiterals;

namespace
{
const QStringList &imageFilters()
{
    static const QStringList filters = {u"*.png"_s, u"*.jpg"_s, u"*.jpeg"_s, u"*.webp"_s, u"*.avif"_s};
    return filters;
}

QString activityId(const QString &path)
{
    return u"shot:"_s + path;
}
}

ScreenshotWatcher::ScreenshotWatcher(Config *config, ActivityModel *activities, ShareService *share,
                                     PhoneService *phone, QObject *parent)
    : QObject(parent)
    , m_config(config)
    , m_activities(activities)
    , m_share(share)
    , m_phone(phone)
{
    connect(&m_watcher, &QFileSystemWatcher::directoryChanged, this, &ScreenshotWatcher::scan);

    // A file shows up before it is fully written; wait until its size holds.
    m_settle.setInterval(250);
    connect(&m_settle, &QTimer::timeout, this, [this] {
        for (auto it = m_settling.begin(); it != m_settling.end();) {
            const QFileInfo info(it.key());
            if (!info.exists()) {
                it = m_settling.erase(it);
                continue;
            }
            if (info.size() > 0 && info.size() == it.value()) {
                const QString path = it.key();
                it = m_settling.erase(it);
                offer(path);
                continue;
            }
            it.value() = info.size();
            ++it;
        }
        if (m_settling.isEmpty()) {
            m_settle.stop();
        }
    });

    // The folder may not exist until the first screenshot is saved, and the
    // setting may change: look again now and then.
    m_retry.setInterval(60'000);
    connect(&m_retry, &QTimer::timeout, this, &ScreenshotWatcher::rewatch);
    connect(m_activities, &ActivityModel::actionTriggered, this, &ScreenshotWatcher::onAction);
}

void ScreenshotWatcher::start()
{
    m_retry.start();
    connect(m_config, &Config::changed, this, &ScreenshotWatcher::rewatch);
    rewatch();
}

QString ScreenshotWatcher::folder() const
{
    QString configured = m_config->value(u"screenshots.folder"_s, QString()).toString().trimmed();
    if (configured.startsWith(u"~/"_s)) {
        configured = QDir::homePath() + configured.mid(1);
    }
    if (!configured.isEmpty()) {
        return QDir::cleanPath(configured);
    }
    const QString rc = QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) + u"/spectaclerc"_s;
    if (QFileInfo::exists(rc)) {
        QSettings spectacle(rc, QSettings::IniFormat);
        const QString saved = spectacle.value(u"ImageSave/imageSaveLocation"_s).toString();
        const QUrl url(saved);
        if (url.isLocalFile()) {
            return QDir::cleanPath(url.toLocalFile());
        }
        if (saved.startsWith(u'/')) {
            return QDir::cleanPath(saved);
        }
    }
    return QStandardPaths::writableLocation(QStandardPaths::PicturesLocation) + u"/Screenshots"_s;
}

void ScreenshotWatcher::rewatch()
{
    const bool enabled = m_config->value(u"screenshots.preview"_s, true).toBool();
    const QString wanted = enabled ? folder() : QString();
    if (wanted == m_watching && (wanted.isEmpty() || m_watcher.directories().contains(wanted))) {
        return;
    }
    if (!m_watcher.directories().isEmpty()) {
        m_watcher.removePaths(m_watcher.directories());
    }
    m_watching.clear();
    m_known.clear();
    if (wanted.isEmpty() || !QFileInfo(wanted).isDir()) {
        return;
    }
    m_watching = wanted;
    m_watcher.addPath(wanted);
    // What was there before is old news.
    const QDir dir(wanted);
    for (const QString &name : dir.entryList(imageFilters(), QDir::Files)) {
        m_known.insert(dir.filePath(name));
    }
}

void ScreenshotWatcher::scan()
{
    if (m_watching.isEmpty()) {
        return;
    }
    const QDir dir(m_watching);
    const QDateTime recent = QDateTime::currentDateTime().addSecs(-30);
    QSet<QString> present;
    for (const QFileInfo &info : dir.entryInfoList(imageFilters(), QDir::Files)) {
        const QString path = info.absoluteFilePath();
        present.insert(path);
        if (m_known.contains(path)) {
            continue;
        }
        m_known.insert(path);
        // Something copied in from elsewhere keeps its old date; a screenshot
        // was written just now.
        if (info.lastModified() >= recent && !m_settling.contains(path)) {
            m_settling.insert(path, -1);
            m_settle.start();
        }
    }
    m_known.intersect(present);
}

void ScreenshotWatcher::offer(const QString &path)
{
    const QFileInfo info(path);
    const QString url = QUrl::fromLocalFile(path).toString();
    QVariantList actions{ActivityModel::button(u"copy"_s, tr("Copy")), ActivityModel::button(u"share"_s, tr("Send")),
                         ActivityModel::button(u"open"_s, tr("Open"))};
    if (m_phone && m_phone->canShare()) {
        actions.insert(2, ActivityModel::button(u"phone"_s, tr("To phone")));
    }
    m_activities->post(activityId(path),
                       {
                           {u"source"_s, u"screenshot"_s},
                           {u"icon"_s, u"spectacle"_s},
                           {u"title"_s, tr("Screenshot")},
                           {u"text"_s, info.fileName()},
                           {u"thumbnail"_s, url},
                           {u"path"_s, path},
                           {u"state"_s, u"done"_s},
                           {u"actions"_s, actions},
                       },
                       m_config->value(u"screenshots.previewSeconds"_s, 8).toInt() * 1000);
}

void ScreenshotWatcher::onAction(const QString &id, const QString &source, const QString &action)
{
    if (source != u"screenshot"_s) {
        return;
    }
    const QString path = m_activities->item(id).value(u"path"_s).toString();
    if (path.isEmpty() || !QFileInfo::exists(path)) {
        m_activities->remove(id);
        return;
    }
    if (action == u"copy"_s) {
        // The picture itself for editors and chats, and the file for file
        // managers - whoever pastes picks the one they understand.
        auto *mime = new QMimeData;
        mime->setImageData(QImage(path));
        mime->setUrls({QUrl::fromLocalFile(path)});
        QGuiApplication::clipboard()->setMimeData(mime);
        m_activities->finish(id, u"done"_s, tr("Copied"), 1500);
    } else if (action == u"share"_s) {
        m_activities->remove(id);
        m_share->offerPaths({path});
    } else if (action == u"phone"_s && m_phone) {
        m_activities->finish(id, u"done"_s, tr("Sent to your phone"), 1500);
        m_phone->shareToPhone(path);
    } else if (action == u"open"_s) {
        m_activities->remove(id);
        QDesktopServices::openUrl(QUrl::fromLocalFile(path));
    }
}
