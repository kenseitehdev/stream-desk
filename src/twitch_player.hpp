#pragma once
#include <QAudioOutput>
#include <QElapsedTimer>
#include <QLabel>
#include <QMenu>
#include <QList>
#include <QUrl>
#include <QMediaPlayer>
#include <QProcess>
#include <QPushButton>
#include <QSlider>
#include <QStackedWidget>
#include <QTimer>
#include <QVideoWidget>
#include "target.hpp"
#include <functional>

class TwitchPlayer final : public QWidget {
public:
    explicit TwitchPlayer(QWidget *parent = nullptr);
    ~TwitchPlayer() override;
    void play(const Target &target);
    QVideoSink *videoSink() const;
    void mute();
    void setQualityPreference(const QString &cap);
    bool hasQualityPreference(const QString &cap) const;
    QStringList availableQualityLabels() const;
protected:
    bool eventFilter(QObject *watched, QEvent *event) override;
public:
    std::function<void(const Target &)> onFirstFrame;
private:
    struct Rendition {
        QString name;
        QUrl url;
        int height, fps;
    };
    void stop();
    void setFullscreen(bool full);
    void rebuildSettings();
    void updateAudioControl();
    void updateVideoControl();
    void releaseMedia();
    void resolveCurrent();
    void recover(const QString &reason);
    void restartCurrent(bool liveEdge = false);
    void updateTimeline();
    void updateStatus();
    void updateControls();
    void fail(const QString &reason);
    void resolved(int code, QProcess::ExitStatus exit);
    QProcess resolver;
    QTimer timeout, watchdog, reconnect;
    QElapsedTimer lastFrame, healthySince;
    QWidget surface;
    QWidget *fullscreen = nullptr;
    QStackedWidget stage;
    QWidget emptyStage;
    QLabel stageTitle{"Ready to watch"};
    QLabel stageNote{"Enter a Twitch channel or open something from your library."};
    QVideoWidget video;
    QAudioOutput audio;
    QMediaPlayer media;
    QLabel status, timecode, qualityBadge;
    QPushButton pauseButton, stopButton;
    QSlider volume{Qt::Horizontal}, timeline{Qt::Horizontal};
    QMenu settingsMenu;
    QPushButton settingsButton;
    QList<Rendition> renditions;
    QString qualityCap, exactRendition, selectedRendition;
    double speed = 1.0;
    QPushButton muteButton, fullButton, liveButton, retryButton;
    qint64 resumePosition = 0;
    int reconnects = 0, videoWidth = 0, videoHeight = 0;
    bool sawAttemptFrame = false, reportedTarget = false, openFailed = false, userPaused = false;
    std::optional<Target> targetInPlayer;
    bool pending = false;
    bool active = false;
};
