#include "explorer_application.h"
#include <AstreaSDK/Core.hpp>

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QGuiApplication>
#include <QQmlContext>
#include <QQmlEngine>
#include <QQmlApplicationEngine>
#include <QProcessEnvironment>
#include <QStandardPaths>
#include <QTextStream>
#include <QTimer>

#include <memory>
#include <QUrl>
#include <QString>
#include <QDebug>

#include <QtQml/qqml.h>
#include <QQuickWindow>

#include "backend/persistent_worker_transport.h"
#include "backend/rust_backend_client.h"
#include "controllers/app_state_facade.h"
#include "controllers/archive_controller.h"
#include "controllers/device_controller.h"
#include "controllers/explorer_settings_controller.h"
#include "controllers/file_operations_controller.h"
#include "controllers/navigation_controller.h"
#include "controllers/preview_controller.h"
#include "controllers/thumbnail_preparation_controller.h"
#include "services/thumbnail_preparation_policy.h"
#include "controllers/open_with_controller.h"
#include "controllers/portal_controller.h"
#include "controllers/recent_controller.h"
#include "controllers/selection_controller.h"
#include "controllers/sidebar_favorites_controller.h"
#include "models/directory_model.h"
#include "runtime/astrea_icon_image_provider.h"
#include "runtime/thumbnail_image_provider.h"
#include "runtime/explorer_runtime_paths.h"
#include "runtime/startup_trace.h"
#include "services/clipboard_service.h"
#include "services/archive_operation_service.h"
#include "services/directory_metrics_service.h"
#include "services/directory_watch_service.h"
#include "services/desktop_application_catalog.h"
#include "services/file_operation_service.h"
#include "services/filesystem_service.h"
#include "services/icon_theme_service.h"
#include "services/launch_service.h"
#include "services/windows_launch_controller.h"
#include "services/wallpaper_service.h"
#include "services/settings_service.h"

namespace {
constexpr auto kApplicationName = "Explorer";
constexpr auto kOrganizationName = "agony";
constexpr auto kOrganizationDomain = "local";
constexpr auto kBootstrapModuleUri = "Astrea.Explorer.Native";
constexpr auto kBootstrapTypeName = "NativeBootstrap";
constexpr auto kNativeAppStateTypeName = "NativeAppState";
constexpr auto kSelfTestArgument = "--self-test";
constexpr auto kBootstrapArgument = "--bootstrap";

// Startup trace only: logs each distinct on-screen model state (rows, rows with listed icon names, rows
// refined by the metadata pass, loading flag) as frames are swapped, so a navigation's visible sequence can be read from the log.
// ASTREA_EXPLORER_TRACE_NAVIGATE=<path> additionally navigates there 1.5 s after start, as a
// reproducible cold-navigation driver.
void traceNavigationFrames(
    QQmlApplicationEngine &engine,
    Astrea::Explorer::Native::Backend::NavigationController &navigation,
    Astrea::Explorer::Native::Backend::DirectoryModel &model)
{
    using Astrea::Explorer::Native::Runtime::StartupTrace::mark;
    const auto roots = engine.rootObjects();
    auto *window = roots.isEmpty() ? nullptr : qobject_cast<QQuickWindow *>(roots.constFirst());
    if (window == nullptr) {
        return;
    }
    auto lastState = std::make_shared<QString>();
    QObject::connect(window, &QQuickWindow::frameSwapped, window,
        [&navigation, &model, lastState] {
            int named = 0;
            int refined = 0;
            const int count = model.count();
            for (int row = 0; row < count; ++row) {
                const QModelIndex index = model.index(row, 0);
                if (!model.data(index, Astrea::Explorer::Native::Backend::DirectoryModel::FileIconNamesRole)
                         .toStringList()
                         .isEmpty()) {
                    ++named;
                }
                if (model.data(index, Astrea::Explorer::Native::Backend::DirectoryModel::FileIconMetadataReadyRole)
                        .toBool()) {
                    ++refined;
                }
            }
            const QString state = QStringLiteral("path=%1 rows=%2 iconsNamed=%3 metadataRefined=%4 loading=%5")
                .arg(navigation.currentPath())
                .arg(count)
                .arg(named)
                .arg(refined)
                .arg(navigation.loading() ? 1 : 0);
            if (state != *lastState) {
                *lastState = state;
                mark(QStringLiteral("frame.state"), state);
            }
        });

    // Main.qml drives the navigation through AppState.navigateTo so the cold-navigation cover is exercised.
    const QString navigateTarget = qEnvironmentVariable("ASTREA_EXPLORER_TRACE_NAVIGATE").trimmed();
    if (!navigateTarget.isEmpty()) {
        engine.rootContext()->setContextProperty(QStringLiteral("astreaTraceNavigateTarget"), navigateTarget);
    }
}

QVariantMap readJsonMap(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        return {};
    }
    const QJsonDocument document = QJsonDocument::fromJson(file.readAll());
    return document.isObject() ? document.object().toVariantMap() : QVariantMap{};
}

