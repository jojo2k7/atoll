/*
 * SPDX-FileCopyrightText: 2026 The Atoll contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "voicelistener.h"

#include "ai/voiceinput.h"
#include "config/config.h"
#include "voice/voicecommands.h"
#include "voice/whisperserver.h"

#include <QDir>
#include <QLoggingCategory>
#include <QFileInfo>
#include <QStandardPaths>
#include <QThread>
#include <QUrl>

#include <cmath>

using namespace Qt::StringLiterals;

// QT_LOGGING_RULES="atoll.voice.debug=true" to see what it hears and why.
Q_LOGGING_CATEGORY(lcVoice, "atoll.voice", QtWarningMsg)

namespace
{
constexpr int Rate = 16000;
constexpr int FrameBytes = Rate / 50 * 2; // 20 ms of s16 mono
constexpr int BytesPerSecond = Rate * 2;
/** How much is checked for the name at a time, and how far the checks step. */
constexpr qsizetype WakeWindow = BytesPerSecond * 3;
constexpr qsizetype WakeStep = BytesPerSecond * 2;
constexpr qsizetype MaxUtterance = BytesPerSecond * 25;

QString wakeModel(const Config *config)
{
    QString configured = config->value(u"voice.wakeModel"_s, QString()).toString();
    if (configured.startsWith(u"~/"_s)) {
        configured = QDir::homePath() + configured.mid(1);
    }
    if (!configured.isEmpty()) {
        return QFileInfo::exists(configured) ? configured : QString();
    }
    const QDir dir(QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + u"/atoll/whisper/wake"_s);
    const QFileInfoList models = dir.entryInfoList({u"ggml-*.bin"_s}, QDir::Files, QDir::Size | QDir::Reversed);
    return models.isEmpty() ? QString() : models.first().absoluteFilePath();
}
}

VoiceListener::VoiceListener(Config *config, VoiceInput *voice, QObject *parent)
    : QObject(parent)
    , m_config(config)
    , m_voice(voice)
{
    m_listenWindow.setSingleShot(true);
    connect(&m_listenWindow, &QTimer::timeout, this, [this] {
        if (m_mode == Mode::Listening && !m_inSpeech) {
            backToSleep();
            Q_EMIT listeningEnded();
        }
    });
    m_retry.setSingleShot(true);
    m_retry.setInterval(5000);
    connect(&m_retry, &QTimer::timeout, this, &VoiceListener::apply);
    m_player.setAudioOutput(&m_output);
}

VoiceListener::~VoiceListener()
{
    stopAll();
}

bool VoiceListener::enabled() const
{
    return m_config->value(u"voice.handsFree"_s, false).toBool();
}

void VoiceListener::setEnabled(bool on)
{
    m_config->setValue(u"voice.handsFree"_s, on);
}

void VoiceListener::start()
{
    m_started = true;
    connect(m_config, &Config::changed, this, &VoiceListener::apply);
    connect(m_voice, &VoiceInput::stateChanged, this, [this] {
        setPaused(u"push-to-talk"_s, m_voice->state() != u"idle"_s);
    });
    apply();
}

void VoiceListener::setPaused(const QString &reason, bool paused)
{
    const bool had = m_pauses.contains(reason);
    if (paused == had) {
        return;
    }
    if (paused) {
        m_pauses.append(reason);
    } else {
        m_pauses.removeAll(reason);
    }
    apply();
}

QStringList VoiceListener::names() const
{
    QStringList out{m_config->value(u"voice.wakeName"_s, u"Atoll"_s).toString()};
    const QVariant aliases = m_config->value(u"voice.wakeAliases"_s, QStringList());
    const QStringList extra = aliases.typeId() == QMetaType::QString
                                  ? aliases.toString().split(u',', Qt::SkipEmptyParts)
                                  : aliases.toStringList();
    for (const QString &alias : extra) {
        if (!alias.trimmed().isEmpty()) {
            out.append(alias.trimmed());
        }
    }
    return out;
}

bool VoiceListener::serversReady() const
{
    return m_main && m_main->ready() && m_wake && m_wake->ready();
}

