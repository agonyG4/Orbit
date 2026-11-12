#include <functional>

#include <QFile>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonObject>
#include <QSignalSpy>
#include <QScopeGuard>
#include <QSet>
#include <QTemporaryDir>
#include <QtTest>

#include "backend/fake_backend_client.h"
#include "controllers/navigation_controller.h"
#include "controllers/recent_controller.h"
#include "models/directory_model.h"
#include "services/directory_watch_service.h"

using namespace Astrea::Explorer::Native::Backend;

DirectoryEntry navigationEntry(const QString &name, const QString &path);

class NavigationControllerTest final : public QObject
{
    Q_OBJECT

  private slots:
    void rejectsLateNavigationResult();
    void returningToDirectoryRestoresHydratedEntriesImmediately();
    void refreshRetainsBetterCachedThumbnail();
    void refreshedSourceDropsCachedThumbnail();
    void directoryCacheSeparatesListingOptions();
    void failedRefreshInvalidatesCachedDirectory();
    void searchResultsDoNotReplaceDirectoryCache();
    void directoryCacheEvictsLeastRecentlyUsedEntries();
    void remoteRevalidationDiscardsPreviouslyLocalCache();
    void cancelsSupersededSearch();
    void preservesTabsAndHistory();
    void projectsLocalAndRemoteBreadcrumbs();
    void reportsInaccessiblePath();
    void debouncesLocalWatcherChanges();
    void replacingWatchCancelsPendingEvents();
    void suppressesWatcherForRemotePath();
    void virtualFoldersAreNotRemoteOrWatched();
    void loadsRecentPathWithoutBackendListingAndPreservesHistory();
    void ignoresRecentCompletionAfterNavigationAway();
    void honorsConfiguredRemotePrefixesAtPathBoundaries();
    void classifiesRemotePathsUsingEnvironment();
    void forwardsListingOptionsToBackend();
    void forwardsSearchPreviewPreference();
    void requestsVisibleVisualMetadataInBoundedBatches();
    void queuesVisualMetadataInModelOrder();
    void latestVisibleRangeReplacesQueuedWork();
    void latestVisibleRangeWinsAfterInFlightBatch_data();
    void latestVisibleRangeWinsAfterInFlightBatch();
    void duplicateVisibleRangeSchedulingDoesNotDuplicateRequests();
    void ignoresStaleVisualMetadataAfterNavigation();
    void skipsRemoteVisualMetadataRequests();
    void initialContentIsReadyWhenListingCarriesIcons();
    void initialContentIsReadyForEmptyListing();
    void coldNavigationRestartsReadinessForEachFolder();
    void cachedNavigationIsReadyWithoutCover();
    void cachedEmptyListingIsReadyWhileRevalidating();
    void supersededColdListingDoesNotCompleteNewNavigation();
    void remoteListingCannotCompleteNavigationStartedByItsSignal();
    void navigationNeedsCoverOnlyForUncachedExistingFolders();
    void cacheEligibilityMatchesQtAbsolutePaths();
    void rustDirectoryProbeMatchesQt();
    void refreshKeepsRowsUntilTheNewListingArrives();
    void evictedFolderIsCoveredAndCachedFoldersAreNot();
    void branchingHistoryStaysIndependentAfterReorderingTabs();
    void inactiveClosesAndMovesKeepPendingListing();
    void signalsObserveCoherentNavigationStateInCompatibleOrder();
    void reentrantHistoryNavigationSupersedesOuterDispatch();
    void reentrantLoadingNavigationSupersedesOuterDispatch();
    void loadingAndErrorProjectionsPreserveSignalOrderAndUtf16();
    void reorderDuringLoadingKeepsContentDispatch();
};

void NavigationControllerTest::classifiesRemotePathsUsingEnvironment()
{
    const QList<QByteArray> names {"XDG_RUNTIME_DIR", "UID", "ASTREA_EXPLORER_REMOTE_PREFIXES"};
    QList<QByteArray> old;
    QList<bool> present;
    for (const auto &name : names) {
        present.append(qEnvironmentVariableIsSet(name.constData()));
        old.append(qgetenv(name.constData()));
    }
    const auto restore = qScopeGuard([&] {
        for (qsizetype i = 0; i < names.size(); ++i) {
            if (present[i]) qputenv(names[i].constData(), old[i]);
            else qunsetenv(names[i].constData());
        }
    });
    qputenv("UID", "12345");
    qputenv("ASTREA_EXPLORER_REMOTE_PREFIXES", "/special/path");
    const QList<QByteArray> runtimeValues {"", "/", "/run/test/", "/some//", "/some//path",
                                          "/some/../path", "/some/./", ".", "relative"};
    for (const auto &runtime : runtimeValues) {
        qputenv("XDG_RUNTIME_DIR", runtime);
        const auto base = runtime.isEmpty() ? QStringLiteral("/run/user/12345") : QString::fromUtf8(runtime);
        const QString root = QDir(base).filePath(QStringLiteral("gvfs"));
        const QString folded = root.toCaseFolded();
        QVERIFY2(explorer_location_remote({root.utf16(), size_t(root.size())},
                                         {folded.utf16(), size_t(folded.size())}, false),
                 qPrintable(root));
    }
    const QString path = QStringLiteral("/special/path/child");
    const QString folded = path.toCaseFolded();
    QVERIFY(explorer_location_remote({path.utf16(), size_t(path.size())},
                                    {folded.utf16(), size_t(folded.size())}, false));
}

void NavigationControllerTest::cacheEligibilityMatchesQtAbsolutePaths()
{
    const QStringList paths {QString(), QStringLiteral("relative/path"), QStringLiteral("/"),
                             QStringLiteral("/tmp/../folder"), QStringLiteral(":/icons"),
                             QStringLiteral(":"), QStringLiteral(":relative"),
                             QStringLiteral("C:/folder"), QStringLiteral("file:///tmp")};
    const QString sort = QStringLiteral("name");
    for (const auto &path : paths) {
        auto *key = explorer_listing_key_new({path.utf16(), size_t(path.size())},
            {sort.utf16(), size_t(sort.size())}, false, false, true, true, true);
        QCOMPARE(key != nullptr, QDir::isAbsolutePath(path));
        explorer_listing_key_free(key);
    }
}

void NavigationControllerTest::rustDirectoryProbeMatchesQt()
{
    QTemporaryDir fixture;
    QVERIFY(fixture.isValid());
    const QString directory = fixture.filePath(QStringLiteral("directory"));
    QVERIFY(QDir().mkpath(directory));
    const QString link = fixture.filePath(QStringLiteral("directory-link"));
    QVERIFY(QFile::link(directory, link));
    const QString fileName = fixture.filePath(QStringLiteral("file"));
    QFile file(fileName);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.close();
    const QStringList paths {QString(), directory, link, fileName,
                             fixture.filePath(QStringLiteral("missing")), QStringLiteral(":/")};
    const auto resource = [](void *context, ExplorerDirectoryKey) {
        return QDir(*static_cast<const QString *>(context)).exists();
    };
    for (const auto &path : paths) {
        QCOMPARE(explorer_nav_directory_exists({path.utf16(), size_t(path.size())},
                                               resource, const_cast<QString *>(&path)),
                 QDir(path).exists());
    }
}

void NavigationControllerTest::projectsLocalAndRemoteBreadcrumbs()
{
    FakeRustBackendClient client;
    DirectoryModel model;
    DirectoryWatchService watcher;
    NavigationController navigation(&client, &model, &watcher);

    navigation.navigateTo(QStringLiteral("file:///tmp/%C3%81rea"));
    const auto local = navigation.breadcrumbParts();
    QCOMPARE(local.size(), 2);
    QCOMPARE(local.at(1).toMap().value(QStringLiteral("label")).toString(), QStringLiteral("Área"));
    QCOMPARE(local.at(1).toMap().value(QStringLiteral("path")).toString(), QStringLiteral("/tmp/Área"));

    const auto remotePath = QStringLiteral("smb://host/share");
    navigation.navigateTo(remotePath);
    const auto remote = navigation.breadcrumbParts();
    QCOMPARE(remote.size(), 1);
    QCOMPARE(remote.first().toMap().value(QStringLiteral("label")).toString(), remotePath);
    QCOMPARE(remote.first().toMap().value(QStringLiteral("path")).toString(), remotePath);
}

