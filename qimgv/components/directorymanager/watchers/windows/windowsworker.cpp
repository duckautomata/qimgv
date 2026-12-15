#include "windowsworker.h"

#include <QDebug>
#include <vector>

// A file that is being written changes all the time. After a report, everything within this time goes into the next.
static constexpr DWORD PAUSE_MS = 1000;

WindowsWorker::WindowsWorker() : stopEvent(CreateEventW(nullptr, TRUE, FALSE, nullptr)) {}

WindowsWorker::~WindowsWorker() {
    CloseHandle(stopEvent);
}

void WindowsWorker::setRunning(bool running) {
    running ? ResetEvent(stopEvent) : SetEvent(stopEvent);
}

bool WindowsWorker::stoppedWithin(DWORD ms) const {
    return WaitForSingleObject(stopEvent, ms) != WAIT_TIMEOUT;
}

void WindowsWorker::run() {
    std::wstring const name = path.toStdWString();
    HANDLE folder;
    do {
        folder = CreateFileW(name.c_str(), FILE_LIST_DIRECTORY, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                             nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OVERLAPPED, nullptr);
        // Once more if another program has the folder to itself at the moment.
    } while(folder == INVALID_HANDLE_VALUE && GetLastError() == ERROR_SHARING_VIOLATION && !stoppedWithin(PAUSE_MS));
    if(folder == INVALID_HANDLE_VALUE) {
        qDebug() << "[WindowsWorker] cannot watch" << path << qt_error_string();
        return;
    }

    // In DWORDs because the entries are aligned to them. More than these 64 KB do not work with network drives.
    std::vector<DWORD> buffer(16 * 1024);
    OVERLAPPED request = {};
    request.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    HANDLE const events[] = {request.hEvent, stopEvent};
    do {
        if(!ReadDirectoryChangesW(folder, buffer.data(), static_cast<DWORD>(buffer.size() * sizeof(DWORD)), FALSE,
                                  FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_DIR_NAME |
                                      FILE_NOTIFY_CHANGE_LAST_WRITE,
                                  nullptr, &request, nullptr))
            continue;
        if(WaitForMultipleObjects(2, events, FALSE, INFINITE) != WAIT_OBJECT_0)
            CancelIoEx(folder, &request);
        // After that as well: Windows may write to the buffer until the request is really over.
        DWORD size = 0;
        if(GetOverlappedResult(folder, &request, &size, TRUE) && size > 0 && !stoppedWithin(SETTLE_MS))
            report(buffer.data());
    } while(!stoppedWithin(PAUSE_MS));
    CloseHandle(request.hEvent);
    CloseHandle(folder);
}

void WindowsWorker::report(const DWORD *changes) {
    while(true) {
        auto const *change = reinterpret_cast<const FILE_NOTIFY_INFORMATION *>(changes);
        emit notifyEvent(change->Action,
                         QString::fromWCharArray(change->FileName, change->FileNameLength / sizeof(WCHAR)));
        if(change->NextEntryOffset == 0)
            return;
        changes += change->NextEntryOffset / sizeof(DWORD);
    }
}
