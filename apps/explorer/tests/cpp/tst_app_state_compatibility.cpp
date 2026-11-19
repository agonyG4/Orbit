#include <QFile>
#include <QDir>
#include <QCoreApplication>
#include <QEventLoop>
#include <QPointer>
#include <QQmlComponent>
#include <QQmlContext>
#include <QQmlError>
#include <QQmlEngine>
#include <QSignalSpy>
#include <QTimer>
#include <QGuiApplication>
#include <QQuickWindow>
#include <QWindow>
#include <QtTest>

#include <memory>

#include "backend/fake_backend_client.h"
#include "controllers/file_operations_controller.h"
#include "controllers/navigation_controller.h"
#include "controllers/selection_controller.h"
#include "models/directory_model.h"
#include "services/directory_watch_service.h"
#include "services/archive_operation_service.h"
#include "services/file_operation_service.h"
#include "services/filesystem_service.h"

#include "controllers/archive_controller.h"
#include "controllers/app_state_facade.h"

using namespace Astrea::Explorer::Native::Backend;

namespace {

QString readFile(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        return {};
    }
    return QString::fromUtf8(file.readAll());
}

// Offscreen activation is not guaranteed on the first request, so retry before sending key events.
bool activateWindow(QWindow *window)
{
    for (int attempt = 0; attempt < 3 && !window->isActive(); ++attempt) {
        window->requestActivate();
        QTest::qWaitForWindowActive(window, 500);
    }
    return window->isActive();
}

QObject *findLoaderObject(QObject *root)
{
    if (root == nullptr) {
        return nullptr;
    }
    if (QString::fromLatin1(root->metaObject()->className()).contains(QStringLiteral("Loader"))) {
        return root;
    }
    for (QObject *child : root->children()) {
        if (QObject *loader = findLoaderObject(child)) {
            return loader;
        }
    }
    return nullptr;
}

QObject *findLoaderWithItemSignal(QObject *root, const char *signalSignature)
{
    if (root == nullptr) {
        return nullptr;
    }
    if (QString::fromLatin1(root->metaObject()->className()).contains(QStringLiteral("Loader"))) {
        QObject *item = root->property("item").value<QObject *>();
        if (item != nullptr
            && item->metaObject()->indexOfSignal(
                   QMetaObject::normalizedSignature(signalSignature)) >= 0) {
            return root;
        }
    }
    for (QObject *child : root->children()) {
        if (QObject *loader = findLoaderWithItemSignal(child, signalSignature)) {
            return loader;
        }
    }
    return nullptr;
}

QObject *findObjectWithMethod(QObject *root, const char *methodSignature)
{
    if (root == nullptr) {
        return nullptr;
    }
    if (root->metaObject()->indexOfMethod(QMetaObject::normalizedSignature(methodSignature)) >= 0) {
        return root;
    }
    for (QObject *child : root->children()) {
        if (QObject *object = findObjectWithMethod(child, methodSignature)) {
            return object;
        }
    }
    return nullptr;
}

void processQmlEvents()
{
    QCoreApplication::sendPostedEvents();
    QCoreApplication::processEvents(QEventLoop::AllEvents);
}

DirectoryEntry bridgeEntry(const QString &name, const QString &path)
{
    DirectoryEntry entry;
    entry.fileName = name;
    entry.filePath = path;
    entry.fileUrl = QUrl::fromLocalFile(path);
    return entry;
}

struct ArchiveFacadeFixture final
{
    FakeRustBackendClient client;
    DirectoryModel model;
    DirectoryWatchService watcher;
    NavigationController navigation;
    SelectionController selection;
    Astrea::Explorer::Native::Services::ArchiveOperationService archiveService;
    ArchiveController archive;
    AppStateFacadeDependencies dependencies;
    std::unique_ptr<AppStateFacade> facade;

    ArchiveFacadeFixture()
        : navigation(&client, &model, &watcher)
        , selection(&model)
        , archiveService(&client)
        , archive(&archiveService, &navigation)
    {
        dependencies.navigation = &navigation;
        dependencies.selection = &selection;
        dependencies.model = &model;
        dependencies.archive = &archive;
        facade = std::make_unique<AppStateFacade>(dependencies);
    }
};

} // namespace

class AppStateCompatibilityTest final : public QObject
{
    Q_OBJECT

private slots:
    void directNativeBoundaryUsesRegisteredSingleton();
    void publicAppStateRequiresRegisteredNativeRuntime();
    void portalAndFileDialogPathsResolveThroughPublicAppState();
    void qmlAndNativeStatePropagateThroughNativeIdentity();
    void reactiveSelectionMembershipUpdatesAfterReplacement();
    void publicAppStateExposesNativeStateAfterPostLoadEvent();
    void appStatePublishesAggregateOperationSnapshots();
    void appStatePublishesArchiveOperationSnapshots();
    void archiveAdmissionRejectsExtractionDuringPasswordContinuation();
    void archiveAdmissionRejectsCompressionDuringPasswordContinuation();
    void archiveAdmissionRejectsExtractionDuringConflictContinuation();
    void archiveAdmissionRejectsCompressionDuringConflictContinuation();
    void archiveWorkflowOccupancyReportsAllStates();
    void normalFileViewsInstantiateContextMenus();
    void closedFileDialogDoesNotInstantiateBrowserView();
    void mainExtractionDialogLifecycleAndSignalPath();
    void fileDialogIsSeparateWindowAndRestoresMainFolder();
};

void AppStateCompatibilityTest::directNativeBoundaryUsesRegisteredSingleton()
{
    const QString qmlPath = QStringLiteral(ASTREA_EXPLORER_RUNTIME_ROOT)
        + QStringLiteral("/Apps/Explorer/AppState.qml");
    const QString appStateQml = readFile(qmlPath);
    QVERIFY2(!appStateQml.isEmpty(), qPrintable(qmlPath));
    QVERIFY(appStateQml.contains(QStringLiteral("import Astrea.Explorer.Native 1.0")));
    QVERIFY(appStateQml.contains(QStringLiteral("readonly property QtObject nativeAppState: NativeAppState")));
    QVERIFY(!appStateQml.contains(QStringLiteral("Loader")));
    QVERIFY(!appStateQml.contains(QStringLiteral("NativeAppStateAdapter")));
    QVERIFY(!appStateQml.contains(QStringLiteral("LegacyAppStateAdapter")));
    QVERIFY(!appStateQml.contains(QStringLiteral("StateModules.SelectionState")));
    QVERIFY(!appStateQml.contains(QStringLiteral("StateModules.NavigationState")));
    QVERIFY(!appStateQml.contains(QStringLiteral("StateModules.RecentState")));

    const QString applicationCpp = readFile(
        QStringLiteral(ASTREA_EXPLORER_NATIVE_SOURCE_ROOT)
        + QStringLiteral("/explorer_application.cpp"));
    QVERIFY2(!applicationCpp.isEmpty(), qPrintable(applicationCpp));
    QVERIFY(applicationCpp.contains(QStringLiteral("NativeAppState")));
    QVERIFY(!applicationCpp.contains(QStringLiteral("setContextProperty(QStringLiteral(\"AppState\")")));
    QVERIFY(!applicationCpp.contains(QStringLiteral("\"AppState\",\n        &appState")));
    const QString oldMarker = QStringLiteral("ASTREA_EXPLORER_") + QStringLiteral("NATIVE_RUNTIME");
    QVERIFY(!appStateQml.contains(oldMarker));
    QVERIFY(!applicationCpp.contains(oldMarker));
    QVERIFY(!applicationCpp.contains(QStringLiteral("astreaNativeAppStateAvailable")));
}

