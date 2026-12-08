/*
 * SPDX-FileCopyrightText: 2026 The Atoll contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "permissionbroker.h"

#include "config/config.h"

#include <algorithm>

#include <QDir>
#include <QFileInfo>
#include <QRegularExpression>
#include <QStandardPaths>

using namespace Qt::StringLiterals;

namespace
{
/**
 * Commands that only look at the machine. Everything here is something the
 * user could read in a file manager or a terminal without being asked for a
 * password, which is what makes it safe to run without interrupting them.
 */
const QStringList &readOnlyCommands()
{
    static const QStringList list = {
        u"awk"_s,       u"basename"_s,  u"cat"_s,      u"cksum"_s,    u"column"_s,   u"comm"_s,
        u"cut"_s,       u"date"_s,      u"df"_s,       u"diff"_s,     u"dirname"_s,  u"du"_s,
        u"echo"_s,      u"env"_s,       u"fastfetch"_s, u"file"_s,    u"find"_s,     u"free"_s,
        u"getent"_s,    u"grep"_s,      u"groups"_s,   u"head"_s,     u"hostname"_s, u"id"_s,
        u"inxi"_s,      u"jq"_s,        u"less"_s,     u"locale"_s,   u"lsattr"_s,   u"lsblk"_s,
        u"lscpu"_s,     u"lshw"_s,      u"lsmod"_s,    u"lsof"_s,     u"lspci"_s,    u"lsusb"_s,
        u"md5sum"_s,    u"nproc"_s,     u"od"_s,       u"pgrep"_s,    u"printenv"_s, u"printf"_s,
        u"ps"_s,        u"pwd"_s,       u"readlink"_s, u"realpath"_s, u"rg"_s,       u"sensors"_s,
        u"sed"_s,       u"seq"_s,       u"sha256sum"_s, u"sort"_s,     u"stat"_s,     u"strings"_s,  u"tail"_s,
        u"tr"_s,        u"type"_s,      u"uname"_s,    u"uniq"_s,     u"uptime"_s,   u"vmstat"_s,
        u"wc"_s,        u"which"_s,     u"whoami"_s,   u"xdg-user-dir"_s, u"yes"_s,
    };
    return list;
}

/** Options and their values skipped, what is left: the words that say what to do. */
QStringList positionals(const QStringList &args, const QStringList &takesValue)
{
    QStringList out;
    for (int i = 0; i < args.size(); ++i) {
        const QString &arg = args.at(i);
        if (arg == u"--"_s) {
            out.append(args.mid(i + 1));
            break;
        }
        if (arg.startsWith(u'-') && arg.size() > 1) {
            if (takesValue.contains(arg)) {
                ++i;
            }
            continue;
        }
        out.append(arg);
    }
    return out;
}

bool firstIn(const QStringList &args, const QStringList &verbs)
{
    return !args.isEmpty() && verbs.contains(args.first());
}

/** `-xvf` style: a single dash, then a cluster of one-letter flags. */
bool shortCluster(const QString &arg, QChar flag)
{
    return arg.size() > 1 && arg.startsWith(u'-') && !arg.startsWith(u"--"_s) && arg.mid(1).contains(flag);
}

/** `ip` and `nmcli` take any unambiguous abbreviation of their words. */
bool abbreviates(const QString &word, const QString &full)
{
    return !word.isEmpty() && full.startsWith(word);
}

bool systemctlHarmless(const QStringList &args)
{
    static const QStringList valued = {u"-t"_s, u"--type"_s, u"-p"_s, u"--property"_s, u"-n"_s, u"--lines"_s,
                                       u"-o"_s, u"--output"_s, u"-H"_s, u"--host"_s, u"-M"_s, u"--machine"_s,
                                       u"--state"_s, u"-P"_s};
    static const QStringList verbs = {u"status"_s, u"list-units"_s, u"list-unit-files"_s, u"list-timers"_s,
                                      u"list-sockets"_s, u"list-dependencies"_s, u"is-active"_s,
                                      u"is-enabled"_s, u"is-failed"_s, u"is-system-running"_s, u"show"_s,
                                      u"cat"_s, u"get-default"_s};
    const QStringList words = positionals(args, valued);
    return words.isEmpty() || verbs.contains(words.first());
}

bool journalctlHarmless(const QStringList &args)
{
    static const QStringList writes = {u"--vacuum"_s, u"--rotate"_s, u"--flush"_s, u"--sync"_s,
                                       u"--relinquish-var"_s, u"--smart-relinquish-var"_s,
                                       u"--setup-keys"_s, u"--update-catalog"_s};
    return std::none_of(args.cbegin(), args.cend(), [](const QString &arg) {
        return std::any_of(writes.cbegin(), writes.cend(), [&arg](const QString &w) {
            return arg.startsWith(w);
        });
    });
}

bool gitHarmless(const QStringList &args)
{
    if (args.isEmpty()) {
        return true; // prints its usage
    }
    const QString verb = args.first();
    const QStringList rest = args.mid(1);
    const auto any = [&rest](auto predicate) {
        return std::any_of(rest.cbegin(), rest.cend(), predicate);
    };

    if (verb == u"status"_s) {
        return true;
    }
    if (verb == u"log"_s || verb == u"diff"_s || verb == u"show"_s) {
        // --output writes a file, --ext-diff runs whatever program is configured.
        return !any([](const QString &a) {
            return a.startsWith(u"--output"_s) || a == u"--ext-diff"_s;
        });
    }
    if (verb == u"branch"_s) {
        static const QStringList changes = {u"-d"_s, u"-D"_s, u"-m"_s, u"-M"_s, u"-c"_s, u"-C"_s, u"-f"_s,
                                            u"-u"_s, u"-t"_s, u"--delete"_s, u"--move"_s, u"--copy"_s,
                                            u"--force"_s, u"--unset-upstream"_s, u"--edit-description"_s,
                                            u"--no-track"_s, u"--create-reflog"_s};
        if (any([](const QString &a) {
                return changes.contains(a) || a.startsWith(u"--set-upstream-to"_s) || a.startsWith(u"--track"_s);
            })) {
            return false;
        }
        if (rest.contains(u"--list"_s) || rest.contains(u"-l"_s)) {
            return true; // names after --list are patterns
        }
        // Otherwise a bare name creates a branch.
        static const QStringList valued = {u"--contains"_s, u"--no-contains"_s, u"--merged"_s,
                                           u"--no-merged"_s, u"--points-at"_s, u"--sort"_s, u"--format"_s};
        return positionals(rest, valued).isEmpty();
    }
    if (verb == u"remote"_s) {
        const QStringList words = positionals(rest, {});
        return words.isEmpty() || words.first() == u"show"_s || words.first() == u"get-url"_s;
    }
    if (verb == u"config"_s) {
        static const QStringList reads = {u"--get"_s, u"--get-all"_s, u"--get-regexp"_s, u"--get-urlmatch"_s,
                                          u"--get-color"_s, u"--get-colorbool"_s, u"--list"_s, u"-l"_s,
                                          u"get"_s, u"list"_s};
        static const QStringList writes = {u"--unset"_s, u"--unset-all"_s, u"--add"_s, u"--replace-all"_s,
                                           u"--rename-section"_s, u"--remove-section"_s, u"-e"_s,
                                           u"--edit"_s, u"set"_s, u"unset"_s, u"rename-section"_s,
                                           u"remove-section"_s, u"edit"_s};
        bool reading = false;
        for (const QString &arg : rest) {
            if (writes.contains(arg)) {
                return false;
            }
            reading = reading || reads.contains(arg);
        }
        // `git config user.name Somebody` has no flag at all, and writes.
        return reading;
    }
    return false;
}

