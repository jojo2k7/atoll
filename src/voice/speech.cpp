/*
 * SPDX-FileCopyrightText: 2026 The Atoll contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "speech.h"

#include "config/config.h"
#include "voice/whisperserver.h"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QStandardPaths>

using namespace Qt::StringLiterals;

namespace
{
QString expand(QString path)
{
    if (path.startsWith(u"~/"_s)) {
        path = QDir::homePath() + path.mid(1);
    }
    return path;
}

QString dataDir()
{
    return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + u"/atoll/tts"_s;
}
}

Speech::Speech(Config *config, QObject *parent)
    : QObject(parent)
    , m_config(config)
{
    m_clock.start();
    m_done.setSingleShot(true);
    connect(&m_done, &QTimer::timeout, this, [this] {
        if (m_queue.isEmpty() && !m_espeak) {
            setSpeaking(false);
        }
    });
    recheck();
}

Speech::~Speech()
{
    killAll();
}

bool Speech::enabled() const
{
    return m_config->value(u"tts.enabled"_s, true).toBool();
}

QString Speech::missing() const
{
    if (!m_command.isEmpty() && m_engine.isEmpty()) {
        return tr("Piper is installed but no voice was found. Put a voice (.onnx with its .onnx.json) in ~/.local/share/atoll/tts/voices.");
    }
    return tr("Nothing to speak with. Install espeak-ng (pacman -S espeak-ng) for an instant robotic voice, or piper-tts-bin from the AUR and a voice for a natural one.");
}

void Speech::recheck()
{
    const QString before = m_engine;
    killAll();
    m_engine.clear();
    m_command.clear();
    m_voices.clear();

    // Piper first: the plain name "piper" is also a mouse configuration tool,
    // so only the TTS names and Atoll's own folder are looked at.
    const QString configured = expand(m_config->value(u"tts.command"_s, QString()).toString());
    QStringList candidates;
    if (!configured.isEmpty()) {
        candidates << configured;
    }
    candidates << QStandardPaths::findExecutable(u"piper-tts"_s) << dataDir() + u"/piper/piper"_s
               << u"/opt/piper-tts/piper"_s;
    for (const QString &candidate : std::as_const(candidates)) {
        if (!candidate.isEmpty() && QFileInfo(candidate).isExecutable()) {
            m_command = candidate;
            break;
        }
    }
    if (!m_command.isEmpty()) {
        QStringList places{dataDir() + u"/voices"_s, u"/usr/share/piper-voices"_s, u"/usr/share/piper/voices"_s,
                           u"/opt/piper-tts/voices"_s};
        for (const QString &place : std::as_const(places)) {
            QDirIterator it(place, {u"*.onnx"_s}, QDir::Files, QDirIterator::Subdirectories);
            while (it.hasNext()) {
                const QString model = it.next();
                const QString name = QFileInfo(model).fileName();
                const QString language = name.left(2).toLower();
                if (m_voices.contains(language) && !name.contains(u"medium"_s)) {
                    continue; // medium voices are the sweet spot of speed and sound
                }
                Voice voice{model, 22050};
                QFile json(model + u".json"_s);
                if (json.open(QIODevice::ReadOnly)) {
                    voice.rate = QJsonDocument::fromJson(json.readAll())
                                     .object()
                                     .value(u"audio"_s)
                                     .toObject()
                                     .value(u"sample_rate"_s)
                                     .toInt(22050);
                }
                m_voices.insert(language, voice);
            }
        }
        for (const QString &language : {u"en"_s, u"de"_s}) {
            const QString chosen = expand(m_config->value(u"tts.voice."_s + language, QString()).toString());
            if (!chosen.isEmpty() && QFileInfo::exists(chosen)) {
                m_voices.insert(language, Voice{chosen, m_voices.value(language).rate});
            }
        }
        if (!m_voices.isEmpty() && !QStandardPaths::findExecutable(u"pw-play"_s).isEmpty()) {
            m_engine = u"piper"_s;
        }
    }
    if (m_engine.isEmpty() && !QStandardPaths::findExecutable(u"espeak-ng"_s).isEmpty()) {
        m_engine = u"espeak-ng"_s;
    }
    if (m_engine != before) {
        Q_EMIT availabilityChanged();
    }
}

QString Speech::speakable(const QString &markdown, bool *hadCode)
{
    QString text = markdown;
    static const QRegularExpression fence(u"```.*?(```|$)"_s, QRegularExpression::DotMatchesEverythingOption);
    const bool code = fence.match(text).hasMatch();
    text.replace(fence, u" "_s);
    if (hadCode) {
        *hadCode = code;
    }
    static const QRegularExpression link(u"\\[([^\\]]+)\\]\\([^)]*\\)"_s);
    text.replace(link, u"\\1"_s);
    static const QRegularExpression url(u"https?://\\S+"_s);
    text.replace(url, QString());
    static const QRegularExpression heading(u"^\\s{0,3}#{1,6}\\s*"_s, QRegularExpression::MultilineOption);
    text.replace(heading, QString());
    static const QRegularExpression bullet(u"^\\s*(?:[-*+•]|\\d+[.)])\\s+"_s, QRegularExpression::MultilineOption);
    text.replace(bullet, QString());
    static const QRegularExpression emphasis(u"[*_`~|>]+"_s);
    text.replace(emphasis, QString());
    // A list item without a full stop still ends a sentence when spoken.
    static const QRegularExpression lineEnd(u"([^.!?:;,\\s])\\s*\\n"_s);
    text.replace(lineEnd, u"\\1.\n"_s);
    return text;
}

QStringList Speech::sentences(const QString &text, QString *rest)
{
    QStringList out;
    // A full stop after a digit is a list number or a decimal, not an end.
    static const QRegularExpression end(u"(?<!\\d)[.!?…]+[\"')\\]]*(?:\\s+|$)|\\n+"_s);
    qsizetype from = 0;
    for (auto it = end.globalMatch(text); it.hasNext();) {
        const auto m = it.next();
        // Punctuation at the very end may still be growing ("..."); wait for
        // what follows it.
        if (m.capturedEnd() == text.size() && !m.captured().contains(QRegularExpression(u"\\s"_s))) {
            break;
        }
        const QString sentence = text.mid(from, m.capturedEnd() - from).simplified();
        if (sentence.size() > 1) {
            out.append(sentence);
        }
        from = m.capturedEnd();
    }
    if (rest) {
        *rest = text.mid(from);
    }
    return out;
}

QString Speech::guessLanguage(const QString &text)
{
    static const QRegularExpression german(
        u"[äöüß]|\\b(der|die|das|und|ist|nicht|ich|du|ein|eine|mit|für|auf|wie|was|zu|es|sie|wir|bitte|danke)\\b"_s,
        QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression english(
        u"\\b(the|and|is|not|you|it|of|to|for|with|what|this|that|are|on|please|thanks)\\b"_s,
        QRegularExpression::CaseInsensitiveOption);
    int de = 0;
    int en = 0;
    for (auto it = german.globalMatch(text); it.hasNext(); it.next()) {
        ++de;
    }
    for (auto it = english.globalMatch(text); it.hasNext(); it.next()) {
        ++en;
    }
    return de > en ? u"de"_s : u"en"_s;
}

void Speech::say(const QString &text)
{
    if (!enabled() || !available()) {
        return;
    }
    const QString language = spokenLanguage(text);
    QString rest;
    QStringList parts = sentences(text, &rest);
    if (!rest.trimmed().isEmpty()) {
        parts.append(rest);
    }
    for (const QString &part : std::as_const(parts)) {
        enqueue(speakable(part), language);
    }
}

QString Speech::spokenLanguage(const QString &text) const
{
    const QString configured = m_config->value(u"tts.language"_s, u"auto"_s).toString();
    return configured == u"auto"_s ? guessLanguage(text) : configured;
}

void Speech::resetStream()
{
    m_streamSpoken = 0;
    m_streamChars = 0;
    m_streamCut = false;
    m_streamCode = false;
    m_streamLanguage.clear();
}

void Speech::stream(const QString &soFar)
{
    if (!enabled() || !available()) {
        return;
    }
    if (soFar.size() < m_streamSpoken) {
        resetStream(); // a new answer replaced the old one
    }
    if (m_streamCut) {
        return;
    }
    if (m_streamLanguage.isEmpty() && soFar.size() > 20) {
        m_streamLanguage = spokenLanguage(soFar);
    }
    const QString language = m_streamLanguage.isEmpty() ? spokenLanguage(soFar) : m_streamLanguage;
    const int limit = m_config->value(u"tts.maxChars"_s, 900).toInt();
    auto speak = [&](const QString &raw) {
        const QString line = speakable(raw).simplified();
        if (line.isEmpty()) {
            return true;
        }
        if (m_streamChars > 0 && m_streamChars + line.size() > limit) {
            m_streamCut = true;
            enqueue(language == u"de"_s ? u"Der Rest steht auf dem Bildschirm."_s : u"The rest is on screen."_s,
                    language);
            return false;
        }
        m_streamChars += int(line.size());
        enqueue(line, language);
        return true;
    };

    // Walk the new text: prose is spoken a sentence at a time, code blocks
    // are skipped whole (and mentioned once at the end).
    const QString fence = u"```"_s;
    qsizetype pos = m_streamSpoken;
    while (true) {
        const qsizetype open = soFar.indexOf(fence, pos);
        if (open < 0) {
            QString rest;
            for (const QString &sentence : sentences(soFar.mid(pos), &rest)) {
                if (!speak(sentence)) {
                    return;
                }
            }
            m_streamSpoken = soFar.size() - rest.size();
            return;
        }
        // Prose before a code block is finished: the block ends it.
        QString rest;
        for (const QString &sentence : sentences(soFar.mid(pos, open - pos), &rest)) {
            if (!speak(sentence)) {
                return;
            }
        }
        if (!rest.trimmed().isEmpty() && !speak(rest)) {
            return;
        }
        m_streamCode = true;
        const qsizetype close = soFar.indexOf(fence, open + 3);
        if (close < 0) {
            m_streamSpoken = open; // wait here until the block closes
            return;
        }
        pos = close + 3;
        m_streamSpoken = pos;
    }
}

void Speech::streamDone(const QString &full)
{
    stream(full + u"\n"_s);
    if (m_streamCode && !m_streamCut) {
        const QString language = m_streamLanguage.isEmpty() ? spokenLanguage(full) : m_streamLanguage;
        enqueue(language == u"de"_s ? u"Den Code findest du auf dem Bildschirm."_s : u"The code is on screen."_s,
                language);
    }
    resetStream();
}

void Speech::enqueue(const QString &text, const QString &language)
{
    const QString line = text.simplified();
    if (line.isEmpty() || !enabled() || !available()) {
        return;
    }
    m_queue.append(language + u'\t' + line);
    setSpeaking(true);
    pump();
}

void Speech::pump()
{
    if (m_engine == u"piper"_s) {
        // Piper takes lines as fast as they come and speaks them in order.
        while (!m_queue.isEmpty()) {
            const QString item = m_queue.takeFirst();
            speakPiper(item.section(u'\t', 0, 0), item.section(u'\t', 1));
        }
        return;
    }
    if (m_espeak || m_queue.isEmpty()) {
        return;
    }
    const QString item = m_queue.takeFirst();
    const QString language = item.section(u'\t', 0, 0);
    const double speed = m_config->value(u"tts.speed"_s, 1.0).toDouble();
    auto *process = new QProcess(this);
    m_espeak = process;
    WhisperServer::tieToParent(process);
    connect(process, &QProcess::finished, this, [this, process] {
        process->deleteLater();
        if (m_espeak == process) {
            m_espeak = nullptr;
        }
        if (m_queue.isEmpty()) {
            m_done.start(150);
        } else {
            pump();
        }
    });
    process->start(QStandardPaths::findExecutable(u"espeak-ng"_s),
                   {u"-v"_s, language == u"de"_s ? u"de"_s : u"en-us"_s, u"-s"_s, QString::number(int(175 * speed)),
                    item.section(u'\t', 1)});
}

Speech::Pipeline &Speech::pipeline(const QString &language)
{
    Pipeline &p = m_pipelines[language];
    if (p.synth && p.player) {
        return p;
    }
    const Voice voice = voiceFor(language);
    auto *player = new QProcess(this);
    WhisperServer::tieToParent(player);
    player->start(QStandardPaths::findExecutable(u"pw-play"_s),
                  {u"--raw"_s, u"--rate"_s, QString::number(voice.rate), u"--channels"_s, u"1"_s, u"--format"_s,
                   u"s16"_s, u"--media-role"_s, u"Notification"_s, u"-P"_s,
                   u"{ application.name = \"Atoll (speaking)\" }"_s, u"-"_s});
    auto *synth = new QProcess(this);
    WhisperServer::tieToParent(synth);
    connect(synth, &QProcess::readyReadStandardError, synth, [synth] { synth->readAllStandardError(); });
    connect(synth, &QProcess::readyReadStandardOutput, this, [this, synth, player, rate = voice.rate] {
        const QByteArray audio = synth->readAllStandardOutput();
        if (player->state() == QProcess::Running) {
            player->write(audio);
        }
        extendPlayback(qint64(audio.size()) * 1000 / (rate * 2));
    });
    for (QProcess *process : {synth, player}) {
        connect(process, &QProcess::finished, process, &QObject::deleteLater);
    }
    const double speed = std::clamp(m_config->value(u"tts.speed"_s, 1.0).toDouble(), 0.5, 2.0);
    synth->start(m_command, {u"--model"_s, voice.model, u"--output-raw"_s, u"--length_scale"_s,
                             QString::number(1.0 / speed, 'f', 2), u"--sentence_silence"_s, u"0.15"_s});
    p.synth = synth;
    p.player = player;
    return p;
}

Speech::Voice Speech::voiceFor(const QString &language) const
{
    if (m_voices.contains(language)) {
        return m_voices.value(language);
    }
    return m_voices.contains(u"en"_s) ? m_voices.value(u"en"_s) : m_voices.cbegin().value();
}

void Speech::speakPiper(const QString &language, const QString &line)
{
    Pipeline &p = pipeline(language);
    p.synth->write(line.toUtf8() + '\n');
    // If no audio comes at all (an odd line), do not stay "speaking" forever.
    extendPlayback(0);
    if (!m_done.isActive()) {
        m_done.start(2500);
    }
}

void Speech::extendPlayback(qint64 ms)
{
    const qint64 now = m_clock.elapsed();
    m_playsUntil = std::max(m_playsUntil, now) + ms;
    // Audio still in the player's buffer: done a little after the last sample.
    m_done.start(int(m_playsUntil - now) + 350);
}

void Speech::setSpeaking(bool speaking)
{
    if (m_speaking != speaking) {
        m_speaking = speaking;
        Q_EMIT speakingChanged();
    }
}

void Speech::stop()
{
    m_queue.clear();
    resetStream();
    m_streamCut = true; // whatever is still arriving of this answer stays unsaid
    killAll();
    m_playsUntil = 0;
    m_done.stop();
    setSpeaking(false);
}

void Speech::killAll()
{
    if (m_espeak) {
        QProcess *p = m_espeak;
        m_espeak = nullptr;
        p->kill();
    }
    for (Pipeline &p : m_pipelines) {
        for (QProcess *process : {p.synth.data(), p.player.data()}) {
            if (process) {
                process->kill();
            }
        }
    }
    m_pipelines.clear();
}
