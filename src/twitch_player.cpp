#include "twitch_player.hpp"
#include <QActionGroup>
#include <QEvent>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QRegularExpression>
#include <QStyle>
#include <QStyleOptionSlider>
#include <algorithm>
#include <QSettings>
#include <QScreen>
#include <utility>
#include <QShortcut>
#include <QHBoxLayout>
#include <QProcessEnvironment>
#include <QStandardPaths>
#include <QVBoxLayout>
#include <QVideoFrame>
#include <QVideoSink>

namespace {
enum class ControlIcon { Play, Pause, Stop, Volume, Mute, Full, Window, Settings, Live, Retry };
QIcon transportIcon(ControlIcon icon) {
    QPixmap image(48, 48);
    image.setDevicePixelRatio(2);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing);
    const QColor color("#f7f5fa");
    QPen line(color, 1.65, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
    painter.setPen(line);
    painter.setBrush(Qt::NoBrush);
    const auto poly = [&](std::initializer_list<QPointF> points) {
        painter.drawPolyline(QPolygonF(QList<QPointF>(points)));
    };
    const auto filled = [&](std::initializer_list<QPointF> points) {
        painter.save(); painter.setPen(Qt::NoPen); painter.setBrush(color);
        painter.drawPolygon(QPolygonF(QList<QPointF>(points)));
        painter.restore();
    };
    if (icon == ControlIcon::Play) filled({{7, 4}, {20, 12}, {7, 20}});
    if (icon == ControlIcon::Pause) {
        painter.fillRect(QRectF(7, 5, 3.3, 14), color);
        painter.fillRect(QRectF(13.7, 5, 3.3, 14), color);
    }
    if (icon == ControlIcon::Stop) painter.fillRect(QRectF(6, 6, 12, 12), color);
    if (icon == ControlIcon::Volume || icon == ControlIcon::Mute) {
        filled({{3, 9}, {6, 9}, {11, 5}, {11, 19}, {6, 15}, {3, 15}});
        if (icon == ControlIcon::Mute) {
            painter.drawLine(QPointF(15, 9), QPointF(21, 15));
            painter.drawLine(QPointF(21, 9), QPointF(15, 15));
        } else {
            QPainterPath waves;
            waves.moveTo(14, 8); waves.cubicTo(17, 9.6, 17, 14.4, 14, 16);
            waves.moveTo(17, 5); waves.cubicTo(23, 8.2, 23, 15.8, 17, 19);
            painter.drawPath(waves);
        }
    }
    if (icon == ControlIcon::Full) {
        poly({{4, 9}, {4, 4}, {9, 4}}); poly({{15, 4}, {20, 4}, {20, 9}});
        poly({{4, 15}, {4, 20}, {9, 20}}); poly({{15, 20}, {20, 20}, {20, 15}});
    }
    if (icon == ControlIcon::Window) {
        poly({{4, 9}, {9, 9}, {9, 4}}); poly({{15, 4}, {15, 9}, {20, 9}});
        poly({{4, 15}, {9, 15}, {9, 20}}); poly({{15, 20}, {15, 15}, {20, 15}});
    }
    if (icon == ControlIcon::Settings) {
        painter.drawEllipse(QPointF(12, 12), 6.7, 6.7);
        painter.drawEllipse(QPointF(12, 12), 2.6, 2.6);
        for (int i = 0; i < 8; ++i) {
            painter.save(); painter.translate(12, 12); painter.rotate(45 * i);
            painter.drawLine(QPointF(0, -7), QPointF(0, -9));
            painter.restore();
        }
    }
    if (icon == ControlIcon::Live) {
        painter.drawRoundedRect(QRectF(3, 7, 18, 10), 3, 3);
        painter.setPen(Qt::NoPen); painter.setBrush(QColor("#ff5269"));
        painter.drawEllipse(QPointF(9, 12), 2, 2);
        painter.setPen(line); painter.drawLine(QPointF(13, 12), QPointF(17, 12));
    }
    if (icon == ControlIcon::Retry) {
        painter.drawArc(QRectF(5, 5, 14, 14), 40 * 16, 286 * 16);
        poly({{19, 4}, {19, 9}, {14, 9}});
    }
    return QIcon(image);
}

void nameControl(QPushButton &button, ControlIcon icon, const QString &name, const QString &tip = {}) {
    button.setIcon(transportIcon(icon));
    button.setAccessibleName(name);
    button.setToolTip(tip.isEmpty() ? name : tip);
}

struct QualityChoice { const char *label; const char *cap; int height; };
constexpr QualityChoice caps[] = {
    {"Auto · highest available", "best", 0},
    {"Up to 2160p (4K)", ">2160p60", 2160},
    {"Up to 1440p", ">1440p60", 1440},
    {"Up to 1080p", ">1080p60", 1080},
    {"Up to 720p", ">720p60", 720},
    {"Up to 480p", ">480p60", 480},
    {"Lowest video quality", "worst", 0}
};

QString renditionLabel(const QString &name) {
    const auto parts = name.split('p');
    if (parts.size() != 2) return name;
    auto label = parts.front() + "p";
    if (label == "2160p") label += " (4K)";
    if (!parts.back().isEmpty()) label += " · " + parts.back() + " fps";
    return label;
}

QString streamlinkPath() {
#if defined(Q_OS_MACOS)
    for (const QString &path : {QString("/opt/homebrew/bin/streamlink"),
                               QString("/usr/local/bin/streamlink")})
        if (QFileInfo(path).isExecutable()) return path;
#endif
    return QStandardPaths::findExecutable("streamlink");
}
QString clockLabel(qint64 ms) {
    const auto seconds = qMax<qint64>(0, ms / 1000);
    const auto minutes = (seconds / 60) % 60;
    const auto clock = QStringLiteral("%1:%2").arg(minutes, 2, 10, QChar('0')).arg(seconds % 60, 2, 10, QChar('0'));
    return seconds < 3600 ? clock : QString::number(seconds / 3600) + ":" + clock;
}

bool isTwitchMedia(const QUrl &url, bool vod) {
    const QString host = url.host().toLower();
    return url.isValid() && url.scheme() == "https" && url.userInfo().isEmpty() &&
           url.port() == -1 && !url.hasFragment() &&
           (host.endsWith(".ttvnw.net") || host.endsWith(".twitch.tv") ||
            (vod && host == "d2nvs31859zcd8.cloudfront.net" &&
             url.path().endsWith(".m3u8"))); // Twitch's verified public VOD distribution.
}
}

