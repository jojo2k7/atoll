/*
 * SPDX-FileCopyrightText: 2026 The Atoll contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "voice/speech.h"
#include "voice/voicecommands.h"
#include "voice/whisperserver.h"

#include <QDateTime>
#include <QTest>

using namespace Qt::StringLiterals;

class VoiceTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void wake_data()
    {
        QTest::addColumn<QString>("heard");
        QTest::addColumn<bool>("woke");
        QTest::addColumn<QString>("rest");

        QTest::newRow("name alone") << u"Atoll."_s << true << QString();
        QTest::newRow("name and command") << u"Atoll, pause the music."_s << true << u"pause the music."_s;
        QTest::newRow("hey") << u"Hey Atoll, what's the weather?"_s << true << u"what's the weather?"_s;
        QTest::newRow("split by whisper") << u"A toll, next song"_s << true << u"next song"_s;
        QTest::newRow("misspelled") << u"Atol, stop"_s << true << u"stop"_s;
        QTest::newRow("german filler") << u"Hallo Atoll, wie spät ist es?"_s << true << u"wie spät ist es?"_s;
        QTest::newRow("noise tag") << u"(music) Atoll, louder"_s << true << u"louder"_s;
        QTest::newRow("mentioned later") << u"I read about an atoll yesterday"_s << false << QString();
        QTest::newRow("other words") << u"Thank you."_s << false << QString();
        QTest::newRow("too different") << u"Apple, play music"_s << false << QString();
        QTest::newRow("empty") << QString() << false << QString();
    }

    void wake()
    {
        QFETCH(QString, heard);
        QFETCH(bool, woke);
        QFETCH(QString, rest);
        const auto result = VoiceCommands::wake(heard, {u"Atoll"_s});
        QCOMPARE(result.woke, woke);
        if (woke) {
            QCOMPARE(result.rest, rest);
        }
    }

    void aliasesAndLongNames()
    {
        QVERIFY(VoiceCommands::wake(u"Computer, lights"_s, {u"Atoll"_s, u"computer"_s}).woke);
        QVERIFY(VoiceCommands::wake(u"Hey Jarvis open"_s, {u"Hey Jarvis"_s}).woke);
        QVERIFY(VoiceCommands::wake(u"Jarvis open"_s, {u"Hey Jarvis"_s}).woke);
        // Short names get no slack: "Bob" must be "Bob".
        QVERIFY(!VoiceCommands::wake(u"Rob, stop"_s, {u"Bob"_s}).woke);
    }

    void durations_data()
    {
        QTest::addColumn<QString>("spoken");
        QTest::addColumn<int>("seconds");
        QTest::newRow("digits") << u"10 minutes"_s << 600;
        QTest::newRow("words") << u"ten minutes"_s << 600;
        QTest::newRow("twenty five") << u"twenty five minutes"_s << 1500;
        QTest::newRow("a minute") << u"a minute"_s << 60;
        QTest::newRow("half an hour") << u"half an hour"_s << 1800;
        QTest::newRow("hour and a half") << u"an hour and a half"_s << 5400;
        QTest::newRow("mixed") << u"1 hour and 5 minutes"_s << 3900;
        QTest::newRow("seconds") << u"90 seconds"_s << 90;
        QTest::newRow("german") << u"zehn Minuten"_s << 600;
        QTest::newRow("german hour") << u"eine Stunde"_s << 3600;
        QTest::newRow("german half") << u"eine halbe Stunde"_s << 1800;
        QTest::newRow("bare number") << u"10"_s << -1;
        QTest::newRow("nonsense") << u"a while"_s << -1;
    }

    void durations()
    {
        QFETCH(QString, spoken);
        QFETCH(int, seconds);
        QCOMPARE(VoiceCommands::spokenDuration(spoken), seconds);
    }

    void commands_data()
    {
        QTest::addColumn<QString>("said");
        QTest::addColumn<QVariantMap>("context");
        QTest::addColumn<QString>("intent");

        const QVariantMap none;
        const QVariantMap permission{{u"aiState"_s, u"permission"_s}};
        const QVariantMap alarm{{u"alarm"_s, true}};
        const QVariantMap busy{{u"aiBusy"_s, true}};

        QTest::newRow("yes") << u"Yes."_s << permission << u"allow"_s;
        QTest::newRow("yes do it") << u"Yeah, do it"_s << permission << u"allow"_s;
        QTest::newRow("ja") << u"Ja, mach das."_s << permission << u"allow"_s;
        QTest::newRow("no") << u"No."_s << permission << u"deny"_s;
        QTest::newRow("nein") << u"Nein, lieber nicht"_s << permission << u"deny"_s;
        QTest::newRow("yes without a question") << u"Yes"_s << none << u"ask"_s;
        QTest::newRow("snooze") << u"Snooze"_s << alarm << u"snooze"_s;
        QTest::newRow("alarm off") << u"Stop!"_s << alarm << u"dismissAlarm"_s;
        QTest::newRow("stop while busy") << u"Stop."_s << busy << u"close"_s;
        QTest::newRow("never mind") << u"Never mind"_s << none << u"close"_s;
        QTest::newRow("thanks") << u"Thank you!"_s << none << u"close"_s;
        QTest::newRow("close the menu") << u"Close the menu."_s << none << u"close"_s;
        QTest::newRow("schließ das menü") << u"Schließ das Menü"_s << none << u"close"_s;
        QTest::newRow("stop on a permission") << u"Stop"_s << permission << u"close"_s;
        QTest::newRow("no on a permission") << u"No"_s << permission << u"deny"_s;
        QTest::newRow("pause") << u"Pause the music."_s << none << u"pause"_s;
        QTest::newRow("stop the music") << u"Stop the music"_s << none << u"pause"_s;
        QTest::newRow("play") << u"Play"_s << none << u"play"_s;
        QTest::newRow("weiter") << u"Weiter"_s << none << u"play"_s;
        QTest::newRow("next") << u"Next song"_s << none << u"next"_s;
        QTest::newRow("skip") << u"Skip"_s << none << u"next"_s;
        QTest::newRow("nächstes") << u"Nächstes Lied"_s << none << u"next"_s;
        QTest::newRow("previous") << u"Previous track"_s << none << u"previous"_s;
        QTest::newRow("louder") << u"Louder please"_s << none << u"volumeUp"_s;
        QTest::newRow("leiser") << u"Leiser"_s << none << u"volumeDown"_s;
        QTest::newRow("mute") << u"Mute"_s << none << u"mute"_s;
        QTest::newRow("timer") << u"Set a timer for ten minutes"_s << none << u"timer"_s;
        QTest::newRow("short timer") << u"Timer 5 minutes"_s << none << u"timer"_s;
        QTest::newRow("x minute timer") << u"Start a 3 minute timer"_s << none << u"timer"_s;
        QTest::newRow("german timer") << u"Stell einen Timer auf zehn Minuten"_s << none << u"timer"_s;
        QTest::newRow("cancel timer") << u"Cancel the timer"_s << none << u"cancelTimers"_s;
        QTest::newRow("remind in") << u"Remind me in 20 minutes to check the oven"_s << none << u"remind"_s;
        QTest::newRow("remind at") << u"Remind me at 3 pm to call mom"_s << none << u"remind"_s;
        QTest::newRow("remind to") << u"Remind me to water the plants tomorrow at 9"_s << none << u"remind"_s;
        QTest::newRow("erinnere") << u"Erinnere mich in zehn Minuten an den Kuchen"_s << none << u"remind"_s;
        QTest::newRow("erinnere um") << u"Erinnere mich um 15 Uhr an den Anruf"_s << none << u"remind"_s;
        QTest::newRow("dnd") << u"Do not disturb"_s << none << u"dnd"_s;
        QTest::newRow("phone") << u"Where's my phone?"_s << none << u"ringPhone"_s;
        QTest::newRow("colour") << u"Pick a colour"_s << none << u"colorPicker"_s;
        QTest::newRow("clipboard question") << u"Explain what I copied"_s << none << u"askClipboard"_s;
        QTest::newRow("stop listening") << u"Stop listening"_s << none << u"stopListening"_s;
        QTest::newRow("a question") << u"What's the weather in Berlin?"_s << none << u"ask"_s;
        QTest::newRow("a long sentence with pause in it") << u"Why does my music pause randomly?"_s << none << u"ask"_s;
        QTest::newRow("noise only") << u"[BLANK_AUDIO]"_s << none << u"nothing"_s;
    }

    void commands()
    {
        QFETCH(QString, said);
        QFETCH(QVariantMap, context);
        QFETCH(QString, intent);
        context.insert(u"now"_s, QDateTime(QDate(2026, 12, 8), QTime(14, 0)));
        const QVariantMap result = VoiceCommands::interpret(said, context);
        QCOMPARE(result.value(u"intent"_s).toString(), intent);
    }

    void commandDetails()
    {
        const QVariantMap now{{u"now"_s, QDateTime(QDate(2026, 12, 8), QTime(14, 0))}};
        QVariantMap timer = VoiceCommands::interpret(u"Set a timer for ten minutes for the pasta"_s, now);
        QCOMPARE(timer.value(u"seconds"_s).toInt(), 600);
        QCOMPARE(timer.value(u"label"_s).toString(), u"the pasta"_s);

        QVariantMap remind = VoiceCommands::interpret(u"Remind me at 3 pm to call mom"_s, now);
        QCOMPARE(remind.value(u"when"_s).toString(), u"3pm"_s);
        QCOMPARE(remind.value(u"text"_s).toString(), u"call mom"_s);
        remind = VoiceCommands::interpret(u"Erinnere mich um 15 Uhr an den Anruf"_s, now);
        QCOMPARE(remind.value(u"when"_s).toString(), u"15:00"_s);
        remind = VoiceCommands::interpret(u"Remind me to water the plants tomorrow at 9"_s, now);
        QCOMPARE(remind.value(u"when"_s).toString(), u"tomorrow 9:00"_s);
        QCOMPARE(remind.value(u"text"_s).toString(), u"water the plants"_s);

        const QVariantMap ask = VoiceCommands::interpret(u"What's the weather in Berlin?"_s, now);
        QCOMPARE(ask.value(u"text"_s).toString(), u"What's the weather in Berlin?"_s);

        QVariantMap permission{{u"aiState"_s, u"permission"_s}};
        QCOMPARE(VoiceCommands::interpret(u"Always"_s, permission).value(u"remember"_s).toBool(), true);
    }

    void choices()
    {
        const QVariantList options{QVariantMap{{u"id"_s, u"a"_s}, {u"label"_s, u"Kate"_s}},
                                   QVariantMap{{u"id"_s, u"b"_s}, {u"label"_s, u"Neovim"_s}},
                                   QVariantMap{{u"id"_s, u"c"_s}, {u"label"_s, u"VS Code"_s}}};
        const QVariantMap ctx{{u"aiState"_s, u"choosing"_s}, {u"choices"_s, options}};
        auto chosen = [&](const QString &said) {
            const QVariantMap r = VoiceCommands::interpret(said, ctx);
            return r.value(u"intent"_s) == u"choose"_s ? r.value(u"id"_s).toString() : u"<%1>"_s.arg(r.value(u"intent"_s).toString());
        };
        QCOMPARE(chosen(u"Neovim"_s), u"b"_s);
        QCOMPARE(chosen(u"Let's go with VS Code."_s), u"c"_s);
        QCOMPARE(chosen(u"The first one"_s), u"a"_s);
        QCOMPARE(chosen(u"Die zweite"_s), u"b"_s);
        QCOMPARE(chosen(u"The last one"_s), u"c"_s);
        QCOMPARE(chosen(u"Never mind"_s), QString());
    }

    void replyKeepsWording()
    {
        const QVariantMap ctx{{u"canReply"_s, true}};
        const QVariantMap r = VoiceCommands::interpret(u"Reply saying I'm on my way, see you soon!"_s, ctx);
        QCOMPARE(r.value(u"intent"_s).toString(), u"reply"_s);
        QCOMPARE(r.value(u"text"_s).toString(), u"I'm on my way, see you soon!"_s);
    }

    void closeWords()
    {
        for (const QString &said : {u"Stop."_s, u"Close"_s, u"close it"_s, u"Close the dashboard"_s, u"That's all."_s,
                                    u"Okay, stop."_s, u"Danke"_s, u"Schließen"_s, u"Mach zu"_s, u"Stopp!"_s,
                                    u"Be quiet"_s}) {
            QVERIFY2(VoiceCommands::isClose(said), qPrintable(said));
        }
        for (const QString &said : {u"Stop the music"_s, u"Close the door when you leave"_s, u"What's the weather?"_s,
                                    u"Don't stop me now"_s, QString()}) {
            QVERIFY2(!VoiceCommands::isClose(said), qPrintable(said));
        }
        // Stopping the music is still the music.
        QCOMPARE(VoiceCommands::interpret(u"Stop the music"_s, {}).value(u"intent"_s).toString(), u"pause"_s);
    }

    void speakableText()
    {
        bool code = false;
        const QString text = Speech::speakable(
            u"## Result\n**Done.** See [the docs](https://x.org) or https://y.org.\n```sh\nls\n```\n- one\n- two"_s, &code);
        QVERIFY(code);
        QVERIFY(!text.contains(u'#'));
        QVERIFY(!text.contains(u'*'));
        QVERIFY(!text.contains(u"http"_s));
        QVERIFY(!text.contains(u"ls"_s));
        QVERIFY(text.contains(u"the docs"_s));
    }

    void sentenceSplitting()
    {
        QString rest;
        QStringList s = Speech::sentences(u"First one. Second one! Third is still"_s, &rest);
        QCOMPARE(s, (QStringList{u"First one."_s, u"Second one!"_s}));
        QCOMPARE(rest, u"Third is still"_s);
        // A number with a full stop is not the end of a sentence.
        s = Speech::sentences(u"Steps:\n1. Open it\n2. Close it\n"_s, &rest);
        QCOMPARE(s, (QStringList{u"Steps:"_s, u"1. Open it"_s, u"2. Close it"_s}));
        // Punctuation at the very end waits for what follows ("..." may grow).
        s = Speech::sentences(u"Wait."_s, &rest);
        QVERIFY(s.isEmpty());
        QCOMPARE(Speech::guessLanguage(u"Das ist eine gute Frage, und die Antwort ist nicht einfach."_s), u"de"_s);
        QCOMPARE(Speech::guessLanguage(u"That is a good question and the answer is not simple."_s), u"en"_s);
    }

    void wavHeader()
    {
        const QByteArray pcm(32000, '\0'); // one second
        const QByteArray wav = WhisperServer::wav(pcm);
        QCOMPARE(wav.size(), 44 + 32000);
        QVERIFY(wav.startsWith("RIFF"));
        QCOMPARE(wav.mid(8, 8), QByteArray("WAVEfmt "));
        QCOMPARE(wav.mid(36, 4), QByteArray("data"));
    }
};

QTEST_GUILESS_MAIN(VoiceTest)
#include "voicetest.moc"
