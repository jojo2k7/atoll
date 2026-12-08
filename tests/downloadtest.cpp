/*
 * SPDX-FileCopyrightText: 2026 The Atoll contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "activity/activitymodel.h"
#include "activity/downloadwatcher.h"
#include "config/config.h"
#include "share/shareservice.h"
#include "system/phone.h"

#include <QFile>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

using namespace Qt::StringLiterals;

// The watcher only hands finished files on; these stand in for the real
// services so the test needs neither the network nor KDE Connect.
void ShareService::offerPaths(const QStringList &) { }
bool PhoneService::canShare() const
{
    return false;
}
void PhoneService::shareToPhone(const QString &) { }

namespace
{
void write(const QString &path, qsizetype bytes, QIODevice::OpenMode mode = QIODevice::WriteOnly)
{
    QFile file(path);
    QVERIFY(file.open(mode));
    file.write(QByteArray(bytes, 'x'));
}
}

class DownloadTest : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir m_home;
    QTemporaryDir m_folder;

    static QVariantMap find(const ActivityModel &model, const QString &prefix)
    {
        for (const QVariant &item : model.items()) {
            if (item.toMap().value(u"id"_s).toString().startsWith(prefix)) {
                return item.toMap();
            }
        }
        return {};
    }

private Q_SLOTS:
    void initTestCase()
    {
        // Config reads and writes under here, never the real one.
        qputenv("XDG_CONFIG_HOME", m_home.path().toUtf8());
    }

    void followsAPartFileToTheEnd()
    {
        Config config;
        config.setValue(u"downloads.folder"_s, m_folder.path());
        ActivityModel model;
        DownloadWatcher watcher(&config, &model, nullptr, nullptr);
        watcher.start();

        // Firefox: an empty placeholder under the final name, then the .part.
        const QString final = m_folder.filePath(u"report.pdf"_s);
        write(final, 0);
        write(final + u".part"_s, 1000);
        QTRY_VERIFY_WITH_TIMEOUT(!find(model, u"download:"_s).isEmpty(), 5000);
        QCOMPARE(find(model, u"download:"_s).value(u"state"_s).toString(), u"running"_s);
        QVERIFY(find(model, u"download:"_s).value(u"text"_s).toString().contains(u"report.pdf"_s));

        // Done: the .part becomes the file.
        QFile::remove(final);
        QVERIFY(QFile::rename(final + u".part"_s, final));
        QTRY_VERIFY_WITH_TIMEOUT(!find(model, u"downloaded:"_s).isEmpty(), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(find(model, u"download:"_s).isEmpty(), 5000);
        const QVariantMap done = find(model, u"downloaded:"_s);
        QCOMPARE(done.value(u"state"_s).toString(), u"done"_s);
        QCOMPARE(done.value(u"path"_s).toString(), final);
    }

    void cancelledDownloadLeavesNothing()
    {
        Config config;
        config.setValue(u"downloads.folder"_s, m_folder.path());
        ActivityModel model;
        DownloadWatcher watcher(&config, &model, nullptr, nullptr);
        watcher.start();

        const QString part = m_folder.filePath(u"movie.mkv.crdownload"_s);
        write(part, 500);
        QTRY_VERIFY_WITH_TIMEOUT(!find(model, u"download:"_s).isEmpty(), 5000);
        QFile::remove(part);
        QTRY_VERIFY_WITH_TIMEOUT(find(model, u"download:"_s).isEmpty(), 5000);
        QTest::qWait(300);
        QVERIFY(find(model, u"downloaded:"_s).isEmpty());
    }

    void anUnpackedArchiveIsNotADozenDownloads()
    {
        Config config;
        config.setValue(u"downloads.folder"_s, m_folder.path());
        ActivityModel model;
        DownloadWatcher watcher(&config, &model, nullptr, nullptr);
        watcher.start();

        for (int i = 0; i < 6; ++i) {
            write(m_folder.filePath(u"unpacked-%1.txt"_s.arg(i)), 10);
        }
        QTest::qWait(600);
        QVERIFY(find(model, u"downloaded:"_s).isEmpty());
    }
};

QTEST_GUILESS_MAIN(DownloadTest)
#include "downloadtest.moc"
