#include "directorymanager.h"

namespace fs = std::filesystem;

DirectoryManager::DirectoryManager() : watcher(nullptr), mSortingMode(SORT_NAME) {
    collator.setNumericMode(true);

    readSettings();
    setSortingMode(settings->sortingMode());
    connect(settings, &Settings::settingsChanged, this, &DirectoryManager::readSettings);
    scanPool.setMaxThreadCount(1);
}

DirectoryManager::~DirectoryManager() {
    // A scan in flight holds a queued connection back to this object. Drop the
    // pending work and wait for anything already running before the members it
    // would deliver into start disappearing.
    ++scanGeneration; // anything still running is now stale
    scanPool.clear();
    scanPool.waitForDone();
}

template<typename T, typename Pred>
typename std::vector<T>::iterator insert_sorted(std::vector<T> &vec, T const &item, Pred pred) {
    return vec.insert(std::upper_bound(vec.begin(), vec.end(), item, pred), item);
}

// No order may leave two entries equal, as the collator does with "1" and "01": one that is added while the folder is
// open could then come up in another place than after opening the folder again.
bool DirectoryManager::path_entry_compare(const FSEntry &e1, const FSEntry &e2) const {
    int const order = collator.compare(e1.path, e2.path);
    return order ? order < 0 : e1.path < e2.path;
};

bool DirectoryManager::path_entry_compare_reverse(const FSEntry &e1, const FSEntry &e2) const {
    return path_entry_compare(e2, e1);
};

bool DirectoryManager::date_entry_compare(const FSEntry &e1, const FSEntry &e2) const {
    return e1.modifyTime == e2.modifyTime ? path_entry_compare(e1, e2) : e1.modifyTime < e2.modifyTime;
}

bool DirectoryManager::date_entry_compare_reverse(const FSEntry &e1, const FSEntry &e2) const {
    return e1.modifyTime == e2.modifyTime ? path_entry_compare(e1, e2) : e1.modifyTime > e2.modifyTime;
}

bool DirectoryManager::size_entry_compare(const FSEntry &e1, const FSEntry &e2) const {
    return e1.size == e2.size ? path_entry_compare(e1, e2) : e1.size < e2.size;
}

bool DirectoryManager::size_entry_compare_reverse(const FSEntry &e1, const FSEntry &e2) const {
    return e1.size == e2.size ? path_entry_compare(e1, e2) : e1.size > e2.size;
}

CompareFunction DirectoryManager::compareFunction() {
    CompareFunction cmpFn = &DirectoryManager::path_entry_compare;
    if(mSortingMode == SortingMode::SORT_NAME_DESC)
        cmpFn = &DirectoryManager::path_entry_compare_reverse;
    if(mSortingMode == SortingMode::SORT_TIME)
        cmpFn = &DirectoryManager::date_entry_compare;
    if(mSortingMode == SortingMode::SORT_TIME_DESC)
        cmpFn = &DirectoryManager::date_entry_compare_reverse;
    if(mSortingMode == SortingMode::SORT_SIZE)
        cmpFn = &DirectoryManager::size_entry_compare;
    if(mSortingMode == SortingMode::SORT_SIZE_DESC)
        cmpFn = &DirectoryManager::size_entry_compare_reverse;
    return cmpFn;
}

CompareFunction DirectoryManager::dirCompareFunction() {
    return settings->sortFolders() ? compareFunction() : &DirectoryManager::path_entry_compare;
}

void DirectoryManager::startFileWatcher(QString directoryPath) {
    if(directoryPath == "")
        return;
    stopFileWatcher();
    watcher = DirectoryWatcher::newInstance();
    watcher->setParent(this); // which has to outlive its watchers, see below

    connect(watcher, &DirectoryWatcher::fileCreated, this, &DirectoryManager::onFileAddedExternal);
    connect(watcher, &DirectoryWatcher::fileDeleted, this, &DirectoryManager::onFileRemovedExternal);
    connect(watcher, &DirectoryWatcher::fileModified, this, &DirectoryManager::onFileModifiedExternal);
    connect(watcher, &DirectoryWatcher::fileRenamed, this, &DirectoryManager::onFileRenamedExternal);

    // With a slash at the end, so that a name can follow. The root of a drive, "E:/", has one already.
    watcher->setWatchPath(directoryPath.endsWith('/') ? directoryPath : directoryPath + '/');
    watcher->observe();
}

