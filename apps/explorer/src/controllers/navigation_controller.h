#pragma once

#include <QHash>
#include <QSet>
#include <QTimer>
#include <QVariantList>
#include <QStringList>
#include <memory>
#include "directory_cache_core.h"
#include "navigation_core.h"

#include "backend/rust_backend_client.h"
#include "controllers/recent_controller.h"
#include "models/directory_model.h"
#include "services/directory_watch_service.h"

namespace Astrea::Explorer::Native::Backend {

class PreviewController;

class NavigationController final : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QString currentPath READ currentPath NOTIFY currentPathChanged)
    Q_PROPERTY(QStringList history READ history NOTIFY historyChanged)
    Q_PROPERTY(int historyIndex READ historyIndex NOTIFY historyChanged)
    Q_PROPERTY(QVariantList tabs READ tabs NOTIFY tabsChanged)
    Q_PROPERTY(int tabCount READ tabCount NOTIFY tabsChanged)
    Q_PROPERTY(int activeTabIndex READ activeTabIndex NOTIFY activeTabIndexChanged)
    Q_PROPERTY(bool loading READ loading NOTIFY loadingChanged)
    Q_PROPERTY(QString loadError READ loadError NOTIFY loadErrorChanged)
    Q_PROPERTY(bool searchActive READ searchActive NOTIFY searchStateChanged)
    Q_PROPERTY(bool searchVisible READ searchVisible NOTIFY searchStateChanged)
    Q_PROPERTY(QString searchQuery READ searchQuery NOTIFY searchStateChanged)
    Q_PROPERTY(bool remoteDirectoryActive READ remoteDirectoryActive NOTIFY remoteStateChanged)
    Q_PROPERTY(bool showHidden READ showHidden NOTIFY listingOptionsChanged)
    Q_PROPERTY(QString sortField READ sortField NOTIFY listingOptionsChanged)
    Q_PROPERTY(bool sortAscending READ sortAscending NOTIFY listingOptionsChanged)
    Q_PROPERTY(bool foldersFirst READ foldersFirst NOTIFY listingOptionsChanged)
    Q_PROPERTY(bool previews READ previews NOTIFY listingOptionsChanged)
    // True once the first listing is applied and its first-screen icon metadata has arrived (or none was
    // needed). Gates the window reveal so the first frame never shows bare, icon-less tiles.
    Q_PROPERTY(bool initialContentReady READ initialContentReady NOTIFY initialContentReadyChanged)

public:
    NavigationController(
        IRustBackendClient *client,
        DirectoryModel *model,
        DirectoryWatchService *watcher,
        QObject *parent = nullptr);

    QString currentPath() const;
    bool initialContentReady() const;
    // True when navigating to path would show an uncached local folder whose first screen must load,
    // so the QML side should keep the current pixels up until initialContentReady.
    bool navigationNeedsCover(const QString &path) const;
    QStringList history() const;
    int historyIndex() const;
    QVariantList tabs() const;
    QVariantList breadcrumbParts() const;
    int tabCount() const;
    int activeTabIndex() const;
    bool loading() const;
    QString loadError() const;
    bool searchActive() const;
    bool searchVisible() const;
    QString searchQuery() const;
    bool remoteDirectoryActive() const;
    bool showHidden() const;
    QString sortField() const;
    bool sortAscending() const;
    bool foldersFirst() const;
    bool previews() const;

    void setSearchQuery(const QString &query);
    void setShowHidden(bool showHidden);
    void setSortField(const QString &sortField);
    void setSortAscending(bool sortAscending);
    void setFoldersFirst(bool foldersFirst);
    void setPreviews(bool previews);
    void setRecentController(
        RecentController *controller,
        const RecentSourcePaths &sourcePaths = {});
    void setPreviewController(PreviewController *controller);

    Q_INVOKABLE BackendRequestId navigateTo(const QString &path);
    Q_INVOKABLE BackendRequestId submitSearch(
        const QString &root,
        const QString &query = QString());
    Q_INVOKABLE void startSearch();
    Q_INVOKABLE void hideSearch();
    Q_INVOKABLE void clearSearch();
    Q_INVOKABLE void goBack();
    Q_INVOKABLE void goForward();
    Q_INVOKABLE void createTab(const QString &initialPath = QString());
    Q_INVOKABLE void closeTab(int index);
    Q_INVOKABLE void switchTab(int index);
    Q_INVOKABLE void closeTabById(int tabId);
    Q_INVOKABLE void switchTabById(int tabId);
    Q_INVOKABLE int tabIndexById(int tabId) const;
    Q_INVOKABLE void moveTab(int fromIndex, int toIndex);
    Q_INVOKABLE BackendRequestId refreshCurrentFolder();
    Q_INVOKABLE bool replaceFileModel(const QVariantList &items);
    Q_INVOKABLE int updateFileModelMetadata(const QVariantList &items);
    Q_INVOKABLE void requestFileVisualMetadata(int firstIndex, int lastIndex);
    Q_INVOKABLE int removePathsFromFileModel(const QStringList &paths);