void NavigationControllerTest::branchingHistoryStaysIndependentAfterReorderingTabs()
{
    FakeRustBackendClient client;
    DirectoryModel model;
    DirectoryWatchService watcher;
    NavigationController navigation(&client, &model, &watcher);
    navigation.navigateTo(QStringLiteral("/A"));
    navigation.navigateTo(QStringLiteral("/B"));
    navigation.navigateTo(QStringLiteral("/C"));
    navigation.goBack();
    navigation.navigateTo(QStringLiteral("/D"));
    QCOMPARE(navigation.history(),
             QStringList({QStringLiteral("/A"), QStringLiteral("/B"), QStringLiteral("/D")}));
    const int firstId = navigation.tabs().first().toMap().value(QStringLiteral("id")).toInt();
    navigation.createTab(QStringLiteral("recent://"));
    const int secondId = navigation.tabs().last().toMap().value(QStringLiteral("id")).toInt();
    navigation.navigateTo(QStringLiteral("smb://server/share"));
    navigation.moveTab(1, 0);
    navigation.switchTabById(firstId);
    QCOMPARE(navigation.currentPath(), QStringLiteral("/D"));
    navigation.goBack();
    QCOMPARE(navigation.currentPath(), QStringLiteral("/B"));
    navigation.switchTabById(secondId);
    QCOMPARE(navigation.history(),
             QStringList({QStringLiteral("recent://"), QStringLiteral("smb://server/share")}));
    navigation.closeTabById(firstId);
    QCOMPARE(navigation.tabCount(), 1);
    QCOMPARE(navigation.tabIndexById(secondId), 0);
    QCOMPARE(navigation.tabIndexById(firstId), -1);
    const int requests = client.listRequests().size();
    navigation.closeTab(0);
    navigation.switchTab(-1);
    navigation.moveTab(0, 9);
    QCOMPARE(navigation.tabCount(), 1);
    QCOMPARE(client.listRequests().size(), requests);
}

void NavigationControllerTest::inactiveClosesAndMovesKeepPendingListing()
{
    FakeRustBackendClient client;
    DirectoryModel model;
    DirectoryWatchService watcher;
    NavigationController navigation(&client, &model, &watcher);
    navigation.navigateTo(QStringLiteral("/first"));
    navigation.createTab(QStringLiteral("/second"));
    navigation.createTab(QStringLiteral("/third"));
    const auto last = client.listRequests().size();
    const auto cancelled = client.cancelledRequests();
    const auto activeId = navigation.tabs().last().toMap().value(QStringLiteral("id")).toInt();
    navigation.closeTab(0);
    QCOMPARE(navigation.activeTabIndex(), 1);
    navigation.moveTab(1, 0);
    QCOMPARE(navigation.activeTabIndex(), 0);
    QCOMPARE(navigation.tabs().first().toMap().value(QStringLiteral("id")).toInt(), activeId);
    QCOMPARE(client.listRequests().size(), last);
    QCOMPARE(client.cancelledRequests(), cancelled);
    client.completeList(
        3, {navigationEntry(QStringLiteral("third.txt"), QStringLiteral("/third/third.txt"))});
    QTRY_COMPARE(model.count(), 1);
    QCOMPARE(navigation.currentPath(), QStringLiteral("/third"));
    QVERIFY(!navigation.loading());
}

void NavigationControllerTest::signalsObserveCoherentNavigationStateInCompatibleOrder()
{
    FakeRustBackendClient client;
    DirectoryModel model;
    DirectoryWatchService watcher;
    NavigationController navigation(&client, &model, &watcher);
    QStringList order;
    const auto observe = [&](const QString &signal) {
        order.append(signal);
        const auto tabs = navigation.tabs();
        QVERIFY(!tabs.isEmpty());
        const auto active = tabs[navigation.activeTabIndex()].toMap();
        QCOMPARE(active.value(QStringLiteral("path")).toString(), navigation.currentPath());
        QCOMPARE(active.value(QStringLiteral("history")).toStringList(), navigation.history());
        QCOMPARE(active.value(QStringLiteral("historyIdx")).toInt(), navigation.historyIndex());
    };
    connect(&navigation, &NavigationController::tabsChanged, &navigation,
            [&] { observe(QStringLiteral("tabs")); });
    connect(&navigation, &NavigationController::activeTabIndexChanged, &navigation,
            [&] { observe(QStringLiteral("active")); });
    connect(&navigation, &NavigationController::historyChanged, &navigation,
            [&] { observe(QStringLiteral("history")); });
    connect(&navigation, &NavigationController::currentPathChanged, &navigation,
            [&] { observe(QStringLiteral("path")); });
    navigation.navigateTo(QStringLiteral("/first"));
    QCOMPARE(order, QStringList({QStringLiteral("tabs"), QStringLiteral("active"),
                                 QStringLiteral("history"), QStringLiteral("path")}));
    order.clear();
    const int count = client.listRequests().size();
    navigation.navigateTo(QStringLiteral("/first"));
    QVERIFY(order.isEmpty());
    QCOMPARE(client.listRequests().size(), count);
    navigation.createTab(QStringLiteral("/other"));
    QCOMPARE(order, QStringList({QStringLiteral("tabs"), QStringLiteral("active"),
                                 QStringLiteral("path"), QStringLiteral("history")}));
}

void NavigationControllerTest::reentrantHistoryNavigationSupersedesOuterDispatch()
{
    FakeRustBackendClient client;
    DirectoryModel model;
    DirectoryWatchService watcher;
    NavigationController navigation(&client, &model, &watcher);
    connect(&navigation, &NavigationController::historyChanged, &navigation, [&] {
        if (navigation.currentPath() == QStringLiteral("/first"))
            navigation.navigateTo(QStringLiteral("/second"));
    });
    QCOMPARE(navigation.navigateTo(QStringLiteral("/first")), BackendRequestId(0));
    QCOMPARE(client.listRequests().size(), 1);
    QCOMPARE(client.listRequests().first().path, QStringLiteral("/second"));
    QCOMPARE(navigation.currentPath(), QStringLiteral("/second"));
    client.completeList(1, {});
    QTRY_VERIFY(!navigation.loading());
}

void NavigationControllerTest::reentrantLoadingNavigationSupersedesOuterDispatch()
{
    FakeRustBackendClient client;
    DirectoryModel model;
    DirectoryWatchService watcher;
    NavigationController navigation(&client, &model, &watcher);
    connect(&navigation, &NavigationController::loadingChanged, &navigation, [&] {
        if (navigation.loading() && navigation.currentPath() == QStringLiteral("/first"))
            navigation.navigateTo(QStringLiteral("/second"));
    });
    QCOMPARE(navigation.navigateTo(QStringLiteral("/first")), BackendRequestId(0));
    QCOMPARE(client.listRequests().size(), 1);
    QCOMPARE(client.listRequests().first().path, QStringLiteral("/second"));
    client.completeList(
        1, {navigationEntry(QStringLiteral("second.txt"), QStringLiteral("/second/second.txt"))});
    QTRY_COMPARE(model.count(), 1);
    QCOMPARE(navigation.currentPath(), QStringLiteral("/second"));
    QVERIFY(!navigation.loading());
}

void NavigationControllerTest::loadingAndErrorProjectionsPreserveSignalOrderAndUtf16()
{
    FakeRustBackendClient client;
    DirectoryModel model;
    DirectoryWatchService watcher;
    NavigationController navigation(&client, &model, &watcher);
    QStringList order;
    connect(&navigation, &NavigationController::loadingChanged, &navigation,
            [&] { order.append(QStringLiteral("loading")); });
    connect(&navigation, &NavigationController::loadErrorChanged, &navigation,
            [&] { order.append(QStringLiteral("error")); });

    const auto request = navigation.navigateTo(QStringLiteral("/broken"));
    QVERIFY(navigation.loading());
    QCOMPARE(order, QStringList{QStringLiteral("loading")});
    order.clear();
    QString invalidUtf16;
    invalidUtf16.append(QChar(0xd800));
    BackendError error;
    error.requestId = request;
    error.message = invalidUtf16;
    client.failRequest(request, QStringLiteral("invalid_path"), error.message);
    QTRY_VERIFY(!navigation.loading());
    QCOMPARE(navigation.loadError(), invalidUtf16);
    QCOMPARE(order, QStringList({QStringLiteral("loading"), QStringLiteral("error")}));
}

void NavigationControllerTest::reorderDuringLoadingKeepsContentDispatch()
{
    FakeRustBackendClient client;
    DirectoryModel model;
    DirectoryWatchService watcher;
    NavigationController navigation(&client, &model, &watcher);
    const auto first = navigation.navigateTo(QStringLiteral("/first"));
    client.completeList(first, {});
    QTRY_VERIFY(!navigation.loading());
    bool moved = false;
    connect(&navigation, &NavigationController::loadingChanged, &navigation, [&] {
        if (navigation.loading() && !moved && navigation.tabCount() == 2) {
            moved = true;
            navigation.moveTab(1, 0);
        }
    });
    navigation.createTab(QStringLiteral("/second"));
    QVERIFY(moved);
    QCOMPARE(navigation.activeTabIndex(), 0);
    QCOMPARE(client.listRequests().last().path, QStringLiteral("/second"));
    client.completeList(2, {});
    QTRY_VERIFY(!navigation.loading());
}

DirectoryEntry navigationEntry(const QString &name, const QString &path)
{
    DirectoryEntry entry;
    entry.fileName = name;
    entry.filePath = path;
    entry.fileUrl = QUrl::fromLocalFile(path);
    entry.fileKind = QStringLiteral("TXT");
    return entry;
}

namespace {
UtilityResult metadataResult()
{
    UtilityResult result;
    result.operation = QStringLiteral("file-visual-metadata");
    result.ok = true;
    result.data.insert(QStringLiteral("items"), QJsonArray {});
    return result;
}
}

