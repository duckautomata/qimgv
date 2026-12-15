#include "watcherworker.h"
#include <QDebug>

WatcherWorker::WatcherWorker() {}

void WatcherWorker::setPath(const QString &path) {
    this->path = path;
}

void WatcherWorker::setRunning(bool running) {
    isRunning.fetchAndStoreRelaxed(running);
}
