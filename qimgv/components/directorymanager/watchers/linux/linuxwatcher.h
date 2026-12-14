#pragma once

#include "../directorywatcher.h"

class LinuxWatcherPrivate;

class LinuxWatcher : public DirectoryWatcher {
    Q_OBJECT
public:
    explicit LinuxWatcher();

private:
    Q_DECLARE_PRIVATE(LinuxWatcher)
};