class NavigationManualDispatch final
{
public:
    void operator()(std::function<void()> job)
    {
        jobs.append(std::move(job));
    }

    QVector<std::function<void()>> jobs;
};

void NavigationControllerTest::rejectsLateNavigationResult()
{
    FakeRustBackendClient client;
    DirectoryModel model;
    DirectoryWatchService watcher;
    NavigationController navigation(&client, &model, &watcher);

    const BackendRequestId requestA = navigation.navigateTo(QStringLiteral("/A"));
    const BackendRequestId requestB = navigation.navigateTo(QStringLiteral("/B"));
    QCOMPARE(client.cancelledRequests(), QVector<BackendRequestId>({requestA}));

    client.completeList(
        requestB,
        {navigationEntry(QStringLiteral("b.txt"), QStringLiteral("/B/b.txt"))});
    QTRY_COMPARE(navigation.loading(), false);
    client.completeList(
        requestA,
        {navigationEntry(QStringLiteral("a.txt"), QStringLiteral("/A/a.txt"))});

    QCOMPARE(navigation.currentPath(), QStringLiteral("/B"));
    QCOMPARE(model.paths(), QVector<QString>({QStringLiteral("/B/b.txt")}));
    QCOMPARE(navigation.loadError(), QString());
}

void NavigationControllerTest::returningToDirectoryRestoresHydratedEntriesImmediately()
{
    FakeRustBackendClient client;
    DirectoryModel model;
    DirectoryWatchService watcher;
    NavigationController navigation(&client, &model, &watcher);
    auto entry = navigationEntry(QStringLiteral("photo.jpg"), QStringLiteral("/A/photo.jpg"));
    entry.fileSize = 100;
    const auto first = navigation.navigateTo(QStringLiteral("/A"));
    client.completeList(first, {entry});
    QTRY_VERIFY(!navigation.loading());
    const QUrl thumbnail(QStringLiteral("file:///cache/photo.png"));
    QVERIFY(model.updatePreview(entry.filePath, thumbnail, model.generation()));

    const auto second = navigation.navigateTo(QStringLiteral("/B"));
    client.completeList(second, {});
    QTRY_VERIFY(!navigation.loading());
    const auto refresh = navigation.navigateTo(QStringLiteral("/A"));
    // No backend completion/event-loop turn is needed to display the cached view.
    QVERIFY(!navigation.loading());
    QCOMPARE(model.count(), 1);
    QCOMPARE(model.get(0).value(QStringLiteral("filePreviewUrl")).toUrl(), thumbnail);
    QVERIFY(refresh != 0); // Cached views are still revalidated.
    client.completeList(refresh, {entry, navigationEntry(QStringLiteral("new.txt"), QStringLiteral("/A/new.txt"))});
    QTRY_COMPARE(model.count(), 2);
    QCOMPARE(model.get(0).value(QStringLiteral("filePreviewUrl")).toUrl(), thumbnail);
}

void NavigationControllerTest::refreshedSourceDropsCachedThumbnail()
{
    FakeRustBackendClient client;
    DirectoryModel model;
    DirectoryWatchService watcher;
    NavigationController navigation(&client, &model, &watcher);
    auto entry = navigationEntry(QStringLiteral("photo.jpg"), QStringLiteral("/A/photo.jpg"));
    entry.fileSize = 100;
    entry.filePreviewUrl = QUrl(QStringLiteral("file:///cache/old.png"));
    client.completeList(navigation.navigateTo(QStringLiteral("/A")), {entry});
    QTRY_VERIFY(!navigation.loading());
    client.completeList(navigation.navigateTo(QStringLiteral("/B")), {});
    QTRY_VERIFY(!navigation.loading());
    const auto refresh = navigation.navigateTo(QStringLiteral("/A"));
    QCOMPARE(model.count(), 1);
    entry.fileSize = 200;
    entry.filePreviewUrl = QUrl();
    client.completeList(refresh, {entry});
    QTRY_COMPARE(model.get(0).value(QStringLiteral("fileSize")).toLongLong(), 200);
    QVERIFY(model.get(0).value(QStringLiteral("filePreviewUrl")).toUrl().isEmpty());
}

void NavigationControllerTest::refreshRetainsBetterCachedThumbnail()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());

    const QString sourcePath = directory.filePath(QStringLiteral("photo.jpg"));
    QFile source(sourcePath);
    QVERIFY(source.open(QIODevice::WriteOnly));
    QCOMPARE(source.write("source image"), qint64(12));
    source.close();

    const QString thumbnailPath = directory.filePath(QStringLiteral("thumbnail.png"));
    QFile thumbnail(thumbnailPath);
    QVERIFY(thumbnail.open(QIODevice::WriteOnly));
    QCOMPARE(thumbnail.write("cached thumbnail"), qint64(16));
    thumbnail.close();

    auto entry = navigationEntry(QStringLiteral("photo.jpg"), sourcePath);
    entry.fileSize = QFileInfo(sourcePath).size();
    entry.fileModified = QFileInfo(sourcePath).lastModified();
    entry.filePreviewUrl = QUrl::fromLocalFile(sourcePath);
    entry.filePreviewTier = QStringLiteral("direct");

    FakeRustBackendClient client;
    DirectoryModel model;
    DirectoryWatchService watcher;
    NavigationController navigation(&client, &model, &watcher);

    const auto first = navigation.navigateTo(directory.path());
    client.completeList(first, {entry});
    QTRY_VERIFY(!navigation.loading());

    QUrl retainedThumbnail = QUrl::fromLocalFile(thumbnailPath);
    retainedThumbnail.setQuery(QStringLiteral("cacheTier=large"));
    QVERIFY(model.updatePreview(sourcePath, retainedThumbnail, model.generation()));

    const auto elsewhere = navigation.navigateTo(directory.filePath(QStringLiteral("elsewhere")));
    client.completeList(elsewhere, {});
    QTRY_VERIFY(!navigation.loading());

    const auto refresh = navigation.navigateTo(directory.path());
    QCOMPARE(model.get(0).value(QStringLiteral("filePreviewUrl")).toUrl(), retainedThumbnail);
    QVERIFY(refresh != 0);

    // The source metadata still matches, but a fresh listing names the original image directly.
    client.completeList(refresh, {
        entry,
        navigationEntry(QStringLiteral("new.txt"), directory.filePath(QStringLiteral("new.txt")))});
    QTRY_COMPARE(model.count(), 2);
    QCOMPARE(model.get(0).value(QStringLiteral("filePreviewUrl")).toUrl(), retainedThumbnail);

    const QString higherTierPath = directory.filePath(QStringLiteral("higher-tier.png"));
    QFile higherTierFile(higherTierPath);
    QVERIFY(higherTierFile.open(QIODevice::WriteOnly));
    QCOMPARE(higherTierFile.write("higher tier"), qint64(11));
    higherTierFile.close();
    QUrl higherTier = QUrl::fromLocalFile(higherTierPath);
    higherTier.setQuery(QStringLiteral("cacheTier=x-large"));
    auto higherTierEntry = entry;
    higherTierEntry.filePreviewUrl = higherTier;
    higherTierEntry.filePreviewTier = QStringLiteral("x-large");

    const auto betterRefresh = navigation.refreshCurrentFolder();
    client.completeList(betterRefresh, {higherTierEntry});
    QTRY_COMPARE(model.get(0).value(QStringLiteral("filePreviewUrl")).toUrl(), higherTier);

    // A missing old cache file must not replace a fresh direct source URL.
    QVERIFY(QFile::remove(higherTierPath));
    const auto leave = navigation.navigateTo(directory.filePath(QStringLiteral("elsewhere")));
    client.completeList(leave, {});
    QTRY_VERIFY(!navigation.loading());
    const auto returnToFolder = navigation.navigateTo(directory.path());
    QVERIFY(returnToFolder != 0);
    client.completeList(returnToFolder, {
        entry,
        navigationEntry(QStringLiteral("another.txt"), directory.filePath(QStringLiteral("another.txt")))});
    QTRY_COMPARE(model.count(), 2);
    QCOMPARE(model.get(0).value(QStringLiteral("filePreviewUrl")).toUrl(), entry.filePreviewUrl);

    const auto linkedPath = directory.filePath(QStringLiteral("linked-thumbnail.png"));
    QVERIFY(QFile::link(thumbnailPath, linkedPath));
    QUrl linked = QUrl::fromLocalFile(linkedPath);
    linked.setQuery(QStringLiteral("cacheTier=x-large"));
    QVERIFY(model.updatePreview(sourcePath, linked, model.generation()));
    const auto linkedRefresh = navigation.refreshCurrentFolder();
    client.completeList(linkedRefresh, {entry});
    QTRY_COMPARE(model.get(0).value(QStringLiteral("filePreviewUrl")).toUrl(), linked);

    QUrl directoryPreview = QUrl::fromLocalFile(directory.path());
    directoryPreview.setQuery(QStringLiteral("cacheTier=x-large"));
    const QList<QUrl> invalidPreviews {directoryPreview,
        QUrl(QStringLiteral("https://example.invalid/thumb.png?cacheTier=x-large"))};
    for (const auto &invalid : invalidPreviews) {
        QVERIFY(model.updatePreview(sourcePath, invalid, model.generation()));
        const auto request = navigation.refreshCurrentFolder();
        client.completeList(request, {entry});
        QTRY_COMPARE(model.get(0).value(QStringLiteral("filePreviewUrl")).toUrl(), entry.filePreviewUrl);
    }
}

