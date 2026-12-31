// A stand-in for player_mpv.dll in test_startup.cpp, as that needs a graphics driver. Like the real one, it repeats a
// video unless told otherwise, and reports the end of one that cannot be played as well, here an empty file. What it
// was told to show it writes to shown.txt next to the program.
#include <QCoreApplication>
#include <QFile>
#include <QFileInfo>
#include <QThread>
#include <QTimer>

#include "videoplayer.h"

class StartupPlayer : public VideoPlayer {
public:
    StartupPlayer() {
        QThread::msleep(300); // the real one takes its time as well
        connect(&end, &QTimer::timeout, this, [this] {
            if(broken || !loop) {
                end.stop();
                emit playbackFinished();
            }
        });
    }
    bool showVideo(QString file, VideoAlpha alpha) override {
        QFile shown(QCoreApplication::applicationDirPath() + "/shown.txt");
        if(shown.open(QIODevice::Append))
            shown.write(QStringLiteral("%1 %2\n").arg(QFileInfo(file).fileName()).arg(int(alpha)).toUtf8());
        broken = QFileInfo(file).size() == 0;
        end.start(broken ? 0 : 2000);
        return true;
    }
    void setPaused(bool mode) override {
        if(mode)
            end.stop();
    }
    void setLoopPlayback(bool mode) override { loop = mode; }

    void seek(int) override {}
    void seekRelative(int) override {}
    void pauseResume() override {}
    void frameStep() override {}
    void frameStepBack() override {}
    void stop() override { end.stop(); }
    void setMuted(bool) override {}
    bool muted() override { return true; }
    void volumeUp() override {}
    void volumeDown() override {}
    void setVolume(int) override {}
    int volume() override { return 0; }
    void setVideoUnscaled(bool) override {}

private:
    QTimer end;
    bool loop = true;
    bool broken = false;
};

extern "C" Q_DECL_EXPORT VideoPlayer *CreatePlayerWidget() {
    return new StartupPlayer;
}