QString configuredLanguage(const QString &configRoot)
{
    const QString configPath = QDir(configRoot).filePath(
        QStringLiteral("AstreaOS/system/settings.json"));
    const QVariantMap settings = readJsonMap(configPath);
    const QStringList keys = {
        QStringLiteral("language"),
        QStringLiteral("locale"),
        QStringLiteral("ui_language"),
        QStringLiteral("lang")};
    for (const QString &key : keys) {
        QString value = settings.value(key).toString().trimmed();
        if (!value.isEmpty()) {
            return value.replace(QLatin1Char('-'), QLatin1Char('_'));
        }
    }
    return QStringLiteral("en_US");
}

struct I18nContext final {
    QString language;
    QVariantMap strings;
    QVariantMap fallbackStrings;
    QVariantMap messages;
};

I18nContext loadI18nContext(const QString &runtimeRoot)
{
    const QString catalogRoot = QDir(runtimeRoot).filePath(QStringLiteral("System/i18n"));
    const QVariantMap fallbackStrings = readJsonMap(
        QDir(catalogRoot).filePath(QStringLiteral("en_US.json")));
    QString language = configuredLanguage(
        QStandardPaths::writableLocation(QStandardPaths::ConfigLocation));
    const QStringList catalogs = QDir(catalogRoot).entryList(
        {QStringLiteral("*.json")}, QDir::Files);
    QString matchedLanguage;
    for (const QString &catalog : catalogs) {
        const QString candidate = QFileInfo(catalog).completeBaseName();
        if (candidate.compare(language, Qt::CaseInsensitive) == 0) {
            matchedLanguage = candidate;
            break;
        }
    }
    if (matchedLanguage.isEmpty()) {
        matchedLanguage = QStringLiteral("en_US");
    }
    QVariantMap strings = readJsonMap(
        QDir(catalogRoot).filePath(matchedLanguage + QStringLiteral(".json")));
    if (strings.isEmpty() && matchedLanguage != QStringLiteral("en_US")) {
        matchedLanguage = QStringLiteral("en_US");
        strings = fallbackStrings;
    }

    QVariantMap messages = fallbackStrings;
    for (auto it = strings.cbegin(); it != strings.cend(); ++it) {
        messages.insert(it.key(), it.value());
    }
    return {matchedLanguage, strings, fallbackStrings, messages};
}
}

