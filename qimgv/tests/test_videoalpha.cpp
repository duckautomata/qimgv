// Transparent videos, by way of their thumbnails: the mpv program makes them, and it takes the same options as the
// player does to bring out the alpha channel. Skipped where there is no such program.
#include <QtTest>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QProcess>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QStandardPaths>
#include <QTemporaryDir>

#include "components/cache/thumbnailcache.h"
#include "components/thumbnailer/thumbnailerrunnable.h"
#include "settings.h"
#include "sourcecontainers/documentinfo.h"

class Test_VideoAlpha : public QObject {
    Q_OBJECT

private slots:
    void initTestCase();
    void thumbnail_data();
    void thumbnail();
    void opaqueVideoStaysOpaque();
    void onBlackIfAlphaCannotBeDecoded();
    void thumbnailOnBlackIsMadeAgain();
    void optionsOnlyForThePlayer();

private:
    QString mpvInfo; // its version and that of ffmpeg's libraries, and the decoders it has
};

namespace {

// What the videos in data/alpha show from left to right.
QList<QColor> const kTransparent = {QColor(0, 0, 0, 0), QColor(255, 0, 0, 128), QColor(255, 0, 0)};
// The same with an alpha channel that is lost, after the colours have been multiplied by it.
QList<QColor> const kLost = {QColor(0, 0, 0), QColor(128, 0, 0), QColor(255, 0, 0)};

QString dataPath(QString const &name) {
    return QStringLiteral(QIMGV_TEST_DATA_DIR) + QLatin1Char('/') + name;
}

QImage thumbnailOf(ThumbnailCache *cache, QString const &path, int size) {
    auto const thumbnail = ThumbnailerRunnable::generate(cache, path, size, false, false);
    return thumbnail && thumbnail->pixmap() ? thumbnail->pixmap()->toImage() : QImage();
}

// One color in each part of the picture, give or take what encoding does to it.
void check(QImage const &image, QList<QColor> const &colors) {
    QCOMPARE(image.size(), QSize(32, 32));
    int const places[] = {6, 16, 26};
    for(int i = 0; i < 3; i++) {
        QColor const is = image.pixelColor(places[i], 16), should = colors[i];
        auto const near = [](int a, int b) { return qAbs(a - b) <= 8; };
        QVERIFY2(near(is.alpha(), should.alpha()) &&
                     (should.alpha() == 0 || (near(is.red(), should.red()) && near(is.green(), should.green()) &&
                                              near(is.blue(), should.blue()))),
                 qPrintable(is.name(QColor::HexArgb) + " instead of " + should.name(QColor::HexArgb)));
    }
}

} // namespace

void Test_VideoAlpha::initTestCase() {
    // Keep the test out of the developer's real config directory.
    QStandardPaths::setTestModeEnabled(true);
    QCoreApplication::setOrganizationName("qimgv-test");
    QCoreApplication::setApplicationName("qimgv-videoalpha-test");
    settings = Settings::getInstance();
    QVERIFY(settings != nullptr);
    QString const mpv = QStandardPaths::findExecutable("mpv");
    if(mpv.isEmpty())
        QSKIP("no mpv program on this system");
    settings->setMpvBinary(mpv);
    QCOMPARE(settings->mpvBinary(), mpv);
    for(char const *option : {"--version", "--vd=help"}) {
        QProcess process;
        process.start(mpv, {"--no-config", option});
        process.waitForFinished();
        mpvInfo += QString::fromLocal8Bit(process.readAllStandardOutput());
    }
    if(!mpvInfo.contains(" libvpx-vp9 "))
        QSKIP("the mpv program does not run, or its ffmpeg was built without libvpx");
}

void Test_VideoAlpha::thumbnail_data() {
    QTest::addColumn<QString>("file");
    QTest::addColumn<QList<QColor>>("colors");
    QTest::newRow("vp9") << "vp9-alpha.webm" << kTransparent;
    // Jumping to the place of the thumbnail passes the only keyframe of its alpha channel.
    QTest::newRow("vp8") << "vp8-alpha.webm" << kTransparent;
    QTest::newRow("hevc") << "hevc-alpha.mov" << kTransparent;
    QTest::newRow("hevc copied by ffmpeg") << "hevc-alpha-copied.mp4" << kLost;
}

void Test_VideoAlpha::thumbnail() {
    QFETCH(QString, file);
    QFETCH(QList<QColor>, colors);
    if(file.startsWith("hevc") && !mpvInfo.contains(" hevc - "))
        QSKIP("ffmpeg was built without a decoder for HEVC, as Fedora's is");
    // That is ffmpeg 9. By the library, as the version of ffmpeg itself is no number for a build of the day.
    if(file == "hevc-alpha.mov" && QRegularExpression("libavcodec +(\\d+)").match(mpvInfo).captured(1).toInt() < 63)
        QSKIP("to mpv, ffmpeg gives the alpha channel of HEVC since version 9");
    check(thumbnailOf(nullptr, dataPath("alpha/" + file), 32), colors);
}