void VoiceListener::apply()
{
    if (!m_started) {
        return;
    }
    if (!enabled()) {
        stopAll();
        setState(u"off"_s);
        return;
    }
    if (!m_voice->available()) {
        m_voice->recheck();
    }
    if (!m_voice->available() || QStandardPaths::findExecutable(u"pw-record"_s).isEmpty()) {
        stopAll();
        setState(u"off"_s, m_voice->available() ? tr("pw-record is missing.") : m_voice->missing());
        return;
    }

    // The servers stay up through pauses: loading a model is the slow part.
    const int cores = std::max(2, QThread::idealThreadCount());
    const QString mainModel = m_voice->model();
    if (m_main && m_main->model() != mainModel) {
        stopAll();
    }
    if (!m_main) {
        m_main = new WhisperServer(mainModel, std::min(8, cores / 2 + 1), this);
        const QString small = wakeModel(m_config);
        m_wake = small.isEmpty() || small == mainModel ? m_main : new WhisperServer(small, std::min(4, cores / 4 + 1), this);
        for (WhisperServer *server : {m_main, m_wake}) {
            connect(server, &WhisperServer::readyChanged, this, &VoiceListener::apply);
            connect(server, &WhisperServer::failed, this, [this](const QString &why) {
                stopAll();
                setState(u"off"_s, why);
                m_retry.start(); // after a crash, try again in a moment
            });
        }
        m_main->start();
        if (m_wake != m_main) {
            m_wake->start();
        }
    }
    if (!serversReady()) {
        setState(u"starting"_s);
        return;
    }
    if (!m_pauses.isEmpty()) {
        stopRecorder();
        setState(u"paused"_s);
        return;
    }
    if (!m_recorder) {
        startRecorder();
    }
    if (m_state == u"off"_s || m_state == u"starting"_s || m_state == u"paused"_s) {
        setState(m_mode == Mode::Listening ? u"listening"_s : u"sleeping"_s);
    }
}

void VoiceListener::startRecorder()
{
    auto *process = new QProcess(this);
    m_recorder = process;
    WhisperServer::tieToParent(process);
    m_carry.clear();
    m_utterance.clear();
    m_preroll.clear();
    m_recent.clear();
    m_inSpeech = false;
    m_frames = 0;
    connect(process, &QProcess::readyReadStandardOutput, this, &VoiceListener::onAudio);
    connect(process, &QProcess::finished, this, [this, process] {
        process->deleteLater();
        if (m_recorder == process) {
            // Not stopped on purpose: the audio server went away. Come back.
            m_recorder = nullptr;
            m_retry.start();
        }
    });
    // For testing: ATOLL_VOICE_INPUT plays a file through the listener at the
    // pace it was spoken, in place of the microphone.
    const QString testInput = qEnvironmentVariable("ATOLL_VOICE_INPUT");
    if (!testInput.isEmpty()) {
        process->start(QStandardPaths::findExecutable(u"ffmpeg"_s),
                       {u"-loglevel"_s, u"error"_s, u"-re"_s, u"-i"_s, testInput, u"-f"_s, u"s16le"_s, u"-ar"_s,
                        u"16000"_s, u"-ac"_s, u"1"_s, u"-"_s});
        return;
    }
    // Named, so the privacy dot says who has the microphone.
    process->start(QStandardPaths::findExecutable(u"pw-record"_s),
                   {u"--raw"_s, u"--rate"_s, u"16000"_s, u"--channels"_s, u"1"_s, u"--format"_s, u"s16"_s,
                    u"--media-role"_s, u"Communication"_s, u"-P"_s,
                    u"{ application.name = \"Atoll (listening)\" node.description = \"Atoll hands-free\" }"_s, u"-"_s});
}

void VoiceListener::stopRecorder()
{
    if (m_recorder) {
        QProcess *process = m_recorder;
        m_recorder = nullptr;
        process->kill();
    }
    m_inSpeech = false;
    m_utterance.clear();
    m_wakeAt = -1;
}

void VoiceListener::stopAll()
{
    stopRecorder();
    m_listenWindow.stop();
    m_mode = Mode::Sleeping;
    if (m_wake && m_wake != m_main) {
        m_wake->stop();
        m_wake->deleteLater();
    }
    if (m_main) {
        m_main->stop();
        m_main->deleteLater();
    }
    m_main = nullptr;
    m_wake = nullptr;
    m_wakeBusy = false;
}

