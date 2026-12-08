/*
 * SPDX-FileCopyrightText: 2026 The Atoll contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "clipboardhistory.h"

#include <QClipboard>
#include <QFileInfo>
#include <QGuiApplication>
#include <QProcess>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QStandardPaths>

using namespace Qt::StringLiterals;

namespace
{
const QString Connection = u"atoll-clipboard"_s;
}

ClipboardHistory::ClipboardHistory(QObject *parent)
    : QObject(parent)
    , m_path(QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + u"/klipper/history3.sqlite"_s)
{
}

ClipboardHistory::~ClipboardHistory()
{
    if (QSqlDatabase::contains(Connection)) {
        QSqlDatabase::removeDatabase(Connection);
    }
}

bool ClipboardHistory::available() const
{
    return QFileInfo::exists(m_path) && QSqlDatabase::isDriverAvailable(u"QSQLITE"_s);
}

QVariantList ClipboardHistory::recent(int limit) const
{
    QVariantList out;
    if (!available()) {
        return out;
    }
    {
        QSqlDatabase db = QSqlDatabase::contains(Connection) ? QSqlDatabase::database(Connection, false)
                                                             : QSqlDatabase::addDatabase(u"QSQLITE"_s, Connection);
        db.setDatabaseName(m_path);
        // Read-only, and never wait long behind Plasma writing to it.
        db.setConnectOptions(u"QSQLITE_OPEN_READONLY;QSQLITE_BUSY_TIMEOUT=200"_s);
        if (!db.isOpen() && !db.open()) {
            return out;
        }
        QSqlQuery query(db);
        query.prepare(u"SELECT text, starred FROM main WHERE text IS NOT NULL AND text != '' "
                      "ORDER BY COALESCE(last_used_time, added_time) DESC LIMIT ?"_s);
        query.addBindValue(qBound(1, limit, 50));
        if (query.exec()) {
            while (query.next()) {
                out.append(QVariantMap{
                    {u"text"_s, query.value(0).toString()},
                    {u"starred"_s, query.value(1).toBool()},
                });
            }
        }
        // Closed again straight away: a lock held open would get in Plasma's way.
        db.close();
    }
    return out;
}

void ClipboardHistory::copy(const QString &text)
{
    // wl-copy speaks the data-control protocol and works without keyboard
    // focus, which a layer-shell surface does not always have.
    const QString wlCopy = QStandardPaths::findExecutable(u"wl-copy"_s);
    if (!wlCopy.isEmpty()) {
        auto *process = new QProcess(this);
        connect(process, &QProcess::finished, process, &QObject::deleteLater);
        process->start(wlCopy, {});
        process->write(text.toUtf8());
        process->closeWriteChannel();
        return;
    }
    QGuiApplication::clipboard()->setText(text);
}
