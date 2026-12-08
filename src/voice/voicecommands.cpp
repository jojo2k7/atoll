/*
 * SPDX-FileCopyrightText: 2026 The Atoll contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "voicecommands.h"

#include "activity/timerservice.h"

#include <QDateTime>
#include <QHash>
#include <QRegularExpression>

using namespace Qt::StringLiterals;

namespace
{
int distance(const QString &a, const QString &b)
{
    QList<int> previous(b.size() + 1);
    QList<int> current(b.size() + 1);
    for (qsizetype j = 0; j <= b.size(); ++j) {
        previous[j] = int(j);
    }
    for (qsizetype i = 1; i <= a.size(); ++i) {
        current[0] = int(i);
        for (qsizetype j = 1; j <= b.size(); ++j) {
            const int cost = a.at(i - 1) == b.at(j - 1) ? 0 : 1;
            current[j] = std::min({previous[j] + 1, current[j - 1] + 1, previous[j - 1] + cost});
        }
        std::swap(previous, current);
    }
    return previous[b.size()];
}

/** How far a heard name may be from the real one: none for short names. */
int tolerance(qsizetype length)
{
    return length <= 3 ? 0 : length <= 6 ? 1 : 2;
}

bool isOneOf(const QString &text, const QStringList &phrases)
{
    return phrases.contains(text);
}

bool startsWithWord(const QString &text, const QStringList &words)
{
    for (const QString &word : words) {
        if (text == word || text.startsWith(word + u' ')) {
            return true;
        }
    }
    return false;
}

QString capture(const QRegularExpressionMatch &m, int n)
{
    return m.captured(n).trimmed();
}

/** Spoken numbers, written out, into digits: "twenty five" -> "25". */
QString digits(QString text)
{
    static const QHash<QString, int> units = {
        {u"a"_s, 1},          {u"an"_s, 1},         {u"one"_s, 1},       {u"two"_s, 2},
        {u"three"_s, 3},      {u"four"_s, 4},       {u"five"_s, 5},      {u"six"_s, 6},
        {u"seven"_s, 7},      {u"eight"_s, 8},      {u"nine"_s, 9},      {u"ten"_s, 10},
        {u"eleven"_s, 11},    {u"twelve"_s, 12},    {u"fifteen"_s, 15},  {u"twenty"_s, 20},
        {u"thirty"_s, 30},    {u"forty"_s, 40},     {u"fifty"_s, 50},    {u"sixty"_s, 60},
        {u"ninety"_s, 90},    {u"ein"_s, 1},        {u"eine"_s, 1},      {u"einen"_s, 1},
        {u"eins"_s, 1},       {u"zwei"_s, 2},       {u"drei"_s, 3},      {u"vier"_s, 4},
        {u"fünf"_s, 5},       {u"sechs"_s, 6},      {u"sieben"_s, 7},    {u"acht"_s, 8},
        {u"neun"_s, 9},       {u"zehn"_s, 10},      {u"elf"_s, 11},      {u"zwölf"_s, 12},
        {u"fünfzehn"_s, 15},  {u"zwanzig"_s, 20},   {u"dreißig"_s, 30},  {u"vierzig"_s, 40},
        {u"fünfzig"_s, 50},   {u"sechzig"_s, 60},   {u"neunzig"_s, 90},  {u"fünfundvierzig"_s, 45},
        {u"fünfundzwanzig"_s, 25},
    };
    QStringList out;
    const QStringList words = text.split(u' ', Qt::SkipEmptyParts);
    for (qsizetype i = 0; i < words.size(); ++i) {
        const QString &w = words.at(i);
        if (units.contains(w)) {
            int value = units.value(w);
            // "twenty five", "forty-five" (the dash is gone by now)
            if (value >= 20 && i + 1 < words.size() && units.value(words.at(i + 1)) > 0
                && units.value(words.at(i + 1)) < 10) {
                value += units.value(words.at(++i));
            }
            out.append(QString::number(value));
        } else {
            out.append(w);
        }
    }
    return out.join(u' ');
}

