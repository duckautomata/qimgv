// The launcher is all that is between a double click and the application, so whatever it is given has to arrive
// there and whatever it finds next to itself must not stop it. This runs the real one in a folder of its own,
// with launcher_app.cpp in place of the application.
#include <QtTest>
#include <QProcess>
#include <QTemporaryDir>

#include <windows.h>
#include <winioctl.h>

namespace {

// Notices when somebody opens a file. Windows tells whoever has an oplock on it, and has the other one wait until
// they have closed it, as the destructor does here.
class OpenWatch {
public:
    explicit OpenWatch(QString const &path) {
        request.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        file = CreateFileW(path.toStdWString().c_str(), GENERIC_READ,
                           FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                           FILE_FLAG_OVERLAPPED, nullptr);
        // There is none to have while the file is open anywhere else, and a virus scanner may be looking at it.
        for(int i = 0; i < 500 && !active; i++) {
            if(i > 0)
                QTest::qSleep(10);
            active = !DeviceIoControl(file, FSCTL_REQUEST_BATCH_OPLOCK, nullptr, 0, nullptr, 0, nullptr, &request) &&
                     GetLastError() == ERROR_IO_PENDING;
        }
    }
    ~OpenWatch() {
        CloseHandle(file);
        CloseHandle(request.hEvent);
    }
    Q_DISABLE_COPY_MOVE(OpenWatch)

    bool active = false;
    bool opened() const { return WaitForSingleObject(request.hEvent, 10000) == WAIT_OBJECT_0; }

private:
    HANDLE file;
    OVERLAPPED request{};
};

} // namespace

class Test_Launcher : public QObject {
    Q_OBJECT

private slots:
    void init();
    void passesArguments_data();
    void passesArguments();
    void survivesAnyPreloadList_data();
    void survivesAnyPreloadList();
    void checksEveryListedFile_data();
    void checksEveryListedFile();

private:
    std::unique_ptr<QTemporaryDir> folder;

    QStringList run(QStringList const &arguments);
    bool writePreloadList(QByteArray const &list);
};

void Test_Launcher::init() {
    // Not plain ASCII, as a user's name can be part of the path.
    folder = std::make_unique<QTemporaryDir>(QDir::tempPath() + QStringLiteral("/qimgv Ünï 日本 XXXXXX"));
    QVERIFY(folder->isValid());
    QVERIFY(QFile::copy(QIMGV_TEST_LAUNCHER, folder->filePath("qimgv.exe")));
    QVERIFY(QFile::copy(QIMGV_TEST_LAUNCHER_APP, folder->filePath("qimgv.dll")));
}

// What the application reported, line by line. Fails the test if it did not end the way it meant to.
QStringList Test_Launcher::run(QStringList const &arguments) {
    QProcess process;
    process.start(folder->filePath("qimgv.exe"), arguments);
    if(!process.waitForFinished(20000)) {
        QTest::qFail("the launcher did not finish", __FILE__, __LINE__);
        return {};
    }
    QTest::qCompare(process.exitStatus(), QProcess::NormalExit, "exit status", "normal", __FILE__, __LINE__);
    QTest::qCompare(process.exitCode(), 42, "exit code", "42", __FILE__, __LINE__);
    QFile report(folder->filePath("report.txt"));
    if(!report.open(QIODevice::ReadOnly)) {
        QTest::qFail("the application was not started", __FILE__, __LINE__);
        return {};
    }
    return QString::fromUtf8(report.readAll()).split('\n', Qt::SkipEmptyParts);
}

bool Test_Launcher::writePreloadList(QByteArray const &list) {
    QFile file(folder->filePath("preload.txt"));
    return file.open(QIODevice::WriteOnly) && file.write(list) == list.size();
}