void DirectoryManager::stopFileWatcher() {
    if(!watcher)
        return;

    disconnect(watcher, nullptr, this, nullptr);
    // It can take a moment to end. Nothing waits for that, unless this manager goes as well.
    connect(watcher, &DirectoryWatcher::observingStopped, watcher, &QObject::deleteLater);
    watcher->stopObserving();
    watcher = nullptr;
}

// ##############################################################
// ####################### PUBLIC METHODS #######################
// ##############################################################

void DirectoryManager::readSettings() {
    formatFilter = FormatFilter(settings->supportedMediaFormats());
}

bool DirectoryManager::setDirectory(QString dirPath) {
    if(dirPath.isEmpty()) {
        return false;
    }
    if(!std::filesystem::exists(toStdString(dirPath))) {
        qDebug() << "[DirectoryManager] Error - path does not exist.";
        return false;
    }
    if(!std::filesystem::is_directory(toStdString(dirPath))) {
        qDebug() << "[DirectoryManager] Error - path is not a directory.";
        return false;
    }
    QDir dir(dirPath);
    if(!dir.isReadable()) {
        qDebug() << "[DirectoryManager] Error - cannot read directory.";
        return false;
    }
    mListSource = SOURCE_DIRECTORY;
    mDirectoryPath = dirPath;

    // Stop watching the previous directory before the scan begins: from here on
    // the lists are those of the new one, and nothing that happens in the
    // previous one has a place in them.
    stopFileWatcher();

    // Only the checks above are synchronous, so a path that does not exist or
    // cannot be read still fails here and the caller can say so. Anything that
    // goes wrong once the listing is under way surfaces through loaded().
    startScan(dirPath, false);
    return true;
}

bool DirectoryManager::setDirectoryRecursive(QString dirPath) {
    if(dirPath.isEmpty()) {
        return false;
    }
    if(!std::filesystem::exists(toStdString(dirPath))) {
        qDebug() << "[DirectoryManager] Error - path does not exist.";
        return false;
    }
    if(!std::filesystem::is_directory(toStdString(dirPath))) {
        qDebug() << "[DirectoryManager] Error - path is not a directory.";
        return false;
    }
    stopFileWatcher();
    mListSource = SOURCE_DIRECTORY_RECURSIVE;
    mDirectoryPath = dirPath;

    // Blocking, unlike setDirectory(). Its only caller is --gen-thumbs, which
    // reads the list on the next line and has no event loop for a signal to
    // arrive through. Making this asynchronous silently gave it an empty
    // directory and it generated nothing at all.
    auto result = std::make_shared<DirectoryScanResult>();
    result->path = dirPath;
    result->generation = ++scanGeneration;
    scanDirectoryEntries(dirPath, true, settings->showHiddenFiles(), formatFilter, result->files, result->dirs);
    applyScan(*result);
    return true;
}

QString DirectoryManager::directoryPath() const {
    if(mListSource == SOURCE_DIRECTORY || mListSource == SOURCE_DIRECTORY_RECURSIVE)
        return mDirectoryPath;
    else
        return "";
}

int DirectoryManager::indexOfFile(QString filePath) const {
    if(!fileIndexCacheValid) {
        fileIndexCache.clear();
        fileIndexCache.reserve(static_cast<int>(fileEntryVec.size()));
        for(size_t i = 0; i < fileEntryVec.size(); i++)
            fileIndexCache.insert(fileEntryVec[i].path, static_cast<int>(i));
        fileIndexCacheValid = true;
    }
    return fileIndexCache.value(filePath, -1);
}

int DirectoryManager::indexOfDir(QString dirPath) const {
    if(!dirIndexCacheValid) {
        dirIndexCache.clear();
        dirIndexCache.reserve(static_cast<int>(dirEntryVec.size()));
        for(size_t i = 0; i < dirEntryVec.size(); i++)
            dirIndexCache.insert(dirEntryVec[i].path, static_cast<int>(i));
        dirIndexCacheValid = true;
    }
    return dirIndexCache.value(dirPath, -1);
}

QString DirectoryManager::filePathAt(int index) const {
    return checkFileRange(index) ? fileEntryVec.at(index).path : "";
}

QString DirectoryManager::fileNameAt(int index) const {
    return checkFileRange(index) ? fileEntryVec.at(index).name : "";
}

