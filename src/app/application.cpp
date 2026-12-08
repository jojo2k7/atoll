/*
 * SPDX-FileCopyrightText: 2026 The Atoll contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "application.h"

#include "activity/downloadwatcher.h"
#include "activity/healthmonitor.h"
#include "activity/jobmonitor.h"
#include "activity/meetingwatcher.h"
#include "activity/screenshotwatcher.h"
#include "ai/aiservice.h"
#include "calendar/calendarservice.h"
#include "config/config.h"
#include "dbus/dbusmonitor.h"
#include "dbus/mprismanager.h"
#include "dbus/mprisplayer.h"
#include "dbus/notificationmodel.h"
#include "dbus/notificationmonitor.h"
#include "dbus/notificationserver.h"
#include "dbus/osdmonitor.h"
#include "input/shortcutservice.h"
#include "ipc/ipcservice.h"
#include "media/lyricsservice.h"
#include "office/officeservice.h"
#include "share/shareservice.h"
#include "shellwindow.h"
#include "system/battery.h"
#include "system/bluetooth.h"
#include "system/wifi.h"
#include "system/clock.h"
#include "system/lamps.h"
#include "system/lockkeys.h"
#include "system/lockmonitor.h"
#include "system/visualizer.h"

#include <QClipboard>
#include <QColor>
#include <QCoreApplication>
#include <QDir>
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusArgument>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDesktopServices>
#include <QGuiApplication>
#include <QProcess>
#include <QProcessEnvironment>
#include <QQmlEngine>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QTimer>
#include <QUrl>

using namespace Qt::StringLiterals;

namespace
{
Application *s_instance = nullptr;
}

Application *Application::instance()
{
    return s_instance;
}

Application *Application::create(QQmlEngine *engine, QJSEngine *scriptEngine)
{
    Q_UNUSED(engine)
    Q_UNUSED(scriptEngine)
    Q_ASSERT(s_instance);
    QQmlEngine::setObjectOwnership(s_instance, QQmlEngine::CppOwnership);
    return s_instance;
}

Application::Application(QObject *parent)
    : QObject(parent)
{
    Q_ASSERT_X(!s_instance, "Application", "Atoll expects exactly one Application");
    s_instance = this;

    m_config = new Config(this);
    m_config->ensureUserFile();

    m_shell = new ShellWindow(m_config, this);
    m_osd = new OsdMonitor(m_config, this);
    m_notificationMonitor = new NotificationMonitor(m_config, this);
    m_activator = new AppActivator(this);
    m_notifications = new NotificationModel(m_config, m_activator, this);
    m_media = new MprisManager(m_config, this);
    m_audio = new AudioOutputs(m_config, this);
    m_audio->start();
    connect(m_audio, &AudioOutputs::pauseRequested, this, [this] {
        if (m_media->active() && m_media->active()->playing()) m_media->active()->pause();
    });
    m_battery = new Battery(this);
    m_bluetooth = new BluetoothService(this);
    m_wifi = new WifiService(m_config, this);
    m_clock = new Clock(m_config, this);
    m_visualizer = new Visualizer(m_config, this);
    m_lyrics = new LyricsService(m_config, m_media, this);
    m_lock = new LockMonitor(this);
    m_ipc = new IpcService(this);
    m_share = new ShareService(m_config, this);
    m_ai = new AiService(m_config, this);
    m_calendar = new CalendarService(m_config, this);
    m_privacy = new PrivacyMonitor(m_config, this);
    m_office = new OfficeService(m_config, this);
    m_focus = new FocusService(m_config, this);
    m_shortcuts = new ShortcutService(m_config, this);
    connect(m_lock, &LockMonitor::lockedChanged, this, [this] { m_focus->locked(m_lock->locked()); });
    connect(m_focus, &FocusService::started, this, [this] {
        if (m_config->value("focus.pauseMedia", true).toBool() && m_media->active() && m_media->active()->playing())
            m_media->active()->pause();
    });
    m_notificationServer = new NotificationServer(m_config, this);
    m_notifications->setServer(m_notificationServer);
    m_lamps = new LampService(m_config, m_notifications, m_media, m_privacy, this);

    // Live activities: one list on the island, fed by everything below.
    m_activities = new ActivityModel(this);
    m_phone = new PhoneService(m_config, m_activities, this);
    m_timers = new TimerService(m_config, m_activities, this);
    m_updates = new UpdatesService(m_config, m_activities, this);
    m_jobs = new JobMonitor(m_config, m_activities, this);
    m_screenshots = new ScreenshotWatcher(m_config, m_activities, m_share, m_phone, this);
    m_downloads = new DownloadWatcher(m_config, m_activities, m_share, m_phone, this);
    m_appVolumes = new AppVolumes(this);
    m_quick = new QuickSettings(this);
    // Its own sampler, separate from the office's, so the two never fight
    // over when sampling runs.
    m_stats = new SystemMonitor(this);
    m_health = new HealthMonitor(m_config, m_stats, m_activities, this);
    m_meetings = new MeetingWatcher(m_config, m_calendar, m_activities, this);
    m_clipboard = new ClipboardHistory(this);
    m_voice = new VoiceInput(m_config, this);
    m_listener = new VoiceListener(m_config, m_voice, this);
    m_speech = new Speech(m_config, this);
    connect(m_speech, &Speech::speakingChanged, this, [this] { m_listener->setSpeaking(m_speech->speaking()); });
    m_lockKeys = new LockKeys(this);
    m_ipc->setActivities(m_activities, m_timers);
    m_ipc->setListener(m_listener);

    // The island's own small announcements go through its OSD, like Plasma's.
    connect(m_battery, &Battery::pluggedChanged, this, [this](bool plugged) {
        if (!m_config->value(u"osd.charger"_s, true).toBool()) {
            return;
        }
        m_osd->showEvent(plugged ? u"charging"_s : u"unplugged"_s,
                         plugged ? u"battery-charging"_s : m_battery->iconName(),
                         plugged ? tr("Charging") : tr("On battery"), m_battery->percent());
    });
    connect(m_activities, &ActivityModel::actionTriggered, this,
            [this](const QString &id, const QString &source, const QString &action) {
                if (source == u"color"_s && action == u"rgb"_s) {
                    const QColor color(m_activities->item(id).value(u"swatch"_s).toString());
                    m_clipboard->copy(u"rgb(%1, %2, %3)"_s.arg(color.red()).arg(color.green()).arg(color.blue()));
                    m_activities->finish(id, u"done"_s, tr("Copied"), 1500);
                }
            });
    connect(m_bluetooth, &BluetoothService::deviceConnected, this,
            [this](const QString &name, const QString &icon, int battery) {
                if (!m_config->value(u"osd.bluetoothDevices"_s, true).toBool()) {
                    return;
                }
                const QString glyph = icon.isEmpty() ? u"preferences-system-bluetooth"_s : icon;
                if (battery >= 0) {
                    m_osd->showEvent(u"bluetooth"_s, glyph, name, battery);
                } else {
                    m_osd->showEvent(u"bluetooth"_s, glyph, tr("%1 connected").arg(name));
                }
            });
    connect(m_bluetooth, &BluetoothService::deviceBatteryLow, this,
            [this](const QString &name, const QString &icon, int battery) {
                if (m_config->value(u"osd.bluetoothDevices"_s, true).toBool()) {
                    m_osd->showEvent(u"bluetoothLow"_s, icon.isEmpty() ? u"battery-caution"_s : icon,
                                     tr("%1 battery low").arg(name), battery);
                }
            });
    connect(m_quick, &QuickSettings::announce, this, [this](const QString &kind, const QString &icon,
                                                         const QString &label) {
        if (m_config->value(u"osd.network"_s, true).toBool() || kind == u"powerProfile"_s) {
            m_osd->showEvent(kind, icon, label);
        }
    });
    connect(m_phone, &PhoneService::batteryLow, this, [this](const QString &name, int charge) {
        if (m_config->value(u"phone.lowBattery"_s, true).toBool()) {
            m_osd->showEvent(u"bluetoothLow"_s, u"smartphone"_s, tr("%1 battery low").arg(name), charge);
        }
    });
    connect(m_lockKeys, &LockKeys::capsLockChanged, this, [this](bool on) {
        if (m_config->value(u"osd.capsLock"_s, true).toBool()) {
            m_osd->showEvent(u"capsLock"_s, on ? u"input-caps-on"_s : u"input-caps-off"_s,
                             on ? tr("Caps Lock on") : tr("Caps Lock off"));
        }
    });
    connect(m_lockKeys, &LockKeys::numLockChanged, this, [this](bool on) {
        if (m_config->value(u"osd.numLock"_s, false).toBool()) {
            m_osd->showEvent(u"numLock"_s, on ? u"input-num-on"_s : u"input-num-off"_s,
                             on ? tr("Num Lock on") : tr("Num Lock off"));
        }
    });

    connect(m_notificationMonitor, &NotificationMonitor::posted, m_notifications, &NotificationModel::onPosted);
    // As the daemon, notifications come straight to us; the parser is shared
    // with the mirror so both paths produce the same thing.
    connect(m_notificationServer, &NotificationServer::notified, m_notificationMonitor, &NotificationMonitor::ingest);
    connect(m_notificationServer, &NotificationServer::closedByApp, m_notifications, [this](quint32 id) {
        m_notifications->onClosed(id, NotificationServer::ClosedByCall);
    });
    connect(m_notificationMonitor, &NotificationMonitor::idAssigned, m_notifications, &NotificationModel::onIdAssigned);
    connect(m_notificationMonitor, &NotificationMonitor::closed, m_notifications, &NotificationModel::onClosed);

    connect(m_ipc, &IpcService::textRequested, m_osd, &OsdMonitor::showText);
    connect(m_ipc, &IpcService::progressRequested, m_osd, &OsdMonitor::showProgress);
    connect(m_ipc, &IpcService::reloadRequested, m_config, &Config::reload);
    connect(m_ipc, &IpcService::settingsRequested, this, [this] {
        openSettings();
    });
    connect(m_ipc, &IpcService::shareRequested, m_share, &ShareService::offerPaths);
    connect(m_ipc, &IpcService::officeRequested, m_office, &OfficeService::toggle);
    connect(m_ipc, &IpcService::askRequested, m_ai, &AiService::ask);
    connect(m_ipc, &IpcService::assistantRequested, m_ai, &AiService::engage);
    // The gate the command-line client is started with reaches the island
    // here: a tool call comes in, a verdict goes back out, and in between a
    // person is asked exactly as they would be for any other backend.
    connect(m_ipc, &IpcService::toolReviewRequested, m_ai, &AiService::reviewToolCall);
    connect(m_ai, &AiService::toolReviewAnswered, m_ipc, &IpcService::answerToolReview);
    // `atollctl screenshot` - which is how the assistant looks at the screen
    // rather than asking the user to describe it - arrives the same way.
    connect(m_ipc, &IpcService::screenCaptureRequested, m_ai, &AiService::captureScreenFor);
    connect(m_ai, &AiService::screenCaptureAnswered, m_ipc, &IpcService::answerScreenCapture);
    // `atollctl choose` - the client's only way of putting a question where the
    // user can actually answer it, which is on the island as buttons.
    connect(m_ipc, &IpcService::userChoiceRequested, m_ai, &AiService::askUserFor);
    connect(m_ai, &AiService::userChoiceAnswered, m_ipc, &IpcService::answerUserChoice);

    // Whatever the assistant wants to say when nobody is looking at it goes
    // out through the island's own OSD, not through a desktop notification.
    connect(m_ai, &AiService::messageRequested, this, [this](const QString &summary, const QString &body) {
        m_osd->showText(u"dialog-information"_s, body.isEmpty() ? summary : summary + u" — "_s + body);
    });

    // The spectrum only runs while something is actually playing.
    const auto syncVisualizer = [this] {
        MprisPlayer *player = m_media->active();
        m_visualizer->setActive(player && player->playing());
    };
    connect(m_media, &MprisManager::activeChanged, this, syncVisualizer);
}

Application::~Application()
{
    s_instance = nullptr;
}

QString Application::version() const
{
    return QStringLiteral(ATOLL_VERSION);
}

QString Application::userName() const
{
    const QString name = qEnvironmentVariable("USER");
    return name.isEmpty() ? QDir::home().dirName() : name;
}

QString Application::settingsPage() const
{
    return qEnvironmentVariable("ATOLL_SETTINGS_PAGE");
}

bool Application::debugSurface() const
{
    return qEnvironmentVariableIntValue("ATOLL_DEBUG_SURFACE") > 0;
}

bool Application::debugState() const
{
    return qEnvironmentVariableIntValue("ATOLL_DEBUG_STATE") > 0;
}

void Application::start()
{
    m_focus->activate();
    QStringList rules = OsdMonitor::matchRules();
    rules += NotificationMonitor::matchRules(m_config->value(u"notifications.trackIds"_s, true).toBool());
    rules += JobMonitor::matchRules();

    m_monitor = new DBusMonitor(this);
    connect(m_monitor, &DBusMonitor::messageReceived, this, &Application::onBusMessage);
    connect(m_monitor, &DBusMonitor::failed, this, [this](const QString &reason) {
        m_busTapActive = false;
        m_busError = reason;
        qWarning("atoll: cannot observe the session bus (%s). OSD and notification "
                 "mirroring are disabled; media control still works.",
                 qUtf8Printable(reason));
        Q_EMIT busTapChanged();
    });

    if (m_monitor->start(rules)) {
        m_busTapActive = true;
        Q_EMIT busTapChanged();
    }

    m_ipc->registerOnBus();
    m_office->start();
    // Like discovery below: two processes binding the same keys would fight
    // over them, and only the island can act on them.
    m_shortcuts->start();

    // Become the notification daemon if nobody else is (see notifications.server).
    m_notificationServer->start();
    m_lamps->start();

    // Discovery only starts once the island is really up: a settings window
    // has no business announcing itself to the network.
    m_share->start();

    // Same for anything that watches or polls on the island's behalf.
    m_updates->start();
    m_screenshots->start();
    m_meetings->start();
    m_downloads->start();
    m_timers->startReminders();
    m_phone->start();
    m_quick->start();
    m_health->start();

    // Hands-free stays quiet while the screen is locked (by default) and while
    // anything else has the microphone - a call should not be listened in on.
    auto lockPause = [this] {
        m_listener->setPaused(u"locked"_s,
                              m_lock->locked() && m_config->value(u"voice.pauseWhenLocked"_s, true).toBool());
    };
    auto micPause = [this] {
        bool other = false;
        for (const QString &user : m_privacy->microphoneUsers()) {
            other = other || !user.startsWith(u"Atoll"_s);
        }
        m_listener->setPaused(u"microphone"_s, other && m_config->value(u"voice.pauseInCalls"_s, true).toBool());
    };
    connect(m_lock, &LockMonitor::lockedChanged, this, lockPause);
    connect(m_privacy, &PrivacyMonitor::microphoneChanged, this, micPause);
    connect(m_config, &Config::changed, this, [lockPause, micPause] {
        lockPause();
        micPause();
    });
    lockPause();
    micPause();
    m_listener->start();
}

void Application::onBusMessage(const DBusMessageInfo &message)
{
    if (m_osd->handleMessage(message) || m_jobs->handleMessage(message)) {
        return;
    }
    // While we are the daemon the tap would only show us our own traffic twice.
    if (m_notificationServer->isActive()) {
        return;
    }
    m_notificationMonitor->handleMessage(message);
}

QString Application::notificationDaemon() const
{
    auto bus = QDBusConnection::sessionBus();
    if (!bus.isConnected() || !bus.interface()) {
        return {};
    }
    // Asking the owner rather than the bus: an activatable name with nobody
    // behind it would otherwise be started (or hang) just to answer this.
    if (!bus.interface()->isServiceRegistered(u"org.freedesktop.Notifications"_s)) {
        return {};
    }
    auto message = QDBusMessage::createMethodCall(u"org.freedesktop.Notifications"_s,
                                                  u"/org/freedesktop/Notifications"_s,
                                                  u"org.freedesktop.Notifications"_s,
                                                  u"GetServerInformation"_s);
    const QDBusMessage reply = bus.call(message, QDBus::Block, 800);
    if (reply.type() != QDBusMessage::ReplyMessage || reply.arguments().isEmpty()) {
        return u"?"_s;
    }
    return reply.arguments().first().toString();
}

void Application::adjustVolume(int deltaPercent)
{
    const QString wpctl = QStandardPaths::findExecutable(u"wpctl"_s);
    if (!wpctl.isEmpty()) {
        const QString step = u"%1%%2"_s.arg(qAbs(deltaPercent)).arg(deltaPercent >= 0 ? u'+' : u'-');
        auto *process = new QProcess(this);
        connect(process, &QProcess::finished, this, [this, process] {
            process->deleteLater();
            reportVolume();
        });
        process->start(wpctl, {u"set-volume"_s, u"-l"_s, u"1.0"_s, u"@DEFAULT_AUDIO_SINK@"_s, step});
        return;
    }

    const QString pactl = QStandardPaths::findExecutable(u"pactl"_s);
    if (pactl.isEmpty()) {
        return;
    }
    const QString step = u"%1%2%"_s.arg(deltaPercent >= 0 ? u'+' : u'-').arg(qAbs(deltaPercent));
    auto *process = new QProcess(this);
    connect(process, &QProcess::finished, this, [this, process] {
        process->deleteLater();
        reportVolume();
    });
    process->start(pactl, {u"set-sink-volume"_s, u"@DEFAULT_SINK@"_s, step});
}

void Application::toggleMute()
{
    const QString wpctl = QStandardPaths::findExecutable(u"wpctl"_s);
    if (!wpctl.isEmpty()) {
        auto *process = new QProcess(this);
        connect(process, &QProcess::finished, this, [this, process] {
            process->deleteLater();
            reportVolume();
        });
        process->start(wpctl, {u"set-mute"_s, u"@DEFAULT_AUDIO_SINK@"_s, u"toggle"_s});
        return;
    }
    const QString pactl = QStandardPaths::findExecutable(u"pactl"_s);
    if (!pactl.isEmpty()) {
        QProcess::startDetached(pactl, {u"set-sink-mute"_s, u"@DEFAULT_SINK@"_s, u"toggle"_s});
    }
}

void Application::reportVolume()
{
    // Plasma only raises its OSD for changes it made itself, so when the island
    // drives the volume it also reports the result.
    const QString wpctl = QStandardPaths::findExecutable(u"wpctl"_s);
    if (wpctl.isEmpty()) {
        return;
    }
    auto *process = new QProcess(this);
    connect(process, &QProcess::finished, this, [this, process] {
        process->deleteLater();
        const QString output = QString::fromUtf8(process->readAllStandardOutput());
        // "Volume: 0.42" or "Volume: 0.42 [MUTED]"
        static const QRegularExpression pattern(u"Volume:\\s*([0-9.]+)"_s);
        const auto match = pattern.match(output);
        if (!match.hasMatch()) {
            return;
        }
        const bool muted = output.contains(u"MUTED"_s);
        const int percent = muted ? 0 : qRound(match.captured(1).toDouble() * 100.0);
        m_osd->showProgress(percent <= 0 ? u"audio-volume-muted"_s
                                         : (percent < 34 ? u"audio-volume-low"_s
                                                         : (percent < 67 ? u"audio-volume-medium"_s
                                                                         : u"audio-volume-high"_s)),
                            percent,
                            muted ? tr("Muted") : tr("Volume"));
    });
    process->start(wpctl, {u"get-volume"_s, u"@DEFAULT_AUDIO_SINK@"_s});
}

void Application::openUrl(const QString &url)
{
    QDesktopServices::openUrl(QUrl(url));
}

void Application::copyText(const QString &text)
{
    if (auto *clipboard = QGuiApplication::clipboard()) {
        clipboard->setText(text);
    }
}

bool Application::islandRunning() const
{
    auto bus = QDBusConnection::sessionBus();
    return bus.isConnected() && bus.interface() && bus.interface()->isServiceRegistered(u"org.atoll.Atoll"_s);
}

void Application::startIsland()
{
    const QString binary = QCoreApplication::applicationFilePath();

    // If the island is supervised by the bundled user service, go through
    // systemd: starting it by hand from here would leave it parented to
    // whatever launched the settings window, outside its own unit.
    const QString systemctl = QStandardPaths::findExecutable(u"systemctl"_s);
    if (!systemctl.isEmpty()) {
        QProcess probe;
        probe.start(systemctl, {u"--user"_s, u"is-enabled"_s, u"atoll.service"_s});
        if (probe.waitForFinished(2000) && probe.exitStatus() == QProcess::NormalExit && probe.exitCode() == 0) {
            QProcess::startDetached(systemctl, {u"--user"_s, u"restart"_s, u"atoll.service"_s});
            return;
        }
    }

    if (!islandRunning()) {
        QProcess::startDetached(binary, {});
        return;
    }

    // Restart: the running island refuses to be started twice, so it has to go
    // away first. The delay is for the bus name to be released.
    auto message = QDBusMessage::createMethodCall(u"org.atoll.Atoll"_s, u"/Atoll"_s, u"org.atoll.Atoll"_s, u"quit"_s);
    QDBusConnection::sessionBus().call(message, QDBus::NoBlock);
    QTimer::singleShot(600, this, [binary] {
        QProcess::startDetached(binary, {});
    });
}

void Application::openSettings(const QString &page)
{
    // A second process, because layer-shell is a process-wide decision and the
    // settings page wants an ordinary, movable, resizable window. If one is
    // already up it claims the settings bus name and raises itself instead.
    //
    // Asking for layer-shell is done by setting an environment variable, which
    // a child process inherits - so the settings window would come up as a
    // layer surface of its own unless that variable is taken away here.
    QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
    environment.remove(u"QT_WAYLAND_SHELL_INTEGRATION"_s);

    auto *process = new QProcess(this);
    process->setProgram(QCoreApplication::applicationFilePath());
    process->setArguments({u"--settings"_s});
    // Which page to land on travels in the environment rather than on the
    // command line, so that raising an already open window and starting a new
    // one do not need two different mechanisms.
    if (!page.isEmpty()) {
        environment.insert(u"ATOLL_SETTINGS_PAGE"_s, page);
    }
    process->setProcessEnvironment(environment);
    process->startDetached();
    process->deleteLater();
}

void Application::pickColor()
{
    auto call = QDBusMessage::createMethodCall(u"org.kde.KWin"_s, u"/ColorPicker"_s, u"org.kde.kwin.ColorPicker"_s,
                                               u"pick"_s);
    // KWin waits for a click, so the answer takes as long as the user does.
    auto *watcher = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(call, 120'000), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this](QDBusPendingCallWatcher *self) {
        self->deleteLater();
        const QDBusMessage reply = self->reply();
        if (reply.type() != QDBusMessage::ReplyMessage || reply.arguments().isEmpty()) {
            // Escape cancels the pick; anything else is worth a word.
            if (!reply.errorMessage().isEmpty() && !reply.errorName().contains(u"Cancel"_s)) {
                m_osd->showEvent(u"colorPicker"_s, u"color-picker"_s, tr("Could not pick a colour"));
            }
            return;
        }
        // The answer is a struct holding one ARGB value.
        uint argb = 0;
        const QDBusArgument arg = reply.arguments().first().value<QDBusArgument>();
        arg.beginStructure();
        arg >> argb;
        arg.endStructure();
        const QColor color = QColor::fromRgba(argb);
        const QString hex = color.name(QColor::HexRgb);
        m_clipboard->copy(hex);
        m_activities->post(u"color"_s,
                           {
                               {u"source"_s, u"color"_s},
                               {u"icon"_s, u"color-picker"_s},
                               {u"swatch"_s, hex},
                               {u"title"_s, hex},
                               {u"text"_s, tr("Copied · rgb(%1, %2, %3)").arg(color.red()).arg(color.green()).arg(color.blue())},
                               {u"state"_s, u"done"_s},
                               {u"actions"_s, QVariantList{ActivityModel::button(u"rgb"_s, tr("Copy rgb"))}},
                           },
                           8'000);
    });
}
