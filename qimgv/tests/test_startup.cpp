// Starts the application itself, does one thing and closes it. This is for what the tests of its parts cannot tell:
// that they have been put together right, and in the right order. Starting up is a race between the window, the
// first image and the listing of its folder, and whoever comes first must not spoil it for the others. Nor must a key
// press in the middle of something, or another program that changes the files.
//
// Only Windows can show a window where nobody sees it.
#include <QtTest>
#include <QBuffer>
#include <QImage>
#include <QProcess>
#include <QSettings>
#include <QTemporaryDir>
#include <algorithm>
#include <functional>
#include <thread>

#include <windows.h>
#include <tlhelp32.h>

class Test_Startup : public QObject {
    Q_OBJECT

private slots:
    void initTestCase();
    void cleanupTestCase();
    void init();
    void showsAWindow_data();
    void showsAWindow();
    void loadsNothingTooEarly();
    void opensAFile();
    void opensAFolder_data();
    void opensAFolder();
    void survivesAKey_data();
    void survivesAKey();
    void takesKeysInOrder();
    void showsTheFileInTheTitle();
    void staysWithTheFile();
    void overwritesAChangedFile();
    void showsWhatIsLeft_data();
    void showsWhatIsLeft();
    void showsWhatComesInstead();
    void keepsTheRandomOrder();
    void keepsTheSize();
    void keepsTheSelection();
    void keepsTheRange();
    void changesWhatWasAskedAbout();
    void showsASlideshow_data();
    void showsASlideshow();
    void goesOnAfterADeletion();
    void showsACompletedVideo();
    void tellsThePlayerAboutAlpha();
    void goesOnAfterAnUnreadableFile();
    void keepsNothingOutdated();
    void ignoresWhatItCannotOpen_data();
    void ignoresWhatItCannotOpen();

private:
    static inline wchar_t desktopName[] = L"qimgv_startup_tests";
    // The title once the file is loaded and its folder listed. The name alone is there before that, and even if the
    // file cannot be read.
    static inline QString const firstFile = QStringLiteral("[ 1/3 ]  a 日本.png  -  300 x 200");
    static inline QString const secondFile = QStringLiteral("[ 2/3 ]  b.png  -  300 x 200");
    static constexpr Qt::GlobalColor firstColor = Qt::darkGreen;
    HDESK desktop = nullptr;
    std::unique_ptr<QTemporaryDir> folder;

    bool configure(QString const &file, QByteArray const &setting);
    bool replaceSecond(QString const &name);
    void run(QStringList const &arguments, std::function<void(HWND)> const &use);
    static void press(HWND window, UINT key);
    static void suspend(HWND window, DWORD ms);
    static void holdShift(HWND window, bool held);
    static bool waitFor(std::function<bool()> const &condition, int timeout);
    static bool remove(QString const &file);
    static bool move(QString const &from, QString const &to);
    static QString titleOf(HWND window);
    static bool waitForTitle(HWND window, QString const &part, int timeout = 10000);
    static bool answerYes(HWND window, wchar_t const *title, std::function<void()> const &before = {});
    static bool openFile(HWND window, QString const &path);
    static bool waitForColor(HWND window, QColor const &color, int timeout = 5000);
    static QStringList librariesOf(HWND window);
};

void Test_Startup::initTestCase() {
    // Where no user is logged on, as in a service, no window ever counts as visible.
    USEROBJECTFLAGS station{};
    GetUserObjectInformationW(GetProcessWindowStation(), UOI_FLAGS, &station, sizeof(station), nullptr);
    if(!(station.dwFlags & WSF_VISIBLE))
        QSKIP("nobody is logged on");
    // Should these tests be stopped halfway, Windows ends the program they have started as well. Nobody would see that
    // it is still there. The handle is left to Windows to close, as that is what does it.
    HANDLE const job = CreateJobObjectW(nullptr, nullptr);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof(limits));
    AssignProcessToJobObject(job, GetCurrentProcess());

    desktop = CreateDesktopW(desktopName, nullptr, nullptr, 0, GENERIC_ALL, nullptr);
    if(!desktop)
        QSKIP("no desktop to be had here");
}

void Test_Startup::cleanupTestCase() {
    if(desktop)
        CloseDesktop(desktop);
}

void Test_Startup::init() {
    folder = std::make_unique<QTemporaryDir>(QDir::tempPath() + QStringLiteral("/qimgv Ünï 日本 XXXXXX"));
    QVERIFY(folder->isValid());
    QVERIFY(QFile::copy(QIMGV_TEST_PROGRAM, folder->filePath("qimgv.exe")));
#ifdef QIMGV_TEST_LIBRARY
    QVERIFY(QFile::copy(QIMGV_TEST_LIBRARY, folder->filePath("qimgv.dll")));
#endif
    // Makes it portable: everything it writes stays in this folder.
    QVERIFY(QDir(folder->path()).mkdir("conf"));
    QVERIFY(QDir(folder->path()).mkdir("pictures"));
    QVERIFY(QDir(folder->path()).mkdir("nothing"));
    QList<std::pair<QString, Qt::GlobalColor>> const pictures = {
        {QStringLiteral("a 日本.png"), firstColor}, {"b.png", Qt::darkRed}, {"c.png", Qt::darkBlue}};
    for(auto const &[name, color] : pictures) {
        QImage picture(300, 200, QImage::Format_RGB32);
        picture.fill(color);
        QVERIFY(picture.save(folder->filePath("pictures/" + name)));
    }
}

bool Test_Startup::configure(QString const &file, QByteArray const &setting) {
    QFile settings(folder->filePath(file));
    return settings.open(QIODevice::WriteOnly) && settings.write("[General]\n" + setting + '\n') > 0;
}

// With a video under that name
bool Test_Startup::replaceSecond(QString const &name) {
    return QFile::remove(folder->filePath("pictures/b.png")) &&
           QFile::copy(QIMGV_TEST_DATA_DIR "/audio/video-misnamed.mka", folder->filePath("pictures/" + name));
}

