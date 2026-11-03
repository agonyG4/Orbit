#include "controllers/navigation_controller.h"

#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QVariantMap>
#include <QUrl>
#include <QUrlQuery>

#include "controllers/preview_controller.h"
#include "runtime/startup_trace.h"

namespace Astrea::Explorer::Native::Backend {

namespace {

int previewTierRank(const QString &tier)
{
    if (tier == QStringLiteral("normal")) {
        return 128;
    }
    if (tier == QStringLiteral("large")) {
        return 256;
    }
    if (tier == QStringLiteral("x-large")) {
        return 512;
    }
    if (tier == QStringLiteral("xx-large")) {
        return 1024;
    }
    return 0;
}

QString previewTier(const QUrl &url, const QString &fallback)
{
    const QUrlQuery query(url);
    if (query.hasQueryItem(QStringLiteral("cacheTier"))) {
        const QString tier = query.queryItemValue(QStringLiteral("cacheTier"));
        if (tier == QStringLiteral("normal") || tier == QStringLiteral("large")
            || tier == QStringLiteral("x-large") || tier == QStringLiteral("xx-large")
            || tier == QStringLiteral("direct")) {
            return tier;
        }
    }
    return fallback;
}

int previewTierRank(const QUrl &url, const QString &fallback)
{
    return previewTierRank(previewTier(url, fallback));
}

bool hasLocalCachedPreview(const QUrl &url)
{
    return url.isLocalFile() && QFileInfo(url.toLocalFile()).isFile();
}

} // namespace

NavigationController::NavigationController(
    IRustBackendClient *client,
    DirectoryModel *model,
    DirectoryWatchService *watcher,
    QObject *parent)
    : QObject(parent)
    , m_client(client)
    , m_model(model)
    , m_watcher(watcher)
{
    Q_ASSERT(m_client != nullptr);
    Q_ASSERT(m_model != nullptr);
    Q_ASSERT(m_watcher != nullptr);

    qRegisterMetaType<BackendRequestId>();
    qRegisterMetaType<QVector<DirectoryEntry>>();
    qRegisterMetaType<BackendError>();
    qRegisterMetaType<UtilityResult>();

    m_visualMetadataTimer.setSingleShot(true);
    m_visualMetadataTimer.setInterval(50);
    connect(
        &m_visualMetadataTimer,
        &QTimer::timeout,
        this,
        &NavigationController::dispatchVisualMetadata);

    connect(
        m_client,
        &IRustBackendClient::listReady,
        this,
        &NavigationController::handleListReady,
        Qt::QueuedConnection);
    connect(
        m_client,
        &IRustBackendClient::searchReady,
        this,
        &NavigationController::handleSearchReady,
        Qt::QueuedConnection);
    connect(
        m_client,
        &IRustBackendClient::failed,
        this,
        &NavigationController::handleBackendFailure,
        Qt::QueuedConnection);
    connect(
        m_client,
        &IRustBackendClient::utilityReady,
        this,
        &NavigationController::handleUtilityReady,
        Qt::QueuedConnection);
    connect(
        m_watcher,
        &DirectoryWatchService::directoryChanged,
        this,
        &NavigationController::handleDirectoryChanged);
}

QString NavigationController::currentPath() const
{
    return m_currentPath;
}

QStringList NavigationController::history() const
{
    return m_history;
}

int NavigationController::historyIndex() const
{
    return m_historyIndex;
}

QVariantList NavigationController::tabs() const
{
    QVariantList result;
    result.reserve(m_tabs.size());
    for (const Tab &tab : m_tabs) {
        QVariantMap value;
        value.insert(QStringLiteral("id"), tab.id);
        value.insert(QStringLiteral("path"), tab.path);
        value.insert(QStringLiteral("history"), tab.history);
        value.insert(QStringLiteral("historyIdx"), tab.historyIndex);
        result.append(value);
    }
    return result;
}

QVariantList NavigationController::breadcrumbParts() const
{
    QVariantList result;
    if (m_currentPath.isEmpty()) {
        return result;
    }

    const QUrl currentUrl(m_currentPath);
    if (!currentUrl.scheme().isEmpty() && currentUrl.scheme() != QStringLiteral("file")) {
        QVariantMap part;
        part.insert(QStringLiteral("label"), m_currentPath);
        part.insert(QStringLiteral("path"), m_currentPath);
        result.append(part);
        return result;
    }

    const QString path = currentUrl.isLocalFile() ? currentUrl.toLocalFile() : m_currentPath;
    if (path == QStringLiteral("/")) {
        QVariantMap part;
        part.insert(QStringLiteral("label"), QStringLiteral("/"));
        part.insert(QStringLiteral("path"), QStringLiteral("/"));
        result.append(part);
        return result;
    }

    QString accumulated;
    const QStringList components = path.split(QLatin1Char('/'), Qt::SkipEmptyParts);
    for (const QString &component : components) {
        accumulated += QLatin1Char('/') + component;
        QVariantMap part;
        part.insert(QStringLiteral("label"), component);
        part.insert(QStringLiteral("path"), accumulated);
        result.append(part);
    }
    return result;
}

int NavigationController::tabCount() const
{
    return m_tabs.size();
}

int NavigationController::activeTabIndex() const
{
    return m_activeTabIndex;
}

bool NavigationController::loading() const
{
    return m_loading;
}

QString NavigationController::loadError() const
{
    return m_loadError;
}

bool NavigationController::searchActive() const
{
    return m_searchActive;
}

bool NavigationController::searchVisible() const
{
    return m_searchVisible;
}

QString NavigationController::searchQuery() const
{
    return m_searchQuery;
}

bool NavigationController::remoteDirectoryActive() const
{
    return m_remoteDirectoryActive;
}

bool NavigationController::showHidden() const
{
    return m_showHidden;
}

QString NavigationController::sortField() const
{
    return m_sortField;
}

bool NavigationController::sortAscending() const
{
    return m_sortAscending;
}

bool NavigationController::foldersFirst() const
{
    return m_foldersFirst;
}

bool NavigationController::previews() const
{
    return m_previews;
}

void NavigationController::setSearchQuery(const QString &query)
{
    if (m_searchQuery == query) {
        return;
    }
    m_searchQuery = query;
    emit searchStateChanged();
}

void NavigationController::setShowHidden(bool showHiddenValue)
{
    if (m_showHidden == showHiddenValue) {
        return;
    }
    m_showHidden = showHiddenValue;
    emit listingOptionsChanged();
    if (!m_currentPath.isEmpty()) {
        refreshCurrentFolder();
    }
}

void NavigationController::setSortField(const QString &sortFieldValue)
{
    if (m_sortField == sortFieldValue) {
        return;
    }
    m_sortField = sortFieldValue;
    emit listingOptionsChanged();
    if (!m_currentPath.isEmpty()) {
        refreshCurrentFolder();
    }
}

void NavigationController::setSortAscending(bool sortAscendingValue)
{
    if (m_sortAscending == sortAscendingValue) {
        return;
    }
    m_sortAscending = sortAscendingValue;
    emit listingOptionsChanged();
    if (!m_currentPath.isEmpty()) {
        refreshCurrentFolder();
    }
}

void NavigationController::setFoldersFirst(bool foldersFirstValue)
{
    if (m_foldersFirst == foldersFirstValue) {
        return;
    }
    m_foldersFirst = foldersFirstValue;
    emit listingOptionsChanged();
    if (!m_currentPath.isEmpty()) {
        refreshCurrentFolder();
    }
}

void NavigationController::setPreviews(bool previewsValue)
{
    if (m_previewController != nullptr) {
        m_previewController->setEnabled(previewsValue);
    }
    if (m_previews == previewsValue) {
        return;
    }
    m_previews = previewsValue;
    emit listingOptionsChanged();
    if (!m_currentPath.isEmpty()) {
        refreshCurrentFolder();
    }
}

void NavigationController::setRecentController(
    RecentController *controller,
    const RecentSourcePaths &sourcePaths)
{
    m_recentController = controller;
    m_recentSourcePaths = sourcePaths;
    if (m_recentController == nullptr) {
        return;
    }
    connect(
        m_recentController,
        &RecentController::recentReady,
        this,
        &NavigationController::handleRecentReady);
    connect(
        m_recentController,
        &RecentController::recentFailed,
        this,
        &NavigationController::handleRecentFailed);
    connect(
        m_recentController,
        &RecentController::projectionChanged,
        this,
        &NavigationController::handleRecentProjectionChanged);
}

void NavigationController::setPreviewController(PreviewController *controller)
{
    m_previewController = controller;
    if (m_previewController != nullptr) {
        m_previewController->beginGeneration(m_generation, m_remoteDirectoryActive);
        m_previewController->setEnabled(m_previews);
    }
}

BackendRequestId NavigationController::navigateTo(const QString &path)
{
    if (path.isEmpty()) {
        return 0;
    }
    if (path == m_currentPath && m_historyIndex >= 0) {
        return 0;
    }

    cancelActiveRequest();
    clearSearchState();

    if (m_tabs.isEmpty()) {
        m_tabs.append({m_nextTabId++, path, {path}, 0});
        emit tabsChanged();
        m_activeTabIndex = 0;
        emit activeTabIndexChanged();
        m_history = {path};
        m_historyIndex = 0;
        emit historyChanged();
    } else {
        m_history = m_history.mid(0, m_historyIndex + 1);
        m_history.append(path);
        m_historyIndex = m_history.size() - 1;
        emit historyChanged();
    }

    setCurrentPath(path);
    if (!m_tabs.isEmpty()) {
        syncActiveTab();
    }
    return startList(path);
}

BackendRequestId NavigationController::submitSearch(
    const QString &root,
    const QString &query)
{
    const QString searchRoot = query.isEmpty() ? m_currentPath : root;
    const QString queryText = query.isEmpty() ? root : query;
    const QString trimmedQuery = queryText.trimmed();
    if (trimmedQuery.isEmpty()) {
        clearSearchState();
        m_searchVisible = false;
        emit searchStateChanged();
        return startList(m_currentPath);
    }

    const QString effectiveRoot = searchRoot.isEmpty() ? m_currentPath : searchRoot;
    if (effectiveRoot.isEmpty()) {
        return 0;
    }

    cancelActiveRequest();
    m_searchVisible = true;
    m_searchActive = true;
    m_searchQuery = trimmedQuery;
    m_searchRoot = effectiveRoot;
    emit searchStateChanged();
    return startSearch(effectiveRoot, trimmedQuery);
}

void NavigationController::startSearch()
{
    if (m_searchVisible) {
        return;
    }
    m_searchVisible = true;
    emit searchStateChanged();
}

void NavigationController::hideSearch()
{
    if (!m_searchVisible && !m_searchActive) {
        return;
    }
    m_searchVisible = false;
    clearSearchState();
    emit searchStateChanged();
}

void NavigationController::clearSearch()
{
    hideSearch();
}

void NavigationController::goBack()
{
    if (m_historyIndex <= 0) {
        return;
    }

    cancelActiveRequest();
    clearSearchState();
    --m_historyIndex;
    emit historyChanged();
    setCurrentPath(m_history.at(m_historyIndex));
    syncActiveTab();
    startList(m_currentPath);
}

void NavigationController::goForward()
{
    if (m_historyIndex < 0 || m_historyIndex >= m_history.size() - 1) {
        return;
    }

    cancelActiveRequest();
    clearSearchState();
    ++m_historyIndex;
    emit historyChanged();
    setCurrentPath(m_history.at(m_historyIndex));
    syncActiveTab();
    startList(m_currentPath);
}

void NavigationController::createTab(const QString &initialPath)
{
    const QString path = initialPath.isEmpty() ? m_currentPath : initialPath;
    if (path.isEmpty()) {
        return;
    }

    cancelActiveRequest();
    clearSearchState();
    if (!m_tabs.isEmpty()) {
        syncActiveTab();
    }

    m_tabs.append({m_nextTabId++, path, {path}, 0});
    emit tabsChanged();
    m_activeTabIndex = m_tabs.size() - 1;
    emit activeTabIndexChanged();
    restoreTab(m_tabs.constLast());
    startList(path);
}

void NavigationController::closeTab(int index)
{
    if (index < 0 || index >= m_tabs.size() || m_tabs.size() <= 1) {
        return;
    }

    const bool wasActive = index == m_activeTabIndex;
    m_tabs.removeAt(index);
    emit tabsChanged();
    if (!wasActive) {
        if (index < m_activeTabIndex) {
            --m_activeTabIndex;
            emit activeTabIndexChanged();
        }
        return;
    }

    cancelActiveRequest();
    clearSearchState();
    m_activeTabIndex = qMin(index, m_tabs.size() - 1);
    emit activeTabIndexChanged();
    restoreTab(m_tabs.at(m_activeTabIndex));
    startList(m_currentPath);
}

void NavigationController::closeTabById(int tabId)
{
    closeTab(tabIndexById(tabId));
}

void NavigationController::switchTabById(int tabId)
{
    switchTab(tabIndexById(tabId));
}

int NavigationController::tabIndexById(int tabId) const
{
    for (int index = 0; index < m_tabs.size(); ++index) {
        if (m_tabs.at(index).id == tabId) {
            return index;
        }
    }
    return -1;
}

void NavigationController::moveTab(int fromIndex, int toIndex)
{
    if (fromIndex < 0 || fromIndex >= m_tabs.size()
        || toIndex < 0 || toIndex >= m_tabs.size()
        || fromIndex == toIndex) {
        return;
    }

    const int activeTabId = m_tabs.at(m_activeTabIndex).id;
    m_tabs.move(fromIndex, toIndex);
    m_activeTabIndex = tabIndexById(activeTabId);
    emit tabsChanged();
    emit activeTabIndexChanged();
}

void NavigationController::switchTab(int index)
{
    if (index < 0 || index >= m_tabs.size() || index == m_activeTabIndex) {
        return;
    }

    cancelActiveRequest();
    clearSearchState();
    syncActiveTab();
    m_activeTabIndex = index;
    emit activeTabIndexChanged();
    restoreTab(m_tabs.at(index));
    startList(m_currentPath);
}

BackendRequestId NavigationController::refreshCurrentFolder()
{
    if (m_currentPath.isEmpty()) {
        return 0;
    }
    cancelActiveRequest();
    if (m_searchActive) {
        return startSearch(m_searchRoot, m_searchQuery);
    }
    return startList(m_currentPath, true);
}

bool NavigationController::replaceFileModel(const QVariantList &items)
{
    return m_model->applyEntries(
        DirectoryModel::entriesFromVariantList(items),
        m_generation);
}

int NavigationController::updateFileModelMetadata(const QVariantList &items)
{
    return m_model->updateMetadata(items, m_generation);
}

void NavigationController::requestFileVisualMetadata(int firstIndex, int lastIndex)
{
    if (m_currentPath.isEmpty() || m_remoteDirectoryActive || m_model->count() == 0) {
        return;
    }

    const int first = qMax(0, firstIndex);
    const int last = qMin(lastIndex, m_model->count() - 1);
    if (first > last) {
        return;
    }

    QStringList desiredPaths;
    QSet<QString> desiredPathSet;
    for (int row = first; row <= last; ++row) {
        const QModelIndex modelIndex = m_model->index(row, 0);
        if (!modelIndex.isValid()
            || m_model->data(modelIndex, DirectoryModel::FileRemoteRole).toBool()
            || m_model->data(modelIndex, DirectoryModel::FileMetadataLimitedRole).toBool()
            || !m_model->data(modelIndex, DirectoryModel::FileUrlRole).toUrl().isLocalFile()
            || m_model->data(modelIndex, DirectoryModel::FileIconMetadataReadyRole).toBool()) {
            continue;
        }

        const QString path = m_model->data(modelIndex, DirectoryModel::FilePathRole).toString();
        if (path.isEmpty() || m_pendingVisualMetadataPaths.contains(path)
            || desiredPathSet.contains(path)) {
            continue;
        }
        desiredPathSet.insert(path);
        desiredPaths.append(path);
    }

    m_queuedVisualMetadataPaths.clear();
    m_queuedVisualMetadataOrder.clear();
    for (const QString &path : desiredPaths) {
        m_queuedVisualMetadataPaths.insert(path);
        m_queuedVisualMetadataOrder.append(path);
    }

    if (m_queuedVisualMetadataOrder.isEmpty()) {
        m_visualMetadataTimer.stop();
        return;
    }

    if (m_visualMetadataRequests.isEmpty()) {
        // Before the first screen is complete, dispatch immediately: the 50 ms debounce only exists to
        // coalesce scrolling and would otherwise sit on the startup critical path.
        m_visualMetadataTimer.setInterval(m_initialContentReady ? 50 : 0);
        m_visualMetadataTimer.start();
    }
}

int NavigationController::removePathsFromFileModel(const QStringList &paths)
{
    return m_model->removePaths(paths, m_generation);
}

QString NavigationController::directoryCacheKey(const QString &path) const
{
    if (!QDir::isAbsolutePath(path) || isRemotePath(path)) {
        return {};
    }
    const QJsonArray key {path, m_showHidden, m_sortField, m_sortAscending,
                          m_foldersFirst, m_previews};
    return QString::fromUtf8(QJsonDocument(key).toJson(QJsonDocument::Compact));
}

void NavigationController::discardCachedDirectory(const QString &key)
{
    m_directoryCache.remove(key);
    m_directoryCacheOrder.removeAll(key);
}

void NavigationController::rememberDisplayedDirectory()
{
    if (m_displayedDirectoryKey.isEmpty()) {
        return;
    }
    const auto entries = m_model->entries();
    discardCachedDirectory(m_displayedDirectoryKey);
    // Bound both the number of directories and the total number of cached rows.
    if (entries.size() > 5000) {
        return;
    }
    m_directoryCache.insert(m_displayedDirectoryKey, entries);
    m_directoryCacheOrder.append(m_displayedDirectoryKey);
    qsizetype totalEntries = 0;
    for (auto it = m_directoryCache.cbegin(); it != m_directoryCache.cend(); ++it) {
        totalEntries += it.value().size();
    }
    while (m_directoryCacheOrder.size() > 8 || totalEntries > 20000) {
        const QString oldest = m_directoryCacheOrder.constFirst();
        totalEntries -= m_directoryCache.value(oldest).size();
        discardCachedDirectory(oldest);
    }
}

BackendRequestId NavigationController::startList(const QString &path, bool refreshing)
{
    // Refreshing the folder on screen keeps its rows until the new listing arrives; it never blanks the view.
    refreshing = refreshing && m_model->count() > 0 && !m_searchActive;
    rememberDisplayedDirectory();
    m_displayedDirectoryKey.clear();
    cancelVisualMetadata();
    const quint64 generation = ++m_generation;
    const QString cacheKey = directoryCacheKey(path);
    const bool cached = !cacheKey.isEmpty() && m_directoryCache.contains(cacheKey);
    // Readiness is per navigation: a cold folder must earn its first screen again, a cached or refreshed one
    // already has its rows on screen.
    setInitialContentReady(
        cached || refreshing,
        cached ? QStringLiteral("cached") : refreshing ? QStringLiteral("refresh") : QStringLiteral("cold"));
    if (!cached) {
        setLoading(true);
    }
    setLoadError(QString());
    m_remoteDirectoryActive = isRemotePath(path);
    emit remoteStateChanged();
    syncPreviewGeneration();
    updateWatcher();

    if (path == QStringLiteral("recent://")) {
        if (m_recentController == nullptr) {
            m_model->applyEntries({}, generation);
            setLoading(false);
            setLoadError(QStringLiteral("Recent controller unavailable"));
            return 0;
        }

        const QVector<DirectoryEntry> entries = m_recentController->currentEntries();
        updateRemoteState(entries);
        m_model->applyEntries(entries, generation);
        const BackendRequestId requestId = m_recentController->loadAsync();
        if (requestId == 0) {
            setLoading(false);
            setLoadError(QStringLiteral("Recent controller unavailable"));
            return 0;
        }
        m_pendingRequests.insert(requestId, {generation, path, RequestKind::Recent});
        m_activeRequest = requestId;
        return requestId;
    }

    Astrea::Explorer::Native::Runtime::StartupTrace::mark(
        QStringLiteral("nav.start"),
        QStringLiteral("gen=%1 cached=%2 path=%3").arg(generation).arg(cached ? 1 : 0).arg(path));
    if (cached) {
        m_directoryCacheOrder.removeAll(cacheKey);
        m_directoryCacheOrder.append(cacheKey);
        m_displayedDirectoryKey = cacheKey;
        m_model->applyEntries(m_directoryCache.value(cacheKey), generation);
        setLoading(false);
        Astrea::Explorer::Native::Runtime::StartupTrace::mark(
            QStringLiteral("nav.cached_entries_applied"),
            QStringLiteral("gen=%1 entries=%2").arg(generation).arg(m_model->count()));
    } else if (refreshing) {
        Astrea::Explorer::Native::Runtime::StartupTrace::mark(
            QStringLiteral("nav.refresh_keeps_rows"), QStringLiteral("gen=%1 rows=%2").arg(generation).arg(m_model->count()));
    } else {
        m_model->applyEntries({}, generation);
        Astrea::Explorer::Native::Runtime::StartupTrace::mark(
            QStringLiteral("nav.model_cleared"), QStringLiteral("gen=%1").arg(generation));
    }

    ListRequest request;
    request.path = path;
    request.showHidden = m_showHidden;
    request.sortField = m_sortField;
    request.sortAscending = m_sortAscending;
    request.foldersFirst = m_foldersFirst;
    request.previews = m_previews;
    const BackendRequestId requestId = m_client->list(request);
    m_pendingRequests.insert(requestId, {generation, path, RequestKind::List});
    m_activeRequest = requestId;
    return requestId;
}

BackendRequestId NavigationController::startSearch(
    const QString &root,
    const QString &query)
{
    rememberDisplayedDirectory();
    m_displayedDirectoryKey.clear();
    cancelVisualMetadata();
    const quint64 generation = ++m_generation;
    setLoading(true);
    setLoadError(QString());
    m_remoteDirectoryActive = isRemotePath(root);
    emit remoteStateChanged();
    syncPreviewGeneration();
    updateWatcher();
    m_model->applyEntries({}, generation);

    SearchRequest request;
    request.rootPath = root;
    request.query = query;
    request.showHidden = m_showHidden;
    request.sortField = m_sortField;
    request.sortAscending = m_sortAscending;
    request.foldersFirst = m_foldersFirst;
    request.previews = m_previews;
    const BackendRequestId requestId = m_client->search(request);
    m_pendingRequests.insert(requestId, {generation, root, RequestKind::Search});
    m_activeRequest = requestId;
    return requestId;
}

void NavigationController::cancelActiveRequest()
{
    if (m_activeRequest == 0) {
        return;
    }

    const BackendRequestId requestId = m_activeRequest;
    const auto pendingIt = m_pendingRequests.constFind(requestId);
    bool cancelBackendRequest = true;
    if (pendingIt != m_pendingRequests.constEnd()
        && pendingIt->kind == RequestKind::Recent
        && m_recentController != nullptr) {
        m_recentController->cancelLoad(requestId);
        cancelBackendRequest = false;
    }
    m_activeRequest = 0;
    m_pendingRequests.remove(requestId);
    if (cancelBackendRequest) {
        m_client->cancel(requestId);
    }
}

void NavigationController::cancelVisualMetadata()
{
    m_visualMetadataTimer.stop();
    const QList<BackendRequestId> requestIds = m_visualMetadataRequests.keys();
    for (const BackendRequestId requestId : requestIds) {
        m_client->cancel(requestId);
    }
    m_visualMetadataRequests.clear();
    m_pendingVisualMetadataPaths.clear();
    m_queuedVisualMetadataPaths.clear();
    m_queuedVisualMetadataOrder.clear();
}

void NavigationController::dispatchVisualMetadata()
{
    if (m_visualMetadataRequests.size() != 0
        || m_queuedVisualMetadataOrder.isEmpty()
        || m_generation == 0
        || m_remoteDirectoryActive) {
        return;
    }

    constexpr int maxBatchSize = 64;
    constexpr qsizetype maxArgumentBytes = 256 * 1024;
    QStringList paths;
    qsizetype argumentBytes = 0;
    while (!m_queuedVisualMetadataOrder.isEmpty() && paths.size() < maxBatchSize) {
        const QString path = m_queuedVisualMetadataOrder.constFirst();
        const qsizetype pathBytes = path.toUtf8().size();
        if (pathBytes > maxArgumentBytes) {
            m_queuedVisualMetadataOrder.removeFirst();
            m_queuedVisualMetadataPaths.remove(path);
            continue;
        }
        if (!paths.isEmpty() && argumentBytes + pathBytes > maxArgumentBytes) {
            break;
        }
        m_queuedVisualMetadataOrder.removeFirst();
        m_queuedVisualMetadataPaths.remove(path);
        paths.append(path);
        argumentBytes += pathBytes;
        m_pendingVisualMetadataPaths.insert(path);
    }
    if (paths.isEmpty()) {
        return;
    }

    UtilityRequest request;
    request.operation = QStringLiteral("file-visual-metadata");
    request.arguments = paths;
    const BackendRequestId requestId = m_client->utility(request);
    m_visualMetadataRequests.insert(requestId, {m_generation, paths});
}

void NavigationController::clearSearchState()
{
    if (!m_searchActive && m_searchQuery.isEmpty() && m_searchRoot.isEmpty()) {
        m_searchVisible = false;
        return;
    }
    m_searchVisible = false;
    m_searchActive = false;
    m_searchQuery.clear();
    m_searchRoot.clear();
    emit searchStateChanged();
}

void NavigationController::syncActiveTab()
{
    if (m_activeTabIndex < 0 || m_activeTabIndex >= m_tabs.size()) {
        return;
    }
    Tab &tab = m_tabs[m_activeTabIndex];
    tab.path = m_currentPath;
    tab.history = m_history;
    tab.historyIndex = m_historyIndex;
}

void NavigationController::restoreTab(const Tab &tab)
{
    m_history = tab.history;
    m_historyIndex = tab.historyIndex;
    setCurrentPath(tab.path);
    emit historyChanged();
}

void NavigationController::syncPreviewGeneration()
{
    if (m_previewController != nullptr) {
        m_previewController->beginGeneration(
            m_generation,
            m_remoteDirectoryActive);
    }
}

void NavigationController::updateWatcher()
{
    if (m_remoteDirectoryActive
        || m_searchActive
        || m_currentPath.isEmpty()
        || m_currentPath == QStringLiteral("recent://")) {
        m_watcher->clear();
        return;
    }
    m_watcher->watchLocalDirectory(m_currentPath);
}

void NavigationController::updateRemoteState(const QVector<DirectoryEntry> &entries)
{
    bool remote = isRemotePath(m_currentPath);
    for (const DirectoryEntry &entry : entries) {
        if (entry.fileRemote) {
            remote = true;
            break;
        }
    }
    if (m_remoteDirectoryActive == remote) {
        updateWatcher();
        return;
    }
    m_remoteDirectoryActive = remote;
    emit remoteStateChanged();
    syncPreviewGeneration();
    updateWatcher();
}

bool NavigationController::isRemotePath(const QString &path)
{
    const QString cleanPath = [&path]() {
        QString result = path;
        while (result.size() > 1 && result.endsWith(QLatin1Char('/'))) {
            result.chop(1);
        }
        return result;
    }();

    if (cleanPath == QStringLiteral("recent://")
        || cleanPath == QStringLiteral("trash://")) {
        return false;
    }

    const auto hasPathPrefix = [&cleanPath](const QString &prefix) {
        QString cleanPrefix = prefix.trimmed();
        while (cleanPrefix.size() > 1 && cleanPrefix.endsWith(QLatin1Char('/'))) {
            cleanPrefix.chop(1);
        }
        if (cleanPrefix.isEmpty()) {
            return false;
        }
        return cleanPrefix == QStringLiteral("/")
            ? cleanPath.startsWith(QLatin1Char('/'))
            : cleanPath == cleanPrefix || cleanPath.startsWith(cleanPrefix + QLatin1Char('/'));
    };

    const QUrl url(cleanPath);
    if (!url.scheme().isEmpty() && url.scheme() != QStringLiteral("file")) {
        return true;
    }
    if (cleanPath.contains(QStringLiteral("/gvfs/"), Qt::CaseInsensitive)) {
        return true;
    }

    const QString runtimeDirectory = qEnvironmentVariable("XDG_RUNTIME_DIR");
    const QString networkRoot = QDir(
        runtimeDirectory.isEmpty()
            ? QStringLiteral("/run/user/%1").arg(qEnvironmentVariable("UID"))
            : runtimeDirectory)
        .filePath(QStringLiteral("gvfs"));
    if (hasPathPrefix(networkRoot)) {
        return true;
    }

    const QStringList remotePrefixes = qEnvironmentVariable(
        "ASTREA_EXPLORER_REMOTE_PREFIXES")
        .split(QLatin1Char(':'), Qt::SkipEmptyParts);
    for (const QString &prefix : remotePrefixes) {
        if (hasPathPrefix(prefix)) {
            return true;
        }
    }

    const QStringList components = cleanPath.split(QLatin1Char('/'), Qt::SkipEmptyParts);
    for (const QString &component : components) {
        if (component.compare(QStringLiteral("rclone"), Qt::CaseInsensitive) == 0
            || component.startsWith(QStringLiteral("rclone-"), Qt::CaseInsensitive)
            || component.startsWith(QStringLiteral("rclone_"), Qt::CaseInsensitive)) {
            return true;
        }
    }
    return false;
}

void NavigationController::setCurrentPath(const QString &path)
{
    if (m_currentPath == path) {
        return;
    }
    m_currentPath = path;
    emit currentPathChanged();
}

void NavigationController::setLoading(bool loading)
{
    if (m_loading == loading) {
        return;
    }
    m_loading = loading;
    emit loadingChanged();
}

void NavigationController::setLoadError(const QString &error)
{
    if (m_loadError == error) {
        return;
    }
    m_loadError = error;
    emit loadErrorChanged();
}

void NavigationController::handleListReady(
    BackendRequestId requestId,
    const QVector<DirectoryEntry> &entries)
{
    const auto pendingIt = m_pendingRequests.find(requestId);
    if (pendingIt == m_pendingRequests.end() || pendingIt->kind != RequestKind::List) {
        return;
    }
    const PendingRequest pending = pendingIt.value();
    m_pendingRequests.erase(pendingIt);
    if (requestId != m_activeRequest || pending.generation != m_generation
        || pending.path != m_currentPath || m_searchActive) {
        return;
    }

    m_activeRequest = 0;
    Astrea::Explorer::Native::Runtime::StartupTrace::markFirst(
        QStringLiteral("list.first_applied"),
        QStringLiteral("path=%1 entries=%2").arg(pending.path).arg(entries.size()));
    updateRemoteState(entries);
    QVector<DirectoryEntry> refreshed = entries;
    if (m_remoteDirectoryActive) {
        discardCachedDirectory(directoryCacheKey(pending.path));
    }
    const QString cacheKey = m_remoteDirectoryActive ? QString() : directoryCacheKey(pending.path);
    if (!cacheKey.isEmpty() && m_displayedDirectoryKey == cacheKey) {
        QHash<QString, DirectoryEntry> previous;
        for (const auto &entry : m_model->entries()) {
            if (!entry.filePreviewUrl.isEmpty()) {
                previous.insert(entry.filePath, entry);
            }
        }
        for (auto &entry : refreshed) {
            const auto old = previous.constFind(entry.filePath);
            const bool sourceUnchanged = old != previous.cend() && !entry.fileRemote
                && !entry.fileMetadataLimited && entry.fileIsDir == old->fileIsDir
                && entry.fileIsSymlink == old->fileIsSymlink
                && entry.fileSymlinkBroken == old->fileSymlinkBroken
                && entry.fileModified == old->fileModified && entry.fileSize == old->fileSize;
            const bool missingFreshPreview = entry.filePreviewUrl.isEmpty();
            const bool wouldDowngrade = sourceUnchanged && !missingFreshPreview
                && previewTierRank(old->filePreviewUrl, old->filePreviewTier)
                    > previewTierRank(entry.filePreviewUrl, entry.filePreviewTier)
                && hasLocalCachedPreview(old->filePreviewUrl);
            if (sourceUnchanged && (missingFreshPreview || wouldDowngrade)) {
                entry.filePreviewUrl = old->filePreviewUrl;
                entry.filePreviewTier = previewTier(old->filePreviewUrl, old->filePreviewTier);
            }
        }
    }
    m_displayedDirectoryKey = cacheKey;
    m_model->applyEntries(std::move(refreshed), pending.generation);
    Astrea::Explorer::Native::Runtime::StartupTrace::mark(
        QStringLiteral("nav.listing_applied"),
        QStringLiteral("gen=%1 entries=%2").arg(pending.generation).arg(m_model->count()));
    setLoading(false);
    setLoadError(QString());
    if (!m_initialContentReady) {
        // The listing already names every entry's icon, so the first screen is complete as soon as it is applied.
        // The first-screen metadata pass follows as a silent refinement (custom icons, emblems, access flags),
        // requested now rather than after the view's debounced scheduling.
        constexpr int firstScreenRows = 64;
        const int rows = qMin(m_model->count(), firstScreenRows);
        if (rows > 0) {
            requestFileVisualMetadata(0, rows - 1);
        }
        completeInitialContent(QStringLiteral("listing_icons"));
    }
}

bool NavigationController::initialContentReady() const
{
    return m_initialContentReady;
}

bool NavigationController::navigationNeedsCover(const QString &path) const
{
    if (path.isEmpty() || path == m_currentPath || path == QStringLiteral("recent://")) {
        return false;
    }
    const QString cacheKey = directoryCacheKey(path);
    if (cacheKey.isEmpty() || m_directoryCache.contains(cacheKey)) {
        return false;
    }
    return QDir(path).exists();
}

void NavigationController::setInitialContentReady(bool ready, const QString &reason)
{
    if (m_initialContentReady == ready) {
        return;
    }
    m_initialContentReady = ready;
    Astrea::Explorer::Native::Runtime::StartupTrace::mark(
        QStringLiteral("nav.content_ready_state"),
        QStringLiteral("ready=%1 reason=%2").arg(ready ? 1 : 0).arg(reason));
    emit initialContentReadyChanged();
}

void NavigationController::completeInitialContent(const QString &reason)
{
    setInitialContentReady(true, reason);
}

void NavigationController::handleSearchReady(
    BackendRequestId requestId,
    const QVector<DirectoryEntry> &entries)
{
    const auto pendingIt = m_pendingRequests.find(requestId);
    if (pendingIt == m_pendingRequests.end() || pendingIt->kind != RequestKind::Search) {
        return;
    }
    const PendingRequest pending = pendingIt.value();
    m_pendingRequests.erase(pendingIt);
    if (requestId != m_activeRequest || pending.generation != m_generation
        || !m_searchActive || pending.path != m_searchRoot) {
        return;
    }

    m_activeRequest = 0;
    updateRemoteState(entries);
    m_model->applyEntries(entries, pending.generation);
    setLoading(false);
    setLoadError(QString());
}

void NavigationController::handleRecentReady(
    BackendRequestId requestId,
    const QVector<DirectoryEntry> &entries)
{
    const auto pendingIt = m_pendingRequests.find(requestId);
    if (pendingIt == m_pendingRequests.end() || pendingIt->kind != RequestKind::Recent) {
        return;
    }
    const PendingRequest pending = pendingIt.value();
    m_pendingRequests.erase(pendingIt);
    if (requestId != m_activeRequest || pending.generation != m_generation
        || pending.path != m_currentPath || m_currentPath != QStringLiteral("recent://")) {
        return;
    }

    m_activeRequest = 0;
    updateRemoteState(entries);
    m_model->applyEntries(entries, pending.generation);
    setLoading(false);
    setLoadError(QString());
}

void NavigationController::handleRecentFailed(
    BackendRequestId requestId,
    const QString &message)
{
    const auto pendingIt = m_pendingRequests.find(requestId);
    if (pendingIt == m_pendingRequests.end() || pendingIt->kind != RequestKind::Recent) {
        return;
    }
    const PendingRequest pending = pendingIt.value();
    m_pendingRequests.erase(pendingIt);
    if (requestId != m_activeRequest || pending.generation != m_generation
        || pending.path != m_currentPath || m_currentPath != QStringLiteral("recent://")) {
        return;
    }

    m_activeRequest = 0;
    const QVector<DirectoryEntry> entries = m_recentController->currentEntries();
    updateRemoteState(entries);
    m_model->applyEntries(entries, pending.generation);
    setLoading(false);
    setLoadError(message);
    BackendError error;
    error.code = QStringLiteral("recent_load_failed");
    error.message = message;
    error.requestId = requestId;
    emit navigationFailed(error);
}

void NavigationController::handleRecentProjectionChanged()
{
    if (m_recentController == nullptr || m_currentPath != QStringLiteral("recent://")) {
        return;
    }
    const QVector<DirectoryEntry> entries = m_recentController->currentEntries();
    updateRemoteState(entries);
    m_model->applyEntries(entries, m_generation);
}

void NavigationController::handleBackendFailure(const BackendError &error)
{
    const auto visualIt = m_visualMetadataRequests.find(error.requestId);
    if (visualIt != m_visualMetadataRequests.end()) {
        const VisualMetadataRequest pending = visualIt.value();
        m_visualMetadataRequests.erase(visualIt);
        for (const QString &path : pending.paths) {
            m_pendingVisualMetadataPaths.remove(path);
        }
        if (pending.generation == m_generation && !m_queuedVisualMetadataPaths.isEmpty()) {
            m_visualMetadataTimer.start();
        }
        return;
    }

    const auto pendingIt = m_pendingRequests.find(error.requestId);
    if (pendingIt == m_pendingRequests.end()) {
        return;
    }
    const PendingRequest pending = pendingIt.value();
    m_pendingRequests.erase(pendingIt);
    if (error.requestId != m_activeRequest || pending.generation != m_generation) {
        return;
    }

    m_activeRequest = 0;
    if (pending.kind == RequestKind::List) {
        discardCachedDirectory(directoryCacheKey(pending.path));
    }
    m_displayedDirectoryKey.clear();
    m_model->applyEntries({}, pending.generation);
    setLoading(false);
    setLoadError(error.message);
    emit navigationFailed(error);
}

void NavigationController::handleUtilityReady(
    BackendRequestId requestId,
    const UtilityResult &result)
{
    const auto visualIt = m_visualMetadataRequests.find(requestId);
    if (visualIt == m_visualMetadataRequests.end()) {
        return;
    }
    const VisualMetadataRequest pending = visualIt.value();
    m_visualMetadataRequests.erase(visualIt);
    for (const QString &path : pending.paths) {
        m_pendingVisualMetadataPaths.remove(path);
    }

    if (pending.generation == m_generation && result.ok
        && result.operation == QStringLiteral("file-visual-metadata")) {
        const QJsonValue items = result.data.value(QStringLiteral("items"));
        if (items.isArray()) {
            m_model->updateMetadata(items.toArray().toVariantList(), pending.generation);
            Astrea::Explorer::Native::Runtime::StartupTrace::mark(
                QStringLiteral("nav.metadata_applied"),
                QStringLiteral("gen=%1 items=%2").arg(pending.generation).arg(items.toArray().size()));
            if (!items.toArray().isEmpty()) {
                Astrea::Explorer::Native::Runtime::StartupTrace::markFirst(
                    QStringLiteral("visual_metadata.first_applied"),
                    QStringLiteral("items=%1").arg(items.toArray().size()));
            }
        }
    }

    if (pending.generation == m_generation && !m_queuedVisualMetadataPaths.isEmpty()) {
        m_visualMetadataTimer.start();
    }
}

void NavigationController::handleDirectoryChanged(const QString &path)
{
    if (path != m_currentPath || m_searchActive || m_remoteDirectoryActive) {
        return;
    }
    refreshCurrentFolder();
}

} // namespace Astrea::Explorer::Native::Backend
