// The thumbnail strip while files come and go. It processes events while it is created and while it is being filled, so
// the news can arrive in the middle of that. All that a view knows of a file is its position in the folder, so
// afterwards there has to be one thumbnail for each, and the same file has to be selected.
//
// The folder view works the same way, with a proxy of its own and the same ThumbnailView.
#include <QtTest>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTimer>

#include <functional>

#include "gui/panels/mainpanel/thumbnailstripproxy.h"

struct Folder {
    int files = 20, selected = 10;
};
using Change = std::function<void(ThumbnailStripProxy &strip, Folder &folder)>;

class Test_ThumbnailStrip : public QObject {
    Q_OBJECT

private slots:
    void initTestCase();
    void keepsUpWhileItIsFilled_data();
    void keepsUpWhileItIsFilled();
    void asksForWhatIsMissing();
    void asksForNothingDuringARename();
    void keepsTheStartOfARange_data();
    void keepsTheStartOfARange();
};

void Test_ThumbnailStrip::initTestCase() {
    QStandardPaths::setTestModeEnabled(true);
    QCoreApplication::setOrganizationName("qimgv-test");
    QCoreApplication::setApplicationName("qimgv-test");
    settings = Settings::getInstance();
    shrRes = SharedResources::getInstance();
}

// What DirectoryPresenter tells its views when something happens in the folder, or when there is another one.
void Test_ThumbnailStrip::keepsUpWhileItIsFilled_data() {
    QTest::addColumn<Change>("change");
    QTest::newRow("nothing") << Change([](ThumbnailStripProxy &, Folder &) {});
    QTest::newRow("first file added") << Change([](ThumbnailStripProxy &strip, Folder &folder) {
        strip.insertItem(0);
        folder = {21, 11};
    });
    QTest::newRow("last file added") << Change([](ThumbnailStripProxy &strip, Folder &folder) {
        strip.insertItem(20);
        folder = {21, 10};
    });
    QTest::newRow("first file removed") << Change([](ThumbnailStripProxy &strip, Folder &folder) {
        strip.removeItem(0);
        folder = {19, 9};
    });
    QTest::newRow("last file removed") << Change([](ThumbnailStripProxy &strip, Folder &folder) {
        strip.removeItem(19);
        folder = {19, 10};
    });
    QTest::newRow("first file renamed, now the last") << Change([](ThumbnailStripProxy &strip, Folder &folder) {
        strip.removeItem(0);
        strip.insertItem(19);
        folder = {20, 9};
    });
    QTest::newRow("all files removed") << Change([](ThumbnailStripProxy &strip, Folder &folder) {
        for(int i = 19; i >= 0; i--)
            strip.removeItem(i);
        folder = {0, -1};
    });
    QTest::newRow("another folder") << Change([](ThumbnailStripProxy &strip, Folder &folder) {
        strip.populate(50);
        strip.select(30);
        strip.insertItem(50);
        folder = {51, 30};
    });
}

void Test_ThumbnailStrip::keepsUpWhileItIsFilled() {
    QFETCH(Change, change);
    for(bool const again : {false, true}) {
        int moments = 0;
        for(bool changed = true; changed; moments++) {
            ThumbnailStripProxy strip;
            Folder folder;
            strip.populate(folder.files);
            strip.select(folder.selected);
            if(again)
                strip.show(); // creates the strip

            // Fires whenever events are processed, so in every round of this loop the change comes a moment later.
            QTimer timer;
            changed = false;
            connect(&timer, &QTimer::timeout, this, [&, wait = moments]() mutable {
                if(wait-- > 0)
                    return;
                timer.stop();
                change(strip, folder);
                changed = true;
            });
            timer.start(0);
            again ? strip.populate(folder.files) : strip.show();
            timer.stop();

            auto *view = strip.findChild<ThumbnailStrip *>();
            QVERIFY(view);
            QCOMPARE(view->itemCount(), folder.files);
            if(!again) // otherwise it is up to the caller to select something
                QCOMPARE(view->selection(), folder.files ? QList<int>{folder.selected} : QList<int>{});
        }
        qInfo() << moments - 1 << "moments at which something can change";
        QVERIFY(moments > 2);
    }
}

// Every request for thumbnails takes the place of the one before, see DirectoryPresenter::generateThumbnails(). So when
// one file has changed, it must not end with the request for that one.
void Test_ThumbnailStrip::asksForWhatIsMissing() {
    ThumbnailStripProxy strip;
    strip.populate(20);
    strip.show();
    QSignalSpy requests(&strip, &ThumbnailStripProxy::thumbnailsRequested);
    strip.reloadItem(3);
    QCOMPARE(requests.takeFirst().at(0).value<QList<int>>(), QList<int>{3});
    QTRY_COMPARE(requests.size(), 1);
    QCOMPARE(requests.takeFirst().at(0).value<QList<int>>().size(), 20);
    strip.removeItem(3); // others move up into view
    QTRY_COMPARE(requests.size(), 1);
    QCOMPARE(requests.takeFirst().at(0).value<QList<int>>().size(), 19);
}