int ExplorerApplication::run(int argc, char **argv)
{
    using Astrea::Explorer::Native::Runtime::StartupTrace::mark;
    Astrea::Explorer::Native::Runtime::StartupTrace::start();
    mark(QStringLiteral("process.run.begin"));
    QGuiApplication application(argc, argv);
    mark(QStringLiteral("qguiapplication.constructed"));
    QCoreApplication::setApplicationName(QString::fromLatin1(kApplicationName));
    QCoreApplication::setOrganizationName(QString::fromLatin1(kOrganizationName));
    QCoreApplication::setOrganizationDomain(QString::fromLatin1(kOrganizationDomain));

    QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
#ifdef ASTREA_ORBIT_DEVELOPMENT_RUNTIME_ROOT
    if (!environment.contains(QStringLiteral("ASTREA_ROOT"))
        && !environment.contains(QStringLiteral("ASTREA_ORBIT_DEVELOPMENT_RUNTIME_ROOT"))) {
        environment.insert(
            QStringLiteral("ASTREA_ORBIT_DEVELOPMENT_RUNTIME_ROOT"),
            QStringLiteral(ASTREA_ORBIT_DEVELOPMENT_RUNTIME_ROOT));
    }
#endif
    const bool useBootstrap = application.arguments().contains(
        QString::fromLatin1(kBootstrapArgument));
    const bool usePortal = application.arguments().contains(QStringLiteral("--portal"));
    const bool useSelfTest = application.arguments().contains(
        QString::fromLatin1(kSelfTestArgument));

    if (useBootstrap && useSelfTest) {
        QQmlApplicationEngine engine;
        if (!loadBootstrap(engine)) {
            return 1;
        }
        return runSelfTest(engine);
    }

    const auto runtimePaths = Astrea::Explorer::Native::Runtime::ExplorerRuntimeResolver::resolve(
        QCoreApplication::applicationDirPath(),
        QDir::homePath(),
        environment);
    const bool runtimeReady = usePortal
        ? runtimePaths.portalRuntimeReady
        : runtimePaths.normalRuntimeReady;
    if (!runtimeReady && !useBootstrap) {
        for (const QString &diagnostic : runtimePaths.diagnostics) {
            qCritical().noquote() << diagnostic;
            QTextStream(stderr) << diagnostic << Qt::endl;
        }
        if (runtimePaths.resourceRootValid) {
            QTextStream(stderr)
                << (usePortal
                        ? QStringLiteral("Astrea portal runtime is missing required capabilities")
                        : QStringLiteral("Astrea Explorer runtime is missing required capabilities"))
                << Qt::endl;
        }
        return 1;
    }
    if (runtimePaths.valid && !environment.contains(QStringLiteral("ASTREA_ROOT"))) {
        qputenv("ASTREA_ROOT", runtimePaths.root.toUtf8());
    }
    using namespace Astrea::Explorer::Native::Backend;
    using namespace Astrea::Explorer::Native::Services;
    IconThemeService iconThemeService(&application);
    mark(QStringLiteral("services.icon_theme.constructed"));
    PersistentWorkerTransportOptions transportOptions;
    if (runtimePaths.valid) {
        transportOptions.backendProgram = runtimePaths.backendProgram;
    }
    PersistentWorkerTransport transport(transportOptions, &application);
    RustBackendClient backendClient(&transport, &application);
    PersistentWorkerTransportOptions archiveTransportOptions = transportOptions;
    archiveTransportOptions.requestTimeoutMs = 0;
    PersistentWorkerTransport archiveTransport(archiveTransportOptions, &application);
    RustBackendClient archiveBackendClient(&archiveTransport, &application);
    PersistentWorkerTransportOptions directoryMetricsTransportOptions = transportOptions;
    directoryMetricsTransportOptions.requestTimeoutMs = 0;
    PersistentWorkerTransport directoryMetricsTransport(
        directoryMetricsTransportOptions,
        &application);
    RustBackendClient directoryMetricsBackendClient(
        &directoryMetricsTransport,
        &application);
    DirectoryModel directoryModel(&application);
    DirectoryWatchService directoryWatcher(&application);
    SettingsService settings(
        QDir(QDir::homePath()).filePath(QStringLiteral(".config/explorer.conf")));
    ExplorerSettingsController explorerSettingsController(&settings, &application);
    ClipboardService clipboard(QGuiApplication::clipboard());
    LaunchService launchService(runtimePaths.launcherProgram);
    WindowsLaunchController windowsLaunchController(&application);
    DesktopApplicationCatalog applicationCatalog({}, &application);
    MimeAppsService mimeApps;
    mimeApps.setCatalog(&applicationCatalog);
    FileOperationService fileOperationService(&backendClient, &application);
    FilesystemService filesystemService(&backendClient, &application);
    ArchiveOperationService archiveOperationService(&archiveBackendClient, &application);
    DirectoryMetricsService directoryMetricsService(
        &directoryMetricsBackendClient,
        &application);
    FileOperationsController fileOperations(
        &fileOperationService,
        &clipboard,
        &application);
    DeviceController devices(
        &backendClient,
        &application,
        explorerSettingsController.autoMountDeviceIdsJson());
    OpenWithController openWith(&launchService, &application);
    openWith.setCatalog(&applicationCatalog);
    openWith.setMimeAppsService(&mimeApps);
    WallpaperService wallpaper(&application);
    PortalController portal(&application);
    NavigationController navigation(
        &backendClient,
        &directoryModel,
        &directoryWatcher,
        &application);
    PreviewController previewController(&backendClient, &directoryModel, &application);
    navigation.setPreviewController(&previewController);
    explorerSettingsController.bindNavigation(&navigation);
    explorerSettingsController.bindDeviceController(&devices);
    ThumbnailPreparationPolicy thumbnailPolicy(
        QDir(QStandardPaths::writableLocation(QStandardPaths::GenericStateLocation))
            .filePath(QStringLiteral("Astrea/explorer/thumbnail-preparation.json")),
        {QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation),
         QStandardPaths::writableLocation(QStandardPaths::PicturesLocation),
         QStandardPaths::writableLocation(QStandardPaths::MoviesLocation)});
    thumbnailPolicy.load();
    ThumbnailPreparationController thumbnailPreparation(
        &backendClient, &previewController, &thumbnailPolicy, {}, &application);
    SidebarFavoritesController sidebarFavorites(&explorerSettingsController, &application);
    ArchiveController archive(&archiveOperationService, &navigation, &application);
    mark(QStringLiteral("services.archive.refresh_capabilities.begin"));
    archive.refreshCapabilities();
    mark(QStringLiteral("services.archive.refresh_capabilities.end"));
    RecentSourcePaths recentSources;
    recentSources.finderPath = QDir(QDir::homePath()).filePath(
        QStringLiteral(".local/state/Astrea/finder-recents.json"));
    recentSources.launchHistoryPath = QDir(QDir::homePath()).filePath(
        QStringLiteral(".local/state/Astrea/launch/history.jsonl"));
    recentSources.xbelPath = QDir(QDir::homePath()).filePath(
        QStringLiteral(".local/share/recently-used.xbel"));
    recentSources.limit = 60;
    mark(QStringLiteral("services.archive_and_metrics.constructed"));
    RecentStore recentStore(recentSources, &application, {}, &applicationCatalog);
    mark(QStringLiteral("services.recent_store.constructed"));
    mark(QStringLiteral("services.application_catalog.discover.begin"));
    applicationCatalog.discover();
    mark(QStringLiteral("services.application_catalog.discover.end"));
    RecentController recentController(&recentStore, &application);
    navigation.setRecentController(&recentController, recentSources);
    SelectionController selection(&directoryModel, &application);
    AppStateFacadeDependencies appStateDependencies;
    appStateDependencies.navigation = &navigation;
    appStateDependencies.selection = &selection;
    appStateDependencies.model = &directoryModel;
    appStateDependencies.preview = &previewController;
    appStateDependencies.thumbnailPreparation = &thumbnailPreparation;
    appStateDependencies.settings = &explorerSettingsController;
    appStateDependencies.sidebarFavorites = &sidebarFavorites;
    appStateDependencies.archive = &archive;
    appStateDependencies.fileOperations = &fileOperations;
    appStateDependencies.devices = &devices;
    appStateDependencies.recent = &recentController;
    appStateDependencies.filesystem = &filesystemService;
    appStateDependencies.directoryMetrics = &directoryMetricsService;
    appStateDependencies.openWith = &openWith;
    appStateDependencies.launch = &launchService;
    appStateDependencies.windowsLaunch = &windowsLaunchController;
    appStateDependencies.wallpaper = &wallpaper;
    appStateDependencies.mimeApps = &mimeApps;
    appStateDependencies.iconTheme = &iconThemeService;
    appStateDependencies.runtimePaths = runtimePaths;
    AppStateFacade appState(appStateDependencies, &application);
    mark(QStringLiteral("services.app_state_facade.constructed"));
    qmlRegisterSingletonInstance<AppStateFacade>(
        kBootstrapModuleUri,
        1,
        0,
        kNativeAppStateTypeName,
        &appState);

    QQmlApplicationEngine engine;
    QString sdkError;
    if (!AstreaSDK::Core::initializeQmlEngine(engine, &sdkError)
        || !AstreaSDK::Core::initializeFileIcons(engine, iconThemeService, &sdkError)) {
        qCritical().noquote() << "Astrea SDK initialization failed:" << sdkError;
        return 1;
    }
    engine.addImageProvider(QStringLiteral("astrea-thumbnails"),
        new Astrea::Explorer::Native::Runtime::ThumbnailImageProvider);
    const I18nContext i18n = loadI18nContext(runtimePaths.root);
    application.setProperty("astreaRuntimeRoot", runtimePaths.root);
    application.setProperty(
        "astreaUserName",
        environment.value(QStringLiteral("USER"), QDir::home().dirName()));
    application.setProperty("astreaI18nLanguage", i18n.language);
    application.setProperty("astreaI18nStrings", i18n.strings);
    application.setProperty("astreaI18nFallbackStrings", i18n.fallbackStrings);
    application.setProperty("astreaI18nMessages", i18n.messages);
    if (usePortal) {
        const QByteArray optionsBytes = environment.value(
            QStringLiteral("ASTREA_FILE_DIALOG_OPTIONS"),
            environment.value(QStringLiteral("BENCH_FILE_DIALOG_OPTIONS"))).toUtf8();
        const QJsonObject options = QJsonDocument::fromJson(optionsBytes).object();
        PortalOptions portalOptions;
        portalOptions.mode = options.value(QStringLiteral("mode")).toString(QStringLiteral("open_file"));
        portalOptions.multiple = options.value(QStringLiteral("multiple")).toBool(false);
        portalOptions.directoryOnly = portalOptions.mode == QStringLiteral("select_folder");
        portalOptions.currentLocation = options.value(QStringLiteral("startFolder")).toString(QDir::homePath());
        portal.begin(portalOptions);
        engine.rootContext()->setContextProperty(
            QStringLiteral("astreaPortalOptionsJson"),
            environment.value(QStringLiteral("ASTREA_FILE_DIALOG_OPTIONS"),
                              environment.value(QStringLiteral("BENCH_FILE_DIALOG_OPTIONS"))));
        engine.rootContext()->setContextProperty(
            QStringLiteral("astreaPortalResultFile"),
            environment.value(QStringLiteral("ASTREA_FILE_DIALOG_RESULT_FILE"),
                              environment.value(QStringLiteral("BENCH_FILE_DIALOG_RESULT_FILE"))));
        engine.rootContext()->setContextProperty(
            QStringLiteral("NativePortalController"),
            &portal);
    }

    // Issue the start-folder listing before the QML load: the backend answers while QML compiles and
    // the reply is applied on the first event-loop turn, instead of waiting for the whole UI to build.
    if (!usePortal && !useBootstrap && navigation.currentPath().isEmpty()) {
        const QString requestedStartPath = environment
            .value(QStringLiteral("ASTREA_EXPLORER_START_PATH"))
            .trimmed();
        const QString startPath = !requestedStartPath.isEmpty()
            ? requestedStartPath
            : (explorerSettingsController.currentPath().isEmpty()
                   ? QDir::homePath()
                   : explorerSettingsController.currentPath());
        mark(QStringLiteral("navigate.start_path.issued"), startPath);
        navigation.navigateTo(startPath);
    }

    const bool loaded = usePortal
        ? loadPortalQml(engine, runtimePaths)
        : useBootstrap
        ? loadBootstrap(engine)
        : loadExplorerQml(engine, runtimePaths);
    if (!loaded) {
        return 1;
    }
    traceFirstFrame(engine);
    if (Astrea::Explorer::Native::Runtime::StartupTrace::enabled() && !usePortal && !useBootstrap) {
        traceNavigationFrames(engine, navigation, directoryModel);
    }

    if (useSelfTest) {
        return runSelfTest(engine);
    }

    return application.exec();
}

