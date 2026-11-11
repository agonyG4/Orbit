#include <QQmlComponent>
#include <QQmlEngine>
#include <QSignalSpy>
#include <QDir>
#include <QFileInfo>
#include <QtTest>

#include "controllers/app_state_facade.h"
#include "controllers/selection_controller.h"
#include "models/directory_model.h"
#include "services/directory_watch_service.h"
#include "controllers/navigation_controller.h"
#include "backend/fake_backend_client.h"

using namespace Astrea::Explorer::Native::Backend;

DirectoryEntry selectionEntry(const QString &name, const QString &path);

class SelectionControllerTest final : public QObject
{
    Q_OBJECT

private slots:
    void selectsSingleItem();
    void replacesSelectionWithoutModifiers();
    void togglesCtrlMultiSelection();
    void selectsShiftRange();
    void preservesSelectionForDragOnlyWhenSelected();
    void selectsAllItems();
    void reconcilesSelectionByStablePath();
    void removesSelectedPathsAfterReplacement();
    void selectsDuplicateNamesByPath();
    void repeatedSelectionDoesNotEmitSignals();
    void snapshotCommitPreservesSignalOrderDuringReentrancy();
    void selectsPendingPathAfterModelRefresh();
    void pendingSelectionReplacesPreviousSelectionAtomically();
    void discardsPendingSelectionOutsideCurrentFolder();
    void pendingFolderComparisonMatchesQt();
    void preservesUnicodeSelectionAcrossThumbnailUpdates();
    void thumbnailUpdateClearsAnchorAfterLastItemIsDeselected();
    void preservesLeadingUnicodeBomInFileNames();
    void dropsUnresolvedRowSelectionAfterRefresh();
    void exposesFacadeToQmlEngine();
};

void SelectionControllerTest::pendingFolderComparisonMatchesQt()
{
    const QStringList paths {QStringLiteral("/one/file"), QStringLiteral("/one/../file"),
                             QStringLiteral("relative/file"), QStringLiteral("file"),
                             QStringLiteral("/one/folder/"), QStringLiteral("/"),
                             QStringLiteral("."), QStringLiteral(".."),
                             QStringLiteral(":/icons/file"), QStringLiteral("/one/./file"),
                             QStringLiteral("/a//b///"), QStringLiteral("/a/b/.."),
                             QStringLiteral("/tmp/\uFFFD/file"), QStringLiteral("/tmp/?/file")};
    QStringList folders {QString(), QStringLiteral("."), QStringLiteral(".."),
                               QStringLiteral("/"), QStringLiteral("/one"),
                               QStringLiteral("/one/../"), QStringLiteral("relative"),
                               QStringLiteral(":/icons"), QStringLiteral("/other")};
    QString unpaired = QStringLiteral("/tmp/");
    unpaired.append(QChar(0xd800));
    folders.append(unpaired);
    for (const auto &path : paths) {
        auto candidateFolders = folders;
        candidateFolders.append(QFileInfo(path).absolutePath());
        for (const auto &folder : candidateFolders) {
            DirectoryModel model;
            SelectionController selection(&model);
            selection.selectPathWhenAvailable(path);
            selection.discardPendingSelectOutside(folder);
            QVERIFY(model.applyEntries({selectionEntry(QStringLiteral("item"), path)}, 1));
            const bool expected = QFileInfo(path).absolutePath() == QDir(folder).absolutePath();
            QVERIFY2(selection.selectedPaths().contains(path) == expected,
                     qPrintable(QStringLiteral("path=%1 folder=%2 parent=%3 absolute=%4")
                         .arg(path, folder, QFileInfo(path).absolutePath(), QDir(folder).absolutePath())));
        }
    }
}

DirectoryEntry selectionEntry(const QString &name, const QString &path)
{
    DirectoryEntry entry;
    entry.fileName = name;
    entry.filePath = path;
    entry.fileUrl = QUrl::fromLocalFile(path);
    return entry;
}

QVector<DirectoryEntry> selectionEntries()
{
    return {
        selectionEntry(QStringLiteral("one.txt"), QStringLiteral("/fixture/one.txt")),
        selectionEntry(QStringLiteral("two.txt"), QStringLiteral("/fixture/two.txt")),
        selectionEntry(QStringLiteral("three.txt"), QStringLiteral("/fixture/three.txt")),
        selectionEntry(QStringLiteral("four.txt"), QStringLiteral("/fixture/four.txt")),
    };
}

