#include <utility>
#include <algorithm>

#include <functional>
#include <QJsonDocument>
#include <QDir>
#include <QFile>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QtTest>

#include "backend/fake_backend_client.h"
#include "controllers/device_controller.h"
#include "controllers/navigation_controller.h"
#include "controllers/recent_controller.h"
#include "controllers/selection_controller.h"
#include "models/directory_model.h"
#include "models/sidebar_favorites_model.h"
#include "services/directory_watch_service.h"
#include "services/archive_operation_service.h"
#include "services/filesystem_service.h"
#include "services/directory_metrics_service.h"
#include "services/file_uri_list.h"
#include "services/recent_store.h"
#include "services/settings_service.h"
#include "services/windows_launch_controller.h"
#include "services/wallpaper_service.h"
#include "controllers/explorer_settings_controller.h"
#include "controllers/sidebar_favorites_controller.h"

#include "controllers/archive_controller.h"
#include "controllers/app_state_facade.h"
#include "controllers/open_with_controller.h"
#include "controllers/preview_controller.h"
#include "controllers/thumbnail_preparation_controller.h"

using namespace Astrea::Explorer::Native::Backend;
using namespace Astrea::Explorer::Native::Services;

class AppStateFacadeTest final : public QObject
{
    Q_OBJECT

private slots:
    void exposesPersistedSettingsAndNavigationOptions();
    void doesNotComposeSettingsDomainBindings();
    void writesSettingsThroughCompatibilityProperties();
    void persistsUnifiedFavoriteOrder();
    void exposesTransactionalFavoriteModel();
    void exposesCoreQmlContract();
    void locksPublicQmlContract();
    void facadePathsMatchQtPathJoining();
    void pathHelpersMatchQt();
    void routesAndPersistsFolderPreparationMode();
    void exposesResolverAndDialogCompatibility();
    void writesPortalResultUsingConfiguredPaths();
    void projectsAppImageInstallLifecycle();
    void projectsSynchronousWallpaperFailure();
    void wallpaperUsesAvailableExecutable();
    void matchesDialogWildcardsLikeQt();
    void dialogStateTransitionsPreserveQStringSemantics();
    void propagatesNavigationAndBackendFailure();
    void preservesSelectionAcrossModelRefresh();
    void delegatesQmlModelMutationsToNativeBoundary();
    void routesRecentOperationsToNativeBoundary();
    void delegatesPreviewSchedulingToNativeController();
    void closingPreviewPanelKeepsThumbnailScheduling();
    void fallbackPreviewStateLivesInRustAndNotifiesOnlyOnChange();
    void openWithDiscoveryPathPreservesUtf16AcrossReentrancy();
    void selectedUriListUsesCanonicalEncodingAndSelectionOrder();
    void projectsArchiveCompletionThroughFilesystemActionFinished();
    void resetsArchivePresentationStateAcrossOperations();
    void retainsSelectionWhenDeleteFails();
    void removesOnlyCompletedTrashItemsFromSelection();
    void normalizesNetworkAddressBeforeDispatch();
    void routesOnlyCurrentNetworkCompletions();
    void permanentDeletePreservesPositionalTrashMetadata();
    void routesWindowsExtensionsThroughAsyncController();
    void routesDirectoryMetricsThroughDedicatedService();
    void forwardsEveryDirectoryMetricsProgressUpdate();
    void exposesSupersededDirectoryMetricsRequest();
    void reportsDirectoryMetricsStartFailureImmediately();
    void reentrantMetricsStartKeepsNewerRequest();
};

void AppStateFacadeTest::facadePathsMatchQtPathJoining()
{
    const auto key = [](const QString &value) -> ExplorerDirectoryKey {
        return {value.utf16(), size_t(value.size())};
    };
    const auto path = [&](uint8_t kind, const QString &runtime, const QString &uid,
                          const QString &xdg, const QString &home) {
        const auto runtimeKey = key(runtime);
        const auto uidKey = key(uid);
        const auto xdgKey = key(xdg);
        const auto homeKey = key(home);
        const size_t length = explorer_facade_path(kind, runtimeKey, uidKey, xdgKey, homeKey, nullptr, 0);
        QString result(qsizetype(length), Qt::Uninitialized);
        if (explorer_facade_path(kind, runtimeKey, uidKey, xdgKey, homeKey,
                                 reinterpret_cast<uint16_t *>(result.data()), length) != length)
            qFatal("facade path size changed while writing its output");
        return result;
    };

    for (const QString &base : {QString(), QStringLiteral("/"), QStringLiteral("/run//user/"),
                                QStringLiteral("relative"), QStringLiteral("."), QStringLiteral(".."),
                                QStringLiteral("/home/../x")}) {
        if (base.isEmpty())
            continue; // An empty runtime path selects the specified UID fallback.
        QCOMPARE(path(0, base, {}, {}, {}), QDir(base).filePath(QStringLiteral("gvfs")));
    }
    QCOMPARE(path(0, {}, QStringLiteral("1000"), {}, {}),
             QDir(QStringLiteral("/run/user/1000")).filePath(QStringLiteral("gvfs")));

    for (const QString &home : {QString(), QStringLiteral("/"), QStringLiteral("/home//user/"),
                                QStringLiteral("relative"), QStringLiteral("."), QStringLiteral(".."),
                                QStringLiteral("/home/../x")}) {
        const auto dataHome = QDir(home).filePath(QStringLiteral(".local/share"));
        QCOMPARE(path(1, {}, {}, QStringLiteral("relative-xdg"), home),
                 QDir(dataHome).filePath(QStringLiteral("Trash/files")));
    }
    const QString xdg = QStringLiteral("/data//user/");
    QCOMPARE(path(2, {}, {}, xdg, {}), QDir(xdg).filePath(QStringLiteral("Trash/info")));

    QString invalidUtf16;
    invalidUtf16.append(QChar(0xd800));
    QCOMPARE(path(0, invalidUtf16, {}, {}, {}), QDir(invalidUtf16).filePath(QStringLiteral("gvfs")));
}

struct FacadeFixture
{
    FakeRustBackendClient client;
    DirectoryModel model;
    DirectoryWatchService watcher;
    NavigationController navigation {&client, &model, &watcher};
    SelectionController selection {&model};
    PreviewController preview {&client, &model};
};

void AppStateFacadeTest::pathHelpersMatchQt()
{
    FacadeFixture fixture;
    AppStateFacade facade(&fixture.navigation, &fixture.selection, &fixture.model);
    QString invalid;
    invalid.append(QChar(0xd800));
    const QStringList bases {QString(), QStringLiteral("/"), QStringLiteral("//"),
                             QStringLiteral("folder/"), QStringLiteral("folder///"),
                             QStringLiteral("../a//b"), QStringLiteral(":/resource"), invalid};
    const QStringList names {QString(), QStringLiteral("file"), QStringLiteral("/absolute"),
                             QStringLiteral("../file"), QStringLiteral("a//b"),
                             QStringLiteral(":/resource"), invalid};
    for (const auto &base : bases)
        for (const auto &name : names)
            QCOMPARE(facade.joinPath(base, name), QDir(base).filePath(name));

    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString filePath = directory.filePath(QStringLiteral("file"));
    QFile file(filePath);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.close();
    const QString broken = directory.filePath(QStringLiteral("broken"));
    QVERIFY(QFile::link(directory.filePath(QStringLiteral("missing")), broken));
    const QStringList paths {QString(), directory.path(), filePath, broken,
                             directory.filePath(QStringLiteral("missing")),
                             QStringLiteral(":/missing"), invalid};
    for (const auto &path : paths)
        QCOMPARE(facade.pathExists(path), !path.isEmpty() && QFileInfo::exists(path));
}

void AppStateFacadeTest::writesPortalResultUsingConfiguredPaths()
{
    QTemporaryDir directory;
    const bool hadPrimary = qEnvironmentVariableIsSet("ASTREA_FILE_DIALOG_RESULT_FILE");
    const bool hadFallback = qEnvironmentVariableIsSet("BENCH_FILE_DIALOG_RESULT_FILE");
    const auto primaryBefore = qgetenv("ASTREA_FILE_DIALOG_RESULT_FILE");
    const auto fallbackBefore = qgetenv("BENCH_FILE_DIALOG_RESULT_FILE");
    const auto restore = qScopeGuard([&] {
        if (hadPrimary) qputenv("ASTREA_FILE_DIALOG_RESULT_FILE", primaryBefore);
        else qunsetenv("ASTREA_FILE_DIALOG_RESULT_FILE");
        if (hadFallback) qputenv("BENCH_FILE_DIALOG_RESULT_FILE", fallbackBefore);
        else qunsetenv("BENCH_FILE_DIALOG_RESULT_FILE");
    });
    const QString primary = directory.filePath(QStringLiteral("primary.json"));
    const QString fallback = directory.filePath(QStringLiteral("fallback.json"));
    qputenv("ASTREA_FILE_DIALOG_RESULT_FILE", primary.toUtf8());
    qputenv("BENCH_FILE_DIALOG_RESULT_FILE", fallback.toUtf8());
    FacadeFixture fixture;
    AppStateFacade facade(&fixture.navigation, &fixture.selection, &fixture.model);
    QVERIFY(facade.writePortalResult(QStringLiteral("{\"ok\":true}")));
    QFile file(primary);
    QVERIFY(file.open(QIODevice::ReadOnly));
    QCOMPARE(file.readAll(), QByteArrayLiteral("{\"ok\":true}\n"));
    QVERIFY(!QFile::exists(fallback));
    qunsetenv("ASTREA_FILE_DIALOG_RESULT_FILE");
    QVERIFY(facade.writePortalResult(QStringLiteral("[]")));
    QFile fallbackFile(fallback);
    QVERIFY(fallbackFile.open(QIODevice::ReadOnly));
    QCOMPARE(fallbackFile.readAll(), QByteArrayLiteral("[]\n"));
}

