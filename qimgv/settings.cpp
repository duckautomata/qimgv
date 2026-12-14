#include "settings.h"
#include <QBuffer>

Settings *settings = nullptr;

// Both helpers are for the non-Linux config path only. Linux keeps its config
// in XDG locations by convention and installs to read-only prefixes, so there
// is nothing there to detect and no portable layout to honour -- guarded rather
// than left dead, since the Linux build treats an unused function as an error.
#if !defined(__linux__) && !defined(__FreeBSD__)

// qimgv is portable when a "conf" directory sits next to the executable. That
// is exactly what the released zip ships, so unpacking it anywhere keeps every
// file the app writes inside that one folder -- and an existing portable setup
// keeps working untouched after an upgrade.
//
// An installed copy has no such directory and uses the platform's per-user
// locations instead. That is what makes installing to a read-only prefix
// possible at all: Program Files is not writable by a standard user, and on
// macOS applicationDirPath() points inside qimgv.app/Contents/MacOS, where
// writing would break the bundle's signature.
static bool portableMode() {
    static bool const portable = QDir(QCoreApplication::applicationDirPath() + "/conf").exists();
    return portable;
}

// Per-user config directory, used when not running portable. Deliberately
// GenericConfigLocation + applicationName() rather than AppConfigLocation:
// organizationName and applicationName are both "qimgv", and Qt would build
// that into a doubled qimgv/qimgv path. Mirrors how setupCache() has always
// derived the cache directory.
static QString userConfigDir() {
    QString dir = QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation);
    if(dir.isEmpty())
        dir = QDir::homePath() + "/.config";
    return dir + "/" + QCoreApplication::applicationName();
}

#else

static bool portableMode() {
    return false;
}

#endif