bool nmcliHarmless(const QStringList &args)
{
    if (args.contains(u"-s"_s) || args.contains(u"--show-secrets"_s)) {
        return false;
    }
    static const QStringList valued = {u"-f"_s, u"--fields"_s, u"-g"_s, u"--get-values"_s, u"-c"_s,
                                       u"--colors"_s, u"-m"_s, u"--mode"_s, u"-e"_s, u"--escape"_s,
                                       u"-w"_s, u"--wait"_s};
    int i = 0;
    while (i < args.size() && args.at(i).startsWith(u'-')) {
        i += valued.contains(args.at(i)) ? 2 : 1;
    }
    const QStringList words = args.mid(i);
    if (words.isEmpty()) {
        return true; // the overview
    }
    const QString object = words.at(0);
    const QString command = words.value(1);
    const qsizetype more = words.size() - 2;

    if (abbreviates(object, u"general"_s)) {
        return command.isEmpty() || abbreviates(command, u"status"_s) || abbreviates(command, u"permissions"_s)
            || ((abbreviates(command, u"hostname"_s) || abbreviates(command, u"logging"_s)) && more <= 0);
    }
    if (abbreviates(object, u"networking"_s)) {
        return command.isEmpty() || abbreviates(command, u"connectivity"_s);
    }
    if (abbreviates(object, u"radio"_s)) {
        // `radio wifi` reports, `radio wifi off` switches it.
        return more <= 0
            && (command.isEmpty() || command == u"all"_s || abbreviates(command, u"wifi"_s)
                || abbreviates(command, u"wwan"_s));
    }
    if (abbreviates(object, u"connection"_s)) {
        return command.isEmpty() || abbreviates(command, u"show"_s);
    }
    if (abbreviates(object, u"device"_s)) {
        if (command.isEmpty() || abbreviates(command, u"status"_s) || abbreviates(command, u"show"_s)) {
            return true;
        }
        if (abbreviates(command, u"wifi"_s) || abbreviates(command, u"lldp"_s)) {
            // Not show-password: that is the network's secret.
            const QString sub = words.value(2);
            return sub.isEmpty() || abbreviates(sub, u"list"_s);
        }
    }
    return false;
}

bool ipHarmless(const QStringList &args)
{
    // -batch reads its commands from a file this classifier never sees.
    if (args.contains(u"-b"_s) || args.contains(u"-batch"_s) || args.contains(u"-force"_s)) {
        return false;
    }
    static const QStringList valued = {u"-f"_s, u"-family"_s, u"-n"_s, u"-netns"_s, u"-l"_s, u"-loops"_s,
                                       u"-rc"_s, u"-rcvbuf"_s};
    int i = 0;
    while (i < args.size() && args.at(i).startsWith(u'-')) {
        i += valued.contains(args.at(i)) ? 2 : 1;
    }
    const QStringList words = args.mid(i);
    if (words.isEmpty()) {
        return true;
    }
    static const QStringList objects = {u"address"_s, u"route"_s, u"link"_s, u"neighbour"_s, u"neighbor"_s,
                                        u"rule"_s, u"maddress"_s, u"addrlabel"_s, u"netconf"_s, u"ntable"_s};
    const QString object = words.at(0);
    if (std::none_of(objects.cbegin(), objects.cend(), [&object](const QString &o) {
            return abbreviates(object, o);
        })) {
        return false;
    }
    const QString command = words.value(1);
    return command.isEmpty() || abbreviates(command, u"show"_s) || abbreviates(command, u"list"_s)
        || command == u"lst"_s || command == u"get"_s;
}

/**
 * Tools that are read-only only in some of their moods. The check says whether
 * these particular arguments keep them harmless. Anything else is a change: in
 * the user's own session for the tools that live there, and as root for the
 * ones that reach into the machine. The difference matters - the Admin tier
 * runs the whole command line through pkexec, and `git commit` or `wpctl
 * set-volume` run as root are wrong, not merely loud.
 */
struct ConditionalRead {
    const char *program;
    bool (*harmless)(const QStringList &args);
    bool userSession;
};

const ConditionalRead *conditionalRead(const QString &program)
{
    static const QList<ConditionalRead> list = {
        {"systemctl", systemctlHarmless, false},
        {"journalctl", journalctlHarmless, false},
        {"pacman", [](const QStringList &a) {
             return firstIn(a, {u"-Q"_s, u"-Qi"_s, u"-Qs"_s, u"-Ql"_s, u"-Qo"_s, u"-Qe"_s, u"-Qm"_s,
                                u"-Qdt"_s, u"-Si"_s, u"-Ss"_s, u"-Sl"_s, u"-Sg"_s, u"-F"_s});
         }, false},
        // AUR helpers refuse to run as root, so their changes stay in the session.
        {"paru", [](const QStringList &a) {
             return firstIn(a, {u"-Q"_s, u"-Qi"_s, u"-Qs"_s, u"-Si"_s, u"-Ss"_s});
         }, true},
        {"yay", [](const QStringList &a) {
             return firstIn(a, {u"-Q"_s, u"-Qi"_s, u"-Qs"_s, u"-Si"_s, u"-Ss"_s});
         }, true},
        {"flatpak", [](const QStringList &a) {
             return firstIn(a, {u"list"_s, u"info"_s, u"search"_s, u"remotes"_s, u"history"_s});
         }, true},
        {"git", gitHarmless, true},
        {"wpctl", [](const QStringList &a) {
             return firstIn(a, {u"status"_s, u"get-volume"_s, u"inspect"_s});
         }, true},
        {"pactl", [](const QStringList &a) {
             return firstIn(a, {u"list"_s, u"info"_s, u"stat"_s, u"get-sink-volume"_s, u"get-default-sink"_s});
         }, true},
        {"nmcli", nmcliHarmless, true},
        {"bluetoothctl", [](const QStringList &a) {
             return firstIn(a, {u"show"_s, u"devices"_s, u"info"_s, u"paired-devices"_s});
         }, true},
        {"timedatectl", [](const QStringList &a) {
             return a.isEmpty() || firstIn(a, {u"status"_s, u"show"_s, u"list-timezones"_s});
         }, false},
        {"hostnamectl", [](const QStringList &a) {
             return a.isEmpty() || firstIn(a, {u"status"_s, u"show"_s});
         }, false},
        {"localectl", [](const QStringList &a) {
             return a.isEmpty() || firstIn(a, {u"status"_s, u"list-locales"_s, u"list-keymaps"_s});
         }, false},
        {"kreadconfig6", [](const QStringList &) { return true; }, true},
        {"kreadconfig5", [](const QStringList &) { return true; }, true},
        {"ip", ipHarmless, false},
        {"upower", [](const QStringList &a) {
             return firstIn(a, {u"-i"_s, u"-d"_s, u"-e"_s, u"--dump"_s});
         }, true},
        {"loginctl", [](const QStringList &a) {
             return a.isEmpty() || firstIn(a, {u"list-sessions"_s, u"show-session"_s, u"session-status"_s,
                                               u"user-status"_s});
         }, false},
    };
    for (const ConditionalRead &entry : list) {
        if (program == QLatin1StringView(entry.program)) {
            return &entry;
        }
    }
    return nullptr;
}

