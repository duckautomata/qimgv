#include <sys/eventfd.h>
#include <sys/inotify.h>
#include <sys/poll.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include <QThread>
#include <QDebug>

#include "linuxworker.h"

#define TAG "[LinuxWatcherWorker]"
#define INOTIFY_EVENT_MASK IN_CREATE | IN_MODIFY | IN_DELETE | IN_MOVE

LinuxWorker::LinuxWorker() : stopEvent(eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK)) {}

LinuxWorker::~LinuxWorker() {
    close(stopEvent);
}

void LinuxWorker::setRunning(bool running) {
    WatcherWorker::setRunning(running);
    eventfd_t count;
    running ? eventfd_read(stopEvent, &count) : eventfd_write(stopEvent, 1);
}

void LinuxWorker::run() {
    int const fd = inotify_init1(IN_CLOEXEC);
    handleErrorCode(fd);
    int const watch = inotify_add_watch(fd, path.toStdString().data(), INOTIFY_EVENT_MASK);
    handleErrorCode(watch);

    while(isRunning && watch != -1) {
        int errorCode = 0;
        uint bytesAvailable = 0;

        // File descriptor event struct for polling service
        pollfd pollDescriptors[] = {{fd, POLLIN, 0}, {stopEvent, POLLIN, 0}};

        // Freeze thread till next event
        errorCode = poll(pollDescriptors, 2, -1);
        handleErrorCode(errorCode);

        // Check how many bytes available
        errorCode = ioctl(fd, FIONREAD, &bytesAvailable);
        handleErrorCode(errorCode);

        if(bytesAvailable == 0) {
            continue;
        }

        char *eventData = new char[bytesAvailable];
        errorCode = read(fd, eventData, bytesAvailable);
        handleErrorCode(errorCode);

        // Now, and not before reading them, so that it is enough for the last one as well
        errorCode = poll(&pollDescriptors[1], 1, SETTLE_MS);
        handleErrorCode(errorCode);

        emit fileEvent(new LinuxFsEvent(eventData, bytesAvailable));
    }
    close(fd);
}

void LinuxWorker::handleErrorCode(int code) {
    if(code == -1) {
        qDebug() << TAG << strerror(errno);
        emit error(strerror(errno));
    }
}
