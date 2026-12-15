// indexOfFile() and indexOfDir() are backed by a path -> index hash that is
// rebuilt lazily. That is only correct if every mutation invalidates it, and a
// missed invalidation does not crash or warn -- it silently returns an index
// belonging to some other file, which downstream code happily uses to show the
// wrong image or overwrite the wrong entry.
//
// So these tests care less about the lookups themselves than about every path
// that reorders or resizes the lists underneath them. Each one mutates, then
// checks the whole mapping still agrees with filePathAt().
#include <QtTest>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QFile>
#include <QImage>
#include <QStandardPaths>

#include "components/directorymanager/directorymanager.h"
#include "loadedimageplugins.h"
#include "settings.h"

class Test_DirectoryManager : public QObject {
    Q_OBJECT

private slots:
    void initTestCase();
    void indexMatchesOrderAfterScan();
    void indexSurvivesInsert();
    void indexSurvivesRemove();
    void indexSurvivesRename();
    void indexSurvivesResort();
    void missingPathIsNotFound();
    void navigationAgreesWithOrder();
    void staleScanIsDiscarded();
    void blockingLoadIsImmediate();
    void asyncScanLeavesListEmptyOnReturn();
    void recursiveLoadIsImmediate();
    void scanningFlagTracksTheListing();
    void listsTheFormatsItWasGiven();
    void followsThePlaybackSettings();
    void hasOneOrder_data();
    void hasOneOrder();

private:
    QTemporaryDir dir;
    void writeImage(QString const &name) {
        QImage img(8, 8, QImage::Format_RGB32);
        img.fill(Qt::blue);
        QVERIFY(img.save(dir.filePath(name), "png"));
    }
    // setDirectory() now lists on a worker, so a test that reads the entries on
    // the next line would see an empty directory. Wait for loaded() the way the
    // application does.
    bool loadDirectory(DirectoryManager &dm, QString const &path) {
        QSignalSpy spy(&dm, &DirectoryManager::loaded);
        if(!dm.setDirectory(path))
            return false;
        return spy.wait(10000);
    }

    // The property that matters: for every index, indexOfFile(pathAt(i)) == i.
    void verifyMappingIsConsistent(DirectoryManager &dm) {
        for(int i = 0; i < static_cast<int>(dm.fileCount()); i++) {
            QString const path = dm.filePathAt(i);
            QCOMPARE(dm.indexOfFile(path), i);
        }
    }
};

void Test_DirectoryManager::initTestCase() {
    QStandardPaths::setTestModeEnabled(true);
    QCoreApplication::setOrganizationName("qimgv-test");
    QCoreApplication::setApplicationName("qimgv-test");
    settings = Settings::getInstance();
    // "C", as on a build server, does not sort the numbers in names by their value.
    QLocale::setDefault(QLocale::English);

    // The application makes one of these before its window can appear, and loading the image plugins takes over a
    // second after a reboot. Only the scan needs them. Checked here because writing the images below loads them
    // as well, and nothing ever unloads them.
    QStringList const pluginsBefore = loadedImagePlugins();
    {
        DirectoryManager dm;
        QCOMPARE(loadedImagePlugins(), pluginsBefore);
    }

    QVERIFY(dir.isValid());
    for(int i = 0; i < 12; i++)
        writeImage(QStringLiteral("img%1.png").arg(i, 2, 10, QLatin1Char('0')));
}

void Test_DirectoryManager::indexMatchesOrderAfterScan() {
    DirectoryManager dm;
    QVERIFY(loadDirectory(dm, dir.path()));
    QCOMPARE(static_cast<int>(dm.fileCount()), 12);
    verifyMappingIsConsistent(dm);
}

void Test_DirectoryManager::indexSurvivesInsert() {
    DirectoryManager dm;
    QVERIFY(loadDirectory(dm, dir.path()));
    // Warm the cache first: inserting without a prior lookup would pass even
    // with the invalidation missing.
    QCOMPARE(dm.indexOfFile(dm.filePathAt(0)), 0);

    // Sorts to the front, so every existing index shifts by one.
    writeImage(QStringLiteral("aaa_inserted.png"));
    QVERIFY(dm.insertFileEntry(dir.filePath(QStringLiteral("aaa_inserted.png"))));
    QCOMPARE(static_cast<int>(dm.fileCount()), 13);
    QCOMPARE(dm.indexOfFile(dir.filePath(QStringLiteral("aaa_inserted.png"))), 0);
    verifyMappingIsConsistent(dm);
}