/**
 * Whether a sed script only edits the text flowing through it. GNU sed can
 * also write files (w, W, the w flag), read them (r, R) and run commands (e,
 * the e flag); anything this does not recognise counts as one of those.
 */
bool sedScriptHarmless(const QString &s)
{
    qsizetype i = 0;
    const qsizetype n = s.size();
    const auto skipBlank = [&] {
        while (i < n && (s.at(i) == u' ' || s.at(i) == u'\t')) {
            ++i;
        }
    };
    // Past the closing delimiter, escapes honoured; false when it never closes.
    const auto delimited = [&](QChar delimiter) {
        while (i < n && s.at(i) != delimiter) {
            i += s.at(i) == u'\\' ? 2 : 1;
        }
        if (i >= n) {
            return false;
        }
        ++i;
        return true;
    };
    const auto address = [&] {
        if (i < n && (s.at(i).isDigit() || s.at(i) == u'$')) {
            while (i < n && (s.at(i).isDigit() || s.at(i) == u'$' || s.at(i) == u'~')) {
                ++i;
            }
            return true;
        }
        if (i < n && (s.at(i) == u'/' || (s.at(i) == u'\\' && i + 1 < n))) {
            const QChar delimiter = s.at(i) == u'/' ? u'/' : s.at(i + 1);
            i += s.at(i) == u'/' ? 1 : 2;
            if (!delimited(delimiter)) {
                return false;
            }
            while (i < n && (s.at(i) == u'I' || s.at(i) == u'M')) {
                ++i;
            }
        }
        return true;
    };

    while (i < n) {
        skipBlank();
        if (i >= n) {
            break;
        }
        const QChar first = s.at(i);
        if (first == u';' || first == u'\n' || first == u'{' || first == u'}') {
            ++i;
            continue;
        }
        if (first == u'#') {
            while (i < n && s.at(i) != u'\n') {
                ++i;
            }
            continue;
        }
        if (!address()) {
            return false;
        }
        skipBlank();
        if (i < n && s.at(i) == u',') {
            ++i;
            skipBlank();
            if (i < n && (s.at(i) == u'+' || s.at(i) == u'~')) {
                ++i;
            }
            if (!address()) {
                return false;
            }
            skipBlank();
        }
        if (i < n && s.at(i) == u'!') {
            ++i;
            skipBlank();
        }
        if (i >= n) {
            return true;
        }
        const char16_t command = s.at(i++).unicode();
        switch (command) {
        case u'{':
        case u'}':
        case u';':
        case u'\n':
            continue;
        case u's': {
            if (i >= n || s.at(i) == u'\\' || s.at(i) == u'\n') {
                return false;
            }
            const QChar delimiter = s.at(i++);
            if (!delimited(delimiter) || !delimited(delimiter)) {
                return false;
            }
            while (i < n && s.at(i).isLetterOrNumber()) {
                const QChar flag = s.at(i++);
                if (flag == u'e' || flag == u'w') {
                    return false;
                }
            }
            continue;
        }
        case u'y': {
            if (i >= n) {
                return false;
            }
            const QChar delimiter = s.at(i++);
            if (!delimited(delimiter) || !delimited(delimiter)) {
                return false;
            }
            continue;
        }
        case u'a':
        case u'i':
        case u'c':
            while (i < n && s.at(i) != u'\n') {
                i += s.at(i) == u'\\' ? 2 : 1;
            }
            continue;
        case u':':
        case u'b':
        case u't':
        case u'T':
            while (i < n && s.at(i) != u';' && s.at(i) != u'\n') {
                ++i;
            }
            continue;
        case u'q':
        case u'Q':
        case u'l':
        case u'L':
            skipBlank();
            while (i < n && s.at(i).isDigit()) {
                ++i;
            }
            continue;
        case u'=':
        case u'd':
        case u'D':
        case u'g':
        case u'G':
        case u'h':
        case u'H':
        case u'n':
        case u'N':
        case u'p':
        case u'P':
        case u'x':
        case u'z':
        case u'F':
            continue;
        default:
            return false; // e, w, W, r, R and anything unknown
        }
    }
    return true;
}

bool sedHarmless(const QStringList &args)
{
    QStringList scripts;
    QStringList operands;
    bool explicitScript = false;
    for (qsizetype i = 0; i < args.size(); ++i) {
        const QString &arg = args.at(i);
        if (arg == u"--"_s) {
            operands.append(args.mid(i + 1));
            break;
        }
        if (arg.startsWith(u"--"_s)) {
            // A script in a file is a script this classifier cannot read.
            if (arg.startsWith(u"--in-place"_s) || arg.startsWith(u"--file"_s)) {
                return false;
            }
            if (arg.startsWith(u"--expression"_s)) {
                explicitScript = true;
                scripts.append(arg.contains(u'=') ? arg.section(u'=', 1) : args.value(++i));
            } else if (arg == u"--line-length"_s) {
                ++i;
            }
            continue;
        }
        if (arg.startsWith(u'-') && arg.size() > 1) {
            for (qsizetype j = 1; j < arg.size(); ++j) {
                const QChar flag = arg.at(j);
                if (flag == u'i' || flag == u'f') {
                    return false;
                }
                if (flag == u'e' || flag == u'l') {
                    const QString value = j + 1 < arg.size() ? arg.mid(j + 1) : args.value(++i);
                    if (flag == u'e') {
                        explicitScript = true;
                        scripts.append(value);
                    }
                    break;
                }
            }
            continue;
        }
        operands.append(arg);
    }
    if (!explicitScript && !operands.isEmpty()) {
        scripts.append(operands.first());
    }
    return std::all_of(scripts.cbegin(), scripts.cend(), sedScriptHarmless);
}