void NavigationControllerTest::directoryCacheSeparatesListingOptions()
{
    FakeRustBackendClient client;
    DirectoryModel model;
    DirectoryWatchService watcher;
    NavigationController navigation(&client, &model, &watcher);
    client.completeList(navigation.navigateTo(QStringLiteral("/A")),
                        {navigationEntry(QStringLiteral("visible.txt"), QStringLiteral("/A/visible.txt"))});
    QTRY_VERIFY(!navigation.loading());
    navigation.setShowHidden(true);
    QVERIFY(navigation.loading());
    // A listing-option refresh keeps the rows on screen until the new listing arrives; it never blanks the view.
    QCOMPARE(model.count(), 1);
}

void NavigationControllerTest::failedRefreshInvalidatesCachedDirectory()
{
    FakeRustBackendClient client;
    DirectoryModel model;
    DirectoryWatchService watcher;
    NavigationController navigation(&client, &model, &watcher);
    client.completeList(navigation.navigateTo(QStringLiteral("/A")),
                        {navigationEntry(QStringLiteral("a.txt"), QStringLiteral("/A/a.txt"))});
    QTRY_VERIFY(!navigation.loading());
    client.completeList(navigation.navigateTo(QStringLiteral("/B")), {});
    QTRY_VERIFY(!navigation.loading());
    const auto refresh = navigation.navigateTo(QStringLiteral("/A"));
    QCOMPARE(model.count(), 1);
    BackendError error;
    error.requestId = refresh;
    error.message = QStringLiteral("Permission denied");
    client.failRequest(refresh, QStringLiteral("permission_denied"), error.message);
    QTRY_COMPARE(navigation.loadError(), error.message);
    QCOMPARE(model.count(), 0);
    navigation.navigateTo(QStringLiteral("/B"));
    navigation.navigateTo(QStringLiteral("/A"));
    QVERIFY(navigation.loading());
    QCOMPARE(model.count(), 0);
}

void NavigationControllerTest::searchResultsDoNotReplaceDirectoryCache()
{
    FakeRustBackendClient client;
    DirectoryModel model;
    DirectoryWatchService watcher;
    NavigationController navigation(&client, &model, &watcher);
    client.completeList(navigation.navigateTo(QStringLiteral("/A")),
                        {navigationEntry(QStringLiteral("all.txt"), QStringLiteral("/A/all.txt"))});
    QTRY_VERIFY(!navigation.loading());
    client.completeSearch(navigation.submitSearch(QStringLiteral("/A"), QStringLiteral("query")),
                          {navigationEntry(QStringLiteral("query.txt"), QStringLiteral("/A/query.txt"))});
    QTRY_VERIFY(!navigation.loading());
    client.completeList(navigation.navigateTo(QStringLiteral("/B")), {});
    QTRY_VERIFY(!navigation.loading());
    navigation.navigateTo(QStringLiteral("/A"));
    QCOMPARE(model.paths(), QVector<QString>({QStringLiteral("/A/all.txt")}));
}

void NavigationControllerTest::directoryCacheEvictsLeastRecentlyUsedEntries()
{
    FakeRustBackendClient client;
    DirectoryModel model;
    DirectoryWatchService watcher;
    NavigationController navigation(&client, &model, &watcher);
    for (int i = 0; i < 9; ++i) {
        const auto path = QStringLiteral("/folder-%1").arg(i);
        client.completeList(navigation.navigateTo(path),
                            {navigationEntry(QStringLiteral("file.txt"), path + QStringLiteral("/file.txt"))});
        QTRY_VERIFY(!navigation.loading());
    }
    navigation.navigateTo(QStringLiteral("/folder-0"));
    QVERIFY(navigation.loading());
    QCOMPARE(model.count(), 0);
}

void NavigationControllerTest::remoteRevalidationDiscardsPreviouslyLocalCache()
{
    FakeRustBackendClient client;
    DirectoryModel model;
    DirectoryWatchService watcher;
    NavigationController navigation(&client, &model, &watcher);
    auto entry = navigationEntry(QStringLiteral("file.txt"), QStringLiteral("/A/file.txt"));
    client.completeList(navigation.navigateTo(QStringLiteral("/A")), {entry});
    QTRY_VERIFY(!navigation.loading());
    client.completeList(navigation.navigateTo(QStringLiteral("/B")), {});
    QTRY_VERIFY(!navigation.loading());
    const auto refresh = navigation.navigateTo(QStringLiteral("/A"));
    entry.fileRemote = true;
    client.completeList(refresh, {entry});
    QTRY_VERIFY(navigation.remoteDirectoryActive());
    navigation.navigateTo(QStringLiteral("/B"));
    navigation.navigateTo(QStringLiteral("/A"));
    QVERIFY(navigation.loading());
    QCOMPARE(model.count(), 0);
}

void NavigationControllerTest::cancelsSupersededSearch()
{
    FakeRustBackendClient client;
    DirectoryModel model;
    DirectoryWatchService watcher;
    NavigationController navigation(&client, &model, &watcher);

    const BackendRequestId directoryRequest = navigation.navigateTo(QStringLiteral("/root"));
    client.completeList(directoryRequest, {});

    const BackendRequestId searchA = navigation.submitSearch(
        QStringLiteral("/root"),
        QStringLiteral("first"));
    const BackendRequestId searchB = navigation.submitSearch(
        QStringLiteral("/root"),
        QStringLiteral("second"));

    QCOMPARE(client.cancelledRequests().contains(searchA), true);
    client.completeSearch(
        searchA,
        {navigationEntry(QStringLiteral("first.txt"), QStringLiteral("/root/first.txt"))});
    client.completeSearch(
        searchB,
        {navigationEntry(QStringLiteral("second.txt"), QStringLiteral("/root/second.txt"))});
    QTRY_COMPARE(navigation.loading(), false);

    QVERIFY(navigation.searchActive());
    QCOMPARE(navigation.searchQuery(), QStringLiteral("second"));
    QCOMPARE(model.paths(), QVector<QString>({QStringLiteral("/root/second.txt")}));
}

void NavigationControllerTest::forwardsListingOptionsToBackend()
{
    FakeRustBackendClient client;
    DirectoryModel model;
    DirectoryWatchService watcher;
    NavigationController navigation(&client, &model, &watcher);

    navigation.setShowHidden(true);
    navigation.setSortField(QStringLiteral("date"));
    navigation.setSortAscending(false);
    navigation.setFoldersFirst(false);
    navigation.setPreviews(false);
    const BackendRequestId requestId = navigation.navigateTo(QStringLiteral("/fixture"));
    QCOMPARE(client.listRequests().constLast().path, QStringLiteral("/fixture"));
    QCOMPARE(client.listRequests().constLast().showHidden, true);
    QCOMPARE(client.listRequests().constLast().sortField, QStringLiteral("date"));
    QCOMPARE(client.listRequests().constLast().sortAscending, false);
    QCOMPARE(client.listRequests().constLast().foldersFirst, false);
    QCOMPARE(client.listRequests().constLast().previews, false);
    client.completeList(requestId, {});

    QSignalSpy changes(&navigation, &NavigationController::listingOptionsChanged);
    const auto before = client.listRequests().size();
    navigation.setSortField(QStringLiteral("date"));
    QCOMPARE(changes.count(), 0);
    QCOMPARE(client.listRequests().size(), before);
    navigation.setSortField(QStringLiteral("size"));
    QCOMPARE(changes.count(), 1);
    QCOMPARE(client.listRequests().size(), before + 1);
    QCOMPARE(client.listRequests().constLast().sortField, QStringLiteral("size"));
}

void NavigationControllerTest::forwardsSearchPreviewPreference()
{
    FakeRustBackendClient client;
    DirectoryModel model;
    DirectoryWatchService watcher;
    NavigationController navigation(&client, &model, &watcher);

    navigation.setPreviews(false);
    const BackendRequestId disabledId = navigation.submitSearch(
        QStringLiteral("/fixture"),
        QStringLiteral("needle"));
    QVERIFY(disabledId != 0);
    QCOMPARE(client.searchRequests().constLast().previews, false);

    navigation.setPreviews(true);
    const BackendRequestId enabledId = navigation.submitSearch(
        QStringLiteral("/fixture"),
        QStringLiteral("needle"));
    QVERIFY(enabledId != 0);
    QCOMPARE(client.searchRequests().constLast().previews, true);
}