void VoiceListener::setState(const QString &state, const QString &error)
{
    if (state == m_state && error == m_error) {
        return;
    }
    m_state = state;
    m_error = error;
    if (state != u"listening"_s && m_level != 0) {
        m_level = 0;
        Q_EMIT levelChanged();
    }
    Q_EMIT stateChanged();
}

void VoiceListener::onAudio()
{
    if (!m_recorder) {
        return;
    }
    m_carry += m_recorder->readAllStandardOutput();
    qsizetype offset = 0;
    while (m_carry.size() - offset >= FrameBytes) {
        onFrame(m_carry.constData() + offset, FrameBytes);
        offset += FrameBytes;
    }
    m_carry.remove(0, offset);
}

void VoiceListener::onFrame(const char *frame, int bytes)
{
    const auto *samples = reinterpret_cast<const qint16 *>(frame);
    const int count = bytes / 2;
    double sum = 0;
    for (int i = 0; i < count; ++i) {
        sum += double(samples[i]) * samples[i];
    }
    const double rms = std::sqrt(sum / count);
    const double db = rms > 0 ? 20.0 * std::log10(rms / 32768.0) : -100.0;

    // The room's own noise: it follows the quiet moments down quickly and
    // creeps up slowly, so a voice never becomes "the room". A sound that goes
    // on and on (a fan, a game's music) does, after half a minute or so.
    ++m_frames;
    if (m_frames == 1) {
        m_floor = std::min(db, -60.0);
    } else if (db < m_floor) {
        m_floor = m_floor * 0.7 + db * 0.3;
    } else {
        const bool longSound = m_inSpeech && m_utterance.size() > BytesPerSecond * 8;
        const double rise = !m_inSpeech ? 0.002 : longSound ? 0.001 : 0.0;
        m_floor = m_floor * (1.0 - rise) + db * rise;
    }
    m_floor = std::clamp(m_floor, -90.0, -30.0);
    const double margin = m_config->value(u"voice.sensitivityDb"_s, 12).toDouble();
    const bool loud = db > std::max(m_floor + margin, -58.0) && m_ignoreFrames <= 0;
    if (m_ignoreFrames > 0) {
        --m_ignoreFrames;
    }

    if (m_mode == Mode::Listening && ++m_levelTick % 3 == 0) {
        m_level = std::clamp((db - m_floor) / 40.0, 0.0, 1.0);
        Q_EMIT levelChanged();
    }

    m_recent.append(loud);
    if (m_recent.size() > 6) {
        m_recent.removeFirst();
    }

    if (!m_inSpeech) {
        m_preroll.append(frame, bytes);
        if (m_preroll.size() > BytesPerSecond * 2 / 5) { // 400 ms before it started
            m_preroll.remove(0, m_preroll.size() - BytesPerSecond * 2 / 5);
        }
        if (std::count(m_recent.cbegin(), m_recent.cend(), true) >= 4) {
            m_inSpeech = true;
            m_silentFrames = 0;
            m_utterance = m_preroll;
            m_preroll.clear();
            m_checkedUpTo = 0;
            m_wakeAt = -1;
            ++m_utteranceId;
            qCDebug(lcVoice) << "speech starts" << m_utteranceId << "at" << db << "dB, floor" << m_floor;
            if (m_mode == Mode::Listening) {
                m_listenWindow.stop(); // speaking now; the window is no longer the limit
            }
        }
        return;
    }

    m_utterance.append(frame, bytes);
    m_silentFrames = loud ? 0 : m_silentFrames + 1;
    // The end of a sentence: a pause, longer when a command is being given.
    const bool awake = m_mode == Mode::Listening || m_wakeAt >= 0;
    const int endFrames = (awake ? m_config->value(u"voice.endSilenceMs"_s, 900).toInt() : 600) / 20;
    if (m_silentFrames >= endFrames || m_utterance.size() >= MaxUtterance) {
        speechEnded();
        return;
    }
    // While waiting for the name, look at long stretches a window at a time.
    if (m_mode == Mode::Sleeping && !m_speaking && m_wakeAt < 0 && m_utterance.size() - m_checkedUpTo >= WakeWindow) {
        const qsizetype from = m_checkedUpTo;
        m_checkedUpTo += WakeStep;
        if (!m_wakeBusy) { // still on the last window: the next one overlaps this
            checkWake(m_utterance.mid(from, WakeWindow), from, false);
        }
    }
}

