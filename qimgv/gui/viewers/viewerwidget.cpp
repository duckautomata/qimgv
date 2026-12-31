/*
 * This widget combines ImageViewer / VideoPlayer / AudioView.
 * Only one is displayed at a time.
 */

#include "viewerwidget.h"
#include "gui/viewers/videozoom.h"

ViewerWidget::ViewerWidget(QWidget *parent)
    : FloatingWidgetContainer(parent), imageViewer(nullptr), videoPlayer(nullptr), contextMenu(nullptr),
      videoControls(nullptr), currentWidget(UNSET), mInteractionEnabled(false), mWaylandCursorWorkaround(false),
      mIsFullscreen(false) {
    setAttribute(Qt::WA_TranslucentBackground, true);
    setMouseTracking(true);
#ifdef Q_OS_LINUX
    // we cant check cursor position on wayland until the mouse is moved
    // use this to skip cursor check once
    if(qgetenv("XDG_SESSION_TYPE") == "wayland")
        mWaylandCursorWorkaround = true;
#endif
    layout.setContentsMargins(0, 0, 0, 0);
    layout.setSpacing(0);
    this->setLayout(&layout);

    imageViewer.reset(new ImageViewerV2(this));
    layout.addWidget(imageViewer.get());
    imageViewer->hide();

    connect(imageViewer.get(), &ImageViewerV2::scalingRequested, this, &ViewerWidget::scalingRequested);
    connect(imageViewer.get(), &ImageViewerV2::scaleChanged, this, &ViewerWidget::onScaleChanged);
    connect(imageViewer.get(), &ImageViewerV2::playbackFinished, this, &ViewerWidget::onAnimationPlaybackFinished);
    connect(this, &ViewerWidget::toggleTransparencyGrid, imageViewer.get(), &ImageViewerV2::toggleTransparencyGrid);
    connect(this, &ViewerWidget::setFilterNearest, imageViewer.get(), &ImageViewerV2::setFilterNearest);
    connect(this, &ViewerWidget::setFilterBilinear, imageViewer.get(), &ImageViewerV2::setFilterBilinear);
    connect(this, &ViewerWidget::setScalingFilter, imageViewer.get(), &ImageViewerV2::setScalingFilter);

    videoPlayer.reset(new VideoPlayerInitProxy(this));
    layout.addWidget(videoPlayer.get());
    videoPlayer->hide();
    videoControls = new VideoControlsProxyWrapper(this);

    // tmp no wrapper
    zoomIndicator = new ZoomIndicatorOverlayProxy(this);
    clickZoneOverlay = new ClickZoneOverlay(this);

    connect(this, &ViewerWidget::toggleTransparencyGrid, videoPlayer.get(),
            &VideoPlayerInitProxy::toggleTransparencyGrid);
    connect(videoPlayer->zoom(), &VideoZoom::scaleChanged, this, &ViewerWidget::onScaleChanged);

    connect(videoPlayer.get(), &VideoPlayer::playbackFinished, this, &ViewerWidget::onVideoPlaybackFinished);

    connect(videoControls, &VideoControlsProxyWrapper::seekBackward, this, &ViewerWidget::seekBackward);
    connect(videoControls, &VideoControlsProxyWrapper::seekForward, this, &ViewerWidget::seekForward);
    connect(videoControls, &VideoControlsProxyWrapper::seek, this, &ViewerWidget::seek);

    enableImageViewer();
    setInteractionEnabled(true);

    connect(&cursorTimer, &QTimer::timeout, this, &ViewerWidget::hideCursor);

    connect(settings, &Settings::settingsChanged, this, &ViewerWidget::readSettings);
    readSettings();
}

QRect ViewerWidget::imageRect() {
    if(imageViewer && currentWidget == IMAGEVIEWER)
        return imageViewer->scaledRectR();
    else
        return QRect(0, 0, 0, 0);
}

float ViewerWidget::currentScale() {
    if(currentWidget == IMAGEVIEWER)
        return imageViewer->currentScale();
    else
        return 1.0f;
}

