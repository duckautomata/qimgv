// qimgv.exe on Windows. The application is qimgv.dll; this loads it and calls
// its main().
//
// The reason is the first start after a reboot. Windows Defender checks every
// DLL when it is first loaded, and whoever loads it has to wait. qimgv loaded
// some 130 of them before its window, and Windows does that nearly one by one,
// so the window took seconds to appear, not a tenth of which was reading the
// disk. Asked for several at once, Defender is through in a fraction of the
// time. That is what this does, from a list of them, while qimgv.dll loads the
// usual way and finds most of the work done.
//
// It takes a program of its own because Windows loads the DLLs a program is
// linked with before running any of its code. For the same reason there is no Qt
// in here, nor anything else that does not come with Windows.
#include <windows.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cwchar>
#include <iterator>

namespace {

// Full paths of files to check. They are never freed: the threads may still be
// busy with them when the application ends.
struct FileList {
    static constexpr LONG kMax = 1000;
    wchar_t const *paths[kMax];
    LONG count;
    LONG next; // the first one no thread has taken yet
};

FileList neededFirst; // before there can be a window
FileList neededLater; // for the first folder listing, or only for some files

// Where this program is, with the backslash at the end. Long enough for any
// path Windows can have.
wchar_t appDir[32768];

wchar_t const *inAppDir(wchar_t const *name) {
    size_t const size = wcslen(appDir) + wcslen(name) + 1;
    auto *path = static_cast<wchar_t *>(malloc(size * sizeof(wchar_t)));
    if(path) {
        wcscpy(path, appDir);
        wcscat(path, name);
    }
    return path;
}

// Maps the file the way Windows does when it loads a DLL. That is when the
// virus scanner steps in, and this returns once it is through. False if the
// file is not there, or cannot be a DLL.
bool check(wchar_t const *path) {
    HANDLE file = CreateFileW(path, GENERIC_READ | GENERIC_EXECUTE, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr,
                              OPEN_EXISTING, 0, nullptr);
    if(file == INVALID_HANDLE_VALUE)
        return false;
    HANDLE image = CreateFileMappingW(file, nullptr, PAGE_EXECUTE_READ | SEC_IMAGE, 0, 0, nullptr);
    if(image)
        CloseHandle(image);
    CloseHandle(file);
    return image;
}

DWORD WINAPI checkFiles(void *) {
    for(FileList *files : {&neededFirst, &neededLater}) {
        for(LONG i; (i = InterlockedIncrement(&files->next) - 1) < files->count;)
            check(files->paths[i]);
    }
    return 0;
}

// preload.txt has one path per line, relative to this program, and an empty
// line between the two lists. package-windows.sh writes it. A build that was
// never packaged has none and simply loads its DLLs the slow way.
void readPreloadList() {
    wchar_t const *path = inAppDir(L"preload.txt");
    FILE *file = path ? _wfopen(path, L"r") : nullptr;
    if(!file)
        return;
    FileList *files = &neededFirst;
    wchar_t line[MAX_PATH];
    while(fgetws(line, MAX_PATH, file)) {
        line[wcscspn(line, L"\r\n")] = L'\0';
        if(line[0] == L'#')
            continue;
        // Windows takes either kind of slash, except in a path that starts with \\?\, as appDir may.
        std::replace(line, line + wcslen(line), L'/', L'\\');
        if(line[0] == L'\0')
            files = &neededLater;
        else if(files->count < FileList::kMax)
            if(wchar_t const *name = inAppDir(line))
                files->paths[files->count++] = name;
    }
    fclose(file);
}

void startChecking() {
    // The scanner keeps one CPU thread busy per file waiting for it. With 8 the
    // largest file alone takes as long as all the others together, so that more
    // only slow that one down: 16 made the window a quarter of a second later.
    SYSTEM_INFO system;
    GetSystemInfo(&system);
    DWORD const threads = std::clamp<DWORD>(system.dwNumberOfProcessors, 4, 8);
    for(DWORD i = 0; i < threads && neededFirst.count > 0; i++) {
        if(HANDLE thread = CreateThread(nullptr, 0, checkFiles, nullptr, 0, nullptr))
            CloseHandle(thread);
    }
}

int reportFailure(DWORD error) {
    // Windows only says that some module is missing or damaged, not which. Not
    // a plugin, those are in folders of their own: qimgv.dll loads without them.
    wchar_t const *culprit = L"qimgv.dll";
    for(LONG i = 0; i < neededFirst.count; i++) {
        wchar_t const *name = neededFirst.paths[i] + wcslen(appDir);
        if(!wcschr(name, L'\\') && !check(neededFirst.paths[i])) {
            culprit = name;
            break;
        }
    }
    // Some of the texts want to name the file, as "%1". None goes beyond "%9".
    DWORD_PTR inserts[9];
    std::fill(std::begin(inserts), std::end(inserts), reinterpret_cast<DWORD_PTR>(culprit));
    wchar_t reason[512] = L"";
    // The last flag is for a text without line breaks.
    FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_ARGUMENT_ARRAY | FORMAT_MESSAGE_MAX_WIDTH_MASK, nullptr,
                   error, 0, reason, 512, reinterpret_cast<va_list *>(inserts));

    wchar_t text[1024];
    _snwprintf(text, 1024,
               L"qimgv cannot start because %ls could not be loaded. %ls\n\n"
               L"Installing qimgv again fixes that. For the portable version, extract all files of the download: "
               L"qimgv.exe does not work without the others.",
               culprit, reason);
    text[1023] = L'\0';
    MessageBoxW(nullptr, text, L"qimgv", MB_OK | MB_ICONERROR);
    return 1;
}

} // namespace

int main(int argc, char *argv[]) {
    DWORD const length = GetModuleFileNameW(nullptr, appDir, ARRAYSIZE(appDir));
    if(length == 0 || length == ARRAYSIZE(appDir))
        return reportFailure(GetLastError());
    *(wcsrchr(appDir, L'\\') + 1) = L'\0';

    readPreloadList();
    startChecking();

    HMODULE const app = LoadLibraryW(inAppDir(L"qimgv.dll"));
    FARPROC const appMain = app ? GetProcAddress(app, "qimgv_main") : nullptr;
    if(!appMain)
        return reportFailure(GetLastError());
    // By way of void *, or GCC warns that the two types have nothing in common.
    return reinterpret_cast<int (*)(int, char **)>(reinterpret_cast<void *>(appMain))(argc, argv);
}
