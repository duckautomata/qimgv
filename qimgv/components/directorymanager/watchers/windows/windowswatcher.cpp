#include "windowswatcher_p.h"
#include "windowsworker.h"

WindowsWatcherPrivate::WindowsWatcherPrivate(WindowsWatcher *qq) : DirectoryWatcherPrivate(qq, new WindowsWorker()) {
    connect(static_cast<WindowsWorker *>(worker.data()), &WindowsWorker::notifyEvent, this,
            &WindowsWatcherPrivate::dispatchNotify);
}

void WindowsWatcherPrivate::dispatchNotify(quint32 action, const QString &name) {
    Q_Q(WindowsWatcher);

    switch(action) {
    case FILE_ACTION_ADDED:
        emit q->fileCreated(name);
        break;

    case FILE_ACTION_MODIFIED:
        emit q->fileModified(name);
        // ??
        /*WatcherEvent* event;
        if (findEventIndexByName(name) != -1)
            return;

        event = new WatcherEvent(name, WatcherEvent::MODIFIED);
        event->mTimerId = startTimer(500);
        directoryEvents.push_back(event);
        */
        break;

    case FILE_ACTION_REMOVED:
        emit q->fileDeleted(name);
        break;

    case FILE_ACTION_RENAMED_NEW_NAME:
        emit q->fileRenamed(oldFileName, name);
        break;

    case FILE_ACTION_RENAMED_OLD_NAME:
        oldFileName = name;
        break;

    default:
        qDebug() << "Some error, action" << action;
    }
}

WindowsWatcher::WindowsWatcher() : DirectoryWatcher(new WindowsWatcherPrivate(this)) {}