TwitchPlayer::TwitchPlayer(QWidget *parent) : QWidget(parent) {
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 4, 0, 6);
    auto *playerLayout = new QVBoxLayout(&surface);
    playerLayout->setContentsMargins(0, 0, 0, 0);
    playerLayout->setSpacing(0);
    layout->addWidget(&surface);
    surface.setObjectName("playerSurface");
    surface.setStyleSheet(R"(
        QWidget#playerSurface, QWidget#playerTransport { background:#141218; }
        QWidget#playerTransport QLabel { color:#e7e3ee; font-size:11px; }
        QWidget#playerTransport QLabel#videoQualityBadge {
            color:#f7f5fa; background:#31283c; border:1px solid #4b3b5a; border-radius:4px;
            padding:2px 5px; font-weight:700;
        }
        QWidget#playerTransport QPushButton {
            background:transparent; padding:0; border:1px solid transparent; border-radius:6px;
        }
        QWidget#playerTransport QPushButton:hover { background:#302935; }
        QWidget#playerTransport QPushButton:focus { border-color:#b995fa; }
        QSlider#videoTimeline::groove:horizontal, QSlider#videoVolume::groove:horizontal {
            height:4px; background:#514959; border-radius:2px;
        }
        QSlider#videoTimeline::sub-page:horizontal, QSlider#videoVolume::sub-page:horizontal {
            background:#b995fa; border-radius:2px;
        }
        QSlider#videoTimeline::handle:horizontal, QSlider#videoVolume::handle:horizontal {
            width:10px; margin:-3px 0; background:#f7f5fa; border-radius:5px;
        }
    )");
    stage.setObjectName("playerStage");
    emptyStage.setObjectName("playerEmpty");
    auto *placeholder = new QVBoxLayout(&emptyStage);
    placeholder->addStretch();
    stageTitle.setObjectName("stageTitle");
    stageTitle.setTextFormat(Qt::PlainText);
    stageTitle.setAlignment(Qt::AlignCenter);
    stageNote.setObjectName("mutedText");
    stageNote.setTextFormat(Qt::PlainText);
    stageNote.setWordWrap(true);
    stageNote.setAlignment(Qt::AlignCenter);
    placeholder->addWidget(&stageTitle);
    placeholder->addWidget(&stageNote);
    placeholder->addStretch();
    video.setMinimumHeight(240);
    video.setStyleSheet("background:#0b0a0f");
    stage.addWidget(&emptyStage);
    stage.addWidget(&video);
    stage.setCurrentWidget(&emptyStage);
    playerLayout->addWidget(&stage, 1);
    auto *transportPanel = new QWidget(&surface);
    transportPanel->setObjectName("playerTransport");
    auto *transportLayout = new QVBoxLayout(transportPanel);
    transportLayout->setContentsMargins(7, 4, 7, 5);
    transportLayout->setSpacing(2);
    timeline.setRange(0, 10000);
    timeline.setObjectName("videoTimeline");
    timeline.setAccessibleName("Video timeline");
    timeline.installEventFilter(this);
    transportLayout->addWidget(&timeline);
    auto *controls = new QHBoxLayout;
    controls->setSpacing(3);
    for (auto *control : {&pauseButton, &muteButton, &stopButton, &fullButton, &settingsButton, &liveButton, &retryButton}) {
        control->setFixedSize(30, 28);
        control->setIconSize(QSize(20, 20));
        control->setCursor(Qt::PointingHandCursor);
    }
    pauseButton.setObjectName("videoPlayPause");
    muteButton.setObjectName("videoMute");
    stopButton.setObjectName("videoStop");
    fullButton.setObjectName("videoFullscreen");
    settingsButton.setObjectName("videoSettings");
    retryButton.setObjectName("videoRetry");
    liveButton.setObjectName("videoLiveEdge");
    nameControl(stopButton, ControlIcon::Stop, "Stop playback");
    nameControl(settingsButton, ControlIcon::Settings, "Playback settings", "Quality and playback speed");
    nameControl(liveButton, ControlIcon::Live, "Jump to live edge", "Reconnect near the live edge");
    nameControl(retryButton, ControlIcon::Retry, "Retry", "Reconnect or replay");
    updateVideoControl();
    controls->addWidget(&pauseButton);
    controls->addWidget(&muteButton);
    volume.setObjectName("videoVolume");
    volume.setRange(0, 100);
    volume.setValue(qBound(0, QSettings().value("playback/volume", 70).toInt(), 100));
    volume.setMaximumWidth(80);
    volume.setMinimumWidth(40);
    volume.setAccessibleName("Video volume");
    controls->addWidget(&volume);
    controls->addWidget(&timecode);
    controls->addStretch(1);
    qualityBadge.setObjectName("videoQualityBadge");
    qualityBadge.setAlignment(Qt::AlignCenter);
    controls->addWidget(&qualityBadge);
    for (auto *control : {&liveButton, &retryButton, &stopButton, &settingsButton, &fullButton})
        controls->addWidget(control);
    transportLayout->addLayout(controls);
    qualityCap = QSettings().value("playback/quality", QString("best")).toString();
    if (!hasQualityPreference(qualityCap)) qualityCap = "best";
    status.setTextFormat(Qt::PlainText);
    status.setWordWrap(true);
    transportLayout->addWidget(&status);
    playerLayout->addWidget(transportPanel);
    settingsMenu.setObjectName("videoSettingsMenu");
    settingsButton.setMenu(&settingsMenu);
    settingsButton.setStyleSheet("QPushButton::menu-indicator { image:none; width:0; }");
    connect(&settingsMenu, &QMenu::aboutToShow, this, &TwitchPlayer::rebuildSettings);
    video.installEventFilter(this);
    audio.setVolume(volume.value() / 100.0f);
    media.setParent(this);
    media.setObjectName("twitchMediaEngine");
    media.setAudioOutput(&audio);
    media.setVideoOutput(&video);
    timeout.setSingleShot(true);
    reconnect.setSingleShot(true);
    watchdog.setInterval(2000);
    connect(&reconnect, &QTimer::timeout, this, &TwitchPlayer::resolveCurrent);
    connect(&timeout, &QTimer::timeout, this, [this] {
        recover(pending ? "Finding the stream timed out." : "No video arrived in time.");
    });
    connect(&watchdog, &QTimer::timeout, this, [this] {
        if (!active || userPaused || media.mediaStatus() == QMediaPlayer::EndOfMedia) return;
        if (lastFrame.isValid() && lastFrame.elapsed() >= 20000) recover("Playback stalled.");
        else if (reconnects && healthySince.isValid() && healthySince.elapsed() > 60000) reconnects = 0;
    });
    connect(&stopButton, &QPushButton::clicked, this, [this] { stop(); });
    connect(&pauseButton, &QPushButton::clicked, this, [this] {
        if (!active || !sawAttemptFrame) return;
        if (media.mediaStatus() == QMediaPlayer::EndOfMedia) {
            restartCurrent();
            return;
        }
        userPaused = !userPaused;
        healthySince.invalidate();
        if (userPaused) media.pause();
        else { lastFrame.restart(); media.play(); }
        updateControls();
        updateStatus();
    });
    connect(&muteButton, &QPushButton::clicked, this, [this] { audio.setMuted(!audio.isMuted()); });
    connect(&audio, &QAudioOutput::mutedChanged, this, &TwitchPlayer::updateAudioControl);
    updateAudioControl();
    connect(&fullButton, &QPushButton::clicked, this, [this] { setFullscreen(!fullscreen); });
    const auto addPlayerShortcut = [this](int key, QPushButton *button) {
        auto *shortcut = new QShortcut(QKeySequence(key), &surface);
        shortcut->setContext(Qt::WidgetWithChildrenShortcut);
        connect(shortcut, &QShortcut::activated, this, [button] {
            if (button->isVisible() && button->isEnabled()) button->click();
        });
    };
    addPlayerShortcut(Qt::Key_Space, &pauseButton);
    addPlayerShortcut(Qt::Key_M, &muteButton);
    addPlayerShortcut(Qt::Key_F, &fullButton);
    auto *escapeFull = new QShortcut(QKeySequence(Qt::Key_Escape), &surface);
    escapeFull->setContext(Qt::WidgetWithChildrenShortcut);
    connect(escapeFull, &QShortcut::activated, this, [this] { setFullscreen(false); });
    connect(&retryButton, &QPushButton::clicked, this, [this] { restartCurrent(); });
    connect(&liveButton, &QPushButton::clicked, this, [this] { restartCurrent(true); });
    connect(&volume, &QSlider::valueChanged, this, [this](int value) {
        audio.setVolume(value / 100.0f);
        updateAudioControl();
        QSettings().setValue("playback/volume", value);
    });
    connect(&timeline, &QSlider::actionTriggered, this, [this](int action) {
        if (!timeline.isEnabled() || (action == QAbstractSlider::SliderMove && timeline.isSliderDown())) return;
        media.setPosition(qRound64(media.duration() * (timeline.sliderPosition() / 10000.0)));
        if (lastFrame.isValid()) lastFrame.restart();
    });
    connect(&timeline, &QSlider::sliderReleased, this, [this] {
        if (!timeline.isEnabled()) return;
        media.setPosition(qRound64(media.duration() * (timeline.sliderPosition() / 10000.0)));
        if (lastFrame.isValid()) lastFrame.restart();
    });
    connect(&media, &QMediaPlayer::positionChanged, this, &TwitchPlayer::updateTimeline);
    connect(&media, &QMediaPlayer::durationChanged, this, &TwitchPlayer::updateTimeline);
    connect(&media, &QMediaPlayer::seekableChanged, this, [this](bool canSeek) {
        updateTimeline();
        if (canSeek && active && targetInPlayer && targetInPlayer->video && resumePosition > 0) {
            const auto pos = std::exchange(resumePosition, 0);
            media.setPosition(pos);
        }
    });
    connect(&resolver, &QProcess::finished, this, &TwitchPlayer::resolved);
    connect(&resolver, &QProcess::errorOccurred, this, [this](QProcess::ProcessError code) {
        if (pending && code == QProcess::FailedToStart)
            fail("Streamlink couldn’t start. Check the installation.");
    });
    connect(&resolver, &QProcess::readyReadStandardError, this, [this] {
        resolver.readAllStandardError();
    });
    connect(&media, &QMediaPlayer::errorOccurred, this, [this] {
        if (active) recover("The native player couldn’t decode the video.");
    });
    connect(&media, &QMediaPlayer::mediaStatusChanged, this, [this](auto state) {
        if (!active) return;
        if (state == QMediaPlayer::EndOfMedia) {
            if (targetInPlayer && !targetInPlayer->video) { recover("The live feed ended or disconnected."); return; }
            timeout.stop();
            watchdog.stop();
            userPaused = true;
            updateControls();
            status.setText("Video ended. Press Play to replay.");
            return;
        }
        updateStatus();
    });
    connect(video.videoSink(), &QVideoSink::videoFrameChanged, this, [this](const QVideoFrame &frame) {
        if (!active || !frame.isValid()) return;
        lastFrame.restart();
        if (!userPaused && !healthySince.isValid()) healthySince.start();
        const bool changed = videoWidth != frame.width() || videoHeight != frame.height();
        videoWidth = frame.width();
        videoHeight = frame.height();
        if (changed) updateStatus();
        if (!sawAttemptFrame) {
            sawAttemptFrame = true;
            timeout.stop();
            watchdog.start();
            updateControls();
            updateStatus();
            if (!reportedTarget && targetInPlayer && onFirstFrame) {
                reportedTarget = true;
                onFirstFrame(*targetInPlayer);
            }
        }
    });
    surface.installEventFilter(this);
    updateControls();
}