void AppStateCompatibilityTest::publicAppStateRequiresRegisteredNativeRuntime()
{
    QQmlEngine engine;
    // qt.conf includes the generated application module in normal imports.
    // Exclude it when checking the intentionally missing native runtime.
    QStringList importPaths = engine.importPathList();
    importPaths.removeAll(QDir::cleanPath(QStringLiteral(ASTREA_EXPLORER_RUNTIME_ROOT "/../..")));
    engine.setImportPathList(importPaths);
    engine.addImportPath(QStringLiteral(ASTREA_EXPLORER_RUNTIME_ROOT));
    const QString appStatePath = QStringLiteral(ASTREA_EXPLORER_RUNTIME_ROOT)
        + QStringLiteral("/Apps/Explorer/AppState.qml");
    QQmlComponent component(&engine, QUrl::fromLocalFile(appStatePath));
    QVERIFY(!component.isReady());
    QVERIFY(component.errorString().contains(QStringLiteral("Astrea.Explorer.Native")));
}

void AppStateCompatibilityTest::portalAndFileDialogPathsResolveThroughPublicAppState()
{
    FakeRustBackendClient client;
    DirectoryModel model;
    DirectoryWatchService watcher;
    NavigationController navigation(&client, &model, &watcher);
    SelectionController selection(&model);
    AppStateFacade facade(&navigation, &selection, &model);
    qmlRegisterSingletonInstance<AppStateFacade>(
        "Astrea.Explorer.Native", 1, 0, "NativeAppState", &facade);

    QQmlEngine engine;
    engine.addImportPath(QStringLiteral(ASTREA_EXPLORER_RUNTIME_ROOT));
    const QString runtimeRoot = QStringLiteral(ASTREA_EXPLORER_RUNTIME_ROOT)
        + QStringLiteral("/Apps/Explorer/");
    QQmlComponent fileDialog(&engine, QUrl::fromLocalFile(runtimeRoot + QStringLiteral("FileDialog.qml")));
    QVERIFY2(fileDialog.isReady(), qPrintable(fileDialog.errorString()));
    QQmlComponent portalDialog(
        &engine,
        QUrl::fromLocalFile(runtimeRoot + QStringLiteral("PortalDialog.qml")));
    QVERIFY2(portalDialog.isReady(), qPrintable(portalDialog.errorString()));

}

void AppStateCompatibilityTest::qmlAndNativeStatePropagateThroughNativeIdentity()
{
    FakeRustBackendClient client;
    DirectoryModel model;
    DirectoryWatchService watcher;
    NavigationController navigation(&client, &model, &watcher);
    SelectionController selection(&model);
    AppStateFacade facade(&navigation, &selection, &model);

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
            "import QtQml 2.15\n"
            "import Astrea.Explorer.Native.Test 1.0\n"
            "QtObject {\n"
            "    property string observedPath: NativeAppState.currentPath\n"
            "    property int observedCount: NativeAppState.fileModel.count\n"
            "    property string observedSelection: NativeAppState.selectedFile\n"
            "    property string observedError: NativeAppState.loadError\n"
            "    function requestNavigation(path) { return NativeAppState.navigateTo(path) }\n"
            "    function select(name) { NativeAppState.selectByName(name) }\n"
            "}"),
        QUrl(QStringLiteral("qrc:/app-state-compatibility.qml")));
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));

    QObject *root = component.create();
    QVERIFY2(root != nullptr, qPrintable(component.errorString()));

    QVERIFY(QMetaObject::invokeMethod(
        root,
        "requestNavigation",
        Q_ARG(QVariant, QVariant(QStringLiteral("/native-fixture")))));
    QCOMPARE(client.listRequests().size(), 1);
    QCOMPARE(client.listRequests().constFirst().path, QStringLiteral("/native-fixture"));
    const BackendRequestId requestId = 1;
    client.completeList(
        requestId,
        {bridgeEntry(QStringLiteral("one.txt"), QStringLiteral("/native-fixture/one.txt"))});
    QTRY_COMPARE(root->property("observedPath").toString(), QStringLiteral("/native-fixture"));
    QTRY_COMPARE(root->property("observedCount").toInt(), 1);

    QVERIFY(QMetaObject::invokeMethod(
        root,
        "select",
        Q_ARG(QVariant, QVariant(QStringLiteral("one.txt")))));
    QTRY_COMPARE(root->property("observedSelection").toString(), QStringLiteral("one.txt"));

    const BackendRequestId failedRequest = facade.navigateTo(QStringLiteral("/broken"));
    client.failRequest(
        failedRequest,
        QStringLiteral("backend_exit"),
        QStringLiteral("fixture navigation failed"));
    QTRY_COMPARE(
        root->property("observedError").toString(),
        QStringLiteral("fixture navigation failed"));

    delete root;
}