// Hands over the window once it is shown, and closes it afterwards.
void Test_Startup::run(QStringList const &arguments, std::function<void(HWND)> const &use) {
    QProcess process;
    QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
    // With Qt's own dialog to open a file: the one of Windows puts what is opened into the user's list of recent files.
    environment.insert("QT_QPA_PLATFORM", "windows:dialogs=none");
    process.setProcessEnvironment(environment);
    process.setCreateProcessArgumentsModifier(
        [](QProcess::CreateProcessArguments *start) { start->startupInfo->lpDesktop = desktopName; });
    process.start(folder->filePath("qimgv.exe"), arguments);
    QVERIFY(process.waitForStarted());

    // Windows only lets a thread on that desktop talk to the window, and this one cannot move there.
    HWND window = nullptr;
    std::thread([&] {
        SetThreadDesktop(desktop);
        struct Search {
            DWORD const owner;
            HWND found;
        } search{DWORD(process.processId()), nullptr};
        auto const look = [](HWND candidate, LPARAM parameter) -> BOOL {
            Search &search = *reinterpret_cast<Search *>(parameter);
            // Another run of these tests, in another build folder for example, is on the same desktop.
            DWORD owner = 0;
            GetWindowThreadProcessId(candidate, &owner);
            // Not a message box, which is what there would be instead if it could not start.
            wchar_t type[100] = L"";
            GetClassNameW(candidate, type, int(std::size(type)));
            if(owner != search.owner || !IsWindowVisible(candidate) || wcsncmp(type, L"Qt", 2) != 0)
                return TRUE;
            search.found = candidate;
            return FALSE;
        };
        QElapsedTimer timer;
        timer.start();
        while(!window && timer.elapsed() < 20000) {
            Sleep(5);
            EnumDesktopWindows(desktop, look, reinterpret_cast<LPARAM>(&search));
            window = search.found;
        }
        if(window) {
            // It starts with the keys that are held down on the real keyboard right now, such as Shift, and on this
            // desktop nothing would release them again. Joined, the two threads share the state of all keys.
            BYTE released[256] = {};
            AttachThreadInput(GetCurrentThreadId(), GetWindowThreadProcessId(window, nullptr), TRUE);
            SetKeyboardState(released);
            use(window);
            PostMessageW(window, WM_CLOSE, 0, 0);
        }
    }).join();
    QVERIFY2(window, "no window");
    QVERIFY(process.waitForFinished());
    QCOMPARE(process.exitStatus(), QProcess::NormalExit);
    QCOMPARE(process.exitCode(), 0);
}

void Test_Startup::press(HWND window, UINT key) {
    // qimgv goes by the position of a key, and the arrow keys share theirs with the keypad, except for this flag.
    LPARAM const arrow = key >= VK_LEFT && key <= VK_DOWN ? KF_EXTENDED << 16 : 0;
    LPARAM const position = 1 | LPARAM(MapVirtualKeyW(key, MAPVK_VK_TO_VSC)) << 16 | arrow;
    PostMessageW(window, WM_KEYDOWN, key, position);
    PostMessageW(window, WM_KEYUP, key, position | 0xC0000000);
}

// As if what it is doing at the moment took longer.
void Test_Startup::suspend(HWND window, DWORD ms) {
    HANDLE const thread = OpenThread(THREAD_SUSPEND_RESUME, FALSE, GetWindowThreadProcessId(window, nullptr));
    SuspendThread(thread);
    Sleep(ms);
    ResumeThread(thread);
    CloseHandle(thread);
}

void Test_Startup::holdShift(HWND window, bool held) {
    Sleep(200); // the keys pressed before go without it
    BYTE keys[256] = {};
    keys[VK_SHIFT] = keys[VK_LSHIFT] = held ? 0x80 : 0;
    SetKeyboardState(keys);
    LPARAM const position = 1 | LPARAM(MapVirtualKeyW(VK_SHIFT, MAPVK_VK_TO_VSC)) << 16;
    PostMessageW(window, held ? WM_KEYDOWN : WM_KEYUP, VK_SHIFT, held ? position : position | 0xC0000000);
}

bool Test_Startup::waitFor(std::function<bool()> const &condition, int timeout) {
    QElapsedTimer timer;
    timer.start();
    while(!condition()) {
        if(timer.elapsed() > timeout)
            return false;
        Sleep(5);
    }
    return true;
}

// Windows refuses to while qimgv is reading the file, as it does with the next one in advance.
bool Test_Startup::remove(QString const &file) {
    return waitFor([&] { return QFile::remove(file) || !QFile::exists(file); }, 5000);
}

// Also over a file that is there already.
bool Test_Startup::move(QString const &from, QString const &to) {
    return waitFor(
        [&] { return MoveFileExW(qUtf16Printable(from), qUtf16Printable(to), MOVEFILE_REPLACE_EXISTING) != 0; }, 5000);
}

QString Test_Startup::titleOf(HWND window) {
    wchar_t title[500] = L"";
    GetWindowTextW(window, title, int(std::size(title)));
    return QString::fromWCharArray(title);
}

bool Test_Startup::waitForTitle(HWND window, QString const &part, int timeout) {
    return waitFor([&] { return titleOf(window).contains(part); }, timeout);
}

// To the question with that title. The rest happens while it is there.
bool Test_Startup::answerYes(HWND window, wchar_t const *title, std::function<void()> const &before) {
    HWND question = nullptr;
    auto const isThere = [&] {
        question = FindWindowW(nullptr, title);
        return IsWindowVisible(question) && GetWindow(question, GW_OWNER) == window;
    };
    if(!waitFor(isThere, 10000))
        return false;
    if(before)
        before();
    press(question, VK_RETURN);
    return waitFor([&] { return !IsWindow(question); }, 10000);
}

