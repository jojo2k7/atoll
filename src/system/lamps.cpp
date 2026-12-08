/*
 * SPDX-FileCopyrightText: 2026 The Atoll contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "lamps.h"

#include "config/config.h"
#include "dbus/mprismanager.h"
#include "dbus/mprisplayer.h"
#include "dbus/notificationmodel.h"
#include "system/privacymonitor.h"

#include <algorithm>

#include <QCoreApplication>
#include <QEventLoop>
#include <QJsonDocument>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPointer>
#include <QUrl>

using namespace Qt::StringLiterals;

namespace
{
const QString MusicLayer = u"atoll-music"_s;
const QString OnAirLayer = u"atoll-on-air"_s;

constexpr int MusicPriority = 0;
constexpr int OnAirPriority = 20;

/** Brand colours for apps whose notifications have no image to take one from. */
QColor knownAppColor(const QString &name)
{
    static const QHash<QString, QColor> colors{
        {u"discord"_s, QColor(0x58, 0x65, 0xf2)},
        {u"vesktop"_s, QColor(0x58, 0x65, 0xf2)},
        {u"telegram"_s, QColor(0x2a, 0xab, 0xee)},
        {u"telegramdesktop"_s, QColor(0x2a, 0xab, 0xee)},
        {u"signal"_s, QColor(0x3a, 0x76, 0xf0)},
        {u"whatsapp"_s, QColor(0x25, 0xd3, 0x66)},
        {u"slack"_s, QColor(0xe0, 0x1e, 0x5a)},
        {u"spotify"_s, QColor(0x1d, 0xb9, 0x54)},
        {u"steam"_s, QColor(0x66, 0xc0, 0xf4)},
        {u"thunderbird"_s, QColor(0x0a, 0x84, 0xff)},
        {u"firefox"_s, QColor(0xff, 0x71, 0x39)},
        {u"google chrome"_s, QColor(0x42, 0x85, 0xf4)},
        {u"chromium"_s, QColor(0x42, 0x85, 0xf4)},
        {u"element"_s, QColor(0x0d, 0xbd, 0x8b)},
        {u"teams"_s, QColor(0x62, 0x64, 0xa7)},
    };
    return colors.value(name.toLower().trimmed());
}
}

LampService::LampService(Config *config,
                         NotificationModel *notifications,
                         MprisManager *media,
                         PrivacyMonitor *privacy,
                         QObject *parent)
    : QObject(parent)
    , m_config(config)
    , m_notifications(notifications)
    , m_media(media)
    , m_privacy(privacy)
{
    m_net.setTransferTimeout(4000);
    m_clock.start();

    // Album art for a new track lands a moment after the track itself, and a
    // skip-skip-skip should not paint the room three times.
    m_musicDebounce.setSingleShot(true);
    m_musicDebounce.setInterval(450);
    connect(&m_musicDebounce, &QTimer::timeout, this, &LampService::syncMusic);

    // A short pause should not snap the room back and forth.
    m_musicRelease.setSingleShot(true);
    connect(&m_musicRelease, &QTimer::timeout, this, [this] {
        removeLayer(MusicLayer);
        m_musicShown.clear();
    });
}

LampService::~LampService() = default;

QVariant LampService::cfg(const QString &key, const QVariant &fallback) const
{
    return m_config->value(u"lamps."_s + key, fallback);
}

bool LampService::enabled() const
{
    return cfg(u"enabled"_s, false).toBool();
}

QString LampService::target() const
{
    return cfg(u"target"_s, u"Ceiling"_s).toString().trimmed();
}

void LampService::start()
{
    if (m_started) {
        return;
    }
    m_started = true;
    m_wasEnabled = enabled();
    m_activeTarget = target();
    m_musicShown = u"?"_s;

    connect(m_notifications, &NotificationModel::arrived, this, &LampService::onNotification);
    connect(m_media, &MprisManager::activeChanged, this, &LampService::bindPlayer);
    connect(m_media, &MprisManager::trackChanged, &m_musicDebounce, qOverload<>(&QTimer::start));
    connect(m_privacy, &PrivacyMonitor::cameraChanged, this, &LampService::syncOnAir);
    connect(m_privacy, &PrivacyMonitor::microphoneChanged, this, &LampService::syncOnAir);
    connect(m_config, &Config::changed, this, &LampService::onConfigChanged);

    // Leave the room the way we found it when Atoll goes away.
    connect(QCoreApplication::instance(), &QCoreApplication::aboutToQuit, this, [this] {
        if (enabled()) {
            clearOwnLayers(m_activeTarget, true);
        }
    });

    bindPlayer();
    syncOnAir();
}

