/*
 * This is sort-of a main controller of application.
 * It creates and initializes all components, then sets up gui and actions.
 * Most of communication between components go through here.
 *
 */

#include "core.h"
#include <QFile>
#include <QScopeGuard>
#include "utils/audionavigation.h"

#ifdef __WIN32
#include <tchar.h>
#endif

// Initializer order matches the declaration order in core.h; the compiler
// initializes members in declaration order regardless of what is written here.
Core::Core()
    : QObject(), loopSlideshow(false), slideshow(false), shuffle(false), folderEndAction(FOLDER_END_NO_ACTION),
      mDrag(nullptr) {
    loadTranslation();
    initGui();
    initComponents();
    connectComponents();
    initActions();
    readSettings();
    // State rather than a preference, so not in readSettings(): only cycleAudioMode() changes it.
    audioMode = settings->audioPlaybackMode();
    mw->setAudioPlaybackMode(audioMode);
    slideshowTimer.setSingleShot(true);
    connect(settings, &Settings::settingsChanged, this, &Core::readSettings);

    QVersionNumber lastVersion = settings->lastVersion();
    if(settings->firstRun())
        onFirstRun();
    else if(appVersion > lastVersion)
        onUpdate();

    initUpdateChecker();
}

// Opt-in, and off by default. The request is asynchronous and every failure is
// swallowed apart from a debug line, so being offline or behind a proxy costs
// nothing and says nothing. Starting it is not free, though: it loads the
// network and TLS libraries, which held the window back by 30-80 ms, and after a
// reboot by as long as a virus scanner takes to check them. So showGui() starts
// it, once there is a window.
void Core::initUpdateChecker() {
    connect(&updateChecker, &UpdateChecker::updateAvailable, this, [this](QVersionNumber version, QString url) {
        Q_UNUSED(url)
        mw->showMessage(tr("Update available: ") + version.toString() + tr(" — see Settings > About"), 5000);
    });
}

void Core::readSettings() {
    loopSlideshow = settings->loopSlideshow();
    folderEndAction = settings->folderEndAction();
    slideshowTimer.setInterval(settings->slideshowInterval());
    bool showDirs = (settings->folderViewMode() == FV_EXT_FOLDERS);
    if(folderViewPresenter.showDirs() != showDirs)
        folderViewPresenter.setShowDirs(showDirs);
}

void Core::showGui() {
    // Starting up processes events a few times, and the user closing the window can be one of them. It must not
    // come back then.
    if(closing)
        return;
    if(mw && !mw->isVisible()) {
        mw->showDefault();
        QTimer::singleShot(1000, &updateChecker, &UpdateChecker::checkIfDue);
    }
    // TODO: this is unreliable.
    // how to make it wait until a window is shown?
    qApp->processEvents();
    QTimer::singleShot(50, mw, SLOT(setupFullUi()));
}

// create MainWindow and all widgets
void Core::initGui() {
    mw = new MW();
    mw->hide();
}

void Core::attachModel(DirectoryModel *_model) {
    model.reset(_model);
    thumbPanelPresenter.setModel(model);
    folderViewPresenter.setModel(model);
    bool showDirs = (settings->folderViewMode() == FV_EXT_FOLDERS);
    folderViewPresenter.setShowDirs(showDirs);
}

void Core::initComponents() {
    attachModel(new DirectoryModel());
}

void Core::connectComponents() {
    thumbPanelPresenter.setView(mw->getThumbnailPanel());
    connect(&thumbPanelPresenter, &DirectoryPresenter::fileActivated, this, &Core::onDirectoryViewFileActivated);
    connect(&thumbPanelPresenter, &DirectoryPresenter::dirActivated, this, &Core::loadPath);

    folderViewPresenter.setView(mw->getFolderView());
    connect(&folderViewPresenter, &DirectoryPresenter::fileActivated, this, &Core::onDirectoryViewFileActivated);
    connect(&folderViewPresenter, &DirectoryPresenter::dirActivated, this, &Core::loadPath);

    connect(&folderViewPresenter, &DirectoryPresenter::draggedOut, this,
            qOverload<QList<QString>>(&Core::onDraggedOut));

    connect(&folderViewPresenter, &DirectoryPresenter::droppedInto, this,
            qOverload<QList<QString>, QString>(&Core::movePathsTo));

    connect(scriptManager, &ScriptManager::error, mw, &MW::showError);

    connect(mw, &MW::opened, this, &Core::loadPath);
    connect(mw, &MW::droppedIn, this, &Core::onDropIn);
    connect(mw, &MW::copyRequested, this, &Core::copyCurrentFile);
    connect(mw, &MW::moveRequested, this, &Core::moveCurrentFile);
    connect(mw, &MW::copyUrlsRequested, this, qOverload<QList<QString>, QString>(&Core::copyPathsTo));
    connect(mw, &MW::moveUrlsRequested, this, &Core::movePathsTo);
    connect(mw, &MW::cropRequested, this, &Core::crop);
    connect(mw, &MW::cropAndSaveRequested, this, &Core::cropAndSave);
    connect(mw, &MW::saveAsClicked, this, &Core::requestSavePath);
    connect(mw, &MW::saveRequested, this, &Core::saveCurrentFile);
    connect(mw, &MW::saveAsRequested, this, &Core::saveCurrentFileAs);
    connect(mw, &MW::resizeRequested, this, &Core::resize);
    connect(mw, &MW::renameRequested, this, &Core::renameCurrentSelection);
    connect(mw, &MW::sortingSelected, this, &Core::sortBy);
    connect(mw, &MW::showFoldersChanged, this, &Core::setFoldersDisplay);
    connect(mw, &MW::discardEditsRequested, this, &Core::discardEdits);
    connect(mw, &MW::draggedOut, this, qOverload<>(&Core::onDraggedOut));

    connect(mw, &MW::playbackFinished, this, &Core::onPlaybackFinished);
    // Queued: the audio view may report a failure from inside open(), and moving on from there would start
    // the next file in the middle of showing this one.
    connect(mw, &MW::audioPlaybackFinished, this, &Core::onAudioPlaybackFinished, Qt::QueuedConnection);
    connect(mw, &MW::audioPlaybackFailed, this, &Core::onAudioPlaybackFailed, Qt::QueuedConnection);

    connect(mw, &MW::scalingRequested, this, &Core::scalingRequest);
    connect(model->scaler, &Scaler::scalingFinished, this, &Core::onScalingFinished);

    connect(model.get(), &DirectoryModel::fileAdded, this, &Core::onFileAdded);
    connect(model.get(), &DirectoryModel::fileRemoved, this, &Core::onFileRemoved);
    connect(model.get(), &DirectoryModel::fileRenamed, this, &Core::onFileRenamed);
    connect(model.get(), &DirectoryModel::fileModified, this, &Core::onFileModified);
    connect(model.get(), &DirectoryModel::loaded, this, &Core::onModelLoaded);
    connect(model.get(), &DirectoryModel::imageReady, this, &Core::onModelItemReady);
    connect(model.get(), &DirectoryModel::imageUpdated, this, &Core::onModelItemUpdated);
    connect(model.get(), &DirectoryModel::sortingChanged, this, &Core::onModelSortingChanged);
    connect(model.get(), &DirectoryModel::loadFailed, this, &Core::onLoadFailed);

    connect(&slideshowTimer, &QTimer::timeout, this, &Core::nextImageSlideshow);
}

