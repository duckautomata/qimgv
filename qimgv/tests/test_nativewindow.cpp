// createNativeWindow() has Qt make the main window in a way it would not choose by itself, for two reasons that
// nobody would notice were gone until they used the application: the window must not be replaced when the first
// video is added to it, and creating it must not load the graphics driver. Apart from that it has to be the
// same window Qt makes.
//
// Only Windows has any of this, and only with its real platform plugin. No window is ever shown.
#include <QtTest>
#include <QOpenGLWidget>
#include <QWidget>
#include <QWindow>

#include <windows.h>
#include <winternl.h>

#include "gui/nativewindow.h"

namespace {

HWND handleOf(QWidget const &widget) {
    return reinterpret_cast<HWND>(widget.internalWinId());
}

// What sets one kind of window apart from another, in the eyes of Windows.
QString describe(QWidget const &widget) {
    HWND const window = handleOf(widget);
    wchar_t title[100] = L"";
    GetWindowTextW(window, title, int(std::size(title)));
    RECT frame{}, client{};
    GetWindowRect(window, &frame);
    GetClientRect(window, &client);
    QStringList menu;
    for(UINT item : {SC_MINIMIZE, SC_MAXIMIZE, SC_RESTORE, SC_SIZE, SC_MOVE, SC_CLOSE})
        menu << QString::number(GetMenuState(GetSystemMenu(window, FALSE), item, MF_BYCOMMAND));
    return QStringLiteral("title=%1 style=%2 exstyle=%3 owner=%4 frame=%5,%6 %7x%8 client=%9x%10 menu=%11")
        .arg(QString::fromWCharArray(title))
        .arg(GetWindowLongPtrW(window, GWL_STYLE), 0, 16)
        .arg(GetWindowLongPtrW(window, GWL_EXSTYLE), 0, 16)
        .arg(quintptr(GetWindow(window, GW_OWNER)))
        .arg(frame.left)
        .arg(frame.top)
        .arg(frame.right - frame.left)
        .arg(frame.bottom - frame.top)
        .arg(client.right)
        .arg(client.bottom)
        .arg(menu.join(','));
}

// Writes down the DLLs of graphics drivers as they are loaded. Looking for them afterwards would miss some: Qt
// is done with Direct3D once it has asked it about the graphics cards, and the driver is unloaded again.
class DriverWatch {
public:
    DriverWatch() {
        auto const start = reinterpret_cast<Register *>(ntdll("LdrRegisterDllNotification"));
        active = start && start(0, &DriverWatch::notify, this, &cookie) == 0;
    }
    ~DriverWatch() {
        if(auto const stop = reinterpret_cast<Unregister *>(ntdll("LdrUnregisterDllNotification")); active && stop)
            stop(cookie);
    }
    Q_DISABLE_COPY_MOVE(DriverWatch)

    bool active = false;
    QStringList loaded;

private:
    // From the documentation; there is no header with these.
    struct Notification {
        ULONG flags;
        UNICODE_STRING const *fullName;
    };
    using Callback = void CALLBACK(ULONG reason, Notification const *data, void *context);
    using Register = NTSTATUS NTAPI(ULONG flags, Callback *callback, void *context, void **cookie);
    using Unregister = NTSTATUS NTAPI(void *cookie);

    static void *ntdll(char const *function) {
        return reinterpret_cast<void *>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), function));
    }

    static void CALLBACK notify(ULONG reason, Notification const *data, void *context) {
        constexpr ULONG kLoaded = 1;
        if(reason != kLoaded)
            return;
        QString const path =
            QString::fromWCharArray(data->fullName->Buffer, data->fullName->Length / int(sizeof(wchar_t)));
        // Where Windows installs drivers.
        if(path.contains(QLatin1String("\\DriverStore\\"), Qt::CaseInsensitive))
            static_cast<DriverWatch *>(context)->loaded << path;
    }

    void *cookie = nullptr;
};

// Whether an AMD card and another make drive a screen each. One that no screen is connected to does not count,
// neither here nor for Qt.
bool mixedWithAmd() {
    bool amd = false;
    bool other = false;
    DISPLAY_DEVICEW adapter{};
    adapter.cb = sizeof(adapter);
    for(DWORD i = 0; EnumDisplayDevicesW(nullptr, i, &adapter, 0); i++) {
        if(adapter.StateFlags & DISPLAY_DEVICE_ATTACHED_TO_DESKTOP)
            (wcsstr(adapter.DeviceID, L"VEN_1002") ? amd : other) = true;
    }
    return amd && other;
}

} // namespace