// ---- transport --------------------------------------------------------------

void LampService::setStatus(bool reachable, const QString &error)
{
    if (m_reachable == reachable && m_lastError == error) {
        return;
    }
    m_reachable = reachable;
    m_lastError = error;
    Q_EMIT statusChanged();
}

QNetworkReply *LampService::request(const QByteArray &verb, const QString &target, const QString &path,
                                    const QJsonObject &body)
{
    if (target.isEmpty()) {
        setStatus(false, tr("No lamp group or device is set."));
        return nullptr;
    }
    QString base = cfg(u"url"_s, u"http://127.0.0.1:8080"_s).toString().trimmed();
    while (base.endsWith(u'/')) {
        base.chop(1);
    }
    const QUrl url(base + u"/api/fx/"_s + QString::fromLatin1(QUrl::toPercentEncoding(target)) + path);
    QNetworkRequest req(url);
    req.setHeader(QNetworkRequest::ContentTypeHeader, u"application/json"_s);

    const QByteArray payload = body.isEmpty() ? QByteArray() : QJsonDocument(body).toJson(QJsonDocument::Compact);
    QNetworkReply *reply = m_net.sendCustomRequest(req, verb, payload);
    connect(reply, &QNetworkReply::finished, this, [this, reply] {
        reply->deleteLater();
        if (reply->error() == QNetworkReply::NoError) {
            setStatus(true, {});
            return;
        }
        // The bridge says why in {"error": "..."}; prefer that over Qt's wording.
        const QJsonObject answer = QJsonDocument::fromJson(reply->readAll()).object();
        const QString why = answer.value(u"error"_s).toString(reply->errorString());
        setStatus(reply->error() != QNetworkReply::ConnectionRefusedError
                      && reply->error() != QNetworkReply::HostNotFoundError
                      && reply->error() != QNetworkReply::OperationCanceledError,
                  why);
        qInfo("atoll: lamps: %s", qUtf8Printable(why));
    });
    return reply;
}

void LampService::flash(const QColor &color, int count)
{
    if (!color.isValid()) {
        return;
    }
    QJsonObject body{
        {u"color"_s, hex(vivid(color))},
        {u"count"_s, qBound(1, count, 5)},
        {u"onlyIfOn"_s, cfg(u"onlyIfOn"_s, true).toBool()},
    };
    const int brightness = cfg(u"flashBrightness"_s, 0).toInt();
    if (brightness > 0) {
        body.insert(u"brightness"_s, qBound(1, brightness, 254));
    }
    request("POST", target(), u"/flash"_s, body);
}

void LampService::test(const QString &color)
{
    const QColor wanted(color.isEmpty() ? cfg(u"fallbackColor"_s, u"#5aa2ff"_s).toString() : color);
    flash(wanted.isValid() ? wanted : QColor(0x5a, 0xa2, 0xff), 2);
}

void LampService::setLayer(const QString &name, const QColor &color, int priority, double transition)
{
    QJsonObject body{
        {u"color"_s, hex(color)},
        {u"priority"_s, priority},
        {u"transition"_s, transition},
        {u"onlyIfOn"_s, cfg(u"onlyIfOn"_s, true).toBool()},
    };
    request("PUT", target(), u"/layers/"_s + name, body);
}

QNetworkReply *LampService::removeLayer(const QString &name, const QString &target)
{
    return request("DELETE", target.isEmpty() ? this->target() : target, u"/layers/"_s + name);
}