QSize ViewerWidget::sourceSize() {
    if(currentWidget == IMAGEVIEWER)
        return imageViewer->sourceSize();
    else
        return QSize(0, 0);
}

int ViewerWidget::showCount() const {
    return mShowCount;
}

// hide videoPlayer, show imageViewer
// False if something newer has come up: ImageViewerV2::showEvent() processes events.
bool ViewerWidget::enableImageViewer() {
    int const current = ++mShowCount;
    if(currentWidget != IMAGEVIEWER) {
        disableVideoPlayer();
        disableAudioView();
        videoControls->setMode(PLAYBACK_ANIMATION);
        connect(imageViewer.get(), &ImageViewerV2::durationChanged, videoControls,
                &VideoControlsProxyWrapper::setPlaybackDuration);
        connect(imageViewer.get(), &ImageViewerV2::frameChanged, videoControls,
                &VideoControlsProxyWrapper::setPlaybackPosition);
        connect(imageViewer.get(), &ImageViewerV2::animationPaused, videoControls,
                &VideoControlsProxyWrapper::onPlaybackPaused);
        currentWidget = IMAGEVIEWER; // before it is shown, for whatever comes up in there to hide it again
        imageViewer->show();
    }
    return current == mShowCount;
}

// hide imageViewer, show videoPlayer
void ViewerWidget::enableVideoPlayer() {
    mShowCount++;
    if(currentWidget != VIDEOPLAYER) {
        disableImageViewer();
        disableAudioView();
        // The volume is shared with the audio view, which may have changed it since this player last played.
        videoPlayer->setVolume(settings->volume());
        videoControls->setMode(PLAYBACK_VIDEO);
        connect(videoPlayer.get(), &VideoPlayer::durationChanged, videoControls,
                &VideoControlsProxyWrapper::setPlaybackDuration);
        connect(videoPlayer.get(), &VideoPlayer::positionChanged, videoControls,
                &VideoControlsProxyWrapper::setPlaybackPosition);
        connect(videoPlayer.get(), &VideoPlayer::videoPaused, videoControls,
                &VideoControlsProxyWrapper::onPlaybackPaused);
        videoPlayer->show();
        currentWidget = VIDEOPLAYER;
    }
}

void ViewerWidget::disableImageViewer() {
    if(currentWidget == IMAGEVIEWER) {
        currentWidget = UNSET;
        imageViewer->closeImage();
        imageViewer->hide();
        zoomIndicator->hide();
        disconnect(imageViewer.get(), &ImageViewerV2::durationChanged, videoControls,
                   &VideoControlsProxyWrapper::setPlaybackDuration);
        disconnect(imageViewer.get(), &ImageViewerV2::frameChanged, videoControls,
                   &VideoControlsProxyWrapper::setPlaybackPosition);
        disconnect(imageViewer.get(), &ImageViewerV2::animationPaused, videoControls,
                   &VideoControlsProxyWrapper::onPlaybackPaused);
    }
}

void ViewerWidget::disableVideoPlayer() {
    if(currentWidget == VIDEOPLAYER) {
        currentWidget = UNSET;
        videoPlayer->zoom()->deactivate();
        zoomIndicator->hide();
        // videoControls->hide();
        disconnect(videoPlayer.get(), &VideoPlayer::durationChanged, videoControls,
                   &VideoControlsProxyWrapper::setPlaybackDuration);
        disconnect(videoPlayer.get(), &VideoPlayer::positionChanged, videoControls,
                   &VideoControlsProxyWrapper::setPlaybackPosition);
        disconnect(videoPlayer.get(), &VideoPlayer::videoPaused, videoControls,
                   &VideoControlsProxyWrapper::onPlaybackPaused);
        videoPlayer->setPaused(true);
        // even after calling hide() the player sends a few video frames
        // which paints over the imageviewer, causing corruption
        // so we do not HIDE it, but rather just cover it by imageviewer's widget
        // seems to work fine, might even feel a bit snappier
        if(!videoPlayer->isInitialized())
            videoPlayer->hide();
    }
}