bool ExplorerApplication::loadExplorerQml(
    QQmlApplicationEngine &engine,
    const Astrea::Explorer::Native::Runtime::ExplorerRuntimePaths &paths) const
{
    for (const QString &importPath : paths.importPaths) {
        engine.addImportPath(importPath);
    }

    m_runtimeWarnings.clear();
    QObject::connect(
        &engine,
        &QQmlApplicationEngine::warnings,
        &engine,
        [this](const QList<QQmlError> &errors) {
            for (const QQmlError &error : errors) {
                m_runtimeWarnings.append(error.toString());
                qWarning().noquote() << error.toString();
            }
        });

    const QUrl mainUrl = QUrl::fromLocalFile(paths.explorerMainQml);
    qInfo().noquote() << "Loading Explorer QML:" << mainUrl.toLocalFile();
    QTextStream(stderr) << "Loading Explorer QML: " << mainUrl.toLocalFile() << Qt::endl;
    Astrea::Explorer::Native::Runtime::StartupTrace::mark(
        QStringLiteral("qml.explorer_main.load.begin"), mainUrl.toLocalFile());
    engine.load(mainUrl);
    Astrea::Explorer::Native::Runtime::StartupTrace::mark(
        QStringLiteral("qml.explorer_main.load.end"));

    if (engine.rootObjects().isEmpty()) {
        QTextStream(stderr) << "Explorer QML produced no root object" << Qt::endl;
    }
    for (const QString &warning : m_runtimeWarnings) {
        QTextStream(stderr) << warning << Qt::endl;
    }

    return !engine.rootObjects().isEmpty() && m_runtimeWarnings.isEmpty();
}