void LampService::clearOwnLayers(const QString &target, bool blocking)
{
    if (!blocking) {
        removeLayer(MusicLayer, target);
        removeLayer(OnAirLayer, target);
        m_musicShown.clear();
        m_onAirShown = false;
        return;
    }
    if (m_musicShown.isEmpty() && !m_onAirShown) {
        return;
    }
    // On the way out the event loop is not coming back, so wait for the bridge
    // to have heard us - as long as it takes it to answer, and never more than
    // a moment, so a bridge that is down does not hold up logging out.
    QList<QPointer<QNetworkReply>> pending;
    for (QNetworkReply *reply : {removeLayer(MusicLayer, target), removeLayer(OnAirLayer, target)}) {
        if (reply && !reply->isFinished()) {
            pending.append(reply);
        }
    }
    if (pending.isEmpty()) {
        return;
    }
    QEventLoop loop;
    const auto quitWhenDone = [&loop, &pending] {
        if (std::all_of(pending.cbegin(), pending.cend(), [](const QPointer<QNetworkReply> &r) {
                return !r || r->isFinished();
            })) {
            loop.quit();
        }
    };
    for (const QPointer<QNetworkReply> &reply : std::as_const(pending)) {
        connect(reply, &QNetworkReply::finished, &loop, quitWhenDone);
    }
    QTimer::singleShot(700, &loop, &QEventLoop::quit);
    // Nothing the user does can start new work in here.
    loop.exec(QEventLoop::ExcludeUserInputEvents);
}

// ---- events ----------------------------------------------------------------

QColor LampService::notificationColor(const QVariantMap &n) const
{
    if (n.value(u"urgency"_s).toInt() >= 2) {
        return QColor(cfg(u"criticalColor"_s, u"#ff2d55"_s).toString());
    }

    const QString fixed = cfg(u"notificationColor"_s, u"auto"_s).toString();
    if (fixed != u"auto"_s && QColor(fixed).isValid()) {
        return QColor(fixed);
    }

    // The user's own map first, then the built-in brand colours, then the
    // colour of the notification's picture.
    const QString app = n.value(u"appName"_s).toString();
    const QVariantMap own = cfg(u"appColors"_s).toMap();
    for (auto it = own.cbegin(); it != own.cend(); ++it) {
        if (it.key().compare(app, Qt::CaseInsensitive) == 0 && QColor(it.value().toString()).isValid()) {
            return QColor(it.value().toString());
        }
    }
    const QColor brand = knownAppColor(app);
    if (brand.isValid()) {
        return brand;
    }
    const QColor accent = n.value(u"accent"_s).value<QColor>();
    if (accent.isValid() && accent.hsvSaturationF() > 0.2) {
        return accent;
    }
    return QColor(cfg(u"fallbackColor"_s, u"#5aa2ff"_s).toString());
}

void LampService::onNotification(const QVariantMap &n)
{
    if (!enabled() || !cfg(u"notifications"_s, true).toBool()) {
        return;
    }
    // Progress bars re-post every few percent; that is not news.
    if (n.value(u"progress"_s).toInt() >= 0) {
        return;
    }

    const QString app = n.value(u"appName"_s).toString();
    const QStringList ignored = cfg(u"ignoredApps"_s).toStringList();
    for (const QString &pattern : ignored) {
        if (pattern.trimmed().compare(app, Qt::CaseInsensitive) == 0) {
            return;
        }
    }
    // The player announcing its own track change: the music colour already says so.
    if (m_player && cfg(u"music"_s, true).toBool() && !app.isEmpty()
        && (app.compare(m_player->identity(), Qt::CaseInsensitive) == 0
            || app.compare(m_player->desktopEntry(), Qt::CaseInsensitive) == 0)) {
        return;
    }

    // The same message twice in a row (re-posts, updates in place) flashes once.
    const qint64 now = m_clock.elapsed();
    const QString key = app + u'\x1f' + n.value(u"summary"_s).toString();
    for (auto it = m_recentFlashes.begin(); it != m_recentFlashes.end();) {
        it = now - it.value() > 10000 ? m_recentFlashes.erase(it) : std::next(it);
    }
    if (m_recentFlashes.contains(key) && now - m_recentFlashes.value(key) < 2500) {
        return;
    }
    m_recentFlashes.insert(key, now);

    const bool critical = n.value(u"urgency"_s).toInt() >= 2;
    const int count = cfg(u"flashCount"_s, 1).toInt();
    flash(notificationColor(n), critical ? qMax(count, 3) : count);
}