// Qt's own dialog remembers its folders in the registry, for every Qt program of the user. This puts everything back.
static auto keepDialogSettings() {
    QSettings settings(QSettings::UserScope, "QtProject");
    settings.beginGroup("FileDialog");
    QVariantMap before;
    for(QString const &key : settings.childKeys())
        before[key] = settings.value(key);
    return qScopeGuard([before] {
        QSettings settings(QSettings::UserScope, "QtProject");
        settings.beginGroup("FileDialog");
        settings.remove("");
        for(auto const &[key, value] : before.asKeyValueRange())
            settings.setValue(key, value);
    });
}

// With the dialog for it, which the key O has to bring up. The path begins at the folder that is open.
bool Test_Startup::openFile(HWND window, QString const &path) {
    press(window, 'O');
    return answerYes(window, L"Open", [&] {
        for(QChar const letter : path)
            PostMessageW(GetWindow(window, GW_ENABLEDPOPUP), WM_CHAR, letter.unicode(), 1);
    });
}

// In the middle of the window, where the picture is. The window draws itself for that: on a desktop that is not on the
// screen, reading from the screen may give what is there instead.
bool Test_Startup::waitForColor(HWND window, QColor const &color, int timeout) {
    auto const check = [&] {
        RECT area{};
        GetClientRect(window, &area);
        HDC const screen = GetDC(nullptr);
        HDC const context = CreateCompatibleDC(screen);
        HBITMAP const bitmap = CreateCompatibleBitmap(screen, area.right, area.bottom);
        ReleaseDC(nullptr, screen);
        HGDIOBJ const previous = SelectObject(context, bitmap);
        PrintWindow(window, context, PW_CLIENTONLY | PW_RENDERFULLCONTENT);
        COLORREF const pixel = GetPixel(context, area.right / 2, area.bottom / 2);
        SelectObject(context, previous);
        DeleteObject(bitmap);
        DeleteDC(context);
        return pixel == RGB(color.red(), color.green(), color.blue());
    };
    return waitFor(check, timeout);
}

// What the program has loaded so far. Empty if Windows cannot tell, because it is loading something right now.
QStringList Test_Startup::librariesOf(HWND window) {
    DWORD process = 0;
    GetWindowThreadProcessId(window, &process);
    HANDLE const snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, process);
    QStringList libraries;
    MODULEENTRY32W library{};
    library.dwSize = sizeof(library);
    for(BOOL more = Module32FirstW(snapshot, &library); more; more = Module32NextW(snapshot, &library))
        libraries << QString::fromWCharArray(library.szExePath);
    CloseHandle(snapshot);
    return libraries;
}

void Test_Startup::showsAWindow_data() {
    QTest::addColumn<QString>("file");
    QTest::addColumn<QByteArray>("setting");
    QTest::addColumn<LONG_PTR>("frame");
    QTest::newRow("normal") << "conf/qimgv.ini" << QByteArray() << LONG_PTR(WS_CAPTION);
    QTest::newRow("maximized") << "conf/savedState.ini" << QByteArray("maximizedWindow=true")
                               << LONG_PTR(WS_CAPTION | WS_MAXIMIZE);
    QTest::newRow("fullscreen") << "conf/qimgv.ini" << QByteArray("openInFullscreen=true") << LONG_PTR(0);
}

void Test_Startup::showsAWindow() {
    QFETCH(QString, file);
    QFETCH(QByteArray, setting);
    QFETCH(LONG_PTR, frame);
    QVERIFY(configure(file, setting));

    LONG_PTR style = 0;
    ULONG_PTR type = 0;
    run({}, [&](HWND window) {
        style = GetWindowLongPtrW(window, GWL_STYLE);
        type = GetClassLongPtrW(window, GCL_STYLE);
    });
    QCOMPARE(style & (WS_CAPTION | WS_MAXIMIZE), frame);
#ifdef USE_MPV
    // One made for OpenGL has a device context to itself. Without it the first video would replace the window, see
    // createNativeWindow(). MW has to call that in every place that shows it.
    QVERIFY(type & CS_OWNDC);
#else
    Q_UNUSED(type)
#endif
    // Written at the very end, by a function main() registers for that.
    QVERIFY(QFile::exists(folder->filePath("conf/theme.ini")));
}

// Whatever is loaded before the window holds it up, after a reboot for long. Nothing else would tell that it has become
// more: see "The first start after a reboot" in docs/WINDOWS-NOTES.md.
void Test_Startup::loadsNothingTooEarly() {
    QStringList libraries;
    QStringList plugins;
    // Right after the window, the listing of the folder loads every image plugin there is. A look that came too late
    // proves nothing.
    for(int i = 0; i < 5 && (libraries.isEmpty() || plugins.size() > 1); i++) {
        run({folder->filePath("pictures/b.png")}, [&](HWND window) { libraries = librariesOf(window); });
        plugins = libraries.filter(QStringLiteral("\\imageformats\\"), Qt::CaseInsensitive);
    }
    QVERIFY(!libraries.isEmpty());
    // PNG does not need any, but the one for animated PNGs may be asked whether it is there.
    QVERIFY2(plugins.size() <= 1, qPrintable(plugins.join('\n')));
    // Where Windows installs graphics drivers.
    QCOMPARE(libraries.filter(QStringLiteral("\\DriverStore\\"), Qt::CaseInsensitive), QStringList());
}

void Test_Startup::opensAFile() {
    bool opened = false;
    run({folder->filePath(QStringLiteral("pictures/a 日本.png"))},
        [&](HWND window) { opened = waitForTitle(window, firstFile); });
    QVERIFY(opened);
}

// The first file is selected then, so that Enter opens it. With a maximized window the listing used to arrive while
// the folder view was still being filled, and nothing was.
void Test_Startup::opensAFolder_data() {
    QTest::addColumn<QByteArray>("state");
    QTest::newRow("normal") << QByteArray();
    QTest::newRow("maximized") << QByteArray("maximizedWindow=true");
}