Settings::Settings(QObject *parent) : QObject(parent) {
#if defined(__linux__) || defined(__FreeBSD__)
    // config files
    QSettings::setDefaultFormat(QSettings::NativeFormat);
    settingsConf = new QSettings();
    stateConf = new QSettings(QCoreApplication::organizationName(), "savedState");
    themeConf = new QSettings(QCoreApplication::organizationName(), "theme");
#else
    QString confPath = portableMode() ? QApplication::applicationDirPath() + "/conf" : userConfigDir();
    mConfDir = new QDir(confPath);
    mConfDir->mkpath(confPath);
    settingsConf =
        new QSettings(mConfDir->absolutePath() + "/" + qApp->applicationName() + ".ini", QSettings::IniFormat);
    stateConf = new QSettings(mConfDir->absolutePath() + "/savedState.ini", QSettings::IniFormat);
    themeConf = new QSettings(mConfDir->absolutePath() + "/theme.ini", QSettings::IniFormat);
#endif
    fillVideoFormats();
    fillAudioFormats();
#ifdef USE_MPV
    mVideoPlayback = settingsConf->value("videoPlayback", true).toBool();
    mAudioPlayback = settingsConf->value("audioPlayback", true).toBool();
#else
    mVideoPlayback = false;
    mAudioPlayback = false;
#endif
}
//------------------------------------------------------------------------------
Settings::~Settings() {
    saveTheme();
    delete mThumbCacheDir;
    delete mTmpDir;
    delete settingsConf;
    delete stateConf;
    delete themeConf;
}
//------------------------------------------------------------------------------
Settings *Settings::getInstance() {
    if(!settings) {
        settings = new Settings();
        settings->setupCache();
        settings->loadTheme();
    }
    return settings;
}
//------------------------------------------------------------------------------
void Settings::setupCache() {
    QString cacheLocation;
    if(portableMode()) {
        // Self-contained: everything stays beside the executable, and the
        // cacheDir override is deliberately ignored so the folder stays movable.
        cacheLocation = QApplication::applicationDirPath() + "/cache";
    } else {
        QString genericCacheLocation = QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation);
        if(genericCacheLocation.isEmpty())
            genericCacheLocation = QDir::homePath() + "/.cache";
        genericCacheLocation.append("/" + QApplication::applicationName());
        cacheLocation = settings->settingsConf->value("cacheDir", genericCacheLocation).toString();
    }
    mTmpDir = new QDir(cacheLocation);
    mTmpDir->mkpath(mTmpDir->absolutePath());
    QFileInfo dirTest(mTmpDir->absolutePath());
    if(!dirTest.isDir() || !dirTest.isWritable() || !dirTest.exists()) {
        // fallback. Used to be Linux-only, but an installed copy can just as
        // easily be pointed at somewhere unwritable on any platform.
        qDebug() << "Error: cache dir is not writable" << mTmpDir->absolutePath();
        QString fallback = QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation);
        if(fallback.isEmpty())
            fallback = QDir::homePath() + "/.cache";
        fallback.append("/" + QApplication::applicationName());
        qDebug() << "Trying to use" << fallback << "instead";
        mTmpDir->setPath(fallback);
        mTmpDir->mkpath(mTmpDir->absolutePath());
    }
    // Portable keeps thumbnails a sibling of cache/, which is the layout the
    // released zip has always shipped; elsewhere they live inside it.
    QString thumbPath =
        portableMode() ? QApplication::applicationDirPath() + "/thumbnails" : mTmpDir->absolutePath() + "/thumbnails";
    mThumbCacheDir = new QDir(thumbPath);
    mThumbCacheDir->mkpath(mThumbCacheDir->absolutePath());
}
//------------------------------------------------------------------------------
void Settings::sync() {
    settings->settingsConf->sync();
    settings->stateConf->sync();
}
//------------------------------------------------------------------------------
QString Settings::thumbnailCacheDir() {
    return mThumbCacheDir->path() + "/";
}
//------------------------------------------------------------------------------
QString Settings::tmpDir() {
    return mTmpDir->path() + "/";
}
//------------------------------------------------------------------------------
// this here is temporarily, will be moved to some sort of theme manager class
void Settings::loadStylesheet() {
    // stylesheet template file
    QFile file(":/res/styles/style-template.qss");
    if(file.open(QFile::ReadOnly)) {
        QString styleSheet = QLatin1String(file.readAll());

        // --- color scheme ---------------------------------------------
        auto colors = settings->colorScheme();
        // tint color for system windows
        QPalette p;
        QColor sys_text = p.text().color();
        QColor sys_window = p.window().color();
        QColor sys_window_tinted, sys_window_tinted_lc, sys_window_tinted_lc2, sys_window_tinted_hc,
            sys_window_tinted_hc2;
        if(sys_window.valueF() <= 0.45f) {
            // dark system theme
            sys_window_tinted_lc2.setHsv(sys_window.hue(), sys_window.saturation(), sys_window.value() + 6);
            sys_window_tinted_lc.setHsv(sys_window.hue(), sys_window.saturation(), sys_window.value() + 14);
            sys_window_tinted.setHsv(sys_window.hue(), sys_window.saturation(), sys_window.value() + 20);
            sys_window_tinted_hc.setHsv(sys_window.hue(), sys_window.saturation(), sys_window.value() + 35);
            sys_window_tinted_hc2.setHsv(sys_window.hue(), sys_window.saturation(), sys_window.value() + 50);
        } else {
            // light system theme
            sys_window_tinted_lc2.setHsv(sys_window.hue(), sys_window.saturation(), sys_window.value() - 6);
            sys_window_tinted_lc.setHsv(sys_window.hue(), sys_window.saturation(), sys_window.value() - 14);
            sys_window_tinted.setHsv(sys_window.hue(), sys_window.saturation(), sys_window.value() - 20);
            sys_window_tinted_hc.setHsv(sys_window.hue(), sys_window.saturation(), sys_window.value() - 35);
            sys_window_tinted_hc2.setHsv(sys_window.hue(), sys_window.saturation(), sys_window.value() - 50);
        }

        // --- widget sizes ---------------------------------------------
        auto fnt = QGuiApplication::font();
        QFontMetrics fm(fnt);
        // todo: use precise values for ~9-11 point sizes
        int font_small = qMax((int)(fnt.pointSize() * 0.9f), 8);
        int font_large = (int)(fnt.pointSize() * 1.8f);
        int text_height = fm.height();
        int text_padding = (int)(text_height * 0.10f);
        int text_padding_large = (int)(text_height * 0.25f);

        // folderview top panel item sizes
        int top_panel_v_margin = 4;
        // ensure at least 4px so its not too thin
        int top_panel_text_padding = qMax(text_padding, 4);
        // scale with font, 38px base size
        int top_panel_height = qMax((text_height + top_panel_text_padding * 2 + top_panel_v_margin * 2), 38);

        // overlay headers
        // 32px base size
        int overlay_header_size = qMax(text_height + text_padding * 2, 30);

        // todo
        int button_height = text_height + text_padding_large * 2;

        // pseudo-dpi to scale some widget widths
        int text_height_base = 22;
        qreal pDpr = qMax(((qreal)(text_height) / text_height_base), 1.0);
        int context_menu_width = 212 * pDpr;
        int context_menu_button_height = 32 * pDpr;
        int rename_overlay_width = 380 * pDpr;

        // qDebug()<< "dpr=" << qApp->devicePixelRatio() << "pDpr=" << pDpr;

        // --- write variables into stylesheet --------------------------
        styleSheet.replace("%font_small%", QString::number(font_small) + "pt");
        styleSheet.replace("%font_large%", QString::number(font_large) + "pt");
        styleSheet.replace("%button_height%", QString::number(button_height) + "px");
        styleSheet.replace("%top_panel_height%", QString::number(top_panel_height) + "px");
        styleSheet.replace("%overlay_header_size%", QString::number(overlay_header_size) + "px");
        styleSheet.replace("%context_menu_width%", QString::number(context_menu_width) + "px");
        styleSheet.replace("%context_menu_button_height%", QString::number(context_menu_button_height) + "px");
        styleSheet.replace("%rename_overlay_width%", QString::number(rename_overlay_width) + "px");

        styleSheet.replace("%icontheme%", "light");
        // Qt::Popup can't do transparency under windows, use square window
#ifdef _WIN32
        styleSheet.replace("%contextmenu_border_radius%", "0px");
#else
        styleSheet.replace("%contextmenu_border_radius%", "3px");
#endif
        styleSheet.replace("%sys_window%", sys_window.name());
        styleSheet.replace("%sys_window_tinted%", sys_window_tinted.name());
        styleSheet.replace("%sys_window_tinted_lc%", sys_window_tinted_lc.name());
        styleSheet.replace("%sys_window_tinted_lc2%", sys_window_tinted_lc2.name());
        styleSheet.replace("%sys_window_tinted_hc%", sys_window_tinted_hc.name());
        styleSheet.replace("%sys_window_tinted_hc2%", sys_window_tinted_hc2.name());
        styleSheet.replace("%sys_text_secondary_rgba%", "rgba(" + QString::number(sys_text.red()) + "," +
                                                            QString::number(sys_text.green()) + "," +
                                                            QString::number(sys_text.blue()) + ",50%)");

        styleSheet.replace("%button%", colors.button.name());
        styleSheet.replace("%button_hover%", colors.button_hover.name());
        styleSheet.replace("%button_pressed%", colors.button_pressed.name());
        styleSheet.replace("%panel_button%", colors.panel_button.name());
        styleSheet.replace("%panel_button_hover%", colors.panel_button_hover.name());
        styleSheet.replace("%panel_button_pressed%", colors.panel_button_pressed.name());
        styleSheet.replace("%widget%", colors.widget.name());
        styleSheet.replace("%widget_border%", colors.widget_border.name());
        styleSheet.replace("%folderview%", colors.folderview.name());
        styleSheet.replace("%folderview_topbar%", colors.folderview_topbar.name());
        styleSheet.replace("%folderview_hc%", colors.folderview_hc.name());
        styleSheet.replace("%folderview_hc2%", colors.folderview_hc2.name());
        styleSheet.replace("%accent%", colors.accent.name());
        styleSheet.replace("%input_field_focus%", colors.input_field_focus.name());
        styleSheet.replace("%overlay%", colors.overlay.name());
        styleSheet.replace("%icons%", colors.icons.name());
        styleSheet.replace("%text_hc2%", colors.text_hc2.name());
        styleSheet.replace("%text_hc%", colors.text_hc.name());
        styleSheet.replace("%text%", colors.text.name());
        styleSheet.replace("%overlay_text%", colors.overlay_text.name());
        styleSheet.replace("%text_lc%", colors.text_lc.name());
        styleSheet.replace("%text_lc2%", colors.text_lc2.name());
        styleSheet.replace("%scrollbar%", colors.scrollbar.name());
        styleSheet.replace("%scrollbar_hover%", colors.scrollbar_hover.name());
        styleSheet.replace("%folderview_button_hover%", colors.folderview_button_hover.name());
        styleSheet.replace("%folderview_button_pressed%", colors.folderview_button_pressed.name());
        styleSheet.replace("%text_secondary_rgba%", "rgba(" + QString::number(colors.text.red()) + "," +
                                                        QString::number(colors.text.green()) + "," +
                                                        QString::number(colors.text.blue()) + ",62%)");
        styleSheet.replace("%accent_hover_rgba%", "rgba(" + QString::number(colors.accent.red()) + "," +
                                                      QString::number(colors.accent.green()) + "," +
                                                      QString::number(colors.accent.blue()) + ",65%)");
        styleSheet.replace("%overlay_rgba%", "rgba(" + QString::number(colors.overlay.red()) + "," +
                                                 QString::number(colors.overlay.green()) + "," +
                                                 QString::number(colors.overlay.blue()) + ",90%)");
        styleSheet.replace("%fv_backdrop_rgba%", "rgba(" + QString::number(colors.folderview_hc2.red()) + "," +
                                                     QString::number(colors.folderview_hc2.green()) + "," +
                                                     QString::number(colors.folderview_hc2.blue()) + ",80%)");
        // do not show separator line if topbar color matches folderview
        if(colors.folderview != colors.folderview_topbar)
            styleSheet.replace("%topbar_border_rgba%", "rgba(0,0,0,14%)");
        else
            styleSheet.replace("%topbar_border_rgba%", colors.folderview.name());

        // --- apply -------------------------------------------------
        qApp->setStyleSheet(styleSheet);
    }
}
//------------------------------------------------------------------------------
void Settings::loadTheme() {
    if(settings->useSystemColorScheme()) {
        setColorScheme(ThemeStore::colorScheme(ColorSchemes::COLORS_SYSTEM));
    } else {
        BaseColorScheme base;
        themeConf->beginGroup("Colors");
        base.background = QColor(themeConf->value("background", "#1a1a1a").toString());
        base.background_fullscreen = QColor(themeConf->value("background_fullscreen", "#1a1a1a").toString());
        base.text = QColor(themeConf->value("text", "#b6b6b6").toString());
        base.icons = QColor(themeConf->value("icons", "#a4a4a4").toString());
        base.widget = QColor(themeConf->value("widget", "#252525").toString());
        base.widget_border = QColor(themeConf->value("widget_border", "#2c2c2c").toString());
        base.accent = QColor(themeConf->value("accent", "#8c9b81").toString());
        base.folderview = QColor(themeConf->value("folderview", "#242424").toString());
        base.folderview_topbar = QColor(themeConf->value("folderview_topbar", "#383838").toString());
        base.scrollbar = QColor(themeConf->value("scrollbar", "#5a5a5a").toString());
        base.overlay_text = QColor(themeConf->value("overlay_text", "#d2d2d2").toString());
        base.overlay = QColor(themeConf->value("overlay", "#1a1a1a").toString());
        base.tid = themeConf->value("tid", "-1").toInt();
        themeConf->endGroup();
        setColorScheme(ColorScheme(base));
    }
}
void Settings::saveTheme() {
    if(settings->useSystemColorScheme())
        return;
    themeConf->beginGroup("Colors");
    themeConf->setValue("background", mColorScheme.background.name());
    themeConf->setValue("background_fullscreen", mColorScheme.background_fullscreen.name());
    themeConf->setValue("text", mColorScheme.text.name());
    themeConf->setValue("icons", mColorScheme.icons.name());
    themeConf->setValue("widget", mColorScheme.widget.name());
    themeConf->setValue("widget_border", mColorScheme.widget_border.name());
    themeConf->setValue("accent", mColorScheme.accent.name());
    themeConf->setValue("folderview", mColorScheme.folderview.name());
    themeConf->setValue("folderview_topbar", mColorScheme.folderview_topbar.name());
    themeConf->setValue("scrollbar", mColorScheme.scrollbar.name());
    themeConf->setValue("overlay_text", mColorScheme.overlay_text.name());
    themeConf->setValue("overlay", mColorScheme.overlay.name());
    themeConf->setValue("tid", mColorScheme.tid);
    themeConf->endGroup();
}
//------------------------------------------------------------------------------
const ColorScheme &Settings::colorScheme() {
    return mColorScheme;
}
//------------------------------------------------------------------------------
void Settings::setColorScheme(ColorScheme scheme) {
    mColorScheme = scheme;
    loadStylesheet();
}
//------------------------------------------------------------------------------
void Settings::setColorTid(int tid) {
    mColorScheme.tid = tid;
}
//------------------------------------------------------------------------------
// Container formats we hand to libmpv. mpv/ffmpeg decides which codecs inside
// them it can decode -- that already covers H.264, H.265/HEVC, AV1, VP9,
// ProRes (including 4444 with alpha) and everything else ffmpeg supports, so
// this list is about containers, not codecs.
void Settings::fillVideoFormats() {
    // Modern / common
    mVideoFormatsMap.insert("video/webm", "webm");
    mVideoFormatsMap.insert("video/mp4", "mp4");
    mVideoFormatsMap.insert("video/mp4", "m4v");
    mVideoFormatsMap.insert("video/x-matroska", "mkv");
    mVideoFormatsMap.insert("video/quicktime", "mov");
    mVideoFormatsMap.insert("video/quicktime", "qt");

    // Transport streams (camera / broadcast / Blu-ray)
    mVideoFormatsMap.insert("video/mp2t", "ts");
    mVideoFormatsMap.insert("video/mp2t", "m2ts");
    mVideoFormatsMap.insert("video/mp2t", "mts");
    mVideoFormatsMap.insert("video/mp2t", "m2t");

    // MPEG program streams
    mVideoFormatsMap.insert("video/mpeg", "mpg");
    mVideoFormatsMap.insert("video/mpeg", "mpeg");
    mVideoFormatsMap.insert("video/mpeg", "m2v");
    mVideoFormatsMap.insert("video/mpeg", "mpv");

    // Ogg / Matroska siblings
    mVideoFormatsMap.insert("video/ogg", "ogv");
    mVideoFormatsMap.insert("video/ogg", "ogg");

    // Mobile
    mVideoFormatsMap.insert("video/3gpp", "3gp");
    mVideoFormatsMap.insert("video/3gpp2", "3g2");

    // Professional / intermediate (ProRes, DNxHD often live here)
    mVideoFormatsMap.insert("application/mxf", "mxf");

    // Legacy
    mVideoFormatsMap.insert("video/x-ms-wmv", "wmv");
    mVideoFormatsMap.insert("video/x-ms-asf", "asf");
    mVideoFormatsMap.insert("video/x-msvideo", "avi");
    mVideoFormatsMap.insert("video/x-flv", "flv");
    mVideoFormatsMap.insert("video/x-f4v", "f4v");
    mVideoFormatsMap.insert("video/divx", "divx");
    mVideoFormatsMap.insert("video/x-ms-vob", "vob");
    mVideoFormatsMap.insert("video/vnd.rn-realvideo", "rmvb");

    // Raw elementary streams -- no container, mpv sniffs them.
    mVideoFormatsMap.insert("video/h264", "h264");
    mVideoFormatsMap.insert("video/h265", "h265");
    mVideoFormatsMap.insert("video/h265", "hevc");
    mVideoFormatsMap.insert("video/av1", "av1");

    // Ogg with Theora inside, as freedesktop's database names it. "ogg" above already lists the file;
    // this lets the mime check recognise it.
    mVideoFormatsMap.insert("video/x-theora+ogg", "ogg");
}
//------------------------------------------------------------------------------
// Audio goes to libmpv too, so as with video this is a list of what to offer it, and ffmpeg decides what
// it can actually decode.
//
// Several mime databases are in play -- Qt's built-in one, the freedesktop.org.xml the Windows package
// ships, and the system's shared-mime-info on Linux -- and they name the same file differently (a WAV is
// audio/vnd.wave in one and audio/x-wav in another). So the names below include the aliases, and nothing
// should decide a type from an exact mime name alone; DocumentInfo looks at the content. The names also
// feed supportedMimeTypes(), for a file opened without a recognised extension.
//
// Formats with no reliable mime type at all are listed under a conventional "x-" name purely so they
// have a key; only the extension matters for those.
void Settings::fillAudioFormats() {
    // MPEG audio
    mAudioFormatsMap.insert("audio/mpeg", "mp3");
    mAudioFormatsMap.insert("audio/mpeg", "mpga");
    mAudioFormatsMap.insert("audio/mp2", "mp2");

    // AAC, and MP4 audio (AAC, ALAC)
    mAudioFormatsMap.insert("audio/aac", "aac");
    mAudioFormatsMap.insert("audio/x-aac", "aac");
    mAudioFormatsMap.insert("audio/aac", "adts");
    mAudioFormatsMap.insert("audio/mp4", "m4a");
    mAudioFormatsMap.insert("audio/mp4", "m4b");
    mAudioFormatsMap.insert("audio/mp4", "m4r");
    mAudioFormatsMap.insert("audio/mp4", "f4a");
    mAudioFormatsMap.insert("audio/x-m4b", "m4b");

    // FLAC
    mAudioFormatsMap.insert("audio/flac", "flac");
    mAudioFormatsMap.insert("audio/x-flac", "flac");

    // Ogg: Vorbis, Opus, FLAC, Speex
    mAudioFormatsMap.insert("audio/ogg", "ogg");
    mAudioFormatsMap.insert("audio/ogg", "oga");
    mAudioFormatsMap.insert("audio/x-vorbis+ogg", "ogg");
    mAudioFormatsMap.insert("audio/vorbis", "ogg");
    mAudioFormatsMap.insert("audio/x-opus+ogg", "opus");
    mAudioFormatsMap.insert("audio/opus", "opus");
    mAudioFormatsMap.insert("audio/x-flac+ogg", "oga");
    mAudioFormatsMap.insert("audio/x-speex+ogg", "spx");
    mAudioFormatsMap.insert("audio/x-speex", "spx");
    mAudioFormatsMap.insert("audio/speex", "spx");

    // Uncompressed
    mAudioFormatsMap.insert("audio/vnd.wave", "wav");
    mAudioFormatsMap.insert("audio/x-wav", "wav");
    mAudioFormatsMap.insert("audio/wav", "wav");
    mAudioFormatsMap.insert("audio/x-w64", "w64");
    mAudioFormatsMap.insert("audio/x-aiff", "aiff");
    mAudioFormatsMap.insert("audio/x-aiff", "aif");
    mAudioFormatsMap.insert("audio/x-aiff", "aifc");
    mAudioFormatsMap.insert("audio/aiff", "aiff");
    mAudioFormatsMap.insert("audio/x-caf", "caf");
    mAudioFormatsMap.insert("audio/basic", "au");
    mAudioFormatsMap.insert("audio/basic", "snd");

    // Lossless codecs with containers of their own
    mAudioFormatsMap.insert("audio/x-ape", "ape");
    mAudioFormatsMap.insert("audio/x-wavpack", "wv");
    mAudioFormatsMap.insert("audio/x-musepack", "mpc");
    mAudioFormatsMap.insert("audio/x-tta", "tta");
    mAudioFormatsMap.insert("audio/tta", "tta");
    mAudioFormatsMap.insert("audio/x-tak", "tak");
    mAudioFormatsMap.insert("audio/x-dsf", "dsf");
    mAudioFormatsMap.insert("audio/x-dff", "dff");

    // Windows Media
    mAudioFormatsMap.insert("audio/x-ms-wma", "wma");

    // Matroska / WebM audio
    mAudioFormatsMap.insert("audio/x-matroska", "mka");
    mAudioFormatsMap.insert("audio/webm", "weba");

    // Surround and broadcast
    mAudioFormatsMap.insert("audio/ac3", "ac3");
    mAudioFormatsMap.insert("audio/eac3", "eac3");
    mAudioFormatsMap.insert("audio/eac3", "ec3");
    mAudioFormatsMap.insert("audio/vnd.dts", "dts");
    mAudioFormatsMap.insert("audio/x-dts", "dts");
    mAudioFormatsMap.insert("audio/vnd.dts.hd", "dtshd");

    // Speech
    mAudioFormatsMap.insert("audio/amr", "amr");
    mAudioFormatsMap.insert("audio/AMR", "amr");
    mAudioFormatsMap.insert("audio/amr-wb", "awb");
    mAudioFormatsMap.insert("audio/AMR-WB", "awb");

    // Tracker modules (ffmpeg's libopenmpt or libmodplug demuxer)
    mAudioFormatsMap.insert("audio/x-mod", "mod");
    mAudioFormatsMap.insert("audio/x-xm", "xm");
    mAudioFormatsMap.insert("audio/x-it", "it");
    mAudioFormatsMap.insert("audio/x-s3m", "s3m");

    // Game music (ffmpeg's libgme demuxer)
    mAudioFormatsMap.insert("audio/x-spc", "spc");
    mAudioFormatsMap.insert("audio/x-vgm", "vgm");
    mAudioFormatsMap.insert("audio/x-vgm", "vgz");
    mAudioFormatsMap.insert("audio/x-nsf", "nsf");
    mAudioFormatsMap.insert("audio/x-gbs", "gbs");

    for(auto const &suffix : std::as_const(mAudioFormatsMap))
        mAudioSuffixes.insert(suffix);
}