void AppStateCompatibilityTest::reactiveSelectionMembershipUpdatesAfterReplacement()
{
    FakeRustBackendClient client;
    DirectoryModel model;
    DirectoryWatchService watcher;
    NavigationController navigation(&client, &model, &watcher);
    SelectionController selection(&model);
    AppStateFacade facade(&navigation, &selection, &model);
    QVERIFY(model.applyEntries(
        {bridgeEntry(QStringLiteral("one.txt"), QStringLiteral("/fixture/one.txt")),
         bridgeEntry(QStringLiteral("two.txt"), QStringLiteral("/fixture/two.txt")),
         bridgeEntry(QStringLiteral("three.txt"), QStringLiteral("/fixture/three.txt"))},
        1));

    qmlRegisterSingletonInstance<AppStateFacade>(
        "Astrea.Explorer.Native",
        1,
        0,
        "NativeAppState",
        &facade);

    QQmlEngine engine;
    engine.addImportPath(QStringLiteral(ASTREA_EXPLORER_RUNTIME_ROOT));

    const QString appStatePath = QStringLiteral(ASTREA_EXPLORER_RUNTIME_ROOT)
        + QStringLiteral("/Apps/Explorer/AppState.qml");
    QQmlComponent appStateComponent(&engine, QUrl::fromLocalFile(appStatePath));
    QVERIFY2(appStateComponent.isReady(), qPrintable(appStateComponent.errorString()));
    QObject *appState = appStateComponent.create();
    QVERIFY2(appState != nullptr, qPrintable(appStateComponent.errorString()));
    QCOMPARE(appState->property("nativeAppState").value<QObject *>(), static_cast<QObject *>(&facade));

    engine.rootContext()->setContextProperty(QStringLiteral("AppStateUnderTest"), appState);
    QQmlComponent fixture(&engine);
    fixture.setData(
        QByteArrayLiteral(
            "import QtQml 2.15\n"
            "QtObject {\n"
            "    property string pathA: \"/fixture/one.txt\"\n"
            "    property string pathB: \"/fixture/two.txt\"\n"
            "    property string pathC: \"/fixture/three.txt\"\n"
            "    property bool aSelected: AppStateUnderTest.isPathSelected(pathA)\n"
            "    property bool bSelected: AppStateUnderTest.isPathSelected(pathB)\n"
            "    property bool cSelected: AppStateUnderTest.isPathSelected(pathC)\n"
            "    property bool aNameSelected: AppStateUnderTest.isSelected(\"one.txt\")\n"
            "    property bool bNameSelected: AppStateUnderTest.isSelected(\"two.txt\")\n"
            "    property bool cNameSelected: AppStateUnderTest.isSelected(\"three.txt\")\n"
            "}"),
        QUrl(QStringLiteral("qrc:/reactive-selection.qml")));
    QVERIFY2(fixture.isReady(), qPrintable(fixture.errorString()));
    QObject *root = fixture.create();
    QVERIFY2(root != nullptr, qPrintable(fixture.errorString()));

    selection.handleSelection(QStringLiteral("one.txt"), 0, false, false, false);
    QCOMPARE(selection.selectedPaths(), QStringList({QStringLiteral("/fixture/one.txt")}));
    QTRY_COMPARE_WITH_TIMEOUT(root->property("aSelected").toBool(), true, 1000);
    QTRY_COMPARE_WITH_TIMEOUT(root->property("bSelected").toBool(), false, 1000);
    QTRY_COMPARE_WITH_TIMEOUT(root->property("cSelected").toBool(), false, 1000);
    QTRY_COMPARE_WITH_TIMEOUT(root->property("aNameSelected").toBool(), true, 1000);
    QTRY_COMPARE_WITH_TIMEOUT(root->property("bNameSelected").toBool(), false, 1000);
    QTRY_COMPARE_WITH_TIMEOUT(root->property("cNameSelected").toBool(), false, 1000);

    selection.handleSelection(QStringLiteral("two.txt"), 1, false, false, false);
    QCOMPARE(selection.selectedPaths(), QStringList({QStringLiteral("/fixture/two.txt")}));
    QTRY_COMPARE_WITH_TIMEOUT(root->property("aSelected").toBool(), false, 1000);
    QTRY_COMPARE_WITH_TIMEOUT(root->property("bSelected").toBool(), true, 1000);
    QTRY_COMPARE_WITH_TIMEOUT(root->property("cSelected").toBool(), false, 1000);
    QTRY_COMPARE_WITH_TIMEOUT(root->property("aNameSelected").toBool(), false, 1000);
    QTRY_COMPARE_WITH_TIMEOUT(root->property("bNameSelected").toBool(), true, 1000);
    QTRY_COMPARE_WITH_TIMEOUT(root->property("cNameSelected").toBool(), false, 1000);

    selection.handleSelection(QStringLiteral("three.txt"), 2, false, false, false);
    QCOMPARE(selection.selectedPaths(), QStringList({QStringLiteral("/fixture/three.txt")}));
    QTRY_COMPARE_WITH_TIMEOUT(root->property("aSelected").toBool(), false, 1000);
    QTRY_COMPARE_WITH_TIMEOUT(root->property("bSelected").toBool(), false, 1000);
    QTRY_COMPARE_WITH_TIMEOUT(root->property("cSelected").toBool(), true, 1000);

    delete root;
    delete appState;
}

void AppStateCompatibilityTest::publicAppStateExposesNativeStateAfterPostLoadEvent()
{
    FakeRustBackendClient client;
    DirectoryModel model;
    DirectoryWatchService watcher;
    NavigationController navigation(&client, &model, &watcher);
    SelectionController selection(&model);
    AppStateFacade facade(&navigation, &selection, &model);

    qmlRegisterSingletonInstance<AppStateFacade>(
        "Astrea.Explorer.Native",
        1,
        0,
        "NativeAppState",
        &facade);

    QQmlEngine engine;
    engine.addImportPath(QStringLiteral(ASTREA_EXPLORER_RUNTIME_ROOT));
    const QString appStatePath = QStringLiteral(ASTREA_EXPLORER_RUNTIME_ROOT)
        + QStringLiteral("/Apps/Explorer/AppState.qml");
    QQmlComponent component(&engine, QUrl::fromLocalFile(appStatePath));
    if (!component.isReady()) {
        const QString error = component.errorString();
        QVERIFY2(false, qPrintable(error));
    }

    QObject *root = component.create();
    QVERIFY2(root != nullptr, qPrintable(component.errorString()));

    QCOMPARE(root->property("nativeAppState").value<QObject *>(), static_cast<QObject *>(&facade));

    QTimer::singleShot(0, root, [root]() {
        QMetaObject::invokeMethod(
            root,
            "navigateTo",
            Q_ARG(QVariant, QVariant(QStringLiteral("/public-fixture"))));
    });
    QTRY_COMPARE(client.listRequests().size(), 1);
    QCOMPARE(client.listRequests().constFirst().path, QStringLiteral("/public-fixture"));

    client.completeList(
        1,
        {bridgeEntry(QStringLiteral("public.txt"), QStringLiteral("/public-fixture/public.txt"))});
    QTRY_COMPARE(root->property("currentPath").toString(), QStringLiteral("/public-fixture"));
    QObject *publicModel = root->property("fileModel").value<QObject *>();
    QVERIFY(publicModel != nullptr);
    QTRY_COMPARE(publicModel->property("count").toInt(), 1);

    QVariantMap recentItem;
    recentItem.insert(QStringLiteral("fileName"), QStringLiteral("Recent application"));
    recentItem.insert(
        QStringLiteral("filePath"),
        QStringLiteral("/public-fixture/org.example.Recent.desktop"));
    recentItem.insert(QStringLiteral("fileKind"), QStringLiteral("Aplicativo"));
    recentItem.insert(QStringLiteral("fileIconName"), QStringLiteral("recent-application"));
    recentItem.insert(QStringLiteral("lastAccessed"), 9876);
    recentItem.insert(QStringLiteral("fileModified"), 9876);
    recentItem.insert(QStringLiteral("recentSource"), QStringLiteral("launch"));
    QVERIFY(facade.replaceFileModel(QVariantList {recentItem}));
    QTRY_COMPARE(publicModel->property("count").toInt(), 1);
    QVariantMap visibleRecent;
    QVERIFY(QMetaObject::invokeMethod(
        publicModel,
        "get",
        Q_RETURN_ARG(QVariantMap, visibleRecent),
        Q_ARG(int, 0)));
    QCOMPARE(
        visibleRecent.value(QStringLiteral("fileName")).toString(),
        QStringLiteral("Recent application"));
    QCOMPARE(
        visibleRecent.value(QStringLiteral("fileIconName")).toString(),
        QStringLiteral("recent-application"));
    QCOMPARE(visibleRecent.value(QStringLiteral("lastAccessed")).toLongLong(), 9876);

    QVariantMap existing;
    existing.insert(QStringLiteral("fileName"), QStringLiteral("public.txt"));
    existing.insert(QStringLiteral("filePath"), QStringLiteral("/public-fixture/public.txt"));
    existing.insert(QStringLiteral("fileKind"), QStringLiteral("TXT"));
    QVariantMap replacement;
    replacement.insert(QStringLiteral("fileName"), QStringLiteral("replacement.txt"));
    replacement.insert(QStringLiteral("filePath"), QStringLiteral("/public-fixture/replacement.txt"));
    replacement.insert(QStringLiteral("fileKind"), QStringLiteral("TXT"));
    QVERIFY(QMetaObject::invokeMethod(
        root,
        "replaceFileModel",
        Q_ARG(QVariant, QVariant(QVariantList {existing, replacement}))));
    QTRY_COMPARE(publicModel->property("count").toInt(), 2);
    QVERIFY(root->property("fileModelRevision").toInt() > 0);

    facade.selectByName(QStringLiteral("public.txt"));
    QTRY_COMPARE(root->property("selectedFile").toString(), QStringLiteral("public.txt"));

    facade.setShowHidden(true);
    QTRY_VERIFY(root->property("showHidden").toBool());

    delete root;
}