void Test_Startup::opensAFolder() {
    QFETCH(QByteArray, state);
    QVERIFY(configure("conf/savedState.ini", state));
    bool opened = false;
    run({folder->filePath("pictures")}, [&](HWND window) {
        // The listing arrives later than the window, and an Enter in between does nothing.
        Sleep(300);
        for(int i = 0; i < 5 && !opened; i++) {
            press(window, VK_RETURN);
            opened = waitForTitle(window, firstFile, 2000);
        }
    });
    QVERIFY(opened);
}

// Both used to crash it: cropping before the panel for it was set up, which happens after the window is shown, and
// reloading where no file is selected because there is none.
void Test_Startup::survivesAKey_data() {
    QTest::addColumn<QString>("argument");
    QTest::addColumn<uint>("key");
    QTest::newRow("crop right away") << "pictures/b.png" << uint('X');
    QTest::newRow("reload an empty folder") << "nothing" << uint(VK_F5);
}

void Test_Startup::survivesAKey() {
    QFETCH(QString, argument);
    QFETCH(uint, key);
    // run() checks how it ended.
    run({folder->filePath(argument)}, [&](HWND window) {
        press(window, key);
        Sleep(500);
    });
}

// A key press has to wait while a file is being put on screen. It used to be handled in the middle of that, so the file
// it went on to came up first, and then the one it was to leave.
void Test_Startup::takesKeysInOrder() {
    bool wentOn = false;
    run({folder->filePath(QStringLiteral("pictures/a 日本.png"))}, [&](HWND window) {
        if(!waitForTitle(window, firstFile))
            return;
        press(window, VK_RETURN);
        if(!waitForTitle(window, "Folder view"))
            return;
        press(window, VK_RETURN); // opens the first file again
        press(window, VK_RIGHT);
        Sleep(500);
        wentOn = waitForTitle(window, secondFile);
    });
    QVERIFY(wentOn);
}

// The same, while the window is being resized for a picture. There the title was right, but not the picture.
void Test_Startup::showsTheFileInTheTitle() {
    QVERIFY(configure("conf/qimgv.ini", "autoResizeWindow=true"));
    bool paged = false;
    bool readable = false;
    bool same = false;
    run({folder->filePath(QStringLiteral("pictures/a 日本.png"))}, [&](HWND window) {
        if(!waitForTitle(window, firstFile))
            return;
        // There and back once, so that both are in memory and come up at once.
        press(window, VK_RIGHT);
        paged = waitForTitle(window, secondFile);
        press(window, VK_LEFT);
        paged &= waitForTitle(window, firstFile);
        readable = waitForColor(window, firstColor);
        press(window, VK_RIGHT);
        press(window, VK_LEFT);
        Sleep(500);
        same = waitForTitle(window, firstFile) && waitForColor(window, firstColor);
    });
    QVERIFY(paged);
    if(!readable)
        QSKIP("Windows does not tell what the window shows");
    QVERIFY(same);
}

// While another program is at work in the folder, and on that file as well.
void Test_Startup::staysWithTheFile() {
    // Ctrl cannot be pressed from here, so discarding changes gets a key of its own.
    QVERIFY(configure("conf/qimgv.ini", "[Controls]\nshortcuts=\"flipH=H\", \"discardEdits=D\""));
    QDir const pictures(folder->filePath("pictures"));
    auto const png = [](int width, int height) {
        QImage picture(width, height, QImage::Format_RGB32);
        picture.fill(firstColor);
        QByteArray content;
        QBuffer buffer(&content);
        picture.save(&buffer, "png");
        return content;
    };
    QByteArray const small = png(400, 250), large = png(500, 300);
    QDateTime const date = QDateTime::currentDateTime();
    auto const write = [&](QString const &name, QByteArray const &content) {
        QFile file(pictures.filePath(name));
        return file.open(QIODevice::WriteOnly) && file.write(content) == content.size() && file.flush() &&
               file.setFileTime(date, QFileDevice::FileModificationTime);
    };
    auto const move = [&](QString const &from, QString const &to) {
        Test_Startup::move(pictures.filePath(from), pictures.filePath(to));
    };
    bool cut = false;
    QString wrong;
    run({pictures.filePath("b.png")}, [&](HWND window) {
        auto const expect = [&](QString const &title) {
            if(wrong.isEmpty() && !waitFor([&] { return titleOf(window).startsWith(title); }, 10000))
                wrong = titleOf(window) + " instead of " + title;
        };
        expect(secondFile);
        // The way most programs save. Several times, because the folder is not watched before the title is there.
        for(int i = 0; i < 5 && !waitForTitle(window, "400 x 250", 0); i++) {
            write("new.tmp", small);
            move("new.tmp", "b.png");
            waitForTitle(window, "400 x 250", 2000);
        }
        expect("[ 2/3 ]  b.png  -  400 x 250");
        // Another file that is now before this one
        move("c.png", "0.png");
        expect("[ 3/3 ]  b.png  -  400 x 250");
        // Loaded when there was only the beginning of it, and complete so soon after that the date is still the same
        write("b.png", small.first(20));
        cut = waitFor([&] { return !titleOf(window).contains("400 x 250"); }, 5000);
        write("b.png", small);
        expect("[ 3/3 ]  b.png  -  400 x 250");
        // Flipped and not saved, so it must not be loaded again. Once the file added after that is counted, the change
        // to this one has been dealt with.
        press(window, 'H');
        expect("* [ 3/3 ]  b.png  -  400 x 250");
        write("b.png", large);
        write("z.png", small.leftJustified(large.size(), '\0'));
        expect("* [ 3/4 ]  b.png  -  400 x 250");
        // Not flipped after all. What is there now is the new version, or it would be lost the next time it is saved.
        press(window, 'D');
        expect("[ 3/4 ]  b.png  -  500 x 300");
        // Flipped again, and then under another name
        press(window, 'H');
        move("b.png", "y.png");
        expect("* [ 3/4 ]  y.png  -  500 x 300");
        press(window, 'D');
        // Moved over the next picture, which has been loaded already and has the same date and size. After that,
        // another one is moved over it, the second time while it is flipped.
        move("y.png", "z.png");
        expect("[ 3/3 ]  z.png  -  500 x 300");
        move("0.png", "z.png");
        expect("[ 2/2 ]  z.png  -  300 x 200");
        press(window, 'H');
        move(QStringLiteral("a 日本.png"), "z.png");
        expect("* [ 1/1 ]  z.png");
    });
    QVERIFY2(wrong.isEmpty(), qPrintable(wrong));
    QVERIFY(cut);
}

