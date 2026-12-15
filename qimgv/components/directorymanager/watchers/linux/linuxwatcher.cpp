#include <QPointer>
#include <QTimer>

#include <sys/inotify.h>

#include "linuxwatcher_p.h"
#include "linuxworker.h"

/**
 * Time to wait for rename event. If event take time longer
 * than specified then event will be considered as remove event
 */

// TODO: this may break event order.
// Implement a proper queue.
#define EVENT_MOVE_TIMEOUT 150   // ms
#define EVENT_MODIFY_TIMEOUT 150 // ms

LinuxWatcherPrivate::LinuxWatcherPrivate(LinuxWatcher *qq) : DirectoryWatcherPrivate(qq, new LinuxWorker()) {
    connect(static_cast<LinuxWorker *>(worker.data()), &LinuxWorker::fileEvent, this,
            &LinuxWatcherPrivate::dispatchFilesystemEvent);
}

int LinuxWatcherPrivate::indexOfWatcherEvent(uint cookie) const {
    for(int i = 0; i < watcherEvents.size(); ++i) {
        auto event = watcherEvents.at(i);
        if(event->cookie() == cookie) {
            return i;
        }
    }
    return -1;
}

int LinuxWatcherPrivate::indexOfWatcherEvent(const QString &name) const {
    for(int i = 0; i < watcherEvents.size(); ++i) {
        auto event = watcherEvents.at(i);
        if(event->name() == name) {
            return i;
        }
    }
    return -1;
}

void LinuxWatcherPrivate::dispatchFilesystemEvent(LinuxFsEvent *e) {
    uint dataOffset = 0;
    QScopedPointer<LinuxFsEvent> event(e);

    // Whoever hears of an event may go on to another folder, and this watcher with it.
    QPointer<LinuxWatcherPrivate> const self(this);
    while(self && dataOffset < event->dataSize()) {
        inotify_event *notify_event = (inotify_event *)(event->data() + dataOffset);
        dataOffset += sizeof(inotify_event) + notify_event->len;
        // About the folder itself, that it is gone for example. No name follows then.
        if(notify_event->len == 0)
            continue;

        int mask = notify_event->mask;
        QString name = notify_event->name;
        uint cookie = notify_event->cookie;

        // Directory events were once filtered out here; kept as a note in case
        // that needs revisiting:
        //   if((mask & IN_ISDIR) && !(mask & IN_MOVED_TO)) continue;

        if(mask & IN_MODIFY) {
            handleModifyEvent(name);
        } else if(mask & IN_CREATE) {
            handleCreateEvent(name);
        } else if(mask & IN_DELETE) {
            handleDeleteEvent(name);
        } else if(mask & IN_MOVED_FROM) {
            handleMovedFromEvent(name, cookie);
        } else if(mask & IN_MOVED_TO) {
            handleMovedToEvent(name, cookie);
        }
    }
}

void LinuxWatcherPrivate::handleModifyEvent(const QString &name) {
    // Find the same event in the list by file name
    int eventIndex = indexOfWatcherEvent(name);
    if(eventIndex == -1) {
        // This is this first modify event for the current file
        int timerId = startTimer(EVENT_MODIFY_TIMEOUT);
        auto event = new WatcherEvent(name, timerId, WatcherEvent::Modify);
        watcherEvents.append(QSharedPointer<WatcherEvent>(event));
    } else {
        auto event = watcherEvents.at(eventIndex);
        // Restart timer again
        killTimer(event->timerId());
        int timerId = startTimer(EVENT_MODIFY_TIMEOUT);
        event->setTimerId(timerId);
    }
}

void LinuxWatcherPrivate::handleDeleteEvent(const QString &name) {
    Q_Q(LinuxWatcher);
    emit q->fileDeleted(name);
}

void LinuxWatcherPrivate::handleCreateEvent(const QString &name) {
    Q_Q(LinuxWatcher);
    emit q->fileCreated(name);
}

void LinuxWatcherPrivate::handleMovedFromEvent(const QString &name, uint cookie) {
    int timerId = startTimer(EVENT_MOVE_TIMEOUT);
    // Save timer id to find out later which event timer is running
    auto event = new WatcherEvent(name, cookie, timerId, WatcherEvent::MovedFrom);
    watcherEvents.append(QSharedPointer<WatcherEvent>(event));
}

void LinuxWatcherPrivate::handleMovedToEvent(const QString &name, uint cookie) {
    Q_Q(LinuxWatcher);

    // Check if file waiting to be renamed
    int eventIndex = indexOfWatcherEvent(cookie);
    if(eventIndex == -1) {
        // No one event waiting for rename so this is a new file
        emit q->fileCreated(name);
    } else {
        // Waiting for rename event is found
        auto watcherEvent = watcherEvents.takeAt(eventIndex);
        // Kill associated timer
        killTimer(watcherEvent->timerId());
        emit q->fileRenamed(watcherEvent->name(), name);
    }
}

void LinuxWatcherPrivate::timerEvent(QTimerEvent *timerEvent) {
    Q_Q(LinuxWatcher);

    // Stop timer anyway
    killTimer(timerEvent->timerId());

    // Loop through waiting move events
    int lastIndex = watcherEvents.size() - 1;
    for(int i = lastIndex; i >= 0; --i) {
        if(watcherEvents.at(i)->timerId() == timerEvent->timerId()) {
            auto watcherEvent = watcherEvents.takeAt(i);
            int type = watcherEvent->type();
            // Last of all, see dispatchFilesystemEvent()
            if(type == WatcherEvent::MovedFrom) {
                // Rename event didn't happen so treat this event as remove event
                emit q->fileDeleted(watcherEvent->name());
            } else if(type == WatcherEvent::Modify) {
                emit q->fileModified(watcherEvent->name());
            }
            return;
        }
    }
}

LinuxWatcher::LinuxWatcher() : DirectoryWatcher(new LinuxWatcherPrivate(this)) {}