void Test_DirectoryManager::indexSurvivesRemove() {
    DirectoryManager dm;
    QVERIFY(loadDirectory(dm, dir.path()));
    int const before = static_cast<int>(dm.fileCount());
    QString const doomed = dm.filePathAt(0);
    QCOMPARE(dm.indexOfFile(doomed), 0); // warm

    dm.removeFileEntry(doomed);
    QCOMPARE(static_cast<int>(dm.fileCount()), before - 1);
    QCOMPARE(dm.indexOfFile(doomed), -1);
    verifyMappingIsConsistent(dm);
}

void Test_DirectoryManager::indexSurvivesRename() {
    DirectoryManager dm;
    QVERIFY(loadDirectory(dm, dir.path()));
    QString const oldPath = dm.filePathAt(1);
    QCOMPARE(dm.indexOfFile(oldPath), 1); // warm

    // renameFileEntry() reads the new path off disk, so the file has to move
    // first -- that is the order the application does it in, and skipping it
    // makes the entry look unsupported and simply disappear.
    QVERIFY(QFile::rename(oldPath, dir.filePath(QStringLiteral("zzz_renamed.png"))));

    // Renaming moves the entry to the end of the ordering as well as changing
    // its key, so both the old and the new path have to be right afterwards.
    dm.renameFileEntry(oldPath, QStringLiteral("zzz_renamed.png"));
    QCOMPARE(dm.indexOfFile(oldPath), -1);
    int const renamed = dm.indexOfFile(dir.filePath(QStringLiteral("zzz_renamed.png")));
    QVERIFY2(renamed != -1, "renamed file is not findable by its new path");
    QCOMPARE(dm.filePathAt(renamed), dir.filePath(QStringLiteral("zzz_renamed.png")));
    verifyMappingIsConsistent(dm);
}

void Test_DirectoryManager::indexSurvivesResort() {
    DirectoryManager dm;
    QVERIFY(loadDirectory(dm, dir.path()));
    QString const first = dm.filePathAt(0);
    QCOMPARE(dm.indexOfFile(first), 0); // warm

    // Reversing the order keeps every path but changes every index, which is
    // exactly what a stale cache cannot survive.
    dm.setSortingMode(SORT_NAME_DESC);
    verifyMappingIsConsistent(dm);
    QCOMPARE(dm.filePathAt(static_cast<int>(dm.fileCount()) - 1), first);

    dm.setSortingMode(SORT_NAME);
    verifyMappingIsConsistent(dm);
    QCOMPARE(dm.filePathAt(0), first);
}

void Test_DirectoryManager::missingPathIsNotFound() {
    DirectoryManager dm;
    QVERIFY(loadDirectory(dm, dir.path()));
    QCOMPARE(dm.indexOfFile(dir.filePath(QStringLiteral("nope.png"))), -1);
    QCOMPARE(dm.indexOfFile(QString()), -1);
    QCOMPARE(dm.indexOfDir(dir.filePath(QStringLiteral("nope"))), -1);
}

// prevOfFile/nextOfFile are built on indexOfFile, so a broken cache shows up
// here as navigation that skips or repeats files.
void Test_DirectoryManager::navigationAgreesWithOrder() {
    DirectoryManager dm;
    QVERIFY(loadDirectory(dm, dir.path()));
    QCOMPARE(dm.prevOfFile(dm.firstFile()), QString());
    QCOMPARE(dm.nextOfFile(dm.lastFile()), QString());

    QString cur = dm.firstFile();
    for(int i = 1; i < static_cast<int>(dm.fileCount()); i++) {
        cur = dm.nextOfFile(cur);
        QCOMPARE(cur, dm.filePathAt(i));
    }
    for(int i = static_cast<int>(dm.fileCount()) - 2; i >= 0; i--) {
        cur = dm.prevOfFile(cur);
        QCOMPARE(cur, dm.filePathAt(i));
    }
}

