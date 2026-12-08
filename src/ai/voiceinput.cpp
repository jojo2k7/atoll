/*
 * SPDX-FileCopyrightText: 2026 The Atoll contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "voiceinput.h"

#include "config/config.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QThread>
#include <QUuid>

using namespace Qt::StringLiterals;

namespace
{
/** Shorter than this was a slip of the finger, not a sentence. */
constexpr qint64 MinimumMs = 500;

QString findModel(const QString &configured)
{
    if (!configured.isEmpty()) {
        const QString path = configured.startsWith(u"~/"_s) ? QDir::homePath() + configured.mid(1) : configured;
        return QFileInfo::exists(path) ? path : QString();
    }
    const QString data = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation);
    const QStringList places = {
        data + u"/atoll/whisper"_s,
        data + u"/whisper.cpp"_s,
        QDir::homePath() + u"/.cache/whisper"_s,
        u"/usr/share/whisper.cpp/models"_s,
        u"/usr/share/whisper/models"_s,
        u"/usr/local/share/whisper.cpp/models"_s,
    };
    // The smallest model that is there: fastest to answer, and the base
    // models are already good at short spoken questions.
    for (const QString &place : places) {
        const QDir dir(place);
        const QFileInfoList models = dir.entryInfoList({u"ggml-*.bin"_s}, QDir::Files, QDir::Size | QDir::Reversed);
        if (!models.isEmpty()) {
            return models.first().absoluteFilePath();
        }
    }
    return {};
}
}

VoiceInput::VoiceInput(Config *config, QObject *parent)
    : QObject(parent)
    , m_config(config)
{
    m_limit.setSingleShot(true);
    connect(&m_limit, &QTimer::timeout, this, &VoiceInput::stop);
    recheck();
}

VoiceInput::~VoiceInput()
{
    if (m_recorder) {
        m_recorder->kill();
    }
    if (m_whisper) {
        m_whisper->kill();
    }
    cleanUp();
}

void VoiceInput::recheck()
{
    const QString configured = m_config->value(u"ai.voice.command"_s, QString()).toString().trimmed();
    m_command.clear();
    for (const QString &name : configured.isEmpty()
             ? QStringList{u"whisper-cli"_s, u"whisper-cpp"_s, u"whisper.cpp"_s}
             : QStringList{configured}) {
        const QString found = QStandardPaths::findExecutable(name);
        if (!found.isEmpty()) {
            m_command = found;
            break;
        }
        if (QFileInfo(name).isExecutable()) {
            m_command = name;
            break;
        }
    }
    m_model = findModel(m_config->value(u"ai.voice.model"_s, QString()).toString().trimmed());
    Q_EMIT stateChanged();
}

QString VoiceInput::missing() const
{
    if (QStandardPaths::findExecutable(u"pw-record"_s).isEmpty()) {
        return tr("pw-record is missing (it comes with PipeWire).");
    }
    if (m_command.isEmpty()) {
        return tr("whisper.cpp is not installed. It is in the AUR as whisper.cpp.");
    }
    if (m_model.isEmpty()) {
        return tr("No whisper model found. Put a ggml model (ggml-base.bin is a good start) in "
                  "~/.local/share/atoll/whisper.");
    }
    return {};
}

void VoiceInput::setState(const QString &state, const QString &error)
{
    m_state = state;
    m_error = error;
    Q_EMIT stateChanged();
}

void VoiceInput::toggle()
{
    if (m_state == u"recording"_s) {
        stop();
    } else if (m_state == u"idle"_s) {
        start();
    }
}

void VoiceInput::start()
{
    if (m_state != u"idle"_s) {
        return;
    }
    if (!available()) {
        recheck();
    }
    const QString recorder = QStandardPaths::findExecutable(u"pw-record"_s);
    if (!available() || recorder.isEmpty()) {
        setState(u"idle"_s, missing());
        return;
    }
    // The runtime directory is the user's alone and never hits a disk.
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);
    m_file = dir + u"/atoll-voice-"_s + QUuid::createUuid().toString(QUuid::Id128) + u".wav"_s;

    auto *process = new QProcess(this);
    m_recorder = process;
    connect(process, &QProcess::errorOccurred, this, [this, process](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) {
            process->deleteLater();
            cleanUp();
            setState(u"idle"_s, tr("Could not start the microphone."));
        }
    });
    connect(process, &QProcess::finished, this, [this, process] {
        process->deleteLater();
        if (m_state != u"recording"_s) {
            return; // cancelled
        }
        // pw-record has written the header and closed the file.
        if (m_since.elapsed() < MinimumMs) {
            cleanUp();
            setState(u"idle"_s);
            return;
        }
        transcribe();
    });
    // whisper.cpp wants 16 kHz mono 16-bit, so record exactly that.
    process->start(recorder, {u"--rate"_s, u"16000"_s, u"--channels"_s, u"1"_s, u"--format"_s, u"s16"_s,
                              u"--media-role"_s, u"Communication"_s, m_file});
    m_since.start();
    m_limit.start(qBound(5, m_config->value(u"ai.voice.maxSeconds"_s, 60).toInt(), 300) * 1000);
    setState(u"recording"_s);
}

void VoiceInput::stop()
{
    m_limit.stop();
    if (m_state != u"recording"_s || !m_recorder) {
        return;
    }
    // SIGTERM: pw-record finishes the file properly on its way out.
    m_recorder->terminate();
}

void VoiceInput::cancel()
{
    m_limit.stop();
    const QString was = m_state;
    setState(u"idle"_s);
    if (m_recorder && was == u"recording"_s) {
        m_recorder->kill();
    }
    if (m_whisper) {
        m_whisper->kill();
    }
    cleanUp();
}

void VoiceInput::transcribe()
{
    setState(u"transcribing"_s);
    auto *process = new QProcess(this);
    m_whisper = process;
    const QString language = m_config->value(u"ai.voice.language"_s, u"auto"_s).toString();
    const int threads = qBound(1, QThread::idealThreadCount() - 1, 8);
    connect(process, &QProcess::finished, this, [this, process](int code, QProcess::ExitStatus status) {
        process->deleteLater();
        cleanUp();
        if (m_state != u"transcribing"_s) {
            return; // cancelled
        }
        if (status != QProcess::NormalExit || code != 0) {
            const QString why = QString::fromUtf8(process->readAllStandardError()).trimmed().section(u'\n', -1);
            setState(u"idle"_s, why.isEmpty() ? tr("Transcription failed.") : why);
            return;
        }
        QString text = QString::fromUtf8(process->readAllStandardOutput());
        // Whisper marks silence and noise in brackets; none of it was said.
        static const QRegularExpression tags(u"\\[[^\\]]*\\]|\\([^)]*\\)"_s);
        text = text.remove(tags).simplified();
        setState(u"idle"_s, text.isEmpty() ? tr("Nothing was heard.") : QString());
        if (!text.isEmpty()) {
            Q_EMIT transcribed(text);
        }
    });
    connect(process, &QProcess::errorOccurred, this, [this, process](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) {
            process->deleteLater();
            cleanUp();
            setState(u"idle"_s, tr("Could not start %1.").arg(QFileInfo(m_command).fileName()));
        }
    });
    QTimer::singleShot(120'000, process, [process] {
        process->kill();
    });
    process->start(m_command, {u"-m"_s, m_model, u"-f"_s, m_file, u"-l"_s, language, u"-t"_s,
                               QString::number(threads), u"-nt"_s, u"-np"_s});
}

void VoiceInput::cleanUp()
{
    if (!m_file.isEmpty()) {
        QFile::remove(m_file);
        m_file.clear();
    }
}