const QMultiMap<QByteArray, QByteArray> &Settings::audioFormats() const {
    return mAudioFormatsMap;
}

bool Settings::isAudioSuffix(QByteArrayView suffix) const {
    return mAudioSuffixes.contains(suffix.toByteArray());
}
//------------------------------------------------------------------------------
QString Settings::mpvBinary() {
    QString mpvPath = settings->settingsConf->value("mpvBinary", "").toString();
    if(!QFile::exists(mpvPath)) {
#ifdef _WIN32
        mpvPath = QCoreApplication::applicationDirPath() + "/mpv.exe";
#elif defined __linux__
        mpvPath = "/usr/bin/mpv";
#elif defined __FreeBSD__
        mpvPath = "/usr/local/bin/mpv";
#endif
        if(!QFile::exists(mpvPath))
            mpvPath = "";
    }
    return mpvPath;
}

void Settings::setMpvBinary(QString path) {
    if(QFile::exists(path)) {
        settings->settingsConf->setValue("mpvBinary", path);
    }
}
//------------------------------------------------------------------------------
QList<QByteArray> Settings::supportedFormats() {
    return supportedImageFormats() + supportedMediaFormats();
}

bool Settings::isSupportedFormat(QByteArray const &format) {
    // The two exceptions supportedImageFormats() makes.
    if(format == "pdf")
        return false;
    return format == "jfif" || supportedMediaFormats().contains(format) || isReadableImageFormat(format);
}

