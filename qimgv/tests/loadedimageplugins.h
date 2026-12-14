#pragma once

#include <QDir>
#include <QFile>
#include <QStringList>

#ifdef Q_OS_WIN
#include <windows.h>
#include <psapi.h>
#include <iterator>
#include <vector>
#endif

// The image plugins Qt has loaded into this process so far. A virus scanner checks each one when it is first
// loaded after a reboot, so some things have to do without. Always empty on macOS.
inline QStringList loadedImagePlugins() {
    QStringList libraries;
#ifdef Q_OS_WIN
    std::vector<HMODULE> modules(4096);
    DWORD size = 0;
    EnumProcessModules(GetCurrentProcess(), modules.data(), DWORD(modules.size() * sizeof(HMODULE)), &size);
    modules.resize(qMin(modules.size(), size_t(size / sizeof(HMODULE))));
    for(HMODULE module : modules) {
        wchar_t path[1024];
        libraries << QDir::fromNativeSeparators(
            QString::fromWCharArray(path, int(GetModuleFileNameW(module, path, DWORD(std::size(path))))));
    }
#else
    // One line for every part of a library that is in memory, with its path at the end.
    QFile maps(QStringLiteral("/proc/self/maps"));
    if(maps.open(QIODevice::ReadOnly)) {
        for(QString const &line : QString::fromUtf8(maps.readAll()).split('\n'))
            libraries << line.mid(line.indexOf('/'));
        libraries.removeDuplicates();
    }
#endif
    return libraries.filter(QStringLiteral("/imageformats/"));
}