// A worker result must not be installed once the user has moved on, or opening
// a slow directory and changing your mind leaves the wrong listing on screen.
void Test_DirectoryManager::staleScanIsDiscarded() {
    QTemporaryDir other;
    QVERIFY(other.isValid());
    QImage img(8, 8, QImage::Format_RGB32);
    img.fill(Qt::red);
    for(int i = 0; i < 3; i++)
        QVERIFY(img.save(other.filePath(QStringLiteral("other%1.png").arg(i)), "png"));

    DirectoryManager dm;
    QSignalSpy spy(&dm, &DirectoryManager::loaded);
    // Two requests back to back: the first result is stale before it lands.
    QVERIFY(dm.setDirectory(dir.path()));
    QVERIFY(dm.setDirectory(other.path()));
    QVERIFY(spy.wait(10000));

    // Whatever arrives, the manager must end up showing the directory that was
    // asked for last -- never a mixture, and never the abandoned one.
    QTRY_COMPARE_WITH_TIMEOUT(dm.directoryPath(), other.path(), 10000);
    QTRY_COMPARE_WITH_TIMEOUT(static_cast<int>(dm.fileCount()), 3, 10000);
    verifyMappingIsConsistent(dm);
    for(int i = 0; i < static_cast<int>(dm.fileCount()); i++)
        QVERIFY2(dm.filePathAt(i).startsWith(other.path()), qPrintable(dm.filePathAt(i)));
}

// The throwaway managers in Core::nextDirectory() ask one question and are gone
// on the next line, so this one has to return with its entries in place.
void Test_DirectoryManager::blockingLoadIsImmediate() {
    DirectoryManager dm;
    QVERIFY(dm.setDirectoryBlocking(dir.path()));
    QVERIFY2(dm.fileCount() > 0, "setDirectoryBlocking returned before the listing was ready");
    verifyMappingIsConsistent(dm);
}

// The trap that has now caused two separate bugs: setDirectory() returns before
// the listing exists, so anything that reads the entries on the following line
// gets nothing. It broke --gen-thumbs (reported "File count: 0" and generated
// nothing) and Core::nextDirectory()/prevDirectory() (switched folders but
// opened no image). Both read the list immediately after the call.
//
// Deterministic, not racy: the result is delivered by queued connection, so it
// cannot arrive until someone runs the event loop, and this test never does.
void Test_DirectoryManager::asyncScanLeavesListEmptyOnReturn() {
    // Counted rather than hardcoded: earlier tests add and remove files in this
    // shared directory, so the total depends on what ran before.
    DirectoryManager reference;
    QVERIFY(reference.setDirectoryBlocking(dir.path()));
    int const expected = static_cast<int>(reference.fileCount());
    QVERIFY(expected > 0);

    DirectoryManager dm;
    QSignalSpy spy(&dm, &DirectoryManager::loaded);
    QVERIFY(dm.setDirectory(dir.path()));
    QCOMPARE(static_cast<int>(dm.fileCount()), 0);
    QCOMPARE(dm.filePathAt(0), QString());

    // ...and it does arrive, once the caller lets the event loop turn.
    QVERIFY(spy.wait(10000));
    QCOMPARE(static_cast<int>(dm.fileCount()), expected);
    verifyMappingIsConsistent(dm);
}

// --gen-thumbs reads fileList() on the line after this call and has no event
// loop for a signal to arrive through, so unlike setDirectory() this one must
// come back with the entries already in place.
void Test_DirectoryManager::recursiveLoadIsImmediate() {
    DirectoryManager dm;
    QVERIFY(dm.setDirectoryRecursive(dir.path()));
    // The regression was exactly this: zero, on a directory full of images.
    QVERIFY2(dm.fileCount() > 0, "setDirectoryRecursive returned before the listing was ready");
    verifyMappingIsConsistent(dm);
}