void SelectionControllerTest::selectsSingleItem()
{
    DirectoryModel model;
    QVERIFY(model.applyEntries(selectionEntries(), 1));
    SelectionController selection(&model);

    selection.handleSelection(QStringLiteral("two.txt"), 1, false, false, false);

    QCOMPARE(selection.selectedFile(), QStringLiteral("two.txt"));
    QCOMPARE(selection.selectedFiles(), QStringList({QStringLiteral("two.txt")}));
    QCOMPARE(selection.lastSelectedIndex(), 1);
    QVERIFY(selection.isSelected(QStringLiteral("two.txt")));
    QVERIFY(!selection.isSelected(QStringLiteral("one.txt")));
}

void SelectionControllerTest::replacesSelectionWithoutModifiers()
{
    DirectoryModel model;
    QVERIFY(model.applyEntries(selectionEntries(), 1));
    SelectionController selection(&model);

    selection.handleSelection(QStringLiteral("one.txt"), 0, false, false, false);
    selection.handleSelection(QStringLiteral("two.txt"), 1, false, false, false);

    QCOMPARE(selection.selectedFiles(), QStringList({QStringLiteral("two.txt")}));
    QVERIFY(!selection.isSelected(QStringLiteral("one.txt")));
}

void SelectionControllerTest::togglesCtrlMultiSelection()
{
    DirectoryModel model;
    QVERIFY(model.applyEntries(selectionEntries(), 1));
    SelectionController selection(&model);

    selection.handleSelection(QStringLiteral("one.txt"), 0, false, false, false);
    selection.handleSelection(QStringLiteral("three.txt"), 2, true, false, false);
    QCOMPARE(
        selection.selectedFiles(),
        QStringList({QStringLiteral("one.txt"), QStringLiteral("three.txt")}));
    QCOMPARE(selection.selectedFile(), QStringLiteral("three.txt"));

    selection.handleSelection(QStringLiteral("one.txt"), 0, true, false, false);
    QCOMPARE(selection.selectedFiles(), QStringList({QStringLiteral("three.txt")}));
    QCOMPARE(selection.selectedFile(), QStringLiteral("three.txt"));
}

void SelectionControllerTest::selectsShiftRange()
{
    DirectoryModel model;
    QVERIFY(model.applyEntries(selectionEntries(), 1));
    SelectionController selection(&model);

    selection.handleSelection(QStringLiteral("two.txt"), 1, false, false, false);
    selection.handleSelection(QStringLiteral("four.txt"), 3, false, true, false);

    QCOMPARE(
        selection.selectedFiles(),
        QStringList(
            {QStringLiteral("two.txt"),
             QStringLiteral("three.txt"),
             QStringLiteral("four.txt")}));
    QCOMPARE(selection.selectedFile(), QStringLiteral("four.txt"));
}

void SelectionControllerTest::preservesSelectionForDragOnlyWhenSelected()
{
    DirectoryModel model;
    QVERIFY(model.applyEntries(selectionEntries(), 1));
    SelectionController selection(&model);

    selection.handleSelection(QStringLiteral("one.txt"), 0, false, false, false);
    selection.handleSelection(QStringLiteral("three.txt"), 2, true, false, false);
    selection.prepareSelectionForDrag(QStringLiteral("one.txt"), 0);

    QCOMPARE(
        selection.selectedFiles(),
        QStringList({QStringLiteral("one.txt"), QStringLiteral("three.txt")}));

    selection.prepareSelectionForDrag(QStringLiteral("four.txt"), 3);
    QCOMPARE(selection.selectedFiles(), QStringList({QStringLiteral("four.txt")}));
}

void SelectionControllerTest::selectsAllItems()
{
    DirectoryModel model;
    QVERIFY(model.applyEntries(selectionEntries(), 1));
    SelectionController selection(&model);

    selection.selectAll();

    QCOMPARE(selection.selectedFiles().size(), 4);
    QCOMPARE(selection.selectedFile(), QStringLiteral("four.txt"));
    QCOMPARE(selection.lastSelectedIndex(), -1);
}

