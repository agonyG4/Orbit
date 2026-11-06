#pragma once

#include "backend/rust_backend_client.h"
#include "models/directory_model.h"
#include "preview_core.h"
#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QTimer>
#include <QUrl>
#include <memory>

namespace Astrea::Explorer::Native::Backend
{
class PreviewController final : public QObject
{
    Q_OBJECT
public:
    explicit PreviewController(
        IRustBackendClient* client, DirectoryModel* model, QObject* parent = nullptr);
    ~PreviewController() override;
    QUrl previewUrl(const DirectoryEntry& entry, bool remoteDirectoryActive) const;
    void beginGeneration(quint64 generation, bool remoteDirectoryActive);
    void setEnabled(bool enabled);
    void requestVisibleRange(int firstIndex, int lastIndex, int physicalTarget);
    void requestSelectedPreview(const QString& filePath, int physicalTarget);
    bool applyPreview(const QString& filePath, const QUrl& previewUrl, quint64 generation);
    quint64 generation() const;
    bool hasPendingWork() const;
signals:
    void workRequested();
private slots:
    void dispatchQueued();
    void handleUtilityReady(BackendRequestId requestId, const UtilityResult& result);
    void handleBackendFailure(const BackendError& error);

private:
    using Snapshot = std::shared_ptr<ExplorerPreviewSnapshot>;
    Snapshot run(int operation, ExplorerPreviewInput input = { }) const;
    void applyTimers(const Snapshot& snapshot);
    QVector<DirectoryEntry> visibleEntries(int first, int last) const;
    QVector<DirectoryEntry> entriesForPaths(ExplorerCoreStringList paths) const;
    void handleDeferredRetry();
    void applyBatchItem(const Snapshot& batch, const QJsonObject& item);
    IRustBackendClient* m_client = nullptr;
    DirectoryModel* m_model = nullptr;
    QTimer m_dispatchTimer;
    QTimer m_deferredRetryTimer;
    ExplorerPreview* m_core = nullptr;
    // Transport IDs are Qt/backend plumbing; scheduling state and batches live in Rust.
    QHash<BackendRequestId, quint64> m_requests;
};
} // namespace Astrea::Explorer::Native::Backend