QList<QByteArray> Settings::supportedMediaFormats() {
    QList<QByteArray> formats;
    if(videoPlayback())
        formats << mVideoFormatsMap.values();
    if(audioPlayback())
        formats << mAudioFormatsMap.values();
    return formats;
}

QList<QByteArray> const &Settings::supportedImageFormats() {
    // Built once: which plugins there are cannot change while the process runs.
    static QList<QByteArray> const formats = [] {
        QList<QByteArray> list = QImageReader::supportedImageFormats();
        list << "jfif";
        list.removeAll("pdf");
        return list;
    }();
    return formats;
}

bool Settings::isReadableImageFormat(QByteArray const &format) {
    // canRead() is false for an empty device whatever the format, but to say so it first has to find a reader,
    // and leaves this error only when there is none. Without autodetection it looks no further than the plugin
    // whose metadata lists the format.
    QBuffer empty;
    empty.open(QIODevice::ReadOnly);
    QImageReader reader(&empty, format);
    reader.setAutoDetectImageFormat(false);
    (void)reader.canRead();
    return reader.error() != QImageReader::UnsupportedFormatError;
}
//------------------------------------------------------------------------------
// (for open/save dialogs, as a single string)
// example:  "Images (*.jpg, *.png)"
QString Settings::supportedFormatsFilter() {
    QString filters;
    auto formats = supportedFormats();
    filters.append("Supported files (");
    for(int i = 0; i < formats.count(); i++)
        filters.append("*." + QString(formats.at(i)) + " ");
    filters.append(")");
    return filters;
}
//------------------------------------------------------------------------------
// returns list of mime types
QStringList Settings::supportedMimeTypes() {
    QStringList filters;
    QList<QByteArray> mimeTypes = QImageReader::supportedMimeTypes();
    if(videoPlayback())
        mimeTypes << mVideoFormatsMap.keys();
    if(audioPlayback())
        mimeTypes << mAudioFormatsMap.keys();
    for(int i = 0; i < mimeTypes.count(); i++) {
        filters << QString(mimeTypes.at(i));
    }
    return filters;
}
//------------------------------------------------------------------------------
bool Settings::videoPlayback() {
    return mVideoPlayback;
}

void Settings::setVideoPlayback(bool mode) {
    settings->settingsConf->setValue("videoPlayback", mode);
#ifdef USE_MPV
    mVideoPlayback = mode;
#endif
}
//------------------------------------------------------------------------------
bool Settings::audioPlayback() {
    return mAudioPlayback;
}

void Settings::setAudioPlayback(bool mode) {
    settings->settingsConf->setValue("audioPlayback", mode);
#ifdef USE_MPV
    mAudioPlayback = mode;
#endif
}
//------------------------------------------------------------------------------
AudioPlaybackMode Settings::audioPlaybackMode() {
    int mode = settings->stateConf->value("audioPlaybackMode", AUDIO_MODE_SINGLE).toInt();
    if(mode < AUDIO_MODE_SINGLE || mode > AUDIO_MODE_SHUFFLE)
        mode = AUDIO_MODE_SINGLE;
    return static_cast<AudioPlaybackMode>(mode);
}

