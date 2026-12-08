/*
 * SPDX-FileCopyrightText: 2026 The Atoll contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include <QHash>
#include <QObject>
#include <QPointer>
#include <QProcess>
#include <QTimer>
#include <QVariantList>
#include <QtQml/qqmlregistration.h>

/**
 * One volume per app: Spotify quieter, the call louder, the browser muted -
 * without opening the mixer.
 *
 * Read through pactl, which PipeWire answers like PulseAudio did, and only
 * while somebody is looking: the dashboard switches `watching` on and off, and
 * in between no process runs and nothing is polled.
 */
class AppVolumes : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Accessed through App.appVolumes")

    /** [{index, name, icon, volume (0-150), muted, corked}] */
    Q_PROPERTY(QVariantList streams READ streams NOTIFY changed)
    Q_PROPERTY(bool watching READ watching WRITE setWatching NOTIFY watchingChanged)

public:
    explicit AppVolumes(QObject *parent = nullptr);
    ~AppVolumes() override;

    QVariantList streams() const
    {
        return m_streams;
    }
    bool watching() const
    {
        return m_watching;
    }
    void setWatching(bool watching);

    /** `watching`, counted, for views that come and go. */
    Q_INVOKABLE void hold(bool on)
    {
        m_holds = qMax(0, m_holds + (on ? 1 : -1));
        setWatching(m_holds > 0);
    }
    Q_INVOKABLE void refresh();
    Q_INVOKABLE void setVolume(int index, int percent);
    Q_INVOKABLE void setMuted(int index, bool muted);

Q_SIGNALS:
    void changed();
    void watchingChanged();

private:
    void run(const QStringList &args);

    QVariantList m_streams;
    bool m_watching = false;
    int m_holds = 0;
    QPointer<QProcess> m_subscription;
    QTimer m_debounce;
    /** Volume changes are throttled: a dragged slider sends dozens a second. */
    QHash<int, int> m_pendingVolume;
    QTimer m_volumeFlush;
};
