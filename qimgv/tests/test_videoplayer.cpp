// The video player, that is the real plugin with libmpv behind it. mpv shows nothing without OpenGL, so this is skipped
// where there is none, as on the build servers. No window is ever shown.
#include <QtTest>
#include <QElapsedTimer>
#include <QLibrary>
#include <QOffscreenSurface>
#include <QOpenGLContext>
#include <QOpenGLWidget>
#include <memory>

#include "videoplayer.h"

class Test_VideoPlayer : public QObject {
    Q_OBJECT

private slots:
    void initTestCase();
    void stepBackBeforeFirstPicture();

private:
    VideoPlayer *(*createPlayer)() = nullptr;
};

void Test_VideoPlayer::initTestCase() {
    QStandardPaths::setTestModeEnabled(true);
    QOffscreenSurface surface;
    surface.create();
    QOpenGLContext gl;
    // mpv needs version 2.1. Without a graphics driver Windows has 1.1.
    if(!gl.create() || !gl.makeCurrent(&surface) || gl.format().version() < qMakePair(2, 1))
        QSKIP("no OpenGL that mpv could draw with");
    gl.doneCurrent();
    QLibrary plugin(QStringLiteral(QIMGV_TEST_PLAYER_PLUGIN));
    createPlayer = reinterpret_cast<decltype(createPlayer)>(plugin.resolve("CreatePlayerWidget"));
    QVERIFY2(createPlayer, qPrintable(plugin.errorString()));
}

// This crashed the program, but only with the first video after its start. Every test of it needs a new player.
void Test_VideoPlayer::stepBackBeforeFirstPicture() {
    std::unique_ptr<VideoPlayer> player(createPlayer());
    // By name, as the plugin has a copy of VideoPlayer of its own.
    QSignalSpy paused(player.get(), SIGNAL(videoPaused(bool)));
    QSignalSpy shown(player.get(), SIGNAL(videoSizeChanged(QSize)));
    // This is what mpv draws in. Asking for the picture has it draw without a window.
    auto *const screen = player->findChild<QOpenGLWidget *>();
    QVERIFY(screen);
    screen->grabFramebuffer();

    QVERIFY(player->showVideo(QStringLiteral(QIMGV_TEST_DATA_DIR "/alpha/vp8-alpha.webm"), VideoAlpha::None));
    // Nothing happens until there is a picture. Then it works, which shows in that it pauses the video.
    const auto isPaused = [&paused] { return !paused.isEmpty() && paused.last()[0].toBool(); };
    QElapsedTimer time;
    time.start();
    while(!isPaused() && time.elapsed() < 10000) {
        player->frameStepBack();
        screen->grabFramebuffer();
        QTest::qWait(1);
    }
    QVERIFY(isPaused());
    QTRY_COMPARE(shown.count(), 1);
    QCOMPARE(shown[0][0].toSize(), QSize(64, 64));
}

QTEST_MAIN(Test_VideoPlayer)
#include "test_videoplayer.moc"