void Core::initActions() {
    connect(actionManager, &ActionManager::nextImage, this, &Core::nextImage);
    connect(actionManager, &ActionManager::prevImage, this, &Core::prevImage);
    connect(actionManager, &ActionManager::fitWindow, mw, &MW::fitWindow);
    connect(actionManager, &ActionManager::fitWidth, mw, &MW::fitWidth);
    connect(actionManager, &ActionManager::fitNormal, mw, &MW::fitOriginal);
    connect(actionManager, &ActionManager::fitHeight, mw, &MW::fitHeight);
    connect(actionManager, &ActionManager::toggleFitMode, mw, &MW::switchFitMode);
    connect(actionManager, &ActionManager::toggleFullscreen, mw, &MW::triggerFullScreen);
    connect(actionManager, &ActionManager::zoomLock, mw, &MW::zoomLock);
    connect(actionManager, &ActionManager::lockView, mw, &MW::toggleLockView);
    connect(actionManager, &ActionManager::zoomIn, mw, &MW::zoomIn);
    connect(actionManager, &ActionManager::zoomOut, mw, &MW::zoomOut);
    connect(actionManager, &ActionManager::zoomInCursor, mw, &MW::zoomInCursor);
    connect(actionManager, &ActionManager::zoomOutCursor, mw, &MW::zoomOutCursor);
    connect(actionManager, &ActionManager::scrollUp, mw, &MW::scrollUp);
    connect(actionManager, &ActionManager::scrollDown, mw, &MW::scrollDown);
    connect(actionManager, &ActionManager::scrollLeft, mw, &MW::scrollLeft);
    connect(actionManager, &ActionManager::scrollRight, mw, &MW::scrollRight);
    connect(actionManager, &ActionManager::resize, this, &Core::showResizeDialog);
    connect(actionManager, &ActionManager::flipH, this, &Core::flipH);
    connect(actionManager, &ActionManager::flipV, this, &Core::flipV);
    connect(actionManager, &ActionManager::rotateLeft, this, &Core::rotateLeft);
    connect(actionManager, &ActionManager::rotateRight, this, &Core::rotateRight);
    connect(actionManager, &ActionManager::openSettings, mw, &MW::showSettings);
    connect(actionManager, &ActionManager::crop, this, &Core::toggleCropPanel);
    connect(actionManager, &ActionManager::setWallpaper, this, &Core::setWallpaper);
    connect(actionManager, &ActionManager::open, this, &Core::showOpenDialog);
    connect(actionManager, &ActionManager::save, this, &Core::saveCurrentFile);
    connect(actionManager, &ActionManager::saveAs, this, &Core::requestSavePath);
    connect(actionManager, &ActionManager::exit, this, &Core::close);
    connect(actionManager, &ActionManager::closeFullScreenOrExit, mw, &MW::closeFullScreenOrExit);
    connect(actionManager, &ActionManager::removeFile, this, &Core::removePermanent);
    connect(actionManager, &ActionManager::moveToTrash, this, &Core::moveToTrash);
    connect(actionManager, &ActionManager::copyFile, mw, &MW::triggerCopyOverlay);
    connect(actionManager, &ActionManager::moveFile, mw, &MW::triggerMoveOverlay);
    connect(actionManager, &ActionManager::jumpToFirst, this, &Core::jumpToFirst);
    connect(actionManager, &ActionManager::jumpToLast, this, &Core::jumpToLast);
    connect(actionManager, &ActionManager::runScript, this, &Core::runScript);
    connect(actionManager, &ActionManager::pauseVideo, mw, &MW::pauseVideo);
    connect(actionManager, &ActionManager::seekVideoForward, mw, &MW::seekVideoForward);
    connect(actionManager, &ActionManager::seekVideoBackward, mw, &MW::seekVideoBackward);
    connect(actionManager, &ActionManager::frameStep, mw, &MW::frameStep);
    connect(actionManager, &ActionManager::frameStepBack, mw, &MW::frameStepBack);
    connect(actionManager, &ActionManager::folderView, this, &Core::enableFolderView);
    connect(actionManager, &ActionManager::documentView, this, &Core::enableDocumentView);
    connect(actionManager, &ActionManager::toggleFolderView, this, &Core::toggleFolderView);
    connect(actionManager, &ActionManager::reloadImage, this, qOverload<>(&Core::reloadImage));
    connect(actionManager, &ActionManager::copyFileClipboard, this, &Core::copyFileClipboard);
    connect(actionManager, &ActionManager::copyPathClipboard, this, &Core::copyPathClipboard);
    connect(actionManager, &ActionManager::renameFile, this, &Core::showRenameDialog);
    connect(actionManager, &ActionManager::contextMenu, mw, &MW::showContextMenu);
    connect(actionManager, &ActionManager::toggleTransparencyGrid, mw, &MW::toggleTransparencyGrid);
    connect(actionManager, &ActionManager::sortByName, this, &Core::sortByName);
    connect(actionManager, &ActionManager::sortByTime, this, &Core::sortByTime);
    connect(actionManager, &ActionManager::sortBySize, this, &Core::sortBySize);
    connect(actionManager, &ActionManager::toggleImageInfo, mw, &MW::toggleImageInfoOverlay);
    connect(mw, &MW::requestFileInfo, this, &Core::requestFileInfo);
    connect(&fileInfoExtractor, &FileInfoExtractor::ready, this, &Core::onFileInfoReady);
    connect(actionManager, &ActionManager::toggleShuffle, this, &Core::toggleShuffle);
    connect(actionManager, &ActionManager::cycleAudioMode, this, &Core::cycleAudioMode);
    connect(actionManager, &ActionManager::toggleScalingFilter, mw, &MW::toggleScalingFilter);
    connect(actionManager, &ActionManager::showInDirectory, this, &Core::showInDirectory);
    connect(actionManager, &ActionManager::toggleMute, mw, &MW::toggleMute);
    connect(actionManager, &ActionManager::volumeUp, mw, &MW::volumeUp);
    connect(actionManager, &ActionManager::volumeDown, mw, &MW::volumeDown);
    connect(actionManager, &ActionManager::toggleSlideshow, this, &Core::toggleSlideshow);
    connect(actionManager, &ActionManager::goUp, this, &Core::loadParentDir);
    connect(actionManager, &ActionManager::discardEdits, this, &Core::discardEdits);
    connect(actionManager, &ActionManager::nextDirectory, this, &Core::nextDirectory);
    connect(actionManager, &ActionManager::prevDirectory, this, qOverload<>(&Core::prevDirectory));
    connect(actionManager, &ActionManager::print, this, &Core::print);
    connect(actionManager, &ActionManager::toggleFullscreenInfoBar, this, &Core::toggleFullscreenInfoBar);
    connect(actionManager, &ActionManager::pasteFile, this, &Core::openFromClipboard);
}

void Core::loadTranslation() {
    if(!translator)
        translator = new QTranslator;
    QString trPathFallback = QCoreApplication::applicationDirPath() + "/translations";
#ifdef TRANSLATIONS_PATH
    QString trPath = QString(TRANSLATIONS_PATH);
#else
    QString trPath = trPathFallback;
#endif
    QString localeName = settings->language();
    if(localeName == "system")
        localeName = QLocale::system().name();
    if(localeName.isEmpty() || localeName == "en_US") {
        QApplication::removeTranslator(translator);
        return;
    }
    QString trFile = trPath + "/" + localeName;
    QString trFileFallback = trPathFallback + "/" + localeName;
    if(!translator->load(trFile)) {
        qDebug() << "Could not load translation file: " << trFile;
        if(!translator->load(trFileFallback)) {
            qDebug() << "Could not load translation file: " << trFileFallback;
            return;
        }
    }
    QApplication::installTranslator(translator);
}

void Core::onUpdate() {
    QVersionNumber lastVer = settings->lastVersion();

    if(lastVer < QVersionNumber(0, 9, 2)) {
        actionManager->resetDefaults("print");
        actionManager->resetDefaults("openSettings");
    }

#ifdef USE_OPENCV
    if(lastVer < QVersionNumber(0, 9, 0))
        settings->setScalingFilter(QI_FILTER_CV_CUBIC);
#endif

    actionManager->adjustFromVersion(lastVer);

    qDebug() << "Updated: " << settings->lastVersion().toString() << ">" << appVersion.toString();
    QString changes = changelogForCurrentVersion();
    if(settings->showChangelogs() && !changes.isEmpty())
        mw->showChangelogWindow(changes);
    else
        mw->showMessage(tr("Updated: ") + settings->lastVersion().toString() + " > " + appVersion.toString(), 4000);
    settings->setLastVersion(appVersion);
}

// Pulls this version's section out of the bundled CHANGELOG.md -- the same file
// that sits at the repository root, referenced by resources.qrc rather than
// copied, so there is only ever one to keep current. Returns empty if the file
// or the section is missing, in which case onUpdate() just shows its one-line
// message as before.
QString Core::changelogForCurrentVersion() {
    QFile file(QStringLiteral(":/CHANGELOG.md"));
    if(!file.open(QIODevice::ReadOnly | QIODevice::Text))
        return {};
    QString const heading = QStringLiteral("## ") + appVersion.toString();
    QString const text = QString::fromUtf8(file.readAll());
    qsizetype start = text.indexOf(heading);
    if(start == -1)
        return {};
    // Up to the next version heading, so an upgrade does not replay history.
    qsizetype end = text.indexOf(QStringLiteral("\n## "), start + heading.size());
    return (end == -1 ? text.mid(start) : text.mid(start, end - start)).trimmed();
}

void Core::onFirstRun() {
    // mw->showSomeSortOfWelcomeScreen();
    mw->showMessage(tr("Welcome to ") + qApp->applicationName() + tr(" version ") + appVersion.toString() + "!", 4000);
    settings->setFirstRun(false);
    settings->setLastVersion(appVersion);
}

void Core::toggleShuffle() {
    if(shuffle) {
        mw->showMessage(tr("Shuffle mode: OFF"));
    } else {
        fileShuffle.reset();
        mw->showMessage(tr("Shuffle mode: ON"));
    }
    shuffle = !shuffle;
    updateInfoString();
}

// Only where the mode can matter: on an audio file, or in the folder view, where one may be playing or about
// to be picked. Over an image a stray press of the plain A key would quietly change how the next audio file
// plays, possibly days later.
void Core::cycleAudioMode() {
    if(!settings->audioPlayback() || (!mw->isShowingAudio() && mw->currentViewMode() != MODE_FOLDERVIEW))
        return;
    audioMode = static_cast<AudioPlaybackMode>((audioMode + 1) % (AUDIO_MODE_SHUFFLE + 1));
    settings->setAudioPlaybackMode(audioMode);
    mw->setAudioPlaybackMode(audioMode);
    switch(audioMode) {
    case AUDIO_MODE_SINGLE:
        mw->showMessage(tr("Playback: Single file"));
        break;
    case AUDIO_MODE_REPEAT:
        mw->showMessage(tr("Playback: Repeat track"));
        break;
    case AUDIO_MODE_FOLDER:
        mw->showMessage(tr("Playback: Play folder"));
        break;
    case AUDIO_MODE_SHUFFLE:
        mw->showMessage(tr("Playback: Shuffle"));
        break;
    }
}

void Core::toggleSlideshow() {
    if(slideshow) {
        stopSlideshow();
        mw->showMessage(tr("Slideshow: OFF"));

    } else {
        startSlideshow();
        mw->showMessage(tr("Slideshow: ON"));
    }
}

void Core::startSlideshow() {
    if(!slideshow) {
        // First, as it opens a file if there is none, and that ends a slideshow.
        enableDocumentView();
        slideshow = true;
        mw->setLoopPlayback(false);
        startSlideshowTimer();
        updateInfoString();
    }
}

void Core::stopSlideshow() {
    if(slideshow) {
        slideshow = false;
        mw->setLoopPlayback(true);
        slideshowTimer.stop();
        updateInfoString();
    }
}

// An end this soon after the file was opened means that it did not play.
static constexpr qint64 kMinPlayback = 250; // ms

void Core::onPlaybackFinished() {
    if(!slideshow)
        return;
    // A video that cannot be played gets the time of a picture. With a folder of them it would spin otherwise.
    if(playbackClock.isValid() && playbackClock.elapsed() < kMinPlayback)
        slideshowTimer.start();
    else
        nextImageSlideshow();
}