void SelectionControllerTest::reconcilesSelectionByStablePath()
{
    DirectoryModel model;
    QVERIFY(model.applyEntries(selectionEntries(), 1));
    SelectionController selection(&model);
    selection.handleSelection(QStringLiteral("two.txt"), 1, false, false, false);
    selection.handleSelection(QStringLiteral("four.txt"), 3, true, false, false);

    QVERIFY(model.applyEntries(
        {selectionEntry(QStringLiteral("four-renamed.txt"), QStringLiteral("/fixture/four.txt")),
         selectionEntry(QStringLiteral("two-renamed.txt"), QStringLiteral("/fixture/two.txt"))},
        2));

    QCOMPARE(
        selection.selectedFiles(),
        QStringList({QStringLiteral("two-renamed.txt"), QStringLiteral("four-renamed.txt")}));
    QCOMPARE(selection.selectedFile(), QStringLiteral("four-renamed.txt"));
    QCOMPARE(selection.lastSelectedIndex(), 0);
}

void SelectionControllerTest::removesSelectedPathsAfterReplacement()
{
    DirectoryModel model;
    QVERIFY(model.applyEntries(selectionEntries(), 1));
    SelectionController selection(&model);
    QSignalSpy changedSpy(&selection, &SelectionController::selectedFilesChanged);
    selection.selectByName(QStringLiteral("three.txt"));

    QVERIFY(model.applyEntries(
        {selectionEntry(QStringLiteral("one.txt"), QStringLiteral("/fixture/one.txt"))},
        2));

    QVERIFY(changedSpy.count() >= 1);
    QCOMPARE(selection.selectedFile(), QString());
    QVERIFY(selection.selectedFiles().isEmpty());
    QCOMPARE(selection.lastSelectedIndex(), -1);
}

void SelectionControllerTest::selectsDuplicateNamesByPath()
{
    DirectoryModel model;
    QVERIFY(model.applyEntries(
        {selectionEntry(QStringLiteral("report.txt"), QStringLiteral("/one/report.txt")),
         selectionEntry(QStringLiteral("report.txt"), QStringLiteral("/two/report.txt"))},
        1));
    SelectionController selection(&model);

    selection.selectByPath(QStringLiteral("/two/report.txt"));

    QVERIFY(selection.isPathSelected(QStringLiteral("/two/report.txt")));
    QVERIFY(!selection.isPathSelected(QStringLiteral("/one/report.txt")));
    QCOMPARE(selection.selectedPaths(), QStringList({QStringLiteral("/two/report.txt")}));
    QCOMPARE(selection.selectedFiles(), QStringList({QStringLiteral("report.txt")}));
}

void SelectionControllerTest::repeatedSelectionDoesNotEmitSignals()
{
    DirectoryModel model;
    QVERIFY(model.applyEntries(selectionEntries(), 1));
    SelectionController selection(&model);
    QSignalSpy selectionSpy(&selection, &SelectionController::selectionChanged);
    QSignalSpy filesSpy(&selection, &SelectionController::selectedFilesChanged);

    selection.handleSelection(QStringLiteral("two.txt"), 1, false, false, false);
    QCOMPARE(selectionSpy.count(), 1);
    QCOMPARE(filesSpy.count(), 1);

    selection.handleSelection(QStringLiteral("two.txt"), 1, false, false, false);
    QCOMPARE(selectionSpy.count(), 1);
    QCOMPARE(filesSpy.count(), 1);
}

void SelectionControllerTest::snapshotCommitPreservesSignalOrderDuringReentrancy()
{
    DirectoryModel model;
    QVERIFY(model.applyEntries(selectionEntries(), 1));
    SelectionController selection(&model);
    QStringList events;
    bool reentered = false;
    connect(&selection, &SelectionController::selectedFileChanged, &selection, [&] {
        events.append(QStringLiteral("file"));
        if (!reentered && selection.selectedFile() == QStringLiteral("two.txt")) {
            reentered = true;
            selection.selectByName(QStringLiteral("three.txt"));
        }
    });
    connect(&selection, &SelectionController::selectedFilesChanged, &selection,
            [&] { events.append(QStringLiteral("files")); });
    connect(&selection, &SelectionController::selectedPathsChanged, &selection,
            [&] { events.append(QStringLiteral("paths")); });
    connect(&selection, &SelectionController::lastSelectedIndexChanged, &selection,
            [&] { events.append(QStringLiteral("index")); });
    connect(&selection, &SelectionController::selectionChanged, &selection,
            [&] { events.append(QStringLiteral("selection")); });

    selection.handleSelection(QStringLiteral("two.txt"), 1, false, false, false);

    QCOMPARE(selection.selectedFile(), QStringLiteral("three.txt"));
    QCOMPARE(selection.selectedPaths(), QStringList({QStringLiteral("/fixture/three.txt")}));
    QCOMPARE(events, QStringList({QStringLiteral("file"), QStringLiteral("file"),
                                  QStringLiteral("files"), QStringLiteral("paths"),
                                  QStringLiteral("index"), QStringLiteral("selection"),
                                  QStringLiteral("files"), QStringLiteral("paths"),
                                  QStringLiteral("index"), QStringLiteral("selection")}));
}