AppStateFacadeDependencies facadeDependencies(
    FacadeFixture &fixture,
    ExplorerSettingsController *settings = nullptr,
    SidebarFavoritesController *sidebarFavorites = nullptr,
    ArchiveController *archive = nullptr,
    FileOperationsController *fileOperations = nullptr,
    DeviceController *devices = nullptr,
    RecentController *recent = nullptr,
    FilesystemService *filesystem = nullptr,
    OpenWithController *openWith = nullptr,
    LaunchService *launch = nullptr,
    WallpaperService *wallpaper = nullptr,
    MimeAppsService *mimeApps = nullptr,
    IconThemeService *iconTheme = nullptr,
    Astrea::Explorer::Native::Runtime::ExplorerRuntimePaths runtimePaths = {},
    WindowsLaunchController *windowsLaunch = nullptr,
    DirectoryMetricsService *directoryMetrics = nullptr)
{
    AppStateFacadeDependencies dependencies;
    dependencies.navigation = &fixture.navigation;
    dependencies.selection = &fixture.selection;
    dependencies.model = &fixture.model;
    dependencies.preview = &fixture.preview;
    dependencies.settings = settings;
    dependencies.sidebarFavorites = sidebarFavorites;
    dependencies.archive = archive;
    dependencies.fileOperations = fileOperations;
    dependencies.devices = devices;
    dependencies.recent = recent;
    dependencies.filesystem = filesystem;
    dependencies.openWith = openWith;
    dependencies.launch = launch;
    dependencies.wallpaper = wallpaper;
    dependencies.mimeApps = mimeApps;
    dependencies.iconTheme = iconTheme;
    dependencies.runtimePaths = runtimePaths;
    dependencies.windowsLaunch = windowsLaunch;
    dependencies.directoryMetrics = directoryMetrics;
    return dependencies;
}

DirectoryEntry facadeSelectionEntry(const QString &name, const QString &path)
{
    DirectoryEntry entry;
    entry.fileName = name;
    entry.filePath = path;
    entry.fileUrl = QUrl::fromLocalFile(path);
    return entry;
}

void AppStateFacadeTest::projectsAppImageInstallLifecycle()
{
    FacadeFixture fixture;
    FilesystemService filesystem(&fixture.client);
    AppStateFacade facade(facadeDependencies(
        fixture, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, &filesystem));
    QSignalSpy changed(&facade, &AppStateFacade::archiveStateChanged);
    QVERIFY(!facade.appImageInstallRunning());
    facade.installAppImage(QStringLiteral("/tmp/test.AppImage"));
    QVERIFY(facade.appImageInstallRunning());
    QCOMPARE(changed.count(), 1);
    QCOMPARE(fixture.client.utilityRequests().size(), 1);
    const auto other = facade.checkExecutable(QStringLiteral("test"));
    UtilityResult result;
    result.operation = QStringLiteral("which");
    result.ok = true;
    fixture.client.completeUtility(other, result);
    QCoreApplication::processEvents();
    QVERIFY(facade.appImageInstallRunning());
    result.operation = QStringLiteral("install-appimage");
    fixture.client.completeUtility(1, result);
    QTRY_VERIFY(!facade.appImageInstallRunning());
    QCOMPARE(changed.count(), 2);
}

void AppStateFacadeTest::wallpaperUsesAvailableExecutable()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const auto first = directory.filePath(QStringLiteral("awww"));
    const auto second = directory.filePath(QStringLiteral("swww"));
    const auto create = [](const QString &path, const QByteArray &content) {
        QFile file(path);
        if (!file.open(QIODevice::WriteOnly) || file.write(content) != content.size()) return false;
        file.close();
        return file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
    };
    QVERIFY(create(first, "#!/bin/sh\n[ \"$1\" = img ] && [ \"$2\" = /tmp/example.png ]\n"));
    QVERIFY(create(second, "#!/bin/sh\nexit 7\n"));
    const bool wasSet = qEnvironmentVariableIsSet("PATH");
    const auto previous = qgetenv("PATH");
    const auto restore = qScopeGuard([&] { if (wasSet) qputenv("PATH", previous); else qunsetenv("PATH"); });
    qputenv("PATH", directory.path().toUtf8());
    WallpaperService service;
    QSignalSpy finished(&service, &WallpaperService::finished);
    const auto firstId = service.apply(QStringLiteral("/tmp/example.png"));
    QTRY_COMPARE(finished.size(), 1);
    QCOMPARE(finished.at(0).at(0).toULongLong(), firstId);
    QCOMPARE(finished.at(0).at(1).toBool(), true);
    QVERIFY(QFile::remove(first));
    const auto secondId = service.apply(QStringLiteral("/tmp/example.png"));
    QTRY_COMPARE(finished.size(), 2);
    QCOMPARE(finished.at(1).at(0).toULongLong(), secondId);
    QCOMPARE(finished.at(1).at(1).toBool(), false);
}

void AppStateFacadeTest::projectsSynchronousWallpaperFailure()
{
    const bool hadPath = qEnvironmentVariableIsSet("PATH");
    const auto previous = qgetenv("PATH");
    const auto restore = qScopeGuard([&] {
        if (hadPath) qputenv("PATH", previous);
        else qunsetenv("PATH");
    });
    qputenv("PATH", QByteArray());
    QVERIFY(QStandardPaths::findExecutable(QStringLiteral("awww")).isEmpty());
    QVERIFY(QStandardPaths::findExecutable(QStringLiteral("swww")).isEmpty());
    FacadeFixture fixture;
    WallpaperService wallpaper;
    auto dependencies = facadeDependencies(fixture);
    dependencies.wallpaper = &wallpaper;
    AppStateFacade facade(dependencies);
    QSignalSpy changed(&facade, &AppStateFacade::wallpaperStateChanged);
    QSignalSpy finished(&facade, &AppStateFacade::filesystemActionFinished);
    facade.setAsWallpaper(QStringLiteral("/tmp/test.png"));
    QVERIFY(!facade.wallpaperApplyRunning());
    QCOMPARE(changed.count(), 2);
    QCOMPARE(finished.count(), 1);
    QCOMPARE(finished.first().at(1).toString(), QStringLiteral("wallpaper"));
    QCOMPARE(finished.first().at(2).toBool(), false);
}

void AppStateFacadeTest::exposesPersistedSettingsAndNavigationOptions()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString path = QDir(directory.path()).filePath(QStringLiteral("explorer.conf"));
    SettingsService settings(path);
    ExplorerSettings expected;
    expected.showPreview = true;
    expected.viewMode = QStringLiteral("icon");
    expected.sortField = QStringLiteral("date");
    expected.sortAscending = false;
    expected.showHidden = true;
    expected.foldersFirst = false;
    expected.groupingEnabled = false;
    expected.zoomLevel = 1.5;
    QVERIFY(settings.save(expected));

    FacadeFixture fixture;
    ExplorerSettingsController settingsController(&settings);
    settingsController.bindNavigation(&fixture.navigation);
    AppStateFacade facade(facadeDependencies(fixture, &settingsController));

    QCOMPARE(facade.showPreview(), true);
    QCOMPARE(facade.viewMode(), QStringLiteral("icon"));
    QCOMPARE(facade.sortField(), QStringLiteral("date"));
    QCOMPARE(facade.sortAsc(), false);
    QCOMPARE(facade.showHidden(), true);
    QCOMPARE(facade.foldersFirst(), false);
    QCOMPARE(facade.groupingEnabled(), false);
    QCOMPARE(facade.zoomLevel(), 1.5);
    QCOMPARE(fixture.navigation.showHidden(), true);
    QCOMPARE(fixture.navigation.sortField(), QStringLiteral("date"));
    QCOMPARE(fixture.navigation.sortAscending(), false);
    QCOMPARE(fixture.navigation.foldersFirst(), false);
}

void AppStateFacadeTest::doesNotComposeSettingsDomainBindings()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    SettingsService settings(QDir(directory.path()).filePath(QStringLiteral("explorer.conf")));

    FacadeFixture fixture;
    DeviceController devices(&fixture.client);
    const bool navigationShowHiddenBefore = fixture.navigation.showHidden();
    const QString autoMountIdsBefore = devices.autoMountDeviceIdsJson();

    ExplorerSettings persisted;
    persisted.showHidden = !navigationShowHiddenBefore;
    persisted.autoMountDeviceIdsJson = QStringLiteral("[\"fixture-device\"]");
    QVERIFY(settings.save(persisted));

    ExplorerSettingsController settingsController(&settings);
    AppStateFacade facade(facadeDependencies(
        fixture,
        &settingsController,
        nullptr,
        nullptr,
        nullptr,
        &devices));

    QCOMPARE(fixture.navigation.showHidden(), navigationShowHiddenBefore);
    QCOMPARE(devices.autoMountDeviceIdsJson(), autoMountIdsBefore);

    settingsController.setShowHidden(navigationShowHiddenBefore);
    settingsController.setShowHidden(!navigationShowHiddenBefore);
    settingsController.setAutoMountDeviceIdsJson(QStringLiteral("[\"second-device\"]"));

    QCOMPARE(fixture.navigation.showHidden(), navigationShowHiddenBefore);
    QCOMPARE(devices.autoMountDeviceIdsJson(), autoMountIdsBefore);
}

void AppStateFacadeTest::writesSettingsThroughCompatibilityProperties()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    SettingsService settings(QDir(directory.path()).filePath(QStringLiteral("explorer.conf")));
    FacadeFixture fixture;
    ExplorerSettingsController settingsController(&settings);
    AppStateFacade facade(facadeDependencies(fixture, &settingsController));

    facade.setShowPreview(true);
    facade.setViewMode(QStringLiteral("icon"));
    facade.setSortField(QStringLiteral("kind"));
    facade.setSortAsc(false);
    facade.setShowHidden(true);
    facade.setFoldersFirst(false);
    facade.setGroupingEnabled(false);
    facade.setZoomLevel(1.75);
    facade.setAutoMountDeviceIdsJson(QStringLiteral("[\"usb-1\"]"));
    facade.setSidebarFavoritesJson(QStringLiteral("[\"/fixture\"]"));
    facade.setSidebarHiddenDefaultFavoritesJson(QStringLiteral("[\"/fixture/Hidden\"]"));

    const ExplorerSettings loaded = settings.load();
    QCOMPARE(loaded.showPreview, true);
    QCOMPARE(loaded.viewMode, QStringLiteral("icon"));
    QCOMPARE(loaded.sortField, QStringLiteral("kind"));
    QCOMPARE(loaded.sortAscending, false);
    QCOMPARE(loaded.showHidden, true);
    QCOMPARE(loaded.foldersFirst, false);
    QCOMPARE(loaded.groupingEnabled, false);
    QCOMPARE(loaded.zoomLevel, 1.75);
    QCOMPARE(loaded.autoMountDeviceIdsJson, QStringLiteral("[\"usb-1\"]"));
    QCOMPARE(loaded.sidebarFavoritesJson, QStringLiteral("[\"/fixture\"]"));
    QCOMPARE(loaded.sidebarHiddenDefaultFavoritesJson, QStringLiteral("[\"/fixture/Hidden\"]"));
}