// Built on first use, so a session without audio never pays for it. It is created after the overlays,
// which would leave it stacked over them: lower() puts it back underneath, where the viewers are.
AudioView *ViewerWidget::audio() {
    if(!audioView) {
        audioView.reset(new AudioView(this));
        // Expanding, like the image viewer: it shares the layout with the mpv proxy, which is never hidden
        // once initialised and must get none of the space.
        audioView->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
        // Qt drops a hover move at the first widget under the cursor that does not track the mouse. This one
        // must pass them on: the click-zone highlight, and the panel's hover trigger in DocumentWidget, run
        // on them.
        audioView->setMouseTracking(true);
        audioView->hide();
        layout.addWidget(audioView.get());
        audioView->lower();
        audioView->onFullscreenModeChanged(mIsFullscreen);
        audioView->setPlaybackMode(mAudioMode);
        connect(audioView.get(), &AudioView::playbackFinished, this, &ViewerWidget::onAudioPlaybackFinished);
        connect(audioView.get(), &AudioView::playbackFailed, this, &ViewerWidget::onAudioPlaybackFailed);
        if(settings->clickableEdges())
            audioView->installEventFilter(this);
    }
    return audioView.get();
}

void ViewerWidget::enableAudioView() {
    mShowCount++;
    if(currentWidget != AUDIOPLAYER) {
        disableImageViewer();
        disableVideoPlayer();
        audio()->show();
        currentWidget = AUDIOPLAYER;
    }
}

void ViewerWidget::disableAudioView() {
    if(currentWidget == AUDIOPLAYER) {
        currentWidget = UNSET;
        // Unloaded rather than paused, but without waiting for mpv to close the file, which can take as long
        // as opening the audio device: this is moving on to another file. closeImage() -- for a rename, move
        // or delete -- and exit go through stopAudio(), which does wait.
        audioView->unload();
        audioView->hide();
    }
}

// Repeat is the only mode that loops, and not even that during a slideshow, which has to move on.
void ViewerWidget::applyAudioLoop() {
    if(audioView)
        audioView->setLoop(mLoopPlayback && mAudioMode == AUDIO_MODE_REPEAT);
}

void ViewerWidget::onScaleChanged(qreal scale) {
    if(!this->isVisible())
        return;
    if(scale != 1.0f) {
        zoomIndicator->setScale(scale);
        if(settings->zoomIndicatorMode() == ZoomIndicatorMode::INDICATOR_ENABLED)
            zoomIndicator->show();
        else if((settings->zoomIndicatorMode() == ZoomIndicatorMode::INDICATOR_AUTO))
            zoomIndicator->show(1500);
    } else {
        zoomIndicator->hide();
    }
}

void ViewerWidget::onVideoPlaybackFinished() {
    if(currentWidget == VIDEOPLAYER)
        emit playbackFinished();
}

void ViewerWidget::onAnimationPlaybackFinished() {
    if(currentWidget == IMAGEVIEWER)
        emit playbackFinished();
}

void ViewerWidget::onAudioPlaybackFinished() {
    if(currentWidget == AUDIOPLAYER)
        emit audioPlaybackFinished(audioView->currentFile());
}

void ViewerWidget::onAudioPlaybackFailed() {
    if(currentWidget == AUDIOPLAYER)
        emit audioPlaybackFailed(audioView->currentFile());
}

void ViewerWidget::setInteractionEnabled(bool mode) {
    if(mInteractionEnabled == mode)
        return;
    mInteractionEnabled = mode;
    // The zoom, fit, scroll and lock slots check mInteractionEnabled themselves; see route().
    videoPlayer->zoom()->setInteractionEnabled(mode);
    if(mInteractionEnabled) {
        connect(imageViewer.get(), &ImageViewerV2::draggedOut, this, &ViewerWidget::draggedOut);
        imageViewer->setAttribute(Qt::WA_TransparentForMouseEvents, false);
    } else {
        disconnect(imageViewer.get(), &ImageViewerV2::draggedOut, this, &ViewerWidget::draggedOut);
        imageViewer->setAttribute(Qt::WA_TransparentForMouseEvents, true);
        hideContextMenu();
    }
}

