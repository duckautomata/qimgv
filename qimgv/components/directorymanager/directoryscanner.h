#pragma once

#include <QObject>
#include <QRegularExpression>
#include <QRunnable>
#include <QString>
#include <memory>
#include <mutex>
#include <vector>

#include "sourcecontainers/fsentry.h"

// Enumerating a directory is nearly all of what opening one costs -- on a
// 20,000 file folder here it was about 1.8 of 1.85 seconds, the rest being the
// sort. Run on the GUI thread that is a freeze, and on a slow network share it
// is a freeze long enough that people assume the application has died.
//
// So the enumeration runs on a worker and everything else stays where it was.
// The worker deliberately owns no reference to DirectoryManager: it is handed
// copies of the only two pieces of state it needs, because both can be changed
// from the GUI thread while it runs. FormatFilter is safe to share between
// threads, but readSettings() replaces it, and QSettings is not safe to read
// from another thread at all.

// Which files to list: the ones with an extension qimgv opens.
//
// The pattern is put together when it is first asked for, not in the
// constructor. That takes the list of image formats, for which Qt has to load
// every image plugin there is, and a virus scanner checks each of them the
// first time after a reboot: well over a second that used to pass in
// DirectoryManager's constructor, before there was a window. Now it passes on
// the worker. Whoever reads an image in the meantime may still have to wait,
// even one that needs no plugin, and the folder view does for its icons. Copies
// share the pattern, so it is built once for all of them.
class FormatFilter {
public:
    // mediaFormats: the extensions to list besides images. They depend on the
    // settings, so they are for the GUI thread to look up.
    explicit FormatFilter(QList<QByteArray> mediaFormats = {});
    // Safe on any thread, and so is match() on the result.
    QRegularExpression const &regex() const;

private:
    struct Shared {
        QList<QByteArray> mediaFormats;
        std::once_flag built;
        QRegularExpression regex;
    };
    std::shared_ptr<Shared> d;
};

struct DirectoryScanResult {
    QString path;
    quint64 generation = 0;
    std::vector<FSEntry> files;
    std::vector<FSEntry> dirs;
};

// Fills files (and, when not recursive, dirs) from directoryPath. Free function
// with no shared state, so it is safe to call from any thread.
void scanDirectoryEntries(QString const &directoryPath, bool recursive, bool showHidden, FormatFilter const &filter,
                          std::vector<FSEntry> &files, std::vector<FSEntry> &dirs);

class DirectoryScannerRunnable final : public QObject, public QRunnable {
    Q_OBJECT
public:
    DirectoryScannerRunnable(QString path, bool recursive, bool showHidden, FormatFilter filter, quint64 generation);
    void run() override;

signals:
    void finished(std::shared_ptr<DirectoryScanResult> result);

private:
    QString mPath;
    bool mRecursive;
    bool mShowHidden;
    FormatFilter mFilter;
    quint64 mGeneration;
};