void Test_Launcher::passesArguments_data() {
    QTest::addColumn<QStringList>("arguments");
    QTest::newRow("none") << QStringList();
    QTest::newRow("a file") << QStringList{"C:\\Pictures\\a b.png"};
    QTest::newRow("options") << QStringList{"--gen-thumbs", "C:\\Pictures\\", "--gen-thumbs-size=100"};
    QTest::newRow("quotes and backslashes") << QStringList{"a\"b", "c\\\"d", "e f\\", "\\\\server\\share\\g h.jpg"};
    // The launcher's own arguments are in the code page of the PC, which has no letters for these.
    QTest::newRow("any language") << QStringList{QStringLiteral("C:\\Картинки\\фото.png"),
                                                 QStringLiteral("写真 一.jpg"), QStringLiteral("😀.webp")};
    QTest::newRow("wildcards") << QStringList{"*.dll", "?imgv.exe"};
}

void Test_Launcher::passesArguments() {
    QFETCH(QStringList, arguments);
    QStringList expected;
    for(QString const &argument : std::as_const(arguments))
        expected << "argument " + argument;
    expected << "exit handler";
    QCOMPARE(run(arguments), expected);
}

void Test_Launcher::survivesAnyPreloadList_data() {
    QTest::addColumn<QByteArray>("list");
    QTest::newRow("empty") << QByteArray("");
    QTest::newRow("unix line ends") << QByteArray("# comment\nqimgv.dll\n\nqimgv.exe\n");
    QTest::newRow("windows line ends") << QByteArray("# comment\r\nqimgv.dll\r\n\r\nqimgv.exe\r\n");
    QTest::newRow("no line end") << QByteArray("qimgv.dll");
    QTest::newRow("missing files") << QByteArray("gone.dll\nno/such/folder/a.dll\nqimgv.dll\n\ngone too.dll\n");
    QTest::newRow("not a dll") << QByteArray("preload.txt\n.\n..\nC:\\\n?*|<>\nqimgv.dll\n");
    QTest::newRow("more files than it keeps") << QByteArray("qimgv.dll\n").repeated(5000);
    QTest::newRow("a line longer than a path") << QByteArray("qimgv.dll\n" + QByteArray(3000, 'x') + "\nqimgv.dll\n");
    QTest::newRow("binary") << QByteArray("\xff\xfe\x00q\x00\x01\x80\n\x00\n\xc3\x28", 12);
}

void Test_Launcher::survivesAnyPreloadList() {
    QFETCH(QByteArray, list);
    QVERIFY(writePreloadList(list));
    QCOMPARE(run({"a.png"}), (QStringList{"argument a.png", "exit handler"}));
}

void Test_Launcher::checksEveryListedFile_data() {
    QTest::addColumn<QString>("prefix");
    QTest::newRow("usual path") << QString();
    // Another program may start it like this, and then Windows takes no forward slashes, as the list has them.
    QTest::newRow("extended path") << QStringLiteral("\\\\?\\");
}

// All it is for: having the virus scanner look at each of them early. But it must let go of them again, or they
// could not be replaced as long as qimgv runs.
void Test_Launcher::checksEveryListedFile() {
    QFETCH(QString, prefix);
    QVERIFY(QDir(folder->path()).mkdir("plugins"));
    QStringList const paths = {folder->filePath("first.dll"), folder->filePath("plugins/later.dll")};
    for(QString const &path : paths)
        QVERIFY(QFile::copy(QIMGV_TEST_LAUNCHER_APP, path));
    QVERIFY(writePreloadList("first.dll\n\nplugins/later.dll\n"));

    QProcess process;
    {
        OpenWatch const first(paths[0]);
        OpenWatch const later(paths[1]);
        QVERIFY(first.active && later.active);
        process.start(prefix + QDir::toNativeSeparators(folder->filePath("qimgv.exe")), {"--wait"});
        QVERIFY(first.opened());
        QVERIFY(later.opened());
    }
    QTRY_VERIFY(QFileInfo(folder->filePath("report.txt")).size() > 0);
    for(QString const &path : paths)
        QTRY_VERIFY2(QFile(path).open(QIODevice::ReadWrite), qPrintable(path));
    QCOMPARE(process.state(), QProcess::Running);
    process.closeWriteChannel();
    QVERIFY(process.waitForFinished());
    QCOMPARE(process.exitCode(), 42);
}

QTEST_GUILESS_MAIN(Test_Launcher)
#include "test_launcher.moc"
