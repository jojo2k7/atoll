/*
 * SPDX-FileCopyrightText: 2026 The Atoll contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include <QElapsedTimer>
#include <QHash>
#include <QObject>
#include <QPointer>
#include <QProcess>
#include <QStringList>
#include <QTimer>
#include <QtQml/qqmlregistration.h>

class Config;

/**
 * The island speaking back, on this machine.
 *
 * Piper when it is installed (natural, and fast enough to start talking while
 * the answer is still being written), espeak-ng otherwise (robotic, instant).
 * Text is spoken a sentence at a time as it arrives, so a long answer starts
 * being read out after its first sentence rather than after its last.
 */
class Speech : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Accessed through App.speech")

    /** piper, espeak-ng, or empty when neither is there. */
    Q_PROPERTY(QString engine READ engine NOTIFY availabilityChanged)
    Q_PROPERTY(bool available READ available NOTIFY availabilityChanged)
    /** What to install, in a sentence, when nothing can speak. */
    Q_PROPERTY(QString missing READ missing NOTIFY availabilityChanged)
    Q_PROPERTY(bool speaking READ speaking NOTIFY speakingChanged)

public:
    explicit Speech(Config *config, QObject *parent = nullptr);
    ~Speech() override;

    QString engine() const
    {
        return m_engine;
    }
    bool available() const
    {
        return !m_engine.isEmpty();
    }
    QString missing() const;
    bool speaking() const
    {
        return m_speaking;
    }

    /** Speak this (after whatever is already being said). */
    Q_INVOKABLE void say(const QString &text);
    /** Start a new streamed answer: nothing of it has been spoken yet. */
    Q_INVOKABLE void resetStream();
    /** The answer so far: speak the sentences in it that are complete and new. */
    Q_INVOKABLE void stream(const QString &soFar);
    /** The answer is complete: speak what is left of it. */
    Q_INVOKABLE void streamDone(const QString &full);
    /** Be quiet, now. */
    Q_INVOKABLE void stop();
    /** Look for an engine and voices again, after installing them. */
    Q_INVOKABLE void recheck();

    /** Markdown and links out, code blocks summarised: what is worth saying aloud. */
    static QString speakable(const QString &markdown, bool *hadCode = nullptr);
    /** Whole sentences in `text`; `rest` gets the unfinished tail. */
    static QStringList sentences(const QString &text, QString *rest = nullptr);
    /** "de" or "en", guessed from the words. */
    static QString guessLanguage(const QString &text);

Q_SIGNALS:
    void availabilityChanged();
    void speakingChanged();

private:
    struct Voice {
        QString model;
        int rate = 22050;
    };
    struct Pipeline {
        QPointer<QProcess> synth;
        QPointer<QProcess> player;
    };

    bool enabled() const;
    Voice voiceFor(const QString &language) const;
    void enqueue(const QString &text, const QString &language);
    QString spokenLanguage(const QString &text) const;
    void pump();
    void speakPiper(const QString &language, const QString &line);
    Pipeline &pipeline(const QString &language);
    void setSpeaking(bool speaking);
    void extendPlayback(qint64 ms);
    void killAll();

    Config *m_config;
    QString m_engine;
    QString m_command;
    QHash<QString, Voice> m_voices;
    QHash<QString, Pipeline> m_pipelines;
    QStringList m_queue;
    QPointer<QProcess> m_espeak;
    bool m_speaking = false;
    QElapsedTimer m_clock;
    qint64 m_playsUntil = 0;
    QTimer m_done;
    QString m_streamLanguage;
    qsizetype m_streamSpoken = 0;
    int m_streamChars = 0;
    bool m_streamCut = false;
    bool m_streamCode = false;
};