// Zoom, fit, scroll and lock act on the viewer on screen. They used to reach the image viewer only,
// which on a video did nothing visible but quietly rewrote the hidden viewer's fit mode and lock.
// Videos only zoom and pan: each opens fitted to the window, so fit modes and locks do not apply.
// Audio has nothing to zoom at all.
void ViewerWidget::route(void (ImageViewerV2::*onImage)(), void (VideoZoom::*onVideo)()) {
    if(!mInteractionEnabled || currentWidget == AUDIOPLAYER)
        return;
    if(currentWidget == VIDEOPLAYER) {
        if(onVideo)
            (videoPlayer->zoom()->*onVideo)();
    } else {
        (imageViewer.get()->*onImage)();
    }
}

void ViewerWidget::zoomIn() {
    route(&ImageViewerV2::zoomIn, &VideoZoom::zoomIn);
}

void ViewerWidget::zoomOut() {
    route(&ImageViewerV2::zoomOut, &VideoZoom::zoomOut);
}

void ViewerWidget::zoomInCursor() {
    route(&ImageViewerV2::zoomInCursor, &VideoZoom::zoomInCursor);
}

void ViewerWidget::zoomOutCursor() {
    route(&ImageViewerV2::zoomOutCursor, &VideoZoom::zoomOutCursor);
}

void ViewerWidget::scrollUp() {
    route(&ImageViewerV2::scrollUp, &VideoZoom::scrollUp);
}

void ViewerWidget::scrollDown() {
    route(&ImageViewerV2::scrollDown, &VideoZoom::scrollDown);
}

void ViewerWidget::scrollLeft() {
    route(&ImageViewerV2::scrollLeft, &VideoZoom::scrollLeft);
}

void ViewerWidget::scrollRight() {
    route(&ImageViewerV2::scrollRight, &VideoZoom::scrollRight);
}

void ViewerWidget::fitWindow() {
    route(&ImageViewerV2::setFitWindow, nullptr);
}

void ViewerWidget::fitWidth() {
    route(&ImageViewerV2::setFitWidth, nullptr);
}

void ViewerWidget::fitOriginal() {
    route(&ImageViewerV2::setFitOriginal, nullptr);
}

void ViewerWidget::fitWindowStretch() {
    route(&ImageViewerV2::setFitWindowStretch, nullptr);
}

void ViewerWidget::zoomLock() {
    route(&ImageViewerV2::setZoomLock, nullptr);
}

void ViewerWidget::toggleLockZoom() {
    route(&ImageViewerV2::toggleLockZoom, nullptr);
}

void ViewerWidget::toggleLockView() {
    route(&ImageViewerV2::toggleLockView, nullptr);
}

bool ViewerWidget::interactionEnabled() {
    return mInteractionEnabled;
}

bool ViewerWidget::showImage(std::unique_ptr<QPixmap> pixmap) {
    if(!pixmap)
        return false;
    stopPlayback();
    videoControls->hide();
    if(!enableImageViewer())
        return false;
    imageViewer->showImage(std::move(pixmap));
    hideCursorTimed(false);
    return true;
}

bool ViewerWidget::showAnimation(std::shared_ptr<QMovie> movie) {
    if(!movie)
        return false;
    stopPlayback();
    if(!enableImageViewer())
        return false;
    imageViewer->showAnimation(movie);
    hideCursorTimed(false);
    return true;
}

bool ViewerWidget::showVideo(QString file, VideoAlpha alpha) {
    stopPlayback();
    enableVideoPlayer();
    // The previous file's zoom level must not linger over this one.
    zoomIndicator->hide();
    videoPlayer->showVideo(file, alpha);
    hideCursorTimed(false);
    return true;
}

bool ViewerWidget::showAudio(QString file) {
    stopPlayback();
    videoControls->hide();
    enableAudioView();
    zoomIndicator->hide();
    applyAudioLoop();
    bool opened = audioView->open(file);
    // The cursor stays visible over audio (see hideCursor()), so undo an image's hiding of it.
    showCursor();
    return opened;
}