QString DirectoryManager::dirPathAt(int index) const {
    return checkDirRange(index) ? dirEntryVec.at(index).path : "";
}

QString DirectoryManager::dirNameAt(int index) const {
    return checkDirRange(index) ? dirEntryVec.at(index).name : "";
}

QString DirectoryManager::firstFile() const {
    QString filePath = "";
    if(fileEntryVec.size())
        filePath = fileEntryVec.front().path;
    return filePath;
}

QString DirectoryManager::lastFile() const {
    QString filePath = "";
    if(fileEntryVec.size())
        filePath = fileEntryVec.back().path;
    return filePath;
}

QString DirectoryManager::prevOfFile(QString filePath) const {
    QString prevFilePath = "";
    int currentIndex = indexOfFile(filePath);
    if(currentIndex > 0)
        prevFilePath = fileEntryVec.at(currentIndex - 1).path;
    return prevFilePath;
}

QString DirectoryManager::nextOfFile(QString filePath) const {
    QString nextFilePath = "";
    int currentIndex = indexOfFile(filePath);
    if(currentIndex >= 0 && currentIndex + 1 < static_cast<int>(fileEntryVec.size()))
        nextFilePath = fileEntryVec.at(currentIndex + 1).path;
    return nextFilePath;
}

QString DirectoryManager::prevOfDir(QString dirPath) const {
    QString prevDirectoryPath = "";
    int currentIndex = indexOfDir(dirPath);
    if(currentIndex > 0)
        prevDirectoryPath = dirEntryVec.at(currentIndex - 1).path;
    return prevDirectoryPath;
}

QString DirectoryManager::nextOfDir(QString dirPath) const {
    QString nextDirectoryPath = "";
    int currentIndex = indexOfDir(dirPath);
    if(currentIndex >= 0 && currentIndex + 1 < static_cast<int>(dirEntryVec.size()))
        nextDirectoryPath = dirEntryVec.at(currentIndex + 1).path;
    return nextDirectoryPath;
}

bool DirectoryManager::checkFileRange(int index) const {
    return index >= 0 && index < (int)fileEntryVec.size();
}

bool DirectoryManager::checkDirRange(int index) const {
    return index >= 0 && index < (int)dirEntryVec.size();
}

unsigned long DirectoryManager::totalCount() const {
    return fileCount() + dirCount();
}

unsigned long DirectoryManager::fileCount() const {
    return fileEntryVec.size();
}

unsigned long DirectoryManager::dirCount() const {
    return dirEntryVec.size();
}

const FSEntry &DirectoryManager::fileEntryAt(int index) const {
    if(checkFileRange(index))
        return fileEntryVec.at(index);
    else
        return defaultEntry;
}

QDateTime DirectoryManager::lastModified(QString filePath) const {
    QFileInfo info;
    if(containsFile(filePath))
        info.setFile(filePath);
    return info.lastModified();
}

// TODO: what about symlinks?
inline bool DirectoryManager::isSupportedFile(QString path) const {
    return (isFile(path) && formatFilter.regex().match(path).hasMatch());
}

// Neither is what cannot be looked at, like a link that leads in a circle.
bool DirectoryManager::isFile(QString path) const {
    std::error_code error;
    return std::filesystem::is_regular_file(toStdString(path), error);
}

bool DirectoryManager::isDir(QString path) const {
    std::error_code error;
    return std::filesystem::is_directory(toStdString(path), error);
}

bool DirectoryManager::isEmpty() const {
    return fileEntryVec.empty();
}

bool DirectoryManager::containsFile(QString filePath) const {
    return (std::find(fileEntryVec.begin(), fileEntryVec.end(), filePath) != fileEntryVec.end());
}

bool DirectoryManager::containsDir(QString dirPath) const {
    return (std::find(dirEntryVec.begin(), dirEntryVec.end(), dirPath) != dirEntryVec.end());
}