void NavigationControllerTest::requestsVisibleVisualMetadataInBoundedBatches()
{
    FakeRustBackendClient client;
    DirectoryModel model;
    DirectoryWatchService watcher;
    NavigationController navigation(&client, &model, &watcher);

    const BackendRequestId listRequest = navigation.navigateTo(QStringLiteral("/fixture"));
    QVector<DirectoryEntry> entries;
    for (int index = 0; index < 70; ++index) {
        entries.append(navigationEntry(
            QStringLiteral("file-%1.txt").arg(index),
            QStringLiteral("/fixture/file-%1.txt").arg(index)));
    }
    client.completeList(listRequest, entries);
    QTRY_COMPARE(model.count(), 70);

    navigation.requestFileVisualMetadata(0, 69);
    QTRY_COMPARE_WITH_TIMEOUT(client.utilityRequests().size(), 1, 1000);
    const UtilityRequest firstRequest = client.utilityRequests().constFirst();
    QCOMPARE(firstRequest.operation, QStringLiteral("file-visual-metadata"));
    QCOMPARE(firstRequest.arguments.size(), 64);
    QCOMPARE(QSet<QString>(firstRequest.arguments.cbegin(), firstRequest.arguments.cend()).size(), 64);

    UtilityResult result;
    result.operation = QStringLiteral("file-visual-metadata");
    result.ok = true;
    QJsonArray items;
    QJsonObject item;
    item.insert(QStringLiteral("filePath"), firstRequest.arguments.constFirst());
    item.insert(QStringLiteral("fileIconNames"), QJsonArray {QStringLiteral("text-x-generic")});
    item.insert(QStringLiteral("fileEmblemNames"), QJsonArray {QStringLiteral("readonly")});
    item.insert(QStringLiteral("fileIconMetadataReady"), true);
    items.append(item);
    result.data.insert(QStringLiteral("items"), items);
    client.completeUtility(BackendRequestId(2), result);

    int firstRow = -1;
    for (int row = 0; row < model.count(); ++row) {
        if (model.data(model.index(row, 0), DirectoryModel::FilePathRole).toString()
            == firstRequest.arguments.constFirst()) {
            firstRow = row;
            break;
        }
    }
    QVERIFY(firstRow >= 0);
    QTRY_COMPARE(model.data(model.index(firstRow, 0), DirectoryModel::FileIconMetadataReadyRole).toBool(), true);
    QTRY_COMPARE_WITH_TIMEOUT(client.utilityRequests().size(), 2, 1000);
    QCOMPARE(client.utilityRequests().at(1).arguments.size(), 6);
}

void NavigationControllerTest::queuesVisualMetadataInModelOrder()
{
    FakeRustBackendClient client;
    DirectoryModel model;
    DirectoryWatchService watcher;
    NavigationController navigation(&client, &model, &watcher);

    const BackendRequestId listRequest = navigation.navigateTo(QStringLiteral("/fixture"));
    QVector<DirectoryEntry> entries;
    for (int index = 0; index < 6; ++index) {
        entries.append(navigationEntry(
            QStringLiteral("row-%1.txt").arg(index),
            QStringLiteral("/fixture/row-%1.txt").arg(index)));
    }
    client.completeList(listRequest, entries);
    QTRY_COMPARE(model.count(), 6);

    navigation.requestFileVisualMetadata(0, 5);
    QTRY_COMPARE_WITH_TIMEOUT(client.utilityRequests().size(), 1, 1000);
    const QStringList expected {
        QStringLiteral("/fixture/row-0.txt"),
        QStringLiteral("/fixture/row-1.txt"),
        QStringLiteral("/fixture/row-2.txt"),
        QStringLiteral("/fixture/row-3.txt"),
        QStringLiteral("/fixture/row-4.txt"),
        QStringLiteral("/fixture/row-5.txt"),
    };
    QCOMPARE(
        client.utilityRequests().constFirst().arguments,
        expected);
}

void NavigationControllerTest::latestVisibleRangeReplacesQueuedWork()
{
    FakeRustBackendClient client;
    DirectoryModel model;
    DirectoryWatchService watcher;
    NavigationController navigation(&client, &model, &watcher);

    const BackendRequestId listRequest = navigation.navigateTo(QStringLiteral("/fixture"));
    QVector<DirectoryEntry> entries;
    for (int index = 0; index < 12; ++index) {
        entries.append(navigationEntry(
            QStringLiteral("row-%1.txt").arg(index),
            QStringLiteral("/fixture/row-%1.txt").arg(index)));
    }
    client.completeList(listRequest, entries);
    QTRY_COMPARE(model.count(), 12);

    navigation.requestFileVisualMetadata(0, 2);
    navigation.requestFileVisualMetadata(7, 9);
    QTRY_COMPARE_WITH_TIMEOUT(client.utilityRequests().size(), 1, 1000);
    const QStringList expected {
        QStringLiteral("/fixture/row-7.txt"),
        QStringLiteral("/fixture/row-8.txt"),
        QStringLiteral("/fixture/row-9.txt"),
    };
    QCOMPARE(
        client.utilityRequests().constFirst().arguments,
        expected);
}

void NavigationControllerTest::latestVisibleRangeWinsAfterInFlightBatch_data()
{
    QTest::addColumn<bool>("fails");
    QTest::newRow("success") << false;
    QTest::newRow("backend failure") << true;
}

void NavigationControllerTest::latestVisibleRangeWinsAfterInFlightBatch()
{
    QFETCH(bool, fails);
    FakeRustBackendClient client;
    DirectoryModel model;
    DirectoryWatchService watcher;
    NavigationController navigation(&client, &model, &watcher);

    const BackendRequestId listRequest = navigation.navigateTo(QStringLiteral("/fixture"));
    QVector<DirectoryEntry> entries;
    for (int index = 0; index < 12; ++index) {
        entries.append(navigationEntry(
            QStringLiteral("row-%1.txt").arg(index),
            QStringLiteral("/fixture/row-%1.txt").arg(index)));
    }
    client.completeList(listRequest, entries);
    QTRY_COMPARE(model.count(), 12);

    navigation.requestFileVisualMetadata(0, 2);
    QTRY_COMPARE_WITH_TIMEOUT(client.utilityRequests().size(), 1, 1000);
    navigation.requestFileVisualMetadata(5, 7);
    navigation.requestFileVisualMetadata(9, 11);

    if (fails) {
        client.failRequest(BackendRequestId(2), QStringLiteral("metadata_failed"),
                           QStringLiteral("Metadata failed"));
        QVERIFY(navigation.loadError().isEmpty());
    } else {
        UtilityResult result;
        result.operation = QStringLiteral("file-visual-metadata");
        result.ok = true;
        result.data.insert(QStringLiteral("items"), QJsonArray {});
        client.completeUtility(BackendRequestId(2), result);
    }

    QTRY_COMPARE_WITH_TIMEOUT(client.utilityRequests().size(), 2, 1000);
    const QStringList expected {
        QStringLiteral("/fixture/row-9.txt"),
        QStringLiteral("/fixture/row-10.txt"),
        QStringLiteral("/fixture/row-11.txt"),
    };
    QCOMPARE(
        client.utilityRequests().at(1).arguments,
        expected);
}

void NavigationControllerTest::duplicateVisibleRangeSchedulingDoesNotDuplicateRequests()
{
    FakeRustBackendClient client;
    DirectoryModel model;
    DirectoryWatchService watcher;
    NavigationController navigation(&client, &model, &watcher);

    const BackendRequestId listRequest = navigation.navigateTo(QStringLiteral("/fixture"));
    QVector<DirectoryEntry> entries;
    for (int index = 0; index < 3; ++index) {
        entries.append(navigationEntry(
            QStringLiteral("row-%1.txt").arg(index),
            QStringLiteral("/fixture/row-%1.txt").arg(index)));
    }
    client.completeList(listRequest, entries);
    QTRY_COMPARE(model.count(), 3);

    navigation.requestFileVisualMetadata(0, 2);
    navigation.requestFileVisualMetadata(0, 2);
    QTRY_COMPARE_WITH_TIMEOUT(client.utilityRequests().size(), 1, 1000);
    QTest::qWait(100);
    QCOMPARE(client.utilityRequests().size(), 1);
}

void NavigationControllerTest::ignoresStaleVisualMetadataAfterNavigation()
{
    FakeRustBackendClient client;
    DirectoryModel model;
    DirectoryWatchService watcher;
    NavigationController navigation(&client, &model, &watcher);

    const BackendRequestId firstList = navigation.navigateTo(QStringLiteral("/first"));
    client.completeList(firstList, {
        navigationEntry(QStringLiteral("old.txt"), QStringLiteral("/first/old.txt"))});
    QTRY_COMPARE(model.count(), 1);
    navigation.requestFileVisualMetadata(0, 0);
    QTRY_COMPARE_WITH_TIMEOUT(client.utilityRequests().size(), 1, 1000);

    const BackendRequestId secondList = navigation.navigateTo(QStringLiteral("/second"));
    QVERIFY(client.cancelledRequests().contains(BackendRequestId(2)));
    client.completeUtility(BackendRequestId(2), UtilityResult {
        .requestId = 2,
        .operation = QStringLiteral("file-visual-metadata"),
        .ok = true,
        .data = QJsonObject {{QStringLiteral("items"), QJsonArray {
            QJsonObject {{QStringLiteral("filePath"), QStringLiteral("/first/old.txt")},
                {QStringLiteral("fileIconMetadataReady"), true}}}}}});
    client.completeList(secondList, {});

    QTRY_COMPARE(model.count(), 0);
    QCOMPARE(navigation.currentPath(), QStringLiteral("/second"));
}

