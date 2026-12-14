#ifndef WINDOWSWATCHER_P_H
#define WINDOWSWATCHER_P_H

#include "../windows/windowswatcher.h"
#include "../directorywatcher_p.h"

#include <QObject>
#include <QDebug>

class WindowsWatcherPrivate : public DirectoryWatcherPrivate {
    Q_OBJECT
public:
    explicit WindowsWatcherPrivate(WindowsWatcher *qq = 0);
    QString oldFileName;

public slots:
    void dispatchNotify(quint32 action, const QString &name);

private:
    Q_DECLARE_PUBLIC(WindowsWatcher)
};

#endif // WINDOWSWATCHER_P_H