// ##############################################################
// ###################### PRIVATE METHODS #######################
// ##############################################################
bool DirectoryManager::setDirectoryBlocking(QString dirPath) {
    if(dirPath.isEmpty() || !std::filesystem::exists(toStdString(dirPath)) ||
       !std::filesystem::is_directory(toStdString(dirPath)))
        return false;
    QDir dir(dirPath);
    if(!dir.isReadable())
        return false;

    stopFileWatcher();
    mListSource = SOURCE_DIRECTORY;
    mDirectoryPath = dirPath;

    auto result = std::make_shared<DirectoryScanResult>();
    result->path = dirPath;
    result->generation = ++scanGeneration;
    scanDirectoryEntries(dirPath, false, settings->showHiddenFiles(), formatFilter, result->files, result->dirs);
    applyScan(*result);
    return true;
}

// True between handing a listing to the worker and the result landing. The
// lists are empty for that whole window, which callers cannot otherwise tell
// apart from a genuinely empty directory.
bool DirectoryManager::isScanning() const {
    return scanPending;
}

void DirectoryManager::startScan(QString const &directoryPath, bool recursive) {
    // Empty the lists now rather than when the result lands, so the views do
    // not go on showing the previous directory while this one is read.
    dirEntryVec.clear();
    fileEntryVec.clear();
    invalidateDirIndexCache();
    invalidateFileIndexCache();

    // Everything the worker needs is copied here, on the GUI thread: reading
    // settings or formatFilter from the worker would race readSettings().
    auto *runnable = new DirectoryScannerRunnable(directoryPath, recursive, settings->showHiddenFiles(), formatFilter,
                                                  ++scanGeneration);
    runnable->setAutoDelete(true);
    scanPending = true;
    connect(runnable, &DirectoryScannerRunnable::finished, this, &DirectoryManager::onScanFinished,
            Qt::QueuedConnection);
    scanPool.start(runnable);
}

void DirectoryManager::onScanFinished(std::shared_ptr<DirectoryScanResult> result) {
    if(!result || result->generation != scanGeneration)
        return; // a directory the user has already navigated away from; the scan
                // that superseded it is still pending, so leave the flag alone
    applyScan(*result);
    // Only now that the listing is announced: the views process events while
    // they fill, and a change to a list they do not have yet would not fit. And
    // only if nobody who heard of it has gone on to another directory since.
    if(result->generation == scanGeneration)
        startFileWatcher(result->path);
}

void DirectoryManager::applyScan(DirectoryScanResult &result) {
    scanPending = false;

    fileEntryVec = std::move(result.files);
    dirEntryVec = std::move(result.dirs);
    invalidateFileIndexCache();
    invalidateDirIndexCache();

    // Ordering stays here: it uses QCollator, which is not safe to share with a
    // worker, and at ~45 ms for 20,000 entries it is not what made opening a
    // directory slow anyway.
    sortEntryLists();
    emit loaded(result.path);
}

void DirectoryManager::sortEntryLists() {
    std::sort(dirEntryVec.begin(), dirEntryVec.end(),
              std::bind(dirCompareFunction(), this, std::placeholders::_1, std::placeholders::_2));
    std::sort(fileEntryVec.begin(), fileEntryVec.end(),
              std::bind(compareFunction(), this, std::placeholders::_1, std::placeholders::_2));
    // Both orders just changed, so every cached index is stale.
    invalidateDirIndexCache();
    invalidateFileIndexCache();
}

void DirectoryManager::setSortingMode(SortingMode mode) {
    if(mode != mSortingMode) {
        mSortingMode = mode;
        if(fileEntryVec.size() > 1 || dirEntryVec.size() > 1) {
            sortEntryLists();
            emit sortingChanged();
        }
    }
}

SortingMode DirectoryManager::sortingMode() const {
    return mSortingMode;
}

// Entry management

bool DirectoryManager::insertFileEntry(const QString &filePath) {
    if(!isSupportedFile(filePath))
        return false;
    return forceInsertFileEntry(filePath);
}

// skips filename regex check
bool DirectoryManager::forceInsertFileEntry(const QString &filePath) {
    if(!this->isFile(filePath) || containsFile(filePath))
        return false;
    FSEntry FSEntry(filePath); // copes with a file that is gone again by now
    insert_sorted(fileEntryVec, FSEntry,
                  std::bind(compareFunction(), this, std::placeholders::_1, std::placeholders::_2));
    invalidateFileIndexCache();
    if(!directoryPath().isEmpty()) {
        qDebug() << "fileIns" << filePath << directoryPath();
        emit fileAdded(filePath);
    }
    return true;
}