void Core::onAudioPlaybackFinished(QString file) {
    // From a file that has been replaced since; nothing to do with the current one.
    if(file != state.currentFilePath)
        return;
    // A file with no samples in it, such as a WAV that is all header, ends at once every time. Such an end counts as
    // a failure, so the continuous modes skip it like one, and stop rather than spin through a folder of them for ever.
    if(playbackClock.isValid() && playbackClock.elapsed() < kMinPlayback) {
        onAudioPlaybackFailed(file);
        return;
    }
    if((!slideshow && !audioModeNavigates()) || deferAudioEnd(file, false))
        return;
    // A track played, so whatever failed before may be worth another try on the next lap.
    deadAudio.clear();
    if(slideshow) {
        nextImageSlideshow();
    } else {
        audioForward = true;
        playAudio(nextAudio(true));
    }
}

// The view already says what went wrong. The slideshow and the continuous modes move on, as at the end of a
// track, in the direction they were going -- but a folder where nothing plays must not have them spin
// through it for ever, so they stop once nothing is left that has not failed since a track last played.
void Core::onAudioPlaybackFailed(QString file) {
    if(file != state.currentFilePath || !(slideshow || audioModeNavigates()) || deferAudioEnd(file, true))
        return;
    deadAudio.insert(file);
    if(slideshow) {
        if(deadAudio.size() < model->fileCount()) {
            nextImageSlideshow();
            return;
        }
        stopSlideshow();
    } else {
        QString const next = nextAudio(audioForward);
        // Shuffle going back past the start of what it played: stay here.
        if(next.isEmpty())
            return;
        if(next != file) {
            playAudio(next);
            return;
        }
    }
    deadAudio.clear();
    mw->showError(tr("Playback stopped: none of these files could be played"));
}

// What comes next depends on the folder's listing, which for a file opened from elsewhere is still on its
// way (see modelDelayLoad()): a short or broken track can end before it lands. Moving on -- or concluding
// that nothing here plays -- waits for onModelLoaded().
bool Core::deferAudioEnd(QString const &file, bool failed) {
    if(!folderListingPending && !model->isScanning())
        return false;
    deferredAudioEnd = file;
    deferredAudioFailed = failed;
    return true;
}

// currentImg lags behind currentFilePath while the next file loads; until it catches up, nothing counts
// as audio.
bool Core::currentIsAudio() {
    return state.currentImg && state.currentImg->type() == AUDIO &&
           state.currentImg->filePath() == state.currentFilePath;
}

// Play folder and Shuffle keep next/previous, and the end of a track, among the folder's audio files -- but
// only from an audio file, or from the track they are loading: next pressed again before it is ready still
// means the next track, not the next file. Anything else navigates as usual.
bool Core::audioModeNavigates() {
    if(audioMode != AUDIO_MODE_FOLDER && audioMode != AUDIO_MODE_SHUFFLE)
        return false;
    return currentIsAudio() || (!pendingAudio.isEmpty() && pendingAudio == state.currentFilePath);
}

// The folder's audio files as far as their names tell, less those known not to play: what a sniff found to
// be something else (see isAudioFile()), and what has failed since a track last played. The current file
// always stays in, as the place the step is taken from.
QStringList Core::audioPool() {
    QStringList files;
    files.reserve(model->fileCount());
    for(int i = 0; i < model->fileCount(); i++)
        files.append(model->filePathAt(i));
    // Video extensions too: an audio-only .webm, .mp4 or .mkv opens as audio.
    QList<QByteArray> const videoList = settings->videoFormats().values();
    QSet<QByteArray> const videoSuffixes(videoList.cbegin(), videoList.cend());
    QStringList pool = AudioNavigation::pool(files, state.currentFilePath, [&videoSuffixes](QString const &suffix) {
        QByteArray const name = suffix.toUtf8();
        return settings->isAudioSuffix(name) || videoSuffixes.contains(name);
    });
    pool.removeIf([this](QString const &path) {
        return path != state.currentFilePath && (deadAudio.contains(path) || !audioFiles.value(path, true));
    });
    return pool;
}

QString Core::adjacentAudio(QStringList const &pool, bool forward) {
    if(audioMode == AUDIO_MODE_SHUFFLE) {
        return forward ? audioShuffle.next(pool, state.currentFilePath)
                       : audioShuffle.prev(pool, state.currentFilePath);
    }
    return AudioNavigation::step(pool, state.currentFilePath, forward ? 1 : -1);
}

// A name cannot tell an audio-only .webm from a video, or a Vorbis .ogg from a Theora one, and a video
// reached this way would loop and end the run. So each candidate is sniffed before it is played: once per
// folder, and only when navigation gets to it.
bool Core::isAudioFile(QString const &path) {
    auto known = audioFiles.constFind(path);
    if(known == audioFiles.constEnd())
        known = audioFiles.insert(path, documentType(path) == AUDIO);
    return known.value();
}

// Where next or previous goes from the current track: empty for nowhere, the current track itself when
// nothing else in the folder plays.
QString Core::nextAudio(bool forward) {
    return AudioNavigation::pick(
        audioPool(), state.currentFilePath,
        [this, forward](QStringList const &pool) { return adjacentAudio(pool, forward); },
        [this](QString const &path) { return isAudioFile(path); });
}

// The current file again -- the only audio in its folder, or Shuffle going back past the start of its
// history (an empty path) -- starts over rather than being reloaded.
void Core::playAudio(QString const &path) {
    if(path.isEmpty() || path == state.currentFilePath) {
        playbackClock.start();
        mw->restartAudio();
        return;
    }
    pendingAudio = path;
    // Under the folder view this can only be the music moving on by itself, while the user may be in the
    // middle of picking files there to delete or move: the selection there is theirs, not the player's.
    loadFileIndex(model->indexOfFile(path), true, false, mw->currentViewMode() != MODE_FOLDERVIEW);
}

// What the playback modes know about a folder is about its files, and none of it carries over to another.
void Core::forgetAudioFolder() {
    audioShuffle.reset();
    audioFiles.clear();
    deadAudio.clear();
    pendingAudio.clear();
}

int Core::randomIndex(bool forward) {
    QStringList const files = model->fileList();
    QString file;
    if(!forward)
        file = fileShuffle.prev(files, state.currentFilePath, true);
    if(file.isEmpty()) // also if nothing is open, or if there is only one
        file = fileShuffle.next(files, state.currentFilePath);
    return model->indexOfFile(file);
}

// Asked for when the panel opens, and again whenever the image changes while it
// is open. Anything already running is discarded by the extractor's generation
// counter, so paging quickly through a folder cannot land stale metadata.
void Core::requestFileInfo() {
    if(!mw->imageInfoVisible() || state.currentFilePath.isEmpty())
        return;
    mw->setFileInfoLoading();
    fileInfoExtractor.request(state.currentFilePath);
}

void Core::onFileInfoReady(QString path, QVector<FileInfoSection> sections) {
    // Belt and braces on top of the generation counter: the panel must never
    // show one file's metadata under another file's name.
    if(path != state.currentFilePath)
        return;
    mw->setFileInfo(sections);
}

void Core::onModelLoaded() {
    folderListingPending = false;
    // See modelDelayLoad(): the image was loaded before its directory existed,
    // so give the freshly listed entry the image we already have rather than
    // decoding it a second time.
    if(reattachCurrentImageOnLoad) {
        reattachCurrentImageOnLoad = false;
        // Still that of the file before if this one could not be loaded.
        if(state.currentImg && state.currentImg->filePath() == state.currentFilePath)
            model->updateImage(state.currentFilePath, state.currentImg);
        updateInfoString();
    }
    thumbPanelPresenter.reloadModel();
    folderViewPresenter.reloadModel();
    // nextDirectory()/prevDirectory() asked for an entry that did not exist
    // until now. Open it before focusing, so the focus below is on the file
    // this actually selected.
    if(pendingSelection != SELECT_NONE) {
        PendingSelection const wanted = pendingSelection;
        pendingSelection = SELECT_NONE;
        if(model->fileCount())
            loadFileIndex(wanted == SELECT_LAST ? model->fileCount() - 1 : 0, false, true);
    }
    thumbPanelPresenter.selectAndFocus(state.currentFilePath);
    folderViewPresenter.selectAndFocus(state.currentFilePath);
    if(!deferredAudioEnd.isEmpty()) {
        QString const file = std::exchange(deferredAudioEnd, QString());
        deferredAudioFailed ? onAudioPlaybackFailed(file) : onAudioPlaybackFinished(file);
    }
}

void Core::onDirectoryViewFileActivated(QString filePath) {
    // we aren`t using async load so it won't flicker with empty view
    mw->enableDocumentView();
    // The track that kept playing under the folder view: going back to it must not start it over.
    if(filePath == state.currentFilePath && currentIsAudio() && mw->isShowingAudio())
        return;
    loadPath(filePath);
}

void Core::rotateLeft() {
    rotateByDegrees(-90);
}

void Core::rotateRight() {
    rotateByDegrees(90);
}

void Core::close() {
    closing = true;
    mw->close();
}

void Core::removePermanent() {
    auto paths = currentSelection();
    if(!paths.count())
        return;
    if(settings->confirmDelete()) {
        QString msg;
        if(paths.count() > 1)
            msg = tr("Delete ") + QString::number(paths.count()) + tr(" items permanently?");
        else
            msg = tr("Delete item permanently?");
        if(!mw->showConfirmation(tr("Delete permanently"), msg))
            return;
    }
    FileOpResult result;
    int successCount = 0;
    for(auto path : paths) {
        QFileInfo fi(path);
        if(fi.isDir())
            model->removeDir(path, false, true, result);
        else
            result = removeFile(path, false);
        if(result == FileOpResult::SUCCESS)
            successCount++;
    }
    if(paths.count() == 1) {
        if(result == FileOpResult::SUCCESS)
            mw->showMessageSuccess(tr("File removed"));
        else
            outputError(result);
    } else if(paths.count() > 1) {
        mw->showMessageSuccess(tr("Removed: ") + QString::number(successCount) + tr(" files"));
    }
}

