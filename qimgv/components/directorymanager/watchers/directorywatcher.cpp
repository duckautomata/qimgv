#include "directorywatcher_p.h"

#if defined(__linux__) || defined(__FreeBSD__)
#include "linux/linuxwatcher.h"
#elif _WIN32
#include "windows/windowswatcher.h"
#elif __unix__
// TODO: implement this
#include "dummywatcher.h"
#elif __APPLE__
// TODO: implement this
#include "dummywatcher.h"
#else
// TODO: implement this
#include "dummywatcher.h"
#endif

#define TAG "[DirectoryWatcher]"

DirectoryWatcherPrivate::DirectoryWatcherPrivate(DirectoryWatcher *qq, WatcherWorker *w)
    : q_ptr(qq), worker(w), workerThread(new QThread()) {
    worker->moveToThread(workerThread.data());
    connect(workerThread.data(), &QThread::started, worker.data(), &WatcherWorker::run);
}

DirectoryWatcher::~DirectoryWatcher() {
    stopObserving();
    d_ptr->workerThread->wait();
    delete d_ptr;
    d_ptr = nullptr;
}

// Move this function to some creational class
DirectoryWatcher *DirectoryWatcher::newInstance() {
    DirectoryWatcher *watcher;

#if defined(__linux__) || defined(__FreeBSD__)
    watcher = new LinuxWatcher();
#elif _WIN32
    watcher = new WindowsWatcher();
#elif __unix__
    watcher = new DummyWatcher();
#elif __APPLE__
    watcher = new DummyWatcher();
#else
    watcher = new DummyWatcher();
#endif

    return watcher;
}

void DirectoryWatcher::setWatchPath(const QString &path) {
    Q_D(DirectoryWatcher);
    d->currentDirectory = path;
    d->worker->setPath(path);
}

QString DirectoryWatcher::watchPath() const {
    Q_D(const DirectoryWatcher);
    return d->currentDirectory;
}

void DirectoryWatcher::observe() {
    Q_D(DirectoryWatcher);
    if(!isObserving()) {
        d->worker->setRunning(true);
        d->workerThread->start();
    }
    // qDebug() << TAG << "Observing path:" << d->currentDirectory;
}

void DirectoryWatcher::stopObserving() {
    Q_D(DirectoryWatcher);
    d->worker->setRunning(false);
    d->workerThread->quit(); // as soon as the worker has returned
}

bool DirectoryWatcher::isObserving() {
    Q_D(DirectoryWatcher);
    return d->workerThread->isRunning();
}

DirectoryWatcher::DirectoryWatcher(DirectoryWatcherPrivate *ptr) {
    d_ptr = ptr;
    connect(d_ptr->workerThread.data(), &QThread::finished, this, &DirectoryWatcher::observingStopped);
}