void SelectionControllerTest::selectsPendingPathAfterModelRefresh()
{
    DirectoryModel model;
    SelectionController selection(&model);
    selection.selectPathWhenAvailable(QStringLiteral("/fixture/two.txt"));

    QVERIFY(model.applyEntries(selectionEntries(), 1));

    QCOMPARE(selection.selectedPaths(), QStringList({QStringLiteral("/fixture/two.txt")}));
    QCOMPARE(selection.selectedFiles(), QStringList({QStringLiteral("two.txt")}));
    QCOMPARE(selection.selectedFile(), QStringLiteral("two.txt"));
}

void SelectionControllerTest::pendingSelectionReplacesPreviousSelectionAtomically()
{
    DirectoryModel model;
    QVERIFY(model.applyEntries(selectionEntries(), 1));
    SelectionController selection(&model);
    selection.selectByPath(QStringLiteral("/fixture/one.txt"));
    selection.selectPathWhenAvailable(QStringLiteral("/fixture/new.txt"));
    QSignalSpy selectionSpy(&selection, &SelectionController::selectionChanged);
    connect(&selection, &SelectionController::selectedFileChanged, this, [&selection] {
        QCOMPARE(selection.selectedFile(), QStringLiteral("new.txt"));
        QCOMPARE(selection.selectedPaths(), QStringList({QStringLiteral("/fixture/new.txt")}));
    });

    QVERIFY(model.applyEntries(
        {selectionEntry(QStringLiteral("new.txt"), QStringLiteral("/fixture/new.txt"))}, 2));

    QCOMPARE(selectionSpy.count(), 1);
    QCOMPARE(selection.lastSelectedIndex(), 0);
}

void SelectionControllerTest::discardsPendingSelectionOutsideCurrentFolder()
{
    DirectoryModel model;
    SelectionController selection(&model);
    selection.selectPathWhenAvailable(QStringLiteral("/previous/new.txt"));
    selection.discardPendingSelectOutside(QStringLiteral("/current"));
    QVERIFY(model.applyEntries(
        {selectionEntry(QStringLiteral("new.txt"), QStringLiteral("/previous/new.txt"))}, 1));
    QVERIFY(selection.selectedPaths().isEmpty());

    selection.selectPathWhenAvailable(QStringLiteral("/current/new.txt"));
    selection.discardPendingSelectOutside(QStringLiteral("/current/./"));
    QVERIFY(model.applyEntries(
        {selectionEntry(QStringLiteral("new.txt"), QStringLiteral("/current/new.txt"))}, 2));
    QCOMPARE(selection.selectedPaths(), QStringList({QStringLiteral("/current/new.txt")}));
}

void SelectionControllerTest::preservesUnicodeSelectionAcrossThumbnailUpdates()
{
    const QString name = QString::fromUtf8("ação-二-🌙.png");
    const QString path = QStringLiteral("/fixture/") + name;
    DirectoryModel model;
    QVERIFY(model.applyEntries({selectionEntry(name, path)}, 1));
    SelectionController selection(&model);
    selection.selectByPath(path);
    QSignalSpy selectionSpy(&selection, &SelectionController::selectionChanged);

    QVERIFY(model.updatePreview(path, QUrl(QStringLiteral("file:///cache/preview.png")), 1));

    QCOMPARE(selection.selectedFile(), name);
    QCOMPARE(selection.selectedFiles(), QStringList({name}));
    QCOMPARE(selection.selectedPaths(), QStringList({path}));
    QVERIFY(selection.isSelected(name));
    QVERIFY(selection.isPathSelected(path));
    QCOMPARE(selectionSpy.count(), 0);
}