void ViewerWidget::restartAudio() {
    if(currentWidget != AUDIOPLAYER)
        return;
    audioView->seek(0);
    audioView->setPaused(false);
}

void ViewerWidget::stopAudio() {
    if(audioView)
        audioView->stop();
}

void ViewerWidget::setAudioPlaybackMode(AudioPlaybackMode mode) {
    mAudioMode = mode;
    if(audioView)
        audioView->setPlaybackMode(mode);
    applyAudioLoop();
}

// These two are for the folder view, which pauses what it covers. Not audio, which is there to be listened
// to while browsing; leaving the document view for another file is what stops it.
void ViewerWidget::stopPlayback() {
    if(currentWidget == IMAGEVIEWER && imageViewer->hasAnimation())
        imageViewer->stopAnimation();
    if(currentWidget == VIDEOPLAYER) {
        // stopping is visibly slower
        // videoPlayer->stop();
        videoPlayer->setPaused(true);
    }
}

void ViewerWidget::startPlayback() {
    if(currentWidget == IMAGEVIEWER && imageViewer->hasAnimation())
        imageViewer->startAnimation();
    if(currentWidget == VIDEOPLAYER) {
        // stopping is visibly slower
        // videoPlayer->stop();
        videoPlayer->setPaused(false);
    }
}

void ViewerWidget::setFitMode(ImageFitMode mode) {
    if(mode == FIT_WINDOW)
        fitWindow();
    else if(mode == FIT_WIDTH)
        fitWidth();
    else if(mode == FIT_ORIGINAL)
        fitOriginal();
    else if(mode == FIT_WINDOW_STRETCH)
        fitWindowStretch();
    else if(mode == FIT_ZOOM_LOCK)
        zoomLock();
}

ImageFitMode ViewerWidget::fitMode() {
    return imageViewer->fitMode();
}

void ViewerWidget::onScalingFinished(std::unique_ptr<QPixmap> scaled) {
    imageViewer->setScaledPixmap(std::move(scaled));
}

void ViewerWidget::closeImage() {
    mShowCount++;
    imageViewer->closeImage();
    videoPlayer->stop();
    // An emptied audio view is still a card full of controls that look live; with nothing open, the empty
    // image viewer is what shows, as after any other file. Not UNSET: route() would send zoom and the rest
    // to the hidden image viewer. Showing audio again re-enables the view, so a file closed only to be
    // renamed or moved comes back as before.
    if(currentWidget == AUDIOPLAYER) {
        stopAudio();
        disableAudioView();
        enableImageViewer();
    }
    showCursor();
}

void ViewerWidget::pauseResumePlayback() {
    if(currentWidget == VIDEOPLAYER)
        videoPlayer.get()->pauseResume();
    else if(currentWidget == AUDIOPLAYER)
        audioView->togglePaused();
    else if(imageViewer->hasAnimation())
        imageViewer->pauseResume();
}

void ViewerWidget::seek(int pos) {
    if(currentWidget == VIDEOPLAYER) {
        videoPlayer.get()->seek(pos);
    } else if(currentWidget == AUDIOPLAYER) {
        audioView->seek(pos);
    } else if(imageViewer->hasAnimation()) {
        imageViewer->stopAnimation();
        imageViewer->showAnimationFrame(pos);
    }
}

void ViewerWidget::seekRelative(int pos) {
    if(currentWidget == VIDEOPLAYER)
        videoPlayer.get()->seekRelative(pos);
    else if(currentWidget == AUDIOPLAYER)
        audioView->seekRelative(pos);
}

void ViewerWidget::seekBackward() {
    seekRelative(-10);
}

void ViewerWidget::seekForward() {
    seekRelative(10);
}

// Audio has no frames, so the frame-step keys nudge it by a few seconds: finer than the seek keys.
void ViewerWidget::frameStep() {
    if(currentWidget == VIDEOPLAYER)
        videoPlayer.get()->frameStep();
    else if(currentWidget == AUDIOPLAYER)
        audioView->seekRelative(5);
    else if(imageViewer->hasAnimation()) {
        imageViewer->stopAnimation();
        imageViewer->nextFrame();
    }
}

