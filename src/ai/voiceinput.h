/*
 * SPDX-FileCopyrightText: 2026 The Atoll contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include <QElapsedTimer>
#include <QObject>
#include <QPointer>
#include <QProcess>
#include <QTimer>
#include <QtQml/qqmlregistration.h>

class Config;

/**
 * Talking to the assistant instead of typing to it.
 *
 * The microphone is recorded with pw-record and transcribed by whisper.cpp on
 * this machine: no audio leaves it, which is the only way a microphone on a
 * desktop island is acceptable. Nothing listens until asked - recording starts
 * on a press and ends on release (or on a second press), and the privacy dot
 * shows it like any other capture, because it is one.
 */
class VoiceInput : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Accessed through App.voice")

    /** idle, recording or transcribing. */
    Q_PROPERTY(QString state READ state NOTIFY stateChanged)
    Q_PROPERTY(QString error READ error NOTIFY stateChanged)
    /** Whether whisper.cpp and a model were found. */
    Q_PROPERTY(bool available READ available NOTIFY stateChanged)
    /** What is missing, in a sentence, when it is not available. */
    Q_PROPERTY(QString missing READ missing NOTIFY stateChanged)

public:
    explicit VoiceInput(Config *config, QObject *parent = nullptr);
    ~VoiceInput() override;

    QString state() const
    {
        return m_state;
    }
    QString error() const
    {
        return m_error;
    }
    bool available() const
    {
        return !m_command.isEmpty() && !m_model.isEmpty();
    }
    QString missing() const;
    /** The model push-to-talk uses; hands-free shares it. */
    QString model() const
    {
        return m_model;
    }

    Q_INVOKABLE void start();
    /** Stop recording and transcribe what was said. */
    Q_INVOKABLE void stop();
    Q_INVOKABLE void toggle();
    /** Throw the recording away. */
    Q_INVOKABLE void cancel();
    /** Look for whisper.cpp and a model again, after installing them. */
    Q_INVOKABLE void recheck();

Q_SIGNALS:
    void stateChanged();
    void transcribed(const QString &text);

private:
    void setState(const QString &state, const QString &error = {});
    void transcribe();
    void cleanUp();

    Config *m_config;
    QString m_state = QStringLiteral("idle");
    QString m_error;
    QString m_command;
    QString m_model;
    QString m_file;
    QPointer<QProcess> m_recorder;
    QPointer<QProcess> m_whisper;
    QElapsedTimer m_since;
    QTimer m_limit;
};
