#pragma once

#include "linuxfsevent.h"
#include "../watcherworker.h"

class LinuxWorker : public WatcherWorker {
    Q_OBJECT
public:
    LinuxWorker();
    ~LinuxWorker() override;

    void handleErrorCode(int code);

    void setRunning(bool running) override;
    virtual void run() override;

signals:
    void fileEvent(LinuxFsEvent *event);

private:
    int stopEvent; // ends whatever run() is waiting for
};