TwitchPlayer::~TwitchPlayer() {
    surface.removeEventFilter(this);
    video.removeEventFilter(this);
    timeline.removeEventFilter(this);
    stop();
}

void TwitchPlayer::play(const Target &target) {
    stop();
    targetInPlayer = target;
    resolveCurrent();
}

void TwitchPlayer::resolveCurrent() {
    if (!targetInPlayer) return;
    const QString path = streamlinkPath();
    if (path.isEmpty()) { fail("Install Streamlink to play here."); return; }
    openFailed = false;
    userPaused = false;
    pending = true;
    stageTitle.setText("Finding stream");
    stageNote.setText("Connecting to " + targetInPlayer->label() + "…");
    status.setText(reconnects ? "Reconnecting…" : "Connecting…");
    updateControls();
    timeout.start(30000);
    const QStringList args{"--no-config", "--no-plugin-sideloading", "--loglevel", "none", "--json",
                           targetInPlayer->url().toString()};
    resolver.start(path, args);
}

void TwitchPlayer::resolved(int code, QProcess::ExitStatus exit) {
    if (!pending) return;
    pending = false;
    const auto bytes = resolver.readAllStandardOutput();
    QList<Rendition> streams;
    if (code == 0 && exit == QProcess::NormalExit && targetInPlayer && bytes.size() < 1024 * 1024) {
        const auto object = QJsonDocument::fromJson(bytes).object();
        const auto options = object.value("streams").toObject();
        static const QRegularExpression videoFormat(QStringLiteral(R"(^([1-9][0-9]{1,3})p([1-9][0-9]{0,2})?$)"));
        if (object.value("plugin").toString() == "twitch") {
            for (auto it = options.constBegin(); it != options.constEnd(); ++it) {
                const auto match = videoFormat.match(it.key());
                if (!match.hasMatch()) continue;
                const auto info = it.value().toObject();
                const auto urlText = info.value("url").toString();
                const QUrl url(urlText.size() < 16384 ? urlText : QString{}, QUrl::StrictMode);
                if (info.value("type").toString() != "hls" || !isTwitchMedia(url, targetInPlayer->video)) continue;
                streams.append({it.key(), url, match.captured(1).toInt(), match.captured(2).toInt()});
            }
        }
    }
    std::sort(streams.begin(), streams.end(), [](const Rendition &a, const Rendition &b) {
        return a.height != b.height ? a.height > b.height : a.fps > b.fps;
    });
    renditions = streams;
    if (renditions.isEmpty()) {
        const auto reason = QString("No playable Twitch stream found. It may be offline or restricted.");
        if (reconnects) recover(reason);
        else fail(reason);
        return;
    }
    const Rendition *chosen = &renditions.front();
    const auto exact = std::find_if(renditions.cbegin(), renditions.cend(),
        [this](const Rendition &variant) { return variant.name == exactRendition; });
    if (exact != renditions.cend()) chosen = &*exact;
    else if (qualityCap != "best") {
        chosen = &renditions.back();
        if (qualityCap != "worst") {
            int maxHeight = 0;
            for (const auto &cap : caps) if (qualityCap == cap.cap) maxHeight = cap.height;
            for (const auto &variant : renditions) {
                if (variant.height <= maxHeight) { chosen = &variant; break; }
            }
        }
    }
    selectedRendition = chosen->name;
    const QUrl url = chosen->url;
    active = true;
    stage.setCurrentWidget(&video);
    status.setText("Buffering video…");
    updateControls();
    timeout.start(30000);
    media.setPlaybackRate(targetInPlayer->video ? speed : 1.0);
    media.setSource(url);
    if (active) media.play();
}