void ViewerWidget::frameStepBack() {
    if(currentWidget == VIDEOPLAYER)
        videoPlayer.get()->frameStepBack();
    else if(currentWidget == AUDIOPLAYER)
        audioView->seekRelative(-5);
    else if(imageViewer->hasAnimation()) {
        imageViewer->stopAnimation();
        imageViewer->prevFrame();
    }
}

void ViewerWidget::toggleMute() {
    if(currentWidget == VIDEOPLAYER) {
        videoPlayer->setMuted(!videoPlayer->muted());
        videoControls->onVideoMuted(videoPlayer->muted());
    } else if(currentWidget == AUDIOPLAYER) {
        audioView->toggleMute();
    }
}

void ViewerWidget::volumeUp() {
    if(currentWidget == VIDEOPLAYER)
        videoPlayer->volumeUp();
    else if(currentWidget == AUDIOPLAYER)
        audioView->volumeUp();
}

void ViewerWidget::volumeDown() {
    if(currentWidget == VIDEOPLAYER)
        videoPlayer->volumeDown();
    else if(currentWidget == AUDIOPLAYER)
        audioView->volumeDown();
}

bool ViewerWidget::isDisplaying() {
    if(currentWidget == IMAGEVIEWER && imageViewer->isDisplaying())
        return true;
    return currentWidget == VIDEOPLAYER || currentWidget == AUDIOPLAYER;
}

bool ViewerWidget::isShowingVideo() {
    return currentWidget == VIDEOPLAYER;
}

bool ViewerWidget::isShowingAudio() {
    return currentWidget == AUDIOPLAYER;
}

bool ViewerWidget::isAudioPlaying() {
    return currentWidget == AUDIOPLAYER && !audioView->isPaused();
}

bool ViewerWidget::isShowingMedia() {
    return currentWidget == VIDEOPLAYER || currentWidget == AUDIOPLAYER;
}

// Locks are an image thing; a video or an audio file never has one.
bool ViewerWidget::lockZoomEnabled() {
    return currentWidget == IMAGEVIEWER && imageViewer->lockZoomEnabled();
}

bool ViewerWidget::lockViewEnabled() {
    return currentWidget == IMAGEVIEWER && imageViewer->lockViewEnabled();
}

ScalingFilter ViewerWidget::scalingFilter() {
    return imageViewer->scalingFilter();
}

void ViewerWidget::mousePressEvent(QMouseEvent *event) {
    hideContextMenu();
    event->ignore();
}

void ViewerWidget::mouseReleaseEvent(QMouseEvent *event) {
    showCursor();
    hideCursorTimed(false);
    event->ignore();
}

void ViewerWidget::mouseMoveEvent(QMouseEvent *event) {
    mWaylandCursorWorkaround = false;
    if(!(event->buttons() & Qt::LeftButton) && !(event->buttons() & Qt::RightButton)) {
        showCursor();
        hideCursorTimed(true);
    }
    if(currentWidget == VIDEOPLAYER || (currentWidget == IMAGEVIEWER && imageViewer->hasAnimation())) {
        if(videoControlsArea().contains(event->pos()))
            videoControls->show();
        else
            videoControls->hide();
    }
    event->ignore();
}

void ViewerWidget::hideCursorTimed(bool restartTimer) {
    if(restartTimer || !cursorTimer.isActive())
        cursorTimer.start(CURSOR_HIDE_TIMEOUT_MS);
}