void Test_VideoAlpha::opaqueVideoStaysOpaque() {
    QImage const image = thumbnailOf(nullptr, dataPath("audio/vp8-video.webm"), 16);
    QCOMPARE(image.size(), QSize(16, 16));
    QVERIFY(!image.hasAlphaChannel());
}

void Test_VideoAlpha::onBlackIfAlphaCannotBeDecoded() {
    QFile video(dataPath("alpha/vp9-alpha.webm"));
    QVERIFY(video.open(QIODevice::ReadOnly));
    QByteArray bytes = video.readAll();
    // The second keyframe is the first one's alpha channel. It gets half the width, which stands behind the three bytes
    // that all of them have and half a byte more.
    QByteArray const start = QByteArray::fromHex("498342");
    qsizetype const alpha = bytes.indexOf(start, bytes.indexOf(start) + 1);
    QVERIFY(alpha > 0);
    QCOMPARE(bytes.mid(alpha + 3, 3).toHex().mid(1, 4), QByteArray("003f"));
    bytes[alpha + 4] = '\x01';

    QTemporaryDir dir;
    QFile broken(dir.filePath("broken.webm"));
    QVERIFY(broken.open(QIODevice::WriteOnly));
    broken.write(bytes);
    broken.close();
    QCOMPARE(DocumentInfo(broken.fileName()).videoAlpha(), VideoAlpha::Vp9);
    QColor const red(255, 0, 0);
    check(thumbnailOf(nullptr, broken.fileName(), 32), {red, red, red});
}

// Versions up to 2.1.2 showed these videos on black, and the thumbnails they made are still in the cache.
void Test_VideoAlpha::thumbnailOnBlackIsMadeAgain() {
    QTemporaryDir dir;
    QString const path = dir.filePath("clip.webm");
    QVERIFY(QFile::copy(dataPath("alpha/vp9-alpha.webm"), path));
    ThumbnailCache cache;
    int const size = 32;
    QString const id = QString::fromLatin1(
        QCryptographicHash::hash((path + QString::number(size)).toUtf8(), QCryptographicHash::Md5).toHex());
    auto const cleanup = qScopeGuard([&] { QFile::remove(cache.thumbnailPath(id)); });

    QImage old(size, size, QImage::Format_RGB32);
    old.fill(Qt::black);
    old.setText("originalWidth", "64");
    old.setText("originalHeight", "64");
    old.setText("lastModified", QString::number(QFileInfo(path).lastModified().toMSecsSinceEpoch()));
    cache.saveThumbnail(&old, id);
    QVERIFY(cache.exists(id));
    check(thumbnailOf(&cache, path, size), kTransparent);

    // Only once: the new one is taken from the cache, as the changed color shows.
    std::unique_ptr<QImage> stored(cache.readThumbnail(id));
    QVERIFY(stored);
    QImage marked = *stored;
    marked.fill(Qt::yellow);
    cache.saveThumbnail(&marked, id);
    QCOMPARE(thumbnailOf(&cache, path, size).pixelColor(16, 16), QColor(Qt::yellow));

    // Another mpv may bring out more of them.
    marked.setText("mpvModified", "1");
    cache.saveThumbnail(&marked, id);
    check(thumbnailOf(&cache, path, size), kTransparent);
}

// What no thumbnail shows, as the program decodes on the CPU anyway and converts the quick way.
void Test_VideoAlpha::optionsOnlyForThePlayer() {
    for(VideoAlpha alpha :
        {VideoAlpha::Vp8, VideoAlpha::Vp9, VideoAlpha::Vp9Apart, VideoAlpha::Hevc, VideoAlpha::HevcPremultiplied})
        QCOMPARE(mpvAlphaOptions(alpha).value("hwdec").toString(), QString("no"));
    // Of this kind there is no video here: it takes the decoder of VP9 and the seeks of VP8.
    QVariantMap apart = mpvAlphaOptions(VideoAlpha::Vp8);
    apart["vd"] = mpvAlphaOptions(VideoAlpha::Vp9)["vd"];
    QCOMPARE(mpvAlphaOptions(VideoAlpha::Vp9Apart), apart);

    if(!mpvInfo.contains(" hevc - "))
        QSKIP("ffmpeg was built without a decoder for HEVC, as Fedora's is");
    QTemporaryDir dir;
    QString const picture = dir.filePath("picture.png");
    QProcess process;
    process.start(settings->mpvBinary(), {"--no-config", "--no-terminal", "--frames=1", "--o=" + picture,
                                          "--vf=" + mpvAlphaOptions(VideoAlpha::HevcLost).value("vf").toString(),
                                          dataPath("alpha/hevc-alpha-copied.mp4")});
    QVERIFY(process.waitForFinished());
    check(QImage(picture).scaled(32, 32), kLost);
}

QTEST_MAIN(Test_VideoAlpha)
#include "test_videoalpha.moc"
