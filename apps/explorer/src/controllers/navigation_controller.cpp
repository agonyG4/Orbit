#include "controllers/navigation_controller.h"

#include "navigation_location_core.h"
#include "thumbnail_work_core.h"

#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QPointer>
#include <QScopeGuard>
#include <QStringDecoder>
#include <QUrl>
#include <QUrlQuery>
#include <QVariantMap>
#include <cstring>
#include <vector>

#include "controllers/preview_controller.h"
#include "runtime/startup_trace.h"

namespace Astrea::Explorer::Native::Backend
{

namespace
{

ExplorerCoreString coreString(const QByteArray &bytes)
{
    return {reinterpret_cast<const uint8_t *>(bytes.constData()), size_t(bytes.size())};
}
ExplorerDirectoryKey nativeString(const QString &value)
{
    return {value.utf16(), size_t(value.size())};
}
QString qtString(ExplorerDirectoryKey value)
{
    if (value.len == 0)
        return {};
    QString result(qsizetype(value.len), Qt::Uninitialized);
    std::memcpy(result.data(), value.data, value.len * sizeof(uint16_t));
    return result;
}
QString qtString(ExplorerCoreString value)
{
    if (value.len == 0)
        return {};
    QStringDecoder decoder(QStringDecoder::Utf8, QStringConverter::Flag::ConvertInitialBom);
    return decoder(
        QByteArrayView(reinterpret_cast<const char *>(value.data), qsizetype(value.len)));
}
QStringList qtStrings(ExplorerCoreStringList values)
{
    QStringList result;
    result.reserve(qsizetype(values.len));
    for (size_t index = 0; index < values.len; ++index)
        result.append(qtString(values.items[index]));
    return result;
}
extern "C" bool remoteListingRowIsRemote(const void *context, size_t index)
{
    const auto &entries = *static_cast<const QVector<DirectoryEntry> *>(context);
    return entries.at(qsizetype(index)).fileRemote;
}
void requireNavigation(int32_t status)
{
    if (status != EXPLORER_CORE_OK)
        qFatal("Explorer navigation core failed with status %d", status);
}

QString previewTier(const QUrl &url, const QString &fallback)
{
    const QString tier = QUrlQuery(url).queryItemValue(QStringLiteral("cacheTier"));
    return explorer_thumbnail_tier_recognized(coreString(tier.toUtf8())) ? tier : fallback;
}

std::vector<ExplorerThumbnailRefreshRow> previewRows(const QVector<DirectoryEntry> &rows)
{
    std::vector<ExplorerThumbnailRefreshRow> result;
    result.reserve(size_t(rows.size()));
    for (const auto &row : rows) {
        const bool hasModified = row.fileModified.isValid();
        result.push_back({nativeString(row.filePath),
            {row.fileSize, row.fileRemote, row.fileMetadataLimited, row.fileIsDir,
             row.fileIsSymlink, row.fileSymlinkBroken},
            hasModified ? row.fileModified.toMSecsSinceEpoch() : 0, hasModified,
            !row.filePreviewUrl.isEmpty()});
    }
    return result;
}

void retainPreviews(const QVector<DirectoryEntry> &previous, QVector<DirectoryEntry> &current)
{
    struct Rows {
        const QVector<DirectoryEntry> &previous;
        const QVector<DirectoryEntry> &current;
        QString localPath;
    } rows{previous, current, {}};
    const auto tier = [](void *context, bool previous, size_t index) {
        const auto &rows = *static_cast<const Rows *>(context);
        const auto &row = (previous ? rows.previous : rows.current).at(qsizetype(index));
        return explorer_thumbnail_tier(coreString(previewTier(row.filePreviewUrl, row.filePreviewTier).toUtf8()));
    };
    const auto cached = [](void *context, size_t index) {
        auto &rows = *static_cast<Rows *>(context);
        const auto &url = rows.previous.at(qsizetype(index)).filePreviewUrl;
        if (!url.isLocalFile())
            return ExplorerThumbnailCachePath{{}, false, false};
        rows.localPath = url.toLocalFile();
        const bool resource = rows.localPath.startsWith(QLatin1Char(':'))
            && QFileInfo(rows.localPath).isFile();
        return ExplorerThumbnailCachePath{nativeString(rows.localPath), true, resource};
    };
    const auto oldRows = previewRows(previous);
    const auto newRows = previewRows(current);
    std::vector<size_t> retained(newRows.size());
    explorer_thumbnail_refresh_plan(oldRows.data(), oldRows.size(), newRows.data(), newRows.size(),
                                    &rows, tier, cached, retained.data());
    for (size_t index = 0; index < retained.size(); ++index) {
        if (retained[index] == 0)
            continue;
        const auto &old = previous.at(qsizetype(retained[index] - 1));
        auto &row = current[qsizetype(index)];
        row.filePreviewUrl = old.filePreviewUrl;
        row.filePreviewTier = previewTier(old.filePreviewUrl, old.filePreviewTier);
    }
}

} // namespace

NavigationController::NavigationController(IRustBackendClient *client, DirectoryModel *model,
                                           DirectoryWatchService *watcher, QObject *parent)
    : QObject(parent), m_client(client), m_model(model), m_watcher(watcher),
      m_requests(explorer_nav_requests_new(), &explorer_nav_requests_free),
      m_presentation(explorer_nav_presentation_new(), &explorer_nav_presentation_free),
      m_listingCache(explorer_listing_cache_new(), &explorer_listing_cache_free),
      m_navigation(explorer_navigation_new(), &explorer_navigation_free)
{
    if (!m_navigation)
        qFatal("Could not initialize Explorer navigation core");
    Q_ASSERT(m_client != nullptr);
    Q_ASSERT(m_model != nullptr);
    Q_ASSERT(m_watcher != nullptr);

    qRegisterMetaType<BackendRequestId>();
    qRegisterMetaType<QVector<DirectoryEntry>>();
    qRegisterMetaType<BackendError>();
    qRegisterMetaType<UtilityResult>();

    m_visualMetadataTimer.setSingleShot(true);
    m_visualMetadataTimer.setInterval(50);
    connect(&m_visualMetadataTimer, &QTimer::timeout, this,
            &NavigationController::dispatchVisualMetadata);

    connect(m_client, &IRustBackendClient::listReady, this, &NavigationController::handleListReady,
            Qt::QueuedConnection);
    connect(m_client, &IRustBackendClient::searchReady, this,
            &NavigationController::handleSearchReady, Qt::QueuedConnection);
    connect(m_client, &IRustBackendClient::failed, this,
            &NavigationController::handleBackendFailure, Qt::QueuedConnection);
    connect(m_client, &IRustBackendClient::utilityReady, this,
            &NavigationController::handleUtilityReady, Qt::QueuedConnection);
    connect(m_watcher, &DirectoryWatchService::directoryChanged, this,
            &NavigationController::handleDirectoryChanged);
}

BackendRequestId NavigationController::applyNavigation(int operation, const QString &path,
                                                       int first, int second)
{
    const QByteArray encoded = path.toUtf8();
    ExplorerNavigationSnapshot *snapshot = nullptr;
    requireNavigation(explorer_navigation_apply(m_navigation.get(), operation, first, second,
                                                coreString(encoded), &snapshot));
    const auto release = qScopeGuard([snapshot] { explorer_navigation_snapshot_free(snapshot); });
    const auto state = explorer_navigation_view(snapshot);
    QVariantList tabs;
    tabs.reserve(qsizetype(state.tab_count));
    for (size_t index = 0; index < state.tab_count; ++index) {
        const auto &tab = state.tabs[index];
        tabs.append(QVariantMap{{QStringLiteral("id"), tab.id},
                                {QStringLiteral("path"), qtString(tab.path)},
                                {QStringLiteral("history"), qtStrings(tab.history)},
                                {QStringLiteral("historyIdx"), tab.history_index}});
    }
    // Rust is authoritative. Commit every Qt projection before notifying observers,
    // so even a reentrant slot sees a coherent active tab/history/path snapshot.
    m_currentPath = qtString(state.path);
    m_history = qtStrings(state.history);
    m_historyIndex = state.history_index;
    m_tabs = std::move(tabs);
    m_activeTabIndex = state.active_index;
    const QPointer<NavigationController> self(this);
    BackendRequestId request = 0;
    for (size_t index = 0; index < state.effect_count; ++index) {
        if (!self || explorer_navigation_epoch(m_navigation.get()) != state.epoch)
            return 0;
        switch (state.effects[index]) {
        case EXPLORER_NAV_CANCEL_REQUEST:
            cancelActiveRequest();
            break;
        case EXPLORER_NAV_CLEAR_SEARCH:
            clearSearchState();
            break;
        case EXPLORER_NAV_TABS_CHANGED:
            emit tabsChanged();
            break;
        case EXPLORER_NAV_ACTIVE_CHANGED:
            emit activeTabIndexChanged();
            break;
        case EXPLORER_NAV_HISTORY_CHANGED:
            emit historyChanged();
            break;
        case EXPLORER_NAV_PATH_CHANGED:
            emit currentPathChanged();
            break;
        case EXPLORER_NAV_LIST:
            request = startList(m_currentPath);
            break;
        default:
            qFatal("Invalid Explorer navigation effect");
        }
    }
    return self && explorer_navigation_epoch(m_navigation.get()) == state.epoch ? request : 0;
}

QString NavigationController::currentPath() const { return m_currentPath; }

QStringList NavigationController::history() const { return m_history; }

int NavigationController::historyIndex() const { return m_historyIndex; }

QVariantList NavigationController::tabs() const { return m_tabs; }

QVariantList NavigationController::breadcrumbParts() const
{
    const QUrl url(m_currentPath);
    const QString path = url.isLocalFile() ? url.toLocalFile() : m_currentPath;
    const bool opaque = !url.scheme().isEmpty() && url.scheme() != QStringLiteral("file");
    const std::unique_ptr<NavigationBreadcrumbs, decltype(&explorer_nav_breadcrumbs_free)> plan(
        explorer_nav_breadcrumbs_new(nativeString(path), opaque), &explorer_nav_breadcrumbs_free);
    if (!plan)
        return {};
    const auto count = explorer_nav_breadcrumbs_count(plan.get());
    QVariantList result;
    result.reserve(qsizetype(count));
    for (size_t index = 0; index < count; ++index) {
        const auto part = explorer_nav_breadcrumbs_part(plan.get(), index);
        result.append(QVariantMap{{QStringLiteral("label"), qtString(part.label)},
                                  {QStringLiteral("path"), qtString(part.path)}});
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
    return explorer_nav_loading(m_presentation.get());
}

QString NavigationController::loadError() const
{
    return qtString(explorer_nav_load_error(m_presentation.get()));
}

bool NavigationController::searchActive() const
{
    return explorer_nav_presentation_view(m_presentation.get()).active;
}

bool NavigationController::searchVisible() const
{
    return explorer_nav_presentation_view(m_presentation.get()).visible;
}

QString NavigationController::searchQuery() const
{
    return qtString(explorer_nav_presentation_view(m_presentation.get()).query);
}

bool NavigationController::remoteDirectoryActive() const
{
    return explorer_nav_remote_state(m_presentation.get());
}

bool NavigationController::showHidden() const
{
    return explorer_nav_listing_options(m_presentation.get()).show_hidden;
}

QString NavigationController::sortField() const
{
    return qtString(explorer_nav_listing_options(m_presentation.get()).sort_field);
}

bool NavigationController::sortAscending() const
{
    return explorer_nav_listing_options(m_presentation.get()).sort_ascending;
}

bool NavigationController::foldersFirst() const
{
    return explorer_nav_listing_options(m_presentation.get()).folders_first;
}

bool NavigationController::previews() const
{
    return explorer_nav_listing_options(m_presentation.get()).previews;
}

void NavigationController::setSearchQuery(const QString &query)
{
    applySearchState(EXPLORER_SEARCH_QUERY, {}, query);
}

void NavigationController::applyListingOption(uint8_t option, bool enabled, const QString &field)
{
    if (!explorer_nav_listing_option_set(m_presentation.get(), option, enabled, nativeString(field)))
        return;
    const QPointer<NavigationController> self(this);
    emit listingOptionsChanged();
    if (self)
        refreshCurrentFolder();
}

void NavigationController::setShowHidden(bool showHiddenValue)
{
    applyListingOption(EXPLORER_LISTING_SHOW_HIDDEN, showHiddenValue);
}

void NavigationController::setSortField(const QString &sortFieldValue)
{
    applyListingOption(EXPLORER_LISTING_SORT_FIELD, false, sortFieldValue);
}

void NavigationController::setSortAscending(bool sortAscendingValue)
{
    applyListingOption(EXPLORER_LISTING_SORT_ASCENDING, sortAscendingValue);
}

void NavigationController::setFoldersFirst(bool foldersFirstValue)
{
    applyListingOption(EXPLORER_LISTING_FOLDERS_FIRST, foldersFirstValue);
}

void NavigationController::setPreviews(bool previewsValue)
{
    const QPointer<NavigationController> self(this);
    if (m_previewController)
        m_previewController->setEnabled(previewsValue);
    if (self)
        applyListingOption(EXPLORER_LISTING_PREVIEWS, previewsValue);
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
    connect(m_recentController, &RecentController::projectionChanged, this,
            &NavigationController::handleRecentProjectionChanged);
}

void NavigationController::setPreviewController(PreviewController *controller)
{
    m_previewController = controller;
    if (m_previewController != nullptr) {
        m_previewController->beginGeneration(generation(), remoteDirectoryActive());
        m_previewController->setEnabled(previews());
    }
}

BackendRequestId NavigationController::navigateTo(const QString &path)
{
    return applyNavigation(EXPLORER_NAV_NAVIGATE, path);
}

BackendRequestId NavigationController::submitSearch(const QString &root, const QString &query)
{
    const auto plan = explorer_nav_search_plan(nativeString(m_currentPath), nativeString(root), nativeString(query));
    if (plan.action == EXPLORER_SEARCH_RELIST) {
        applyNavigation(EXPLORER_NAV_INVALIDATE_DISPATCH);
        const auto epoch = explorer_navigation_epoch(m_navigation.get());
        const QPointer<NavigationController> self(this);
        clearSearchState();
        if (!self || epoch != explorer_navigation_epoch(m_navigation.get()))
            return 0;
        emit searchStateChanged();
        if (!self || epoch != explorer_navigation_epoch(m_navigation.get()))
            return 0;
        return startList(m_currentPath);
    }

    if (plan.action != EXPLORER_SEARCH_DISPATCH)
        return 0;
    const QString effectiveRoot = qtString(plan.root);
    const QString trimmedQuery = qtString(plan.query);

    applyNavigation(EXPLORER_NAV_INVALIDATE_DISPATCH);
    const auto epoch = explorer_navigation_epoch(m_navigation.get());
    const QPointer<NavigationController> self(this);
    cancelActiveRequest();
    if (!self || epoch != explorer_navigation_epoch(m_navigation.get()))
        return 0;
    applySearchState(EXPLORER_SEARCH_BEGIN, effectiveRoot, trimmedQuery);
    if (!self || epoch != explorer_navigation_epoch(m_navigation.get()))
        return 0;
    return startSearch(effectiveRoot, trimmedQuery);
}

void NavigationController::startSearch()
{
    applySearchState(EXPLORER_SEARCH_OPEN);
}

void NavigationController::hideSearch()
{
    applySearchState(EXPLORER_SEARCH_HIDE);
}

void NavigationController::clearSearch() { hideSearch(); }

void NavigationController::goBack() { applyNavigation(EXPLORER_NAV_BACK); }
void NavigationController::goForward() { applyNavigation(EXPLORER_NAV_FORWARD); }
void NavigationController::createTab(const QString &path)
{
    applyNavigation(EXPLORER_NAV_CREATE_TAB, path);
}
void NavigationController::closeTab(int index)
{
    applyNavigation(EXPLORER_NAV_CLOSE_TAB, {}, index);
}
void NavigationController::switchTab(int index)
{
    applyNavigation(EXPLORER_NAV_SWITCH_TAB, {}, index);
}
void NavigationController::closeTabById(int id)
{
    applyNavigation(EXPLORER_NAV_CLOSE_BY_ID, {}, id);
}
void NavigationController::switchTabById(int id)
{
    applyNavigation(EXPLORER_NAV_SWITCH_BY_ID, {}, id);
}
void NavigationController::moveTab(int from, int to)
{
    applyNavigation(EXPLORER_NAV_MOVE_TAB, {}, from, to);
}
int NavigationController::tabIndexById(int id) const
{
    int32_t result = -1;
    requireNavigation(explorer_navigation_tab_index(m_navigation.get(), id, &result));
    return result;
}

BackendRequestId NavigationController::refreshCurrentFolder()
{
    return refresh({}, false);
}

BackendRequestId NavigationController::refresh(const QString &changed, bool fromWatcher)
{
    const auto plan = explorer_nav_refresh_plan(m_presentation.get(), nativeString(m_currentPath),
                                               nativeString(changed), fromWatcher, remoteDirectoryActive());
    if (plan.action == EXPLORER_REFRESH_IGNORE) {
        return 0;
    }
    applyNavigation(EXPLORER_NAV_INVALIDATE_DISPATCH);
    const auto epoch = explorer_navigation_epoch(m_navigation.get());
    const QPointer<NavigationController> self(this);
    cancelActiveRequest();
    if (!self || epoch != explorer_navigation_epoch(m_navigation.get()))
        return 0;
    // Cancelling a request can notify Qt clients. Resolve the dispatch again
    // before using any views of the presentation state.
    const auto dispatch = explorer_nav_refresh_plan(m_presentation.get(), nativeString(m_currentPath),
                                                   {}, false, remoteDirectoryActive());
    if (dispatch.action == EXPLORER_REFRESH_SEARCH)
        return startSearch(qtString(dispatch.path), qtString(dispatch.query));
    if (dispatch.action == EXPLORER_REFRESH_LIST)
        return startList(qtString(dispatch.path), true);
    return 0;
}

bool NavigationController::replaceFileModel(const QVariantList &items)
{
    return m_model->applyEntries(DirectoryModel::entriesFromVariantList(items), generation());
}

int NavigationController::updateFileModelMetadata(const QVariantList &items)
{
    return m_model->updateMetadata(items, generation());
}

void NavigationController::requestFileVisualMetadata(int firstIndex, int lastIndex)
{
    const auto range = explorer_nav_metadata_range(!m_currentPath.isEmpty(), remoteDirectoryActive(),
                                                   m_model->count(), firstIndex, lastIndex);
    if (range.first == range.end) {
        return;
    }

    explorer_nav_metadata_clear_queue(m_requests.get());
    for (int row = range.first; row < range.end; ++row) {
        const QModelIndex modelIndex = m_model->index(row, 0);
        if (!modelIndex.isValid()
            || !explorer_nav_metadata_eligible(
                m_model->data(modelIndex, DirectoryModel::FileRemoteRole).toBool(),
                m_model->data(modelIndex, DirectoryModel::FileMetadataLimitedRole).toBool(),
                m_model->data(modelIndex, DirectoryModel::FileUrlRole).toUrl().isLocalFile(),
                m_model->data(modelIndex, DirectoryModel::FileIconMetadataReadyRole).toBool())) {
            continue;
        }

        const QString path = m_model->data(modelIndex, DirectoryModel::FilePathRole).toString();
        explorer_nav_metadata_offer(m_requests.get(), nativeString(path), size_t(path.toUtf8().size()));
    }

    const auto delay = explorer_nav_metadata_delay(m_requests.get(), initialContentReady());
    if (delay == -1) {
        m_visualMetadataTimer.stop();
    } else if (delay >= 0) {
        m_visualMetadataTimer.start(delay);
    }
}

int NavigationController::removePathsFromFileModel(const QStringList &paths)
{
    return m_model->removePaths(paths, generation());
}

NavigationController::ListingKey NavigationController::directoryCacheKey(const QString &path) const
{
    const auto options = explorer_nav_listing_options(m_presentation.get());
    return ListingKey(explorer_listing_key_new(nativeString(path), options.sort_field,
                                               isRemotePath(path),
                                               options.show_hidden, options.sort_ascending,
                                               options.folders_first, options.previews),
                      &explorer_listing_key_free);
}

void NavigationController::discardCachedDirectory(const ListingKey &key)
{
    const auto slot = explorer_listing_discard(m_listingCache.get(), key.get());
    if (slot != 0)
        m_cachedRows.remove(slot);
}

void NavigationController::rememberDisplayedDirectory()
{
    const auto change = explorer_listing_remember(m_listingCache.get(), size_t(m_model->count()));
    for (unsigned mask = change.evicted, slot = 1; mask != 0; mask >>= 1, ++slot) {
        if (mask & 1)
            m_cachedRows.remove(uint8_t(slot));
    }
    if (change.slot != 0)
        m_cachedRows.insert(change.slot, m_model->entries());
}

BackendRequestId NavigationController::startList(QString path, bool refreshing)
{
    const auto epoch = explorer_navigation_epoch(m_navigation.get());
    const QPointer<NavigationController> self(this);
    const auto superseded = [&] {
        return !self || epoch != explorer_navigation_epoch(m_navigation.get());
    };
    // Refreshing the folder on screen keeps its rows until the new listing arrives; it never blanks
    // the view.
    const bool hadRows = m_model->count() > 0;
    const bool wasSearching = searchActive();
    rememberDisplayedDirectory();
    explorer_listing_set_displayed(m_listingCache.get(), nullptr);
    cancelVisualMetadata();
    if (superseded())
        return 0;
    const quint64 generation = explorer_nav_requests_begin(m_requests.get());
    const auto cacheKey = directoryCacheKey(path);
    const auto slot = explorer_listing_peek(m_listingCache.get(), cacheKey.get());
    const auto plan = explorer_nav_listing_plan(nativeString(path), slot != 0, refreshing,
                                                hadRows, wasSearching);
    const auto readiness = plan.readiness;
    const bool cached = readiness == EXPLORER_NAV_CACHED;
    // Keep a Qt snapshot across signals; a slot can be reused after eviction.
    QVector<DirectoryEntry> cachedRows;
    if (cached) {
        const auto rows = m_cachedRows.constFind(slot);
        if (rows == m_cachedRows.cend())
            qFatal("Explorer listing cache slot missing its Qt rows");
        cachedRows = *rows;
    }
    // Readiness is per navigation: a cold folder must earn its first screen again, a cached or
    // refreshed one already has its rows on screen.
    setInitialContentReady(readiness != EXPLORER_NAV_COLD,
                           readiness == EXPLORER_NAV_CACHED ? QStringLiteral("cached")
                         : readiness == EXPLORER_NAV_REFRESHING ? QStringLiteral("refresh")
                                                                : QStringLiteral("cold"));
    if (superseded())
        return 0;
    if (!cached) {
        setLoading(true);
        if (superseded())
            return 0;
    }
    setLoadError(QString());
    if (superseded())
        return 0;
    explorer_nav_remote_set(m_presentation.get(), isRemotePath(path));
    emit remoteStateChanged();
    if (superseded())
        return 0;
    syncPreviewGeneration();
    if (superseded())
        return 0;
    updateWatcher();
    if (superseded())
        return 0;

    if (plan.recent) {
        if (m_recentController == nullptr) {
            m_model->applyEntries({}, generation);
            if (superseded())
                return 0;
            setLoading(false);
            if (superseded())
                return 0;
            setLoadError(QStringLiteral("Recent controller unavailable"));
            return 0;
        }

        const QVector<DirectoryEntry> entries = m_recentController->currentEntries();
        updateRemoteState(entries);
        if (superseded())
            return 0;
        m_model->applyEntries(entries, generation);
        if (superseded())
            return 0;
        const BackendRequestId requestId = m_recentController->loadAsync();
        if (superseded()) {
            if (self)
                m_recentController->cancelLoad(requestId);
            return 0;
        }
        if (requestId == 0) {
            setLoading(false);
            if (superseded())
                return 0;
            setLoadError(QStringLiteral("Recent controller unavailable"));
            return 0;
        }
        return explorer_nav_requests_bind(m_requests.get(), requestId, generation,
                                          EXPLORER_NAV_REQUEST_RECENT, nativeString(path))
            ? requestId : 0;
    }

    Astrea::Explorer::Native::Runtime::StartupTrace::mark(
        QStringLiteral("nav.start"),
        QStringLiteral("gen=%1 cached=%2 path=%3").arg(generation).arg(cached ? 1 : 0).arg(path));
    if (cached) {
        explorer_listing_touch(m_listingCache.get(), cacheKey.get());
        explorer_listing_set_displayed(m_listingCache.get(), cacheKey.get());
        m_model->applyEntries(std::move(cachedRows), generation);
        if (superseded())
            return 0;
        setLoading(false);
        if (superseded())
            return 0;
        Astrea::Explorer::Native::Runtime::StartupTrace::mark(
            QStringLiteral("nav.cached_entries_applied"),
            QStringLiteral("gen=%1 entries=%2").arg(generation).arg(m_model->count()));
    } else if (readiness == EXPLORER_NAV_REFRESHING) {
        Astrea::Explorer::Native::Runtime::StartupTrace::mark(
            QStringLiteral("nav.refresh_keeps_rows"),
            QStringLiteral("gen=%1 rows=%2").arg(generation).arg(m_model->count()));
    } else {
        m_model->applyEntries({}, generation);
        if (superseded())
            return 0;
        Astrea::Explorer::Native::Runtime::StartupTrace::mark(
            QStringLiteral("nav.model_cleared"), QStringLiteral("gen=%1").arg(generation));
    }

    ListRequest request;
    request.path = path;
    const auto options = explorer_nav_listing_options(m_presentation.get());
    request.showHidden = options.show_hidden;
    request.sortField = qtString(options.sort_field);
    request.sortAscending = options.sort_ascending;
    request.foldersFirst = options.folders_first;
    request.previews = options.previews;
    const BackendRequestId requestId = m_client->list(request);
    if (superseded()) {
        if (self)
            m_client->cancel(requestId);
        return 0;
    }
    return explorer_nav_requests_bind(m_requests.get(), requestId, generation,
                                      EXPLORER_NAV_REQUEST_LIST, nativeString(path))
        ? requestId : 0;
}

BackendRequestId NavigationController::startSearch(QString root, QString query)
{
    const auto epoch = explorer_navigation_epoch(m_navigation.get());
    const QPointer<NavigationController> self(this);
    const auto superseded = [&] {
        return !self || epoch != explorer_navigation_epoch(m_navigation.get());
    };
    rememberDisplayedDirectory();
    explorer_listing_set_displayed(m_listingCache.get(), nullptr);
    cancelVisualMetadata();
    if (superseded())
        return 0;
    const quint64 generation = explorer_nav_requests_begin(m_requests.get());
    setLoading(true);
    if (superseded())
        return 0;
    setLoadError(QString());
    if (superseded())
        return 0;
    explorer_nav_remote_set(m_presentation.get(), isRemotePath(root));
    emit remoteStateChanged();
    if (superseded())
        return 0;
    syncPreviewGeneration();
    if (superseded())
        return 0;
    updateWatcher();
    if (superseded())
        return 0;
    m_model->applyEntries({}, generation);
    if (superseded())
        return 0;

    SearchRequest request;
    request.rootPath = root;
    request.query = query;
    const auto options = explorer_nav_listing_options(m_presentation.get());
    request.showHidden = options.show_hidden;
    request.sortField = qtString(options.sort_field);
    request.sortAscending = options.sort_ascending;
    request.foldersFirst = options.folders_first;
    request.previews = options.previews;
    const BackendRequestId requestId = m_client->search(request);
    if (superseded()) {
        if (self)
            m_client->cancel(requestId);
        return 0;
    }
    return explorer_nav_requests_bind(m_requests.get(), requestId, generation,
                                      EXPLORER_NAV_REQUEST_SEARCH, nativeString(root))
        ? requestId : 0;
}

quint64 NavigationController::generation() const
{
    return explorer_nav_requests_generation(m_requests.get());
}

NavigationController::PendingRequest NavigationController::completeRequest(BackendRequestId id, uint8_t kind)
{
    const auto search = explorer_nav_presentation_view(m_presentation.get());
    const auto context = kind == EXPLORER_NAV_REQUEST_SEARCH ? search.root : nativeString(m_currentPath);
    auto *request = explorer_nav_requests_complete(
        m_requests.get(), id, kind, context, search.active);
    if (!request)
        return {};
    const auto view = explorer_nav_content_view(request);
    const auto release = qScopeGuard([request] { explorer_nav_content_free(request); });
    return {view.generation, qtString(view.path), view.kind};
}

void NavigationController::cancelActiveRequest()
{
    auto *request = explorer_nav_requests_cancel(m_requests.get());
    if (!request)
        return;
    const auto view = explorer_nav_content_view(request);
    explorer_nav_content_free(request);
    if (view.kind == EXPLORER_NAV_REQUEST_RECENT && m_recentController)
        m_recentController->cancelLoad(view.id);
    else
        m_client->cancel(view.id);
}

void NavigationController::cancelVisualMetadata()
{
    m_visualMetadataTimer.stop();
    if (const auto id = explorer_nav_metadata_cancel(m_requests.get()); id != 0)
        m_client->cancel(id);
}

void NavigationController::dispatchVisualMetadata()
{
    auto *batch = explorer_nav_metadata_reserve(m_requests.get(), remoteDirectoryActive());
    if (!batch)
        return;
    const auto release = qScopeGuard([batch] { explorer_nav_metadata_free(batch); });
    UtilityRequest request;
    request.operation = QStringLiteral("file-visual-metadata");
    const size_t count = explorer_nav_metadata_count(batch);
    request.arguments.reserve(qsizetype(count));
    for (size_t i = 0; i < count; ++i)
        request.arguments.append(qtString(explorer_nav_metadata_path(batch, i)));
    const QPointer<NavigationController> self(this);
    const auto id = m_client->utility(request);
    if (!self)
        return;
    if (!explorer_nav_metadata_bind(m_requests.get(), explorer_nav_metadata_token(batch), id) && id != 0)
        m_client->cancel(id);
}

void NavigationController::clearSearchState()
{
    applySearchState(EXPLORER_SEARCH_CLEAR);
}

void NavigationController::applySearchState(uint8_t operation, const QString &root, const QString &query)
{
    const auto count = explorer_nav_search_apply(m_presentation.get(), operation,
                                                nativeString(root), nativeString(query));
    const QPointer<NavigationController> self(this);
    for (uint8_t i = 0; i < count && self; ++i)
        emit searchStateChanged();
}

void NavigationController::syncPreviewGeneration()
{
    if (m_previewController != nullptr) {
        m_previewController->beginGeneration(
            generation(),
            remoteDirectoryActive());
    }
}

void NavigationController::updateWatcher()
{
    if (explorer_location_should_watch(nativeString(m_currentPath), remoteDirectoryActive(), searchActive()))
        m_watcher->watchLocalDirectory(m_currentPath);
    else
        m_watcher->clear();
}

ExplorerRemoteListingPlan NavigationController::updateRemoteState(const QVector<DirectoryEntry> &entries)
{
    const auto plan = explorer_location_remote_listing_plan(
        isRemotePath(m_currentPath), remoteDirectoryActive(), size_t(entries.size()), &entries,
        &remoteListingRowIsRemote);
    if (!plan.changed) {
        updateWatcher();
        return plan;
    }
    explorer_nav_remote_set(m_presentation.get(), plan.remote);
    const auto activeGeneration = generation();
    const QPointer<NavigationController> self(this);
    emit remoteStateChanged();
    if (!self || generation() != activeGeneration)
        return plan;
    syncPreviewGeneration();
    if (self && generation() == activeGeneration)
        updateWatcher();
    return plan;
}

bool NavigationController::isRemotePath(const QString &path)
{
    const QString scheme = QUrl(path).scheme();
    const QString folded = path.toCaseFolded();
    return explorer_location_remote(nativeString(path), nativeString(folded),
                                    !scheme.isEmpty() && scheme != QStringLiteral("file"));
}

void NavigationController::setLoading(bool loading)
{
    if (!explorer_nav_set_loading(m_presentation.get(), loading))
        return;
    emit loadingChanged();
}

void NavigationController::setLoadError(const QString &error)
{
    if (!explorer_nav_set_load_error(m_presentation.get(), nativeString(error)))
        return;
    emit loadErrorChanged();
}

bool NavigationController::publishResultRows(const QVector<DirectoryEntry> &entries, quint64 expected)
{
    const QPointer<NavigationController> self(this);
    updateRemoteState(entries);
    if (!self || generation() != expected)
        return false;
    m_model->applyEntries(entries, expected);
    return self && generation() == expected;
}

bool NavigationController::finishResult(quint64 expected, const QString &error)
{
    const QPointer<NavigationController> self(this);
    setLoading(false);
    if (!self || generation() != expected)
        return false;
    setLoadError(error);
    return self && generation() == expected;
}

void NavigationController::handleListReady(
    BackendRequestId requestId,
    const QVector<DirectoryEntry> &entries)
{
    const auto pending = completeRequest(requestId, EXPLORER_NAV_REQUEST_LIST);
    if (pending.generation == 0)
        return;
    const QPointer<NavigationController> self(this);
    const auto current = [&] { return self && generation() == pending.generation; };
    Astrea::Explorer::Native::Runtime::StartupTrace::markFirst(
        QStringLiteral("list.first_applied"),
        QStringLiteral("path=%1 entries=%2").arg(pending.path).arg(entries.size()));
    const auto listingPlan = updateRemoteState(entries);
    if (!current())
        return;
    QVector<DirectoryEntry> refreshed = entries;
    if (listingPlan.discard_cache) {
        discardCachedDirectory(directoryCacheKey(pending.path));
    }
    const auto cacheKey = directoryCacheKey(pending.path);
    const auto *displayedKey = listingPlan.remote ? nullptr : cacheKey.get();
    if (explorer_listing_is_displayed(m_listingCache.get(), displayedKey)) {
        retainPreviews(m_model->entries(), refreshed);
    }
    explorer_listing_set_displayed(m_listingCache.get(), displayedKey);
    m_model->applyEntries(std::move(refreshed), pending.generation);
    if (!current())
        return;
    Astrea::Explorer::Native::Runtime::StartupTrace::mark(
        QStringLiteral("nav.listing_applied"),
        QStringLiteral("gen=%1 entries=%2").arg(pending.generation).arg(m_model->count()));
    if (!finishResult(pending.generation, {}))
        return;
    if (!initialContentReady()) {
        // The listing already names every entry's icon, so the first screen is complete as soon as it is applied.
        // The first-screen metadata pass follows as a silent refinement (custom icons, emblems, access flags),
        // requested now rather than after the view's debounced scheduling.
        const int rows = explorer_nav_first_screen_rows(false, m_model->count());
        if (rows > 0) {
            requestFileVisualMetadata(0, rows - 1);
        }
        if (current())
            completeInitialContent(QStringLiteral("listing_icons"));
    }
}

bool NavigationController::initialContentReady() const
{
    return explorer_nav_presentation_view(m_presentation.get()).ready;
}

bool NavigationController::navigationNeedsCover(const QString &path) const
{
    if (!explorer_nav_cover_candidate(path.isEmpty(), path == m_currentPath, true, false))
        return false;
    const auto cacheKey = directoryCacheKey(path);
    const bool cached = cacheKey && explorer_listing_peek(m_listingCache.get(), cacheKey.get()) != 0;
    if (!explorer_nav_cover_candidate(false, false, bool(cacheKey), cached))
        return false;
    const auto resourceExists = [](void *, ExplorerDirectoryKey value) {
        return QDir(qtString(value)).exists();
    };
    return explorer_nav_directory_exists(nativeString(path), resourceExists, nullptr);
}

void NavigationController::setInitialContentReady(bool ready, const QString &reason)
{
    if (!explorer_nav_set_ready(m_presentation.get(), ready))
        return;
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
    const auto pending = completeRequest(requestId, EXPLORER_NAV_REQUEST_SEARCH);
    if (pending.generation == 0)
        return;
    if (publishResultRows(entries, pending.generation))
        finishResult(pending.generation, {});
}

void NavigationController::handleRecentReady(
    BackendRequestId requestId,
    const QVector<DirectoryEntry> &entries)
{
    const auto pending = completeRequest(requestId, EXPLORER_NAV_REQUEST_RECENT);
    if (pending.generation == 0)
        return;
    if (publishResultRows(entries, pending.generation))
        finishResult(pending.generation, {});
}

void NavigationController::handleRecentFailed(
    BackendRequestId requestId,
    const QString &message)
{
    const auto pending = completeRequest(requestId, EXPLORER_NAV_REQUEST_RECENT);
    if (pending.generation == 0)
        return;
    const QVector<DirectoryEntry> entries = m_recentController->currentEntries();
    if (!publishResultRows(entries, pending.generation) || !finishResult(pending.generation, message))
        return;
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
    publishResultRows(entries, generation());
}

void NavigationController::handleBackendFailure(const BackendError &error)
{
    if (const auto visual = explorer_nav_metadata_complete(m_requests.get(), error.requestId, false, {});
        visual.generation != 0) {
        if (explorer_nav_metadata_resume(m_requests.get(), visual.generation))
            m_visualMetadataTimer.start();
        return;
    }

    const auto pending = completeRequest(error.requestId, EXPLORER_NAV_REQUEST_FAILURE);
    if (pending.generation == 0)
        return;
    if (pending.kind == EXPLORER_NAV_REQUEST_LIST) {
        discardCachedDirectory(directoryCacheKey(pending.path));
    }
    explorer_listing_set_displayed(m_listingCache.get(), nullptr);
    const QPointer<NavigationController> self(this);
    m_model->applyEntries({}, pending.generation);
    if (!self || generation() != pending.generation || !finishResult(pending.generation, error.message))
        return;
    emit navigationFailed(error);
}

void NavigationController::handleUtilityReady(
    BackendRequestId requestId,
    const UtilityResult &result)
{
    const auto completion = explorer_nav_metadata_complete(m_requests.get(), requestId, result.ok,
                                                           nativeString(result.operation));
    const auto visualGeneration = completion.generation;
    if (visualGeneration == 0)
        return;

    const QPointer<NavigationController> self(this);
    if (completion.apply) {
        const QJsonValue items = result.data.value(QStringLiteral("items"));
        if (items.isArray()) {
            m_model->updateMetadata(items.toArray().toVariantList(), visualGeneration);
            Astrea::Explorer::Native::Runtime::StartupTrace::mark(
                QStringLiteral("nav.metadata_applied"),
                QStringLiteral("gen=%1 items=%2").arg(visualGeneration).arg(items.toArray().size()));
            if (!items.toArray().isEmpty()) {
                Astrea::Explorer::Native::Runtime::StartupTrace::markFirst(
                    QStringLiteral("visual_metadata.first_applied"),
                    QStringLiteral("items=%1").arg(items.toArray().size()));
            }
        }
    }

    if (self && explorer_nav_metadata_resume(m_requests.get(), visualGeneration)) {
        m_visualMetadataTimer.start();
    }
}

void NavigationController::handleDirectoryChanged(const QString &path)
{
    refresh(path, true);
}

} // namespace Astrea::Explorer::Native::Backend