void AppStateFacadeTest::persistsUnifiedFavoriteOrder()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    SettingsService settings(QDir(directory.path()).filePath(QStringLiteral("explorer.conf")));
    FacadeFixture fixture;
    ExplorerSettingsController settingsController(&settings);
    SidebarFavoritesController sidebarFavorites(&settingsController);
    AppStateFacade facade(
        facadeDependencies(fixture, &settingsController, &sidebarFavorites));

    facade.setSidebarFavoritesJson(QStringLiteral(
        "[{\"path\":\"/fixture/one\",\"label\":\"One\"},"
        "{\"path\":\"/fixture/two\",\"label\":\"Two\"}]"));
    QCOMPARE(
        facade.sidebarFavorites().constFirst().toMap().value(QStringLiteral("path")).toString(),
        QStringLiteral("/fixture/one"));

    facade.moveSidebarFavorite(QStringLiteral("/fixture/two"), 0);

    const QJsonDocument persisted = QJsonDocument::fromJson(
        settings.load().sidebarFavoritesJson.toUtf8());
    QVERIFY(persisted.isArray());
    QCOMPARE(
        persisted.array().at(0).toObject().value(QStringLiteral("path")).toString(),
        QStringLiteral("/fixture/two"));
    QCOMPARE(
        facade.sidebarFavorites().constFirst().toMap().value(QStringLiteral("path")).toString(),
        QStringLiteral("/fixture/two"));
}

void AppStateFacadeTest::exposesTransactionalFavoriteModel()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    SettingsService settings(QDir(directory.path()).filePath(QStringLiteral("explorer.conf")));
    FacadeFixture fixture;
    ExplorerSettingsController settingsController(&settings);
    SidebarFavoritesController sidebarFavorites(&settingsController);
    AppStateFacade facade(
        facadeDependencies(fixture, &settingsController, &sidebarFavorites));

    facade.setSidebarFavoritesJson(QStringLiteral(
        "[{\"path\":\"/fixture/one\",\"label\":\"One\"},"
        "{\"path\":\"/fixture/two\",\"label\":\"Two\"}]"));
    QAbstractItemModel *model = facade.sidebarFavoritesModel();
    QVERIFY(model != nullptr);
    const int twoIndex = [&]() {
        for (int index = 0; index < model->rowCount(); ++index) {
            if (model->data(model->index(index, 0), SidebarFavoritesModel::PathRole).toString()
                == QStringLiteral("/fixture/two")) {
                return index;
            }
        }
        return -1;
    }();
    QVERIFY(twoIndex > 0);

    QVERIFY(facade.beginSidebarFavoriteDrag(QStringLiteral("/fixture/two")));
    QVERIFY(facade.previewSidebarFavoriteMove(QStringLiteral("/fixture/two"), 0));
    QCOMPARE(
        model->data(model->index(0, 0), SidebarFavoritesModel::PathRole).toString(),
        QStringLiteral("/fixture/two"));
    QCOMPARE(
        settings.load().sidebarFavoritesJson,
        QStringLiteral("[{\"path\":\"/fixture/one\",\"label\":\"One\"},"
                       "{\"path\":\"/fixture/two\",\"label\":\"Two\"}]"));
    QVERIFY(facade.commitSidebarFavoriteDrag());
    QCOMPARE(
        QJsonDocument::fromJson(settings.load().sidebarFavoritesJson.toUtf8())
            .array()
            .at(0)
            .toObject()
            .value(QStringLiteral("path"))
            .toString(),
        QStringLiteral("/fixture/two"));

    QVERIFY(facade.beginSidebarFavoriteDrag(QStringLiteral("/fixture/two")));
    QVERIFY(facade.previewSidebarFavoriteMove(QStringLiteral("/fixture/two"), 1));
    facade.cancelSidebarFavoriteDrag();
    QCOMPARE(
        model->data(model->index(0, 0), SidebarFavoritesModel::PathRole).toString(),
        QStringLiteral("/fixture/two"));
}

void AppStateFacadeTest::exposesCoreQmlContract()
{
    FacadeFixture fixture;
    AppStateFacade facade(
        &fixture.navigation,
        &fixture.selection,
        &fixture.model);

    const QMetaObject &metaObject = AppStateFacade::staticMetaObject;
    for (const char *propertyName : {
             "fileModel", "currentPath", "history", "historyIdx", "tabs",
             "breadcrumbParts", "activeTabIndex", "loadingDir", "initialContentReady", "loadError",
             "searchActive", "searchQuery", "selectedFile", "selectedFiles",
             "fileModelRevision", "showPreview", "viewMode", "sortField",
             "sortAsc", "showHidden", "foldersFirst", "groupingEnabled", "zoomLevel",
             "homePath", "runtimeRoot", "backendPath", "helperPath", "dialogActive",
             "sidebarFavoritesModel", "windowsLaunchRunning", "windowsLaunchStatus",
             "windowsLaunchError", "windowsLaunchRunner", "windowsLaunchMachine",
             "windowsLaunchWarnings",
             "directoryMetricsRequestId", "directoryMetricsRunning", "directoryMetricsState",
             "directoryMetricsBytes", "directoryMetricsFileCount",
             "directoryMetricsDirectoryCount", "directoryMetricsUnreadableCount",
             "directoryMetricsScannedEntryCount", "directoryMetricsError",
             "dialogMode", "dialogFilePatterns", "inTrashView", "recentVirtualPath"}) {
        QVERIFY2(
            metaObject.indexOfProperty(propertyName) >= 0,
            qPrintable(QStringLiteral("missing AppState property %1").arg(propertyName)));
    }
    QCOMPARE(facade.fileModel(), &fixture.model);
    QVERIFY(facade.tabs().isEmpty());
    QVERIFY(facade.breadcrumbParts().isEmpty());
}