void Settings::setAudioPlaybackMode(AudioPlaybackMode mode) {
    settings->stateConf->setValue("audioPlaybackMode", mode);
}
//------------------------------------------------------------------------------
bool Settings::audioBackdrop() {
    return settings->settingsConf->value("audioBackdrop", true).toBool();
}

void Settings::setAudioBackdrop(bool mode) {
    settings->settingsConf->setValue("audioBackdrop", mode);
}
//------------------------------------------------------------------------------
bool Settings::useSystemColorScheme() {
    return settings->settingsConf->value("useSystemColorScheme", false).toBool();
}

void Settings::setUseSystemColorScheme(bool mode) {
    settings->settingsConf->setValue("useSystemColorScheme", mode);
}
//------------------------------------------------------------------------------
QVersionNumber Settings::lastVersion() {
    int vmajor = settings->settingsConf->value("lastVerMajor", 0).toInt();
    int vminor = settings->settingsConf->value("lastVerMinor", 0).toInt();
    int vmicro = settings->settingsConf->value("lastVerMicro", 0).toInt();
    return QVersionNumber(vmajor, vminor, vmicro);
}

void Settings::setLastVersion(QVersionNumber &ver) {
    settings->settingsConf->setValue("lastVerMajor", ver.majorVersion());
    settings->settingsConf->setValue("lastVerMinor", ver.minorVersion());
    settings->settingsConf->setValue("lastVerMicro", ver.microVersion());
}
//------------------------------------------------------------------------------
void Settings::setShowChangelogs(bool mode) {
    settings->settingsConf->setValue("showChangelogs", mode);
}

bool Settings::showChangelogs() {
    return settings->settingsConf->value("showChangelogs", true).toBool();
}
//------------------------------------------------------------------------------
// Off by default, and deliberately so: qimgv is a local image viewer, and
// contacting a server on launch is not something a user should have to find out
// about after the fact. The About page can always check on demand.
bool Settings::checkForUpdates() {
    return settings->settingsConf->value("checkForUpdates", false).toBool();
}

void Settings::setCheckForUpdates(bool mode) {
    settings->settingsConf->setValue("checkForUpdates", mode);
}

QDateTime Settings::lastUpdateCheck() {
    return settings->settingsConf->value("lastUpdateCheck").toDateTime();
}

void Settings::setLastUpdateCheck(QDateTime time) {
    settings->settingsConf->setValue("lastUpdateCheck", time);
}
//------------------------------------------------------------------------------
qreal Settings::backgroundOpacity() {
    bool ok = false;
    qreal value = settings->settingsConf->value("backgroundOpacity", 1.0).toReal(&ok);
    if(!ok)
        return 0.0;
    if(value > 1.0)
        return 1.0;
    if(value < 0.0)
        return 0.0;
    return value;
}

void Settings::setBackgroundOpacity(qreal value) {
    if(value > 1.0)
        value = 1.0;
    else if(value < 0.0)
        value = 0.0;
    settings->settingsConf->setValue("backgroundOpacity", value);
}
//------------------------------------------------------------------------------
bool Settings::blurBackground() {
#ifndef USE_KDE_BLUR
    return false;
#endif
    return settings->settingsConf->value("blurBackground", true).toBool();
}

void Settings::setBlurBackground(bool mode) {
    settings->settingsConf->setValue("blurBackground", mode);
}
//------------------------------------------------------------------------------
void Settings::setSortingMode(SortingMode mode) {
    if(mode >= 6)
        mode = SortingMode::SORT_NAME;
    settings->settingsConf->setValue("sortingMode", mode);
}

SortingMode Settings::sortingMode() {
    int mode = settings->settingsConf->value("sortingMode", 0).toInt();
    if(mode < 0 || mode >= 6)
        mode = 0;
    return static_cast<SortingMode>(mode);
}
//------------------------------------------------------------------------------
bool Settings::playVideoSounds() {
    return settings->settingsConf->value("playVideoSounds", false).toBool();
}

void Settings::setPlayVideoSounds(bool mode) {
    settings->settingsConf->setValue("playVideoSounds", mode);
}
//------------------------------------------------------------------------------
void Settings::setVolume(int vol) {
    settings->stateConf->setValue("volume", vol);
}

int Settings::volume() {
    return settings->stateConf->value("volume", 100).toInt();
}
//------------------------------------------------------------------------------
FolderViewMode Settings::folderViewMode() {
    int mode = settings->settingsConf->value("folderViewMode", 2).toInt();
    if(mode < 0 || mode >= 3)
        mode = 2;
    return static_cast<FolderViewMode>(mode);
}

void Settings::setFolderViewMode(FolderViewMode mode) {
    settings->settingsConf->setValue("folderViewMode", mode);
}
//------------------------------------------------------------------------------
ThumbPanelStyle Settings::thumbPanelStyle() {
    int mode = settings->settingsConf->value("thumbPanelStyle", 1).toInt();
    if(mode < 0 || mode > 1)
        mode = 1;
    return static_cast<ThumbPanelStyle>(mode);
}

void Settings::setThumbPanelStyle(ThumbPanelStyle mode) {
    settings->settingsConf->setValue("thumbPanelStyle", mode);
}
//------------------------------------------------------------------------------
const QMultiMap<QByteArray, QByteArray> Settings::videoFormats() const {
    return mVideoFormatsMap;
}
//------------------------------------------------------------------------------
int Settings::panelPreviewsSize() {
    bool ok = true;
    int size = settings->settingsConf->value("panelPreviewsSize", 140).toInt(&ok);
    if(!ok)
        size = 140;
    size = qBound(100, size, 250);
    return size;
}

void Settings::setPanelPreviewsSize(int size) {
    settings->settingsConf->setValue("panelPreviewsSize", size);
}
//------------------------------------------------------------------------------
bool Settings::usePreloader() {
    return settings->settingsConf->value("usePreloader", true).toBool();
}

void Settings::setUsePreloader(bool mode) {
    settings->settingsConf->setValue("usePreloader", mode);
}
//------------------------------------------------------------------------------
bool Settings::keepFitMode() {
    return settings->settingsConf->value("keepFitMode", false).toBool();
}

void Settings::setKeepFitMode(bool mode) {
    settings->settingsConf->setValue("keepFitMode", mode);
}

//------------------------------------------------------------------------------
bool Settings::fullscreenMode() {
    return settings->settingsConf->value("openInFullscreen", false).toBool();
}

void Settings::setFullscreenMode(bool mode) {
    settings->settingsConf->setValue("openInFullscreen", mode);
}
//------------------------------------------------------------------------------
bool Settings::maximizedWindow() {
    return settings->stateConf->value("maximizedWindow", false).toBool();
}

void Settings::setMaximizedWindow(bool mode) {
    settings->stateConf->setValue("maximizedWindow", mode);
}
//------------------------------------------------------------------------------
bool Settings::panelEnabled() {
    return settings->settingsConf->value("panelEnabled", true).toBool();
}

void Settings::setPanelEnabled(bool mode) {
    settings->settingsConf->setValue("panelEnabled", mode);
}
//------------------------------------------------------------------------------
bool Settings::panelFullscreenOnly() {
    return settings->settingsConf->value("panelFullscreenOnly", true).toBool();
}

void Settings::setPanelFullscreenOnly(bool mode) {
    settings->settingsConf->setValue("panelFullscreenOnly", mode);
}
//------------------------------------------------------------------------------
int Settings::lastDisplay() {
    return settings->stateConf->value("lastDisplay", 0).toInt();
}