void NavigationControllerTest::skipsRemoteVisualMetadataRequests()
{
    FakeRustBackendClient client;
    DirectoryModel model;
    DirectoryWatchService watcher;
    NavigationController navigation(&client, &model, &watcher);

    const BackendRequestId listRequest = navigation.navigateTo(QStringLiteral("/fixture"));
    DirectoryEntry remote = navigationEntry(QStringLiteral("remote.txt"), QStringLiteral("/fixture/remote.txt"));
    remote.fileRemote = true;
    DirectoryEntry limited = navigationEntry(QStringLiteral("limited.txt"), QStringLiteral("/fixture/limited.txt"));
    limited.fileMetadataLimited = true;
    client.completeList(listRequest, {remote, limited});
    QTRY_COMPARE(model.count(), 2);

    navigation.requestFileVisualMetadata(0, 1);
    QTest::qWait(100);
    QCOMPARE(client.utilityRequests().size(), 0);
}

void NavigationControllerTest::preservesTabsAndHistory()
{
    FakeRustBackendClient client;
    DirectoryModel model;
    DirectoryWatchService watcher;
    NavigationController navigation(&client, &model, &watcher);

    const BackendRequestId homeRequest = navigation.navigateTo(QStringLiteral("/home"));
    client.completeList(homeRequest, {});
    const BackendRequestId oneRequest = navigation.navigateTo(QStringLiteral("/one"));
    client.completeList(oneRequest, {});
    const BackendRequestId twoRequest = navigation.navigateTo(QStringLiteral("/two"));
    client.completeList(twoRequest, {});

    navigation.goBack();
    QCOMPARE(navigation.currentPath(), QStringLiteral("/one"));
    QCOMPARE(navigation.historyIndex(), 1);
    navigation.goForward();
    QCOMPARE(navigation.currentPath(), QStringLiteral("/two"));
    QCOMPARE(navigation.historyIndex(), 2);

    navigation.createTab(QStringLiteral("/other"));
    QCOMPARE(navigation.tabCount(), 2);
    QCOMPARE(navigation.activeTabIndex(), 1);
    QCOMPARE(navigation.currentPath(), QStringLiteral("/other"));

    navigation.switchTab(0);
    QCOMPARE(navigation.currentPath(), QStringLiteral("/two"));
    QCOMPARE(navigation.activeTabIndex(), 0);
    navigation.closeTab(1);
    QCOMPARE(navigation.tabCount(), 1);
}

void NavigationControllerTest::reportsInaccessiblePath()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());

    FakeRustBackendClient client;
    DirectoryModel model;
    DirectoryWatchService watcher;
    NavigationController navigation(&client, &model, &watcher);
    QSignalSpy failedSpy(&navigation, &NavigationController::navigationFailed);

    const BackendRequestId requestId = navigation.navigateTo(
        directory.filePath(QStringLiteral("missing")));
    client.failRequest(requestId, QStringLiteral("backend_exit"), QStringLiteral("not found"));

    QTRY_COMPARE(failedSpy.count(), 1);
    QCOMPARE(navigation.loading(), false);
    QCOMPARE(navigation.loadError(), QStringLiteral("not found"));
    QCOMPARE(model.rowCount(), 0);
}

void NavigationControllerTest::debouncesLocalWatcherChanges()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());

    DirectoryWatchService watcher;
    QSignalSpy refreshSpy(&watcher, &DirectoryWatchService::directoryChanged);
    watcher.watchLocalDirectory(directory.path());
    QCOMPARE(watcher.watchedPath(), directory.path());

    QVERIFY(QMetaObject::invokeMethod(
        &watcher, "handleDirectoryChanged", Qt::DirectConnection,
        Q_ARG(QString, directory.filePath(QStringLiteral("unwatched")))));
    QTest::qWait(300);
    QCOMPARE(refreshSpy.count(), 0);

    for (int i = 0; i < 3; ++i) {
        QVERIFY(QMetaObject::invokeMethod(
            &watcher,
            "handleDirectoryChanged",
            Qt::DirectConnection,
            Q_ARG(QString, directory.path())));
    }

    QTRY_COMPARE_WITH_TIMEOUT(refreshSpy.count(), 1, 1000);
    QCOMPARE(refreshSpy.takeFirst().at(0).toString(), directory.path());
}

void NavigationControllerTest::replacingWatchCancelsPendingEvents()
{
    QTemporaryDir first;
    QTemporaryDir second;
    QVERIFY(first.isValid() && second.isValid());
    DirectoryWatchService watcher;
    QSignalSpy paths(&watcher, &DirectoryWatchService::watchedPathChanged);
    QSignalSpy changes(&watcher, &DirectoryWatchService::directoryChanged);
    watcher.watchLocalDirectory(first.path());
    QCOMPARE(watcher.watchedPath(), first.path());
    QCOMPARE(paths.count(), 1);
    watcher.watchLocalDirectory(first.path());
    QCOMPARE(paths.count(), 1);
    QVERIFY(QMetaObject::invokeMethod(&watcher, "handleDirectoryChanged", Qt::DirectConnection,
                                      Q_ARG(QString, first.path())));
    watcher.watchLocalDirectory(second.path());
    QCOMPARE(paths.count(), 3);
    QCOMPARE(watcher.watchedPath(), second.path());
    QVERIFY(QMetaObject::invokeMethod(&watcher, "handleDirectoryChanged", Qt::DirectConnection,
                                      Q_ARG(QString, first.path())));
    QTest::qWait(300);
    QCOMPARE(changes.count(), 0);
    watcher.watchLocalDirectory(second.filePath(QStringLiteral("missing")));
    QVERIFY(watcher.watchedPath().isEmpty());
    QCOMPARE(paths.count(), 4);
}

void NavigationControllerTest::suppressesWatcherForRemotePath()
{
    FakeRustBackendClient client;
    DirectoryModel model;
    DirectoryWatchService watcher;
    NavigationController navigation(&client, &model, &watcher);

    const BackendRequestId requestId = navigation.navigateTo(QStringLiteral("smb://server/share"));
    QCOMPARE(navigation.remoteDirectoryActive(), true);
    QCOMPARE(watcher.watchedPath(), QString());
    client.completeList(requestId, {});
    QCOMPARE(watcher.watchedPath(), QString());
}

void NavigationControllerTest::virtualFoldersAreNotRemoteOrWatched()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    FakeRustBackendClient client;
    DirectoryModel model;
    DirectoryWatchService watcher;
    NavigationController navigation(&client, &model, &watcher);

    navigation.navigateTo(directory.path());
    QCOMPARE(watcher.watchedPath(), directory.path());

    navigation.navigateTo(QStringLiteral("recent://"));
    QVERIFY(!navigation.remoteDirectoryActive());
    QVERIFY(watcher.watchedPath().isEmpty());

    const auto trash = navigation.navigateTo(QStringLiteral("trash://"));
    QVERIFY(trash != 0);
    QVERIFY(!navigation.remoteDirectoryActive());
    QVERIFY(watcher.watchedPath().isEmpty());
    client.completeList(trash, {});
    QTRY_VERIFY(!navigation.loading());
    QVERIFY(!navigation.remoteDirectoryActive());
}

void NavigationControllerTest::loadsRecentPathWithoutBackendListingAndPreservesHistory()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString recentFile = directory.filePath(QStringLiteral("recent.txt"));
    QFile fixtureFile(recentFile);
    QVERIFY(fixtureFile.open(QIODevice::WriteOnly));
    fixtureFile.write("recent fixture");
    fixtureFile.close();

    const QString finderPath = directory.filePath(QStringLiteral("finder-recents.json"));
    QFile finder(finderPath);
    QVERIFY(finder.open(QIODevice::WriteOnly));
    finder.write(QStringLiteral(
        "[{\"filePath\":\"%1\",\"lastAccessed\":1723265945000}]\n")
                     .arg(recentFile)
                     .toUtf8());
    finder.close();

    FakeRustBackendClient client;
    DirectoryModel model;
    DirectoryWatchService watcher;
    NavigationManualDispatch dispatch;
    RecentStore store(
        RecentSourcePaths {finderPath, QString(), QString(), 60},
        nullptr,
        std::ref(dispatch));
    RecentController recent(&store);
    NavigationController navigation(&client, &model, &watcher);
    RecentSourcePaths sources;
    sources.finderPath = finderPath;
    sources.limit = 60;
    navigation.setRecentController(&recent, sources);

    const BackendRequestId recentRequest = navigation.navigateTo(QStringLiteral("recent://"));
    QVERIFY(recentRequest != 0);
    QCOMPARE(client.listRequests().size(), 0);
    QCOMPARE(navigation.loading(), true);
    QCOMPARE(dispatch.jobs.size(), 1);
    dispatch.jobs.first()();
    QCoreApplication::processEvents();
    QCoreApplication::processEvents();
    QCOMPARE(navigation.loading(), false);
    QCOMPARE(navigation.loadError(), QString());
    QCOMPARE(navigation.currentPath(), QStringLiteral("recent://"));
    QCOMPARE(navigation.history(), QStringList({QStringLiteral("recent://")}));
    QCOMPARE(watcher.watchedPath(), QString());
    QCOMPARE(model.count(), 1);
    QCOMPARE(model.data(model.index(0, 0), DirectoryModel::FilePathRole).toString(), recentFile);

    const BackendRequestId refreshRequest = navigation.refreshCurrentFolder();
    QVERIFY(refreshRequest != 0);
    QCOMPARE(dispatch.jobs.size(), 2);
    dispatch.jobs.last()();
    QCoreApplication::processEvents();
    QCoreApplication::processEvents();
    QCOMPARE(client.listRequests().size(), 0);

    const BackendRequestId homeRequest = navigation.navigateTo(QStringLiteral("/home"));
    QCOMPARE(homeRequest, BackendRequestId(1));
    navigation.goBack();
    QCOMPARE(navigation.currentPath(), QStringLiteral("recent://"));
    QCOMPARE(navigation.historyIndex(), 0);
    QVERIFY(dispatch.jobs.size() >= 3);
    dispatch.jobs.last()();
    QCoreApplication::processEvents();
    QCoreApplication::processEvents();
    QCOMPARE(navigation.loading(), false);
    QCOMPARE(model.count(), 1);
    QCOMPARE(client.listRequests().size(), 1);
    navigation.goForward();
    QCOMPARE(navigation.currentPath(), QStringLiteral("/home"));
    QCOMPARE(navigation.historyIndex(), 1);
}