/** awk can run commands (system, pipes, getline) and write files (print >). */
bool awkHarmless(const QStringList &args)
{
    QString program;
    bool found = false;
    for (qsizetype i = 0; i < args.size(); ++i) {
        const QString &arg = args.at(i);
        if (arg == u"--"_s) {
            if (!found) {
                program = args.value(i + 1);
                found = true;
            }
            break;
        }
        // A program in a file, or gawk loading an extension or a library.
        if ((arg.startsWith(u"-f"_s) && !arg.startsWith(u"--"_s)) || arg.startsWith(u"--file"_s)
            || arg.startsWith(u"-i"_s) || arg.startsWith(u"--include"_s) || arg.startsWith(u"-l"_s)
            || arg.startsWith(u"--load"_s) || arg == u"-E"_s || arg.startsWith(u"--exec"_s)) {
            return false;
        }
        if (arg == u"-F"_s || arg == u"-v"_s) {
            ++i;
            continue;
        }
        if (arg == u"-e"_s || arg == u"--source"_s) {
            program += u'\n' + args.value(++i);
            found = true;
            continue;
        }
        if (arg.startsWith(u'-') && arg.size() > 1) {
            continue;
        }
        if (!found) {
            program = arg;
            found = true;
        }
    }
    static const QRegularExpression risky(
        uR"(\bsystem\s*\(|\bgetline\b|\bprintf?\b[^;{}]*[>|]|@load|@include)"_s);
    return !risky.match(program).hasMatch();
}

/** Read-only tools with a flag or two that writes a file or runs another program. */
bool readerHarmless(const QString &program, const QStringList &args)
{
    const auto any = [&args](auto predicate) {
        return std::any_of(args.cbegin(), args.cend(), predicate);
    };
    if (program == u"env"_s) {
        // `env cmd` never reaches here - wordsOf looks through it. With options
        // the command it runs is not worth parsing out.
        return args.isEmpty();
    }
    if (program == u"find"_s) {
        static const QStringList acts = {u"-exec"_s, u"-execdir"_s, u"-ok"_s, u"-okdir"_s, u"-delete"_s,
                                         u"-fprint"_s, u"-fprint0"_s, u"-fprintf"_s, u"-fls"_s};
        return !any([](const QString &a) { return acts.contains(a); });
    }
    if (program == u"sed"_s) {
        return sedHarmless(args);
    }
    if (program == u"awk"_s) {
        return awkHarmless(args);
    }
    if (program == u"sort"_s) {
        return !any([](const QString &a) {
            return a.startsWith(u"--output"_s) || a.startsWith(u"--compress-program"_s) || shortCluster(a, u'o');
        });
    }
    if (program == u"uniq"_s) {
        // `uniq in out` writes out.
        return positionals(args, {u"-f"_s, u"-s"_s, u"-w"_s}).size() < 2;
    }
    if (program == u"less"_s) {
        return !any([](const QString &a) {
            return a.startsWith(u'+') || a.startsWith(u"--log-file"_s) || a.startsWith(u"--LOG-FILE"_s)
                || shortCluster(a, u'o') || shortCluster(a, u'O');
        });
    }
    if (program == u"rg"_s) {
        return !any([](const QString &a) { return a.startsWith(u"--pre"_s); });
    }
    if (program == u"file"_s) {
        return !any([](const QString &a) { return a == u"-C"_s || a == u"--compile"_s; });
    }
    if (program == u"date"_s) {
        return !any([](const QString &a) { return a.startsWith(u"-s"_s) || a.startsWith(u"--set"_s); });
    }
    if (program == u"hostname"_s) {
        return positionals(args, {}).isEmpty() && !any([](const QString &a) {
            return a == u"-F"_s || a.startsWith(u"--file"_s) || a == u"-b"_s || a == u"--boot"_s;
        });
    }
    return true;
}

/** Programs that always mean "as root", whether or not sudo is spelled out. */
bool isAdminProgram(const QString &program)
{
    static const QStringList list = {
        u"blkid"_s,     u"bootctl"_s,   u"chpasswd"_s,  u"chroot"_s,    u"cryptsetup"_s,
        u"dracut"_s,    u"fdisk"_s,     u"firewall-cmd"_s, u"fsck"_s,   u"gparted"_s,
        u"groupadd"_s,  u"groupdel"_s,  u"grub-install"_s, u"grub-mkconfig"_s,
        u"insmod"_s,    u"iptables"_s,  u"mkinitcpio"_s, u"modprobe"_s, u"mount"_s,
        u"nft"_s,       u"parted"_s,    u"partprobe"_s, u"pwconv"_s,    u"rmmod"_s,
        u"sfdisk"_s,    u"swapoff"_s,   u"swapon"_s,    u"ufw"_s,       u"umount"_s,
        u"update-grub"_s, u"useradd"_s, u"usermod"_s,   u"visudo"_s,    u"vgchange"_s,
    };
    return list.contains(program);
}

/** The programs that a user's own session is never allowed to hand to a model. */
bool isForbiddenProgram(const QString &program)
{
    static const QStringList list = {
        u"mkfs"_s,     u"mkswap"_s,   u"shred"_s,    u"userdel"_s,  u"passwd"_s,
        u"gpasswd"_s,  u"wipefs"_s,   u"badblocks"_s, u"nc"_s,      u"ncat"_s,
        u"netcat"_s,   u"telnet"_s,
    };
    if (list.contains(program)) {
        return true;
    }
    return program.startsWith(u"mkfs."_s);
}

/** Places under $HOME that hold secrets. */
const QStringList &secretHomeTails()
{
    static const QStringList list = {
        u"/.ssh"_s,
        u"/.gnupg"_s,
        u"/.password-store"_s,
        u"/.local/share/kwalletd"_s,
        u"/.local/share/keyrings"_s,
        u"/.config/atoll/credentials.json"_s,
        u"/.local/share/atoll/credentials.json"_s,
        u"/.pki"_s,
        u"/.aws"_s,
        u"/.netrc"_s,
    };
    return list;
}

/** Directories that hold secrets. Nothing in here is readable or writable. */
bool isSecretPath(const QString &absolute)
{
    const QString home = QDir::homePath();

    // Boundary-aware throughout: a bare prefix test would make /etc/sudoers.d
    // match /etc/sudoers.d.backup, and /root match every path under a home
    // directory that happens to live there.
    const auto under = [&absolute](const QString &prefix) {
        return absolute == prefix || absolute.startsWith(prefix + u'/');
    };

    const QStringList &relative = secretHomeTails();
    for (const QString &tail : relative) {
        if (under(home + tail)) {
            return true;
        }
    }

    // Everything below is about files that belong to the system or to other
    // people. Inside the user's own home none of it applies - which matters
    // for the accounts whose home really is somewhere like /root.
    if (absolute == home || absolute.startsWith(home + u'/')) {
        return false;
    }

    static const QStringList system = {
        u"/etc/shadow"_s, u"/etc/gshadow"_s, u"/etc/sudoers"_s, u"/etc/sudoers.d"_s,
        u"/root"_s, u"/proc/kcore"_s,
    };
    for (const QString &prefix : system) {
        if (under(prefix)) {
            return true;
        }
    }
    // The host keys are a family of files rather than a directory, so this one
    // really is a plain prefix.
    return absolute.startsWith(u"/etc/ssh/ssh_host"_s);
}

/** The words of one command, with what comes before the program set apart. */
struct CommandWords {
    QStringList assignments;
    QString program;
    QStringList args;
};

/**
 * The program a word names. A path into the system's own directories is the
 * same program as its bare name; one anywhere else is whatever somebody put
 * there, whatever it happens to be called - `/tmp/x/cat` is not cat.
 */
