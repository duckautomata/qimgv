#pragma once

#include <QObject>

class DirectoryWatcherPrivate;

// Reports what other programs do to the files in a folder, from observe() to stopObserving().
//
// A watcher is for one folder, the next folder gets a new one. The old one may still have something to report, and this
// way that cannot be taken for news from the new folder.
class DirectoryWatcher : public QObject {
    Q_OBJECT
public:
    static DirectoryWatcher *newInstance();

    virtual ~DirectoryWatcher();

    virtual void setWatchPath(const QString &watchPath);
    virtual QString watchPath() const;
    bool isObserving();

public Q_SLOTS:
    void observe();
    // Does not wait for the end, which observingStopped() announces: with a folder on a network drive it takes an
    // answer from the server.
    void stopObserving();

signals:
    void fileCreated(const QString &filePath);
    void fileDeleted(const QString &filePath);
    void fileRenamed(const QString &old, const QString &now);
    void fileModified(const QString &filePath);

    void observingStopped();

protected:
    DirectoryWatcher(DirectoryWatcherPrivate *ptr);
    DirectoryWatcherPrivate *d_ptr;

private:
    Q_DECLARE_PRIVATE(DirectoryWatcher)
};
