// The folder watcher, the way the application uses it: one DirectoryManager for the whole session, taken from folder to
// folder. What other programs do to the files of the folder on screen has to reach its listing, in the first folder of
// a session as in every later one, and nothing may reach it from a folder that was left.
//
// On Windows a change is reported at once and the next ones a second later, hence the waiting in here.
#include <QtTest>
#include <QDir>
#include <QFile>
#include <QLoggingCategory>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QThread>

#include <atomic>
#include <filesystem>
#include <functional>
#include <memory>
#include <utility>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

#include "components/directorymanager/directorymanager.h"
#include "settings.h"
#include "utils/stuff.h"

class Test_DirectoryWatcher : public QObject {
    Q_OBJECT

private slots:
    void initTestCase();
    void init();
    void cleanup();
    void noticesChangesInEveryFolder();
    void ignoresTheFolderLeftBehind();
    void keepsFilesThatAreReplaced();
    void followsFilesThatAreRenumbered();
    void followsAChangeOfCase();
    void keepsUpWithSubfolders();
    void leavesHiddenFilesOut();
    void listsWhatWasMissed();
    void listsNetworkFolders();
    void waitsForTheViews();
    void staysWithTheLastFolder();
    void survivesOddNames();
    void survivesFilesThatVanish();
    void survivesTheEndOfTheFolder();
    void endsAtAnyTime();

private:
    std::unique_ptr<DirectoryManager> dm;
    QStringList reports; // what dm has said about its files, e.g. "added C:/folder/file.png"

    // The content does not matter, only the name does.
    static bool write(QString const &path, QByteArray const &content = "x") {
        QFile file(path);
        return file.open(QIODevice::WriteOnly) && file.write(content) == content.size();
    }

    // The way programs do it, which replaces a file that has the new name already. QFile::rename() refuses to, and
    // where the system has no such thing, it makes a link and deletes the old name instead.
    static bool move(QString const &from, QString const &to) {
        std::error_code error;
        std::filesystem::rename(toStdString(from), toStdString(to), error);
        return !error;
    }

    bool open(QString const &path) {
        QSignalSpy loaded(dm.get(), &DirectoryManager::loaded);
        return dm->setDirectory(path) && loaded.wait(10000);
    }

    // Watching begins a moment after the listing is there, so a file that is added too early has to be added again. On
    // Windows, what happens right after this is reported a second later, and all at once.
    bool isWatched(QString const &folder) {
        QString const path = QDir(folder).filePath("added.png");
        QTest::qWait(20);
        for(int i = 0; i < 10; i++) {
            if(!write(path))
                return false;
            if(QTest::qWaitFor([&] { return reports.contains("added " + path); }, 1500))
                return true;
            QFile::remove(path);
        }
        return false;
    }

    static QStringList entries(DirectoryManager const &manager) {
        QStringList list = manager.fileList();
        for(int i = 0; i < int(manager.dirCount()); i++)
            list << manager.dirPathAt(i);
        return list;
    }

    // Whether dm lists what it would list if the folder was opened now.
    bool isUpToDate() const {
        DirectoryManager fresh;
        return fresh.setDirectoryBlocking(dm->directoryPath()) && entries(*dm) == entries(fresh);
    }

    static int openHandles() {
#ifdef Q_OS_WIN
        DWORD count = 0;
        GetProcessHandleCount(GetCurrentProcess(), &count);
        return static_cast<int>(count);
#else
        return static_cast<int>(
            QDir("/proc/self/fd").entryList(QDir::NoDotAndDotDot | QDir::AllEntries | QDir::System).size());
#endif
    }
};

void Test_DirectoryWatcher::initTestCase() {
#if !defined(Q_OS_WIN) && !defined(Q_OS_LINUX) && !defined(Q_OS_FREEBSD)
    QSKIP("Folders are not watched on this system, see DummyWatcher");
#endif
    QStandardPaths::setTestModeEnabled(true);
    QCoreApplication::setOrganizationName("qimgv-test");
    QCoreApplication::setApplicationName("qimgv-test");
    settings = Settings::getInstance();
}

void Test_DirectoryWatcher::init() {
    reports.clear();
    dm = std::make_unique<DirectoryManager>();
    connect(dm.get(), &DirectoryManager::fileAdded, this, [this](QString const &path) { reports << "added " + path; });
    connect(dm.get(), &DirectoryManager::fileRemoved, this,
            [this](QString const &path) { reports << "removed " + path; });
    connect(dm.get(), &DirectoryManager::fileModified, this,
            [this](QString const &path) { reports << "modified " + path; });
    connect(dm.get(), &DirectoryManager::fileRenamed, this,
            [this](QString const &from, int, QString const &to, int, bool over) {
                reports << "renamed " + from + (over ? " over " : " to ") + to;
            });
}