void SelectionControllerTest::thumbnailUpdateClearsAnchorAfterLastItemIsDeselected()
{
    DirectoryModel model;
    QVERIFY(model.applyEntries(selectionEntries(), 1));
    SelectionController selection(&model);
    selection.handleSelection(QStringLiteral("one.txt"), 0, false, false, false);
    selection.handleSelection(QStringLiteral("one.txt"), 0, true, false, false);
    QVERIFY(selection.selectedPaths().isEmpty());
    QCOMPARE(selection.lastSelectedIndex(), 0);
    QSignalSpy indexSpy(&selection, &SelectionController::lastSelectedIndexChanged);
    QSignalSpy selectionSpy(&selection, &SelectionController::selectionChanged);

    QVERIFY(model.updatePreview(QStringLiteral("/fixture/one.txt"),
        QUrl(QStringLiteral("file:///cache/preview.png")), 1));

    QCOMPARE(selection.lastSelectedIndex(), -1);
    QCOMPARE(indexSpy.count(), 1);
    QCOMPARE(selectionSpy.count(), 1);
    selection.handleSelection(QStringLiteral("three.txt"), 2, false, true, false);
    QVERIFY(selection.selectedPaths().isEmpty());
}

void SelectionControllerTest::preservesLeadingUnicodeBomInFileNames()
{
    const QString name = QString(QChar(0xfeff)) + QStringLiteral("file.txt");
    const QString path = QStringLiteral("/fixture/") + name;
    DirectoryModel model;
    QVERIFY(model.applyEntries({selectionEntry(name, path)}, 1));
    SelectionController selection(&model);

    selection.selectByPath(path);

    QCOMPARE(selection.selectedFile(), name);
    QCOMPARE(selection.selectedFiles(), QStringList({name}));
    QCOMPARE(selection.selectedPaths(), QStringList({path}));
    QVERIFY(selection.isSelected(name));
}

void SelectionControllerTest::dropsUnresolvedRowSelectionAfterRefresh()
{
    DirectoryModel model;
    const auto entries = QVector<DirectoryEntry>({selectionEntry(QStringLiteral("unresolved"), {})});
    QVERIFY(model.applyEntries(entries, 1));
    SelectionController selection(&model);
    selection.selectByName(QStringLiteral("unresolved"));
    QCOMPARE(selection.selectedFile(), QStringLiteral("unresolved"));

    QVERIFY(model.applyEntries(entries, 2));

    QVERIFY(selection.selectedPaths().isEmpty());
    QVERIFY(selection.selectedFiles().isEmpty());
    QCOMPARE(selection.lastSelectedIndex(), -1);
}

void SelectionControllerTest::exposesFacadeToQmlEngine()
{
    FakeRustBackendClient client;
    DirectoryModel model;
    DirectoryWatchService watcher;
    NavigationController navigation(&client, &model, &watcher);
    SelectionController selection(&model);
    AppStateFacade facade(&navigation, &selection, &model);
    QVERIFY(model.applyEntries(selectionEntries(), 1));
    selection.selectByName(QStringLiteral("two.txt"));

    qmlRegisterSingletonInstance<AppStateFacade>(
        "Astrea.Explorer.Native.Test",
        1,
        0,
        "NativeAppState",
        &facade);
    QQmlEngine engine;
    QQmlComponent component(&engine);
    component.setData(
        QByteArrayLiteral(
            "import QtQml\n"
            "import Astrea.Explorer.Native.Test\n"
            "QtObject {\n"
            "    property bool modelAvailable: NativeAppState.fileModel !== null\n"
            "    property string selected: NativeAppState.selectedFile\n"
            "}"),
        QUrl(QStringLiteral("qrc:/selection-facade-smoke.qml")));
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));

    QObject *root = component.create();
    QVERIFY2(root != nullptr, qPrintable(component.errorString()));
    QCOMPARE(root->property("modelAvailable").toBool(), true);
    QCOMPARE(root->property("selected").toString(), QStringLiteral("two.txt"));
    delete root;
}

QTEST_MAIN(SelectionControllerTest)

#include "tst_selection_controller.moc"