void AppStateFacadeTest::locksPublicQmlContract()
{
    struct PropertyContract
    {
        const char *name;
        const char *type;
        bool writable;
    };

    const QList<PropertyContract> properties {
        {"fileModel", "QAbstractItemModel*", false},
        {"sidebarFavoritesModel", "QAbstractItemModel*", false},
        {"homePath", "QString", false},
        {"runtimeRoot", "QString", false},
        {"backendPath", "QString", false},
        {"helperPath", "QString", false},
        {"wallpaperManagerPath", "QString", false},
        {"astreaLaunch", "QString", false},
        {"windowsLaunchRunning", "bool", false},
        {"windowsLaunchStatus", "QString", false},
        {"windowsLaunchError", "QString", false},
        {"windowsLaunchRunner", "QString", false},
        {"windowsLaunchMachine", "QString", false},
        {"windowsLaunchWarnings", "QStringList", false},
        {"directoryMetricsRequestId", "qulonglong", false},
        {"directoryMetricsRunning", "bool", false},
        {"directoryMetricsState", "QString", false},
        {"directoryMetricsBytes", "qlonglong", false},
        {"directoryMetricsFileCount", "qlonglong", false},
        {"directoryMetricsDirectoryCount", "qlonglong", false},
        {"directoryMetricsUnreadableCount", "qlonglong", false},
        {"directoryMetricsScannedEntryCount", "qlonglong", false},
        {"directoryMetricsError", "QString", false},
        {"networkRootPath", "QString", false},
        {"trashFilesPath", "QString", false},
        {"trashInfoPath", "QString", false},
        {"trashVirtualPath", "QString", false},
        {"recentVirtualPath", "QString", false},
        {"effectiveIconTheme", "QString", false},
        {"iconThemeRevision", "qulonglong", false},
        {"isPortalDialog", "bool", false},
        {"currentPath", "QString", false},
        {"history", "QStringList", false},
        {"historyIdx", "int", false},
        {"tabs", "QVariantList", false},
        {"breadcrumbParts", "QVariantList", false},
        {"activeTabIndex", "int", false},
        {"loadingDir", "bool", false},
        {"initialContentReady", "bool", false},
        {"loadError", "QString", false},
        {"remoteDirectoryActive", "bool", false},
        {"searchActive", "bool", false},
        {"searchVisible", "bool", false},
        {"searchQuery", "QString", true},
        {"selectedFile", "QString", true},
        {"selectedFiles", "QStringList", false},
        {"selectedPaths", "QStringList", false},
        {"lastSelectedIndex", "int", false},
        {"fileModelRevision", "int", false},
        {"fileModelFilling", "bool", false},
        {"showPreview", "bool", true},
        {"previewsEnabled", "bool", true},
        {"thumbnailPreparationMode", "QString", false},
        {"viewMode", "QString", true},
        {"sortField", "QString", true},
        {"sortAsc", "bool", true},
        {"showHidden", "bool", true},
        {"foldersFirst", "bool", true},
        {"groupingEnabled", "bool", true},
        {"zoomLevel", "double", true},
        {"autoMountDeviceIdsJson", "QString", true},
        {"sidebarFavoritesJson", "QString", true},
        {"sidebarHiddenDefaultFavoritesJson", "QString", true},
        {"sidebarFavorites", "QVariantList", false},
        {"sidebarHiddenDefaultFavorites", "QVariantList", false},
        {"sidebarFavoritesRevision", "int", false},
        {"defaultSidebarFavoritePaths", "QStringList", false},
        {"inTrashView", "bool", false},
        {"dialogActive", "bool", true},
        {"dialogMode", "QString", true},
        {"dialogFilePatterns", "QStringList", true},
        {"clipboardFiles", "QStringList", false},
        {"clipboardMode", "QString", false},
        {"fileOperationRunning", "bool", false},
        {"fileOperationProgress", "double", false},
        {"fileOperationPercent", "int", false},
        {"fileOperationFileName", "QString", false},
        {"fileOperationStatus", "QString", false},
        {"fileOperationError", "QString", false},
        {"fileOperationDestination", "QString", false},
        {"fileOperationDoneCount", "int", false},
        {"fileOperationTotalCount", "int", false},
        {"fileOperationMode", "QString", false},
        {"fileOperationState", "QString", false},
        {"fileOperationItems", "QVariantList", false},
        {"pasteConflictVisible", "bool", false},
        {"pasteConflictItems", "QVariantList", false},
        {"pendingPasteRename", "QString", true},
        {"deviceModel", "QVariantList", false},
        {"deviceError", "QString", false},
        {"deviceOperationPath", "QString", false},
        {"deviceOperationType", "QString", false},
        {"deviceOperationTargetMountPath", "QString", false},
        {"deviceOperationOpenAfterMount", "bool", false},
        {"lastUnmountedMountPath", "QString", false},
        {"archiveExtractionRunning", "bool", false},
        {"archiveExtractionProgress", "double", false},
        {"archiveExtractionPercent", "int", false},
        {"archiveExtractionFileName", "QString", false},
        {"archiveExtractionStatus", "QString", false},
        {"archiveExtractionError", "QString", false},
        {"archiveExtractionDestination", "QString", false},
        {"archiveExtractionDoneCount", "int", false},
        {"archiveExtractionTotalCount", "int", false},
        {"archiveExtractionRemainingText", "QString", false},
        {"archiveOperationKind", "QString", false},
        {"archiveWorkflowState", "QString", false},
        {"archivePhase", "QString", false},
        {"archiveCurrentPath", "QString", false},
        {"archiveCurrentName", "QString", false},
        {"archiveBytesDone", "qlonglong", false},
        {"archiveBytesTotal", "qlonglong", false},
        {"archiveCapabilities", "QVariantList", false},
        {"archiveWorkflowOccupied", "bool", false},
        {"archivePasswordPromptVisible", "bool", false},
        {"archivePasswordError", "QString", false},
        {"archiveConflictVisible", "bool", false},
        {"archiveConflictDestination", "QString", false},
        {"archiveConflictName", "QString", false},
        {"appImageInstallRunning", "bool", false},
        {"wallpaperApplyRunning", "bool", false},
    };

    const QMetaObject &metaObject = AppStateFacade::staticMetaObject;
    QCOMPARE(metaObject.propertyCount() - metaObject.propertyOffset(), properties.size());
    for (const PropertyContract &expected : properties) {
        const int index = metaObject.indexOfProperty(expected.name);
        QVERIFY2(index >= 0, qPrintable(QStringLiteral("missing property %1").arg(expected.name)));
        const QMetaProperty property = metaObject.property(index);
        QCOMPARE(property.typeName(), expected.type);
        QCOMPARE(property.isWritable(), expected.writable);
    }

    struct MethodContract
    {
        const char *signature;
        const char *returnType;
    };
    const QList<MethodContract> methods {
        {"navigateTo(QString)", "qulonglong"},
        {"submitSearch(QString,QString)", "qulonglong"},
        {"startSearch()", "void"},
        {"hideSearch()", "void"},
        {"clearSearch()", "void"},
        {"goBack()", "void"},
        {"goForward()", "void"},
        {"createTab(QString)", "void"},
        {"closeTab(int)", "void"},
        {"switchTab(int)", "void"},
        {"closeTabById(int)", "void"},
        {"switchTabById(int)", "void"},
        {"tabIndexById(int)", "int"},
        {"moveTab(int,int)", "void"},
        {"refreshCurrentFolder()", "qulonglong"},
        {"loadRecent()", "void"},
        {"recordRecentAccess(QString,bool,QString)", "void"},
        {"createFolder(QString,QString)", "qulonglong"},
        {"renamePath(QString,QString)", "qulonglong"},
        {"requestDirectorySuggestions(QString,QString)", "qulonglong"},
        {"checkExecutable(QString)", "qulonglong"},
        {"requestProperties(QString)", "qulonglong"},
        {"requestDirectoryMetrics(QStringList)", "qulonglong"},
        {"cancelDirectoryMetrics(qulonglong)", "void"},
        {"createDesktopShortcut(QString)", "qulonglong"},
        {"requestNetworkMountProbe(QString)", "qulonglong"},
        {"connectToNetwork(QString)", "qulonglong"},
        {"refreshDevices()", "void"},
        {"ensureAutoMountDevices()", "void"},
        {"replaceFileModel(QVariantList)", "bool"},
        {"updateFileModelMetadata(QVariantList)", "int"},
        {"removePathsFromFileModel(QStringList)", "int"},
        {"increaseZoom()", "void"},
        {"decreaseZoom()", "void"},
        {"resetZoom()", "void"},
        {"setZoom(double)", "void"},
        {"selectedItem()", "QVariant"},
        {"fileUrlForPath(QString)", "QString"},
        {"joinPath(QString,QString)", "QString"},
        {"selectedPathsInCurrentFolder()", "QStringList"},
        {"selectedUriListInCurrentFolder()", "QString"},
        {"fileMatchesDialogFilter(QString,bool)", "bool"},
        {"dropFilePaths(QStringList,QString,QString)", "void"},
        {"dropFiles(QVariantList,QString,QString)", "void"},
        {"copySelected()", "void"},
        {"cutSelected()", "void"},
        {"pasteFiles()", "qulonglong"},
        {"isCutPending(QString)", "bool"},
        {"isCutPathPending(QString)", "bool"},
        {"resolvePasteConflict(QString)", "void"},
        {"renamePasteConflict(QString)", "void"},
        {"cancelPasteConflict()", "void"},
        {"deleteSelected()", "void"},
        {"restoreSelected()", "void"},
        {"emptyTrash()", "void"},
        {"startArchiveExtraction(QString,QString)", "void"},
        {"canonicalArchiveStem(QString)", "QString"},
        {"startArchiveExtractionHere(QString,QString)", "void"},
        {"startArchiveExtractionTo(QString,QString)", "void"},
        {"submitArchivePassword(QString)", "void"},
        {"cancelArchivePassword()", "void"},
        {"submitArchiveConflict(QString)", "void"},
        {"cancelArchiveConflict()", "void"},
        {"cancelArchiveOperation()", "void"},
        {"startArchiveCreation(QStringList,QString,QString,QString)", "bool"},
        {"canExtractArchive(QString)", "bool"},
        {"pathExists(QString)", "bool"},
        {"startFolderCompression(QString,QString)", "void"},
        {"installAppImage(QString)", "void"},
        {"setAsWallpaper(QString)", "void"},
        {"openWithApplications(QString)", "QVariantList"},
        {"launchOpenWith(QString,QString)", "bool"},
        {"setDefaultOpenWith(QString,QString)", "bool"},
        {"openItem(QString,bool,QString)", "void"},
        {"openFile(QString)", "void"},
       {"refreshPreviewMetadata()", "void"},
        {"requestVisibleThumbnailRange(int,int,int)", "void"},
       {"requestSelectedThumbnail(QString,int)", "void"},
       {"fileIconName(QString,bool,bool)", "QString"},
        {"themedIconSource(QString,int,QString,double)", "QString"},
        {"sidebarIconSource(QString,int,double)", "QString"},
        {"fileIconSource(QString,bool,bool,int,QString,double)", "QString"},
        {"writePortalResult(QString)", "bool"},
        {"requestMountDevice(QString,bool,bool)", "qulonglong"},
        {"requestUnmountDevice(QString,QString)", "qulonglong"},
        {"requestRemountDevice(QString,QString,bool)", "qulonglong"},
        {"toggleDeviceAutoMount(QString,bool)", "void"},
        {"isRecentPath(QString)", "bool"},
        {"isTrashPath(QString)", "bool"},
        {"canPinSidebarFavorite(QString)", "bool"},
        {"isSidebarFavorite(QString)", "bool"},
        {"visibleDefaultSidebarFavorites(QVariantList)", "QVariantList"},
        {"pinSidebarFavorite(QString,QString,QString)", "void"},
        {"removeSidebarFavorite(QString)", "void"},
        {"moveSidebarFavorite(QString,int)", "void"},
        {"beginSidebarFavoriteDrag(QString)", "bool"},
        {"previewSidebarFavoriteMove(QString,int)", "bool"},
        {"commitSidebarFavoriteDrag()", "bool"},
        {"cancelSidebarFavoriteDrag()", "void"},
        {"announceContextMenuOpening(QString)", "void"},
        {"isSelected(QString)", "bool"},
        {"isPathSelected(QString)", "bool"},
        {"clearSelection()", "void"},
        {"selectAll()", "void"},
        {"selectByName(QString)", "void"},
        {"selectByPath(QString)", "void"},
        {"prepareSelectionForDrag(QString,int)", "void"},
        {"handleSelection(QString,int,bool,bool,bool)", "void"},
    };

    for (const MethodContract &expected : methods) {
        const int index = metaObject.indexOfMethod(expected.signature);
        QVERIFY2(index >= 0, qPrintable(QStringLiteral("missing method %1").arg(expected.signature)));
        QCOMPARE(metaObject.method(index).returnMetaType().name(), expected.returnType);
    }

    for (const char *signalSignature : {
             "openWithReady(QString,QVariantList)",
             "currentPathChanged()",
             "historyChanged()",
             "tabsChanged()",
             "activeTabIndexChanged()",
             "loadingDirChanged()",
             "initialContentReadyChanged()",
             "loadErrorChanged()",
             "remoteDirectoryActiveChanged()",
             "searchStateChanged()",
             "selectedFileChanged()",
             "selectedFilesChanged()",
             "selectedPathsChanged()",
             "lastSelectedIndexChanged()",
             "fileModelRevisionChanged()",
             "showPreviewChanged()",
             "viewModeChanged()",
             "sortFieldChanged()",
             "sortAscChanged()",
             "showHiddenChanged()",
             "foldersFirstChanged()",
             "groupingEnabledChanged()",
             "zoomLevelChanged()",
             "autoMountDeviceIdsJsonChanged()",
             "sidebarFavoritesJsonChanged()",
             "sidebarHiddenDefaultFavoritesJsonChanged()",
             "sidebarFavoritesChanged()",
             "dialogStateChanged()",
             "contextMenuOpening(QString)",
             "clipboardStateChanged()",
             "fileOperationStateChanged()",
             "pasteConflictStateChanged()",
             "deviceStateChanged()",
             "archiveStateChanged()",
             "wallpaperStateChanged()",
             "windowsLaunchStateChanged()",
             "directoryMetricsStateChanged()",
             "directoryMetricsUpdated(quint64)",
             "directoryMetricsSuperseded(quint64)",
             "iconThemeChanged()",
             "filesystemActionFinished(quint64,QString,bool,QVariantMap,QString)",
         }) {
        QVERIFY2(
            metaObject.indexOfSignal(signalSignature) >= 0,
            qPrintable(QStringLiteral("missing signal %1").arg(signalSignature)));
    }
}