/** "in 20 minutes", "um 15 uhr", "morgen um 9" -> what TimerService::parseWhen reads. */
QString spokenWhen(QString when)
{
    when = digits(when);
    static const QRegularExpression german(u"^(morgen )?(?:um )?(\\d{1,2})(?: uhr)?(?: (\\d{1,2}))?$"_s);
    if (const auto m = german.match(when); m.hasMatch() && (when.contains(u"uhr"_s) || when.startsWith(u"um "_s)
                                                            || when.startsWith(u"morgen"_s))) {
        const QString time = m.captured(2) + u':' + (m.captured(3).isEmpty() ? u"00"_s : m.captured(3).rightJustified(2, u'0'));
        return m.captured(1).isEmpty() ? time : u"tomorrow "_s + time;
    }
    if (when.startsWith(u"in "_s)) {
        const int seconds = VoiceCommands::spokenDuration(when.mid(3));
        return seconds > 0 ? u"in %1s"_s.arg(seconds) : when;
    }
    // "3 pm" -> "3pm", "3 30 pm" -> "3:30pm", "15 30" -> "15:30"
    when.replace(u"p m"_s, u"pm"_s).replace(u"a m"_s, u"am"_s).replace(u"o clock"_s, QString());
    static const QRegularExpression spaced(u"(\\d{1,2}) (\\d{2})"_s);
    when.replace(spaced, u"\\1:\\2"_s);
    static const QRegularExpression meridiem(u"(\\d) (am|pm)"_s);
    when.replace(meridiem, u"\\1\\2"_s);
    return when.trimmed();
}
}