void Settings::setLastDisplay(int display) {
    settings->stateConf->setValue("lastDisplay", display);
}
//------------------------------------------------------------------------------
PanelPosition Settings::panelPosition() {
    QString posString = settings->settingsConf->value("panelPosition", "top").toString();
    if(posString == "top") {
        return PanelPosition::PANEL_TOP;
    } else if(posString == "bottom") {
        return PanelPosition::PANEL_BOTTOM;
    } else if(posString == "left") {
        return PanelPosition::PANEL_LEFT;
    } else {
        return PanelPosition::PANEL_RIGHT;
    }
}

void Settings::setPanelPosition(PanelPosition pos) {
    QString posString;
    switch(pos) {
    case PANEL_TOP:
        posString = "top";
        break;
    case PANEL_BOTTOM:
        posString = "bottom";
        break;
    case PANEL_LEFT:
        posString = "left";
        break;
    case PANEL_RIGHT:
        posString = "right";
        break;
    }
    settings->settingsConf->setValue("panelPosition", posString);
}
//------------------------------------------------------------------------------
bool Settings::panelPinned() {
    return settings->settingsConf->value("panelPinned", false).toBool();
}

void Settings::setPanelPinned(bool mode) {
    settings->settingsConf->setValue("panelPinned", mode);
}
//------------------------------------------------------------------------------
/*
 * 0: fit window
 * 1: fit width
 * 2: orginal size
 * 3: fit window (stretch)
 */
ImageFitMode Settings::imageFitMode() {
    int mode = settings->settingsConf->value("defaultFitMode", 0).toInt();
    // FIT_ZOOM_LOCK is the last selectable mode; FIT_FREE above it is an
    // internal state and is deliberately never persisted.
    if(mode < 0 || mode > FIT_ZOOM_LOCK) {
        qDebug() << "Settings: Invalid fit mode ( " + QString::number(mode) + " ). Resetting to default.";
        mode = 0;
    }
    return static_cast<ImageFitMode>(mode);
}

void Settings::setImageFitMode(ImageFitMode mode) {
    int modeInt = static_cast<ImageFitMode>(mode);
    if(modeInt < 0 || modeInt > FIT_ZOOM_LOCK) {
        qDebug() << "Settings: Invalid fit mode ( " + QString::number(modeInt) + " ). Resetting to default.";
        modeInt = 0;
    }
    settings->settingsConf->setValue("defaultFitMode", modeInt);
}
//------------------------------------------------------------------------------
QRect Settings::windowGeometry() {
    QRect savedRect = settings->stateConf->value("windowGeometry").toRect();
    if(savedRect.size().isEmpty())
        savedRect.setRect(100, 100, 900, 600);
    return savedRect;
}

void Settings::setWindowGeometry(QRect geometry) {
    settings->stateConf->setValue("windowGeometry", geometry);
}
//------------------------------------------------------------------------------
bool Settings::loopSlideshow() {
    return settings->settingsConf->value("loopSlideshow", false).toBool();
}

void Settings::setLoopSlideshow(bool mode) {
    settings->settingsConf->setValue("loopSlideshow", mode);
}
//------------------------------------------------------------------------------
void Settings::sendChangeNotification() {
    emit settingsChanged();
}
//------------------------------------------------------------------------------
void Settings::readShortcuts(QMap<QString, QString> &shortcuts) {
    settings->settingsConf->beginGroup("Controls");
    QStringList in, pair;
    in = settings->settingsConf->value("shortcuts").toStringList();
    for(int i = 0; i < in.count(); i++) {
        pair = in[i].split("=");
        if(!pair[0].isEmpty() && !pair[1].isEmpty()) {
            if(pair[1].endsWith("eq"))
                pair[1] = pair[1].chopped(2) + "=";
            shortcuts.insert(pair[1], pair[0]);
        }
    }
    settings->settingsConf->endGroup();
}

void Settings::saveShortcuts(const QMap<QString, QString> &shortcuts) {
    settings->settingsConf->beginGroup("Controls");
    QMapIterator<QString, QString> i(shortcuts);
    QStringList out;
    while(i.hasNext()) {
        i.next();
        if(i.key().endsWith("="))
            out << i.value() + "=" + i.key().chopped(1) + "eq";
        else
            out << i.value() + "=" + i.key();
    }
    settings->settingsConf->setValue("shortcuts", out);
    settings->settingsConf->endGroup();
}
//------------------------------------------------------------------------------
void Settings::readScripts(QMap<QString, Script> &scripts) {
    scripts.clear();
    settings->settingsConf->beginGroup("Scripts");
    int size = settings->settingsConf->beginReadArray("script");
    for(int i = 0; i < size; i++) {
        settings->settingsConf->setArrayIndex(i);
        QString name = settings->settingsConf->value("name").toString();
        QVariant value = settings->settingsConf->value("value");
        Script scr = value.value<Script>();
        scripts.insert(name, scr);
    }
    settings->settingsConf->endArray();
    settings->settingsConf->endGroup();
}

void Settings::saveScripts(const QMap<QString, Script> &scripts) {
    settings->settingsConf->beginGroup("Scripts");
    settings->settingsConf->beginWriteArray("script");
    QMapIterator<QString, Script> i(scripts);
    int counter = 0;
    while(i.hasNext()) {
        i.next();
        settings->settingsConf->setArrayIndex(counter);
        settings->settingsConf->setValue("name", i.key());
        settings->settingsConf->setValue("value", QVariant::fromValue(i.value()));
        counter++;
    }
    settings->settingsConf->endArray();
    settings->settingsConf->endGroup();
}
//------------------------------------------------------------------------------
bool Settings::squareThumbnails() {
    return settings->settingsConf->value("squareThumbnails", false).toBool();
}

void Settings::setSquareThumbnails(bool mode) {
    settings->settingsConf->setValue("squareThumbnails", mode);
}
//------------------------------------------------------------------------------
bool Settings::transparencyGrid() {
    return settings->settingsConf->value("drawTransparencyGrid", false).toBool();
}

void Settings::setTransparencyGrid(bool mode) {
    settings->settingsConf->setValue("drawTransparencyGrid", mode);
}
//------------------------------------------------------------------------------
bool Settings::enableSmoothScroll() {
    return settings->settingsConf->value("enableSmoothScroll", true).toBool();
}

void Settings::setEnableSmoothScroll(bool mode) {
    settings->settingsConf->setValue("enableSmoothScroll", mode);
}
//------------------------------------------------------------------------------
bool Settings::useThumbnailCache() {
    return settings->settingsConf->value("thumbnailCache", true).toBool();
}

void Settings::setUseThumbnailCache(bool mode) {
    settings->settingsConf->setValue("thumbnailCache", mode);
}
//------------------------------------------------------------------------------
QStringList Settings::savedPaths() {
    return settings->stateConf->value("savedPaths", QDir::homePath()).toStringList();
}

void Settings::setSavedPaths(QStringList paths) {
    settings->stateConf->setValue("savedPaths", paths);
}
//------------------------------------------------------------------------------
QStringList Settings::bookmarks() {
    return settings->stateConf->value("bookmarks").toStringList();
}

void Settings::setBookmarks(QStringList paths) {
    settings->stateConf->setValue("bookmarks", paths);
}
//------------------------------------------------------------------------------
bool Settings::placesPanel() {
    return settings->stateConf->value("placesPanel", true).toBool();
}

void Settings::setPlacesPanel(bool mode) {
    settings->stateConf->setValue("placesPanel", mode);
}
//------------------------------------------------------------------------------
bool Settings::placesPanelBookmarksExpanded() {
    return settings->stateConf->value("placesPanelBookmarksExpanded", true).toBool();
}