void AppStateFacadeTest::routesWindowsExtensionsThroughAsyncController()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString launcherPath = QDir(directory.path()).filePath(QStringLiteral("astrea-launch"));
    QFile launcher(launcherPath);
    QVERIFY(launcher.open(QIODevice::WriteOnly));
    launcher.write(
        "#!/bin/sh\n"
        "printf '{\"timestamp_ms\":1,\"kind\":\"windows\",\"target\":\"%s\","
        "\"argv\":[],\"pid\":1,\"status\":\"ok\",\"detail\":\"spawned\","
        "\"windows\":{\"runner\":\"wine\",\"machine\":\"x86_64\","
        "\"warnings\":[]}}\\n' \"$2\"\n");
    launcher.close();
    QVERIFY(QFile::setPermissions(
        launcherPath,
        QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner));

    FacadeFixture fixture;
    LaunchService launchService(launcherPath);
    WindowsLaunchController controller;
    AppStateFacade facade(facadeDependencies(
        fixture,
        nullptr,
        nullptr,
        nullptr,
        nullptr,
        nullptr,
        nullptr,
        nullptr,
        nullptr,
        &launchService,
        nullptr,
        nullptr,
        nullptr,
        {},
        &controller));

    for (const QString &extension : {
             QStringLiteral(".EXE"), QStringLiteral(".exe"),
             QStringLiteral(".MSI"), QStringLiteral(".msi")}) {
        const QString path = QDir(directory.path()).filePath(QStringLiteral("game") + extension);
        facade.openItem(path, false, QString());
        QTRY_VERIFY_WITH_TIMEOUT(!facade.windowsLaunchRunning(), 5000);
        QCOMPARE(facade.windowsLaunchError(), QString());
        QCOMPARE(facade.windowsLaunchRunner(), QStringLiteral("wine"));
        QCOMPARE(facade.windowsLaunchMachine(), QStringLiteral("x86_64"));
    }
}

void AppStateFacadeTest::routesDirectoryMetricsThroughDedicatedService()
{
    FacadeFixture fixture;
    DirectoryMetricsService metrics(&fixture.client);
    AppStateFacade facade(facadeDependencies(
        fixture,
        nullptr,
        nullptr,
        nullptr,
        nullptr,
        nullptr,
        nullptr,
        nullptr,
        nullptr,
        nullptr,
        nullptr,
        nullptr,
        nullptr,
        {},
        nullptr,
        &metrics));

    const BackendRequestId first = facade.requestDirectoryMetrics(
        {QStringLiteral("/fixture/A"), QStringLiteral("/fixture/B")});
    QVERIFY(first != 0);
    const QStringList expectedPaths {
        QStringLiteral("/fixture/A"), QStringLiteral("/fixture/B")};
    QCOMPARE(fixture.client.directoryMetricsRequests().constLast().paths, expectedPaths);
    QCOMPARE(facade.directoryMetricsRequestId(), quint64(first));
    QVERIFY(facade.directoryMetricsRunning());

    DirectoryMetricsProgress progress;
    progress.state = QStringLiteral("running");
    progress.bytes = 12;
    progress.fileCount = 2;
    progress.directoryCount = 1;
    progress.scannedEntryCount = 3;
    fixture.client.completeDirectoryMetricsProgress(first, progress);
    QTRY_COMPARE(facade.directoryMetricsBytes(), qint64(12));
    QCOMPARE(facade.directoryMetricsFileCount(), qint64(2));

    DirectoryMetricsResult partial;
    partial.operation = QStringLiteral("directory-metrics");
    partial.state = QStringLiteral("partial");
    partial.bytes = 42;
    partial.fileCount = 4;
    partial.directoryCount = 2;
    partial.unreadableCount = 1;
    partial.scannedEntryCount = 7;
    partial.errorMessage = QStringLiteral("Some items could not be read");
    fixture.client.completeDirectoryMetrics(first, partial);
    QTRY_COMPARE(facade.directoryMetricsState(), QStringLiteral("partial"));
    QCOMPARE(facade.directoryMetricsRunning(), false);
    QCOMPARE(facade.directoryMetricsBytes(), qint64(42));
    QCOMPARE(facade.directoryMetricsUnreadableCount(), qint64(1));
    QCOMPARE(facade.directoryMetricsError(), QStringLiteral("Some items could not be read"));

    const BackendRequestId second = facade.requestDirectoryMetrics(
        {QStringLiteral("/fixture/C")});
    QVERIFY(second != 0);
    QCOMPARE(facade.directoryMetricsRequestId(), quint64(second));
    QVERIFY(facade.directoryMetricsRunning());

    DirectoryMetricsResult stale;
    stale.operation = QStringLiteral("directory-metrics");
    stale.state = QStringLiteral("success");
    stale.bytes = 999;
    fixture.client.completeDirectoryMetrics(first, stale);
    QTest::qWait(20);
    QCOMPARE(facade.directoryMetricsBytes(), qint64(0));
    QCOMPARE(facade.directoryMetricsState(), QStringLiteral("running"));

    DirectoryMetricsResult success;
    success.operation = QStringLiteral("directory-metrics");
    success.state = QStringLiteral("success");
    success.bytes = 84;
    success.fileCount = 8;
    success.directoryCount = 3;
    success.scannedEntryCount = 11;
    fixture.client.completeDirectoryMetrics(second, success);
    QTRY_COMPARE(facade.directoryMetricsState(), QStringLiteral("success"));
    QCOMPARE(facade.directoryMetricsBytes(), qint64(84));
    QCOMPARE(facade.directoryMetricsError(), QString());

    const BackendRequestId third = facade.requestDirectoryMetrics(
        {QStringLiteral("/fixture/D")});
    QVERIFY(third != 0);
    facade.cancelDirectoryMetrics(third);
    QVERIFY(fixture.client.cancelledRequests().contains(third));
    fixture.client.failRequest(third, QStringLiteral("cancelled"), QStringLiteral("request cancelled"));
    QTRY_COMPARE(facade.directoryMetricsState(), QStringLiteral("cancelled"));
    QCOMPARE(facade.directoryMetricsRunning(), false);
}

void AppStateFacadeTest::forwardsEveryDirectoryMetricsProgressUpdate()
{
    FacadeFixture fixture;
    DirectoryMetricsService metrics(&fixture.client);
    AppStateFacade facade(facadeDependencies(fixture, nullptr, nullptr, nullptr, nullptr,
                                              nullptr, nullptr, nullptr, nullptr, nullptr,
                                              nullptr, nullptr, nullptr, {}, nullptr, &metrics));
    QSignalSpy updatesSpy(&facade, &AppStateFacade::directoryMetricsUpdated);

    const BackendRequestId requestId = facade.requestDirectoryMetrics({QStringLiteral("/fixture")});
    DirectoryMetricsProgress first;
    first.state = QStringLiteral("running");
    first.bytes = 10;
    fixture.client.completeDirectoryMetricsProgress(requestId, first);
    DirectoryMetricsProgress second = first;
    second.bytes = 20;
    fixture.client.completeDirectoryMetricsProgress(requestId, second);

    QTRY_VERIFY_WITH_TIMEOUT(updatesSpy.count() >= 2, 1000);
    QCOMPARE(facade.directoryMetricsBytes(), qint64(20));
    QCOMPARE(updatesSpy.at(updatesSpy.count() - 1).at(0).value<BackendRequestId>(), requestId);
}

void AppStateFacadeTest::exposesSupersededDirectoryMetricsRequest()
{
    FacadeFixture fixture;
    DirectoryMetricsService metrics(&fixture.client);
    AppStateFacade facade(facadeDependencies(fixture, nullptr, nullptr, nullptr, nullptr,
                                              nullptr, nullptr, nullptr, nullptr, nullptr,
                                              nullptr, nullptr, nullptr, {}, nullptr, &metrics));
    QSignalSpy supersededSpy(&facade, &AppStateFacade::directoryMetricsSuperseded);

    const BackendRequestId first = facade.requestDirectoryMetrics({QStringLiteral("/fixture/A")});
    const BackendRequestId second = facade.requestDirectoryMetrics({QStringLiteral("/fixture/B")});

    QVERIFY(second != first);
    QTRY_COMPARE_WITH_TIMEOUT(supersededSpy.count(), 1, 1000);
    QCOMPARE(supersededSpy.at(0).at(0).value<BackendRequestId>(), first);
    QCOMPARE(facade.directoryMetricsRequestId(), quint64(second));
}

void AppStateFacadeTest::reportsDirectoryMetricsStartFailureImmediately()
{
    FacadeFixture fixture;
    AppStateFacade facade(&fixture.navigation, &fixture.selection, &fixture.model);

    const BackendRequestId requestId = facade.requestDirectoryMetrics({QStringLiteral("/fixture")});

    QCOMPARE(requestId, BackendRequestId(0));
    QCOMPARE(facade.directoryMetricsState(), QStringLiteral("failed"));
    QVERIFY(!facade.directoryMetricsError().isEmpty());
    QCOMPARE(facade.directoryMetricsRunning(), false);
}

void AppStateFacadeTest::reentrantMetricsStartKeepsNewerRequest()
{
    FacadeFixture fixture;
    DirectoryMetricsService metrics(&fixture.client);
    auto dependencies = facadeDependencies(fixture);
    dependencies.directoryMetrics = &metrics;
    AppStateFacade facade(dependencies);
    BackendRequestId newer = 0;
    bool replaced = false;
    connect(&facade, &AppStateFacade::directoryMetricsStateChanged, &facade, [&] {
        if (!std::exchange(replaced, true))
            newer = facade.requestDirectoryMetrics({QStringLiteral("/newer")});
    });

    QCOMPARE(facade.requestDirectoryMetrics({QStringLiteral("/obsolete")}), BackendRequestId(0));
    QVERIFY(newer != 0);
    QCOMPARE(facade.directoryMetricsRequestId(), newer);
    QCOMPARE(fixture.client.directoryMetricsRequests().size(), 1);
    QCOMPARE(fixture.client.directoryMetricsRequests().constFirst().paths,
             QStringList{QStringLiteral("/newer")});
}