QString programName(const QString &word)
{
    if (!word.contains(u'/')) {
        return word;
    }
    static const QStringList trusted = {u"/usr/bin"_s, u"/bin"_s, u"/usr/sbin"_s, u"/sbin"_s,
                                        u"/usr/local/bin"_s};
    const QFileInfo info(QDir::cleanPath(word));
    return trusted.contains(info.absolutePath()) ? info.fileName() : info.absoluteFilePath();
}

/**
 * Words the way the shell sees them: single quotes literal, double quotes
 * with their few escapes, a backslash outside both taking the next character.
 * QProcess::splitCommand knows only double quotes, which turned
 * `awk 'BEGIN { system("rm x") }'` into five harmless-looking words.
 */
QStringList shellWords(const QString &text)
{
    QStringList words;
    QString word;
    bool inWord = false;
    QChar quote;
    for (qsizetype i = 0; i < text.size(); ++i) {
        const QChar c = text.at(i);
        const QChar next = i + 1 < text.size() ? text.at(i + 1) : QChar();
        if (quote == u'\'') {
            if (c == u'\'') {
                quote = QChar();
            } else {
                word.append(c);
            }
            continue;
        }
        if (quote == u'"') {
            if (c == u'"') {
                quote = QChar();
            } else if (c == u'\\' && (next == u'"' || next == u'\\' || next == u'$' || next == u'`')) {
                word.append(next);
                ++i;
            } else {
                word.append(c);
            }
            continue;
        }
        if (c == u'\\' && !next.isNull()) {
            word.append(next);
            ++i;
            inWord = true;
            continue;
        }
        if (c == u'\'' || c == u'"') {
            quote = c;
            inWord = true;
            continue;
        }
        if (c.isSpace()) {
            if (inWord) {
                words.append(word);
                word.clear();
                inWord = false;
            }
            continue;
        }
        word.append(c);
        inWord = true;
    }
    if (inWord) {
        words.append(word);
    }
    return words;
}

/** Strip the shell noise that hides the real program name. */
CommandWords wordsOf(const QString &segment)
{
    static const QRegularExpression assignment(u"^[A-Za-z_][A-Za-z0-9_]*\\+?="_s);
    static const QStringList wrappers = {u"command"_s, u"exec"_s, u"nohup"_s, u"nice"_s, u"time"_s,
                                         u"stdbuf"_s};
    CommandWords out;
    QStringList words = shellWords(segment);
    while (!words.isEmpty()) {
        const QString word = words.first();
        if (assignment.match(word).hasMatch()) {
            out.assignments.append(word);
            words.removeFirst();
            continue;
        }
        // `env NAME=value program` is a wrapper; `env -i ...` is left as env,
        // which is then not read-only.
        if (wrappers.contains(word)
            || (word == u"env"_s && words.size() > 1 && !words.at(1).startsWith(u'-'))) {
            words.removeFirst();
            continue;
        }
        break;
    }
    if (!words.isEmpty()) {
        out.program = programName(words.takeFirst());
        out.args = words;
    }
    return out;
}

/**
 * Variables that only change how output looks. Anything else set in front of
 * a command can change what it runs: PAGER, LESSOPEN, GIT_EXTERNAL_DIFF,
 * LD_PRELOAD, PATH.
 */
bool harmlessAssignment(const QString &word)
{
    static const QStringList names = {u"LANG"_s, u"LANGUAGE"_s, u"TZ"_s, u"COLUMNS"_s, u"LINES"_s,
                                      u"NO_COLOR"_s, u"TERM"_s};
    const QString name = word.section(u'=', 0, 0).remove(u'+');
    return names.contains(name) || name.startsWith(u"LC_"_s);
}

/**
 * Split on the operators that chain one command into the next, and lift out
 * every command substitution as a command of its own - inside double quotes
 * too, where the shell still runs it: `echo "$(rm -rf ~)"` is not an echo.
 */
QStringList segmentsOf(const QString &command)
{
    struct Open {
        QString outer;
        QChar quote;
        QChar closer;
        bool substitution;
    };
    QList<Open> stack;
    QStringList out;
    QString current;
    QChar quote;

    const auto open = [&](QChar closer, bool substitution) {
        stack.append({current, quote, closer, substitution});
        current.clear();
        quote = QChar();
    };
    const auto close = [&] {
        out.append(current);
        const Open outer = stack.takeLast();
        // A substitution leaves a word behind in the command around it; a
        // subshell leaves nothing.
        current = outer.substitution ? outer.outer + u'_' : outer.outer;
        quote = outer.quote;
    };
    const auto flush = [&] {
        out.append(current);
        current.clear();
    };

    for (qsizetype i = 0; i < command.size(); ++i) {
        const QChar c = command.at(i);
        const QChar next = i + 1 < command.size() ? command.at(i + 1) : QChar();

        if (quote == u'\'') {
            if (c == u'\'') {
                quote = QChar();
            }
            current.append(c);
            continue;
        }
        // Outside single quotes a backslash takes the next character
        // literally, quotes included: `echo \"; rm x` runs rm.
        if (c == u'\\' && !next.isNull()) {
            current.append(c);
            current.append(next);
            ++i;
            continue;
        }
        if (c == u'$' && next == u'(') {
            ++i;
            open(u')', true);
            continue;
        }
        if (c == u'`') {
            if (!stack.isEmpty() && stack.last().closer == u'`' && quote.isNull()) {
                close();
            } else {
                open(u'`', true);
            }
            continue;
        }
        if (quote == u'"') {
            if (c == u'"') {
                quote = QChar();
            }
            current.append(c);
            continue;
        }
        if (c == u'\'' || c == u'"') {
            quote = c;
            current.append(c);
            continue;
        }
        if (c == u'(') {
            // <(...) and >(...) are substitutions; a bare ( is a subshell.
            const bool substitution = current.endsWith(u'<') || current.endsWith(u'>');
            if (substitution) {
                current.chop(1);
            }
            open(u')', substitution);
            continue;
        }
        if (c == u')') {
            if (!stack.isEmpty() && stack.last().closer == u')') {
                close();
            } else {
                flush();
            }
            continue;
        }
        // 2>&1 and &> are redirections, not a background operator.
        if (c == u'&' && (current.endsWith(u'>') || current.endsWith(u'<') || next == u'>')) {
            current.append(c);
            continue;
        }
        if (c == u';' || c == u'|' || c == u'&' || c == u'\n') {
            flush();
            continue;
        }
        current.append(c);
    }
    out.append(current);
    while (!stack.isEmpty()) {
        out.append(stack.takeLast().outer);
    }

    QStringList trimmed;
    for (const QString &segment : std::as_const(out)) {
        const QString value = segment.trimmed();
        if (!value.isEmpty()) {
            trimmed.append(value);
        }
    }
    return trimmed;
}

struct Redirect {
    QString target;
    bool writes = false;
};