void TwitchPlayer::releaseMedia() {
    timeout.stop();
    watchdog.stop();
    reconnect.stop();
    pending = false;
    active = false;
    sawAttemptFrame = false;
    lastFrame.invalidate();
    healthySince.invalidate();
    videoWidth = videoHeight = 0;
    if (resolver.state() != QProcess::NotRunning) {
        resolver.kill();
        resolver.waitForFinished(500);
    }
    if (resolver.isOpen()) resolver.readAllStandardOutput();
    media.stop();
    media.setSource(QUrl{});
    stage.setCurrentWidget(&emptyStage);
    updateTimeline();
}

void TwitchPlayer::stop() {
    setFullscreen(false);
    targetInPlayer.reset();
    renditions.clear();
    exactRendition.clear();
    selectedRendition.clear();
    releaseMedia();
    resumePosition = 0;
    reconnects = 0;
    openFailed = userPaused = reportedTarget = false;
    stageTitle.setText("Ready to watch");
    stageNote.setText("Enter a Twitch channel or open something from your library.");
    status.clear();
    updateControls();
}

void TwitchPlayer::restartCurrent(bool liveEdge) {
    if (!targetInPlayer) return;
    if (!liveEdge && targetInPlayer->video && active && media.mediaStatus() != QMediaPlayer::EndOfMedia)
        resumePosition = qMax<qint64>(0, media.position());
    else if (liveEdge || media.mediaStatus() == QMediaPlayer::EndOfMedia)
        resumePosition = 0;
    releaseMedia();
    reconnects = 0;
    resolveCurrent();
}

