/*
 * SPDX-FileCopyrightText: 2026 The Atoll contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include <QNetworkAccessManager>
#include <QObject>
#include <QPointer>
#include <QProcess>
#include <QTimer>

#include <functional>

/**
 * A whisper.cpp server holding one model in memory, so a phrase is written
 * down in a fraction of a second instead of after loading the model again.
 *
 * It listens on 127.0.0.1 only, on a port nobody else has, and exists only
 * while hands-free listening is on.
 */
class WhisperServer : public QObject
{
    Q_OBJECT

public:
    WhisperServer(const QString &model, int threads, QObject *parent = nullptr);
    ~WhisperServer() override;

    void start();
    void stop();
    bool ready() const
    {
        return m_ready;
    }
    QString model() const
    {
        return m_model;
    }

    using Done = std::function<void(const QString &text)>;
    /**
     * Write down 16 kHz mono 16-bit samples. `prompt` nudges the spelling of
     * names. The answer is empty when nothing was understood or it failed.
     */
    void transcribe(const QByteArray &pcm, const QString &language, const QString &prompt, Done done);

    /** Make a child process end when Atoll does, even when Atoll is killed. */
    static void tieToParent(QProcess *process);

    /** A WAV file around raw 16 kHz mono 16-bit samples. */
    static QByteArray wav(const QByteArray &pcm);

Q_SIGNALS:
    void readyChanged(bool ready);
    void failed(const QString &why);

private:
    void probe();

    QString m_model;
    int m_threads;
    int m_port = 0;
    bool m_ready = false;
    int m_probes = 0;
    QPointer<QProcess> m_process;
    QNetworkAccessManager m_network;
    QTimer m_probe;
};