void AppStateCompatibilityTest::appStatePublishesAggregateOperationSnapshots()
{
    FakeRustBackendClient client;
    Astrea::Explorer::Native::Services::FileOperationService service(&client);
    FileOperationsController operations(&service);
    DirectoryModel model;
    DirectoryWatchService watcher;
    NavigationController navigation(&client, &model, &watcher);
    SelectionController selection(&model);
    AppStateFacadeDependencies dependencies;
    dependencies.navigation = &navigation;
    dependencies.selection = &selection;
    dependencies.model = &model;
    dependencies.fileOperations = &operations;
    AppStateFacade facade(dependencies);
    QCOMPARE(facade.property("fileOperationsController").value<QObject *>(), &operations);

    qmlRegisterSingletonInstance<AppStateFacade>(
        "Astrea.Explorer.Native",
        1,
        0,
        "NativeAppState",
        &facade);

    QQmlEngine engine;
    engine.addImportPath(QStringLiteral(ASTREA_EXPLORER_RUNTIME_ROOT));
    const QString appStatePath = QStringLiteral(ASTREA_EXPLORER_RUNTIME_ROOT)
        + QStringLiteral("/Apps/Explorer/AppState.qml");
    QQmlComponent component(&engine, QUrl::fromLocalFile(appStatePath));
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    QObject *appState = component.create();
    QVERIFY2(appState != nullptr, qPrintable(component.errorString()));
    QObject *fileOps = appState->property("fileOps").value<QObject *>();
    QVERIFY(fileOps != nullptr);

    QSignalSpy fileSpy(fileOps, SIGNAL(fileOperationChanged(QVariant)));
    QSignalSpy archiveSpy(fileOps, SIGNAL(archiveOperationChanged(QVariant)));
    const BackendRequestId requestId = operations.transferFiles(
        {QStringLiteral("/tmp/source.txt")},
        QStringLiteral("/tmp/destination"),
        QStringLiteral("copy"));
    QVERIFY(requestId > 0);
    QTRY_COMPARE(fileSpy.count(), 1);
    QCOMPARE(fileSpy.at(0).at(0).toMap().value(QStringLiteral("running")).toBool(), true);
    QCOMPARE(fileSpy.at(0).at(0).toMap().value(QStringLiteral("state")).toString(), QStringLiteral("running"));

    FileOperationProgress progress;
    progress.requestId = requestId;
    progress.doneCount = 1;
    progress.totalCount = 2;
    progress.percent = 50;
    progress.fileName = QStringLiteral("source.txt");
    client.completeFileOperationProgress(requestId, progress);
    QTRY_COMPARE(fileSpy.count(), 2);
    QCOMPARE(fileSpy.at(1).at(0).toMap().value(QStringLiteral("percent")).toInt(), 50);
    QCOMPARE(fileSpy.at(1).at(0).toMap().value(QStringLiteral("running")).toBool(), true);

    FileOperationResult result;
    result.requestId = requestId;
    result.ok = true;
    result.doneCount = 2;
    result.totalCount = 2;
    result.percent = 100;
    client.completeFileOperation(requestId, result);
    QTRY_COMPARE(fileSpy.count(), 3);
    QCOMPARE(fileSpy.at(2).at(0).toMap().value(QStringLiteral("running")).toBool(), false);
    QCOMPARE(fileSpy.at(2).at(0).toMap().value(QStringLiteral("state")).toString(), QStringLiteral("success"));
    QCOMPARE(archiveSpy.count(), 0);

    delete appState;
}

