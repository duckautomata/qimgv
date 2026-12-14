#pragma once

#include <QObject>

class WatcherWorker : public QObject {
    Q_OBJECT
public:
    WatcherWorker();
    void setPath(const QString &path); // before run()
    // Returns after setRunning(false). Everything it takes to watch the folder is in the hands of this function alone,
    // from opening to closing. That can take a while, for a folder on a network drive as well as for inotify, which
    // needs 13 ms to close, and this way only the thread of the worker has to wait.
    virtual void run() = 0;

public Q_SLOTS:
    virtual void setRunning(bool running);

Q_SIGNALS:
    void error(const QString &errorMessage);

protected:
    // Before a change is reported. To save a file, some programs first take the old one away, and the new one has to be
    // there when somebody looks, see DirectoryManager::refreshEntry().
    static constexpr int SETTLE_MS = 100;

    QString path;
    QAtomicInt isRunning;
};