// Core::nextImage() uses this to tell "the folder is still being read" apart
// from "the folder is empty" -- without it the keypress is silently dropped,
// and worse, the FOLDER_END_GOTO_ADJACENT branch treats the empty list as the
// end of the directory and synchronously lists the parent.
void Test_DirectoryManager::scanningFlagTracksTheListing() {
    DirectoryManager dm;
    QVERIFY(!dm.isScanning());

    QSignalSpy spy(&dm, &DirectoryManager::loaded);
    QVERIFY(dm.setDirectory(dir.path()));
    QVERIFY2(dm.isScanning(), "flag must be set while the worker is listing");
    QVERIFY(spy.wait(10000));
    QVERIFY2(!dm.isScanning(), "flag must clear once the result lands");

    // A superseded scan must not clear it: the one that replaced it is still
    // running, and reporting "not scanning" there is what would let the
    // keypress through to the blocking parent listing.
    QTemporaryDir other;
    QVERIFY(other.isValid());
    QImage img(8, 8, QImage::Format_RGB32);
    img.fill(Qt::green);
    QVERIFY(img.save(other.filePath(QStringLiteral("only.png")), "png"));

    QVERIFY(dm.setDirectory(dir.path()));
    QVERIFY(dm.setDirectory(other.path()));
    QVERIFY(dm.isScanning());
    QTRY_VERIFY_WITH_TIMEOUT(!dm.isScanning(), 10000);
    QCOMPARE(dm.directoryPath(), other.path());

    // The synchronous entry points never leave it set.
    DirectoryManager blocking;
    QVERIFY(blocking.setDirectoryBlocking(dir.path()));
    QVERIFY(!blocking.isScanning());
    QVERIFY(blocking.setDirectoryRecursive(dir.path()));
    QVERIFY(!blocking.isScanning());
}

// Image formats come from Qt, everything else from whoever made the filter. An extension is literal text: a '+'
// in it must not turn into a quantifier, nor must the dot before it match anything but a dot.
void Test_DirectoryManager::listsTheFormatsItWasGiven() {
    QTemporaryDir folder;
    QVERIFY(folder.isValid());
    QStringList const expected = {"b.PNG", "c.jfif", "d.mp4", "e.MP4", "f.c++", "g.two.dots.png"};
    QStringList const ignored = {"h.pdf", "i.txt", "j.mp3", "k.ccc", "l.mp4.txt", "mp4", "m-mp4", "png"};
    for(QString const &name : expected + ignored) {
        QFile file(folder.filePath(name));
        QVERIFY(file.open(QIODevice::WriteOnly));
    }
    QVERIFY(QDir(folder.path()).mkdir("folder.png"));

    FormatFilter const filter({"mp4", "c++"});
    // Two copies, the way DirectoryManager shares it with a scan.
    for(FormatFilter const &copy : {filter, filter}) {
        std::vector<FSEntry> files, dirs;
        scanDirectoryEntries(folder.path(), false, false, copy, files, dirs);
        QStringList names;
        for(FSEntry const &entry : files)
            names << entry.name;
        names.sort(Qt::CaseInsensitive);
        QCOMPARE(names, expected);
        QCOMPARE(dirs.size(), size_t(1));
        QCOMPARE(dirs.front().name, QStringLiteral("folder.png"));
    }
}

// What to list besides images is up to the settings, and a change of those has to reach a DirectoryManager that is
// already there.
void Test_DirectoryManager::followsThePlaybackSettings() {
    QTemporaryDir folder;
    QVERIFY(folder.isValid());
    for(char const *name : {"a.png", "b.mp4", "c.mp3"}) {
        QFile file(folder.filePath(name));
        QVERIFY(file.open(QIODevice::WriteOnly));
    }
    DirectoryManager dm;
    auto const listWith = [&](bool video, bool audio) {
        settings->setVideoPlayback(video);
        settings->setAudioPlayback(audio);
        settings->sendChangeNotification();
        dm.setDirectoryBlocking(folder.path());
        QStringList names;
        for(int i = 0; i < static_cast<int>(dm.fileCount()); i++)
            names << dm.fileNameAt(i);
        return names;
    };
    QCOMPARE(listWith(true, false), (QStringList{"a.png", "b.mp4"}));
    QCOMPARE(listWith(false, true), (QStringList{"a.png", "c.mp3"}));
    QCOMPARE(listWith(false, false), QStringList{"a.png"});
    QCOMPARE(listWith(true, true), (QStringList{"a.png", "b.mp4", "c.mp3"}));
}