void AppStateCompatibilityTest::appStatePublishesArchiveOperationSnapshots()
{
    FakeRustBackendClient client;
    DirectoryModel model;
    DirectoryWatchService watcher;
    NavigationController navigation(&client, &model, &watcher);
    SelectionController selection(&model);
    Astrea::Explorer::Native::Services::ArchiveOperationService archiveService(&client);
    ArchiveController archive(&archiveService, &navigation);
    AppStateFacadeDependencies dependencies;
    dependencies.navigation = &navigation;
    dependencies.selection = &selection;
    dependencies.model = &model;
    dependencies.archive = &archive;
    AppStateFacade facade(dependencies);

    qmlRegisterSingletonInstance<AppStateFacade>(
        "Astrea.Explorer.Native",
        1,
        0,
        "NativeAppState",
        &facade);

    QQmlEngine engine;
    engine.addImportPath(QStringLiteral(ASTREA_EXPLORER_RUNTIME_ROOT));
    const QString appStatePath = QStringLiteral(ASTREA_EXPLORER_RUNTIME_ROOT)
        + QStringLiteral("/Apps/Explorer/AppState.qml");
    QQmlComponent component(&engine, QUrl::fromLocalFile(appStatePath));
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    QObject *appState = component.create();
    QVERIFY2(appState != nullptr, qPrintable(component.errorString()));
    QObject *fileOps = appState->property("fileOps").value<QObject *>();
    QVERIFY(fileOps != nullptr);

    QSignalSpy archiveSpy(fileOps, SIGNAL(archiveOperationChanged(QVariant)));
    facade.startArchiveExtraction(QStringLiteral("/tmp/source.zip"), QStringLiteral("expanded"));
    QTRY_COMPARE(archiveSpy.count(), 1);
    const QVariantMap started = archiveSpy.at(0).at(0).toMap();
    QCOMPARE(started.value(QStringLiteral("running")).toBool(), true);
    QCOMPARE(started.value(QStringLiteral("progress")).toDouble(), 0.0);
    QCOMPARE(started.value(QStringLiteral("percent")).toInt(), 0);
    QCOMPARE(started.value(QStringLiteral("doneCount")).toInt(), 0);
    QCOMPARE(started.value(QStringLiteral("totalCount")).toInt(), 0);
    QCOMPARE(started.value(QStringLiteral("status")).toString(), QStringLiteral("Extracting..."));
    QCOMPARE(started.value(QStringLiteral("state")).toString(), QStringLiteral("running"));
    QCOMPARE(
        started.value(QStringLiteral("destination")).toString(),
        facade.archiveExtractionDestination());

    ArchiveOperationResult success;
    success.operation = QStringLiteral("extract");
    success.state = QStringLiteral("success");
    success.destination = QStringLiteral("/tmp/actual-expanded");
    success.progress = 1.0;
    success.percent = 100;
    success.doneCount = 1;
    success.totalCount = 1;
    client.completeArchiveOperation(1, success);
    QTRY_COMPARE(archiveSpy.count(), 2);
    const QVariantMap completed = archiveSpy.at(1).at(0).toMap();
    QCOMPARE(completed.value(QStringLiteral("running")).toBool(), false);
    QCOMPARE(completed.value(QStringLiteral("progress")).toDouble(), 1.0);
    QCOMPARE(completed.value(QStringLiteral("percent")).toInt(), 100);
    QCOMPARE(completed.value(QStringLiteral("doneCount")).toInt(), 1);
    QCOMPARE(completed.value(QStringLiteral("totalCount")).toInt(), 1);
    QCOMPARE(completed.value(QStringLiteral("error")).toString(), QString());
    QCOMPARE(completed.value(QStringLiteral("state")).toString(), QStringLiteral("success"));
    QCOMPARE(
        completed.value(QStringLiteral("destination")).toString(),
        QStringLiteral("/tmp/actual-expanded"));

    const QString runtimeRoot = QStringLiteral(ASTREA_EXPLORER_RUNTIME_ROOT)
        + QStringLiteral("/Apps/Explorer/");
    const QString fileOperationsStatePath = runtimeRoot
        + QStringLiteral("state/FileOperationsState.qml");
    const QString presenterPath = runtimeRoot
        + QStringLiteral("components/operations/OperationProgressPresenter.qml");
    QQmlComponent pipelineComponent(&engine);
    pipelineComponent.setData(
        QStringLiteral(
            "import QtQuick 2.15\n"
            "import QtQml 2.15\n"
            "Item {\n"
            "    Loader {\n"
            "        id: stateLoader\n"
            "        source: \"%1\"\n"
            "        onLoaded: item.app = AppStateUnderTest\n"
            "    }\n"
            "    Loader {\n"
            "        id: presenterLoader\n"
            "        source: \"%2\"\n"
            "        onLoaded: {\n"
            "            item.operationState = stateLoader.item\n"
            "            item.minimumRunningDisplayMs = 0\n"
            "            item.successHoldMs = 1000\n"
            "            item.fadeOutMs = 20\n"
            "        }\n"
            "    }\n"
            "    property QtObject pipelineState: stateLoader.item\n"
            "    property QtObject pipelinePresenter: presenterLoader.item\n"
            "    onPipelineStateChanged: if (pipelinePresenter) pipelinePresenter.operationState = pipelineState\n"
            "    onPipelinePresenterChanged: if (pipelinePresenter) pipelinePresenter.operationState = pipelineState\n"
            "}")
            .arg(QUrl::fromLocalFile(fileOperationsStatePath).toString())
            .arg(QUrl::fromLocalFile(presenterPath).toString())
            .toUtf8(),
        QUrl(QStringLiteral("qrc:/archive-operation-pipeline.qml")));
    QVERIFY2(pipelineComponent.isReady(), qPrintable(pipelineComponent.errorString()));
    engine.rootContext()->setContextProperty(QStringLiteral("AppStateUnderTest"), appState);
    QObject *pipeline = pipelineComponent.create();
    QVERIFY2(pipeline != nullptr, qPrintable(pipelineComponent.errorString()));
    QObject *pipelinePresenter = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT(
        (pipelinePresenter = pipeline->property("pipelinePresenter").value<QObject *>()) != nullptr,
        1000);
    QObject *pipelineState = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT(
        (pipelineState = pipeline->property("pipelineState").value<QObject *>()) != nullptr,
        1000);
    QTRY_VERIFY_WITH_TIMEOUT(
        pipelineState->property("bridge").value<QObject *>() != nullptr,
        1000);
    QSignalSpy pipelineArchiveSpy(pipelineState, SIGNAL(archiveOperationChanged(QVariant)));

    QCOMPARE(
        pipelineState->property("archivePasswordError").toString(),
        appState->property("archivePasswordError").toString());
    QCOMPARE(
        pipelineState->property("archiveConflictVisible").toBool(),
        appState->property("archiveConflictVisible").toBool());
    QCOMPARE(
        pipelineState->property("archiveConflictDestination").toString(),
        appState->property("archiveConflictDestination").toString());
    QCOMPARE(
        pipelineState->property("archiveConflictName").toString(),
        appState->property("archiveConflictName").toString());
    QCOMPARE(
        pipelineState->property("appImageInstallRunning").toBool(),
        appState->property("appImageInstallRunning").toBool());
    QCOMPARE(
        pipelineState->property("wallpaperApplyRunning").toBool(),
        appState->property("wallpaperApplyRunning").toBool());

    facade.startFolderCompression(QStringLiteral("/tmp/folder"), QStringLiteral("zip"));
    QTRY_COMPARE(archiveSpy.count(), 3);
    QTRY_COMPARE(pipelineArchiveSpy.count(), 1);
    QTRY_COMPARE(pipelinePresenter->property("activeKind").toString(), QStringLiteral("archive"));
    QCOMPARE(pipelinePresenter->property("phase").toString(), QStringLiteral("running"));
    QCOMPARE(pipelinePresenter->property("indeterminate").toBool(), true);
    const BackendRequestId compressionRequestId = 2;
    ArchiveOperationResult compressionSuccess;
    compressionSuccess.operation = QStringLiteral("create");
    compressionSuccess.state = QStringLiteral("success");
    compressionSuccess.destination = QStringLiteral("/tmp/folder.zip");
    compressionSuccess.progress = 1.0;
    compressionSuccess.percent = 100;
    compressionSuccess.doneCount = 1;
    compressionSuccess.totalCount = 1;
    client.completeArchiveOperation(compressionRequestId, compressionSuccess);
    QTRY_COMPARE(archiveSpy.count(), 4);
    QTRY_VERIFY(!facade.archiveExtractionRunning());
    QTRY_COMPARE(pipelinePresenter->property("phase").toString(), QStringLiteral("terminal"));
    QCOMPARE(pipelinePresenter->property("title").toString(), QStringLiteral("Completed"));
    QCOMPARE(pipelinePresenter->property("percent").toInt(), 100);

    facade.startArchiveExtraction(QStringLiteral("/tmp/failing.zip"), QStringLiteral("failed"));
    QTRY_COMPARE(archiveSpy.count(), 5);
    const BackendRequestId failedRequestId = 3;
    ArchiveOperationResult failedResult;
    failedResult.operation = QStringLiteral("extract");
    failedResult.state = QStringLiteral("provider-failed");
    failedResult.errorMessage = QStringLiteral("archive destination is not writable");
    client.completeArchiveOperation(failedRequestId, failedResult);
    QTRY_COMPARE(archiveSpy.count(), 6);
    const QVariantMap failed = archiveSpy.at(5).at(0).toMap();
    QCOMPARE(failed.value(QStringLiteral("running")).toBool(), false);
    QCOMPARE(failed.value(QStringLiteral("progress")).toDouble(), 0.0);
    QCOMPARE(failed.value(QStringLiteral("percent")).toInt(), 0);
    QCOMPARE(failed.value(QStringLiteral("error")).toString(), QStringLiteral("archive destination is not writable"));
    QCOMPARE(failed.value(QStringLiteral("status")).toString(), QStringLiteral("Failed"));

    fileOps->setProperty("archivePassword", QStringLiteral("secret"));
    facade.startArchiveExtraction(QStringLiteral("/tmp/cancelled.zip"), QStringLiteral("cancelled"));
    QTRY_COMPARE(archiveSpy.count(), 7);
    QTRY_COMPARE(pipelinePresenter->property("phase").toString(), QStringLiteral("running"));
    facade.cancelArchiveOperation();
    ArchiveOperationResult cancelled;
    cancelled.operation = QStringLiteral("extract");
    cancelled.state = QStringLiteral("cancelled");
    client.completeArchiveOperation(4, cancelled);
    QTRY_COMPARE(archiveSpy.count(), 8);
    const QVariantMap cancelledSnapshot = archiveSpy.at(7).at(0).toMap();
    QCOMPARE(cancelledSnapshot.value(QStringLiteral("state")).toString(), QStringLiteral("cancelled"));
    QCOMPARE(cancelledSnapshot.value(QStringLiteral("status")).toString(), QStringLiteral("Cancelled"));
    QTRY_COMPARE(pipelinePresenter->property("phase").toString(), QStringLiteral("terminal"));
    QCOMPARE(pipelinePresenter->property("title").toString(), QStringLiteral("Cancelled"));
    QVERIFY(!pipelinePresenter->property("failed").toBool());
    QCOMPARE(fileOps->property("archivePassword").toString(), QString());

    delete pipeline;
    delete appState;
}