void Core::moveToTrash() {
    auto paths = currentSelection();
    if(!paths.count())
        return;
    if(settings->confirmTrash()) {
        QString msg;
        if(paths.count() > 1)
            msg = tr("Move ") + QString::number(paths.count()) + tr(" items to trash?");
        else
            msg = tr("Move item to trash?");
        if(!mw->showConfirmation(tr("Move to trash"), msg))
            return;
    }
    FileOpResult result;
    int successCount = 0;
    for(auto path : paths) {
        result = removeFile(path, true);
        if(result == FileOpResult::SUCCESS)
            successCount++;
    }
    if(paths.count() == 1) {
        if(result == FileOpResult::SUCCESS)
            mw->showMessageSuccess(tr("Moved to trash"));
        else
            outputError(result);
    } else if(paths.count() > 1) {
        mw->showMessageSuccess(tr("Moved to trash: ") + QString::number(successCount) + tr(" files"));
    }
}

void Core::reloadImage() {
    reloadImage(selectedPath());
}

void Core::reloadImage(QString filePath) {
    if(model->isEmpty())
        return;
    model->reload(filePath);
}

void Core::enableFolderView() {
    if(mw->currentViewMode() == MODE_FOLDERVIEW)
        return;
    stopSlideshow();
    mw->enableFolderView();
}

void Core::enableDocumentView() {
    if(mw->currentViewMode() == MODE_DOCUMENT)
        return;
    mw->enableDocumentView();
    if(model && model->fileCount() && state.currentFilePath == "") {
        auto selected = folderViewPresenter.selectedPaths().value(0);
        // if it is a directory - ignore and just open the first file
        if(model->containsFile(selected))
            loadPath(selected);
        else
            loadPath(model->firstFile());
    } else if(folderViewBehind) {
        // The music moved on while the folder view was up; it opens on the track playing next time.
        folderViewPresenter.selectAndFocus(state.currentFilePath);
        folderViewBehind = false;
    }
}

void Core::toggleFolderView() {
    if(mw->currentViewMode() == MODE_FOLDERVIEW)
        enableDocumentView();
    else
        enableFolderView();
}

// TODO: also copy selection from folder view?
void Core::copyFileClipboard() {
    if(model->isEmpty())
        return;

    QMimeData *mimeData = getMimeDataForImage(model->getImage(selectedPath()), TARGET_CLIPBOARD);

    // mimeData->text() should already contain an url
    QByteArray gnomeFormat = QByteArray("copy\n").append(QUrl(mimeData->text()).toEncoded());
    mimeData->setData("x-special/gnome-copied-files", gnomeFormat);
    mimeData->setData("application/x-kde-cutselection", "0");

    QApplication::clipboard()->setMimeData(mimeData);
    mw->showMessage(tr("File copied"));
}

void Core::copyPathClipboard() {
    if(model->isEmpty())
        return;
    QApplication::clipboard()->setText(selectedPath());
    mw->showMessage(tr("Path copied"));
}

// open from clipboard
// todo: actual file paste into folderview (like filemanager)
void Core::openFromClipboard() {
    auto cb = QApplication::clipboard();
    auto mimeData = cb->mimeData();
    if(!mimeData)
        return;
    qDebug() << "=====================================";
    qDebug() << "hasUrls:" << mimeData->hasUrls();
    qDebug() << "hasImage:" << mimeData->hasImage();
    qDebug() << "hasText:" << mimeData->hasText();

    qDebug() << "TEXT:" << cb->text();

    // try opening url
    if(mimeData->hasUrls()) {
        auto url = mimeData->urls().first();
        QString path = url.toLocalFile();
        if(path.isEmpty()) {
            qDebug() << "Could not load url:" << url;
            qDebug() << "Currently only local files are supported.";
        } else if(loadPath(path)) {
            return;
        }
    }
    // try to save buffer image then open
    if(mimeData->hasImage()) {
        auto image = cb->image();
        if(image.isNull())
            return;
        QString destPath;
        if(!model->isEmpty())
            destPath = model->directoryPath() + "/";
        else
            destPath = QDir::homePath() + "/";
        destPath.append("clipboard.png");
        destPath = mw->getSaveFileName(destPath);
        if(destPath.isEmpty())
            return;

        // ------- temporarily copypasted from ImageStatic (needs refactoring)

        QString tmpPath =
            destPath + "_" + QString(QCryptographicHash::hash(destPath.toUtf8(), QCryptographicHash::Md5).toHex());
        QFileInfo fi(destPath);
        QString ext = fi.suffix();
        int quality = 95;
        if(ext.compare("png", Qt::CaseInsensitive) == 0)
            quality = 30;
        else if(ext.compare("jpg", Qt::CaseInsensitive) == 0 || ext.compare("jpeg", Qt::CaseInsensitive) == 0)
            quality = settings->JPEGSaveQuality();

        bool backupExists = false, success = false, originalExists = false;

        if(QFile::exists(destPath))
            originalExists = true;

        // backup the original file if possible
        if(originalExists) {
            QFile::remove(tmpPath);
            if(!QFile::copy(destPath, tmpPath)) {
                qDebug() << "Could not create file backup.";
                return;
            }
            backupExists = true;
        }
        // save file
        success = image.save(destPath, ext.toStdString().c_str(), quality);

        if(backupExists) {
            if(success) {
                // everything ok - remove the backup
                QFile file(tmpPath);
                file.remove();
            } else if(originalExists) {
                // revert on fail
                QFile::remove(destPath);
                QFile::copy(tmpPath, destPath);
                QFile::remove(tmpPath);
            }
        }
        // ------------------------------------------
        if(success) {
            model->discardEdits(destPath);
            loadPath(destPath);
        }
    }
}

void Core::onDropIn(const QMimeData *mimeData, QObject *source) {
    // ignore self
    if(source == this)
        return;
    // check for our needed mime type, here a file or a list of files
    if(mimeData->hasUrls()) {
        QStringList pathList;
        QList<QUrl> urlList = mimeData->urls();
        // extract the local paths of the files
        for(int i = 0; i < urlList.size(); ++i)
            pathList.append(urlList.at(i).toLocalFile());
        // try to open first file in the list
        loadPath(pathList.first());
    }
}

// drag'n'drop
// drag image out of the program
void Core::onDraggedOut() {
    onDraggedOut(currentSelection());
}

void Core::onDraggedOut(QList<QString> paths) {
    if(paths.isEmpty())
        return;
    QMimeData *mimeData;
    // single selection, image
    if(paths.count() == 1 && model->containsFile(paths.first())) {
        mimeData = getMimeDataForImage(model->getImage(paths.last()), TARGET_DROP);
    } else { // multi-selection, or single directory. drag urls
        mimeData = new QMimeData();
        QList<QUrl> urlList;
        for(auto path : paths)
            urlList << QUrl::fromLocalFile(path);
        mimeData->setUrls(urlList);
    }
    // auto thumb = Thumbnailer::getThumbnail(paths.last(), 100);
    mDrag = new QDrag(this);
    mDrag->setMimeData(mimeData);
    // mDrag->setPixmap(*thumb->pixmap().get());
    mDrag->exec(Qt::CopyAction | Qt::MoveAction | Qt::LinkAction, Qt::CopyAction);
}

QMimeData *Core::getMimeDataForImage(std::shared_ptr<Image> img, MimeDataTarget target) {
    QMimeData *mimeData = new QMimeData();
    if(!img)
        return mimeData;
    QString path = img->filePath();
    if(img->type() == STATIC) {
        if(img->isEdited()) {
            // TODO: cleanup temp files
            // meanwhile use generic name
            // path = settings->cacheDir() + img->baseName() + ".png";
            path = settings->tmpDir() + "image.png";
            // use faster compression for drag'n'drop
            int pngQuality = (target == TARGET_DROP) ? 80 : 30;
            img->getImage()->save(path, nullptr, pngQuality);
        }
    }
    // !!! using setImageData() while doing drag'n'drop hangs Xorg !!!
    // clipboard only! And only with pixels to give: a video or an audio file has none.
    if(target == TARGET_CLIPBOARD) {
        if(auto image = img->getImage())
            mimeData->setImageData(*image);
    }
    mimeData->setUrls({QUrl::fromLocalFile(path)});
    return mimeData;
}

void Core::sortBy(SortingMode mode) {
    model->setSortingMode(mode);
}

void Core::setFoldersDisplay(bool mode) {
    if(folderViewPresenter.showDirs() != mode)
        folderViewPresenter.setShowDirs(mode);
}

void Core::renameCurrentSelection(QString newName) {
    QString const path = renameTarget.isEmpty() ? selectedPath() : renameTarget;
    if(!model->fileCount() || newName.isEmpty() || path.isEmpty())
        return;
    QFileInfo const source(path);
    // Releasing the file below stops playback, which starts over from the beginning when it is shown again.
    // So everything that can be settled without touching the file is settled first: an unchanged name, and
    // a name that is taken, whose question is then asked with the music still playing.
    if(newName == source.fileName())
        return;
    bool overwrite = false;
    QFileInfo const target(source.absolutePath() + "/" + newName);
    if(target.exists()) {
        if(target.isDir()) {
            mw->toggleRenameOverlay(newName);
            outputError(FileOpResult::DESTINATION_DIR_EXISTS);
            return;
        }
        if(!mw->showConfirmation(tr("File exists"), tr("Overwrite file?"))) {
            // show rename dialog again
            mw->toggleRenameOverlay(newName);
            return;
        }
        overwrite = true;
    }
    // See releaseFile(). After a successful rename onFileRenamed() opens it under the new name.
    auto const closed = releaseFile(path);
    FileOpResult result;
    model->renameEntry(path, newName, overwrite, result);
    // Only if the name was taken in the meantime.
    if(result == FileOpResult::DESTINATION_DIR_EXISTS) {
        mw->toggleRenameOverlay(newName);
    } else if(result == FileOpResult::DESTINATION_FILE_EXISTS) {
        if(mw->showConfirmation(tr("File exists"), tr("Overwrite file?"))) {
            model->renameEntry(path, newName, true, result);
        } else {
            // show rename dialog again
            mw->toggleRenameOverlay(newName);
        }
    }
    if(closed && result != FileOpResult::SUCCESS)
        guiSetImage(closed);
    outputError(result);
}

