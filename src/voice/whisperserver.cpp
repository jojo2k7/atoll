/*
 * SPDX-FileCopyrightText: 2026 The Atoll contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "whisperserver.h"

#include <QHttpMultiPart>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QStandardPaths>
#include <QTcpServer>
#include <QtEndian>

#ifdef Q_OS_LINUX
#include <csignal>
#include <sys/prctl.h>
#endif

using namespace Qt::StringLiterals;

namespace
{
/** A port that is free right now, chosen by the kernel. */
int freePort()
{
    QTcpServer probe;
    if (!probe.listen(QHostAddress::LocalHost, 0)) {
        return 0;
    }
    return probe.serverPort();
}

/** Children that end with Atoll, however Atoll ends: a model left loaded is half a gigabyte. */
void dieWithParent(QProcess *process)
{
#ifdef Q_OS_LINUX
    process->setChildProcessModifier([] { ::prctl(PR_SET_PDEATHSIG, SIGTERM); });
#else
    Q_UNUSED(process)
#endif
}

void appendLe32(QByteArray &out, quint32 value)
{
    char bytes[4];
    qToLittleEndian(value, bytes);
    out.append(bytes, 4);
}

void appendLe16(QByteArray &out, quint16 value)
{
    char bytes[2];
    qToLittleEndian(value, bytes);
    out.append(bytes, 2);
}
}

WhisperServer::WhisperServer(const QString &model, int threads, QObject *parent)
    : QObject(parent)
    , m_model(model)
    , m_threads(threads)
{
    m_probe.setInterval(250);
    connect(&m_probe, &QTimer::timeout, this, &WhisperServer::probe);
}

WhisperServer::~WhisperServer()
{
    stop();
}

QByteArray WhisperServer::wav(const QByteArray &pcm)
{
    QByteArray out;
    out.reserve(44 + pcm.size());
    out.append("RIFF");
    appendLe32(out, quint32(36 + pcm.size()));
    out.append("WAVEfmt ");
    appendLe32(out, 16);        // fmt chunk size
    appendLe16(out, 1);         // PCM
    appendLe16(out, 1);         // mono
    appendLe32(out, 16000);     // sample rate
    appendLe32(out, 16000 * 2); // byte rate
    appendLe16(out, 2);         // block align
    appendLe16(out, 16);        // bits per sample
    out.append("data");
    appendLe32(out, quint32(pcm.size()));
    out.append(pcm);
    return out;
}

void WhisperServer::start()
{
    if (m_process) {
        return;
    }
    const QString server = QStandardPaths::findExecutable(u"whisper-server"_s);
    m_port = freePort();
    if (server.isEmpty() || m_port == 0) {
        Q_EMIT failed(tr("whisper-server is not installed."));
        return;
    }
    auto *process = new QProcess(this);
    m_process = process;
    dieWithParent(process);
    process->setProcessChannelMode(QProcess::MergedChannels);
    // Its log is chatty and of no use here; reading it keeps the pipe from filling.
    connect(process, &QProcess::readyRead, process, [process] { process->readAll(); });
    connect(process, &QProcess::finished, this, [this, process](int code) {
        process->deleteLater();
        m_probe.stop();
        const bool was = m_ready;
        m_ready = false;
        if (was) {
            Q_EMIT readyChanged(false);
        }
        if (m_process == process) {
            Q_EMIT failed(tr("whisper-server stopped (%1).").arg(code));
        }
    });
    process->start(server, {u"--host"_s, u"127.0.0.1"_s, u"--port"_s, QString::number(m_port), u"-m"_s, m_model,
                            u"-t"_s, QString::number(m_threads), u"-nt"_s});
    m_probes = 0;
    m_probe.start();
}

void WhisperServer::stop()
{
    m_probe.stop();
    if (m_process) {
        QProcess *process = m_process;
        m_process = nullptr;
        process->terminate();
        if (!process->waitForFinished(1500)) {
            process->kill();
            process->waitForFinished(500);
        }
    }
    if (m_ready) {
        m_ready = false;
        Q_EMIT readyChanged(false);
    }
}

void WhisperServer::probe()
{
    // Loading a model takes a moment; the server answers once it is done.
    if (++m_probes > 160) {
        m_probe.stop();
        Q_EMIT failed(tr("whisper-server did not come up."));
        return;
    }
    QNetworkRequest request(QUrl(u"http://127.0.0.1:%1/"_s.arg(m_port)));
    request.setTransferTimeout(1000);
    QNetworkReply *reply = m_network.get(request);
    connect(reply, &QNetworkReply::finished, this, [this, reply] {
        reply->deleteLater();
        if (reply->error() == QNetworkReply::NoError && !m_ready && m_process) {
            m_probe.stop();
            m_ready = true;
            Q_EMIT readyChanged(true);
        }
    });
}

void WhisperServer::transcribe(const QByteArray &pcm, const QString &language, const QString &prompt, Done done)
{
    if (!m_ready) {
        done({});
        return;
    }
    auto *multi = new QHttpMultiPart(QHttpMultiPart::FormDataType);
    auto field = [multi](const QString &name, const QByteArray &value) {
        QHttpPart part;
        part.setHeader(QNetworkRequest::ContentDispositionHeader, u"form-data; name=\"%1\""_s.arg(name));
        part.setBody(value);
        multi->append(part);
    };
    QHttpPart file;
    file.setHeader(QNetworkRequest::ContentDispositionHeader, u"form-data; name=\"file\"; filename=\"voice.wav\""_s);
    file.setHeader(QNetworkRequest::ContentTypeHeader, u"audio/wav"_s);
    file.setBody(wav(pcm));
    multi->append(file);
    field(u"response_format"_s, "json");
    field(u"temperature"_s, "0.0");
    field(u"language"_s, language.isEmpty() ? QByteArray("auto") : language.toUtf8());
    if (!prompt.isEmpty()) {
        field(u"prompt"_s, prompt.toUtf8());
    }

    QNetworkRequest request(QUrl(u"http://127.0.0.1:%1/inference"_s.arg(m_port)));
    request.setTransferTimeout(30'000);
    QNetworkReply *reply = m_network.post(request, multi);
    multi->setParent(reply);
    connect(reply, &QNetworkReply::finished, this, [reply, done] {
        reply->deleteLater();
        if (reply->error() != QNetworkReply::NoError) {
            done({});
            return;
        }
        done(QJsonDocument::fromJson(reply->readAll()).object().value(u"text"_s).toString().trimmed());
    });
}

void WhisperServer::tieToParent(QProcess *process)
{
    dieWithParent(process);
}
