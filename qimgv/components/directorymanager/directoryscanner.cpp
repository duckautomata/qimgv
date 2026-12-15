#include "directoryscanner.h"

#include <QDebug>
#include <QDir>
#include <filesystem>

#include "settings.h"
#include "utils/stuff.h"

#ifdef Q_OS_WIN32
#include <windows.h>
#endif

namespace fs = std::filesystem;

FormatFilter::FormatFilter(QList<QByteArray> mediaFormats) : d(std::make_shared<Shared>()) {
    d->mediaFormats = std::move(mediaFormats);
}

QRegularExpression const &FormatFilter::regex() const {
    std::call_once(d->built, [this] {
        QStringList extensions;
        // Escaped: an extension is literal text, and one with a '+' or '.' in it would otherwise change the
        // meaning of the whole pattern.
        for(QByteArray const &format : Settings::supportedImageFormats() + d->mediaFormats)
            extensions << QRegularExpression::escape(QString::fromUtf8(format));
        d->regex.setPattern(".*\\.(" + extensions.join('|') + ")$");
        d->regex.setPatternOptions(QRegularExpression::CaseInsensitiveOption);
    });
    return d->regex;
}

// Not from generic_string(): that turns "//server" into "/server", and throws if a name is not valid Unicode.
static QString nameOf(fs::directory_entry const &entry) {
    return fromStdString(entry.path().filename().native());
}

static QString pathOf(fs::directory_entry const &entry) {
    return QDir::cleanPath(fromStdString(entry.path().native()));
}

// A link that leads in a circle is none, and no reason to stop.
static bool isDirectory(fs::directory_entry const &entry) {
    std::error_code error;
    return entry.is_directory(error);
}

void scanDirectoryEntries(QString const &directoryPath, bool recursive, bool showHidden, FormatFilter const &filter,
                          std::vector<FSEntry> &files, std::vector<FSEntry> &dirs) {
    QRegularExpression const &formatRegex = filter.regex();
    // A directory can vanish or become unreadable between the caller's check
    // and this running, which on a network share is not even unlikely. The
    // iterator throws for that; an empty listing is the right answer.
    try {
        if(recursive) { // files only
            for(auto const &entry : fs::recursive_directory_iterator(toStdString(directoryPath))) {
                QString name = nameOf(entry);
                // isDirectory() first: it is the cheaper test, and it lets us
                // skip the regex entirely for subdirectories.
                if(isDirectory(entry))
                    continue;
                if(!formatRegex.match(name).hasMatch())
                    continue;
                QString path = pathOf(entry);
                FSEntry newEntry;
                try {
                    newEntry.name = name;
                    newEntry.path = path;
                    newEntry.isDirectory = false;
                    newEntry.size = entry.file_size();
                    newEntry.modifyTime = entry.last_write_time();
                } catch(fs::filesystem_error const &err) {
                    qDebug() << "[DirectoryScanner]" << err.what();
                    continue;
                }
                files.emplace_back(newEntry);
            }
            return;
        }

        for(auto const &entry : fs::directory_iterator(toStdString(directoryPath))) {
            QString name = nameOf(entry);
#ifndef Q_OS_WIN32
            // ignore hidden files
            if(!showHidden && name.startsWith("."))
                continue;
#else
            // UNICODE is defined, so the unsuffixed GetFileAttributes resolves
            // to the wide variant; path::c_str() is already wchar_t* here and
            // saves a string copy per entry. INVALID_FILE_ATTRIBUTES has every
            // bit set, so an unreadable entry would otherwise look hidden and
            // vanish.
            DWORD attributes = GetFileAttributesW(entry.path().c_str());
            if(!showHidden && attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_HIDDEN))
                continue;
#endif
            QString path = pathOf(entry);
            // The format regex only applies to files; matching before the
            // isDirectory() test made every subdirectory pay for a match that
            // was then thrown away.
            if(isDirectory(entry)) {
                FSEntry newEntry;
                try {
                    newEntry.name = name;
                    newEntry.path = path;
                    newEntry.isDirectory = true;
                } catch(fs::filesystem_error const &err) {
                    qDebug() << "[DirectoryScanner]" << err.what();
                    continue;
                }
                dirs.emplace_back(newEntry);
            } else if(formatRegex.match(name).hasMatch()) {
                FSEntry newEntry;
                try {
                    newEntry.name = name;
                    newEntry.path = path;
                    newEntry.isDirectory = false;
                    newEntry.size = entry.file_size();
                    newEntry.modifyTime = entry.last_write_time();
                } catch(fs::filesystem_error const &err) {
                    qDebug() << "[DirectoryScanner]" << err.what();
                    continue;
                }
                files.emplace_back(newEntry);
            }
        }
    } catch(fs::filesystem_error const &err) {
        qDebug() << "[DirectoryScanner] could not read" << directoryPath << ":" << err.what();
    }
}

DirectoryScannerRunnable::DirectoryScannerRunnable(QString path, bool recursive, bool showHidden, FormatFilter filter,
                                                   quint64 generation)
    : mPath(std::move(path)), mRecursive(recursive), mShowHidden(showHidden), mFilter(std::move(filter)),
      mGeneration(generation) {}

void DirectoryScannerRunnable::run() {
    auto result = std::make_shared<DirectoryScanResult>();
    result->path = mPath;
    result->generation = mGeneration;
    scanDirectoryEntries(mPath, mRecursive, mShowHidden, mFilter, result->files, result->dirs);
    emit finished(result);
}