void TwitchPlayer::recover(const QString &reason) {
    if (active && targetInPlayer && targetInPlayer->video && media.position() > 0)
        resumePosition = media.position();
    if (!targetInPlayer || reconnects >= 2) { fail(reason); return; }
    releaseMedia();
    ++reconnects;
    stageTitle.setText("Reconnecting");
    stageNote.setText(reason);
    status.setText(QString("Reconnecting · attempt %1 of 2").arg(reconnects));
    reconnect.start(reconnects * 2000);
    updateControls();
}

void TwitchPlayer::fail(const QString &reason) {
    releaseMedia();
    openFailed = true;
    stageTitle.setText("Can’t play this stream");
    stageNote.setText(reason + " Select Retry or use Browser.");
    status.clear();
    updateControls();
}

void TwitchPlayer::updateTimeline() {
    const bool vod = targetInPlayer && targetInPlayer->video;
    const bool available = active && vod && media.duration() > 0;
    timeline.setVisible(available);
    timecode.setVisible(available);
    timeline.setEnabled(available && media.isSeekable());
    if (!available) return;
    if (!timeline.isSliderDown())
        timeline.setValue(qBound(0, qRound(media.position() / double(media.duration()) * 10000), 10000));
    timecode.setText(clockLabel(media.position()) + " / " + clockLabel(media.duration()));
}

