#pragma once

#include "gui/customwidgets/floatingwidgetcontainer.h"
#include <QVBoxLayout>
#include "gui/viewers/imageviewerv2.h"
#include "gui/viewers/videoplayerinitproxy.h"
#include "gui/viewers/audioview.h"
#include "gui/overlays/videocontrolsproxy.h"
#include "gui/overlays/zoomindicatoroverlayproxy.h"
#include "gui/overlays/clickzoneoverlay.h"
#include "gui/contextmenu.h"

enum CurrentWidget { IMAGEVIEWER, VIDEOPLAYER, AUDIOPLAYER, UNSET };

class VideoZoom;

class ViewerWidget : public FloatingWidgetContainer {
    Q_OBJECT
public:
    explicit ViewerWidget(QWidget *parent = nullptr);
    QRect imageRect();
    float currentScale();
    QSize sourceSize();

    void setInteractionEnabled(bool mode);
    bool interactionEnabled();

    bool showImage(std::unique_ptr<QPixmap> pixmap);
    bool showAnimation(std::shared_ptr<QMovie> movie);
    void onScalingFinished(std::unique_ptr<QPixmap> scaled);
    // Goes up with whatever is put on screen or taken off it. Whoever processes events on the way there can tell by it
    // that something newer has come up, because the file is gone or has been replaced.
    int showCount() const;
    bool isDisplaying();
    bool isShowingVideo();
    bool isShowingAudio();
    // On its way to the end of the track: not paused, not stopped at the end, not failed. Only then is a
    // playbackFinished() or playbackFailed() still to come.
    bool isAudioPlaying();
    // Video or audio: nothing to fit, lock or crop.
    bool isShowingMedia();
    bool lockZoomEnabled();
    bool lockViewEnabled();
    ScalingFilter scalingFilter();

private:
    QVBoxLayout layout;
    std::unique_ptr<ImageViewerV2> imageViewer;
    std::unique_ptr<VideoPlayerInitProxy> videoPlayer;
    // Created on first use; see audio().
    std::unique_ptr<AudioView> audioView;
    std::unique_ptr<ContextMenu> contextMenu;
    VideoControlsProxyWrapper *videoControls;
    ZoomIndicatorOverlayProxy *zoomIndicator;
    ClickZoneOverlay *clickZoneOverlay;

    bool enableImageViewer();
    void enableVideoPlayer();
    void enableAudioView();
    AudioView *audio();

    CurrentWidget currentWidget;
    int mShowCount = 0;
    bool mInteractionEnabled, mWaylandCursorWorkaround;
    QTimer cursorTimer;
    const int CURSOR_HIDE_TIMEOUT_MS = 1000;
    bool mIsFullscreen;

    void disableImageViewer();
    void disableVideoPlayer();
    void disableAudioView();

    // What setLoopPlayback() last asked for: false during a slideshow. Audio only loops in the Repeat
    // mode on top of it; see applyAudioLoop().
    bool mLoopPlayback = true;
    AudioPlaybackMode mAudioMode = AUDIO_MODE_SINGLE;
    void applyAudioLoop();

    QRect videoControlsArea();

    bool eventFilter(QObject *object, QEvent *event);

    void route(void (ImageViewerV2::*onImage)(), void (VideoZoom::*onVideo)());

private slots:
    void onScaleChanged(qreal);
    void onVideoPlaybackFinished();
    void onAnimationPlaybackFinished();
    void onAudioPlaybackFinished();
    void onAudioPlaybackFailed();

signals:
    void scalingRequested(QSize, ScalingFilter);
    void toggleTransparencyGrid();
    void draggedOut();
    void setFilterNearest();
    void setFilterBilinear();
    void setScalingFilter(ScalingFilter filter);
    void playbackFinished();
    // Separate from playbackFinished(): the audio playback modes act on these outside a slideshow too.
    // They carry the file so that a late one can be told from the file opened since.
    void audioPlaybackFinished(QString file);
    void audioPlaybackFailed(QString file);
    void showScriptSettings();

public slots:
    // Act on the viewer on screen.
    void zoomIn();
    void zoomOut();
    void zoomInCursor();
    void zoomOutCursor();
    void scrollUp();
    void scrollDown();
    void scrollLeft();
    void scrollRight();
    void fitWindow();
    void fitWidth();
    void fitOriginal();
    void fitWindowStretch();
    void zoomLock();
    void toggleLockZoom();
    void toggleLockView();

    bool showVideo(QString file, VideoAlpha alpha);
    bool showAudio(QString file);
    // Plays the current audio file again from the start.
    void restartAudio();
    // Unloads the audio file; nothing plays until the next showAudio().
    void stopAudio();
    void setAudioPlaybackMode(AudioPlaybackMode mode);
    void stopPlayback();
    void setFitMode(ImageFitMode mode);
    ImageFitMode fitMode();
    void closeImage();
    void hideCursor();
    void showCursor();
    void hideCursorTimed(bool restartTimer);

    // video control
    void pauseResumePlayback();
    void seek(int pos);
    void seekRelative(int pos);
    void seekBackward();
    void seekForward();
    void frameStep();
    void frameStepBack();
    void toggleMute();
    void volumeUp();
    void volumeDown();

    void startPlayback();
    void showContextMenu();
    void hideContextMenu();
    void showContextMenu(QPoint pos);
    void onFullscreenModeChanged(bool);
    void readSettings();
    void setLoopPlayback(bool mode);

protected:
    void mouseMoveEvent(QMouseEvent *event);
    void mousePressEvent(QMouseEvent *event);
    void mouseReleaseEvent(QMouseEvent *event);
    void hideEvent(QHideEvent *event);

    void keyPressEvent(QKeyEvent *event);
    void leaveEvent(QEvent *event);
    bool focusNextPrevChild(bool mode);
};