// Then its changes that have not been saved are gone as well. They came up under that name, in place of the new
// picture.
void Test_Startup::overwritesAChangedFile() {
    bool asked = false;
    QString title;
    run({folder->filePath("pictures/b.png")}, [&](HWND window) {
        if(!waitForTitle(window, secondFile))
            return;
        press(window, 'H');
        if(!waitForTitle(window, "* " + secondFile))
            return;
        press(window, VK_RIGHT);
        if(!waitForTitle(window, "[ 3/3 ]  c.png"))
            return;
        press(window, VK_F2);
        Sleep(500); // until the field has the focus
        press(window, 'B');
        press(window, VK_RETURN);
        asked = answerYes(window, L"File exists");
        waitForTitle(window, "[ 2/2 ]  b.png");
        title = titleOf(window);
    });
    QVERIFY(asked);
    QVERIFY2(title.startsWith("[ 2/2 ]  b.png"), qPrintable(title));
}

void Test_Startup::showsWhatIsLeft_data() {
    QTest::addColumn<QByteArray>("setting");
    QTest::addColumn<QString>("second");
    QTest::addColumn<bool>("nothing");
    QTest::newRow("window resized to fit") << QByteArray("autoResizeWindow=true") << "b.png" << false;
#ifdef USE_MPV
    QTest::newRow("after a video") << QByteArray("autoResizeWindow=false") << "b.mp4" << false;
    QTest::newRow("nothing") << QByteArray("autoResizeWindow=false") << "b.mp4" << true;
#endif
}

// Several files disappear at once, among them the one on screen and the one after it, and that one while it is being
// put on screen. Then the title was right, but the picture was that of the file that is gone.
void Test_Startup::showsWhatIsLeft() {
    QFETCH(QByteArray, setting);
    QFETCH(QString, second);
    QFETCH(bool, nothing);
    QVERIFY(configure("conf/qimgv.ini", setting));
    QDir const pictures(folder->filePath("pictures"));
    if(second != "b.png") {
        // The beginning of a video. There is no player here, so this is all it takes.
        QFile video(pictures.filePath("b.png"));
        QVERIFY(video.open(QIODevice::WriteOnly) && video.write(QByteArray::fromHex("00000018667479706d703432")) > 0);
        QVERIFY(video.rename(pictures.filePath(second)));
    }
    bool noticed = false;
    bool readable = false;
    bool same = false;
    run({pictures.filePath(second)}, [&](HWND window) {
        if(!waitForTitle(window, "[ 2/3 ]  " + second))
            return;
        // Several times, because the folder is not watched before the title is there. The next two come together after
        // that, as there is a pause after each report.
        for(int i = 0; i < 5 && !noticed; i++) {
            QFile::copy(pictures.filePath("c.png"), pictures.filePath(QString("d%1.png").arg(i)));
            noticed = waitFor([&] { return !titleOf(window).contains("/3 ]"); }, 2000);
        }
        press(window, VK_LEFT);
        waitForTitle(window, "]  a 日本.png");
        readable = waitForColor(window, firstColor);
        press(window, VK_RIGHT);
        waitForTitle(window, "]  " + second);
        for(QString const &name : pictures.entryList(nothing ? QStringList() : QStringList{second, "c.png", "d*.png"}))
            remove(pictures.filePath(name));
        if(nothing)
            same = waitFor([&] { return titleOf(window) == "qimgv"; }, 5000) &&
                   !waitForColor(window, Qt::darkBlue, 500) && !waitForColor(window, firstColor, 500);
        else
            same = waitForTitle(window, "[ 1/1 ]  a 日本.png") && waitForColor(window, firstColor);
    });
    QVERIFY(noticed);
    if(!readable)
        QSKIP("Windows does not tell what the window shows");
    QVERIFY(same);
}

// The only file is a track, and another program puts a picture in its place. That one was not opened, because the track
// was still the current file when it was reported, and the window stayed empty.
void Test_Startup::showsWhatComesInstead() {
#ifndef USE_MPV
    QSKIP("tracks are not supported in this build");
#endif
    QString const track = folder->filePath("nothing/1.mp3"), picture = folder->filePath("nothing/2.png");
    QFile file(track);
    QVERIFY(file.open(QIODevice::WriteOnly) && file.write("ID3\3\0\0\0\0\0\0", 10) == 10);
    file.close();
    auto const add = [&] { return QFile::copy(folder->filePath("pictures/b.png"), picture); };
    bool noticed = false;
    bool shown = false;
    run({track}, [&](HWND window) {
        if(!waitForTitle(window, "[ 1/1 ]  1.mp3"))
            return;
        // As above: several times, and then the next two come together.
        for(int i = 0; i < 5 && !noticed; i++) {
            remove(picture);
            add();
            noticed = waitForTitle(window, "[ 1/2 ]  1.mp3", 2000);
        }
        remove(picture);
        waitForTitle(window, "[ 1/1 ]  1.mp3");
        remove(track);
        add();
        shown = waitForTitle(window, "[ 1/1 ]  2.png  -  300 x 200");
    });
    QVERIFY(noticed);
    QVERIFY(shown);
}

