#pragma once
#include "backend/rust_backend_client.h"
#include "services/thumbnail_preparation_policy.h"
#include <QElapsedTimer>
#include <QFutureWatcher>
#include <QHash>
#include <QObject>
#include <QString>
#include <QTimer>
#include <atomic>
#include <memory>
namespace Astrea::Explorer::Native::Backend
{
class PreviewController;
struct ThumbnailPreparationOptions
{
    int idleMs = 5000;
    int batchDelayMs = 500;
    int rescanMs = 600000;
    int visitDwellMs = 2000;
};
class ThumbnailPreparationController final : public QObject
{
    Q_OBJECT
  public:
    ThumbnailPreparationController(IRustBackendClient *, PreviewController *,
                                   Services::ThumbnailPreparationPolicy *,
                                   ThumbnailPreparationOptions = {}, QObject *parent = nullptr);
    ~ThumbnailPreparationController() override;
    void setEnabled(bool);
    void setForegroundBusy(bool);
    void noteActivity();
    void observeFolder(const QString &, bool eligible);
    bool setFolderMode(const QString &, const QString &mode);
    QString folderMode(const QString &) const;
  signals:
    void policyChanged();

  private:
    struct Candidate
    {
        QString path;
        qint64 modified = 0;
    };
    struct ScanResult
    {
        QString root;
        QVector<Candidate> files;
        int nextOffset = 0;
    };
    static ScanResult scanRoot(const QString &, Services::ThumbnailPreparationPolicy, int offset,
                               const std::shared_ptr<std::atomic_bool> &);
    void tick();
    void scanFinished();
    void finishRequest(BackendRequestId);
    void schedule();
    IRustBackendClient *m_client;
    PreviewController *m_foreground;
    Services::ThumbnailPreparationPolicy *m_policy;
    ThumbnailPreparationOptions m_options;
    QTimer m_timer;
    QTimer m_visitTimer;
    QElapsedTimer m_activity;
    QFutureWatcher<ScanResult> m_scan;
    std::shared_ptr<std::atomic_bool> m_cancelled;
    QVector<Candidate> m_candidates;
    QHash<QString, qint64> m_nextScan;
    QHash<QString, int> m_scanOffsets;
    QString m_observedPath;
    QString m_confirmedPath;
    BackendRequestId m_request = 0;
    bool m_scanning = false;
    bool m_enabled = false;
    bool m_foregroundBusy = false;
};
} // namespace Astrea::Explorer::Native::Backend