class Test_NativeWindow : public QObject {
    Q_OBJECT

private slots:
    void loadsNoDriver();
    void looksLikeAnyWindow_data();
    void looksLikeAnyWindow();
    void staysForTheFirstVideo_data();
    void staysForTheFirstVideo();
    void keepsWhatIsThere();

private:
    // As MW sets itself up.
    static void prepare(QWidget &widget, Qt::WindowStates state = {}) {
        widget.setAttribute(Qt::WA_TranslucentBackground);
        widget.setMinimumSize(10, 10);
        widget.setWindowTitle(QStringLiteral("qimgv"));
        widget.setGeometry(120, 130, 500, 350);
        if(state)
            widget.setWindowState(state);
    }
};

// First, because Qt only asks about the graphics cards once.
void Test_NativeWindow::loadsNoDriver() {
    QCOMPARE(QGuiApplication::platformName(), QStringLiteral("windows"));
    DriverWatch drivers;
    QVERIFY(drivers.active);

    QWidget widget;
    prepare(widget);
    createNativeWindow(&widget);
    QVERIFY(IsWindow(handleOf(widget)));
    if(mixedWithAmd())
        QSKIP("with screens on an AMD card and on another Qt has to ask about them");
    QCOMPARE(drivers.loaded, QStringList());

    // That says nothing where a window made the usual way loads none either.
    QWidget plain;
    prepare(plain);
    plain.winId();
    if(drivers.loaded.isEmpty())
        QSKIP("no graphics driver here that Qt would load");
}

void Test_NativeWindow::looksLikeAnyWindow_data() {
    QTest::addColumn<Qt::WindowFlags>("flags");
    QTest::newRow("main window") << Qt::WindowFlags();
    QTest::newRow("stays on top") << Qt::WindowFlags(Qt::WindowStaysOnTopHint);
    QTest::newRow("frameless") << Qt::WindowFlags(Qt::FramelessWindowHint);
}

void Test_NativeWindow::looksLikeAnyWindow() {
    QFETCH(Qt::WindowFlags, flags);

    QWidget plain(nullptr, flags);
    prepare(plain);
    plain.winId();

    QWidget widget(nullptr, flags);
    prepare(widget);
    createNativeWindow(&widget);

    QCOMPARE(describe(widget), describe(plain));
    QCOMPARE(widget.windowFlags(), plain.windowFlags());
    QCOMPARE(widget.windowHandle()->flags(), plain.windowHandle()->flags());
    QCOMPARE(widget.geometry(), plain.geometry());
    QCOMPARE(widget.isVisible(), false);
    QCOMPARE(IsWindowVisible(handleOf(widget)), FALSE);
}

void Test_NativeWindow::staysForTheFirstVideo_data() {
    QTest::addColumn<Qt::WindowStates>("state");
    QTest::newRow("normal") << Qt::WindowStates();
    QTest::newRow("maximized") << Qt::WindowStates(Qt::WindowMaximized);
}

void Test_NativeWindow::staysForTheFirstVideo() {
#if QT_VERSION < QT_VERSION_CHECK(6, 8, 0)
    QSKIP("takes a hidden QOpenGLWidget before Qt 6.8, see VideoPlayerInitProxy");
#endif
    QFETCH(Qt::WindowStates, state);

    QWidget widget;
    prepare(widget);
    createNativeWindow(&widget);
    if(state)
        widget.setWindowState(state);
    HWND const before = handleOf(widget);
    QVERIFY(before);

    QWidget viewer(&widget);
    QOpenGLWidget video(&viewer);
    QCOMPARE(handleOf(widget), before);
    QCOMPARE(widget.windowHandle()->surfaceType(), QSurface::OpenGLSurface);
}

// Neither a second call nor a widget that has no window of its own is any of its business.
void Test_NativeWindow::keepsWhatIsThere() {
    QWidget widget;
    prepare(widget);
    createNativeWindow(&widget);
    HWND const before = handleOf(widget);
    createNativeWindow(&widget);
    QCOMPARE(handleOf(widget), before);

    QWidget child(&widget);
    createNativeWindow(&child);
    QVERIFY(!child.testAttribute(Qt::WA_NativeWindow));
    QVERIFY(!child.internalWinId());
}

QTEST_MAIN(Test_NativeWindow)
#include "test_nativewindow.moc"