void Settings::setPlacesPanelBookmarksExpanded(bool mode) {
    settings->stateConf->setValue("placesPanelBookmarksExpanded", mode);
}
//------------------------------------------------------------------------------
bool Settings::placesPanelTreeExpanded() {
    return settings->stateConf->value("placesPanelTreeExpanded", true).toBool();
}

void Settings::setPlacesPanelTreeExpanded(bool mode) {
    settings->stateConf->setValue("placesPanelTreeExpanded", mode);
}
//------------------------------------------------------------------------------
int Settings::placesPanelWidth() {
    return settings->stateConf->value("placesPanelWidth", 260).toInt();
}

void Settings::setPlacesPanelWidth(int width) {
    settings->stateConf->setValue("placesPanelWidth", width);
}
//------------------------------------------------------------------------------
void Settings::setSlideshowInterval(int ms) {
    settings->settingsConf->setValue("slideshowInterval", ms);
}

int Settings::slideshowInterval() {
    int interval = settings->settingsConf->value("slideshowInterval", 3000).toInt();
    if(interval <= 0)
        interval = 3000;
    return interval;
}
//------------------------------------------------------------------------------
int Settings::thumbnailerThreadCount() {
    int count = settings->settingsConf->value("thumbnailerThreads", 4).toInt();
    if(count < 1)
        count = 4;
    return count;
}

void Settings::setThumbnailerThreadCount(int count) {
    settings->settingsConf->setValue("thumbnailerThreads", count);
}
//------------------------------------------------------------------------------
bool Settings::smoothUpscaling() {
    return settings->settingsConf->value("smoothUpscaling", true).toBool();
}

void Settings::setSmoothUpscaling(bool mode) {
    settings->settingsConf->setValue("smoothUpscaling", mode);
}
//------------------------------------------------------------------------------
int Settings::folderViewIconSize() {
    return settings->settingsConf->value("folderViewIconSize", 120).toInt();
}

void Settings::setFolderViewIconSize(int value) {
    settings->settingsConf->setValue("folderViewIconSize", value);
}
//------------------------------------------------------------------------------
bool Settings::expandImage() {
    return settings->settingsConf->value("expandImage", false).toBool();
}

void Settings::setExpandImage(bool mode) {
    settings->settingsConf->setValue("expandImage", mode);
}
//------------------------------------------------------------------------------
int Settings::expandLimit() {
    return settings->settingsConf->value("expandLimit", 2).toInt();
}

void Settings::setExpandLimit(int value) {
    settings->settingsConf->setValue("expandLimit", value);
}
//------------------------------------------------------------------------------
int Settings::JPEGSaveQuality() {
    int quality = std::clamp(settings->settingsConf->value("JPEGSaveQuality", 95).toInt(), 0, 100);
    return quality;
}

void Settings::setJPEGSaveQuality(int value) {
    settings->settingsConf->setValue("JPEGSaveQuality", value);
}
//------------------------------------------------------------------------------
ScalingFilter Settings::scalingFilter() {
    int defaultFilter = 1;
#ifdef USE_OPENCV
    // default to a nicer QI_FILTER_CV_CUBIC
    defaultFilter = 3;
#endif
    int mode = settings->settingsConf->value("scalingFilter", defaultFilter).toInt();
#ifndef USE_OPENCV
    if(mode > 2)
        mode = 1;
#endif
    if(mode < 0 || mode > 4)
        mode = 1;
    return static_cast<ScalingFilter>(mode);
}

void Settings::setScalingFilter(ScalingFilter mode) {
    settings->settingsConf->setValue("scalingFilter", mode);
}
//------------------------------------------------------------------------------
bool Settings::smoothAnimatedImages() {
    return settings->settingsConf->value("smoothAnimatedImages", true).toBool();
}

void Settings::setSmoothAnimatedImages(bool mode) {
    settings->settingsConf->setValue("smoothAnimatedImages", mode);
}
//------------------------------------------------------------------------------
bool Settings::infoBarFullscreen() {
    return settings->settingsConf->value("infoBarFullscreen", true).toBool();
}

void Settings::setInfoBarFullscreen(bool mode) {
    settings->settingsConf->setValue("infoBarFullscreen", mode);
}
//------------------------------------------------------------------------------
bool Settings::infoBarWindowed() {
    return settings->settingsConf->value("infoBarWindowed", false).toBool();
}

void Settings::setInfoBarWindowed(bool mode) {
    settings->settingsConf->setValue("infoBarWindowed", mode);
}
//------------------------------------------------------------------------------
bool Settings::windowTitleExtendedInfo() {
    return settings->settingsConf->value("windowTitleExtendedInfo", true).toBool();
}

void Settings::setWindowTitleExtendedInfo(bool mode) {
    settings->settingsConf->setValue("windowTitleExtendedInfo", mode);
}

//------------------------------------------------------------------------------
bool Settings::cursorAutohide() {
    return settings->settingsConf->value("cursorAutohiding", true).toBool();
}

void Settings::setCursorAutohide(bool mode) {
    settings->settingsConf->setValue("cursorAutohiding", mode);
}
//------------------------------------------------------------------------------
bool Settings::firstRun() {
    return settings->settingsConf->value("firstRun", true).toBool();
}

void Settings::setFirstRun(bool mode) {
    settings->settingsConf->setValue("firstRun", mode);
}
//------------------------------------------------------------------------------
bool Settings::showSaveOverlay() {
    return settings->settingsConf->value("showSaveOverlay", true).toBool();
}

void Settings::setShowSaveOverlay(bool mode) {
    settings->settingsConf->setValue("showSaveOverlay", mode);
}
//------------------------------------------------------------------------------
bool Settings::confirmDelete() {
    return settings->settingsConf->value("confirmDelete", true).toBool();
}

void Settings::setConfirmDelete(bool mode) {
    settings->settingsConf->setValue("confirmDelete", mode);
}
//------------------------------------------------------------------------------
bool Settings::confirmTrash() {
    return settings->settingsConf->value("confirmTrash", true).toBool();
}

void Settings::setConfirmTrash(bool mode) {
    settings->settingsConf->setValue("confirmTrash", mode);
}
//------------------------------------------------------------------------------
bool Settings::unloadThumbs() {
    return settings->settingsConf->value("unloadThumbs", true).toBool();
}

void Settings::setUnloadThumbs(bool mode) {
    settings->settingsConf->setValue("unloadThumbs", mode);
}
//------------------------------------------------------------------------------
float Settings::zoomStep() {
    bool ok = false;
    float value = settings->settingsConf->value("zoomStep", 0.2f).toFloat(&ok);
    if(!ok)
        return 0.2f;
    value = qBound(0.01f, value, 0.5f);
    return value;
}

void Settings::setZoomStep(float value) {
    value = qBound(0.01f, value, 0.5f);
    settings->settingsConf->setValue("zoomStep", value);
}
//------------------------------------------------------------------------------
float Settings::mouseScrollingSpeed() {
    bool ok = false;
    float value = settings->settingsConf->value("mouseScrollingSpeed", 1.0f).toFloat(&ok);
    if(!ok)
        return 1.0f;
    value = qBound(0.5f, value, 2.0f);
    return value;
}

void Settings::setMouseScrollingSpeed(float value) {
    value = qBound(0.5f, value, 2.0f);
    settings->settingsConf->setValue("mouseScrollingSpeed", value);
}
//------------------------------------------------------------------------------
void Settings::setZoomIndicatorMode(ZoomIndicatorMode mode) {
    settings->settingsConf->setValue("zoomIndicatorMode", mode);
}