void ExplorerApplication::traceFirstFrame(QQmlApplicationEngine &engine) const
{
    using Astrea::Explorer::Native::Runtime::StartupTrace::markFirst;
    if (!Astrea::Explorer::Native::Runtime::StartupTrace::enabled()) {
        return;
    }
    const auto roots = engine.rootObjects();
    auto *window = roots.isEmpty() ? nullptr : qobject_cast<QQuickWindow *>(roots.constFirst());
    if (window == nullptr) {
        markFirst(QStringLiteral("window.missing"));
        return;
    }
    if (window->isVisible()) {
        markFirst(QStringLiteral("window.visible_after_load"));
    }
    QObject::connect(window, &QQuickWindow::frameSwapped, window, [] {
        markFirst(QStringLiteral("window.first_frame_swapped"));
    }, Qt::SingleShotConnection);
}

bool ExplorerApplication::loadPortalQml(
    QQmlApplicationEngine &engine,
    const Astrea::Explorer::Native::Runtime::ExplorerRuntimePaths &paths) const
{
    for (const QString &importPath : paths.importPaths) {
        engine.addImportPath(importPath);
    }
    const QUrl portalUrl = QUrl::fromLocalFile(
        QDir(paths.root).filePath(QStringLiteral("Apps/Explorer/PortalDialog.qml")));
    engine.load(portalUrl);
    return !engine.rootObjects().isEmpty();
}

bool ExplorerApplication::loadBootstrap(QQmlApplicationEngine &engine) const
{
    engine.loadFromModule(
        QLatin1StringView(kBootstrapModuleUri),
        QLatin1StringView(kBootstrapTypeName));

    return !engine.rootObjects().isEmpty();
}

int ExplorerApplication::runSelfTest(QQmlApplicationEngine &engine) const
{
    const auto rootObjects = engine.rootObjects();
    return rootObjects.isEmpty() || rootObjects.constFirst() == nullptr ? 1 : 0;
}
