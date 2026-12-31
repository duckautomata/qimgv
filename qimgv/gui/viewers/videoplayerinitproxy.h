// performs lazy initialization

#pragma once

#include <memory>
#include <QVBoxLayout>
#include "videoplayer.h"
#include "settings.h"
#include <QPainter>
#include <QLabel>
#include <QFileInfo>
#include <QDebug>
#include <QOpenGLWidget>

class VideoZoom;

class VideoPlayerInitProxy : public VideoPlayer {
public:
    VideoPlayerInitProxy(QWidget *parent = nullptr);
    ~VideoPlayerInitProxy();
    bool showVideo(QString file, VideoAlpha alpha);
    void seek(int pos);
    void seekRelative(int pos);
    void pauseResume();
    void frameStep();
    void frameStepBack();
    void stop();
    void setPaused(bool mode);
    void setMuted(bool);
    bool muted();
    void volumeUp();
    void volumeDown();
    void setVolume(int);
    int volume();
    void setVideoUnscaled(bool mode);
    void setLoopPlayback(bool mode);
    void setPlacement(Placement mode, double scale, double alignX, double alignY);
    std::shared_ptr<VideoPlayer> getPlayer();
    bool isInitialized();

    void installEventFilter(QObject *filterObj);
    void removeEventFilter(QObject *filterObj);

    // Called by ViewerWidget so the video background matches the image one.
    void onFullscreenModeChanged(bool mode);
    // The same temporary, unsaved override the image viewer applies.
    void toggleTransparencyGrid();
    VideoZoom *zoom() const;

public slots:
    void show();
    void hide();

protected:
    void paintEvent(QPaintEvent *event);

private:
    std::shared_ptr<VideoPlayer> player;
    bool initPlayer();
    QVBoxLayout layout;
    QLabel *errorLabel = nullptr;
    QObject *eventFilterObj = nullptr;

    void updateBackgroundColor();
    QColor bgColor;
    bool mIsFullscreen = false;

    void updateTransparencyGrid();
    QPixmap checkboard;
    bool mTransparencyGrid = false;

    bool mLoopPlayback = true; // not during a slideshow, which may start before there is a player

#if !defined(_WIN32) || QT_VERSION < QT_VERSION_CHECK(6, 8, 0)
    // See the constructor: keeps the window's backing store texture-composited
    // from startup so loading the player later does not recreate the window.
    QOpenGLWidget *glBackingStorePin = nullptr;
#endif

    VideoZoom *mZoom = nullptr;

private slots:
    void onSettingsChanged();

signals:
    void playbackFinished();
};