// Animations and players read their file for as long as it is open, and Windows will not rename, move or
// delete a file that is open. If `path` is the current document and one of those, this closes it, and
// returns it so that a failed operation can show it again.
std::shared_ptr<Image> Core::releaseFile(QString const &path) {
    if(path.isEmpty() || path != state.currentFilePath || !state.currentImg || state.currentImg->filePath() != path)
        return nullptr;
    DocumentType const type = state.currentImg->type();
    if(type != ANIMATED && type != VIDEO && type != AUDIO)
        return nullptr;
    mw->closeImage();
    return state.currentImg;
}

// Without decoding anything: the document on screen is known, and a sniff answers for any other file.
DocumentType Core::documentType(QString const &path) {
    if(state.currentImg && state.currentImg->filePath() == path)
        return state.currentImg->type();
    return DocumentInfo(path).type();
}

// Saving re-encodes pixels, and an audio file or a video has none to offer.
bool Core::hasPixels(QString const &path) {
    DocumentType const type = documentType(path);
    return type != AUDIO && type != VIDEO;
}

FileOpResult Core::removeFile(QString filePath, bool trash) {
    if(model->isEmpty())
        return FileOpResult::NOTHING_TO_DO;
    auto const closed = releaseFile(filePath);
    FileOpResult result;
    model->removeFile(filePath, trash, result);
    if(result != FileOpResult::SUCCESS && closed)
        guiSetImage(closed);
    return result;
}

void Core::onFileRemoved(QString filePath, int index) {
    // no files left
    if(model->isEmpty()) {
        // First of all, as closing a track processes events, and the next file may come up in there already
        state.hasActiveImage = false;
        state.currentFilePath = "";
        mw->hideSaveOverlay();
        mw->closeImage();
    }
    // image mode && removed current file
    if(state.currentFilePath == filePath) {
        if(mw->currentViewMode() == MODE_DOCUMENT) {
            if(!loadFileIndex(index, true, settings->usePreloader()))
                loadFileIndex(--index, true, settings->usePreloader());
        } else {
            state.hasActiveImage = false;
            state.currentFilePath = "";
        }
    }
    updateInfoString();
}

void Core::onFileRenamed(QString fromPath, int /*indexFrom*/, QString toPath, int indexTo) {
    // It may have taken the place of the current file. The selection in the folder view is left to the user, as in
    // playAudio(): if it was this file, it still is.
    if(state.currentFilePath == fromPath || state.currentFilePath == toPath)
        loadFileIndex(indexTo, true, settings->usePreloader(), mw->currentViewMode() != MODE_FOLDERVIEW);
    else
        updateInfoString(); // the current file may have another position now
}

void Core::onFileAdded(QString filePath) {
    // update file count
    updateInfoString();
    if(model->fileCount() != 1 || state.currentFilePath != "")
        return;
    // The first one. The folder view only selects it, unless the user has selected one of the folders there: loading it
    // would play it.
    if(mw->currentViewMode() != MODE_FOLDERVIEW)
        loadFileIndex(0, false, settings->usePreloader());
    else if(folderViewPresenter.selectedPaths().isEmpty())
        folderViewPresenter.selectAndFocus(filePath);
}

// !! fixme
void Core::onFileModified(QString filePath) {
    Q_UNUSED(filePath)
}

void Core::outputError(const FileOpResult &error) const {
    if(error == FileOpResult::SUCCESS || error == FileOpResult::NOTHING_TO_DO)
        return;
    mw->showError(FileOperations::decodeResult(error));
    qDebug() << FileOperations::decodeResult(error);
}

void Core::showOpenDialog() {
    mw->showOpenDialog(model->directoryPath());
}

void Core::showInDirectory() {
    if(!model)
        return;
    if(selectedPath().isEmpty()) {
        QDesktopServices::openUrl(QUrl::fromLocalFile(model->directoryPath()));
        return;
    }
#if defined(__linux__) || defined(__FreeBSD__)
    QString fm = ScriptManager::runCommand("xdg-mime query default inode/directory");
    if(fm.contains("dolphin"))
        ScriptManager::runCommandDetached("dolphin --select " + selectedPath());
    else if(fm.contains("nautilus"))
        ScriptManager::runCommandDetached("nautilus --select " + selectedPath());
    else
        QDesktopServices::openUrl(QUrl::fromLocalFile(model->directoryPath()));
#elif __WIN32
    QStringList args;
    args << "/select," << QDir::toNativeSeparators(selectedPath());
    QProcess::startDetached("explorer", args);
#elif __APPLE__
    QStringList args;
    args << "-e";
    args << "tell application \"Finder\"";
    args << "-e";
    args << "activate";
    args << "-e";
    args << "select POSIX file \"" + selectedPath() + "\"";
    args << "-e";
    args << "end tell";
    QProcess::startDetached("osascript", args);
#else
    QDesktopServices::openUrl(QUrl::fromLocalFile(model->directoryPath()));
#endif
}

void Core::interactiveCopy(QList<QString> paths, QString destDirectory) {
    DialogResult overwriteFiles;
    for(auto path : paths) {
        doInteractiveCopy(path, destDirectory, overwriteFiles);
        if(overwriteFiles.cancel)
            return;
    }
}

// todo: replacing DIR with a FILE?
void Core::doInteractiveCopy(QString path, QString destDirectory, DialogResult &overwriteFiles) {
    QFileInfo srcFi(path);
    // SINGLE FILE COPY ===========================================================================
    if(!srcFi.isDir()) {
        FileOpResult result;
        model->copyFileTo(path, destDirectory, overwriteFiles, result);
        if(result == FileOpResult::DESTINATION_FILE_EXISTS) {
            if(overwriteFiles.all) // skipping all
                return;
            overwriteFiles = mw->fileReplaceDialog(srcFi.absoluteFilePath(), destDirectory + "/" + srcFi.fileName(),
                                                   FILE_TO_FILE, true);
            if(!overwriteFiles || overwriteFiles.cancel)
                return;
            model->copyFileTo(path, destDirectory, true, result);
        }
        if(result != FileOpResult::SUCCESS && !(result == FileOpResult::DESTINATION_FILE_EXISTS && !overwriteFiles)) {
            mw->showError(FileOperations::decodeResult(result));
            qDebug() << FileOperations::decodeResult(result);
        }
        if(!overwriteFiles.all) // copy attempt done; reset temporary flag
            overwriteFiles.yes = false;
        return;
    }
    // DIR COPY (RECURSIVE) =======================================================================
    QDir srcDir(srcFi.absoluteFilePath());
    QFileInfo dstFi(destDirectory + "/" + srcFi.baseName());
    QDir dstDir(dstFi.absoluteFilePath());
    if(dstFi.exists() && !dstFi.isDir()) { // overwriting file with a folder
        if(!overwriteFiles && !overwriteFiles.all) {
            overwriteFiles =
                mw->fileReplaceDialog(srcFi.absoluteFilePath(), dstFi.absoluteFilePath(), DIR_TO_FILE, true);
            if(!overwriteFiles || overwriteFiles.cancel)
                return;
            if(!overwriteFiles.all) // reset temp flag right away
                overwriteFiles.yes = false;
        }
        // remove dst file; give up if not writable
        FileOpResult result;
        FileOperations::removeFile(dstFi.absoluteFilePath(), result);
        if(result != FileOpResult::SUCCESS) {
            mw->showError(FileOperations::decodeResult(result));
            qDebug() << FileOperations::decodeResult(result);
            return;
        }
    } else if(!dstDir.mkpath(".")) {
        mw->showError(tr("Could not create directory ") + dstDir.absolutePath());
        qDebug() << "Could not create directory " << dstDir.absolutePath();
        return;
    }
    // copy all contents
    // TODO: skip symlinks? test
    QStringList entryList =
        srcDir.entryList(QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System);
    for(auto entry : entryList) {
        doInteractiveCopy(srcDir.absolutePath() + "/" + entry, dstDir.absolutePath(), overwriteFiles);
        if(overwriteFiles.cancel)
            return;
    }
}
// -----------------------------------------------------------------------------------

void Core::interactiveMove(QList<QString> paths, QString destDirectory) {
    DialogResult overwriteFiles;
    for(auto path : paths) {
        doInteractiveMove(path, destDirectory, overwriteFiles);
        if(overwriteFiles.cancel)
            return;
    }
}

