/*
 * SPDX-FileCopyrightText: 2026 The Atoll contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "appvolumes.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStandardPaths>

using namespace Qt::StringLiterals;

namespace
{
QString pactlPath()
{
    return QStandardPaths::findExecutable(u"pactl"_s);
}
}

AppVolumes::AppVolumes(QObject *parent)
    : QObject(parent)
{
    m_debounce.setSingleShot(true);
    m_debounce.setInterval(120);
    connect(&m_debounce, &QTimer::timeout, this, &AppVolumes::refresh);

    m_volumeFlush.setInterval(80);
    connect(&m_volumeFlush, &QTimer::timeout, this, [this] {
        for (auto it = m_pendingVolume.cbegin(); it != m_pendingVolume.cend(); ++it) {
            run({u"set-sink-input-volume"_s, QString::number(it.key()), QString::number(it.value()) + u'%'});
        }
        m_pendingVolume.clear();
        m_volumeFlush.stop();
    });
}

AppVolumes::~AppVolumes()
{
    if (m_subscription) {
        m_subscription->kill();
        m_subscription->waitForFinished(200);
    }
}

void AppVolumes::setWatching(bool watching)
{
    if (m_watching == watching) {
        return;
    }
    m_watching = watching;
    Q_EMIT watchingChanged();
    if (!watching) {
        if (m_subscription) {
            m_subscription->kill();
        }
        return;
    }
    refresh();
    const QString pactl = pactlPath();
    if (pactl.isEmpty()) {
        return;
    }
    // `pactl subscribe` prints one line per change; only the app streams matter.
    auto *process = new QProcess(this);
    m_subscription = process;
    connect(process, &QProcess::readyReadStandardOutput, this, [this, process] {
        const QByteArray lines = process->readAllStandardOutput();
        if (lines.contains("sink-input")) {
            m_debounce.start();
        }
    });
    connect(process, &QProcess::finished, process, &QObject::deleteLater);
    process->start(pactl, {u"subscribe"_s});
}

void AppVolumes::refresh()
{
    const QString pactl = pactlPath();
    if (pactl.isEmpty()) {
        return;
    }
    auto *process = new QProcess(this);
    connect(process, &QProcess::finished, this, [this, process] {
        process->deleteLater();
        const QJsonArray inputs = QJsonDocument::fromJson(process->readAllStandardOutput()).array();
        QVariantList streams;
        for (const QJsonValue &value : inputs) {
            const QJsonObject input = value.toObject();
            const QJsonObject props = input.value(u"properties"_s).toObject();
            // Event sounds and peak meters are not something anybody wants a slider for.
            const QString role = props.value(u"media.role"_s).toString();
            if (role == u"event"_s || role == u"filter"_s
                || props.value(u"stream.monitor"_s).toString() == u"true"_s) {
                continue;
            }
            QString name = props.value(u"application.name"_s).toString();
            if (name.isEmpty()) {
                name = props.value(u"media.name"_s).toString();
            }
            QString icon = props.value(u"application.icon_name"_s).toString();
            if (icon.isEmpty()) {
                icon = props.value(u"application.process.binary"_s).toString();
            }
            // Every channel carries its own volume; the first stands for all.
            int percent = 100;
            const QJsonObject volume = input.value(u"volume"_s).toObject();
            if (!volume.isEmpty()) {
                percent = volume.begin().value().toObject().value(u"value_percent"_s).toString().remove(u'%').trimmed().toInt();
            }
            streams.append(QVariantMap{
                {u"index"_s, input.value(u"index"_s).toInt()},
                {u"name"_s, name},
                {u"icon"_s, icon},
                {u"volume"_s, percent},
                {u"muted"_s, input.value(u"mute"_s).toBool()},
                {u"corked"_s, input.value(u"corked"_s).toBool()},
            });
        }
        if (streams != m_streams) {
            m_streams = streams;
            Q_EMIT changed();
        }
    });
    process->start(pactl, {u"--format=json"_s, u"list"_s, u"sink-inputs"_s});
}

void AppVolumes::setVolume(int index, int percent)
{
    m_pendingVolume.insert(index, qBound(0, percent, 150));
    if (!m_volumeFlush.isActive()) {
        m_volumeFlush.start();
    }
}

void AppVolumes::setMuted(int index, bool muted)
{
    run({u"set-sink-input-mute"_s, QString::number(index), muted ? u"1"_s : u"0"_s});
}

void AppVolumes::run(const QStringList &args)
{
    const QString pactl = pactlPath();
    if (pactl.isEmpty()) {
        return;
    }
    auto *process = new QProcess(this);
    connect(process, &QProcess::finished, process, &QObject::deleteLater);
    process->start(pactl, args);
    // Without a subscription (dashboard closed), read the result back directly.
    if (!m_subscription) {
        m_debounce.start();
    }
}