void AppStateFacadeTest::routesAndPersistsFolderPreparationMode()
{
    QTemporaryDir directory;
    FacadeFixture fixture;
    ThumbnailPreparationPolicy policy(directory.filePath(QStringLiteral("policy.json")));
    ThumbnailPreparationController preparation(&fixture.client, &fixture.preview, &policy);
    auto dependencies = facadeDependencies(fixture);
    dependencies.thumbnailPreparation = &preparation;
    AppStateFacade facade(dependencies);
    const auto request = facade.navigateTo(directory.path());
    fixture.client.completeList(request, {});
    QCOMPARE(facade.thumbnailPreparationMode(), QStringLiteral("automatic"));
    QSignalSpy changed(&facade, &AppStateFacade::thumbnailPreparationModeChanged);
    facade.setThumbnailPreparationMode(QStringLiteral("always"));
    QCOMPARE(facade.thumbnailPreparationMode(), QStringLiteral("always"));
    QVERIFY(!changed.isEmpty());
    ThumbnailPreparationPolicy restored(directory.filePath(QStringLiteral("policy.json")));
    QVERIFY(restored.load());
    QCOMPARE(restored.mode(directory.path()), ThumbnailPreparationPolicy::Mode::Always);
    facade.setThumbnailPreparationMode(QStringLiteral("invalid"));
    QCOMPARE(facade.thumbnailPreparationMode(), QStringLiteral("always"));
    facade.setPreviewsEnabled(false);
    QVERIFY(!facade.previewsEnabled());
    QCOMPARE(facade.thumbnailPreparationMode(), QStringLiteral("always"));
}

void AppStateFacadeTest::exposesResolverAndDialogCompatibility()
{
    FacadeFixture fixture;
    Astrea::Explorer::Native::Runtime::ExplorerRuntimePaths runtimePaths;
    runtimePaths.root = QStringLiteral("/fixture/astrea");
    runtimePaths.backendProgram = QStringLiteral("/fixture/astrea/backend");
    runtimePaths.helperProgram.clear();
    runtimePaths.launcherProgram = QStringLiteral("/fixture/astrea/astrea-launch");

    ExplorerSettingsController settingsController(nullptr);
    AppStateFacade facade(facadeDependencies(fixture, &settingsController, nullptr, nullptr, nullptr, nullptr,
                                              nullptr, nullptr, nullptr, nullptr, nullptr, nullptr,
                                              nullptr, runtimePaths));

    QCOMPARE(facade.runtimeRoot(), QStringLiteral("/fixture/astrea"));
    QCOMPARE(facade.backendPath(), runtimePaths.backendProgram);
    QCOMPARE(facade.helperPath(), QString());
    QCOMPARE(facade.astreaLaunch(), runtimePaths.launcherProgram);
    QCOMPARE(facade.recentVirtualPath(), QStringLiteral("recent://"));
    QVERIFY(facade.trashFilesPath().endsWith(QStringLiteral("/.local/share/Trash/files")));

    facade.setDialogActive(true);
    facade.setDialogMode(QStringLiteral("open-file"));
    facade.setDialogFilePatterns({QStringLiteral("*.txt")});
    QVERIFY(facade.dialogActive());
    QCOMPARE(facade.dialogMode(), QStringLiteral("open-file"));
    QCOMPARE(facade.dialogFilePatterns(), QStringList {QStringLiteral("*.txt")});
    QVERIFY(facade.fileMatchesDialogFilter(QStringLiteral("notes.txt"), false));
    QVERIFY(!facade.fileMatchesDialogFilter(QStringLiteral("notes.png"), false));
    QVERIFY(facade.fileMatchesDialogFilter(QStringLiteral("folder"), true));

    const double originalZoom = facade.zoomLevel();
    facade.setZoomLevel(99.0);
    QCOMPARE(facade.zoomLevel(), 2.0);
    facade.resetZoom();
    QCOMPARE(facade.zoomLevel(), 1.0);
    QVERIFY(originalZoom >= 0.75);
}

void AppStateFacadeTest::propagatesNavigationAndBackendFailure()
{
    FacadeFixture fixture;
    AppStateFacade facade(
        &fixture.navigation,
        &fixture.selection,
        &fixture.model);
    QSignalSpy pathSpy(&facade, &AppStateFacade::currentPathChanged);
    QSignalSpy errorSpy(&facade, &AppStateFacade::loadErrorChanged);

    const BackendRequestId requestId = facade.navigateTo(QStringLiteral("/fixture"));
    QVERIFY(requestId != 0);
    QCOMPARE(facade.currentPath(), QStringLiteral("/fixture"));
    QVERIFY(pathSpy.count() > 0);

    fixture.client.failRequest(requestId, QStringLiteral("io"), QStringLiteral("fixture failure"));
    QTRY_COMPARE(facade.loadError(), QStringLiteral("fixture failure"));
    QVERIFY(errorSpy.count() > 0);
}

void AppStateFacadeTest::preservesSelectionAcrossModelRefresh()
{
    FacadeFixture fixture;
    AppStateFacade facade(
        &fixture.navigation,
        &fixture.selection,
        &fixture.model);

    DirectoryEntry first;
    first.fileName = QStringLiteral("first.txt");
    first.filePath = QStringLiteral("/fixture/first.txt");
    DirectoryEntry second;
    second.fileName = QStringLiteral("second.txt");
    second.filePath = QStringLiteral("/fixture/second.txt");
    fixture.model.setEntries({first, second}, 1);
    facade.selectByName(QStringLiteral("second.txt"));
    QCOMPARE(facade.selectedFile(), QStringLiteral("second.txt"));

    DirectoryEntry refreshed = second;
    refreshed.fileSize = 42;
    fixture.model.setEntries({refreshed, first}, 2);
    QCOMPARE(facade.selectedFile(), QStringLiteral("second.txt"));
    QCOMPARE(facade.selectedFiles(), QStringList {QStringLiteral("second.txt")});
}

void AppStateFacadeTest::delegatesQmlModelMutationsToNativeBoundary()
{
    FacadeFixture fixture;
    AppStateFacade facade(
        &fixture.navigation,
        &fixture.selection,
        &fixture.model);

    QVariantMap first;
    first.insert(QStringLiteral("fileName"), QStringLiteral("first.txt"));
    first.insert(QStringLiteral("filePath"), QStringLiteral("/fixture/first.txt"));
    first.insert(QStringLiteral("fileKind"), QStringLiteral("TXT"));
    QVariantMap second;
    second.insert(QStringLiteral("fileName"), QStringLiteral("second.txt"));
    second.insert(QStringLiteral("filePath"), QStringLiteral("/fixture/second.txt"));
    second.insert(QStringLiteral("fileKind"), QStringLiteral("TXT"));

    QSignalSpy revisionSpy(&facade, &AppStateFacade::fileModelRevisionChanged);
    QCOMPARE(facade.fileModelRevision(), 0);
    QVERIFY(facade.replaceFileModel({first, second}));
    QCOMPARE(fixture.model.count(), 2);
    facade.selectByName(QStringLiteral("second.txt"));

    QVariantMap update;
    update.insert(QStringLiteral("filePath"), QStringLiteral("/fixture/first.txt"));
    update.insert(QStringLiteral("fileKind"), QStringLiteral("IMAGE"));
    QCOMPARE(facade.updateFileModelMetadata({update}), 1);
    QCOMPARE(
        fixture.model.data(fixture.model.index(0, 0), DirectoryModel::FileKindRole).toString(),
        QStringLiteral("IMAGE"));
    QVERIFY(revisionSpy.count() >= 2);
    QCOMPARE(facade.fileModelRevision(), revisionSpy.count());

    QCOMPARE(
        facade.removePathsFromFileModel({QStringLiteral("/fixture/second.txt")}),
        1);
    QCOMPARE(fixture.model.count(), 1);
    QVERIFY(facade.selectedFiles().isEmpty());
    QCOMPARE(facade.selectedFile(), QString());
}

void AppStateFacadeTest::routesRecentOperationsToNativeBoundary()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());

    RecentSourcePaths paths;
    paths.finderPath = QDir(directory.path()).filePath(QStringLiteral("finder.json"));
    paths.launchHistoryPath = QDir(directory.path()).filePath(QStringLiteral("history.jsonl"));
    paths.xbelPath = QDir(directory.path()).filePath(QStringLiteral("recent.xbel"));

    QVector<std::function<void()>> jobs;
    RecentStore store(
        paths,
        nullptr,
        [&jobs](std::function<void()> job) { jobs.append(std::move(job)); });
    RecentController recent(&store);
    FacadeFixture fixture;
    AppStateFacade facade(facadeDependencies(fixture, nullptr, nullptr, nullptr, nullptr, nullptr,
                                              &recent));

    DirectoryEntry entry;
    entry.fileName = QStringLiteral("notes.txt");
    entry.filePath = QStringLiteral("/fixture/notes.txt");
    entry.fileUrl = QUrl::fromLocalFile(entry.filePath);
    entry.fileSize = 42;
    entry.fileKind = QStringLiteral("TXT");
    QVERIFY(fixture.model.applyEntries({entry}, 1));

    facade.loadRecent();
    QCOMPARE(jobs.size(), 1);

    facade.recordRecentAccess(entry.filePath, false, entry.fileUrl.toString());
    QCOMPARE(recent.currentEntries().size(), 1);
    QCOMPARE(recent.currentEntries().constFirst().fileName, entry.fileName);
    QCOMPARE(recent.currentEntries().constFirst().fileSize, entry.fileSize);

    const QString missing = directory.filePath(QStringLiteral(".rascunho.ação"));
    const QString suppliedUrl = QStringLiteral("file:///fixture/custom");
    facade.recordRecentAccess(missing, false, suppliedUrl);
    const auto records = recent.currentEntries();
    QCOMPARE(records.size(), 2);
    const auto fallback = std::find_if(records.cbegin(), records.cend(), [&](const auto &item) {
        return item.filePath == missing;
    });
    QVERIFY(fallback != records.cend());
    QCOMPARE(fallback->fileName, QStringLiteral(".rascunho.ação"));
    QCOMPARE(fallback->fileKind, QStringLiteral("AÇÃO"));
    QCOMPARE(fallback->fileUrl, QUrl(suppliedUrl));
    QCOMPARE(fallback->fileSize, -1);
    QVERIFY(fallback->fileHidden);
    QVERIFY(!fallback->fileExecutable);

    facade.recordRecentAccess(QStringLiteral("recent://"), false, QString());
    QCOMPARE(recent.currentEntries().size(), 2);
    facade.setDialogActive(true);
    facade.recordRecentAccess(QStringLiteral("/fixture/other.txt"), false, QString());
    QCOMPARE(recent.currentEntries().size(), 2);
}

