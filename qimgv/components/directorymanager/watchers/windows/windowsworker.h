#ifndef WINDOWSWATCHERWORKER_H
#define WINDOWSWATCHERWORKER_H

#include <windows.h>
#include "../watcherworker.h"

class WindowsWorker : public WatcherWorker {
    Q_OBJECT
public:
    WindowsWorker();
    ~WindowsWorker() override;

    void setRunning(bool running) override;
    void run() override;

signals:
    void notifyEvent(quint32 action, const QString &fileName); // FILE_ACTION_*

private:
    HANDLE stopEvent; // ends whatever run() is waiting for

    bool stoppedWithin(DWORD ms) const;
    void report(const DWORD *changes);
};

#endif // WINDOWSWATCHERWORKER_H
