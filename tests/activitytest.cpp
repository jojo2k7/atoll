// SPDX-FileCopyrightText: 2026 The Atoll contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "activity/activitymodel.h"
#include "activity/timerservice.h"
#include "calendar/calendarservice.h"

#include <QSignalSpy>
#include <QTest>

using namespace Qt::StringLiterals;

class ActivityTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void durations_data()
    {
        QTest::addColumn<QString>("text");
        QTest::addColumn<int>("seconds");
        QTest::newRow("bare minutes") << u"5"_s << 300;
        QTest::newRow("minutes") << u"10m"_s << 600;
        QTest::newRow("seconds") << u"90s"_s << 90;
        QTest::newRow("mixed") << u"1h30m"_s << 5400;
        QTest::newRow("spaced words") << u"1 hour 5 min"_s << 3900;
        QTest::newRow("clock") << u"12:30"_s << 750;
        QTest::newRow("fraction") << u"1.5"_s << 90;
        QTest::newRow("junk") << u"soon"_s << -1;
        QTest::newRow("trailing junk") << u"10m please"_s << -1;
        QTest::newRow("zero") << u"0"_s << -1;
        QTest::newRow("empty") << QString() << -1;
    }
    void durations()
    {
        QFETCH(QString, text);
        QFETCH(int, seconds);
        QCOMPARE(TimerService::parseDuration(text), seconds);
    }

    void reminderTimes_data()
    {
        QTest::addColumn<QString>("text");
        QTest::addColumn<QString>("expected"); // yyyy-MM-dd HH:mm, empty = invalid

        // "now" is 2026-12-08 14:00 throughout.
        QTest::newRow("later today") << u"15:30"_s << u"2026-12-08 15:30"_s;
        QTest::newRow("passed means tomorrow") << u"9:00"_s << u"2026-12-09 09:00"_s;
        QTest::newRow("pm") << u"3pm"_s << u"2026-12-08 15:00"_s;
        QTest::newRow("pm with minutes") << u"3:45pm"_s << u"2026-12-08 15:45"_s;
        QTest::newRow("12am") << u"12am"_s << u"2026-12-09 00:00"_s;
        QTest::newRow("at") << u"at 18:00"_s << u"2026-12-08 18:00"_s;
        QTest::newRow("in") << u"in 20m"_s << u"2026-12-08 14:20"_s;
        QTest::newRow("in words") << u"in 1 hour 5 min"_s << u"2026-12-08 15:05"_s;
        QTest::newRow("bare duration") << u"90m"_s << u"2026-12-08 15:30"_s;
        QTest::newRow("tomorrow") << u"tomorrow 9:00"_s << u"2026-12-09 09:00"_s;
        QTest::newRow("tomorrow at") << u"tomorrow at 8am"_s << u"2026-12-09 08:00"_s;
        QTest::newRow("tomorrow alone") << u"tomorrow"_s << u"2026-12-09 09:00"_s;
        QTest::newRow("date") << u"2026-12-24 18:00"_s << u"2026-12-24 18:00"_s;
        QTest::newRow("hour without minutes is not a time") << u"7"_s << u"2026-12-08 14:07"_s; // 7 minutes
        QTest::newRow("bad hour") << u"25:00"_s << QString();
        QTest::newRow("nonsense") << u"whenever"_s << QString();
        QTest::newRow("tomorrow nonsense") << u"tomorrow-ish"_s << QString();
    }

    void reminderTimes()
    {
        QFETCH(QString, text);
        QFETCH(QString, expected);
        const QDateTime now(QDate(2026, 12, 8), QTime(14, 0));
        const QDateTime at = TimerService::parseWhen(text, now);
        if (expected.isEmpty()) {
            QVERIFY2(!at.isValid(), qPrintable(at.toString(Qt::ISODate)));
        } else {
            QCOMPARE(at.toString(u"yyyy-MM-dd HH:mm"_s), expected);
        }
    }

    void noticeHasACooldown()
    {
        ActivityModel model;
        QSignalSpy announced(&model, &ActivityModel::announced);
        QVERIFY(model.notice(u"rain"_s, {{u"title"_s, u"Rain soon"_s}}, 1000, 60'000));
        QVERIFY(!model.notice(u"rain"_s, {{u"title"_s, u"Rain soon"_s}}, 1000, 60'000));
        QVERIFY(model.notice(u"other"_s, {{u"title"_s, u"Else"_s}}, 1000, 60'000));
        QCOMPARE(announced.count(), 2);
    }

    void joinLinks_data()
    {
        QTest::addColumn<QString>("text");
        QTest::addColumn<QString>("url");
        QTest::newRow("meet") << u"Join: https://meet.google.com/abc-defg-hij"_s
                              << u"https://meet.google.com/abc-defg-hij"_s;
        QTest::newRow("zoom subdomain, trailing dot")
            << u"Zoom at https://us02web.zoom.us/j/123456?pwd=xyz."_s
            << u"https://us02web.zoom.us/j/123456?pwd=xyz"_s;
        QTest::newRow("teams in prose")
            << u"Click (https://teams.microsoft.com/l/meetup-join/19%3ameeting_x/0) to join"_s
            << u"https://teams.microsoft.com/l/meetup-join/19%3ameeting_x/0"_s;
        QTest::newRow("jitsi") << u"https://meet.jit.si/AtollStandup"_s << u"https://meet.jit.si/AtollStandup"_s;
        QTest::newRow("ordinary link") << u"Agenda: https://example.com/doc"_s << QString();
        QTest::newRow("no link") << u"Room 4.12"_s << QString();
    }
    void joinLinks()
    {
        QFETCH(QString, text);
        QFETCH(QString, url);
        QCOMPARE(CalendarService::findJoinUrl(text), url);
    }

    void frontPrefersAlarmsThenCountdowns()
    {
        ActivityModel model;
        model.upsert(u"job"_s, {{u"progress"_s, 40}});
        model.upsert(u"late"_s, {{u"endsAt"_s, qint64(9'000'000'000'000)}});
        model.upsert(u"soon"_s, {{u"endsAt"_s, qint64(8'000'000'000'000)}});
        QCOMPARE(model.front().value(u"id"_s).toString(), u"soon"_s);
        model.upsert(u"ring"_s, {{u"state"_s, u"alarm"_s}});
        QCOMPARE(model.front().value(u"id"_s).toString(), u"ring"_s);
        model.remove(u"ring"_s);
        model.remove(u"soon"_s);
        model.remove(u"late"_s);
        QCOMPARE(model.front().value(u"id"_s).toString(), u"job"_s);
    }

    void finishLingersThenGoes()
    {
        ActivityModel model;
        QSignalSpy announced(&model, &ActivityModel::announced);
        QSignalSpy removed(&model, &ActivityModel::removed);
        model.upsert(u"a"_s, {{u"progress"_s, 10}});
        QCOMPARE(announced.count(), 0);
        model.finish(u"a"_s, u"done"_s, u"ok"_s, 50);
        QCOMPARE(announced.count(), 1);
        QCOMPARE(model.item(u"a"_s).value(u"progress"_s).toInt(), 100);
        QVERIFY(removed.wait(1000));
        QCOMPARE(model.count(), 0);
    }

    void updatingCancelsRemoval()
    {
        ActivityModel model;
        model.post(u"a"_s, {}, 50);
        model.upsert(u"a"_s, {{u"state"_s, u"running"_s}});
        QTest::qWait(150);
        QVERIFY(model.contains(u"a"_s));
    }

    void dismissReachesTheOwner()
    {
        ActivityModel model;
        QSignalSpy dismissed(&model, &ActivityModel::dismissed);
        QSignalSpy triggered(&model, &ActivityModel::actionTriggered);
        model.upsert(u"t"_s, {{u"source"_s, u"timer"_s}});
        model.trigger(u"t"_s, u"plus1"_s);
        QCOMPARE(triggered.count(), 1);
        model.trigger(u"t"_s, u"dismiss"_s);
        QCOMPARE(dismissed.count(), 1);
        QCOMPARE(dismissed.first().at(1).toString(), u"timer"_s);
        QVERIFY(!model.contains(u"t"_s));
    }
};

QTEST_GUILESS_MAIN(ActivityTest)
#include "activitytest.moc"