// In random mode the way back leads to the files that were there before, and the way on to new ones, whatever comes or
// goes in the meantime. A file that was gone used to leave a gap in the order, where a press did nothing.
void Test_Startup::keepsTheRandomOrder() {
    QVERIFY(configure("conf/qimgv.ini", "[Controls]\nshortcuts=\"toggleShuffle=S\", \"nextImage=N\", \"prevImage=P\""));
    QDir const pictures(folder->filePath("pictures"));
    for(char const *name : {"1.png", "2.png", "3.png", "4.png", "5.png", "6.png"})
        QVERIFY(QFile::copy(pictures.filePath("b.png"), pictures.filePath(name)));
    QString wrong;
    run({pictures.filePath("b.png")}, [&](HWND window) {
        // Empty while it is being loaded, as the title has no size yet.
        auto const shown = [&] {
            QString const title = titleOf(window);
            return title.contains("  -  300 x 200") ? title.section("]  ", 1).section("  -", 0, 0) : QString();
        };
        auto const press = [&](UINT key) {
            QString const before = shown();
            QString after;
            auto const isAnother = [&] {
                after = shown();
                return !after.isEmpty() && after != before;
            };
            Test_Startup::press(window, key);
            if(!waitFor(isAnother, 5000) && wrong.isEmpty())
                wrong = "nothing happened at " + titleOf(window);
            return after;
        };
        int count = 9;
        auto const countIs = [&](int number) { return waitForTitle(window, QString("/%1 ]").arg(number), 5000); };
        if(!countIs(count)) {
            wrong = titleOf(window);
            return;
        }
        Test_Startup::press(window, 'S');
        Sleep(1000); // until the folder is watched
        // Before the one it began with there are others as well.
        QStringList back = {shown()};
        while(back.size() < count && wrong.isEmpty())
            back << press('P');
        if(back.removeDuplicates() && wrong.isEmpty())
            wrong = "only these came up: " + back.join(", ");
        for(int i = 0; i < 4 && wrong.isEmpty(); i++) {
            QString const first = shown(), second = press('N');
            QStringList others = pictures.entryList(QDir::Files);
            others.removeIf([&](QString const &name) { return name == first || name == second; });
            remove(pictures.filePath(others.at(i % others.size())));
            if(!countIs(--count))
                wrong = "not noticed: " + titleOf(window);
            else if(press('P') != first || press('N') != second)
                wrong = QString("%1 instead of %2 or %3").arg(shown(), first, second);
        }
        QFile::copy(pictures.filePath(shown()), pictures.filePath("new.png"));
        if(!countIs(++count) && wrong.isEmpty())
            wrong = "not noticed: " + titleOf(window);
        bool found = false;
        for(int i = 0; i < 3 * count && !found && wrong.isEmpty(); i++)
            found = press('N') == "new.png";
        if(!found && wrong.isEmpty())
            wrong = "the new one did not come up";
    });
    QVERIFY2(wrong.isEmpty(), qPrintable(wrong));
}

// The window goes by the size of the picture, but not by that of one which is behind the folder view.
void Test_Startup::keepsTheSize() {
    QVERIFY(configure("conf/qimgv.ini", "autoResizeWindow=true"));
    QString const file = folder->filePath("pictures/b.png");
    QRect before, after, shown;
    run({file}, [&](HWND window) {
        auto const size = [&] {
            RECT area{};
            GetClientRect(window, &area);
            return QRect(0, 0, area.right, area.bottom);
        };
        if(!waitForTitle(window, secondFile))
            return;
        press(window, VK_RETURN);
        if(!waitForTitle(window, "Folder view"))
            return;
        Sleep(1000); // until the folder is watched
        before = size();
        QImage(700, 400, QImage::Format_RGB32).save(file);
        Sleep(2500); // enough to notice it
        after = size();
        // Opened again, it counts.
        press(window, VK_RETURN);
        waitForTitle(window, "[ 2/3 ]  b.png  -  700 x 400");
        waitFor([&] { return size() != before; }, 2000);
        shown = size();
    });
    QVERIFY(!before.isEmpty());
    QCOMPARE(after, before);
    QVERIFY(shown != before);
}

// In the folder view it is for the user alone to change. There the last opened file is not the one that is selected,
// so it must not take over when another program does something with it, nor must a file that is the first one, unless
// nothing is selected.
void Test_Startup::keepsTheSelection() {
    QDir const pictures(folder->filePath("pictures"));
    bool selected = false;
    run({pictures.filePath("b.png")}, [&](HWND window) {
        if(!waitForTitle(window, secondFile))
            return;
        press(window, VK_RETURN);
        if(!waitForTitle(window, "Folder view"))
            return;
        press(window, VK_RIGHT);
        Sleep(500);
        move(pictures.filePath("b.png"), pictures.filePath("a 日本.png"));
        Sleep(2500); // enough to notice it
        press(window, VK_RETURN);
        selected = waitForTitle(window, "[ 2/2 ]  c.png");
    });
    QVERIFY(selected);

    QDir const nothing(folder->filePath("nothing"));
    auto const addFirstFile = [&](QString const &opened) {
        selected = false;
        run({nothing.path()}, [&](HWND window) {
            Sleep(1000);
            QFile::copy(pictures.filePath("c.png"), nothing.filePath("2.png"));
            Sleep(2500);
            // Pressed too soon, it would do nothing.
            for(int i = 0; i < 10 && !selected; i++) {
                press(window, VK_RETURN);
                selected = waitForTitle(window, "[ 1/1 ]  " + opened, 1000);
            }
        });
    };
    addFirstFile("2.png");
    QVERIFY(selected);
    // Now into the folder, which is selected from the start, and once more to open the picture in there
    QVERIFY(nothing.mkdir("folder") && QFile::rename(nothing.filePath("2.png"), nothing.filePath("folder/1.png")));
    addFirstFile("1.png");
    QVERIFY(selected);
}