// todo: replacing DIR with a FILE?
void Core::doInteractiveMove(QString path, QString destDirectory, DialogResult &overwriteFiles) {
    QFileInfo srcFi(path);
    // SINGLE FILE MOVE ===========================================================================
    if(!srcFi.isDir()) {
        FileOpResult result = FileOpResult::NOTHING_TO_DO;
        // Into its own folder nothing moves (FileOperations says so too, but only after the file was closed),
        // and a question about replacing a file is asked with the file still playing. Releasing it stops
        // playback, which starts over when the file is shown again, so neither should cost that.
        bool const ownFolder = destDirectory == srcFi.absolutePath();
        QFileInfo const destFi(destDirectory + "/" + srcFi.fileName());
        if(!ownFolder && !overwriteFiles && destFi.exists() && !destFi.isDir()) {
            if(overwriteFiles.all) // skipping all
                return;
            overwriteFiles =
                mw->fileReplaceDialog(srcFi.absoluteFilePath(), destFi.absoluteFilePath(), FILE_TO_FILE, true);
            if(!overwriteFiles || overwriteFiles.cancel)
                return;
        }
        // See releaseFile(). Shown again whichever way this returns, unless the file did move.
        auto const closed = ownFolder ? nullptr : releaseFile(path);
        auto const reopen = qScopeGuard([&] {
            if(closed && result != FileOpResult::SUCCESS)
                guiSetImage(closed);
        });
        model->moveFileTo(path, destDirectory, overwriteFiles, result);
        if(result == FileOpResult::DESTINATION_FILE_EXISTS) {
            if(overwriteFiles.all) // skipping all
                return;
            overwriteFiles = mw->fileReplaceDialog(srcFi.absoluteFilePath(), destDirectory + "/" + srcFi.fileName(),
                                                   FILE_TO_FILE, true);
            if(!overwriteFiles || overwriteFiles.cancel)
                return;
            model->moveFileTo(path, destDirectory, true, result);
        }
        if(result != FileOpResult::SUCCESS && !(result == FileOpResult::DESTINATION_FILE_EXISTS && !overwriteFiles)) {
            mw->showError(FileOperations::decodeResult(result));
            qDebug() << FileOperations::decodeResult(result);
        }
        if(!overwriteFiles.all) // move attempt done; reset temporary flag
            overwriteFiles.yes = false;
        return;
    }
    // DIR MOVE (RECURSIVE) =======================================================================
    QDir srcDir(srcFi.absoluteFilePath());
    QFileInfo dstFi(destDirectory + "/" + srcFi.baseName());
    QDir dstDir(dstFi.absoluteFilePath());
    if(dstFi.exists() && !dstFi.isDir()) { // overwriting file with a folder
        if(!overwriteFiles && !overwriteFiles.all) {
            overwriteFiles =
                mw->fileReplaceDialog(srcFi.absoluteFilePath(), dstFi.absoluteFilePath(), DIR_TO_FILE, true);
            if(!overwriteFiles || overwriteFiles.cancel)
                return;
            if(!overwriteFiles.all) // reset temp flag right away
                overwriteFiles.yes = false;
        }
        // remove dst file; give up if not writable
        FileOpResult result;
        FileOperations::removeFile(dstFi.absoluteFilePath(), result);
        if(result != FileOpResult::SUCCESS) {
            mw->showError(FileOperations::decodeResult(result));
            qDebug() << FileOperations::decodeResult(result);
            return;
        }
    } else if(!dstDir.mkpath(".")) {
        mw->showError(tr("Could not create directory ") + dstDir.absolutePath());
        qDebug() << "Could not create directory " << dstDir.absolutePath();
        return;
    }
    // move all contents
    // TODO: skip symlinks? test
    QStringList entryList =
        srcDir.entryList(QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System);
    for(auto entry : entryList) {
        doInteractiveMove(srcDir.absolutePath() + "/" + entry, dstDir.absolutePath(), overwriteFiles);
        if(overwriteFiles.cancel)
            return;
    }
    FileOpResult dirRmRes;
    model->removeDir(srcDir.absolutePath(), false, false, dirRmRes);
}

// -----------------------------------------------------------------------------------

void Core::copyPathsTo(QList<QString> paths, QString destDirectory) {
    interactiveCopy(paths, destDirectory);
}

void Core::movePathsTo(QList<QString> paths, QString destDirectory) {
    interactiveMove(paths, destDirectory);
}

void Core::moveCurrentFile(QString destDirectory) {
    if(model->isEmpty())
        return;
    QString const path = selectedPath();
    QFileInfo const source(path);
    // As in doInteractiveMove(): nothing to do for its own folder, and the question comes before the file is
    // released, so that neither restarts playback.
    if(destDirectory == source.absolutePath())
        return;
    bool overwrite = false;
    QFileInfo const target(destDirectory + "/" + source.fileName());
    if(target.exists() && !target.isDir()) {
        if(!mw->showConfirmation(tr("File exists"), tr("Destination file exists. Overwrite?")))
            return;
        overwrite = true;
    }
    // pause updates to avoid flicker
    mw->setUpdatesEnabled(false);
    // move fails during file playback, so we close it temporarily
    auto const closed = releaseFile(path);
    FileOpResult result;
    model->moveFileTo(path, destDirectory, overwrite, result);
    if(result == FileOpResult::SUCCESS) {
        mw->showMessageSuccess(tr("File moved."));
    } else if(result == FileOpResult::DESTINATION_FILE_EXISTS) {
        if(mw->showConfirmation(tr("File exists"), tr("Destination file exists. Overwrite?")))
            model->moveFileTo(path, destDirectory, true, result);
    }
    if(result != FileOpResult::SUCCESS) {
        if(closed)
            guiSetImage(closed);
        updateInfoString();
        if(result != FileOpResult::DESTINATION_FILE_EXISTS)
            outputError(result);
    }
    mw->setUpdatesEnabled(true);
    mw->repaint();
}

void Core::copyCurrentFile(QString destDirectory) {
    if(model->isEmpty())
        return;
    FileOpResult result;
    model->copyFileTo(selectedPath(), destDirectory, false, result);
    if(result == FileOpResult::SUCCESS) {
        mw->showMessageSuccess(tr("File copied."));
    } else if(result == FileOpResult::DESTINATION_FILE_EXISTS) {
        if(mw->showConfirmation(tr("File exists"), tr("Destination file exists. Overwrite?")))
            model->copyFileTo(selectedPath(), destDirectory, true, result);
    }
    if(result != FileOpResult::SUCCESS && result != FileOpResult::DESTINATION_FILE_EXISTS)
        outputError(result);
}

void Core::toggleCropPanel() {
    if(model->isEmpty())
        return;
    if(mw->isCropPanelActive()) {
        mw->triggerCropPanel();
    } else if(state.hasActiveImage) {
        mw->triggerCropPanel();
    }
}

void Core::toggleFullscreenInfoBar() {
    mw->toggleFullscreenInfoBar();
}

// See hasPixels().
void Core::requestSavePath() {
    if(model->isEmpty() || !hasPixels(selectedPath()))
        return;
    mw->showSaveDialog(selectedPath());
}

void Core::showResizeDialog() {
    if(model->isEmpty())
        return;
    auto img = model->getImage(selectedPath());
    if(img && img->type() != AUDIO)
        mw->showResizeDialog(img->size());
}

// ---------------------------------------------------------------- image operations

std::shared_ptr<ImageStatic> Core::getEditableImage(const QString &filePath) {
    return std::dynamic_pointer_cast<ImageStatic>(model->getImage(filePath));
}

template<typename... Args>
void Core::edit_template(bool save, QString action,
                         const std::function<QImage *(std::shared_ptr<const QImage>, Args...)> &editFunc,
                         Args &&...as) {
    if(model->isEmpty())
        return;
    auto const paths = currentSelection(); // what the question is about, even if it has gone by the time of the answer
    if(save && !mw->showConfirmation(action, tr("Perform action \"") + action + "\"? \n\n" +
                                                 tr("Changes will be saved immediately.")))
        return;
    for(auto const &path : paths) {
        auto img = getEditableImage(path);
        if(!img)
            continue;
        img->setEditedImage(std::unique_ptr<const QImage>(editFunc(img->getImage(), std::forward<Args>(as)...)));
        model->updateImage(path, std::static_pointer_cast<Image>(img));
        if(save) {
            saveFile(path);
            if(state.currentFilePath != path)
                model->unload(path);
        }
    }
    updateInfoString();
}

void Core::flipH() {
    edit_template((mw->currentViewMode() == MODE_FOLDERVIEW), tr("Flip horizontal"), {ImageLib::flippedH});
}

void Core::flipV() {
    edit_template((mw->currentViewMode() == MODE_FOLDERVIEW), tr("Flip vertical"), {ImageLib::flippedV});
}

void Core::rotateByDegrees(int degrees) {
    edit_template((mw->currentViewMode() == MODE_FOLDERVIEW), tr("Rotate"), {ImageLib::rotated}, degrees);
}

void Core::resize(QSize size) {
    edit_template(false, tr("Resize"), {ImageLib::scaled}, size, QI_FILTER_BILINEAR);
}

void Core::crop(QRect rect) {
    if(mw->currentViewMode() == MODE_FOLDERVIEW)
        return;
    edit_template(false, tr("Crop"), {ImageLib::cropped}, rect);
}

void Core::cropAndSave(QRect rect) {
    if(mw->currentViewMode() == MODE_FOLDERVIEW)
        return;
    QString const path = selectedPath(); // which can be another one once the result has been put on screen
    edit_template(false, tr("Crop"), {ImageLib::cropped}, rect);
    saveFile(path);
    updateInfoString();
}

// ---------------------------------------------------------------- image operations ^

bool Core::saveFile(const QString &filePath) {
    return saveFile(filePath, filePath);
}

bool Core::saveFile(const QString &filePath, const QString &newPath) {
    if(!model->saveFile(filePath, newPath))
        return false;
    mw->hideSaveOverlay();
    // switch to the new file
    if(model->containsFile(newPath) && state.currentFilePath != newPath) {
        discardEdits();
        if(mw->currentViewMode() == MODE_DOCUMENT)
            loadPath(newPath);
    }
    return true;
}

void Core::saveCurrentFile() {
    saveCurrentFileAs(selectedPath());
}

void Core::saveCurrentFileAs(QString destPath) {
    // Nothing to save is not a failure to save: no error, the same as Save As not offering a dialog.
    if(model->isEmpty() || !hasPixels(selectedPath()))
        return;
    if(saveFile(selectedPath(), destPath)) {
        mw->showMessageSuccess(tr("File saved"));
        updateInfoString();
    } else {
        mw->showError(tr("Could not save file"));
    }
}

void Core::discardEdits() {
    if(model->isEmpty())
        return;

    model->discardEdits(selectedPath());
    mw->hideSaveOverlay();
}

// todo: remove?
QString Core::selectedPath() {
    if(!model)
        return "";
    else if(mw->currentViewMode() == MODE_FOLDERVIEW) {
        // Nothing is selected in an empty folder, nor in one that is still being read.
        auto selected = folderViewPresenter.selectedPaths();
        return selected.isEmpty() ? "" : selected.last();
    } else
        return state.currentFilePath;
}

QList<QString> Core::currentSelection() {
    if(!model)
        return QList<QString>();
    else if(mw->currentViewMode() == MODE_FOLDERVIEW)
        return folderViewPresenter.selectedPaths();
    else
        return QList<QString>() << state.currentFilePath;
}

//------------------------

void Core::sortByName() {
    auto mode = SortingMode::SORT_NAME;
    if(model->sortingMode() == mode)
        mode = SortingMode::SORT_NAME_DESC;
    model->setSortingMode(mode);
}

void Core::sortByTime() {
    auto mode = SortingMode::SORT_TIME;
    if(model->sortingMode() == mode)
        mode = SortingMode::SORT_TIME_DESC;
    model->setSortingMode(mode);
}

