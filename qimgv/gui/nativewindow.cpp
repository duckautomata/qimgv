#include "nativewindow.h"

#include <QWidget>

#ifdef _WIN32
#include <QWindow>
#include <windows.h>
#include <cwchar>

// With an AMD card as the main one and another make driving a second screen, AMD's driver used to crash on
// OpenGL windows opened on that second screen, so Qt opens every window on the AMD card's (QTBUG-50371). It asks
// Direct3D 9 whether this is such a PC. Windows can tell which cards drive a screen without loading a driver;
// when in doubt this says yes, and Qt goes on to find out for itself.
static bool needsGLScreenWorkaround() {
    bool amd = false;
    bool other = false;
    DISPLAY_DEVICEW adapter{};
    adapter.cb = sizeof(adapter);
    for(DWORD i = 0; EnumDisplayDevicesW(nullptr, i, &adapter, 0); i++) {
        if(adapter.StateFlags & DISPLAY_DEVICE_ATTACHED_TO_DESKTOP)
            (std::wcsstr(adapter.DeviceID, L"VEN_1002") ? amd : other) = true;
    }
    return amd && other;
}
#endif

void createNativeWindow(QWidget *widget) {
#ifdef _WIN32
    if(!widget->isWindow() || widget->testAttribute(Qt::WA_WState_Created))
        return;
    // Every top-level widget gets a native window in the end. Setting this makes the QWindow for it right away,
    // without the native window itself.
    widget->setAttribute(Qt::WA_NativeWindow);
    QWindow *window = widget->windowHandle();
    if(!window)
        return;
#ifdef USE_MPV
    window->setSurfaceType(QSurface::OpenGLSurface);
#endif
    if(needsGLScreenWorkaround()) {
        widget->winId();
        return;
    }
    // Qt only considers the workaround for a plain window, so let it create a dialog. Nothing that makes the
    // two different is fixed at that point: setFlags() works out style, frame and buttons again.
    Qt::WindowFlags const flags = widget->windowFlags();
    widget->overrideWindowFlags((flags & ~Qt::WindowType_Mask) | Qt::Dialog);
    widget->winId();
    widget->overrideWindowFlags(flags);
    window->setFlags(flags);
#else
    Q_UNUSED(widget)
#endif
}