void Test_DirectoryManager::hasOneOrder_data() {
    QTest::addColumn<SortingMode>("mode");
    QTest::addColumn<bool>("sortFolders");
    for(bool const sortFolders : {true, false}) {
        char const *const folders = sortFolders ? "folders as well" : "folders by name";
        QTest::addRow("name, %s", folders) << SORT_NAME << sortFolders;
        QTest::addRow("name descending, %s", folders) << SORT_NAME_DESC << sortFolders;
        QTest::addRow("size, %s", folders) << SORT_SIZE << sortFolders;
        QTest::addRow("size descending, %s", folders) << SORT_SIZE_DESC << sortFolders;
        QTest::addRow("time, %s", folders) << SORT_TIME << sortFolders;
        QTest::addRow("time descending, %s", folders) << SORT_TIME_DESC << sortFolders;
    }
}

// What is added or renamed while a folder is open comes up where it is once the folder is opened again, even if it has
// the same date and size as the others.
void Test_DirectoryManager::hasOneOrder() {
    QFETCH(SortingMode, mode);
    QFETCH(bool, sortFolders);
    settings->setSortFolders(sortFolders);
    auto const restore = qScopeGuard([] { settings->setSortFolders(true); });

    QTemporaryDir folder;
    QVERIFY(folder.isValid());
    auto const path = [&](QString const &name) { return folder.filePath(name); };
    QDateTime const date = QDateTime::currentDateTime();
    // A file and a folder
    auto const add = [&](QString const &name) {
        QFile file(path(name + ".png"));
        return file.open(QIODevice::WriteOnly) && file.setFileTime(date, QFileDevice::FileModificationTime) &&
               QDir(folder.path()).mkdir(name);
    };
    // More than 16: up to that, std::sort() happens to keep the order in which Windows lists them.
    for(int i = 2; i <= 60; i += 2)
        QVERIFY(add(QString::number(i)));
    // But one is older and larger.
    QFile other(path("30.png"));
    QVERIFY(other.open(QIODevice::WriteOnly) && other.write("text") > 0 && other.flush());
    QVERIFY(other.setFileTime(date.addDays(-1), QFileDevice::FileModificationTime));
    other.close();
    auto const open = [&](DirectoryManager &dm) {
        dm.setSortingMode(mode);
        return dm.setDirectoryBlocking(folder.path());
    };
    auto const list = [](DirectoryManager const &dm) {
        QStringList names;
        for(int i = 0; i < int(dm.dirCount()); i++)
            names << dm.dirNameAt(i);
        for(int i = 0; i < int(dm.fileCount()); i++)
            names << dm.fileNameAt(i);
        return names.join(' ');
    };

    DirectoryManager dm;
    QVERIFY(open(dm));
    for(QString const name : {"31", "7", "07"}) { // the last two are the same number
        QVERIFY(add(name));
        QVERIFY(dm.insertFileEntry(path(name + ".png")));
        QVERIFY(dm.insertDirEntry(path(name)));
    }
    QVERIFY(QFile::rename(path("2.png"), path("45.png")) && QDir(folder.path()).rename("2", "45"));
    dm.renameFileEntry(path("2.png"), "45.png");
    dm.renameDirEntry(path("2"), "45");

    DirectoryManager again;
    QVERIFY(open(again));
    QCOMPARE(list(dm), list(again));
    QCOMPARE(dm.dirNameAt(0), QString(mode == SORT_NAME_DESC && sortFolders ? "60" : "4"));
    if(mode != SORT_NAME && mode != SORT_NAME_DESC)
        QCOMPARE(dm.fileNameAt(mode == SORT_TIME || mode == SORT_SIZE_DESC ? 0 : int(dm.fileCount()) - 1), "30.png");
}

QTEST_MAIN(Test_DirectoryManager)
#include "test_directorymanager.moc"