void DirectoryManager::removeFileEntry(const QString &filePath) {
    if(!containsFile(filePath))
        return;
    int index = indexOfFile(filePath);
    fileEntryVec.erase(fileEntryVec.begin() + index);
    invalidateFileIndexCache();
    qDebug() << "fileRem" << filePath;
    emit fileRemoved(filePath, index);
}

void DirectoryManager::updateFileEntry(const QString &filePath) {
    if(!containsFile(filePath))
        return;
    fileEntryVec.at(indexOfFile(filePath)) = FSEntry(filePath);
    qDebug() << "fileMod" << filePath;
    emit fileModified(filePath);
}

QString DirectoryManager::inOtherCase(const QString &path, bool dir) const {
    QFileInfo const file(path);
    for(FSEntry const &entry : dir ? dirEntryVec : fileEntryVec) {
        std::error_code error;
        if(entry.path == path || entry.name.compare(file.fileName(), Qt::CaseInsensitive) != 0 ||
           !std::filesystem::equivalent(toStdString(entry.path), toStdString(path), error))
            continue;
        // If one is a link to the other, both names are there.
        auto const names = file.dir().entryList(QDir::AllEntries | QDir::Hidden | QDir::System, QDir::Unsorted);
        if(!names.contains(entry.name) || !names.contains(file.fileName()))
            return entry.path;
    }
    return QString();
}

void DirectoryManager::renameFileEntry(const QString &oldFilePath, const QString &newFileName) {
    QString newFilePath = oldFilePath.left(oldFilePath.lastIndexOf('/') + 1) + newFileName;
    // It may have been written over a file with this name in another case.
    QString const replaced = inOtherCase(newFilePath);
    if(!replaced.isEmpty() && replaced != oldFilePath)
        removeFileEntry(replaced);
    if(!containsFile(oldFilePath)) {
        if(containsFile(newFilePath))
            updateFileEntry(newFilePath);
        else
            insertFileEntry(newFilePath);
        return;
    }
    if(!isSupportedFile(newFilePath)) {
        removeFileEntry(oldFilePath);
        return;
    }
    // If there was another file of that name, its entry stands for this one now. It does not go in between, as whoever
    // looks at that file would be sent to the next one.
    bool const over = containsFile(newFilePath);
    // remove the old one
    int oldIndex = indexOfFile(oldFilePath);
    fileEntryVec.erase(fileEntryVec.begin() + oldIndex);
    invalidateFileIndexCache();
    // insert
    FSEntry FSEntry(newFilePath); // as above
    if(over)
        fileEntryVec.at(indexOfFile(newFilePath)) = FSEntry;
    else
        insert_sorted(fileEntryVec, FSEntry,
                      std::bind(compareFunction(), this, std::placeholders::_1, std::placeholders::_2));
    invalidateFileIndexCache();
    qDebug() << "fileRen" << oldFilePath << newFilePath;
    emit fileRenamed(oldFilePath, oldIndex, newFilePath, indexOfFile(newFilePath), over);
}

// ---- dir entries

bool DirectoryManager::insertDirEntry(const QString &dirPath) {
    if(containsDir(dirPath))
        return false;
    FSEntry FSEntry(dirPath, QFileInfo(dirPath).fileName(), true);
    insert_sorted(dirEntryVec, FSEntry,
                  std::bind(dirCompareFunction(), this, std::placeholders::_1, std::placeholders::_2));
    invalidateDirIndexCache();
    qDebug() << "dirIns" << dirPath;
    emit dirAdded(dirPath);
    return true;
}

void DirectoryManager::removeDirEntry(const QString &dirPath) {
    if(!containsDir(dirPath))
        return;
    int index = indexOfDir(dirPath);
    dirEntryVec.erase(dirEntryVec.begin() + index);
    invalidateDirIndexCache();
    qDebug() << "dirRem" << dirPath;
    emit dirRemoved(dirPath, index);
}

void DirectoryManager::renameDirEntry(const QString &oldDirPath, const QString &newDirName) {
    if(!containsDir(oldDirPath))
        return;
    QString newDirPath = oldDirPath.left(oldDirPath.lastIndexOf('/') + 1) + newDirName;
    // remove the old one
    int oldIndex = indexOfDir(oldDirPath);
    dirEntryVec.erase(dirEntryVec.begin() + oldIndex);
    invalidateDirIndexCache();
    // insert
    FSEntry FSEntry(newDirPath, newDirName, true);
    insert_sorted(dirEntryVec, FSEntry,
                  std::bind(dirCompareFunction(), this, std::placeholders::_1, std::placeholders::_2));
    invalidateDirIndexCache();
    qDebug() << "dirRen" << oldDirPath << newDirPath;
    emit dirRenamed(oldDirPath, oldIndex, newDirPath, indexOfDir(newDirPath));
}