signals:
    void currentPathChanged();
    void historyChanged();
    void tabsChanged();
    void activeTabIndexChanged();
    void loadingChanged();
    void loadErrorChanged();
    void searchStateChanged();
    void remoteStateChanged();
    void listingOptionsChanged();
    void initialContentReadyChanged();
    void navigationFailed(const Astrea::Explorer::Native::Backend::BackendError &error);

private slots:
    void handleListReady(
        BackendRequestId requestId,
        const QVector<DirectoryEntry> &entries);
    void handleSearchReady(
        BackendRequestId requestId,
        const QVector<DirectoryEntry> &entries);
    void handleRecentReady(
        BackendRequestId requestId,
        const QVector<DirectoryEntry> &entries);
    void handleRecentFailed(BackendRequestId requestId, const QString &message);
    void handleRecentProjectionChanged();
    void handleBackendFailure(const BackendError &error);
    void handleUtilityReady(
        BackendRequestId requestId,
        const UtilityResult &result);
    void completeInitialContent(const QString &reason);
    void setInitialContentReady(bool ready, const QString &reason);
    void handleDirectoryChanged(const QString &path);

private:
    enum class RequestKind
    {
        List,
        Search,
        Recent,
    };

    struct PendingRequest
    {
        quint64 generation = 0;
        QString path;
        RequestKind kind = RequestKind::List;
    };

    struct VisualMetadataRequest
    {
        quint64 generation = 0;
        QStringList paths;
    };

    // refreshing: the folder on screen is re-listed in place, so its rows stay until the new listing arrives.
    BackendRequestId startList(QString path, bool refreshing = false);
    BackendRequestId startSearch(QString root, QString query);
    void cancelActiveRequest();
    void cancelVisualMetadata();
    void dispatchVisualMetadata();
    void clearSearchState();
    BackendRequestId applyNavigation(int operation, const QString &path = {}, int first = 0, int second = 0);
    void updateWatcher();
    void updateRemoteState(const QVector<DirectoryEntry> &entries);
    void syncPreviewGeneration();
    static bool isRemotePath(const QString &path);
    void setLoading(bool loading);
    void setLoadError(const QString &error);
    using ListingKey = std::unique_ptr<ExplorerListingKey, decltype(&explorer_listing_key_free)>;
    ListingKey directoryCacheKey(const QString &path) const;
    void rememberDisplayedDirectory();
    void discardCachedDirectory(const ListingKey &key);

    IRustBackendClient *m_client = nullptr;
    DirectoryModel *m_model = nullptr;
    DirectoryWatchService *m_watcher = nullptr;
    PreviewController *m_previewController = nullptr;
    QHash<BackendRequestId, PendingRequest> m_pendingRequests;
    QHash<BackendRequestId, VisualMetadataRequest> m_visualMetadataRequests;
    QSet<QString> m_pendingVisualMetadataPaths;
    QSet<QString> m_queuedVisualMetadataPaths;
    QStringList m_queuedVisualMetadataOrder;
    QTimer m_visualMetadataTimer;
    bool m_initialContentReady = false;
    BackendRequestId m_activeRequest = 0;
    quint64 m_generation = 0;
    std::unique_ptr<ExplorerListingCache, decltype(&explorer_listing_cache_free)> m_listingCache;
    QHash<uint8_t, QVector<DirectoryEntry>> m_cachedRows;
    // Read-only Qt projections of Rust navigation state, updated by applyNavigation.
    QString m_currentPath;
    QStringList m_history;
    int m_historyIndex = -1;
    QVariantList m_tabs;
    int m_activeTabIndex = 0;
    std::unique_ptr<ExplorerNavigation, decltype(&explorer_navigation_free)> m_navigation;
    quint64 m_navigationEpoch = 0;
    bool m_loading = false;
    QString m_loadError;
    bool m_searchActive = false;
    bool m_searchVisible = false;
    QString m_searchQuery;
    QString m_searchRoot;
    bool m_remoteDirectoryActive = false;
    bool m_showHidden = false;
    QString m_sortField {QStringLiteral("name")};
    bool m_sortAscending = true;
    bool m_foldersFirst = true;
    bool m_previews = true;
    RecentController *m_recentController = nullptr;
    RecentSourcePaths m_recentSourcePaths;
};

} // namespace Astrea::Explorer::Native::Backend