void Test_DirectoryWatcher::cleanup() {
    dm.reset();
}

void Test_DirectoryWatcher::noticesChangesInEveryFolder() {
    QTemporaryDir folders[3];
    for(QTemporaryDir const &folder : folders) {
        for(char const *name : {"edited.png", "deleted.png", "old name.png"})
            QVERIFY(write(folder.filePath(name)));
        // One of them the way a drive is opened: "E:/" ends with a slash, the path of a folder does not.
        QVERIFY(open(&folder == &folders[1] ? folder.path() + '/' : folder.path()));
        QVERIFY2(isWatched(folder.path()), "a new file was not noticed");

        QVERIFY(write(folder.filePath("edited.png"), "something else"));
        QVERIFY(QFile::remove(folder.filePath("deleted.png")));
        QVERIFY(move(folder.filePath("old name.png"), folder.filePath("new name.png")));
        QTRY_VERIFY(reports.contains("modified " + folder.filePath("edited.png")));
        QTRY_VERIFY(reports.contains("removed " + folder.filePath("deleted.png")));
        QTRY_VERIFY(
            reports.contains("renamed " + folder.filePath("old name.png") + " to " + folder.filePath("new name.png")));
        QVERIFY(isUpToDate());
    }
}

// The same names in both folders, so that a change in the one could be taken for a change in the other.
void Test_DirectoryWatcher::ignoresTheFolderLeftBehind() {
    QTemporaryDir left, shown;
    for(QTemporaryDir const &folder : {std::cref(left), std::cref(shown)})
        for(char const *name : {"a.png", "b.png"})
            QVERIFY(write(folder.filePath(name)));
    QVERIFY(open(left.path()));
    QVERIFY(isWatched(left.path()));

    // Noticed while the folder is still open, but not delivered: that takes the event loop, which stands still here.
    QVERIFY(QFile::remove(left.filePath("a.png")));
    QVERIFY(write(left.filePath("c.png")));
    QTest::qSleep(1500);
    reports.clear();
    QVERIFY(open(shown.path()));
    // And after it was left.
    QVERIFY(QFile::remove(left.filePath("b.png")));
    QVERIFY(write(left.filePath("d.png")));
    QVERIFY(isWatched(shown.path()));
    QTest::qWait(1500);

    for(QString const &report : std::as_const(reports))
        QVERIFY2(report.contains(shown.filePath("added.png")), qPrintable(report));
    QVERIFY(dm->containsFile(shown.filePath("a.png")));
    QVERIFY(dm->containsFile(shown.filePath("b.png")));

    // Left in the middle of a report: the first one about these two files leads back to the other folder.
    bool back = false;
    auto const goBack = [&] {
        if(!std::exchange(back, true))
            QVERIFY(dm->setDirectory(left.path()));
    };
    connect(dm.get(), &DirectoryManager::fileModified, this, goBack);
    connect(dm.get(), &DirectoryManager::fileRenamed, this, goBack);
    QVERIFY(write(shown.filePath("new.tmp"), "something else"));
    QVERIFY(move(shown.filePath("a.png"), shown.filePath("old.png")));
    QVERIFY(move(shown.filePath("new.tmp"), shown.filePath("a.png")));
    QTRY_VERIFY(back);
    QTRY_VERIFY(isUpToDate());
}