void VoiceListener::setSpeaking(bool speaking)
{
    if (m_speaking == speaking) {
        return;
    }
    m_speaking = speaking;
    if (speaking) {
        // Whatever is being heard right now is (also) the island's own voice.
        m_inSpeech = false;
        m_utterance.clear();
        m_recent.clear();
        m_wakeAt = -1;
        if (m_mode == Mode::Listening && m_state != u"transcribing"_s) {
            m_pendingReply = std::max(m_pendingReply, 8);
            backToSleep();
        }
        return;
    }
    // The tail of the voice is still in the room for a moment.
    m_ignoreFrames = 15;
    m_inSpeech = false;
    m_utterance.clear();
    if (m_pendingReply > 0) {
        const int seconds = m_pendingReply;
        m_pendingReply = 0;
        enterListening(seconds);
    }
}

void VoiceListener::holdQuickClose(bool on)
{
    m_quickClose = std::max(0, m_quickClose + (on ? 1 : -1));
}

void VoiceListener::checkQuick(const QByteArray &pcm)
{
    // Short sentences only: "stop", "close the menu".
    if (!m_wake || pcm.size() > BytesPerSecond * 5 / 2) {
        return;
    }
    m_wake->transcribe(pcm, m_config->value(u"ai.voice.language"_s, u"auto"_s).toString(), QString(),
                       [this](const QString &text) {
                           qCDebug(lcVoice) << "quick check" << text;
                           if (VoiceCommands::isClose(text)) {
                               m_lastHeard = text;
                               Q_EMIT heardSomething();
                               Q_EMIT heard(text.trimmed());
                           }
                       });
}

void VoiceListener::speechEnded()
{
    qCDebug(lcVoice) << "speech ends" << m_utteranceId << double(m_utterance.size()) / BytesPerSecond << "s, floor" << m_floor;
    m_inSpeech = false;
    const QByteArray utterance = m_utterance;
    m_utterance.clear();
    m_recent.clear();
    m_ended = utterance;
    m_endedId = m_utteranceId;
    if (utterance.size() < BytesPerSecond * 3 / 10) {
        if (m_mode == Mode::Listening && !m_listenWindow.isActive()) {
            m_listenWindow.start(3000);
        }
        return; // a click, a cough
    }
    if (m_speaking) {
        checkQuick(utterance); // only "stop" gets through the island's own voice
        return;
    }
    if (m_mode == Mode::Listening) {
        transcribeCommand(utterance, false);
        return;
    }
    if (m_wakeAt >= 0) {
        transcribeCommand(utterance.mid(m_wakeAt), true);
        m_wakeAt = -1;
        return;
    }
    if (m_wokeId == m_utteranceId) {
        return; // a window check already found the name and took over
    }
    // A short sentence, or the tail of a long one: is the name in it?
    const qsizetype from = std::max<qsizetype>(0, std::min(m_checkedUpTo, utterance.size() - WakeWindow));
    checkWake(utterance.mid(from), from, true);
}

void VoiceListener::checkWake(const QByteArray &window, qsizetype from, bool final)
{
    if (!m_wake) {
        return;
    }
    m_wakeBusy = !final || m_wakeBusy;
    const int id = m_utteranceId;
    const QByteArray whole = final ? m_ended : QByteArray();
    const QStringList wakeNames = names();
    // No prompt with the name: whisper takes a prompt as words already said
    // and leaves them out of what it writes down - the name included.
    m_wake->transcribe(window, m_config->value(u"ai.voice.language"_s, u"auto"_s).toString(), QString(),
                       [this, id, from, final, whole, wakeNames](const QString &text) {
                           if (!final) {
                               m_wakeBusy = false;
                           }
                           qCDebug(lcVoice) << "wake check" << id << (final ? "final" : "window") << text;
                           if (!text.isEmpty() && VoiceCommands::wake(text, wakeNames).woke) {
                               onWake(id, from, final, whole);
                           } else if (final && m_quickClose > 0 && !m_speaking && VoiceCommands::isClose(text)) {
                               m_lastHeard = text;
                               Q_EMIT heardSomething();
                               Q_EMIT heard(text.trimmed());
                           }
                       });
}