/** Every file one command reads from or writes to through the shell. */
QList<Redirect> redirectsOf(const QString &segment)
{
    QList<Redirect> out;
    QChar quote;
    const qsizetype n = segment.size();
    for (qsizetype i = 0; i < n; ++i) {
        const QChar c = segment.at(i);
        if (!quote.isNull()) {
            if (c == quote) {
                quote = QChar();
            } else if (c == u'\\' && quote == u'"') {
                ++i;
            }
            continue;
        }
        if (c == u'\\') {
            ++i;
            continue;
        }
        if (c == u'\'' || c == u'"') {
            quote = c;
            continue;
        }
        if (c != u'>' && c != u'<') {
            continue;
        }

        bool writes = c == u'>';
        if (c == u'<' && i + 1 < n && segment.at(i + 1) == u'<') {
            // A here-document or here-string: what follows is text, not a file.
            while (i + 1 < n && segment.at(i + 1) == u'<') {
                ++i;
            }
            continue;
        }
        bool duplicate = false;
        if (i + 1 < n) {
            const QChar after = segment.at(i + 1);
            if (c == u'<' && after == u'>') {
                writes = true;
                ++i;
            } else if (c == u'>' && (after == u'>' || after == u'|')) {
                ++i;
            } else if (after == u'&') {
                duplicate = true; // >&2, <&0 - unless a file name follows
                ++i;
            }
        }
        ++i;
        while (i < n && segment.at(i).isSpace()) {
            ++i;
        }
        QString target;
        QChar targetQuote;
        for (; i < n; ++i) {
            const QChar t = segment.at(i);
            if (!targetQuote.isNull()) {
                if (t == targetQuote) {
                    targetQuote = QChar();
                } else {
                    target.append(t);
                }
                continue;
            }
            if (t == u'\'' || t == u'"') {
                targetQuote = t;
                continue;
            }
            if (t.isSpace() || t == u'<' || t == u'>' || t == u'&' || t == u'|' || t == u';') {
                --i;
                break;
            }
            target.append(t);
        }
        static const QRegularExpression descriptor(u"^(\\d+|-)$"_s);
        if (target.isEmpty() || (duplicate && descriptor.match(target).hasMatch())) {
            continue;
        }
        static const QStringList streams = {u"/dev/null"_s, u"/dev/stdout"_s, u"/dev/stderr"_s, u"/dev/stdin"_s,
                                            u"/dev/tty"_s};
        if (streams.contains(target)) {
            continue;
        }
        out.append({target, writes});
    }
    return out;
}

/** What the shell would make of a path: ~ and $HOME expanded. */
QString expandPath(QString word)
{
    const QString home = QDir::homePath();
    if (word == u"~"_s || word.startsWith(u"~/"_s)) {
        word = home + word.mid(1);
    }
    word.replace(u"${HOME}"_s, home);
    word.replace(u"$HOME"_s, home);
    return word;
}

/** The secret places in the user's own home, which the user's own tools can read. */
QStringList homeSecrets()
{
    QStringList out;
    const QString home = QDir::homePath();
    for (const QString &tail : secretHomeTails()) {
        out.append(home + tail);
    }
    return out;
}

/** Where a command line's arguments lead, as far as secrets go. */
struct Reach {
    /** A secret path named outright, or through a glob that stays inside one. */
    QString secret;
    /** A directory above a secret, which a recursive reader would walk into. */
    bool above = false;
};

Reach reachOf(const QStringList &args)
{
    Reach reach;
    const QString home = QDir::homePath();
    const QString cwd = QDir::currentPath();
    const QStringList secrets = homeSecrets();
    const auto isAbove = [&secrets](const QString &absolute) {
        return absolute == u"/"_s || std::any_of(secrets.cbegin(), secrets.cend(), [&absolute](const QString &s) {
                   return s.startsWith(absolute + u'/');
               });
    };

    for (const QString &arg : args) {
        QStringList candidates{arg};
        const qsizetype eq = arg.indexOf(u'=');
        if (arg.startsWith(u'-') && eq > 0) {
            candidates.append(arg.mid(eq + 1)); // --file=~/.ssh/id_rsa
        }
        for (const QString &candidate : std::as_const(candidates)) {
            QString path = expandPath(candidate);
            if (!path.contains(u'/') && !path.startsWith(u'.')) {
                continue;
            }
            // For a glob, only the part before it is known; anything under
            // that could be matched.
            const qsizetype glob = path.indexOf(QRegularExpression(u"[*?\\[]"_s));
            if (glob >= 0) {
                path = path.left(path.lastIndexOf(u'/', glob) + 1);
                if (path.isEmpty()) {
                    path = u"."_s;
                }
            }
            // A relative path depends on a directory this cannot know for
            // sure, so it is checked from both likely ones.
            const QStringList bases = QDir::isAbsolutePath(path) ? QStringList{QString()} : QStringList{cwd, home};
            for (const QString &base : bases) {
                const QString absolute = QDir::cleanPath(base.isEmpty() ? path : base + u'/' + path);
                if (isSecretPath(absolute)) {
                    reach.secret = absolute;
                    return reach;
                }
                reach.above = reach.above || isAbove(absolute);
            }
        }
    }
    return reach;
}

/** Programs that only look at names and sizes, never inside the files. */
bool metadataOnly(const QString &program)
{
    static const QStringList list = {u"basename"_s, u"cd"_s, u"df"_s, u"dirname"_s, u"du"_s, u"file"_s,
                                     u"find"_s, u"ls"_s, u"lsattr"_s, u"readlink"_s, u"realpath"_s,
                                     u"stat"_s, u"test"_s, u"tree"_s, u"wc"_s, u"["_s};
    return list.contains(program);
}
}

PermissionBroker::PermissionBroker(Config *config, QObject *parent)
    : QObject(parent)
    , m_config(config)
{
}

QString PermissionBroker::tierTitle(AiRisk risk)
{
    switch (risk) {
    case AiRisk::Safe:
        return tr("Only reads something");
    case AiRisk::User:
        return tr("Changes your files or your settings");
    case AiRisk::Admin:
        return tr("Needs administrator rights");
    case AiRisk::Forbidden:
        return tr("Not allowed");
    }
    return {};
}

bool PermissionBroker::tierEnabled(AiRisk risk) const
{
    const QString mode = m_config->value(u"ai.permissions.mode"_s, u"guarded"_s).toString();
    switch (risk) {
    case AiRisk::Safe:
        return true;
    case AiRisk::User:
        return mode != u"readonly"_s;
    case AiRisk::Admin:
        return mode != u"readonly"_s && m_config->value(u"ai.permissions.allowRoot"_s, true).toBool();
    case AiRisk::Forbidden:
        return false;
    }
    return false;
}

bool PermissionBroker::isPreApproved(const AiVerdict &verdict) const
{
    if (verdict.risk == AiRisk::Forbidden || !tierEnabled(verdict.risk)) {
        return false;
    }
    if (verdict.risk == AiRisk::Safe) {
        return true;
    }
    // Told once to get on with it. Root is included deliberately: the dialog
    // that actually guards it belongs to the desktop, it is still shown, and
    // asking twice for the same thing only teaches people to stop reading.
    if (m_blanket) {
        return true;
    }
    // Otherwise root is never remembered. A polkit prompt is the point, not an
    // obstacle.
    if (verdict.risk == AiRisk::Admin) {
        return false;
    }
    if (m_config->value(u"ai.permissions.mode"_s, u"guarded"_s).toString() == u"trusted"_s) {
        return true;
    }
    return !verdict.grantKey.isEmpty() && m_sessionGrants.contains(verdict.grantKey);
}