void NavigationControllerTest::ignoresRecentCompletionAfterNavigationAway()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString recentFile = directory.filePath(QStringLiteral("recent.txt"));
    QFile fixtureFile(recentFile);
    QVERIFY(fixtureFile.open(QIODevice::WriteOnly));
    fixtureFile.write("recent fixture");
    fixtureFile.close();
    const QString finderPath = directory.filePath(QStringLiteral("finder.json"));
    QFile finder(finderPath);
    QVERIFY(finder.open(QIODevice::WriteOnly));
    finder.write(QStringLiteral("[{\"filePath\":\"%1\",\"lastAccessed\":100}]\n")
                     .arg(recentFile)
                     .toUtf8());
    finder.close();

    FakeRustBackendClient client;
    DirectoryModel model;
    DirectoryWatchService watcher;
    NavigationManualDispatch dispatch;
    RecentStore store(
        RecentSourcePaths {finderPath, QString(), QString(), 60},
        nullptr,
        std::ref(dispatch));
    RecentController recent(&store);
    NavigationController navigation(&client, &model, &watcher);
    navigation.setRecentController(&recent);

    const BackendRequestId recentRequest = navigation.navigateTo(QStringLiteral("recent://"));
    QVERIFY(recentRequest != 0);
    const BackendRequestId homeRequest = navigation.navigateTo(QStringLiteral("/home"));
    QVERIFY(homeRequest != 0);
    client.completeList(homeRequest, {navigationEntry(QStringLiteral("home.txt"), QStringLiteral("/home/home.txt"))});
    QVERIFY(!dispatch.jobs.isEmpty());
    dispatch.jobs.first()();
    QCoreApplication::processEvents();
    QCoreApplication::processEvents();

    QCOMPARE(navigation.currentPath(), QStringLiteral("/home"));
    QCOMPARE(model.paths(), QVector<QString>({QStringLiteral("/home/home.txt")}));
    QVERIFY(navigation.loading() == false);
}

void NavigationControllerTest::honorsConfiguredRemotePrefixesAtPathBoundaries()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString prefix = directory.filePath(QStringLiteral("remote"));
    const QString child = QDir(prefix).filePath(QStringLiteral("child"));
    const QString sibling = directory.filePath(QStringLiteral("remote2"));
    QVERIFY(QDir().mkpath(child));
    QVERIFY(QDir().mkpath(sibling));

    const bool hadValue = qEnvironmentVariableIsSet("ASTREA_EXPLORER_REMOTE_PREFIXES");
    const QByteArray previous = qgetenv("ASTREA_EXPLORER_REMOTE_PREFIXES");
    qputenv("ASTREA_EXPLORER_REMOTE_PREFIXES", (prefix + ":" + prefix + "/").toUtf8());

    FakeRustBackendClient client;
    DirectoryModel model;
    DirectoryWatchService watcher;
    NavigationController navigation(&client, &model, &watcher);
    const BackendRequestId remoteRequest = navigation.navigateTo(child);
    QVERIFY(remoteRequest != 0);
    QVERIFY(navigation.remoteDirectoryActive());
    QCOMPARE(watcher.watchedPath(), QString());
    client.completeList(remoteRequest, {});

    const BackendRequestId siblingRequest = navigation.navigateTo(sibling);
    QVERIFY(siblingRequest != 0);
    QVERIFY(!navigation.remoteDirectoryActive());
    QCOMPARE(watcher.watchedPath(), sibling);

    if (hadValue) {
        qputenv("ASTREA_EXPLORER_REMOTE_PREFIXES", previous);
    } else {
        qunsetenv("ASTREA_EXPLORER_REMOTE_PREFIXES");
    }
}

QTEST_MAIN(NavigationControllerTest)

#include "tst_navigation_controller.moc"

void NavigationControllerTest::initialContentIsReadyWhenListingCarriesIcons()
{
    FakeRustBackendClient client;
    DirectoryModel model;
    DirectoryWatchService watcher;
    NavigationController navigation(&client, &model, &watcher);
    QSignalSpy readySpy(&navigation, &NavigationController::initialContentReadyChanged);
    QVERIFY(!navigation.initialContentReady());

    const BackendRequestId listRequest = navigation.navigateTo(QStringLiteral("/fixture"));
    client.completeList(listRequest, {
        navigationEntry(QStringLiteral("a.txt"), QStringLiteral("/fixture/a.txt")),
        navigationEntry(QStringLiteral("b.txt"), QStringLiteral("/fixture/b.txt")),
    });
    // The listing already names the icons, so the first screen is ready without waiting for metadata.
    QTRY_VERIFY(navigation.initialContentReady());
    QCOMPARE(readySpy.count(), 1);

    // The first-screen metadata pass still runs, as a refinement.
    QTRY_COMPARE_WITH_TIMEOUT(client.utilityRequests().size(), 1, 1000);
    QCOMPARE(client.utilityRequests().constFirst().operation, QStringLiteral("file-visual-metadata"));
    client.completeUtility(BackendRequestId(2), metadataResult());
    QVERIFY(navigation.initialContentReady());
    QCOMPARE(readySpy.count(), 1);
}

void NavigationControllerTest::initialContentIsReadyForEmptyListing()
{
    FakeRustBackendClient client;
    DirectoryModel model;
    DirectoryWatchService watcher;
    NavigationController navigation(&client, &model, &watcher);

    const BackendRequestId listRequest = navigation.navigateTo(QStringLiteral("/empty"));
    client.completeList(listRequest, {});

    QTRY_VERIFY(navigation.initialContentReady());
    QCOMPARE(client.utilityRequests().size(), 0);
}

void NavigationControllerTest::coldNavigationRestartsReadinessForEachFolder()
{
    FakeRustBackendClient client;
    DirectoryModel model;
    DirectoryWatchService watcher;
    NavigationController navigation(&client, &model, &watcher);

    const BackendRequestId firstList = navigation.navigateTo(QStringLiteral("/fixture/a"));
    client.completeList(firstList, {navigationEntry(QStringLiteral("a.txt"), QStringLiteral("/fixture/a/a.txt"))});
    QTRY_VERIFY(navigation.initialContentReady());

    // A cold navigation must not inherit the previous folder's readiness.
    const BackendRequestId secondList = navigation.navigateTo(QStringLiteral("/fixture/b"));
    QVERIFY(!navigation.initialContentReady());
    client.completeList(secondList, {navigationEntry(QStringLiteral("b.txt"), QStringLiteral("/fixture/b/b.txt"))});
    QTRY_VERIFY(navigation.initialContentReady());
    QCOMPARE(model.count(), 1);
}

void NavigationControllerTest::cachedNavigationIsReadyWithoutCover()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    const QString folderA = root.filePath(QStringLiteral("a"));
    const QString folderB = root.filePath(QStringLiteral("b"));
    QVERIFY(QDir().mkpath(folderA));
    QVERIFY(QDir().mkpath(folderB));

    FakeRustBackendClient client;
    DirectoryModel model;
    DirectoryWatchService watcher;
    NavigationController navigation(&client, &model, &watcher);

    const BackendRequestId listA = navigation.navigateTo(folderA);
    client.completeList(listA, {navigationEntry(QStringLiteral("a.txt"), folderA + QStringLiteral("/a.txt"))});
    QTRY_COMPARE_WITH_TIMEOUT(client.utilityRequests().size(), 1, 1000);
    client.completeUtility(BackendRequestId(listA + 1), metadataResult());
    QTRY_VERIFY(navigation.initialContentReady());

    // Uncached and existing: a cold folder that needs the cover.
    QVERIFY(navigation.navigationNeedsCover(folderB));
    const BackendRequestId listB = navigation.navigateTo(folderB);
    client.completeList(listB, {navigationEntry(QStringLiteral("b.txt"), folderB + QStringLiteral("/b.txt"))});
    QTRY_COMPARE_WITH_TIMEOUT(client.utilityRequests().size(), 2, 1000);
    client.completeUtility(BackendRequestId(listB + 1), metadataResult());
    QTRY_VERIFY(navigation.initialContentReady());

    // Folder A was left and is cached: going back shows it at once, with no cover and no waiting.
    QVERIFY(!navigation.navigationNeedsCover(folderA));
    navigation.navigateTo(folderA);
    QVERIFY(navigation.initialContentReady());
}

