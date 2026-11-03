#pragma once

#include <QDateTime>
#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QSet>
#include <QTimer>
#include <QUrl>
#include <QVector>

#include <optional>

#include "backend/rust_backend_client.h"
#include "models/directory_model.h"

namespace Astrea::Explorer::Native::Backend {

class PreviewController final : public QObject
{
    Q_OBJECT

public:
    explicit PreviewController(
        IRustBackendClient *client,
        DirectoryModel *model,
        QObject *parent = nullptr);

    QUrl previewUrl(const DirectoryEntry &entry, bool remoteDirectoryActive) const;
    void beginGeneration(quint64 generation, bool remoteDirectoryActive);
    void setEnabled(bool enabled);
    void requestVisibleRange(int firstIndex, int lastIndex, int physicalTarget);
    void requestSelectedPreview(const QString &filePath, int physicalTarget);
    bool applyPreview(
        const QString &filePath,
        const QUrl &previewUrl,
        quint64 generation);
    quint64 generation() const;
    bool hasPendingWork() const;
signals:
    void workRequested();

private slots:
    void dispatchQueued();
    void handleUtilityReady(
        BackendRequestId requestId,
        const UtilityResult &result);
    void handleBackendFailure(const BackendError &error);

private:
    struct Intent
    {
        QString path;
        int target = 128;
    };

    struct InFlightBatch
    {
        quint64 generation = 0;
        int target = 128;
        QVector<Intent> intents;
        bool selectedPriority = false;
    };

    struct AppliedPreview
    {
        QString sourceVersion;
        int target = 0;
        // The URL that was applied: a record only counts while the entry still shows it.
        QUrl url;
    };

    struct DeferredPreviewState
    {
        QString sourceVersion;
        QDateTime retryAfter;
        Intent intent;
        bool retryable = true;
        bool selectedPriority = false;
    };

    static bool isEligible(const DirectoryEntry &entry);
    static bool isDirectImagePath(const QString &path);
    static QString sourceVersion(const DirectoryEntry &entry);
    static int tierPixels(const QString &tier, int fallback);
    std::optional<int> inFlightTargetForPath(const QString &path) const;
    bool isSuppressed(const DirectoryEntry &entry, int target);
    void replaceViewportQueue(int firstIndex, int lastIndex, int target);
    void scheduleDispatch(int delayMs = 50);
    void armDeferredRetryTimer();
    void clearQueuedWork();
    void dispatchBatch();
    void finishRequest(BackendRequestId requestId);
    void handleDeferredRetry();
    void applyBatchItem(
        const InFlightBatch &request,
        const QJsonObject &item);

    IRustBackendClient *m_client = nullptr;
    DirectoryModel *m_model = nullptr;
    QTimer m_dispatchTimer;
    QTimer m_deferredRetryTimer;
    QHash<BackendRequestId, InFlightBatch> m_inFlight;
    QVector<Intent> m_viewportQueue;
    QSet<QString> m_viewportPaths;
    Intent m_selectedIntent;
    bool m_hasSelectedIntent = false;
    QString m_selectedPath;
    bool m_hasSelectedPath = false;
    QHash<QString, AppliedPreview> m_appliedPreviews;
    QHash<QString, QString> m_failedSources;
    QHash<QString, QString> m_unsupportedSources;
    QHash<QString, QString> m_unavailableSources;
    QHash<QString, DeferredPreviewState> m_deferredPreviews;
    bool m_hasVisibleRange = false;
    int m_lastVisibleFirst = 0;
    int m_lastVisibleLast = -1;
    int m_lastVisibleTarget = 128;
    quint64 m_generation = 0;
    bool m_remoteDirectoryActive = false;
    bool m_enabled = true;
};

} // namespace Astrea::Explorer::Native::Backend