void AppStateCompatibilityTest::archiveAdmissionRejectsExtractionDuringPasswordContinuation()
{
    ArchiveFacadeFixture fixture;
    fixture.facade->startArchiveExtraction(QStringLiteral("/tmp/pending.zip"), QStringLiteral("pending"));
    ArchiveOperationResult passwordRequired;
    passwordRequired.operation = QStringLiteral("extract");
    passwordRequired.state = QStringLiteral("password-required");
    fixture.client.completeArchiveOperation(1, passwordRequired);
    const int revision = fixture.archive.stateRevision();
    const int requestCount = fixture.client.archiveOperationRequests().size();

    fixture.facade->startArchiveExtraction(
        QStringLiteral("/tmp/replacement.zip"), QStringLiteral("replacement"));

    QCOMPARE(fixture.archive.stateRevision(), revision);
    QCOMPARE(fixture.client.archiveOperationRequests().size(), requestCount);
    QVERIFY(fixture.facade->property("archiveWorkflowOccupied").toBool());
}

void AppStateCompatibilityTest::archiveAdmissionRejectsCompressionDuringPasswordContinuation()
{
    ArchiveFacadeFixture fixture;
    fixture.facade->startArchiveExtraction(QStringLiteral("/tmp/pending.zip"), QStringLiteral("pending"));
    ArchiveOperationResult passwordRequired;
    passwordRequired.operation = QStringLiteral("extract");
    passwordRequired.state = QStringLiteral("password-required");
    fixture.client.completeArchiveOperation(1, passwordRequired);
    const int revision = fixture.archive.stateRevision();
    const int requestCount = fixture.client.archiveOperationRequests().size();

    fixture.facade->startFolderCompression(QStringLiteral("/tmp/replacement"), QStringLiteral("zip"));

    QCOMPARE(fixture.archive.stateRevision(), revision);
    QCOMPARE(fixture.client.archiveOperationRequests().size(), requestCount);
    QVERIFY(fixture.facade->property("archiveWorkflowOccupied").toBool());
}

void AppStateCompatibilityTest::archiveAdmissionRejectsExtractionDuringConflictContinuation()
{
    ArchiveFacadeFixture fixture;
    fixture.facade->startArchiveExtraction(QStringLiteral("/tmp/pending.zip"), QStringLiteral("pending"));
    ArchiveOperationResult conflict;
    conflict.operation = QStringLiteral("extract");
    conflict.state = QStringLiteral("destination-conflict");
    conflict.destination = QStringLiteral("/tmp/pending");
    fixture.client.completeArchiveOperation(1, conflict);
    const int revision = fixture.archive.stateRevision();
    const int requestCount = fixture.client.archiveOperationRequests().size();

    fixture.facade->startArchiveExtraction(
        QStringLiteral("/tmp/replacement.zip"), QStringLiteral("replacement"));

    QCOMPARE(fixture.archive.stateRevision(), revision);
    QCOMPARE(fixture.client.archiveOperationRequests().size(), requestCount);
    QVERIFY(fixture.facade->property("archiveWorkflowOccupied").toBool());
}

void AppStateCompatibilityTest::archiveAdmissionRejectsCompressionDuringConflictContinuation()
{
    ArchiveFacadeFixture fixture;
    fixture.facade->startArchiveExtraction(QStringLiteral("/tmp/pending.zip"), QStringLiteral("pending"));
    ArchiveOperationResult conflict;
    conflict.operation = QStringLiteral("extract");
    conflict.state = QStringLiteral("destination-conflict");
    conflict.destination = QStringLiteral("/tmp/pending");
    fixture.client.completeArchiveOperation(1, conflict);
    const int revision = fixture.archive.stateRevision();
    const int requestCount = fixture.client.archiveOperationRequests().size();

    fixture.facade->startFolderCompression(QStringLiteral("/tmp/replacement"), QStringLiteral("zip"));

    QCOMPARE(fixture.archive.stateRevision(), revision);
    QCOMPARE(fixture.client.archiveOperationRequests().size(), requestCount);
    QVERIFY(fixture.facade->property("archiveWorkflowOccupied").toBool());
}

void AppStateCompatibilityTest::archiveWorkflowOccupancyReportsAllStates()
{
    ArchiveFacadeFixture fixture;
    QVERIFY(!fixture.facade->property("archiveWorkflowOccupied").toBool());

    fixture.facade->startArchiveExtraction(QStringLiteral("/tmp/pending.zip"), QStringLiteral("pending"));
    QVERIFY(fixture.facade->property("archiveWorkflowOccupied").toBool());
    ArchiveOperationResult passwordRequired;
    passwordRequired.operation = QStringLiteral("extract");
    passwordRequired.state = QStringLiteral("password-required");
    fixture.client.completeArchiveOperation(1, passwordRequired);
    QVERIFY(fixture.facade->property("archiveWorkflowOccupied").toBool());
    fixture.facade->cancelArchivePassword();
    fixture.facade->startArchiveExtraction(QStringLiteral("/tmp/pending.zip"), QStringLiteral("pending"));
    ArchiveOperationResult conflict;
    conflict.operation = QStringLiteral("extract");
    conflict.state = QStringLiteral("destination-conflict");
    fixture.client.completeArchiveOperation(2, conflict);
    QVERIFY(fixture.facade->property("archiveWorkflowOccupied").toBool());
}