// Another program renames the file where a range begins, while Shift is still held. The file still belongs to it.
void Test_Startup::keepsTheRange() {
    QDir const pictures(folder->filePath("pictures"));
    QDateTime const start = QDateTime::currentDateTime();
    auto const allAreFlipped = [&] {
        QFileInfoList const files = pictures.entryInfoList(QDir::Files);
        return std::ranges::all_of(files, [&](QFileInfo const &file) { return file.lastModified() > start; });
    };
    bool flipped = false;
    run({pictures.path()}, [&](HWND window) {
        Sleep(1000); // until it is listed
        holdShift(window, true);
        press(window, VK_RIGHT);
        Sleep(200);
        move(pictures.filePath(QStringLiteral("a 日本.png")), pictures.filePath("a2.png"));
        Sleep(2500); // enough to notice it
        press(window, VK_RIGHT);
        holdShift(window, false);
        press(window, 'H');
        flipped = answerYes(window, L"Flip horizontal") && waitFor(allAreFlipped, 5000);
    });
    QVERIFY(flipped);
}

// Another program removes the selected file while the question is there. The one selected after that was changed.
void Test_Startup::changesWhatWasAskedAbout() {
    QDir const pictures(folder->filePath("pictures"));
    QDateTime const date = QFileInfo(pictures.filePath("c.png")).lastModified();
    bool answered = false;
    run({pictures.path()}, [&](HWND window) {
        Sleep(1000); // until it is listed
        press(window, VK_RIGHT);
        press(window, 'H');
        answered = answerYes(window, L"Flip horizontal", [&] {
            remove(pictures.filePath("b.png"));
            Sleep(2500); // enough to notice it
        });
        Sleep(500);
    });
    QVERIFY(answered);
    QCOMPARE(QFileInfo(pictures.filePath("c.png")).lastModified(), date);
}

void Test_Startup::showsASlideshow_data() {
    QTest::addColumn<QString>("second");
    QTest::addColumn<QByteArray>("setting");
    QTest::newRow("pictures") << "b.png" << QByteArray();
#ifdef USE_MPV
    QTest::newRow("video") << "b.mp4" << QByteArray();
    QTest::newRow("broken video") << "broken.mp4" << QByteArray();
    QTest::newRow("unreadable file") << "b.mka" << QByteArray("videoPlayback=false\n");
#endif
}

// It may start in the folder view, with no file open. It used to run then without saying so, and the key for it did not
// end it. It has to go on after everything, but with time to see what there is.
void Test_Startup::showsASlideshow() {
    QFETCH(QString, second);
    QFETCH(QByteArray, setting);
    QVERIFY(configure("conf/qimgv.ini", setting + "slideshowInterval=1000\nloopSlideshow=true\n"
                                                  "[Controls]\nshortcuts=\"toggleSlideshow=S\""));
#ifdef USE_MPV
    QVERIFY(QDir(folder->path()).mkdir("plugins"));
    QVERIFY(QFile::copy(QIMGV_TEST_PLAYER, folder->filePath("plugins/player_mpv.dll")));
    if(second != "b.png")
        QVERIFY(replaceSecond(second));
    if(second == "broken.mp4")
        QVERIFY(QFile::resize(folder->filePath("pictures/broken.mp4"), 0));
#endif
    QString const first = QStringLiteral("a 日本.png");
    QString wrong;
    run({folder->filePath("pictures")}, [&](HWND window) {
        Sleep(1000); // until it is listed
        press(window, 'S');
        QString before = "?"; // in no title
        for(QString const &name : {first, second, QStringLiteral("c.png"), first}) {
            // Whatever is next has to be this one. If it was left out, it would still come up in the round after.
            waitFor([&] { return titleOf(window).endsWith("[slideshow]") && !titleOf(window).contains(before); }, 5000);
            Sleep(300);
            QString const title = titleOf(window);
            if(!title.contains("]  " + name) || !title.endsWith("[slideshow]")) {
                wrong = title + " instead of " + name;
                return;
            }
            before = name;
        }
        press(window, 'S');
        if(!waitFor([&] { return !titleOf(window).contains("[slideshow]"); }, 5000))
            wrong = "did not end";
        QString const last = titleOf(window);
        Sleep(1500);
        if(titleOf(window) != last)
            wrong = "went on after the end";
    });
    QVERIFY2(wrong.isEmpty(), qPrintable(wrong));
}

// Deleting the file on screen during a slideshow. The time of a picture used to run on and cut off the video after it,
// or even left it out: with a window that takes the size of each file, events are processed before the file is shown.
// And after a video nothing moved on any more.
void Test_Startup::goesOnAfterADeletion() {
#ifndef USE_MPV
    QSKIP("videos cannot be shown in this build");
#else
    QVERIFY(configure("conf/qimgv.ini", "slideshowInterval=1000\nconfirmDelete=false\nautoResizeWindow=true\n"
                                        "[Controls]\nshortcuts=\"toggleSlideshow=S\", \"removeFile=D\""));
    QVERIFY(QDir(folder->path()).mkdir("plugins"));
    QVERIFY(QFile::copy(QIMGV_TEST_PLAYER, folder->filePath("plugins/player_mpv.dll")));
    QVERIFY(QFile::copy(folder->filePath("pictures/b.png"), folder->filePath("pictures/d.png")));
    QVERIFY(replaceSecond("b.mp4"));
    QString const picture = folder->filePath(QStringLiteral("pictures/a 日本.png"));
    QString video;
    bool wentOn = false;
    run({picture}, [&](HWND window) {
        waitForTitle(window, "[ 1/4 ]");
        press(window, 'S');
        waitForTitle(window, "[slideshow]");
        press(window, 'D');
        QDeadlineTimer const limit(10000);
        while(QFile::exists(picture) && !limit.hasExpired()) {}
        suspend(window, 1200); // while it loads the video
        if(!waitForTitle(window, "[ 1/3 ]  b.mp4  -"))
            return;
        Sleep(600);
        video = titleOf(window);
        press(window, 'D');
        wentOn = waitForTitle(window, "[ 1/2 ]  c.png  -") && waitForTitle(window, "[ 2/2 ]  d.png  -", 3000);
    });
    QVERIFY2(video.contains("b.mp4"), qPrintable(video));
    QVERIFY(wentOn);
#endif
}

