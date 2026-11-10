#pragma once
#include "backend/rust_backend_client.h"
#include "services/thumbnail_preparation_policy.h"
#include <QElapsedTimer>
#include <QFutureWatcher>
#include "thumbnail_work_core.h"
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
    std::unique_ptr<ThumbnailPreparationWork, decltype(&explorer_thumbnail_work_free)> m_work{
        explorer_thumbnail_work_new(), &explorer_thumbnail_work_free};
    std::unique_ptr<ThumbnailFolders, decltype(&explorer_thumbnail_folders_free)> m_folders{
        explorer_thumbnail_folders_new(), &explorer_thumbnail_folders_free};
    bool m_scanning = false;
};
} // namespace Astrea::Explorer::Native::Backend
