/*
 * SPDX-FileCopyrightText: 2026 The Atoll contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include <QAudioOutput>
#include <QMediaPlayer>
#include <QObject>
#include <QPointer>
#include <QProcess>
#include <QTimer>
#include <QVariantMap>
#include <QtQml/qqmlregistration.h>

class Config;
class VoiceInput;
class WhisperServer;

/**
 * Hands-free: the island listens for its name and then for what to do.
 *
 * Opt-in, because it means an open microphone. The audio stays in memory and
 * on this machine: pw-record hands it over, a simple level detector finds
 * where somebody is speaking, and only those stretches go to whisper.cpp -
 * first to a tiny model that only has to notice the name, then, once it has,
 * to the full model for what was said. Nothing is kept afterwards.
 *
 * No voice training: whisper understands any voice, so the name works for
 * whoever says it. It pauses while the screen is locked and while another app
 * has the microphone (a call), and the privacy dot shows it like any capture.
 */
class VoiceListener : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Accessed through App.listener")

    /** off, starting, paused, sleeping (waiting for the name), listening, transcribing */
    Q_PROPERTY(QString state READ state NOTIFY stateChanged)
    Q_PROPERTY(QString error READ error NOTIFY stateChanged)
    /** Whether it is on in the settings (it may still be paused). */
    Q_PROPERTY(bool enabled READ enabled NOTIFY stateChanged)
    /** The last thing it wrote down, for checking how it spells the name. */
    Q_PROPERTY(QString lastHeard READ lastHeard NOTIFY heardSomething)
    /** 0..1 while listening, for the island to pulse with. */
    Q_PROPERTY(double level READ level NOTIFY levelChanged)

public:
    VoiceListener(Config *config, VoiceInput *voice, QObject *parent = nullptr);
    ~VoiceListener() override;

    QString state() const
    {
        return m_state;
    }
    QString error() const
    {
        return m_error;
    }
    bool enabled() const;
    QString lastHeard() const
    {
        return m_lastHeard;
    }
    double level() const
    {
        return m_level;
    }

    /** Follow the setting from now on; only the island process calls this. */
    void start();
    /** Something outside wants the microphone left alone (locked, in a call). */
    void setPaused(const QString &reason, bool paused);

    /**
     * Listen without waiting for the name, for up to `seconds`: the island
     * asked something, or an answer may get a follow-up.
     */
    Q_INVOKABLE void expectReply(int seconds);
    Q_INVOKABLE void stopExpecting();
    /** The island is talking: only a plain "stop" counts, its own voice must not. */
    Q_INVOKABLE void setSpeaking(bool speaking);
    /**
     * Something is open (the dashboard, an answer): "close" and "stop" work
     * without the name. Counted, for islands on several screens.
     */
    Q_INVOKABLE void holdQuickClose(bool on);
    /** On or off, written to the settings. */
    Q_INVOKABLE void setEnabled(bool on);
    /** See VoiceCommands::interpret. */
    Q_INVOKABLE QVariantMap interpret(const QString &text, const QVariantMap &context) const;

Q_SIGNALS:
    void stateChanged();
    void levelChanged();
    void heardSomething();
    /** The name was heard; a command may follow. */
    void woke();
    /** What to do, with the name already taken off. */
    void heard(const QString &text);
    /** The window for a reply passed without one. */
    void listeningEnded();

private:
    enum class Mode { Sleeping, Listening };

    void apply();
    void startRecorder();
    void stopRecorder();
    void stopAll();
    void setState(const QString &state, const QString &error = {});
    void onAudio();
    void onFrame(const char *frame, int bytes);
    void speechEnded();
    void checkWake(const QByteArray &window, qsizetype from, bool final);
    void onWake(int id, qsizetype from, bool final, const QByteArray &whole);
    void transcribeCommand(const QByteArray &pcm, bool fromWake);
    void enterListening(int seconds);
    void backToSleep();
    void chime();
    QStringList names() const;
    bool serversReady() const;

    Config *m_config;
    VoiceInput *m_voice;
    QString m_state = QStringLiteral("off");
    QString m_error;
    QString m_lastHeard;
    double m_level = 0;
    bool m_started = false;
    QStringList m_pauses;

    WhisperServer *m_main = nullptr;
    WhisperServer *m_wake = nullptr; //!< may be m_main
    QPointer<QProcess> m_recorder;
    QByteArray m_carry;

    // Speech detection, in 20 ms frames.
    Mode m_mode = Mode::Sleeping;
    double m_floor = -60;
    int m_frames = 0;
    QList<bool> m_recent;
    bool m_inSpeech = false;
    int m_silentFrames = 0;
    QByteArray m_preroll;
    QByteArray m_utterance; //!< everything since this stretch of speech began
    qsizetype m_checkedUpTo = 0;
    /** Each stretch of speech has a number, so late answers find the right one. */
    int m_utteranceId = 0;
    int m_wokeId = -1;
    int m_endedId = -1;
    QByteArray m_ended;
    bool m_wakeBusy = false;
    /** Set once the name was found in this utterance: from where the command starts. */
    qsizetype m_wakeAt = -1;
    int m_ignoreFrames = 0;
    int m_levelTick = 0;

    bool m_speaking = false;
    int m_quickClose = 0;
    /** A reply window asked for while the island was talking; opened when it stops. */
    int m_pendingReply = 0;
    void checkQuick(const QByteArray &pcm);

    QTimer m_listenWindow;
    QTimer m_retry;
    QMediaPlayer m_player;
    QAudioOutput m_output;
};