// A video that is still being copied when its turn comes gets the time of a picture, as it cannot be played yet. Once
// it is complete, that must not cut it off.
void Test_Startup::showsACompletedVideo() {
#ifndef USE_MPV
    QSKIP("videos cannot be shown in this build");
#else
    QVERIFY(configure("conf/qimgv.ini", "slideshowInterval=2000\n[Controls]\nshortcuts=\"toggleSlideshow=S\""));
    QVERIFY(QDir(folder->path()).mkdir("plugins"));
    QVERIFY(QFile::copy(QIMGV_TEST_PLAYER, folder->filePath("plugins/player_mpv.dll")));
    QVERIFY(replaceSecond("b.mp4"));
    QString const video = folder->filePath("pictures/b.mp4");
    QVERIFY(QFile::resize(video, 0));
    qint64 duration = 0;
    run({folder->filePath(QStringLiteral("pictures/a 日本.png"))}, [&](HWND window) {
        waitForTitle(window, firstFile);
        press(window, 'S');
        waitForTitle(window, "[ 2/3 ]  b.mp4");
        Sleep(500);
        QElapsedTimer timer;
        timer.start();
        if(QFile::resize(video, 1000) && waitForTitle(window, "[ 3/3 ]  c.png"))
            duration = timer.elapsed();
    });
    QVERIFY2(duration >= 2000, qPrintable(QString::number(duration)));
#endif
}

// The player cannot tell a transparent video from another one. It has to hear about it, and that the next one is not.
void Test_Startup::tellsThePlayerAboutAlpha() {
#ifndef USE_MPV
    QSKIP("videos cannot be shown in this build");
#else
    QVERIFY(QDir(folder->path()).mkdir("plugins"));
    QVERIFY(QFile::copy(QIMGV_TEST_PLAYER, folder->filePath("plugins/player_mpv.dll")));
    QVERIFY(QFile::copy(QIMGV_TEST_DATA_DIR "/alpha/vp9-alpha.webm", folder->filePath("pictures/d.webm")));
    QVERIFY(replaceSecond("e.mp4"));
    QFile shown(folder->filePath("shown.txt"));
    run({folder->filePath("pictures/d.webm")}, [&](HWND window) {
        waitForTitle(window, "[ 3/4 ]  d.webm");
        press(window, VK_RIGHT);
        waitForTitle(window, "[ 4/4 ]  e.mp4");
        waitFor([&] { return shown.size() > 10; }, 5000);
    });
    QVERIFY(shown.open(QIODevice::ReadOnly));
    QCOMPARE(shown.readAll(), QByteArray("d.webm 2\ne.mp4 0\n"));
#endif
}

// The folder of a file is listed once the file is on screen. For one that cannot be read that never happened, and there
// was no way on from it.
void Test_Startup::goesOnAfterAnUnreadableFile() {
#ifndef USE_MPV
    QSKIP("every file can be read in this build");
#else
    QVERIFY(configure("conf/qimgv.ini", "videoPlayback=false"));
    QVERIFY(replaceSecond("b.mka"));
    bool wentOn = false;
    run({folder->filePath("pictures/b.mka")}, [&](HWND window) {
        if(!waitForTitle(window, "[ 2/3 ]  b.mka"))
            return;
        press(window, VK_RIGHT);
        wentOn = waitForTitle(window, "[ 3/3 ]  c.png");
    });
    QVERIFY(wentOn);
#endif
}

// A picture stays in memory until its folder is listed, for when it is the one to be shown. If one from another folder
// cannot be read, it is still that of the file before, which may have changed by the time it is opened again.
void Test_Startup::keepsNothingOutdated() {
#ifndef USE_MPV
    QSKIP("every file can be read in this build");
#else
    QVERIFY(configure("conf/qimgv.ini", "videoPlayback=false\n[Controls]\nshortcuts=\"open=O\""));
    QVERIFY(QFile::copy(QIMGV_TEST_DATA_DIR "/audio/video-misnamed.mka", folder->filePath("nothing/z.mka")));
    QImage picture(200, 100, QImage::Format_RGB32);
    picture.fill(firstColor);
    QVERIFY(picture.save(folder->filePath("new.png")));
    bool isNew = false;
    auto const restore = keepDialogSettings();
    run({folder->filePath("pictures/b.png")}, [&](HWND window) {
        isNew = waitForTitle(window, secondFile) && openFile(window, "../nothing/z.mka") &&
                waitForTitle(window, "[ 1/1 ]  z.mka") &&
                move(folder->filePath("new.png"), folder->filePath("pictures/b.png")) &&
                openFile(window, "../pictures/b.png") && waitForTitle(window, "[ 2/3 ]  b.png  -  200 x 100");
    });
    QVERIFY(isNew);
#endif
}

void Test_Startup::ignoresWhatItCannotOpen_data() {
    QTest::addColumn<QString>("name");
    QTest::newRow("text file") << "readme.txt";
    // Qt can open it, Windows and the rest of qimgv cannot.
    QTest::newRow("path longer than 260 characters") << QString(240, 'x') + ".png";
}

// From another folder. That folder used to come up with the next picture that was shown.
void Test_Startup::ignoresWhatItCannotOpen() {
    QFETCH(QString, name);
    QVERIFY(configure("conf/qimgv.ini", "[Controls]\nshortcuts=\"open=O\", \"nextImage=N\""));
    QFile file(folder->filePath("nothing/" + name));
    QVERIFY(file.open(QIODevice::WriteOnly) && file.write("text") > 0);
    file.close();
    bool stayed = false;
    auto const restore = keepDialogSettings();
    run({folder->filePath(QStringLiteral("pictures/a 日本.png"))}, [&](HWND window) {
        if(!waitForTitle(window, firstFile) || !openFile(window, "../nothing/" + name))
            return;
        press(window, 'N');
        if(!waitForTitle(window, secondFile))
            return;
        Sleep(500); // enough to list a folder
        stayed = titleOf(window).contains(secondFile);
    });
    QVERIFY(stayed);
}

QTEST_GUILESS_MAIN(Test_Startup)
#include "test_startup.moc"