// Which is told to a view as a removal and an insertion. In between, the same position is not the same file to the
// strip as it is to the folder, and the thumbnails would end up one off.
void Test_ThumbnailStrip::asksForNothingDuringARename() {
    ThumbnailStripProxy strip;
    strip.populate(20);
    strip.select(19);
    strip.show(); // at the end, from where it has to scroll back when it gets shorter
    QSignalSpy requests(&strip, &ThumbnailStripProxy::thumbnailsRequested);
    strip.removeItem(5);
    QCOMPARE(requests.size(), 0);
    strip.insertItem(2);
    QCOMPARE(requests.last().at(0).value<QList<int>>().size(), 20);
}

void Test_ThumbnailStrip::keepsTheStartOfARange_data() {
    QTest::addColumn<QList<int>>("before");
    QTest::addColumn<int>("first");
    QTest::addColumn<Change>("change");
    QTest::addColumn<int>("second");
    QTest::addColumn<QList<int>>("after");
    auto const add = [](int index) {
        return Change([index](ThumbnailStripProxy &strip, Folder &) { strip.insertItem(index); });
    };
    auto const remove = [](int index) {
        return Change([index](ThumbnailStripProxy &strip, Folder &) { strip.removeItem(index); });
    };
    QList<int> const one = {10};
    QTest::newRow("nothing") << one << 12 << Change([](ThumbnailStripProxy &, Folder &) {}) << 11 << QList{10, 11};
    QTest::newRow("file added before it") << one << 12 << add(0) << 14 << QList{11, 12, 13, 14};
    QTest::newRow("file added in its place") << one << 12 << add(10) << 9 << QList{11, 10, 9};
    QTest::newRow("file added after it") << one << 12 << add(11) << 12 << QList{10, 11, 12};
    QTest::newRow("file removed before it") << one << 12 << remove(0) << 12 << QList{9, 10, 11, 12};
    QTest::newRow("file removed after it") << one << 12 << remove(11) << 12 << QList{10, 11, 12};
    QTest::newRow("other selected file removed") << QList{3, 10} << 12 << remove(3) << 7 << QList{9, 8, 7};
    QTest::newRow("renamed itself") << one << 10 << Change([](ThumbnailStripProxy &strip, Folder &) {
        strip.removeItem(10);
        strip.insertItem(15);
        strip.select(15);
    }) << 17 << QList{15, 16, 17};
    // It goes on from what is selected then.
    QTest::newRow("removed itself") << one << 8 << remove(10) << 7 << QList{9, 8, 7};
    QTest::newRow("removed itself, others selected")
        << QList{3, 10} << 12 << remove(10) << 13 << QList{3, 10, 11, 12, 13};
    QTest::newRow("removed itself, nothing else selected") << one << 10 << remove(10) << 12 << QList{10, 11, 12};
    QTest::newRow("all removed, others added") << one << 12 << Change([](ThumbnailStripProxy &strip, Folder &folder) {
        for(int i = 0; i < folder.files; i++)
            strip.removeItem(0);
        for(int i = 0; i < 5; i++)
            strip.insertItem(i);
        strip.select(1);
    }) << 3 << QList{1, 2, 3};
    QTest::newRow("another folder") << one << 12 << Change([](ThumbnailStripProxy &strip, Folder &) {
        strip.populate(15);
        strip.select(3);
    }) << 5 << QList{3, 4, 5};
}

// That is where Shift was pressed. Until it is released, whatever is clicked on becomes the other end, and other
// programs may add and remove files in the meantime.
void Test_ThumbnailStrip::keepsTheStartOfARange() {
    QFETCH(QList<int>, before);
    QFETCH(int, first);
    QFETCH(Change, change);
    QFETCH(int, second);
    QFETCH(QList<int>, after);
    ThumbnailStripProxy strip;
    strip.resize(4000, 200); // room for all of them
    Folder folder;
    strip.populate(folder.files);
    strip.select(before);
    strip.show();
    auto *view = strip.findChild<ThumbnailStrip *>();
    QVERIFY(view);
    auto const click = [&](int index) {
        for(QGraphicsItem *item : view->items()) {
            auto *thumbnail = dynamic_cast<ThumbnailWidget *>(item);
            if(thumbnail && thumbnail->index == index) {
                QPoint const place = view->mapFromScene(thumbnail->sceneBoundingRect().center());
                QTest::mouseClick(view->viewport(), Qt::LeftButton, Qt::ShiftModifier, place);
                return true;
            }
        }
        return false;
    };
    QTest::keyPress(view, Qt::Key_Shift, Qt::ShiftModifier);
    QVERIFY(click(first));
    QCOMPARE(view->lastSelected(), first);
    change(strip, folder);
    QVERIFY(click(second));
    QCOMPARE(view->selection(), after);
}

QTEST_MAIN(Test_ThumbnailStrip)
#include "test_thumbnailstrip.moc"