void Core::sortBySize() {
    auto mode = SortingMode::SORT_SIZE;
    if(model->sortingMode() == mode)
        mode = SortingMode::SORT_SIZE_DESC;
    model->setSortingMode(mode);
}

void Core::showRenameDialog() {
    if(model->isEmpty())
        return;
    // Kept for renameCurrentSelection(): the current file and the selection can change while the overlay is
    // up -- audio moves on to the next track by itself -- and the name typed is for this file.
    renameTarget = selectedPath();
    QFileInfo fi(renameTarget);
    mw->toggleRenameOverlay(fi.fileName());
}

void Core::runScript(const QString &scriptName) {
    if(model->isEmpty())
        return;
    // Null for a file that cannot be loaded at all, which the script manager would dereference.
    auto img = model->getImage(selectedPath());
    if(img)
        scriptManager->runScript(scriptName, img);
}

void Core::setWallpaper() {
    if(model->isEmpty() || selectedPath().isEmpty())
        return;
    auto img = model->getImage(selectedPath());
    if(img->type() != DocumentType::STATIC) {
        mw->showMessage("Set wallpaper: file not supported");
        return;
    }
#ifdef __WIN32
    // set fit mode (registry)
    LONG status;
    HKEY hKey;
    status = RegOpenKeyEx(HKEY_CURRENT_USER, TEXT("Control Panel\\Desktop"), 0, KEY_WRITE, &hKey);
    if((status == ERROR_SUCCESS) && (hKey != NULL)) {
        LPCTSTR value = TEXT("WallpaperStyle");
        LPCTSTR data = TEXT("10");
        status = RegSetValueEx(hKey, value, 0, REG_SZ, (LPBYTE)data, _tcslen(data) + 1);
        RegCloseKey(hKey);
    }
    // set wallpaper path
    SystemParametersInfoW(SPI_SETDESKWALLPAPER, 0, (char *)(selectedPath().toStdWString().c_str()),
                          SPIF_UPDATEINIFILE | SPIF_SENDWININICHANGE);
#else
    auto session = qgetenv("DESKTOP_SESSION").toLower();
    if(session.contains("plasma"))
        ScriptManager::runCommand("plasma-apply-wallpaperimage \"" + selectedPath() + "\"");
    else if(session.contains("gnome"))
        ScriptManager::runCommand("gsettings set org.gnome.desktop.background picture-uri \"" + selectedPath() + "\"");
    else
        mw->showMessage("Action is not supported in your desktop session (\"" + session + "\")", 3000);
#endif
}

void Core::print() {
    if(model->isEmpty())
        return;
    PrintDialog p(mw);
    auto img = model->getImage(selectedPath());
    if(!img) {
        mw->showError(tr("Could not open image"));
        return;
    }
    if(img->type() != DocumentType::STATIC) {
        mw->showError(tr("Can only print static images"));
        return;
    }
    QString pdfPath = model->directoryPath() + "/" + img->baseName() + ".pdf";
    p.setImage(img->getImage());
    p.setOutputPath(pdfPath);
    p.exec();
}

void Core::scalingRequest(QSize size, ScalingFilter filter) {
    // filter out an unnecessary scale request at statup
    if(mw->isVisible() && state.hasActiveImage) {
        std::shared_ptr<Image> forScale = model->getImage(state.currentFilePath);
        if(forScale) {
            model->scaler->requestScaled(ScalerRequest(forScale, size, state.currentFilePath, filter));
        }
    }
}

// TODO: don't use connect? otherwise there is no point using unique_ptr
void Core::onScalingFinished(QPixmap *scaled, ScalerRequest req) {
    if(state.hasActiveImage /* TODO: a better fix > */ && req.path == state.currentFilePath) {
        mw->onScalingFinished(std::unique_ptr<QPixmap>(scaled));
    } else {
        delete scaled;
    }
}

// reset state; clear cache; etc
void Core::reset() {
    // Audio plays on under the folder view, but only while it shows the track's own folder. Once it moves to
    // another, nothing here refers to the track any more: its end could not go on to the next one, and
    // picking it again would start it over. So it stops with the folder it belongs to.
    if(mw->isShowingAudio())
        mw->closeImage();
    state.hasActiveImage = false;
    state.currentFilePath = "";
    forgetAudioFolder();
    model->setDirectory("");
}

// For a file that is not in the directory listing. The listing goes by extension, so the extension gets
// the same answer here; failing that, the mime type. That is compared through inherits(), which resolves
// aliases and parents: mime databases name the same format differently (a .ogg is audio/vorbis to one and
// audio/x-vorbis+ogg to another), and an exact name check turned such files away.
static bool isOpenable(QFileInfo const &fileInfo) {
    QByteArray const suffix = fileInfo.suffix().toLower().toUtf8();
    if(!suffix.isEmpty() && settings->isSupportedFormat(suffix))
        return true;
    QMimeType const type = QMimeDatabase().mimeTypeForFile(fileInfo.absoluteFilePath());
    QStringList const supported = settings->supportedMimeTypes();
    return std::any_of(supported.cbegin(), supported.cend(),
                       [&type](QString const &name) { return type.inherits(name); });
}

bool Core::loadPath(QString path) {
    if(path.isEmpty())
        return false;
    if(path.startsWith("file://", Qt::CaseInsensitive))
        path.remove(0, 7);

    stopSlideshow();
    deadAudio.clear();
    pendingAudio.clear();
    QFileInfo const fileInfo(path);
    QString const filePath = fileInfo.absoluteFilePath();
    if(fileInfo.isDir()) {
        state.delayModel = false;
        state.directoryPath = QDir(path).absolutePath();
    } else if(fileInfo.isFile() &&
              // Not listed (yet): another folder, the command line, a drop.
              (model->containsFile(filePath) || (isOpenable(fileInfo) && model->forceInsert(filePath)))) {
        state.directoryPath = fileInfo.absolutePath();
        state.delayModel = model->directoryPath() != state.directoryPath;
    } else {
        // With nothing changed, or the next file that can be opened would bring up the folder of this one.
        mw->showError(tr("Could not open path: ") + path);
        qDebug() << "Could not open path: " << path;
        return false;
    }
    if(!state.delayModel && !setDirectory(state.directoryPath))
        return false;

    // load file / folderview
    if(fileInfo.isFile()) {
        mw->enableDocumentView();
        // Not before, as that processes events: with a file less, the others have another place.
        return loadFileIndex(model->indexOfFile(filePath), false, settings->usePreloader());
    } else {
        mw->enableFolderView();
        return true;
    }
}

bool Core::setDirectory(QString path) {
    // Whatever the last caller wanted to open, it is not in this directory.
    pendingSelection = SELECT_NONE;
    if(model->directoryPath() != path) {
        this->reset();
        if(!model->setDirectory(path)) {
            mw->showError(tr("Could not load folder: ") + path);
            return false;
        }
        mw->setDirectoryPath(path);
    }
    return true;
}

bool Core::loadFileIndex(int index, bool async, bool preload, bool followInFolderView) {
    if(!model)
        return false;
    auto entry = model->fileEntryAt(index);
    if(entry.path.isEmpty())
        return false;
    QString const previous = std::exchange(state.currentFilePath, entry.path);
    slideshowTimer.stop(); // of the file before; what follows takes a while, and may process events
    model->unloadExcept(entry.path, preload);
    // How long a slideshow stays here depends on what it is, so that has to be known.
    model->load(entry.path, async && !slideshow);
    if(preload) {
        model->preload(model->nextOf(entry.path));
        model->preload(model->prevOf(entry.path));
    }
    thumbPanelPresenter.selectAndFocus(entry.path);
    // Unless asked not to, and then still while the selection there is just the previous file, which the
    // user has not touched: picking that would play it again rather than go back to this one.
    if(followInFolderView || folderViewPresenter.selectedPaths() == QList<QString>{previous}) {
        folderViewPresenter.selectAndFocus(entry.path);
        folderViewBehind = false;
    } else {
        folderViewBehind = true;
    }
    updateInfoString();
    if(slideshow)
        startSlideshowTimer();
    return true;
}

void Core::loadParentDir() {
    if(model->directoryPath().isEmpty() || mw->currentViewMode() != MODE_FOLDERVIEW)
        return;
    stopSlideshow();
    QFileInfo currentDir(model->directoryPath());
    QFileInfo parentDir(currentDir.absolutePath());
    if(parentDir.exists() && parentDir.isReadable())
        loadPath(parentDir.absoluteFilePath());
    folderViewPresenter.selectAndFocus(currentDir.absoluteFilePath());
}

void Core::nextDirectory() {
    if(model->directoryPath().isEmpty() || mw->currentViewMode() != MODE_DOCUMENT)
        return;
    stopSlideshow();
    QFileInfo currentDir(model->directoryPath());
    QFileInfo parentDir(currentDir.absolutePath());
    if(parentDir.exists() && parentDir.isReadable()) {
        // Blocking on purpose: this manager exists only to answer one
        // question and is gone on the next line, so there is nothing to wait
        // for a signal with.
        DirectoryManager dm;
        if(!dm.setDirectoryBlocking(parentDir.absoluteFilePath()))
            return;
        QString next = dm.nextOfDir(model->directoryPath());
        if(!next.isEmpty()) {
            if(!setDirectory(next))
                return;
            QFileInfo fi(next);
            mw->showMessageDirectory(fi.baseName());
            // The listing runs on a worker now, so the folder is still empty
            // here and there is nothing to open yet. onModelLoaded() does it
            // once the entries arrive.
            pendingSelection = SELECT_FIRST;
        } else {
            mw->showMessageDirectoryEnd();
        }
    }
}

void Core::prevDirectory(bool selectLast) {
    if(model->directoryPath().isEmpty() || mw->currentViewMode() != MODE_DOCUMENT)
        return;
    QFileInfo currentDir(model->directoryPath());
    QFileInfo parentDir(currentDir.absolutePath());
    if(parentDir.exists() && parentDir.isReadable()) {
        // Blocking, for the same reason as nextDirectory().
        DirectoryManager dm;
        dm.setDirectoryBlocking(parentDir.absoluteFilePath());
        QString prev = dm.prevOfDir(model->directoryPath());
        if(!prev.isEmpty()) {
            if(!setDirectory(prev))
                return;
            QFileInfo fi(prev);
            mw->showMessageDirectory(fi.baseName());
            // Deferred for the same reason as in nextDirectory().
            pendingSelection = selectLast ? SELECT_LAST : SELECT_FIRST;
        } else {
            mw->showMessageDirectoryStart();
        }
    }
}