void AppStateCompatibilityTest::normalFileViewsInstantiateContextMenus()
{
    FakeRustBackendClient client;
    DirectoryModel model;
    DirectoryWatchService watcher;
    NavigationController navigation(&client, &model, &watcher);
    SelectionController selection(&model);
    AppStateFacade facade(&navigation, &selection, &model);

    qmlRegisterSingletonInstance<AppStateFacade>(
        "Astrea.Explorer.Native", 1, 0, "NativeAppState", &facade);

    QQmlEngine engine;
    engine.addImportPath(QStringLiteral(ASTREA_EXPLORER_RUNTIME_ROOT));
    QStringList qmlWarnings;
    QObject::connect(
        &engine,
        &QQmlEngine::warnings,
        [&qmlWarnings](const QList<QQmlError> &warnings) {
            for (const QQmlError &warning : warnings) {
                qmlWarnings.append(warning.toString());
            }
        });
    const QString runtimeRoot = QStringLiteral(ASTREA_EXPLORER_RUNTIME_ROOT)
        + QStringLiteral("/Apps/Explorer/");

    for (const QString &viewName : {QStringLiteral("FileListView.qml"),
                                    QStringLiteral("FileIconView.qml")}) {
        QQmlComponent component(
            &engine,
            QUrl::fromLocalFile(runtimeRoot + QStringLiteral("components/views/") + viewName));
        QVERIFY2(component.isReady(), qPrintable(component.errorString()));

        QObject *view = component.create();
        QVERIFY2(view != nullptr, qPrintable(component.errorString()));
        QTest::qWait(0);

        QObject *loader = findLoaderObject(view);
        QVERIFY2(loader != nullptr, qPrintable(viewName + QStringLiteral(" has no context-menu Loader")));
        QTRY_VERIFY_WITH_TIMEOUT(loader->property("item").value<QObject *>() != nullptr, 1000);
        const QString loaderDetails = viewName
            + QStringLiteral(" did not create its context menu (active=")
            + (loader->property("active").toBool() ? QStringLiteral("true") : QStringLiteral("false"))
            + QStringLiteral(", status=")
            + QString::number(loader->property("status").toInt())
            + QStringLiteral(", warnings=")
            + qmlWarnings.join(QStringLiteral(" | "))
            + QStringLiteral(")");
        QVERIFY2(loader->property("item").value<QObject *>() != nullptr, qPrintable(loaderDetails));
        for (const QString &warning : qmlWarnings) {
            const bool lifecycleWarning = warning.contains(QStringLiteral("Loader"), Qt::CaseInsensitive)
                || warning.contains(QStringLiteral("recurs"), Qt::CaseInsensitive);
            QVERIFY2(!lifecycleWarning, qPrintable(warning));
        }
        QVERIFY(
            view->metaObject()->indexOfSignal(
                QMetaObject::normalizedSignature("extractToRequested(QString)")) >= 0);

        delete view;
    }
}

void AppStateCompatibilityTest::closedFileDialogDoesNotInstantiateBrowserView()
{
    FakeRustBackendClient client;
    DirectoryModel model;
    DirectoryWatchService watcher;
    NavigationController navigation(&client, &model, &watcher);
    SelectionController selection(&model);
    AppStateFacade facade(&navigation, &selection, &model);

    qmlRegisterSingletonInstance<AppStateFacade>(
        "Astrea.Explorer.Native", 1, 0, "NativeAppState", &facade);

    QQmlEngine engine;
    engine.addImportPath(QStringLiteral(ASTREA_EXPLORER_RUNTIME_ROOT));
    const QString fileDialogPath = QStringLiteral(ASTREA_EXPLORER_RUNTIME_ROOT)
        + QStringLiteral("/Apps/Explorer/FileDialog.qml");
    QQmlComponent component(&engine, QUrl::fromLocalFile(fileDialogPath));
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));

    QObject *dialog = component.create();
    QVERIFY2(dialog != nullptr, qPrintable(component.errorString()));
    QTest::qWait(0);

    QObject *loader = findLoaderObject(dialog);
    QVERIFY(loader != nullptr);
    QVERIFY(!dialog->property("visible").toBool());
    QVERIFY(!loader->property("active").toBool());
    QVERIFY(loader->property("item").value<QObject *>() == nullptr);

    delete dialog;
}

void AppStateCompatibilityTest::mainExtractionDialogLifecycleAndSignalPath()
{
    ArchiveFacadeFixture fixture;
    fixture.navigation.navigateTo(QStringLiteral("/tmp"));

    qmlRegisterSingletonInstance<AppStateFacade>(
        "Astrea.Explorer.Native", 1, 0, "NativeAppState", fixture.facade.get());

    QQmlEngine engine;
    engine.addImportPath(QStringLiteral(ASTREA_EXPLORER_RUNTIME_ROOT));
    const QString mainPath = QStringLiteral(ASTREA_EXPLORER_RUNTIME_ROOT)
        + QStringLiteral("/Apps/Explorer/Main.qml");
    QQmlComponent component(&engine, QUrl::fromLocalFile(mainPath));
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));

    QObject *main = component.create();
    QVERIFY2(main != nullptr, qPrintable(component.errorString()));
    QPointer<QObject> mainGuard(main);
    processQmlEvents();

    const char *extractSignal = "extractToRequested(QString)";
    QObject *mainViewLoader = findLoaderWithItemSignal(main, extractSignal);
    QVERIFY(mainViewLoader != nullptr);
    QObject *view = mainViewLoader->property("item").value<QObject *>();
    QVERIFY(view != nullptr);
    QVERIFY(QString::fromLatin1(view->metaObject()->className()).contains(QStringLiteral("File")));
    QSignalSpy viewExtractSpy(view, SIGNAL(extractToRequested(QString)));
    QVERIFY(viewExtractSpy.isValid());

    QObject *contextMenuLoader = findLoaderWithItemSignal(view, extractSignal);
    QVERIFY(contextMenuLoader != nullptr);
    QObject *contextMenu = contextMenuLoader->property("item").value<QObject *>();
    QVERIFY(contextMenu != nullptr);
    QVERIFY(QString::fromLatin1(contextMenu->metaObject()->className()).contains(QStringLiteral("FileContextMenu")));

    QObject *dialog = findObjectWithMethod(main, "openDialog()");
    QVERIFY(dialog != nullptr);
    QPointer<QObject> dialogGuard(dialog);
    QObject *dialogBrowserLoader = findLoaderObject(dialog);
    QVERIFY(dialogBrowserLoader != nullptr);
    QVERIFY(!dialog->property("visible").toBool());
    QVERIFY(!dialogBrowserLoader->property("active").toBool());
    QVERIFY(dialogBrowserLoader->property("item").value<QObject *>() == nullptr);
    QVERIFY(!fixture.facade->property("dialogActive").toBool());
    QVERIFY(main->property("pendingExtractionPath").toString().isEmpty());

    const QString sourcePath = QStringLiteral("/tmp/example.zip");
    QVERIFY(QMetaObject::invokeMethod(
        contextMenu,
        "extractToRequested",
        Q_ARG(QString, sourcePath)));
    QCOMPARE(viewExtractSpy.count(), 1);
    QCOMPARE(viewExtractSpy.at(0).at(0).toString(), sourcePath);
    processQmlEvents();

    QVERIFY(!mainGuard.isNull());
    QVERIFY(!dialogGuard.isNull());
    QVERIFY(fixture.facade->property("dialogActive").toBool());
    QVERIFY(dialog->property("visible").toBool());
    QVERIFY(main->property("pendingExtractionPath").toString() == sourcePath);
    QVERIFY(!contextMenuLoader->property("active").toBool());
    QVERIFY(contextMenuLoader->property("item").value<QObject *>() == nullptr);
    QVERIFY(dialogBrowserLoader->property("active").toBool());
    QVERIFY(dialogBrowserLoader->property("item").value<QObject *>() != nullptr);

    QVERIFY(QMetaObject::invokeMethod(dialog, "reject"));
    processQmlEvents();

    QVERIFY(!dialogGuard.isNull());
    QVERIFY(!dialog->property("visible").toBool());
    QVERIFY(!fixture.facade->property("dialogActive").toBool());
    QVERIFY(main->property("pendingExtractionPath").toString().isEmpty());
    QVERIFY(contextMenuLoader->property("active").toBool());
    QVERIFY(contextMenuLoader->property("item").value<QObject *>() != nullptr);
    QVERIFY(!dialogBrowserLoader->property("active").toBool());
    QVERIFY(dialogBrowserLoader->property("item").value<QObject *>() == nullptr);

    contextMenu = contextMenuLoader->property("item").value<QObject *>();
    QVERIFY(contextMenu != nullptr);
    const int requestCount = fixture.client.archiveOperationRequests().size();
    QVERIFY(QMetaObject::invokeMethod(
        contextMenu,
        "extractToRequested",
        Q_ARG(QString, sourcePath)));
    processQmlEvents();

    QVERIFY(fixture.facade->property("dialogActive").toBool());
    const QString destinationPath = QStringLiteral("/tmp/example-destination");
    fixture.navigation.navigateTo(destinationPath);
    processQmlEvents();
    QVERIFY(QMetaObject::invokeMethod(dialog, "chooseCurrentSelection"));
    processQmlEvents();

    QVERIFY(!dialog->property("visible").toBool());
    QVERIFY(!dialogGuard.isNull());
    QVERIFY(!fixture.facade->property("dialogActive").toBool());
    QVERIFY(main->property("pendingExtractionPath").toString().isEmpty());
    QCOMPARE(fixture.client.archiveOperationRequests().size(), requestCount + 1);
    const ArchiveOperationRequest request = fixture.client.archiveOperationRequests().constLast();
    QCOMPARE(request.kind, QStringLiteral("extract"));
    QCOMPARE(request.archivePath, sourcePath);
    QCOMPARE(request.destination, destinationPath);
    QCOMPARE(request.destinationMode, QStringLiteral("auto"));
    QCOMPARE(request.conflictPolicy, QStringLiteral("keep-both"));

    delete main;
}