void NavigationControllerTest::cachedEmptyListingIsReadyWhileRevalidating()
{
    FakeRustBackendClient client;
    DirectoryModel model;
    DirectoryWatchService watcher;
    NavigationController navigation(&client, &model, &watcher);

    const QString empty = QStringLiteral("/empty");
    const auto initial = navigation.navigateTo(empty);
    client.completeList(initial, {});
    QTRY_VERIFY(!navigation.loading());

    client.completeList(navigation.navigateTo(QStringLiteral("/B")),
                        {navigationEntry(QStringLiteral("b.txt"), QStringLiteral("/B/b.txt"))});
    QTRY_COMPARE(model.count(), 1);

    const auto refresh = navigation.navigateTo(empty);
    QVERIFY(refresh != 0 && refresh != initial);
    QCOMPARE(model.count(), 0);
    QVERIFY(navigation.initialContentReady());
    QVERIFY(!navigation.loading());

    client.completeList(refresh,
                        {navigationEntry(QStringLiteral("new.txt"), QStringLiteral("/empty/new.txt"))});
    QTRY_COMPARE(model.paths(), QVector<QString>({QStringLiteral("/empty/new.txt")}));
}

void NavigationControllerTest::supersededColdListingDoesNotCompleteNewNavigation()
{
    FakeRustBackendClient client;
    DirectoryModel model;
    DirectoryWatchService watcher;
    NavigationController navigation(&client, &model, &watcher);

    const BackendRequestId listA = navigation.navigateTo(QStringLiteral("/fixture/a"));
    const BackendRequestId listB = navigation.navigateTo(QStringLiteral("/fixture/b"));
    QVERIFY(!navigation.initialContentReady());

    // The superseded listing arrives late: it must neither show its rows nor complete the wait.
    client.completeList(listA, {navigationEntry(QStringLiteral("a.txt"), QStringLiteral("/fixture/a/a.txt"))});
    QTest::qWait(30);
    QCOMPARE(model.count(), 0);
    QVERIFY(!navigation.initialContentReady());
    QCOMPARE(client.utilityRequests().size(), 0);

    client.completeList(listB, {navigationEntry(QStringLiteral("b.txt"), QStringLiteral("/fixture/b/b.txt"))});
    QTRY_VERIFY(navigation.initialContentReady());
    QCOMPARE(model.count(), 1);
    QCOMPARE(model.data(model.index(0, 0), DirectoryModel::FileNameRole).toString(), QStringLiteral("b.txt"));
}

void NavigationControllerTest::remoteListingCannotCompleteNavigationStartedByItsSignal()
{
    FakeRustBackendClient client;
    DirectoryModel model;
    DirectoryWatchService watcher;
    NavigationController navigation(&client, &model, &watcher);
    const auto first = navigation.navigateTo(QStringLiteral("/first"));
    BackendRequestId second = 0;
    connect(&navigation, &NavigationController::remoteStateChanged, this, [&] {
        if (navigation.currentPath() == QStringLiteral("/first")
            && navigation.remoteDirectoryActive()) {
            second = navigation.navigateTo(QStringLiteral("/second"));
        }
    });

    auto entry = navigationEntry(QStringLiteral("old.txt"), QStringLiteral("/first/old.txt"));
    entry.fileRemote = true;
    client.completeList(first, {entry});
    QTRY_VERIFY(second != 0);
    QVERIFY(navigation.loading());
    QVERIFY(!navigation.initialContentReady());
    QVERIFY(model.paths().isEmpty());

    client.completeList(second, {navigationEntry(QStringLiteral("new.txt"), QStringLiteral("/second/new.txt"))});
    QVERIFY(!navigation.remoteDirectoryActive());
    QTRY_VERIFY(!navigation.loading());
    QVERIFY(!navigation.remoteDirectoryActive());
    QVERIFY(navigation.initialContentReady());
    QCOMPARE(model.paths(), QVector<QString>{QStringLiteral("/second/new.txt")});
}

void NavigationControllerTest::navigationNeedsCoverOnlyForUncachedExistingFolders()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    const QString folderA = root.filePath(QStringLiteral("a"));
    const QString folderB = root.filePath(QStringLiteral("b"));
    const QString folderC = root.filePath(QStringLiteral("c"));
    for (const QString &folder : {folderA, folderB, folderC}) {
        QVERIFY(QDir().mkpath(folder));
    }

    FakeRustBackendClient client;
    DirectoryModel model;
    DirectoryWatchService watcher;
    NavigationController navigation(&client, &model, &watcher);

    QVERIFY(navigation.navigationNeedsCover(folderA));
    QVERIFY(!navigation.navigationNeedsCover(QStringLiteral("recent://")));
    QVERIFY(!navigation.navigationNeedsCover(root.filePath(QStringLiteral("missing"))));
    QVERIFY(!navigation.navigationNeedsCover(QString()));

    const BackendRequestId listA = navigation.navigateTo(folderA);
    client.completeList(listA, {navigationEntry(QStringLiteral("a.txt"), folderA + QStringLiteral("/a.txt"))});
    QTRY_COMPARE(model.count(), 1);
    const BackendRequestId listB = navigation.navigateTo(folderB);
    client.completeList(listB, {navigationEntry(QStringLiteral("b.txt"), folderB + QStringLiteral("/b.txt"))});
    QTRY_COMPARE(model.count(), 1);

    QVERIFY(!navigation.navigationNeedsCover(folderA));   // cached
    QVERIFY(!navigation.navigationNeedsCover(folderB));   // current folder
    QVERIFY(navigation.navigationNeedsCover(folderC));    // uncached and existing
}

void NavigationControllerTest::refreshKeepsRowsUntilTheNewListingArrives()
{
    FakeRustBackendClient client;
    DirectoryModel model;
    DirectoryWatchService watcher;
    NavigationController navigation(&client, &model, &watcher);

    const BackendRequestId firstList = navigation.navigateTo(QStringLiteral("/fixture/a"));
    client.completeList(firstList, {
        navigationEntry(QStringLiteral("a1.txt"), QStringLiteral("/fixture/a/a1.txt")),
        navigationEntry(QStringLiteral("a2.txt"), QStringLiteral("/fixture/a/a2.txt")),
        navigationEntry(QStringLiteral("a3.txt"), QStringLiteral("/fixture/a/a3.txt")),
    });
    QTRY_COMPARE(model.count(), 3);

    // Refreshing the folder on screen is not a navigation: it neither covers nor blanks the view.
    QVERIFY(!navigation.navigationNeedsCover(QStringLiteral("/fixture/a")));
    const BackendRequestId refresh = navigation.refreshCurrentFolder();
    QVERIFY(refresh != 0);
    QCOMPARE(model.count(), 3);
    QVERIFY(navigation.initialContentReady());

    client.completeList(refresh, {navigationEntry(QStringLiteral("b1.txt"), QStringLiteral("/fixture/a/b1.txt"))});
    QTRY_COMPARE(model.count(), 1);
    QCOMPARE(model.data(model.index(0, 0), DirectoryModel::FileNameRole).toString(), QStringLiteral("b1.txt"));
}

void NavigationControllerTest::evictedFolderIsCoveredAndCachedFoldersAreNot()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    QStringList folders;
    for (int index = 0; index < 10; ++index) {
        folders.append(root.filePath(QStringLiteral("folder-%1").arg(index)));
        QVERIFY(QDir().mkpath(folders.constLast()));
    }

    FakeRustBackendClient client;
    DirectoryModel model;
    DirectoryWatchService watcher;
    NavigationController navigation(&client, &model, &watcher);

    // Visiting ten folders leaves nine behind, so the first one falls out of the eight-folder cache.
    for (const QString &folder : folders) {
        const BackendRequestId list = navigation.navigateTo(folder);
        client.completeList(list, {navigationEntry(QStringLiteral("f.txt"), folder + QStringLiteral("/f.txt"))});
        QTRY_VERIFY(navigation.initialContentReady());
    }

    // Back to an evicted folder must be covered; back to a cached one must not.
    QVERIFY(navigation.navigationNeedsCover(folders.constFirst()));
    QVERIFY(!navigation.navigationNeedsCover(folders.at(8)));

    navigation.goBack();
    QVERIFY(navigation.initialContentReady());   // folder 8 is cached: its content is ready at once
    navigation.goForward();
    QVERIFY(navigation.initialContentReady());   // folder 9 is cached as well
}