// Most programs save by putting a new file in the place of the old one, each in its own way, and the old one is
// reported as removed or renamed. Who looks at it must not end up at the next file, only to delete that one by mistake.
void Test_DirectoryWatcher::keepsFilesThatAreReplaced() {
    QTemporaryDir folder;
    auto const path = [&](QString const &name) { return folder.filePath(name); };
    QStringList const names = {"deleted.png", "moved over.png", "put aside.png", "put aside and written again.png"};
    for(QString const &name : names)
        QVERIFY(write(path(name)));
    QVERIFY(open(folder.path()));
    QVERIFY(isWatched(folder.path()));
    QTest::qWait(2500); // until the next change is reported at once

    reports.clear();
    QVERIFY(QFile::remove(path("deleted.png")));
    QTest::qWait(10);
    QVERIFY(write(path("deleted.png"), "a new one"));

    QVERIFY(write(path("new.tmp"), "another"));
    QVERIFY(move(path("new.tmp"), path("moved over.png")));
    QVERIFY(write(path("new.tmp"), "something else"));
    QVERIFY(move(path("put aside.png"), path("put aside, old.png")));
    QVERIFY(move(path("new.tmp"), path("put aside.png")));
    QVERIFY(move(path("put aside and written again.png"), path("backup.tmp")));
    QVERIFY(write(path("put aside and written again.png"), "and the last one"));

    for(QString const &name : names)
        QTRY_VERIFY2(reports.contains("modified " + path(name)), qPrintable(name));
    QTRY_VERIFY(isUpToDate());
    for(QString const &name : names) {
        QVERIFY2(!reports.contains("removed " + path(name)), qPrintable(name));
        QVERIFY2(reports.filter("renamed " + path(name)).isEmpty(), qPrintable(name));
    }
}

// By the time it is reported, the old name of most of them is in use again. Who looks at one goes along all the same,
// and who looks at one that another is moved over stays there.
void Test_DirectoryWatcher::followsFilesThatAreRenumbered() {
    QTemporaryDir folder;
    QByteArray content;
    for(char const *name : {"1.png", "2.png", "3.png", "a.png", "b.png", "c.png", "file.png"})
        QVERIFY(write(folder.filePath(name), content += 'x'));
    QVERIFY(QDir(folder.path()).mkdir("folder"));
    QVERIFY(open(folder.path()));
    QVERIFY(isWatched(folder.path()));
    QTest::qWait(2500); // until the next change is reported at once

    reports.clear();
    QVERIFY(write(folder.filePath("file.png"), "something else"));
    for(auto const &[from, to] : {std::pair("3.png", "4.png"), std::pair("2.png", "3.png"), std::pair("1.png", "2.png"),
                                  std::pair("b.png", "a.png"), std::pair("c.png", "b.png"),
                                  std::pair("file.png", "renamed.png"), std::pair("folder", "file.png")})
        QVERIFY(move(folder.filePath(from), folder.filePath(to)));
    QTRY_VERIFY(isUpToDate());
    QVERIFY(!reports.contains("modified " + folder.filePath("file.png"))); // which has another name by then
    reports.removeIf([](QString const &report) { return report.startsWith("modified "); });
    auto const renamed = [&](QString const &from, QString const &how, QString const &to) {
        return "renamed " + folder.filePath(from) + how + folder.filePath(to);
    };
    QCOMPARE(reports, QStringList({renamed("3.png", " to ", "4.png"), renamed("2.png", " to ", "3.png"),
                                   renamed("1.png", " to ", "2.png"), renamed("b.png", " over ", "a.png"),
                                   renamed("c.png", " to ", "b.png"), renamed("file.png", " to ", "renamed.png")}));
}

// On Windows "a.png" is there, too, when the file is called "A.PNG". In the list it has to be one file, under the name
// it has now.
void Test_DirectoryWatcher::followsAChangeOfCase() {
    QTemporaryDir folder;
    for(char const *name : {"a.png", "b.png", "c.png", "d.png", "other.png"})
        QVERIFY(write(folder.filePath(name)));
    QVERIFY(QDir(folder.path()).mkdir("folder"));
    QVERIFY(open(folder.path()));
    QVERIFY(isWatched(folder.path()));

    QVERIFY(move(folder.filePath("a.png"), folder.filePath("A.PNG")));
    QVERIFY(move(folder.filePath("b.png"), folder.filePath("b.tmp")));
    QVERIFY(move(folder.filePath("b.tmp"), folder.filePath("B.PNG")));
    QVERIFY(QFile::remove(folder.filePath("c.png")));
    QVERIFY(write(folder.filePath("C.PNG")));
    QVERIFY(move(folder.filePath("folder"), folder.filePath("tmp")));
    QVERIFY(move(folder.filePath("tmp"), folder.filePath("FOLDER")));
    // The user renames a file to one that is there already, see FileOperations::rename(). The list has it at once.
    QVERIFY(move(folder.filePath("d.png"), folder.filePath("D.PNG_backup")));
    QVERIFY(move(folder.filePath("other.png"), folder.filePath("D.PNG")));
    QVERIFY(QFile::remove(folder.filePath("D.PNG_backup")));
    dm->renameFileEntry(folder.filePath("other.png"), "D.PNG");
    QTRY_VERIFY(reports.contains("renamed " + folder.filePath("a.png") + " to " + folder.filePath("A.PNG")));
    QTRY_VERIFY(isUpToDate());

#ifdef Q_OS_UNIX
    // Not the same, only a link to it
    QVERIFY(QFile::link(folder.filePath("A.PNG"), folder.filePath("a.png")));
    QVERIFY(QFile::link(folder.filePath("FOLDER"), folder.filePath("folder")));
    QTRY_VERIFY(reports.contains("added " + folder.filePath("a.png")));
    QTRY_VERIFY(isUpToDate());
#endif
}