void AppStateCompatibilityTest::fileDialogIsSeparateWindowAndRestoresMainFolder()
{
    ArchiveFacadeFixture fixture;
    const QString mainFolder = QStringLiteral("/tmp");
    const QString pickedFolder = QStringLiteral("/tmp/example-destination");
    fixture.navigation.navigateTo(mainFolder);

    qmlRegisterSingletonInstance<AppStateFacade>(
        "Astrea.Explorer.Native", 1, 0, "NativeAppState", fixture.facade.get());

    QQmlEngine engine;
    engine.addImportPath(QStringLiteral(ASTREA_EXPLORER_RUNTIME_ROOT));
    const QString mainPath = QStringLiteral(ASTREA_EXPLORER_RUNTIME_ROOT)
        + QStringLiteral("/Apps/Explorer/Main.qml");
    QQmlComponent component(&engine, QUrl::fromLocalFile(mainPath));
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));

    QObject *main = component.create();
    QVERIFY2(main != nullptr, qPrintable(component.errorString()));
    QPointer<QObject> mainGuard(main);
    processQmlEvents();

    auto *mainWindow = qobject_cast<QQuickWindow *>(main);
    QVERIFY(mainWindow != nullptr);
    QObject *dialog = findObjectWithMethod(main, "openDialog()");
    QVERIFY(dialog != nullptr);
    QSignalSpy acceptedSpy(dialog, SIGNAL(accepted()));
    QSignalSpy rejectedSpy(dialog, SIGNAL(rejected()));
    QSignalSpy closedSpy(dialog, SIGNAL(closed()));
    QSignalSpy fileChosenSpy(dialog, SIGNAL(fileChosen(QString,QString)));
    QVERIFY(acceptedSpy.isValid() && rejectedSpy.isValid() && closedSpy.isValid() && fileChosenSpy.isValid());

    // Session 1: the picker opens as its own window, then Escape cancels it.
    QVERIFY(QMetaObject::invokeMethod(
        main, "requestExtractionDestination", Q_ARG(QVariant, QVariant(QStringLiteral("/tmp/example.zip")))));
    processQmlEvents();

    QQuickWindow *picker = nullptr;
    for (QWindow *window : QGuiApplication::allWindows()) {
        if (window->title() == QStringLiteral("Extract archive to\u2026"))
            picker = qobject_cast<QQuickWindow *>(window);
    }
    QVERIFY(picker != nullptr);
    QVERIFY(picker != mainWindow);
    QCOMPARE(picker->transientParent(), mainWindow);
    QCOMPARE(picker->modality(), Qt::WindowModal);
    QVERIFY((picker->flags() & Qt::Dialog) == Qt::Dialog);
    QCOMPARE(picker->title(), QStringLiteral("Extract archive to…"));
    QVERIFY(picker->isVisible());
    QVERIFY(fixture.facade->property("dialogActive").toBool());

    // The picker shares AppState with the main window, so navigating inside it moves the main view too.
    fixture.navigation.navigateTo(pickedFolder);
    processQmlEvents();
    QCOMPARE(fixture.facade->property("currentPath").toString(), pickedFolder);

    // Escape/Return go through the picker Shortcut when the window activates; otherwise the signal path is used.
    if (activateWindow(picker))
        QTest::keyClick(picker, Qt::Key_Escape);
    else
        QVERIFY(QMetaObject::invokeMethod(dialog, "reject"));
    processQmlEvents();
    QVERIFY(!picker->isVisible());
    QCOMPARE(rejectedSpy.count(), 1);
    QCOMPARE(closedSpy.count(), 1);
    QCOMPARE(acceptedSpy.count(), 0);
    QCOMPARE(fileChosenSpy.count(), 0);
    QVERIFY(!fixture.facade->property("dialogActive").toBool());
    QVERIFY(main->property("pendingExtractionPath").toString().isEmpty());
    // Restoring the folder goes through the navigation cover, so it lands on the next cover commit.
    QTRY_COMPARE(fixture.facade->property("currentPath").toString(), mainFolder);

    // Session 2: accepting emits the chosen folder once, closes the window and restores the main folder.
    QVERIFY(QMetaObject::invokeMethod(
        main, "requestExtractionDestination", Q_ARG(QVariant, QVariant(QStringLiteral("/tmp/example.zip")))));
    processQmlEvents();
    QVERIFY(picker->isVisible());
    fixture.navigation.navigateTo(pickedFolder);
    processQmlEvents();

    // Escape/Return go through the picker Shortcut when the window activates; otherwise the signal path is used.
    if (activateWindow(picker))
        QTest::keyClick(picker, Qt::Key_Return);
    else
        QVERIFY(QMetaObject::invokeMethod(dialog, "chooseCurrentSelection"));
    processQmlEvents();
    QVERIFY(!picker->isVisible());
    QCOMPARE(fileChosenSpy.count(), 1);
    QCOMPARE(fileChosenSpy.at(0).at(0).toString(), pickedFolder);
    QCOMPARE(acceptedSpy.count(), 1);
    QCOMPARE(closedSpy.count(), 2);
    QCOMPARE(rejectedSpy.count(), 1);
    QTRY_COMPARE(fixture.facade->property("currentPath").toString(), mainFolder);

    // A second accept or reject after the session ended is a no-op.
    QVERIFY(QMetaObject::invokeMethod(dialog, "chooseCurrentSelection"));
    QVERIFY(QMetaObject::invokeMethod(dialog, "reject"));
    processQmlEvents();
    QCOMPARE(fileChosenSpy.count(), 1);
    QCOMPARE(acceptedSpy.count(), 1);
    QCOMPARE(rejectedSpy.count(), 1);
    QCOMPARE(closedSpy.count(), 2);

    delete main;
}

QTEST_MAIN(AppStateCompatibilityTest)

#include "tst_app_state_compatibility.moc"