void AppStateFacadeTest::projectsArchiveCompletionThroughFilesystemActionFinished()
{
    FacadeFixture fixture;
    ArchiveOperationService archiveService(&fixture.client);
    ArchiveController archive(&archiveService, &fixture.navigation);
    AppStateFacade facade(facadeDependencies(
        fixture, nullptr, nullptr, &archive));
    QSignalSpy actionSpy(&facade, &AppStateFacade::filesystemActionFinished);

    facade.startArchiveExtraction(QStringLiteral("/tmp/first.zip"), QStringLiteral("first"));
    QCOMPARE(fixture.client.archiveOperationRequests().size(), 1);
    ArchiveOperationResult completed;
    completed.operation = QStringLiteral("extract");
    completed.state = QStringLiteral("success");
    completed.destination = QStringLiteral("/tmp/actual-first");
    completed.progress = 1.0;
    completed.percent = 100;
    completed.doneCount = 1;
    completed.totalCount = 1;
    fixture.client.completeArchiveOperation(1, completed);

    QTRY_COMPARE(actionSpy.count(), 1);
    const QList<QVariant> arguments = actionSpy.constFirst();
    QCOMPARE(arguments.at(0).toULongLong(), quint64(1));
    QCOMPARE(arguments.at(1).toString(), QStringLiteral("extract"));
    QCOMPARE(arguments.at(2).toBool(), true);
    QCOMPARE(
        arguments.at(3).toMap().value(QStringLiteral("destination")).toString(),
        QStringLiteral("/tmp/actual-first"));
    QCOMPARE(arguments.at(4).toString(), QString());
}

void AppStateFacadeTest::matchesDialogWildcardsLikeQt()
{
    FacadeFixture fixture;
    AppStateFacade facade(facadeDependencies(fixture));
    const QStringList patterns {
        "*.TXT", "?.txt", "[!a-z]*", "[[:alpha:]]*", "[]a]*", "[^]*]",
        "[a/b]", "[z-a]", "foo[", "literal.(x)+", "foo\\bar", "a/b*", "",
    };
    const QStringList names {
        "À.TXT", "a.txt", "🌙.txt", "a/b.txt", "1", "Zebra", "]ab", "foo[",
        "a]", "literal.(x)+", "foo\\bar", "a/b1", "\n", "",
    };
    for (const auto &pattern : patterns) {
        facade.setDialogFilePatterns({pattern});
        const QRegularExpression reference(
            QRegularExpression::wildcardToRegularExpression(pattern),
            QRegularExpression::CaseInsensitiveOption);
        for (const auto &name : names) {
            const bool expected = reference.isValid() && reference.match(name).hasMatch();
            QVERIFY2(facade.fileMatchesDialogFilter(name, false) == expected,
                     qPrintable(QStringLiteral("pattern=%1 name=%2").arg(pattern, name)));
        }
    }
}

void AppStateFacadeTest::dialogStateTransitionsPreserveQStringSemantics()
{
    FacadeFixture fixture;
    AppStateFacade facade(facadeDependencies(fixture));
    QSignalSpy changed(&facade, &AppStateFacade::dialogStateChanged);

    facade.setDialogActive(false);
    facade.setDialogMode(QStringLiteral("browse"));
    facade.setDialogFilePatterns({});
    QCOMPARE(changed.count(), 0);

    QString malformed;
    malformed.append(QChar(0xd800));
    malformed.append(QChar(0xdc00));
    facade.setDialogMode(malformed);
    QCOMPARE(facade.dialogMode(), malformed);
    QCOMPARE(changed.count(), 1);
    facade.setDialogMode(malformed);
    QCOMPARE(changed.count(), 1);
    facade.setDialogFilePatterns({malformed, QStringLiteral("*.txt")});
    QCOMPARE(facade.dialogFilePatterns(), QStringList({malformed, QStringLiteral("*.txt")}));
    QCOMPARE(changed.count(), 2);
    facade.setDialogFilePatterns({malformed, QStringLiteral("*.txt")});
    QCOMPARE(changed.count(), 2);

    bool reentered = false;
    QStringList modesAtSignal;
    connect(&facade, &AppStateFacade::dialogStateChanged, &facade, [&] {
        modesAtSignal.append(facade.dialogMode());
        if (!reentered) {
            reentered = true;
            facade.setDialogMode(QStringLiteral("reentrant"));
        }
    });
    facade.setDialogActive(true);
    QVERIFY(reentered);
    QVERIFY(facade.dialogActive());
    QCOMPARE(facade.dialogMode(), QStringLiteral("reentrant"));
    QCOMPARE(changed.count(), 4);
    QCOMPARE(modesAtSignal, QStringList({malformed, QStringLiteral("reentrant")}));
}

void AppStateFacadeTest::normalizesNetworkAddressBeforeDispatch()
{
    FacadeFixture fixture;
    FilesystemService filesystem(&fixture.client);
    auto dependencies = facadeDependencies(fixture);
    dependencies.filesystem = &filesystem;
    AppStateFacade facade(dependencies);

    QCOMPARE(facade.connectToNetwork(QStringLiteral(" \t ")), quint64(0));
    QVERIFY(fixture.client.utilityRequests().isEmpty());
    QVERIFY(facade.connectToNetwork(QStringLiteral("  servidor/pasta  ")) != 0);
    QCOMPARE(fixture.client.utilityRequests().constLast().arguments,
             QStringList{QStringLiteral("smb://servidor/pasta")});
    QCOMPARE(facade.normalizedNetworkAddress(QStringLiteral("\ufeff sftp://servidor \t")),
             QStringLiteral("sftp://servidor"));
}

void AppStateFacadeTest::routesOnlyCurrentNetworkCompletions()
{
    FacadeFixture fixture;
    FilesystemService filesystem(&fixture.client);
    auto dependencies = facadeDependencies(fixture);
    dependencies.filesystem = &filesystem;
    AppStateFacade facade(dependencies);
    QSignalSpy dialog(&facade, &AppStateFacade::networkConnectRequested);
    QSignalSpy browse(&facade, &AppStateFacade::networkBrowseRequested);
    QSignalSpy mount(&facade, &AppStateFacade::networkMountFinished);
    QSignalSpy generic(&facade, &AppStateFacade::filesystemActionFinished);

    const auto stale = facade.requestNetworkMountProbe(facade.networkRootPath());
    const auto current = facade.requestNetworkMountProbe(facade.networkRootPath());
    UtilityResult result;
    result.operation = QStringLiteral("network-mount-probe");
    result.ok = true;
    fixture.client.completeUtility(stale, result);
    QTRY_COMPARE(generic.count(), 1);
    QCOMPARE(dialog.count(), 0);
    QCOMPARE(browse.count(), 0);
    fixture.client.completeUtility(current, result);
    QTRY_COMPARE(dialog.count(), 1);

    const auto mounted = facade.requestNetworkMountProbe(facade.networkRootPath());
    result.data.insert(QStringLiteral("mountCount"), 1);
    fixture.client.completeUtility(mounted, result);
    QTRY_COMPARE(browse.count(), 1);

    const auto failed = facade.connectToNetwork(QStringLiteral("server"));
    QVERIFY(failed != 0);
    QCOMPARE(facade.connectToNetwork(QStringLiteral("other")), quint64(0));
    result = {};
    result.operation = QStringLiteral("network-mount");
    result.errorMessage = QStringLiteral("mount failed");
    fixture.client.completeUtility(failed, result);
    QTRY_COMPARE(mount.count(), 1);
    QCOMPARE(mount.first().at(0).toBool(), false);
    QCOMPARE(mount.first().at(1).toString(), QStringLiteral("mount failed"));
    QCOMPARE(browse.count(), 1);

    const auto retry = facade.connectToNetwork(QStringLiteral("server"));
    QVERIFY(retry != 0);
    result.ok = true;
    result.errorMessage.clear();
    fixture.client.completeUtility(retry, result);
    QTRY_COMPARE(browse.count(), 2);
    QCOMPARE(mount.count(), 2);
    QCOMPARE(mount.last().at(0).toBool(), true);
}

void AppStateFacadeTest::retainsSelectionWhenDeleteFails()
{
    FacadeFixture fixture;
    QVERIFY(fixture.model.applyEntries(
        {facadeSelectionEntry(QStringLiteral("item.txt"), QStringLiteral("/fixture/item.txt"))},
        1));
    fixture.selection.selectByPath(QStringLiteral("/fixture/item.txt"));
    FilesystemService filesystem(&fixture.client);
    AppStateFacade facade(facadeDependencies(
        fixture, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, &filesystem));

    facade.deleteSelected();
    fixture.client.failRequest(1, QStringLiteral("permission_denied"), QStringLiteral("denied"));
    QTRY_COMPARE(fixture.selection.selectedPaths(), QStringList({QStringLiteral("/fixture/item.txt")}));

    facade.deleteSelected();
    UtilityResult result;
    result.requestId = 2;
    result.operation = QStringLiteral("trash");
    result.ok = true;
    fixture.client.completeUtility(2, result);
    QTRY_VERIFY(fixture.selection.selectedPaths().isEmpty());
}

void AppStateFacadeTest::removesOnlyCompletedTrashItemsFromSelection()
{
    FacadeFixture fixture;
    QVERIFY(fixture.model.applyEntries({
        facadeSelectionEntry(QStringLiteral("a"), QStringLiteral("/fixture/a")),
        facadeSelectionEntry(QStringLiteral("b"), QStringLiteral("/fixture/b"))}, 1));
    fixture.selection.selectAll();
    FilesystemService filesystem(&fixture.client);
    AppStateFacade facade(facadeDependencies(
        fixture, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, &filesystem));
    facade.deleteSelected();
    UtilityResult result;
    result.requestId = 1;
    result.operation = QStringLiteral("trash");
    result.ok = false;
    result.data.insert(QStringLiteral("items"), QJsonArray{
        QJsonObject{{QStringLiteral("path"), QStringLiteral("/fixture/a")},
                    {QStringLiteral("status"), QStringLiteral("trashed")}},
        QJsonObject{{QStringLiteral("path"), QStringLiteral("/fixture/b")},
                    {QStringLiteral("status"), QStringLiteral("failed")}}});
    fixture.client.completeUtility(1, result);
    QTRY_COMPARE(fixture.selection.selectedPaths(), QStringList({QStringLiteral("/fixture/b")}));
}