void ViewerWidget::hideCursor() {
    cursorTimer.stop();
    // ignore if we have something else open like settings window
    // and never over audio: the view is all controls, with no picture for the cursor to get in the way of
    if(!isDisplaying() || !isActiveWindow() || currentWidget == AUDIOPLAYER)
        return;
    // ignore when menu is up
    if(contextMenu && contextMenu->isVisible())
        return;
    if(settings->cursorAutohide()) {
        // force hide on wayland until we can get the cursor pos
        if(mWaylandCursorWorkaround) {
            setCursor(QCursor(Qt::BlankCursor));
            videoControls->hide();
        } else {
            QPoint posMapped = mapFromGlobal(QCursor::pos());
            // if(settings->enableClickZoneThing())
            //  ignore when we are hovering the click zone
            if(clickZoneOverlay->leftZone().contains(posMapped) || clickZoneOverlay->rightZone().contains(posMapped)) {
                return;
            }

            // only hide when we are under viewer or player widget
            QWidget *w = qApp->widgetAt(QCursor::pos());
            if(w && (w == imageViewer.get()->viewport() || w == videoPlayer->getPlayer().get())) {
                if(!videoControls->isVisible() || !videoControlsArea().contains(posMapped)) {
                    setCursor(QCursor(Qt::BlankCursor));
                    videoControls->hide();
                }
            }
        }
    }
}

QRect ViewerWidget::videoControlsArea() {
    QRect vcontrolsRect;
    if(settings->panelEnabled() && settings->panelPosition() == PANEL_BOTTOM)
        vcontrolsRect = QRect(0, 0, width(), 160); // inverted (top)
    else
        vcontrolsRect = QRect(0, height() - 160, width(), height());
    return vcontrolsRect;
}

// click zone input crutch
// --
// we can't process mouse events in the overlay
// cause they won't propagate to the ImageViewer, only to overlay's container (this widget)
// so we just grab them before they reach ImageViewer and do the needful
bool ViewerWidget::eventFilter(QObject * /*object*/, QEvent *event) {
    // catch press and doubleclick
    // force doubleclick to act as press event for click zones
    if(event->type() == QEvent::MouseButtonPress || event->type() == QEvent::MouseButtonDblClick) {
        // disable feature for very small windows
        if(width() <= 250)
            return false;

        auto mouseEvent = dynamic_cast<QMouseEvent *>(event);
        if(mouseEvent->button() != Qt::LeftButton || mouseEvent->modifiers()) {
            clickZoneOverlay->disableHighlight();
            return false;
        }
        if(clickZoneOverlay->leftZone().contains(mouseEvent->pos())) {
            clickZoneOverlay->setPressed(true);
            clickZoneOverlay->highlightLeft();
            imageViewer.get()->disableDrags();
            actionManager->invokeAction("prevImage");
            return true; // do not pass the event to imageViewer
        }
        if(clickZoneOverlay->rightZone().contains(mouseEvent->pos())) {
            clickZoneOverlay->setPressed(true);
            clickZoneOverlay->highlightRight();
            imageViewer.get()->disableDrags();
            actionManager->invokeAction("nextImage");
            return true;
        }
    }
    // right click produces QEvent::ContextMenu instead of QEvent::MouseButtonPress
    // this is NOT a QMouseEvent
    if(event->type() == QEvent::ContextMenu) {
        clickZoneOverlay->disableHighlight();
        return false;
    }

    if(event->type() == QEvent::MouseButtonRelease) {
        clickZoneOverlay->setPressed(false);
        imageViewer.get()->enableDrags();
    }

    if(event->type() == QEvent::MouseMove || event->type() == QEvent::Enter) {
        QPoint mousePos;
        if(event->type() == QEvent::MouseMove) {
            auto mouseEvent = dynamic_cast<QMouseEvent *>(event);
            mousePos = mouseEvent->pos();
            if(mouseEvent->buttons())
                return false;
        } else {
            auto enterEvent = dynamic_cast<QEnterEvent *>(event);
            mousePos = enterEvent->position().toPoint();
        }
        if(clickZoneOverlay->leftZone().contains(mousePos)) {
            clickZoneOverlay->setPressed(false);
            clickZoneOverlay->highlightLeft();
            setCursor(Qt::PointingHandCursor);
            return true;
        } else if(clickZoneOverlay->rightZone().contains(mousePos)) {
            clickZoneOverlay->setPressed(false);
            clickZoneOverlay->highlightRight();
            setCursor(Qt::PointingHandCursor);
            return true;
        } else {
            clickZoneOverlay->disableHighlight();
            setCursor(Qt::ArrowCursor);
        }
    }

    if(event->type() == QEvent::Leave) {
        clickZoneOverlay->disableHighlight();
        setCursor(Qt::ArrowCursor);
    }

    return false; // send event to imageViewer / videoplayer
}