// By the time a change is reported, the next one may have happened already.
void Test_DirectoryWatcher::keepsUpWithSubfolders() {
    QTemporaryDir folder;
    QDir const dir(folder.path());
    for(char const *name : {"renamed", "renamed twice", "renamed and deleted", "deleted", "replaced", "replacement"})
        QVERIFY(dir.mkdir(name));
    QVERIFY(open(folder.path()));
    QVERIFY(isWatched(folder.path()));

    QVERIFY(dir.mkdir("new") && move(dir.filePath("new"), dir.filePath("new and renamed")));
    QVERIFY(move(dir.filePath("renamed"), dir.filePath("1")));
    QVERIFY(move(dir.filePath("renamed twice"), dir.filePath("2")) && move(dir.filePath("2"), dir.filePath("3")));
    QVERIFY(move(dir.filePath("renamed and deleted"), dir.filePath("4")) && dir.rmdir("4"));
    QVERIFY(dir.rmdir("deleted"));
    QVERIFY(dir.rmdir("replaced") && move(dir.filePath("replacement"), dir.filePath("replaced")));
    QVERIFY(write(dir.filePath("5.png")) && move(dir.filePath("5.png"), dir.filePath("6.png")) && dir.mkdir("5.png"));
    QTRY_VERIFY(isUpToDate());
}

// The listing does not have them either, unless the user wants to see them.
void Test_DirectoryWatcher::leavesHiddenFilesOut() {
    QTemporaryDir folder;
    QVERIFY(open(folder.path()));
    QVERIFY(isWatched(folder.path()));

    QVERIFY(write(folder.filePath(".hidden.png")));
    QVERIFY(QDir(folder.path()).mkdir(".hidden"));
#ifdef Q_OS_WIN // where the name does not make a difference
    for(char const *name : {".hidden.png", ".hidden"})
        QVERIFY(SetFileAttributesW(toStdString(folder.filePath(name)).c_str(), FILE_ATTRIBUTE_HIDDEN));
#endif
    QVERIFY(write(folder.filePath("visible.png")));
    QTRY_VERIFY(reports.contains("added " + folder.filePath("visible.png")));
    QVERIFY(isUpToDate());
}

// Between the listing and the beginning of the watching, for example.
void Test_DirectoryWatcher::listsWhatWasMissed() {
    QTemporaryDir folder;
    QString const path = folder.filePath("a.png");
    QVERIFY(write(path));
    QVERIFY(open(folder.path()));
    QVERIFY(isWatched(folder.path()));
    dm->removeFileEntry(path);
    QVERIFY(!isUpToDate());
    QVERIFY(write(path, "something else"));
    QTRY_VERIFY(isUpToDate());
}

// Everything that is done with a file begins with its path in the list.
void Test_DirectoryWatcher::listsNetworkFolders() {
#ifdef Q_OS_WIN
    QTemporaryDir folder;
    // Windows shares the drives by itself, but only with administrators.
    QString const path = "//localhost/" + folder.path().replace(":/", "$/");
    if(!QDir(path).exists())
        QSKIP("the drives are not shared here");
    QVERIFY(write(folder.filePath("a.png")));
    QVERIFY(QDir(folder.path()).mkdir("b"));
    QVERIFY(open(path));
    QCOMPARE(entries(*dm), QStringList({path + "/a.png", path + "/b"}));
    QVERIFY(isWatched(path));
#else
    QSKIP("these have paths like any other folder here");
#endif
}

// Whoever hears of the new listing fills the views, which process events meanwhile. A change that is reported there
// meets views that still show the previous folder.
void Test_DirectoryWatcher::waitsForTheViews() {
    QTemporaryDir folder;
    connect(dm.get(), &DirectoryManager::loaded, this, [&] {
        QTest::qWait(100);
        QVERIFY(write(folder.filePath("early.png")));
        QTest::qWait(300);
        QVERIFY2(reports.isEmpty(), qPrintable(reports.join(", ")));
    });
    QVERIFY(open(folder.path()));
    QVERIFY(isWatched(folder.path()));
}