void PermissionBroker::grantForSession(const QString &grantKey)
{
    if (!grantKey.isEmpty()) {
        m_sessionGrants.insert(grantKey);
    }
}

void PermissionBroker::grantEverythingForSession()
{
    m_blanket = true;
}

void PermissionBroker::revokeAll()
{
    m_sessionGrants.clear();
    m_blanket = false;
}

AiVerdict PermissionBroker::classifyPath(const QString &path, bool forWriting) const
{
    AiVerdict verdict;
    const QString absolute = QFileInfo(QDir::cleanPath(path.startsWith(u'~')
                                                           ? QDir::homePath() + path.mid(1)
                                                           : path))
                                 .absoluteFilePath();
    verdict.detail = absolute;

    if (isSecretPath(absolute)) {
        verdict.risk = AiRisk::Forbidden;
        verdict.refusal = tr("%1 holds credentials. Atoll never opens it for the assistant.")
                              .arg(absolute);
        return verdict;
    }

    const QString home = QDir::homePath();
    const bool inHome = absolute == home || absolute.startsWith(home + u'/');

    if (!forWriting) {
        // Reading anything the user could open themselves is not an event.
        verdict.risk = AiRisk::Safe;
        verdict.summary = tr("Read %1").arg(QFileInfo(absolute).fileName());
        verdict.grantKey = u"read"_s;
        return verdict;
    }

    // The scratch directories belong to the user as much as $HOME does, and
    // the Admin tier would run the write as root and leave a file there the
    // user cannot touch.
    const QString runtime = QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);
    const auto under = [&absolute](const QString &prefix) {
        return !prefix.isEmpty() && (absolute == prefix || absolute.startsWith(prefix + u'/'));
    };
    const bool scratch = under(u"/tmp"_s) || under(u"/var/tmp"_s) || under(runtime);

    verdict.risk = inHome || scratch ? AiRisk::User : AiRisk::Admin;
    // The name in the headline, the whole path in the detail below it: the
    // headline has to survive being one line on a pill.
    verdict.summary = tr("Write %1").arg(QFileInfo(absolute).fileName());
    verdict.grantKey = inHome ? u"write:home"_s : scratch ? u"write:scratch"_s : u"write:system"_s;
    return verdict;
}

AiVerdict PermissionBroker::classifyCommand(const QString &command) const
{
    AiVerdict verdict;
    verdict.detail = command;
    verdict.risk = AiRisk::Safe;

    const QString flat = command.simplified();

    // The island's own screenshot verb, which is how the assistant answers a
    // question about what is on the screen. It is worth naming: the command
    // line says nothing about what is really being asked for, and this is the
    // one the user most needs to recognise before they say yes.
    static const QRegularExpression screenshot(u"^atollctl screenshot( [A-Za-z0-9_.:-]+)?$"_s);
    const QRegularExpressionMatch shot = screenshot.match(flat);
    if (shot.hasMatch()) {
        const QString output = shot.captured(1).trimmed();
        verdict.risk = AiRisk::User;
        verdict.summary = tr("Look at your screen");
        verdict.detail = output.isEmpty() || output == u"all"_s
            ? tr("One still picture of the current screen is sent to the assistant.")
            : tr("One still picture of %1 is sent to the assistant.").arg(output);
        verdict.grantKey = u"screenshot"_s;
        return verdict;
    }

    // The island's own way of asking the user something. Nothing on the
    // machine is touched and the user answers it themselves, so stopping them
    // first to ask whether they may be asked would be absurd.
    static const QRegularExpression choose(u"^atollctl choose\\b"_s);
    if (choose.match(flat).hasMatch()) {
        verdict.risk = AiRisk::Safe;
        verdict.summary = tr("Ask you a question");
        verdict.detail = tr("Buttons on the island. Nothing on this machine changes.");
        verdict.grantKey = u"chatter"_s;
        return verdict;
    }

    // A handful of shapes are refused before anything is parsed, because their
    // damage is not proportional to how convincing the explanation was.
    static const QList<QRegularExpression> forbidden = {
        QRegularExpression(u"\\brm\\s+(-[a-zA-Z]*\\s+)*(-[a-zA-Z]*[rR][a-zA-Z]*)\\s+(-[a-zA-Z]+\\s+)*/\\s*$"_s),
        QRegularExpression(u"\\brm\\b[^|;]*\\s--no-preserve-root\\b"_s),
        QRegularExpression(u"\\bdd\\b[^|;]*\\bof=/dev/(sd|nvme|vd|hd|mmcblk)"_s),
        QRegularExpression(u">\\s*/dev/(sd|nvme|vd|hd|mmcblk)"_s),
        QRegularExpression(u":\\(\\)\\s*\\{.*\\|.*&.*\\}"_s),
        QRegularExpression(u"\\bchmod\\b\\s+(-[a-zA-Z]+\\s+)*777\\s+/\\s*$"_s),
        // Fetching a script and running it unread is how a machine gets owned,
        // and it hides everything the rules below would otherwise have caught.
        QRegularExpression(u"\\b(curl|wget)\\b[^|]*\\|\\s*(sudo\\s+)?(ba|z|k|da)?sh\\b"_s),
    };
    for (const QRegularExpression &pattern : forbidden) {
        if (pattern.match(flat).hasMatch()) {
            verdict.risk = AiRisk::Forbidden;
            verdict.refusal = tr("That command destroys data or runs unread code. Atoll will not run it.");
            return verdict;
        }
    }

    const QStringList segments = segmentsOf(command);
    QStringList programs;

    const auto refuseSecret = [&verdict](const QString &path) {
        verdict.risk = AiRisk::Forbidden;
        verdict.refusal = tr("%1 holds credentials. Atoll never opens it for the assistant.").arg(path);
    };

    for (const QString &segment : segments) {
        const CommandWords words = wordsOf(segment);
        const QString &program = words.program;
        const QStringList &args = words.args;

        // Where a command reads from and writes to, whatever the program:
        // `echo` is harmless, `echo >> ~/.bashrc` is not.
        for (const Redirect &redirect : redirectsOf(segment)) {
            const AiVerdict target = classifyPath(expandPath(redirect.target), redirect.writes);
            if (target.risk == AiRisk::Forbidden) {
                refuseSecret(target.detail);
                return verdict;
            }
            verdict.risk = maxRisk(verdict.risk, target.risk);
        }

        // The secrets read_file refuses stay refused through a shell: `cat
        // ~/.ssh/id_ed25519` would otherwise hand the key to the model.
        const Reach reach = reachOf(args);
        if (!reach.secret.isEmpty()) {
            refuseSecret(reach.secret);
            return verdict;
        }

        if (program.isEmpty()) {
            continue;
        }
        programs.append(program);

        if (isForbiddenProgram(program)) {
            verdict.risk = AiRisk::Forbidden;
            verdict.refusal = tr("`%1` can destroy the system or its accounts.").arg(program);
            return verdict;
        }

        if (!std::all_of(words.assignments.cbegin(), words.assignments.cend(), harmlessAssignment)) {
            verdict.risk = maxRisk(verdict.risk, AiRisk::User);
        }

        // `grep -r token ~` walks straight into ~/.ssh.
        if (reach.above && !metadataOnly(program)) {
            verdict.risk = maxRisk(verdict.risk, AiRisk::User);
        }

        // Explicit escalation, or a program that only exists as root.
        if (program == u"sudo"_s || program == u"pkexec"_s || program == u"doas"_s
            || program == u"su"_s || program == u"run0"_s || isAdminProgram(program)) {
            verdict.risk = AiRisk::Admin;
            continue;
        }

        if (readOnlyCommands().contains(program)) {
            if (!readerHarmless(program, args)) {
                verdict.risk = maxRisk(verdict.risk, AiRisk::User);
            }
            continue;
        }

        if (const ConditionalRead *entry = conditionalRead(program)) {
            if (!entry->harmless(args)) {
                // systemctl --user restart is the user's own session; the same
                // verb without --user reaches into the machine.
                const bool session = entry->userSession || args.contains(u"--user"_s);
                verdict.risk = maxRisk(verdict.risk, session ? AiRisk::User : AiRisk::Admin);
            }
            continue;
        }

        // Anything unrecognised is assumed to change the session.
        verdict.risk = maxRisk(verdict.risk, AiRisk::User);
    }

    if (programs.isEmpty()) {
        verdict.risk = AiRisk::User;
    }

    verdict.summary = flat.length() > 90 ? flat.left(87) + u"…"_s : flat;
    switch (verdict.risk) {
    case AiRisk::Admin:
        verdict.grantKey = u"command:admin"_s;
        break;
    case AiRisk::User:
        verdict.grantKey = u"command:"_s + (programs.isEmpty() ? u"shell"_s : programs.first());
        break;
    default:
        verdict.grantKey = u"command:read"_s;
        break;
    }
    return verdict;
}

