#pragma once

#include <QtCore/QMetaObject>
#include <QOpenGLWidget>
#include <QOpenGLContext>
#include <QOpenGLFramebufferObject>

#include <mpv/client.h>
#include <mpv/render_gl.h>
#include "qthelper.hpp"

#include <QDebug>
#include <QColor>
#include <QPainter>
#include <QPixmap>
#include <ctime>
#include <QSurfaceFormat>
#include <QTimer>
#include "mpvplacement.h"
#include "staleframecover.h"
#include "videoalpha.h"

class MpvWidget Q_DECL_FINAL : public QOpenGLWidget {
    Q_OBJECT
public:
    MpvWidget(QWidget *parent = nullptr, Qt::WindowFlags f = Qt::Widget);
    ~MpvWidget() override;

    void command(const QVariant &params);
    // "loadfile" / "stop", plus hiding the previous file's last frame until there is a frame of the
    // new one to show. See paintGL().
    void loadFile(const QString &file, VideoAlpha alpha);
    void stop();
    void seekRelative(int seconds);
    void frameStepBack();
    void setProperty(const QString &name, const QVariant &value);
    QVariant getProperty(const QString &name) const;
    // Related to this:
    // https://github.com/gnome-mpv/gnome-mpv/issues/245
    // Let's hope this wont break more than it fixes
    int width() const { return static_cast<int>(QOpenGLWidget::width() * this->devicePixelRatioF()); }
    int height() const { return static_cast<int>(QOpenGLWidget::height() * this->devicePixelRatioF()); }
    void setMuted(bool mode);
    void setRepeat(bool mode);
    // Colour transparent video is composited onto. See paintGL().
    void setBackgroundColor(QColor color);
    void setTransparencyGrid(QPixmap const &tile);
    void setVideoPlacement(MpvPlacementOptions const &placement);

    // Returns the QSurfaceFormat qimgv must install before the first
    // QOpenGLWidget is created, so that video with an alpha channel
    // composites against the app background instead of rendering on black.
    static QSurfaceFormat surfaceFormat();
    bool muted();
    int volume();
    void setVolume(int vol);

signals:
    void durationChanged(int value);
    void positionChanged(int value);
    void videoPaused(bool);
    void playbackFinished();
    void videoSizeChanged(QSize size);
    void viewportResized(QSize devicePixels);

protected:
    void initializeGL() override;
    void paintGL() override;
    void resizeEvent(QResizeEvent *event) override;
    bool event(QEvent *event) override;

private:
    void renderMpv(QSize target);
    void requestVideoSize();
    void onVideoSizeReply(mpv_event *event);
    QColor mBackgroundColor = Qt::black;
    QPixmap mTransparencyGrid;

    void onVideoSettled();

    StaleFrameCover mCover;
    // The file that plays, for another try without its alpha channel.
    QString mFile;
    VideoAlpha mAlpha = VideoAlpha::None;
    int64_t mEntryId = StaleFrameCover::kNoEntry;
    // In seconds, 0 until known. -1 if the file does not say it: then mpv gives what it has read so far, which grows.
    double mLength = 0;
    // Whether mpv gets the alpha channel of HEVC at all.
    bool mHevcAlpha = true;
    // Last size emitted; empty means there is no picture.
    QSize mVideoSize;
    // Whether mpv has shown any picture yet, of whatever file. See frameStepBack().
    bool mHadPicture = false;
    MpvPlacementOptions mPlacement;
    // True once all four sets for mPlacement are queued; a failed enqueue or an error reply clears it,
    // so the next setVideoPlacement() sends them again. Lets a drag skip repeats of one placement.
    bool mPlacementApplied = false;
    // Asynchronous placement sets mpv has not answered yet.
    int mPlacementReplies = 0;
    // The cover stays up after mCover says it can come down until those have landed; see
    // onVideoSettled().
    bool mHoldCover = false;
    // See paintGL().
    bool mRelayout = false;

private slots:
    void on_mpv_events();
    void maybeUpdate();

private:
    void handle_mpv_event(mpv_event *event);
    static void on_update(void *ctx);

    // Both must be null-initialized: the destructor may run without
    // initializeGL() ever having been called (plugin loaded, never shown).
    mpv_handle *mpv = nullptr;
    mpv_render_context *mpv_gl = nullptr;
};