namespace VoiceCommands
{
QString normalize(const QString &input)
{
    QString text = input.toLower();
    static const QRegularExpression noises(u"\\[[^\\]]*\\]|\\([^)]*\\)|\\*[^*]*\\*|♪"_s);
    text.remove(noises);
    // Keep letters (any script), digits, ':' between digits; the rest is space.
    QString out;
    out.reserve(text.size());
    for (qsizetype i = 0; i < text.size(); ++i) {
        const QChar c = text.at(i);
        const bool clock = c == u':' && i > 0 && i + 1 < text.size() && text.at(i - 1).isDigit() && text.at(i + 1).isDigit();
        if (c.isLetterOrNumber() || clock) {
            out.append(c);
        } else if (c == u'\'' || c == u'’') {
            continue; // "what's" -> "whats", "don't" -> "dont"
        } else {
            out.append(u' ');
        }
    }
    return out.simplified();
}

Wake wake(const QString &text, const QStringList &names)
{
    static const QStringList fillers = {u"hey"_s, u"hi"_s, u"ok"_s, u"okay"_s, u"hallo"_s, u"hej"_s, u"he"_s,
                                        u"yo"_s, u"oh"_s, u"so"_s, u"um"_s, u"uh"_s, u"äh"_s, u"also"_s};
    // Words with their place in the original text, so the rest keeps its
    // capitals and punctuation for the assistant.
    struct Word {
        QString text;
        qsizetype end;
    };
    QList<Word> words;
    static const QRegularExpression token(u"[\\p{L}\\p{N}']+"_s);
    QString cleaned = text;
    static const QRegularExpression noises(u"\\[[^\\]]*\\]|\\([^)]*\\)|\\*[^*]*\\*|♪"_s);
    cleaned.replace(noises, u" "_s);
    for (auto it = token.globalMatch(cleaned); it.hasNext();) {
        const auto m = it.next();
        words.append({m.captured().toLower().remove(u'\''), m.capturedEnd()});
    }

    qsizetype skipped = 0;
    while (skipped < words.size() && skipped < 2 && fillers.contains(words.at(skipped).text)) {
        ++skipped;
    }
    // "Hey" may be part of the name ("Hey Jarvis") or just a greeting before it.
    QList<qsizetype> starts{skipped};
    if (skipped > 0) {
        starts.append(0);
    }
    // A name that opens with a greeting ("Hey Jarvis") also answers to "Jarvis".
    QStringList variants;
    for (const QString &rawName : names) {
        const QStringList nameWords = normalize(rawName).split(u' ', Qt::SkipEmptyParts);
        variants.append(nameWords.join(u' '));
        if (nameWords.size() > 1 && fillers.contains(nameWords.first())) {
            variants.append(nameWords.mid(1).join(u' '));
        }
    }
    for (const qsizetype start : std::as_const(starts))
    for (const QString &rawName : std::as_const(variants)) {
        const QStringList nameWords = rawName.split(u' ', Qt::SkipEmptyParts);
        if (nameWords.isEmpty()) {
            continue;
        }
        const QString name = nameWords.join(QString());
        // The name as whisper heard it may be split ("a toll") or joined.
        for (qsizetype take = std::max<qsizetype>(1, nameWords.size() - 1); take <= nameWords.size() + 1; ++take) {
            if (start + take > words.size()) {
                break;
            }
            QString heard;
            for (qsizetype i = start; i < start + take; ++i) {
                heard += words.at(i).text;
            }
            if (distance(heard, name) <= tolerance(name.size())) {
                QString rest = cleaned.mid(words.at(start + take - 1).end);
                static const QRegularExpression lead(u"^[\\s,.!?:;\\-–—]+"_s);
                rest.remove(lead);
                return {true, rest.trimmed()};
            }
        }
    }
    return {};
}

bool isClose(const QString &input)
{
    const QString text = normalize(input);
    static const QRegularExpression close(
        u"^(?:please |ok |okay |bitte )?"
        u"(?:stop|close|cancel|dismiss|hide|enough|quiet|be quiet|shut up|never mind|nevermind|go away|thats all|"
        u"thats it|thanks|thank you|done|stopp|halt|schließen|schließ|schliess|schließe|mach zu|zu|ruhe|genug|danke|"
        u"danke schön|abbrechen|weg|fertig|das wars|sei still)"
        u"(?: (?:it|this|that|the menu|the dashboard|the window|the island|the assistant|talking|now|please|"
        u"das menü|das fenster|es|das|jetzt|bitte|that|everything|alles))?$"_s);
    return close.match(text).hasMatch();
}

int spokenDuration(const QString &input)
{
    QString text = normalize(input);
    text.replace(u"half an hour"_s, u"30 minutes"_s)
        .replace(u"an hour and a half"_s, u"90 minutes"_s)
        .replace(u"1 hour and a half"_s, u"90 minutes"_s)
        .replace(u"eine halbe stunde"_s, u"30 minutes"_s)
        .replace(u"halbe stunde"_s, u"30 minutes"_s)
        .replace(u"anderthalb stunden"_s, u"90 minutes"_s)
        .replace(u"eineinhalb stunden"_s, u"90 minutes"_s);
    text = digits(text);
    static const QRegularExpression german(u"\\b(minuten|minute)\\b"_s);
    text.replace(german, u"min"_s);
    static const QRegularExpression germanS(u"\\b(sekunden|sekunde)\\b"_s);
    text.replace(germanS, u"s"_s);
    static const QRegularExpression germanH(u"\\b(stunden|stunde)\\b"_s);
    text.replace(germanH, u"h"_s);
    static const QRegularExpression joiners(u"\\b(and|und)\\b"_s);
    text.replace(joiners, u" "_s);
    text = text.simplified();
    // A bare number is minutes for TimerService; spoken, it has to say so.
    static const QRegularExpression bare(u"^\\d+(\\.\\d+)?$"_s);
    if (text.isEmpty() || bare.match(text).hasMatch()) {
        return -1;
    }
    return TimerService::parseDuration(text);
}

QVariantMap interpret(const QString &raw, const QVariantMap &context)
{
    QString text = normalize(raw);
    // Politeness carries no meaning here.
    static const QRegularExpression polite(u"^(please|bitte) | (please|bitte|thanks|danke)$"_s);
    text.remove(polite);
    text = text.trimmed();
    const QString state = context.value(u"aiState"_s).toString();
    auto intent = [](const QString &name, const QVariantMap &extra = {}) {
        QVariantMap out = extra;
        out.insert(u"intent"_s, name);
        return out;
    };
    if (text.isEmpty()) {
        return intent(u"nothing"_s);
    }

    static const QStringList yes = {u"yes"_s, u"yeah"_s, u"yep"_s, u"yup"_s, u"sure"_s, u"ok"_s, u"okay"_s,
                                    u"do it"_s, u"go ahead"_s, u"go for it"_s, u"allow"_s, u"allow it"_s,
                                    u"sounds good"_s, u"of course"_s, u"ja"_s, u"jawohl"_s, u"klar"_s,
                                    u"genau"_s, u"mach"_s, u"mach es"_s, u"mach das"_s, u"erlauben"_s,
                                    u"erlaube es"_s, u"gerne"_s, u"passt"_s};
    static const QStringList no = {u"no"_s, u"nope"_s, u"dont"_s, u"do not"_s, u"deny"_s, u"no thanks"_s,
                                   u"nein"_s, u"nicht"_s, u"lieber nicht"_s, u"ablehnen"_s, u"nee"_s};
    static const QStringList stop = {u"stop"_s, u"cancel"_s, u"never mind"_s, u"nevermind"_s, u"forget it"_s,
                                     u"abort"_s, u"stopp"_s, u"halt"_s, u"abbrechen"_s, u"vergiss es"_s,
                                     u"egal"_s, u"shut up"_s, u"be quiet"_s, u"sei still"_s};

    // ---- answers to what is on screen --------------------------------------
    if (state == u"permission"_s) {
        if (isOneOf(text, {u"always"_s, u"always allow"_s, u"allow always"_s, u"for this session"_s, u"immer"_s})) {
            return intent(u"allow"_s, {{u"remember"_s, true}});
        }
        if (isOneOf(text, yes) || startsWithWord(text, {u"yes"_s, u"yeah"_s, u"ja"_s, u"okay"_s, u"ok"_s})) {
            return intent(u"allow"_s, {{u"remember"_s, false}});
        }
        if (isClose(text) && !isOneOf(text, no)) {
            return intent(u"close"_s, {{u"cancel"_s, true}});
        }
        if (isOneOf(text, no) || startsWithWord(text, {u"no"_s, u"nein"_s})) {
            return intent(u"deny"_s);
        }
    }
    if (state == u"choosing"_s) {
        const QVariantList choices = context.value(u"choices"_s).toList();
        if (isOneOf(text, {u"none"_s, u"none of them"_s, u"keine"_s, u"keins"_s, u"never mind"_s, u"egal"_s})) {
            return intent(u"choose"_s, {{u"id"_s, QString()}});
        }
        if (isClose(text)) {
            return intent(u"close"_s, {{u"cancel"_s, true}});
        }
        // Ordinal words first: "the second one" is the second, not "one".
        static const QList<QPair<QStringList, int>> ordinals = {
            {{u"last"_s, u"letzte"_s, u"letzten"_s}, -1},
            {{u"first"_s, u"erste"_s, u"ersten"_s, u"1st"_s}, 0},
            {{u"second"_s, u"zweite"_s, u"zweiten"_s, u"2nd"_s}, 1},
            {{u"third"_s, u"dritte"_s, u"dritten"_s, u"3rd"_s}, 2},
            {{u"fourth"_s, u"vierte"_s, u"vierten"_s, u"4th"_s}, 3},
            {{u"fifth"_s, u"fünfte"_s, u"5th"_s}, 4},
            {{u"one"_s, u"1"_s, u"eins"_s}, 0},
            {{u"two"_s, u"2"_s, u"zwei"_s}, 1},
            {{u"three"_s, u"3"_s, u"drei"_s}, 2},
            {{u"four"_s, u"4"_s, u"vier"_s}, 3},
            {{u"five"_s, u"5"_s, u"fünf"_s}, 4},
        };
        // A label said outright wins over a number inside it.
        int best = -1;
        qsizetype bestLength = 0;
        for (int i = 0; i < choices.size(); ++i) {
            const QString label = normalize(choices.at(i).toMap().value(u"label"_s).toString());
            if (label.isEmpty()) {
                continue;
            }
            if ((text.contains(label) || (text.size() >= 3 && label.contains(text))) && label.size() > bestLength) {
                best = i;
                bestLength = label.size();
            }
        }
        if (best < 0 && text.split(u' ').size() <= 4) {
            const QStringList words = text.split(u' ');
            for (const auto &[forms, index] : ordinals) {
                for (const QString &form : forms) {
                    if (words.contains(form)) {
                        best = index < 0 ? int(choices.size()) - 1 : index;
                        break;
                    }
                }
                if (best >= 0) {
                    break;
                }
            }
        }
        if (best >= 0 && best < choices.size()) {
            return intent(u"choose"_s, {{u"id"_s, choices.at(best).toMap().value(u"id"_s)}});
        }
    }
    if (context.value(u"alarm"_s).toBool()) {
        if (isOneOf(text, {u"snooze"_s, u"later"_s, u"in 10 minutes"_s, u"10 more minutes"_s, u"schlummern"_s,
                           u"später"_s, u"noch 10 minuten"_s})) {
            return intent(u"snooze"_s);
        }
        if (isOneOf(text, stop) || isOneOf(text, yes)
            || isOneOf(text, {u"done"_s, u"off"_s, u"turn it off"_s, u"dismiss"_s, u"fertig"_s, u"aus"_s, u"erledigt"_s})) {
            return intent(u"dismissAlarm"_s);
        }
    }
    if (context.value(u"canReply"_s).toBool()) {
        static const QRegularExpression reply(u"^(?:reply|answer|respond|antworte|antwort)(?: (?:with|saying|that|mit|dass))? (.+)$"_s);
        if (const auto m = reply.match(text); m.hasMatch()) {
            // Keep the original wording: it is going to a person.
            static const QRegularExpression lead(
                u"^\\s*(?:reply|answer|respond|antworte|antwort)\\b[\\s,:]*(?:(?:with|saying|that|mit|dass)\\b[\\s,:]*)?"_s,
                QRegularExpression::CaseInsensitiveOption);
            QString message = raw;
            message.remove(lead);
            return intent(u"reply"_s, {{u"text"_s, message.trimmed()}});
        }
    }

    // ---- the island itself -------------------------------------------------
    // "Stop" and "close" put everything away - and stop a running answer.
    if (isClose(text) || isOneOf(text, stop)) {
        return intent(u"close"_s, {{u"cancel"_s, context.value(u"aiBusy"_s).toBool()}});
    }
    if (isOneOf(text, {u"start over"_s, u"new conversation"_s, u"new chat"_s, u"neues gespräch"_s, u"von vorne"_s})) {
        return intent(u"startOver"_s);
    }
    if (isOneOf(text, {u"in the background"_s, u"continue in the background"_s, u"keep going in the background"_s,
                       u"im hintergrund"_s, u"mach im hintergrund weiter"_s})) {
        return intent(u"background"_s);
    }
    if (isOneOf(text, {u"stop listening"_s, u"go to sleep"_s, u"hör auf zuzuhören"_s, u"schlaf"_s})) {
        return intent(u"stopListening"_s);
    }

    // ---- media ---------------------------------------------------------
    static const QString media = u"(?: the)?(?: music| song| track| playback| musik| lied| song)?"_s;
    static const QRegularExpression pause(u"^(?:pause|stop|halt|pausiere|anhalten)%1$|^(?:musik|lied) (?:pausieren|anhalten|stoppen|aus)$"_s.arg(media));
    static const QRegularExpression play(u"^(?:play|resume|continue|unpause|spiel|spiele|abspielen|weiter|weiterspielen|fortsetzen)%1(?: weiter| ab)?$"_s.arg(media));
    static const QRegularExpression next(u"^(?:next|skip|skip this|nächstes|nächster|nächste|überspringen|weiter zum nächsten)%1$"_s.arg(media));
    static const QRegularExpression previous(u"^(?:previous|go back|back|last|vorheriges|vorheriger|vorherige|zurück|letztes)%1$"_s.arg(media));
    if (pause.match(text).hasMatch() || text == u"pause"_s) {
        return intent(u"pause"_s);
    }
    if (play.match(text).hasMatch() && text != u"continue"_s) {
        return intent(u"play"_s);
    }
    if (next.match(text).hasMatch()) {
        return intent(u"next"_s);
    }
    if (previous.match(text).hasMatch() && text != u"back"_s && text != u"last"_s) {
        return intent(u"previous"_s);
    }
    if (isOneOf(text, {u"louder"_s, u"volume up"_s, u"turn it up"_s, u"turn up the volume"_s, u"lauter"_s,
                       u"mach lauter"_s, u"lautstärke hoch"_s})) {
        return intent(u"volumeUp"_s);
    }
    if (isOneOf(text, {u"quieter"_s, u"softer"_s, u"volume down"_s, u"turn it down"_s, u"turn down the volume"_s,
                       u"leiser"_s, u"mach leiser"_s, u"lautstärke runter"_s})) {
        return intent(u"volumeDown"_s);
    }
    if (isOneOf(text, {u"mute"_s, u"unmute"_s, u"stumm"_s, u"ton aus"_s, u"ton an"_s, u"stummschalten"_s})) {
        return intent(u"mute"_s);
    }

    // ---- timers and reminders ----------------------------------------------
    if (isOneOf(text, {u"cancel the timer"_s, u"cancel timer"_s, u"stop the timer"_s, u"cancel all timers"_s,
                       u"timer abbrechen"_s, u"timer stoppen"_s, u"timer löschen"_s})) {
        return intent(u"cancelTimers"_s);
    }
    static const QRegularExpression timerEn(
        u"^(?:set |start )?(?:a |an )?(?:timer|countdown) (?:for |of )?(.+?)(?: (?:for|called|named) (.+))?$"_s);
    static const QRegularExpression timerEn2(u"^(?:set |start )?(?:a |an )?(.+?) timer(?: for (.+))?$"_s);
    static const QRegularExpression timerDe(
        u"^(?:stell |stelle |starte |mach )?(?:einen |einen |nen |ein )?(?:timer|wecker) (?:auf |für |von )?(.+?)(?: (?:für|namens) (.+))?$"_s);
    for (const QRegularExpression *re : {&timerEn, &timerDe, &timerEn2}) {
        if (const auto m = re->match(text); m.hasMatch()) {
            const int seconds = spokenDuration(capture(m, 1));
            if (seconds > 0) {
                return intent(u"timer"_s, {{u"seconds"_s, seconds}, {u"label"_s, capture(m, 2)}});
            }
        }
    }
    static const QRegularExpression remindWhenFirst(
        u"^remind me (in .+?|at .+?|tomorrow(?: at)? .+?|tomorrow) to (.+)$"_s);
    static const QRegularExpression remindWhatFirst(u"^remind me to (.+?) (in .+|at .+|tomorrow(?: at)? .+|tomorrow)$"_s);
    static const QRegularExpression erinnere(
        u"^erinnere mich (in .+?|um .+?|morgen(?: um)? .+?|morgen) (?:an|daran|dass|zu) (.+)$"_s);
    static const QRegularExpression erinnereWhatFirst(u"^erinnere mich (?:an|daran) (.+?) (in .+|um .+|morgen(?: um)? .+|morgen)$"_s);
    const QDateTime now = context.contains(u"now"_s) ? context.value(u"now"_s).toDateTime() : QDateTime::currentDateTime();
    auto reminder = [&](QString when, const QString &what) -> QVariantMap {
        when = when.trimmed();
        // After "at" or "tomorrow" a lone number is an hour, not minutes.
        const bool clockTime = when.startsWith(u"at "_s) || when.startsWith(u"tomorrow"_s);
        if (when.startsWith(u"at "_s)) {
            when = when.mid(3);
        }
        when.replace(u"tomorrow at "_s, u"tomorrow "_s).replace(u"morgen um "_s, u"morgen "_s);
        if (when.startsWith(u"um "_s) && !when.contains(u"uhr"_s)) {
            when += u" uhr"_s;
        }
        QString spoken = spokenWhen(when);
        static const QRegularExpression loneHour(u"^(tomorrow )?(\\d{1,2})$"_s);
        if (const auto m = loneHour.match(spoken); clockTime && m.hasMatch()) {
            spoken = m.captured(1) + m.captured(2) + u":00"_s;
        }
        if (!TimerService::parseWhen(spoken, now).isValid() || what.isEmpty()) {
            return {};
        }
        return intent(u"remind"_s, {{u"when"_s, spoken}, {u"text"_s, what}});
    };
    for (const auto &[re, whenFirst] : {std::pair{&remindWhenFirst, true}, std::pair{&remindWhatFirst, false},
                                        std::pair{&erinnere, true}, std::pair{&erinnereWhatFirst, false}}) {
        if (const auto m = re->match(text); m.hasMatch()) {
            const QVariantMap r = whenFirst ? reminder(capture(m, 1), capture(m, 2)) : reminder(capture(m, 2), capture(m, 1));
            if (!r.isEmpty()) {
                return r;
            }
        }
    }

    // ---- the rest of the island --------------------------------------------
    if (isOneOf(text, {u"do not disturb"_s, u"do not disturb on"_s, u"turn on do not disturb"_s,
                       u"silence notifications"_s, u"nicht stören"_s, u"nicht stören an"_s, u"nicht stören ein"_s})) {
        return intent(u"dnd"_s, {{u"on"_s, true}});
    }
    if (isOneOf(text, {u"do not disturb off"_s, u"turn off do not disturb"_s, u"notifications on"_s,
                       u"nicht stören aus"_s})) {
        return intent(u"dnd"_s, {{u"on"_s, false}});
    }
    if (isOneOf(text, {u"ring my phone"_s, u"find my phone"_s, u"where is my phone"_s, u"wheres my phone"_s,
                       u"lass mein handy klingeln"_s, u"wo ist mein handy"_s, u"handy klingeln"_s})) {
        return intent(u"ringPhone"_s);
    }
    if (isOneOf(text, {u"pick a color"_s, u"pick a colour"_s, u"color picker"_s, u"colour picker"_s,
                       u"farbe wählen"_s, u"farbe aufnehmen"_s, u"farbpipette"_s})) {
        return intent(u"colorPicker"_s);
    }
    if (isOneOf(text, {u"open the dashboard"_s, u"show the dashboard"_s, u"dashboard"_s, u"open dashboard"_s,
                       u"open"_s, u"öffnen"_s, u"aufklappen"_s})) {
        return intent(u"dashboard"_s);
    }
    if (isOneOf(text, {u"clipboard"_s, u"show the clipboard"_s, u"clipboard history"_s, u"zwischenablage"_s})) {
        return intent(u"clipboard"_s);
    }
    static const QRegularExpression copied(u"\\b(i copied|i just copied|in my clipboard|on my clipboard|the clipboard|ich kopiert habe|in der zwischenablage)\\b"_s);
    if (copied.match(text).hasMatch()) {
        return intent(u"askClipboard"_s, {{u"text"_s, raw.trimmed()}});
    }

    return intent(u"ask"_s, {{u"text"_s, raw.trimmed()}});
}
}