ZoomIndicatorMode Settings::zoomIndicatorMode() {
    int mode = settings->settingsConf->value("zoomIndicatorMode", 0).toInt();
    if(mode < 0 || mode > 2)
        mode = 0;
    return static_cast<ZoomIndicatorMode>(mode);
}
//------------------------------------------------------------------------------
void Settings::setFocusPointIn1to1Mode(ImageFocusPoint mode) {
    settings->settingsConf->setValue("focusPointIn1to1Mode", mode);
}

ImageFocusPoint Settings::focusPointIn1to1Mode() {
    int mode = settings->settingsConf->value("focusPointIn1to1Mode", 1).toInt();
    if(mode < 0 || mode > 2)
        mode = 1;
    return static_cast<ImageFocusPoint>(mode);
}

void Settings::setDefaultCropAction(DefaultCropAction mode) {
    settings->settingsConf->setValue("defaultCropAction", mode);
}

DefaultCropAction Settings::defaultCropAction() {
    int mode = settings->settingsConf->value("defaultCropAction", 0).toInt();
    if(mode < 0 || mode > 1)
        mode = 0;
    return static_cast<DefaultCropAction>(mode);
}

ImageScrolling Settings::imageScrolling() {
    int mode = settings->settingsConf->value("imageScrolling", 1).toInt();
    if(mode < 0 || mode > 2)
        mode = 0;
    return static_cast<ImageScrolling>(mode);
}

void Settings::setImageScrolling(ImageScrolling mode) {
    settings->settingsConf->setValue("imageScrolling", mode);
}
//------------------------------------------------------------------------------
ViewMode Settings::defaultViewMode() {
    int mode = settings->settingsConf->value("defaultViewMode", 0).toInt();
    if(mode < 0 || mode > 1)
        mode = 0;
    return static_cast<ViewMode>(mode);
}

void Settings::setDefaultViewMode(ViewMode mode) {
    settings->settingsConf->setValue("defaultViewMode", mode);
}
//------------------------------------------------------------------------------
FolderEndAction Settings::folderEndAction() {
    int mode = settings->settingsConf->value("folderEndAction", 0).toInt();
    if(mode < 0 || mode > 2)
        mode = 0;
    return static_cast<FolderEndAction>(mode);
}

void Settings::setFolderEndAction(FolderEndAction mode) {
    settings->settingsConf->setValue("folderEndAction", mode);
}
//------------------------------------------------------------------------------
bool Settings::printLandscape() {
    return stateConf->value("printLandscape", false).toBool();
}

void Settings::setPrintLandscape(bool mode) {
    stateConf->setValue("printLandscape", mode);
}
//------------------------------------------------------------------------------
bool Settings::printPdfDefault() {
    return stateConf->value("printPdfDefault", false).toBool();
}

void Settings::setPrintPdfDefault(bool mode) {
    stateConf->setValue("printPdfDefault", mode);
}
//------------------------------------------------------------------------------
bool Settings::printColor() {
    return stateConf->value("printColor", false).toBool();
}

void Settings::setPrintColor(bool mode) {
    stateConf->setValue("printColor", mode);
}
//------------------------------------------------------------------------------
bool Settings::printFitToPage() {
    return stateConf->value("printFitToPage", true).toBool();
}

void Settings::setPrintFitToPage(bool mode) {
    stateConf->setValue("printFitToPage", mode);
}
//------------------------------------------------------------------------------
QString Settings::lastPrinter() {
    return stateConf->value("lastPrinter", "").toString();
}

void Settings::setLastPrinter(QString name) {
    stateConf->setValue("lastPrinter", name);
}
//------------------------------------------------------------------------------
bool Settings::jxlAnimation() {
    return settings->settingsConf->value("jxlAnimation", false).toBool();
}

void Settings::setJxlAnimation(bool mode) {
    settings->settingsConf->setValue("jxlAnimation", mode);
}
//------------------------------------------------------------------------------
bool Settings::autoResizeWindow() {
    return settings->settingsConf->value("autoResizeWindow", false).toBool();
}

void Settings::setAutoResizeWindow(bool mode) {
    settings->settingsConf->setValue("autoResizeWindow", mode);
}
//------------------------------------------------------------------------------
int Settings::autoResizeLimit() {
    int limit = settings->settingsConf->value("autoResizeLimit", 90).toInt();
    if(limit < 30 || limit > 100)
        limit = 90;
    return limit;
}

void Settings::setAutoResizeLimit(int percent) {
    settings->settingsConf->setValue("autoResizeLimit", percent);
}
//------------------------------------------------------------------------------
int Settings::memoryAllocationLimit() {
    int limit = settings->settingsConf->value("memoryAllocationLimit", 1024).toInt();
    if(limit < 512)
        limit = 512;
    else if(limit > 8192)
        limit = 8192;
    return limit;
}

void Settings::setMemoryAllocationLimit(int limitMB) {
    settings->settingsConf->setValue("memoryAllocationLimit", limitMB);
}
//------------------------------------------------------------------------------
bool Settings::panelCenterSelection() {
    return settings->settingsConf->value("panelCenterSelection", false).toBool();
}

void Settings::setPanelCenterSelection(bool mode) {
    settings->settingsConf->setValue("panelCenterSelection", mode);
}
//------------------------------------------------------------------------------
QString Settings::language() {
    return settingsConf->value("language", "en_US").toString();
}

void Settings::setLanguage(QString lang) {
    settingsConf->setValue("language", lang);
}
//------------------------------------------------------------------------------
bool Settings::useFixedZoomLevels() {
    return settings->settingsConf->value("useFixedZoomLevels", false).toBool();
}

void Settings::setUseFixedZoomLevels(bool mode) {
    settings->settingsConf->setValue("useFixedZoomLevels", mode);
}
//------------------------------------------------------------------------------
QString Settings::defaultZoomLevels() {
    return QString("0.05,0.1,0.125,0.166,0.25,0.333,0.5,0.66,1,1.5,2,3,4,5,6,7,8");
}
QString Settings::zoomLevels() {
    return settingsConf->value("fixedZoomLevels", defaultZoomLevels()).toString();
}

void Settings::setZoomLevels(QString levels) {
    settingsConf->setValue("fixedZoomLevels", levels);
}
//------------------------------------------------------------------------------
bool Settings::unlockMinZoom() {
    return settings->settingsConf->value("unlockMinZoom", true).toBool();
}

void Settings::setUnlockMinZoom(bool mode) {
    settings->settingsConf->setValue("unlockMinZoom", mode);
}
//------------------------------------------------------------------------------
bool Settings::sortFolders() {
    return settings->settingsConf->value("sortFolders", true).toBool();
}

void Settings::setSortFolders(bool mode) {
    settings->settingsConf->setValue("sortFolders", mode);
}
//------------------------------------------------------------------------------
bool Settings::trackpadDetection() {
    return settings->settingsConf->value("trackpadDetection", true).toBool();
}

void Settings::setTrackpadDetection(bool mode) {
    settings->settingsConf->setValue("trackpadDetection", mode);
}
//------------------------------------------------------------------------------
bool Settings::clickableEdges() {
    return settings->settingsConf->value("clickableEdges", false).toBool();
}

void Settings::setClickableEdges(bool mode) {
    settings->settingsConf->setValue("clickableEdges", mode);
}
//------------------------------------------------------------------------------
bool Settings::clickableEdgesVisible() {
    return settings->settingsConf->value("clickableEdgesVisible", true).toBool();
}

void Settings::setClickableEdgesVisible(bool mode) {
    settings->settingsConf->setValue("clickableEdgesVisible", mode);
}
//------------------------------------------------------------------------------
bool Settings::showHiddenFiles() {
    return settings->settingsConf->value("showHiddenFiles", false).toBool();
}

void Settings::setShowHiddenFiles(bool mode) {
    settings->settingsConf->setValue("showHiddenFiles", mode);
}