void TwitchPlayer::updateStatus() {
    if (!active) return;
    const auto state = media.mediaStatus();
    if (userPaused) status.setText("Paused");
    else if (state == QMediaPlayer::StalledMedia) status.setText("Buffering · playback stalled");
    else if (!sawAttemptFrame) status.setText("Buffering video…");
    else if (videoWidth > 0 && videoHeight > 0)
        status.setText(targetInPlayer && targetInPlayer->video ? "Playing" : "Live playback");
    if (videoHeight > 0) {
        qualityBadge.setText(videoWidth >= 3840 && videoHeight >= 2160
                             ? QStringLiteral("4K") : QString::number(videoHeight) + 'p');
        qualityBadge.setToolTip(QString("Decoded video: %1 × %2").arg(videoWidth).arg(videoHeight));
        qualityBadge.show();
    }
}

void TwitchPlayer::updateControls() {
    const bool selected = targetInPlayer.has_value();
    const bool playing = active && sawAttemptFrame;
    const bool compact = surface.width() < 390;
    pauseButton.setVisible(playing);
    pauseButton.setEnabled(playing);
    updateVideoControl();
    muteButton.setVisible(active);
    volume.setVisible(active && !compact);
    fullButton.setVisible(playing);
    stopButton.setVisible(selected && !openFailed && !compact);
    settingsButton.setVisible(true);
    qualityBadge.setVisible(playing && videoHeight > 0);
    status.setVisible(selected);
    if (!playing) qualityBadge.clear();
    liveButton.setVisible(playing && selected && !targetInPlayer->video);
    retryButton.setVisible(selected && (openFailed || (!compact && (active || reconnect.isActive()))));
    updateTimeline();
}