// Somebody may go on to another folder in there, too.
void Test_DirectoryWatcher::staysWithTheLastFolder() {
    QTemporaryDir first, last;
    connect(dm.get(), &DirectoryManager::loaded, this, [&](QString const &path) {
        if(path == first.path()) {
            QSignalSpy loaded(dm.get(), &DirectoryManager::loaded);
            QVERIFY(dm->setDirectory(last.path()) && loaded.wait(10000));
        }
    });
    QVERIFY(open(first.path()));
    QVERIFY(isWatched(last.path()));
}

// The others have to be there all the same, and above all, the application must not end over it.
void Test_DirectoryWatcher::survivesOddNames() {
    QTemporaryDir folder;
    QVERIFY(write(folder.filePath("a.png")) && write(folder.filePath("z.png")));
    QVERIFY(open(folder.path()));
    QVERIFY(isWatched(folder.path()));
#ifdef Q_OS_WIN
    // Half an emoji, as it is left when a program cuts off a long name there.
    QString const oddName = QStringLiteral("cut off ") + QChar(0xD83D);
    QVERIFY(QDir(folder.path()).mkdir(oddName) && write(folder.filePath(oddName + ".png")));
    QVERIFY(dm->forceInsertFileEntry(folder.filePath(oddName + ".png"))); // what opening it does
#else
    std::filesystem::create_symlink("circle.png", toStdString(folder.filePath("circle.png")));
#endif
    // Where looking at it fails, and not because it is not there. A lost connection is like that, too.
    QVERIFY_THROWS_NO_EXCEPTION(FSEntry(folder.filePath(QString(300, 'x'))));
    QVERIFY(write(folder.filePath("later.png")));
    QTRY_VERIFY(reports.contains("added " + folder.filePath("later.png")));
    QVERIFY(open(folder.path()));
    for(char const *name : {"a.png", "later.png", "z.png"})
        QVERIFY2(dm->containsFile(folder.filePath(name)), name);
}

// What the watcher reports may be out of date, and a file can go at any moment while it is being put on the list.
void Test_DirectoryWatcher::survivesFilesThatVanish() {
    QTemporaryDir folder;
    QVERIFY(open(folder.path()));
    QString const oldPath = folder.filePath("old.png"), newPath = folder.filePath("new.png");
    QVERIFY(write(oldPath));
    QLoggingCategory::setFilterRules("default.debug=false"); // thousands of lines otherwise

    std::atomic<bool> done = false;
    std::unique_ptr<QThread> const other(QThread::create([&] {
        while(!done) {
            write(newPath);
            QFile::remove(newPath);
        }
    }));
    other->start();
    auto const end = qScopeGuard([&] { // also if something throws
        done = true;
        other->wait();
        QLoggingCategory::setFilterRules({});
    });
    for(int i = 0; i < 3000; i++) {
        dm->insertFileEntry(newPath);
        dm->removeFileEntry(newPath);
        dm->insertFileEntry(oldPath);
        dm->renameFileEntry(oldPath, "new.png");
        dm->removeFileEntry(newPath);
    }
}

// A memory card that is pulled out, for example.
void Test_DirectoryWatcher::survivesTheEndOfTheFolder() {
    auto folder = std::make_unique<QTemporaryDir>();
    QVERIFY(open(folder->path()));
    QVERIFY(isWatched(folder->path()));
    QVERIFY(folder->remove());
    QTest::qWait(1500);

    QTemporaryDir next;
    QVERIFY(open(next.path()));
    QVERIFY(isWatched(next.path()));
}

// With the folder that is left, and with the application: whatever the watcher is doing at that moment, it must not get
// stuck and must not leave anything behind.
void Test_DirectoryWatcher::endsAtAnyTime() {
    QTemporaryDir folders[2];
    QVERIFY(open(folders[1].path())); // what only the first one needs does not count
    int const before = openHandles();
    for(bool const closing : {false, true}) {
        for(int i = 0; i < 100; i++) {
            QVERIFY(open(folders[i % 2].path()));
            QTest::qWait(i % 5);
            if(closing) {
                cleanup();
                init();
            }
        }
        QTRY_VERIFY2(openHandles() < before + 50,
                     qPrintable(QString("%1 open handles before, %2 after").arg(before).arg(openHandles())));
    }
}

QTEST_MAIN(Test_DirectoryWatcher)
#include "test_directorywatcher.moc"