void LampService::bindPlayer()
{
    MprisPlayer *active = m_media->active();
    if (active != m_player) {
        if (m_player) {
            disconnect(m_player, nullptr, this, nullptr);
            disconnect(m_player, nullptr, &m_musicDebounce, nullptr);
        }
        m_player = active;
        if (m_player) {
            connect(m_player, &MprisPlayer::artChanged, &m_musicDebounce, qOverload<>(&QTimer::start));
            connect(m_player, &MprisPlayer::playbackChanged, &m_musicDebounce, qOverload<>(&QTimer::start));
        }
    }
    m_musicDebounce.start();
}

void LampService::syncMusic()
{
    if (!enabled() || !cfg(u"music"_s, true).toBool()) {
        if (!m_musicShown.isEmpty()) {
            removeLayer(MusicLayer);
            m_musicShown.clear();
        }
        return;
    }

    const bool playing = m_player && m_player->playing();
    const QColor accent = playing ? m_player->accent() : QColor();
    if (playing && accent.isValid()) {
        m_musicRelease.stop();
        const QString color = hex(vivid(accent));
        if (color != m_musicShown) {
            setLayer(MusicLayer, vivid(accent), MusicPriority, cfg(u"musicTransition"_s, 1.5).toDouble());
            m_musicShown = color;
        }
        return;
    }
    if (playing) {
        return; // art still loading; artChanged brings us back
    }

    if (m_musicShown == u"?"_s) {
        // First look after start: a layer from a previous run may still be up.
        removeLayer(MusicLayer);
        m_musicShown.clear();
    } else if (!m_musicShown.isEmpty() && !m_musicRelease.isActive()) {
        m_musicRelease.start(qMax(0, cfg(u"musicReleaseDelay"_s, 8).toInt()) * 1000);
    }
}

void LampService::syncOnAir()
{
    const QString mode = cfg(u"onAir"_s, u"camera"_s).toString();
    bool live = false;
    if (enabled() && mode != u"off"_s) {
        live = m_privacy->cameraActive() || (mode == u"any"_s && m_privacy->microphoneActive());
    }
    // The first time round, also clear a layer a previous run may have left up.
    if (m_onAirKnown && live == m_onAirShown) {
        return;
    }
    m_onAirKnown = true;
    if (live) {
        setLayer(OnAirLayer, QColor(cfg(u"onAirColor"_s, u"#ff3b30"_s).toString()), OnAirPriority, 0.4);
    } else {
        removeLayer(OnAirLayer);
    }
    m_onAirShown = live;
}

void LampService::onConfigChanged()
{
    const bool nowEnabled = enabled();
    const QString nowTarget = target();
    if (m_wasEnabled && (!nowEnabled || nowTarget != m_activeTarget)) {
        clearOwnLayers(m_activeTarget, false);
    }
    const bool changed = nowEnabled != m_wasEnabled || nowTarget != m_activeTarget;
    m_wasEnabled = nowEnabled;
    m_activeTarget = nowTarget;
    if (changed && nowEnabled) {
        m_musicShown.clear();
        m_onAirShown = false;
        m_onAirKnown = false;
    }
    syncMusic();
    syncOnAir();
}

// ---- colour ----------------------------------------------------------------

QColor LampService::vivid(const QColor &color)
{
    // Album art is often dark or muddy; a lamp has its own brightness, so
    // keep the hue, push the value up and give washed-out colours some body.
    float h = 0, s = 0, v = 0;
    color.toHsv().getHsvF(&h, &s, &v);
    if (h < 0) {
        return QColor::fromHsvF(0, 0, 1); // achromatic: plain white
    }
    return QColor::fromHsvF(h, s < 0.12f ? s : qMax(s, 0.6f), 1.0f);
}

QString LampService::hex(const QColor &color)
{
    return color.name(QColor::HexRgb);
}