QVideoSink *TwitchPlayer::videoSink() const { return video.videoSink(); }
void TwitchPlayer::mute() { audio.setMuted(true); }

bool TwitchPlayer::hasQualityPreference(const QString &cap) const {
    for (const auto &choice : caps) if (cap == choice.cap) return true;
    return false;
}

void TwitchPlayer::setQualityPreference(const QString &cap) {
    if (!hasQualityPreference(cap) || (qualityCap == cap && exactRendition.isEmpty())) return;
    qualityCap = cap;
    exactRendition.clear();
    QSettings().setValue("playback/quality", qualityCap);
    if (targetInPlayer) restartCurrent();
}

QStringList TwitchPlayer::availableQualityLabels() const {
    QStringList labels;
    for (const auto &variant : renditions) labels << renditionLabel(variant.name);
    return labels;
}

void TwitchPlayer::rebuildSettings() {
    settingsMenu.clear();
    const QString summary = videoWidth > 0 && videoHeight > 0
        ? QString("Now playing · %1 × %2").arg(videoWidth).arg(videoHeight)
        : QStringLiteral("Playback settings");
    settingsMenu.addAction(summary)->setEnabled(false);

    auto *variants = settingsMenu.addMenu("Available qualities");
    if (renditions.isEmpty()) variants->addAction("Open a stream to see its qualities")->setEnabled(false);
    auto *renditionGroup = new QActionGroup(variants);
    bool has4kRendition = false;
    for (const auto &variant : renditions) {
        has4kRendition |= variant.height >= 2160;
        auto *item = variants->addAction(renditionLabel(variant.name));
        renditionGroup->addAction(item);
        item->setCheckable(true);
        item->setChecked(variant.name == selectedRendition);
        connect(item, &QAction::triggered, this, [this, key = variant.name] {
            if (exactRendition == key) return;
            exactRendition = key;
            if (selectedRendition != key && targetInPlayer) restartCurrent();
        });
    }
    if (!renditions.isEmpty() && !has4kRendition)
        variants->addAction("4K not available for this video")->setEnabled(false);

    auto *preferences = settingsMenu.addMenu("Preferred quality cap");
    auto *prefGroup = new QActionGroup(preferences);
    for (const auto &choice : caps) {
        auto *item = preferences->addAction(QString::fromUtf8(choice.label));
        prefGroup->addAction(item);
        item->setCheckable(true);
        item->setChecked(exactRendition.isEmpty() && qualityCap == choice.cap);
        connect(item, &QAction::triggered, this,
                [this, cap = QString::fromLatin1(choice.cap)] { setQualityPreference(cap); });
    }
    preferences->addSeparator();
    preferences->addAction("Falls back to the lowest source if none fit the cap")->setEnabled(false);
    if (active) {
        auto *level = settingsMenu.addMenu("Volume");
        auto *group = new QActionGroup(level);
        for (const auto value : {0, 25, 50, 75, 100}) {
            auto *item = level->addAction(QString::number(value) + '%');
            group->addAction(item);
            item->setCheckable(true);
            item->setChecked(volume.value() == value);
            connect(item, &QAction::triggered, this, [this, value] {
                volume.setValue(value);
                audio.setMuted(false);
            });
        }
    }
    if (targetInPlayer && targetInPlayer->video) {
        auto *rates = settingsMenu.addMenu("Playback speed");
        auto *rateGroup = new QActionGroup(rates);
        for (double rate : {0.5, 0.75, 1.0, 1.25, 1.5, 2.0}) {
            auto *item = rates->addAction(rate == 1.0 ? QStringLiteral("Normal") : QString::number(rate) + "×");
            rateGroup->addAction(item);
            item->setCheckable(true);
            item->setChecked(speed == rate);
            connect(item, &QAction::triggered, this, [this, rate] {
                speed = rate;
                if (targetInPlayer && targetInPlayer->video) media.setPlaybackRate(speed);
            });
        }
    }
    if (targetInPlayer) {
        settingsMenu.addSeparator();
        settingsMenu.addAction("Retry playback", this, [this] { restartCurrent(); });
        settingsMenu.addAction("Stop playback", this, [this] { stop(); });
    }
}