void ViewerWidget::showCursor() {
    cursorTimer.stop();
    if(cursor().shape() == Qt::BlankCursor)
        setCursor(QCursor(Qt::ArrowCursor));
}

void ViewerWidget::showContextMenu() {
    QPoint pos = cursor().pos();
    showContextMenu(pos);
}

void ViewerWidget::showContextMenu(QPoint pos) {
    if(isVisible() && interactionEnabled()) {
        if(!contextMenu) {
            contextMenu.reset(new ContextMenu(this));
            connect(contextMenu.get(), &ContextMenu::showScriptSettings, this, &ViewerWidget::showScriptSettings);
        }
        contextMenu->setFileEntriesEnabled(isDisplaying());
        // Rotate, crop, print and the rest would do nothing to an audio file.
        contextMenu->setImageEntriesEnabled(isDisplaying() && currentWidget != AUDIOPLAYER);
        if(!contextMenu->isVisible())
            contextMenu->showAt(pos);
        else
            contextMenu->hide();
    }
}

void ViewerWidget::onFullscreenModeChanged(bool mode) {
    imageViewer->onFullscreenModeChanged(mode);
    videoPlayer->onFullscreenModeChanged(mode);
    if(audioView)
        audioView->onFullscreenModeChanged(mode);
    mIsFullscreen = mode;
}

void ViewerWidget::readSettings() {
    videoControls->onVideoMuted(!settings->playVideoSounds());
    // On the audio view itself and not its children: the zones are in the watched widget's coordinates,
    // and only it shares this widget's. Its controls see their own clicks first and keep them.
    if(settings->clickableEdges()) {
        imageViewer->viewport()->installEventFilter(this);
        videoPlayer->installEventFilter(this);
        if(audioView)
            audioView->installEventFilter(this);
        clickZoneOverlay->show();
    } else {
        imageViewer->viewport()->removeEventFilter(this);
        videoPlayer->removeEventFilter(this);
        if(audioView)
            audioView->removeEventFilter(this);
        imageViewer.get()->enableDrags();
        clickZoneOverlay->hide();
    }
}

void ViewerWidget::setLoopPlayback(bool mode) {
    mLoopPlayback = mode;
    imageViewer->setLoopPlayback(mode);
    videoPlayer->setLoopPlayback(mode);
    applyAudioLoop();
}

void ViewerWidget::hideContextMenu() {
    if(contextMenu)
        contextMenu->hide();
}

void ViewerWidget::hideEvent(QHideEvent *event) {
    QWidget::hideEvent(event);
    hideContextMenu();
}

// block native tab-switching so we can use it in shortcuts
bool ViewerWidget::focusNextPrevChild(bool /*mode*/) {
    return false;
}

void ViewerWidget::keyPressEvent(QKeyEvent *event) {
    event->accept();
    if(currentWidget == VIDEOPLAYER && event->key() == Qt::Key_Space) {
        videoPlayer->pauseResume();
        return;
    }
    if(currentWidget == AUDIOPLAYER && event->key() == Qt::Key_Space) {
        audioView->togglePaused();
        return;
    }
    if(currentWidget == IMAGEVIEWER && imageViewer->isDisplaying()) {
        // switch to fitWidth via up arrow
        if(ShortcutBuilder::fromEvent(event) == "Up" && !actionManager->actionForShortcut("Up").isEmpty()) {
            if(imageViewer->fitMode() == FIT_WINDOW && imageViewer->scaledImageFits()) {
                imageViewer->setFitWidth();
                return;
            }
        }
    }
    actionManager->processEvent(event);
}

void ViewerWidget::leaveEvent(QEvent *event) {
    QWidget::leaveEvent(event);
    videoControls->hide();
}