void VoiceListener::onWake(int id, qsizetype from, bool final, const QByteArray &whole)
{
    if (m_mode != Mode::Sleeping || m_wokeId == id) {
        return;
    }
    m_wokeId = id;
    Q_EMIT woke();
    chime();
    if (final) {
        // The sentence is already over: write down all of it properly.
        transcribeCommand(whole.mid(from), true);
    } else if (id == m_utteranceId && m_inSpeech) {
        // Still talking: the command runs from here to the pause.
        m_wakeAt = from;
        setState(u"listening"_s);
    } else if (id == m_endedId) {
        // It ended while the name was being looked for.
        transcribeCommand(m_ended.mid(from), true);
    } else {
        enterListening(8);
    }
}

void VoiceListener::transcribeCommand(const QByteArray &pcm, bool fromWake)
{
    setState(u"transcribing"_s);
    m_listenWindow.stop();
    const QStringList wakeNames = names();
    m_main->transcribe(pcm, m_config->value(u"ai.voice.language"_s, u"auto"_s).toString(), QString(),
                       [this, fromWake, wakeNames](const QString &text) {
                           if (!m_main) {
                               return;
                           }
                           qCDebug(lcVoice) << "command" << text;
                           QString said = VoiceCommands::normalize(text).isEmpty() ? QString() : text;
                           if (!said.isEmpty()) {
                               m_lastHeard = said;
                               Q_EMIT heardSomething();
                           }
                           // Said again in a reply ("Atoll, yes"): the name is not the answer.
                           const VoiceCommands::Wake wake = VoiceCommands::wake(said, wakeNames);
                           if (wake.woke) {
                               said = wake.rest;
                           } else if (fromWake) {
                               // The small model heard the name and the big one did not:
                               // trust the big one and go back to waiting.
                               backToSleep();
                               return;
                           }
                           if (VoiceCommands::normalize(said).isEmpty()) {
                               if (fromWake || wake.woke) {
                                   enterListening(8); // just the name: listen for what comes next
                               } else if (m_mode == Mode::Listening) {
                                   enterListening(4); // noise; give it a little longer
                               }
                               return;
                           }
                           backToSleep();
                           Q_EMIT heard(said.trimmed());
                       });
}

void VoiceListener::enterListening(int seconds)
{
    m_mode = Mode::Listening;
    m_listenWindow.start(std::clamp(seconds, 2, 120) * 1000);
    if (m_state != u"paused"_s) {
        setState(u"listening"_s);
    }
}

void VoiceListener::backToSleep()
{
    m_mode = Mode::Sleeping;
    m_listenWindow.stop();
    if (m_recorder && m_state != u"paused"_s) {
        setState(u"sleeping"_s);
    }
}

void VoiceListener::expectReply(int seconds)
{
    if (m_speaking) {
        m_pendingReply = std::max(m_pendingReply, seconds); // after the island has finished talking
        return;
    }
    if (!m_recorder || m_state == u"transcribing"_s) {
        return;
    }
    if (m_inSpeech && m_mode == Mode::Sleeping) {
        m_mode = Mode::Listening; // whatever is being said now is the answer
        setState(u"listening"_s);
        return;
    }
    enterListening(seconds);
}

void VoiceListener::stopExpecting()
{
    m_pendingReply = 0;
    if (m_mode == Mode::Listening && m_state != u"transcribing"_s) {
        backToSleep();
    }
}

void VoiceListener::chime()
{
    if (!m_config->value(u"voice.chime"_s, true).toBool()) {
        return;
    }
    const QString file = u"/usr/share/sounds/freedesktop/stereo/message-new-instant.oga"_s;
    if (!QFileInfo::exists(file)) {
        return;
    }
    m_player.setSource(QUrl::fromLocalFile(file));
    m_output.setVolume(0.5);
    m_player.play();
    // The microphone hears the chime too; it is not speech.
    m_ignoreFrames = 25;
}

QVariantMap VoiceListener::interpret(const QString &text, const QVariantMap &context) const
{
    return VoiceCommands::interpret(text, context);
}