void AppStateFacadeTest::permanentDeletePreservesPositionalTrashMetadata()
{
    FacadeFixture fixture;
    FilesystemService filesystem(&fixture.client);
    auto dependencies = facadeDependencies(fixture);
    dependencies.filesystem = &filesystem;
    AppStateFacade facade(dependencies);

    const auto request = facade.navigateTo(QStringLiteral("trash:///"));
    QCOMPARE(facade.currentPath(), QStringLiteral("trash://"));
    const QString firstPath = QStringLiteral("/fixture/first");
    const QString secondPath = QStringLiteral("/fixture/second");
    const QString infoPath = QStringLiteral("/fixture/info/second.trashinfo");
    auto first = facadeSelectionEntry(QStringLiteral("first"), firstPath);
    auto second = facadeSelectionEntry(QStringLiteral("second"), secondPath);
    second.trashInfoPath = infoPath;
    fixture.client.completeList(request, {first, second});
    QTRY_COMPARE(fixture.model.count(), 2);
    fixture.selection.selectAll();
    facade.deleteSelected();
    QCOMPARE(fixture.client.utilityRequests().size(), 1);
    const auto deletion = fixture.client.utilityRequests().constFirst();
    QCOMPARE(deletion.operation, QStringLiteral("delete-permanently"));
    QCOMPARE(deletion.arguments, (QStringList{firstPath, secondPath, QStringLiteral("--metadata"), QString(), infoPath}));
}

void AppStateFacadeTest::resetsArchivePresentationStateAcrossOperations()
{
    FacadeFixture fixture;
    ArchiveOperationService archiveService(&fixture.client);
    ArchiveController archive(&archiveService, &fixture.navigation);
    AppStateFacade facade(facadeDependencies(
        fixture, nullptr, nullptr, &archive));

    facade.startArchiveExtraction(
        QStringLiteral("/fixture/archive.tar"), QStringLiteral("Extracted"));
    QCOMPARE(facade.archiveExtractionRunning(), true);
    QCOMPARE(facade.archiveExtractionProgress(), 0.0);
    QCOMPARE(facade.archiveExtractionPercent(), 0);
    QCOMPARE(facade.archiveExtractionDoneCount(), 0);
    QCOMPARE(facade.archiveExtractionTotalCount(), 0);
    QVERIFY(facade.archiveExtractionDestination().endsWith(QStringLiteral("/Extracted")));
    QCOMPARE(fixture.client.archiveOperationRequests().size(), 1);
    QCOMPARE(fixture.client.archiveOperationRequests().constLast().kind, QStringLiteral("extract"));

    ArchiveOperationResult extracted;
    extracted.operation = QStringLiteral("extract");
    extracted.state = QStringLiteral("success");
    extracted.destination = QStringLiteral("/fixture/Extracted-1");
    extracted.progress = 1.0;
    extracted.percent = 100;
    extracted.doneCount = 1;
    extracted.totalCount = 1;
    fixture.client.completeArchiveOperation(1, extracted);
    QTRY_COMPARE(facade.archiveExtractionRunning(), false);
    QCOMPARE(facade.archiveExtractionPercent(), 100);
    QCOMPARE(facade.archiveExtractionProgress(), 1.0);
    QCOMPARE(facade.archiveExtractionDoneCount(), 1);
    QCOMPARE(facade.archiveExtractionTotalCount(), 1);
    QCOMPARE(facade.archiveExtractionDestination(), QStringLiteral("/fixture/Extracted-1"));

    facade.startFolderCompression(QStringLiteral("/fixture/folder"), QStringLiteral("zip"));
    QCOMPARE(facade.archiveExtractionRunning(), true);
    QCOMPARE(facade.archiveExtractionProgress(), 0.0);
    QCOMPARE(facade.archiveExtractionPercent(), 0);
    QCOMPARE(facade.archiveExtractionDoneCount(), 0);
    QCOMPARE(facade.archiveExtractionTotalCount(), 0);
    QVERIFY(facade.archiveExtractionDestination().endsWith(QStringLiteral("/folder.zip")));
    QCOMPARE(facade.archiveExtractionError(), QString());
    QCOMPARE(fixture.client.archiveOperationRequests().size(), 2);
    QCOMPARE(fixture.client.archiveOperationRequests().constLast().kind, QStringLiteral("create"));

    ArchiveOperationResult compressed;
    compressed.operation = QStringLiteral("create");
    compressed.state = QStringLiteral("provider-failed");
    compressed.errorMessage = QStringLiteral("archive failed");
    fixture.client.completeArchiveOperation(2, compressed);
    QTRY_COMPARE(facade.archiveExtractionRunning(), false);
    QCOMPARE(facade.archiveExtractionError(), QStringLiteral("archive failed"));
    QCOMPARE(facade.archiveExtractionTotalCount(), 0);
    QVERIFY(facade.archiveExtractionDestination().endsWith(QStringLiteral("/folder.zip")));
}

void AppStateFacadeTest::delegatesPreviewSchedulingToNativeController()
{
    FacadeFixture fixture;
    DirectoryEntry entry = facadeSelectionEntry(
        QStringLiteral("clip.mp4"),
        QStringLiteral("/fixture/clip.mp4"));
    entry.fileSize = 12;
    fixture.model.applyEntries({entry}, 0);
    AppStateFacade facade(facadeDependencies(fixture));

    facade.requestVisibleThumbnailRange(0, 0, 256);
    QTRY_COMPARE(fixture.client.utilityRequests().size(), 1);
    QCOMPARE(
        fixture.client.utilityRequests().constFirst().operation,
        QStringLiteral("thumbnail-batch"));
    const QStringList expectedVisibleArguments {
        QStringLiteral("256"),
        QStringLiteral("/fixture/clip.mp4")};
    QCOMPARE(
        fixture.client.utilityRequests().constFirst().arguments,
        expectedVisibleArguments);

    facade.requestSelectedThumbnail(entry.filePath, 640);
    UtilityResult result;
    result.operation = QStringLiteral("thumbnail-batch");
    result.ok = true;
    result.data.insert(QStringLiteral("items"), QJsonArray {});
    fixture.client.completeUtility(1, result);
    QTRY_COMPARE(fixture.client.utilityRequests().size(), 2);
    const QStringList expectedSelectedArguments {QStringLiteral("640"), entry.filePath};
    QCOMPARE(
        fixture.client.utilityRequests().constLast().arguments,
        expectedSelectedArguments);
}

void AppStateFacadeTest::closingPreviewPanelKeepsThumbnailScheduling()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    SettingsService settings(directory.filePath(QStringLiteral("explorer.conf")));
    ExplorerSettingsController settingsController(&settings);
    FacadeFixture fixture;
    settingsController.bindNavigation(&fixture.navigation);
    fixture.navigation.setPreviewController(&fixture.preview);
    fixture.model.applyEntries({facadeSelectionEntry(
        QStringLiteral("image.jpg"), QStringLiteral("/fixture/image.jpg"))}, 0);
    AppStateFacade facade(facadeDependencies(fixture, &settingsController));

    QVERIFY(!facade.showPreview());
    QVERIFY(facade.previewsEnabled());
    facade.setShowPreview(true);
    facade.setShowPreview(false);
    QVERIFY(facade.previewsEnabled());
    facade.requestVisibleThumbnailRange(0, 0, 256);
    QTRY_COMPARE(fixture.client.utilityRequests().size(), 1);

    facade.setShowPreview(true);
    facade.setPreviewsEnabled(false);
    QVERIFY(facade.showPreview());
    QVERIFY(!facade.previewsEnabled());
    facade.setPreviewsEnabled(true);
    QVERIFY(facade.previewsEnabled());
    QVERIFY(facade.showPreview());
}

void AppStateFacadeTest::fallbackPreviewStateLivesInRustAndNotifiesOnlyOnChange()
{
    FacadeFixture fixture;
    AppStateFacade facade(facadeDependencies(fixture));
    QSignalSpy changed(&facade, &AppStateFacade::showPreviewChanged);

    QVERIFY(!facade.showPreview());
    facade.setShowPreview(false);
    QCOMPARE(changed.size(), 0);
    facade.setShowPreview(true);
    QVERIFY(facade.showPreview());
    QCOMPARE(changed.size(), 1);
    facade.setShowPreview(true);
    QCOMPARE(changed.size(), 1);
    facade.setShowPreview(false);
    QVERIFY(!facade.showPreview());
    QCOMPARE(changed.size(), 2);
}

void AppStateFacadeTest::openWithDiscoveryPathPreservesUtf16AcrossReentrancy()
{
    FacadeFixture fixture;
    OpenWithController openWith;
    AppStateFacade facade(facadeDependencies(
        fixture, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, &openWith));
    QString invalidPath = QStringLiteral("/fixture/");
    invalidPath.append(QChar(0xd800));
    const QString nextPath = QStringLiteral("/fixture/reentrant");
    QList<QString> readyPaths;
    bool reenter = true;
    connect(&facade, &AppStateFacade::openWithReady, &facade,
            [&](const QString &path, const QVariantList &) {
                readyPaths.append(path);
                if (reenter) {
                    reenter = false;
                    facade.openWithApplications(nextPath);
                }
            });

    facade.openWithApplications(invalidPath);
    openWith.setApplications({});
    QCOMPARE(readyPaths.size(), 1);
    QCOMPARE(readyPaths.constFirst(), invalidPath);

    openWith.setApplications({});
    QCOMPARE(readyPaths.size(), 2);
    QCOMPARE(readyPaths.constLast(), nextPath);

    int callbacksAfterDestruction = 0;
    auto *shortLivedFacade = new AppStateFacade(facadeDependencies(
        fixture, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, &openWith));
    shortLivedFacade->openWithApplications(QStringLiteral("/fixture/short-lived"));
    connect(&openWith, &OpenWithController::applicationsChanged, shortLivedFacade,
            [&callbacksAfterDestruction]() { ++callbacksAfterDestruction; });
    delete shortLivedFacade;
    openWith.setApplications({});
    QCOMPARE(callbacksAfterDestruction, 0);
}

void AppStateFacadeTest::selectedUriListUsesCanonicalEncodingAndSelectionOrder()
{
    FacadeFixture fixture;
    const QString firstPath = QStringLiteral("/fixture/space folder#1");
    const QString secondPath = QStringLiteral("/fixture/测试 folder%2");
    fixture.model.applyEntries({
        facadeSelectionEntry(QStringLiteral("space folder#1"), firstPath),
        facadeSelectionEntry(QStringLiteral("测试 folder%2"), secondPath),
    }, 0);
    AppStateFacade facade(facadeDependencies(fixture));

    facade.selectByPath(firstPath);
    facade.handleSelection(QStringLiteral("测试 folder%2"), 1, true, false, false);

    const QStringList selected {firstPath, secondPath};
    QCOMPARE(facade.selectedPathsInCurrentFolder(), selected);
    QCOMPARE(
        facade.selectedUriListInCurrentFolder(),
        QString::fromUtf8(fileUriListData(selected)));
}

QTEST_GUILESS_MAIN(AppStateFacadeTest)

#include "tst_app_state_facade.moc"