void TwitchPlayer::updateAudioControl() {
    const bool muted = audio.isMuted();
    nameControl(muteButton, muted || volume.value() == 0 ? ControlIcon::Mute : ControlIcon::Volume,
                muted ? "Unmute" : "Mute", muted ? "Unmute (M)" : "Mute (M)");
}

void TwitchPlayer::updateVideoControl() {
    nameControl(pauseButton, userPaused ? ControlIcon::Play : ControlIcon::Pause,
                userPaused ? "Play" : "Pause", userPaused ? "Play (Space)" : "Pause (Space)");
    nameControl(fullButton, fullscreen ? ControlIcon::Window : ControlIcon::Full,
                fullscreen ? "Exit fullscreen" : "Fullscreen",
                fullscreen ? "Exit fullscreen (F or Esc)" : "Fullscreen (F or double-click video)");
}

void TwitchPlayer::setFullscreen(bool full) {
    if (full == (fullscreen != nullptr) || (full && (!active || !sawAttemptFrame))) return;
    if (full) {
        fullscreen = new QWidget(nullptr, Qt::Window);
        fullscreen->setWindowTitle("Stream Desk · Fullscreen player");
        fullscreen->setAccessibleName("Fullscreen Twitch player");
        fullscreen->setStyleSheet("background:#141218;");
        fullscreen->installEventFilter(this);
        if (const auto *screen = this->screen()) fullscreen->setGeometry(screen->geometry());
        auto *box = new QVBoxLayout(fullscreen);
        box->setContentsMargins(0, 0, 0, 0);
        layout()->removeWidget(&surface);
        box->addWidget(&surface);
        fullscreen->showFullScreen();
        surface.show();
        fullButton.setFocus(Qt::ShortcutFocusReason);
    } else {
        auto *previous = std::exchange(fullscreen, nullptr);
        previous->removeEventFilter(this);
        previous->layout()->removeWidget(&surface);
        layout()->addWidget(&surface);
        previous->hide();
        previous->deleteLater();
        surface.show();
        if (isVisible()) fullButton.setFocus(Qt::ShortcutFocusReason);
    }
    updateVideoControl();
}

bool TwitchPlayer::eventFilter(QObject *watched, QEvent *event) {
    if (watched == &surface && event->type() == QEvent::Resize) updateControls();
    if (watched == fullscreen && event->type() == QEvent::Close) {
        event->ignore();
        setFullscreen(false);
        return true;
    }
    if (watched == &video && event->type() == QEvent::MouseButtonDblClick) {
        const auto *mouse = static_cast<QMouseEvent *>(event);
        if (mouse->button() == Qt::LeftButton) { setFullscreen(!fullscreen); return true; }
    }
    if (watched == &timeline && event->type() == QEvent::MouseButtonPress && timeline.isEnabled()) {
        const auto *mouse = static_cast<QMouseEvent *>(event);
        if (mouse->button() == Qt::LeftButton && timeline.width() > 14) {
            QStyleOptionSlider options;
            options.initFrom(&timeline);
            options.orientation = Qt::Horizontal;
            options.minimum = timeline.minimum();
            options.maximum = timeline.maximum();
            options.sliderPosition = timeline.sliderPosition();
            options.sliderValue = timeline.value();
            options.upsideDown = timeline.layoutDirection() == Qt::RightToLeft;
            const auto handle = timeline.style()->subControlRect(QStyle::CC_Slider, &options, QStyle::SC_SliderHandle, &timeline);
            if (!handle.contains(mouse->position().toPoint())) {
                const auto position = QStyle::sliderValueFromPosition(timeline.minimum(), timeline.maximum(),
                    qRound(mouse->position().x() - handle.width() / 2.0),
                    timeline.width() - handle.width(), options.upsideDown);
                timeline.setValue(position);
                media.setPosition(qRound64(media.duration() * (position / 10000.0)));
                if (lastFrame.isValid()) lastFrame.restart();
                return true;
            }
        }
    }
    return QWidget::eventFilter(watched, event);
}