FileListSource DirectoryManager::source() const {
    return mListSource;
}

QStringList DirectoryManager::fileList() const {
    QStringList list;
    for(auto const &value : fileEntryVec)
        list << value.path;
    return list;
}

bool DirectoryManager::fileWatcherActive() {
    if(!watcher)
        return false;
    return watcher->isObserving();
}

//----------------------------------------------------------------------------
// fs watcher events  ( onFile___External() )
// these take file NAMES, not paths

// The name something has on the disk. Windows finds "a.png" even if it is called "A.PNG".
static QString nameOnDisk(QString const &path) {
#ifdef Q_OS_WIN32
    WIN32_FIND_DATAW found;
    HANDLE const search = FindFirstFileW(toStdString(path).c_str(), &found);
    if(search != INVALID_HANDLE_VALUE) {
        FindClose(search);
        return QString::fromWCharArray(found.cFileName);
    }
#endif
    return QFileInfo(path).fileName();
}

// Goes by what is there now. The report that something was removed or added may be out of date, and most programs save
// a file by putting a new one in its place: whoever looks at it must not end up at the next file then, only to delete
// that one by mistake.
void DirectoryManager::refreshEntry(const QString &reportedPath) {
    // The views may process events when they hear of a change, and it can be another folder after that.
    if(!watcher || reportedPath.left(reportedPath.lastIndexOf('/') + 1) != watcher->watchPath())
        return;
    QString const name = nameOnDisk(reportedPath), path = watcher->watchPath() + name;
    if(containsDir(path)) {
        if(!isDir(path))
            removeDirEntry(path);
    } else if(containsFile(path)) {
        if(isFile(path))
            updateFileEntry(path);
        else
            removeFileEntry(path);
    } else if(settings->showHiddenFiles() || !QFileInfo(path).isHidden()) {
        bool const dir = isDir(path);
        QString const before = inOtherCase(path, dir);
        if(!before.isEmpty())
            dir ? renameDirEntry(before, name) : renameFileEntry(before, name);
        else if(dir)
            insertDirEntry(path);
        else
            insertFileEntry(path);
    }
}

// Whether the file that has this name now was on the list under another one, as when a folder is renumbered.
bool DirectoryManager::wasListedElsewhere(const QString &path) const {
    FSEntry const file(path);
    return std::any_of(fileEntryVec.begin(), fileEntryVec.end(), [&](FSEntry const &entry) {
        return entry.path != path && entry.modifyTime == file.modifyTime && entry.size == file.size;
    });
}

void DirectoryManager::onFileRemovedExternal(QString fileName) {
    QString const path = watcher->watchPath() + fileName;
    if(containsFile(path) || containsDir(path)) // if not, there may be a new one, but that is reported next
        refreshEntry(path);
}

void DirectoryManager::onFileAddedExternal(QString fileName) {
    refreshEntry(watcher->watchPath() + fileName);
}

void DirectoryManager::onFileRenamedExternal(QString oldName, QString newName) {
    QString oldPath = watcher->watchPath() + oldName;
    QString newPath = watcher->watchPath() + newName;
    if(containsDir(oldPath) && !isDir(oldPath) && isDir(newPath) && !containsDir(newPath)) {
        renameDirEntry(oldPath, newName);
    } else if(containsFile(oldPath) && isSupportedFile(newPath) && (!isFile(oldPath) || wasListedElsewhere(oldPath))) {
        renameFileEntry(oldPath, newName);
    } else { // only put aside for a new version, which has the old name now, or never been on the list
        onFileRemovedExternal(oldName);
        refreshEntry(newPath);
    }
}

void DirectoryManager::onFileModifiedExternal(QString fileName) {
    QString const path = watcher->watchPath() + fileName;
    if(!containsFile(path) && !containsDir(path))
        refreshEntry(path);
    else if(isFile(path)) // if not, it has another name by now or is gone, and that is reported next
        updateFileEntry(path);
}