AiVerdict PermissionBroker::classify(const AiToolCall &call) const
{
    AiVerdict verdict;

    if (call.name == u"run_command"_s) {
        verdict = classifyCommand(call.input.value(u"command"_s).toString());
        const QString purpose = call.input.value(u"purpose"_s).toString();
        if (!purpose.isEmpty() && verdict.risk != AiRisk::Forbidden) {
            verdict.summary = purpose;
        }
        return verdict;
    }

    if (call.name == u"read_file"_s || call.name == u"list_directory"_s) {
        verdict = classifyPath(call.input.value(u"path"_s).toString(), false);
        if (call.name == u"list_directory"_s && verdict.risk != AiRisk::Forbidden) {
            verdict.summary = tr("List %1").arg(verdict.detail);
        }
        return verdict;
    }

    if (call.name == u"write_file"_s) {
        verdict = classifyPath(call.input.value(u"path"_s).toString(), true);
        return verdict;
    }

    if (call.name == u"install_packages"_s) {
        const QStringList packages = call.input.value(u"packages"_s).toStringList();
        verdict.risk = AiRisk::Admin;
        verdict.summary = tr("Install %1").arg(packages.join(u", "_s));
        verdict.detail = tr("Package manager, as root: %1").arg(packages.join(u' '));
        verdict.grantKey = u"packages"_s;
        if (packages.isEmpty()) {
            verdict.risk = AiRisk::Forbidden;
            verdict.refusal = tr("No package was named.");
        }
        return verdict;
    }

    if (call.name == u"system_update"_s) {
        verdict.risk = AiRisk::Admin;
        verdict.summary = tr("Update the whole system");
        verdict.detail = tr("Refresh the package databases and upgrade every installed package.");
        verdict.grantKey = u"update"_s;
        return verdict;
    }

    if (call.name == u"set_wallpaper"_s) {
        verdict.risk = AiRisk::User;
        verdict.summary = tr("Change the wallpaper");
        verdict.detail = call.input.value(u"path"_s).toString();
        verdict.grantKey = u"wallpaper"_s;
        return verdict;
    }

    if (call.name == u"plasma_setting"_s) {
        verdict.risk = AiRisk::User;
        verdict.summary = tr("Change a Plasma setting");
        verdict.detail = u"%1 → [%2] %3 = %4"_s.arg(call.input.value(u"file"_s).toString(),
                                                    call.input.value(u"group"_s).toString(),
                                                    call.input.value(u"key"_s).toString(),
                                                    call.input.value(u"value"_s).toString());
        verdict.grantKey = u"plasma"_s;
        return verdict;
    }

    if (call.name == u"launch_app"_s) {
        verdict.risk = AiRisk::User;
        verdict.summary = tr("Open %1").arg(call.input.value(u"target"_s).toString());
        verdict.detail = call.input.value(u"target"_s).toString();
        verdict.grantKey = u"launch"_s;
        return verdict;
    }

    if (call.name == u"take_screenshot"_s) {
        const QString screen = call.input.value(u"screen"_s).toString();
        verdict.risk = AiRisk::User;
        verdict.summary = tr("Look at your screen");
        verdict.detail = screen.isEmpty() || screen == u"all"_s
            ? tr("One still picture of the current screen is sent to the assistant.")
            : tr("One still picture of %1 is sent to the assistant.").arg(screen);
        verdict.grantKey = u"screenshot"_s;
        return verdict;
    }

    // The client's own web tools. Both are the service reading a public page
    // on the user's behalf - nothing on this machine changes, and nothing the
    // user could not have opened in a browser is reached - so neither is worth
    // stopping a person for. The address still shows in the detail line.
    if (call.name == u"web_search"_s) {
        verdict.risk = AiRisk::Safe;
        verdict.summary = tr("Search the web for %1").arg(call.input.value(u"query"_s).toString());
        verdict.detail = call.input.value(u"query"_s).toString();
        verdict.grantKey = u"web"_s;
        return verdict;
    }

    if (call.name == u"fetch_url"_s) {
        verdict.risk = AiRisk::Safe;
        verdict.summary = tr("Read a page from the web");
        verdict.detail = call.input.value(u"url"_s).toString();
        verdict.grantKey = u"web"_s;
        return verdict;
    }

    // The assistant putting a question to the user is the one tool whose whole
    // point is that the user answers it. Asking permission to ask would be one
    // prompt too many.
    if (call.name == u"ask_user"_s) {
        verdict.risk = AiRisk::Safe;
        verdict.summary = call.input.value(u"question"_s).toString();
        verdict.detail = call.input.value(u"options"_s).toStringList().join(u" / "_s);
        verdict.grantKey = u"chatter"_s;
        return verdict;
    }

    if (call.name == u"notify"_s || call.name == u"remember"_s) {
        verdict.risk = AiRisk::Safe;
        verdict.summary = call.name == u"notify"_s ? tr("Show a message") : tr("Remember a preference");
        verdict.grantKey = u"chatter"_s;
        return verdict;
    }

    verdict.risk = AiRisk::User;
    verdict.summary = call.name;
    verdict.detail = call.name;
    verdict.grantKey = u"tool:"_s + call.name;
    return verdict;
}