void Core::prevDirectory() {
    prevDirectory(false);
}

void Core::nextImage() {
    if(mw->currentViewMode() == MODE_FOLDERVIEW)
        return;
    // The listing runs on a worker, so a folder can be legitimately empty for
    // several seconds on a slow share. Say why the keypress did nothing rather
    // than ignoring it -- and, more importantly, do not fall through to the
    // FOLDER_END_GOTO_ADJACENT branch below, which lists the parent directory
    // synchronously and would freeze the window the worker exists to keep free.
    // Until a file opened from elsewhere has its folder listed, the model is still the previous folder's.
    if(model->isScanning() || folderListingPending) {
        mw->showMessageLoadingFolder();
        return;
    }
    if(model->isEmpty() && folderEndAction != FOLDER_END_GOTO_ADJACENT)
        return;
    stopSlideshow();
    deadAudio.clear();
    if(audioModeNavigates()) {
        audioForward = true;
        playAudio(nextAudio(true));
        return;
    }
    if(shuffle) {
        loadFileIndex(randomIndex(true), true, false);
        return;
    }
    int newIndex = model->indexOfFile(state.currentFilePath) + 1;
    if(newIndex >= model->fileCount()) {
        if(folderEndAction == FOLDER_END_LOOP) {
            newIndex = 0;
        } else if(folderEndAction == FOLDER_END_GOTO_ADJACENT) {
            nextDirectory();
            return;
        } else {
            if(!model->loaderBusy())
                mw->showMessageDirectoryEnd();
            return;
        }
    }
    loadFileIndex(newIndex, true, settings->usePreloader());
}

void Core::prevImage() {
    if(mw->currentViewMode() == MODE_FOLDERVIEW)
        return;
    // The listing runs on a worker, so a folder can be legitimately empty for
    // several seconds on a slow share. Say why the keypress did nothing rather
    // than ignoring it -- and, more importantly, do not fall through to the
    // FOLDER_END_GOTO_ADJACENT branch below, which lists the parent directory
    // synchronously and would freeze the window the worker exists to keep free.
    // Until a file opened from elsewhere has its folder listed, the model is still the previous folder's.
    if(model->isScanning() || folderListingPending) {
        mw->showMessageLoadingFolder();
        return;
    }
    if(model->isEmpty() && folderEndAction != FOLDER_END_GOTO_ADJACENT)
        return;
    stopSlideshow();
    deadAudio.clear();
    if(audioModeNavigates()) {
        audioForward = false;
        playAudio(nextAudio(false));
        return;
    }
    if(shuffle) {
        loadFileIndex(randomIndex(false), true, false);
        return;
    }

    int newIndex = model->indexOfFile(state.currentFilePath) - 1;
    if(newIndex < 0) {
        if(folderEndAction == FOLDER_END_LOOP) {
            newIndex = model->fileCount() - 1;
        } else if(folderEndAction == FOLDER_END_GOTO_ADJACENT) {
            prevDirectory(true);
            return;
        } else {
            if(!model->loaderBusy())
                mw->showMessageDirectoryStart();
            return;
        }
    }
    loadFileIndex(newIndex, true, settings->usePreloader());
}

void Core::nextImageSlideshow() {
    if(model->isEmpty() || mw->currentViewMode() == MODE_FOLDERVIEW)
        return;
    if(shuffle) {
        loadFileIndex(randomIndex(true), false, false);
    } else {
        int newIndex = model->indexOfFile(state.currentFilePath) + 1;
        if(newIndex >= model->fileCount()) {
            if(loopSlideshow) {
                newIndex = 0;
            } else {
                stopSlideshow();
                mw->showMessage(tr("End of directory."));
                return;
            }
        }
        loadFileIndex(newIndex, false, true);
    }
}

void Core::startSlideshowTimer() {
    slideshowTimer.stop(); // it may run for this file already, see guiSetImage()
    // start timer only for static images or single frame gifs, and for what could not be loaded
    // for proper gifs and video we get a playbackFinished() signal
    auto img = model->getImage(state.currentFilePath);
    if(!img || img->type() == STATIC) {
        slideshowTimer.start();
    } else if(img->type() == ANIMATED) {
        auto anim = dynamic_cast<ImageAnimated *>(img.get());
        if(anim && anim->frameCount() <= 1)
            slideshowTimer.start();
    } else if(img->type() == AUDIO && !mw->isAudioPlaying()) {
        // Ended, paused or failed: no end is on its way to move the slideshow on, so the timer does, as for a
        // still image. The usual case is a slideshow started on a track that has already played.
        slideshowTimer.start();
    }
}

void Core::jumpToFirst() {
    if(model->isEmpty())
        return;
    stopSlideshow();
    loadFileIndex(0, true, settings->usePreloader());
    mw->showMessageDirectoryStart();
}

void Core::jumpToLast() {
    if(model->isEmpty())
        return;
    stopSlideshow();
    loadFileIndex(model->fileCount() - 1, true, settings->usePreloader());
    mw->showMessageDirectoryEnd();
}

void Core::onLoadFailed(const QString &path) {
    mw->showMessage(tr("Load failed: ") + path);
    if(path == pendingAudio)
        pendingAudio.clear();
    if(path == state.currentFilePath) {
        // Its folder is listed all the same, or there would be no way on from here.
        if(std::exchange(state.delayModel, false)) {
            folderListingPending = true;
            QTimer::singleShot(40, this, SLOT(modelDelayLoad()));
        }
        mw->closeImage();
    }
}

void Core::onModelItemReady(std::shared_ptr<Image> img, const QString &path) {
    if(path == state.currentFilePath) {
        state.currentImg = img;
        // From here on currentIsAudio() answers for it.
        if(path == pendingAudio)
            pendingAudio.clear();
        // Before anything that processes events, showGui() included: a short or broken audio file can
        // already have ended in there. See deferAudioEnd().
        if(state.delayModel)
            folderListingPending = true;
        guiSetImage(img);
        updateInfoString();
        if(state.delayModel) {
            this->showGui();
            state.delayModel = false;
            QTimer::singleShot(40, this, SLOT(modelDelayLoad()));
        }
        model->unloadExcept(state.currentFilePath, settings->usePreloader());
    }
}

// Opening a single file shows it first and lists its directory afterwards, so
// the window is up immediately instead of waiting on the folder. The listing is
// asynchronous now, so the entry for the image already on screen does not exist
// when this returns -- re-attaching it here would drop it and blank the window.
// onModelLoaded() does it once the entries are actually there.
void Core::modelDelayLoad() {
    reattachCurrentImageOnLoad = true;
    // A new folder, the same as in reset().
    forgetAudioFolder();
    // A folder that cannot be read sends no listing: the model just stays the previous folder's.
    if(!model->setDirectory(state.directoryPath))
        folderListingPending = false;
    mw->setDirectoryPath(state.directoryPath);
}

void Core::onModelItemUpdated(QString filePath) {
    if(filePath == state.currentFilePath) {
        guiSetImage(model->getImage(filePath));
        updateInfoString();
    }
}

void Core::onModelSortingChanged(SortingMode mode) {
    mw->onSortingChanged(mode);
    thumbPanelPresenter.reloadModel();
    thumbPanelPresenter.selectAndFocus(state.currentFilePath);
    folderViewPresenter.reloadModel();
    folderViewPresenter.selectAndFocus(state.currentFilePath);
}

void Core::guiSetImage(std::shared_ptr<Image> img) {
    state.hasActiveImage = true;
    if(!img) {
        mw->showMessage(tr("Error: could not load image."));
        return;
    }
    // Before it is shown, as something else can come up while the window is being resized for it.
    img->isEdited() ? mw->showSaveOverlay() : mw->hideSaveOverlay();
    DocumentType type = img->type();
    if(type == STATIC) {
        mw->showImage(img->getPixmap());
    } else if(type == ANIMATED) {
        auto animated = dynamic_cast<ImageAnimated *>(img.get());
        mw->showAnimation(animated->getMovie());
    } else if(type == VIDEO) {
        auto video = dynamic_cast<Video *>(img.get());
        // workaround for mpv. If we play video while mainwindow is hidden we get black screen.
        // affects only initial startup (e.g. we open webm from file manager)
        // Later it would do harm: showGui() processes events, and the next key press may open another file.
        if(!mw->isVisible())
            showGui();
        if(!closing) {
            mw->showVideo(video->filePath(), video->alpha());
            playbackClock.start(); // not before, as the first one has to wait for the player to load
        }
    } else if(type == AUDIO) {
        // The window would otherwise wait for the player to load, which after a reboot takes a while.
        if(!mw->isVisible())
            showGui();
        if(!closing) {
            playbackClock.start();
            mw->showAudio(img->filePath());
        }
    }
    // Anything else on screen ends a run of unplayable audio; see onAudioPlaybackFailed().
    if(type != AUDIO)
        deadAudio.clear();
    // Only if someone is looking. This used to run exiv2 synchronously here,
    // on every image, open panel or not.
    requestFileInfo();
    // It may have been given the time of a picture while it was still being copied. But it ends by itself.
    if(slideshow && type != STATIC)
        startSlideshowTimer();
}

void Core::updateInfoString() {
    QSize imageSize(0, 0);
    qint64 fileSize = 0;
    bool edited = false;

    if(model->isLoaded(state.currentFilePath)) {
        auto img = model->getImage(state.currentFilePath);
        imageSize = img->size();
        fileSize = img->fileSize();
        edited = img->isEdited();
    }
    int index = model->indexOfFile(state.currentFilePath);
    mw->setCurrentInfo(index, model->fileCount(), model->filePathAt(index), model->fileNameAt(index), imageSize,
                       fileSize, slideshow, shuffle, edited);
}
