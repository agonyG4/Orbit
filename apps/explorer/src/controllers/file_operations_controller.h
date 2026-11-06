#pragma once

#include <QVariantList>
#include <array>
#include <memory>
#include "file_operations_core.h"

#include "backend/backend_types.h"

namespace Astrea::Explorer::Native::Services {
class FileOperationService;
class ClipboardService;
} // namespace Astrea::Explorer::Native::Services

namespace Astrea::Explorer::Native::Backend {

class FileOperationsController final : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QStringList clipboardFiles READ clipboardFiles NOTIFY clipboardChanged)
    Q_PROPERTY(QString clipboardMode READ clipboardMode NOTIFY clipboardChanged)
    Q_PROPERTY(bool running READ running NOTIFY operationStateChanged)
    Q_PROPERTY(double operationProgress READ operationProgress NOTIFY operationStateChanged)
    Q_PROPERTY(int operationPercent READ operationPercent NOTIFY operationStateChanged)
    Q_PROPERTY(QString operationFileName READ operationFileName NOTIFY operationStateChanged)
    Q_PROPERTY(QString operationStatus READ operationStatus NOTIFY operationStateChanged)
    Q_PROPERTY(QString operationError READ operationError NOTIFY operationStateChanged)
    Q_PROPERTY(QString operationDestination READ operationDestination NOTIFY operationStateChanged)
    Q_PROPERTY(int operationDoneCount READ operationDoneCount NOTIFY operationStateChanged)
    Q_PROPERTY(int operationTotalCount READ operationTotalCount NOTIFY operationStateChanged)
    Q_PROPERTY(QString operationMode READ operationMode NOTIFY operationStateChanged)
    Q_PROPERTY(QString operationState READ operationState NOTIFY operationStateChanged)
    Q_PROPERTY(QVariantList operationItems READ operationItems NOTIFY operationStateChanged)
    Q_PROPERTY(bool pasteConflictVisible READ pasteConflictVisible NOTIFY pasteConflictChanged)
    Q_PROPERTY(QVariantList pasteConflictItems READ pasteConflictItems NOTIFY pasteConflictChanged)
    Q_PROPERTY(QString pendingPasteRename READ pendingPasteRename WRITE setPendingPasteRename NOTIFY
                   pasteConflictChanged)

  public:
    explicit FileOperationsController(Services::FileOperationService *service,
                                      Services::ClipboardService *clipboardService = nullptr,
                                      QObject *parent = nullptr);

    ~FileOperationsController() override;

    QStringList clipboardFiles() const;
    QString clipboardMode() const;
    bool running() const;
    double operationProgress() const;
    int operationPercent() const;
    QString operationFileName() const;
    QString operationStatus() const;
    QString operationError() const;
    QString operationDestination() const;
    int operationDoneCount() const;
    int operationTotalCount() const;
    QString operationMode() const;
    QString operationState() const;
    QVariantList operationItems() const;
    bool pasteConflictVisible() const;
    QVariantList pasteConflictItems() const;
    QString pendingPasteRename() const;
    BackendRequestId operationRequestId() const;

    Q_INVOKABLE void setSelection(const QStringList &paths);
    Q_INVOKABLE void copySelection();
    Q_INVOKABLE void cutSelection();
    Q_INVOKABLE BackendRequestId pasteFiles(
        const QString &destination, const QString &conflictPolicy = QStringLiteral("keep-both"));
    Q_INVOKABLE BackendRequestId
    transferFiles(const QStringList &sources, const QString &destination,
                  const QString &mode = QStringLiteral("copy"),
                  const QString &conflictPolicy = QStringLiteral("keep-both"));
    Q_INVOKABLE void cancelOperation();
    Q_INVOKABLE bool isCutPending(const QString &name) const;
    Q_INVOKABLE bool isCutPathPending(const QString &path) const;
    Q_INVOKABLE void resolvePasteConflict(const QString &conflictPolicy);
    Q_INVOKABLE void renamePasteConflict(const QString &name);
    Q_INVOKABLE void cancelPasteConflict();

    void setPendingPasteRename(const QString &name);

  signals:
    void clipboardChanged();
    void imagePasted(const QString &path);
    void operationStateChanged();
    void pasteConflictChanged();
    void operationFinished(const Astrea::Explorer::Native::Backend::FileOperationResult &result);

  private slots:
    void handleProgress(BackendRequestId requestId, const FileOperationProgress &progress);
    void handleFinished(BackendRequestId requestId, const FileOperationResult &result);
    void handleFailure(const BackendError &error);

  private:
    using Snapshot = std::shared_ptr<ExplorerFileOpsSnapshot>;
    BackendRequestId apply(int operation, ExplorerFileOpsInput input = {});
    QString text(int field) const;
    Services::FileOperationService *m_service = nullptr;
    Services::ClipboardService *m_clipboardService = nullptr;
    ExplorerFileOps *m_core = nullptr;
    Snapshot m_snapshot;
    ExplorerFileOpsView m_view{};
    std::array<QString, EXPLORER_FILES_TEXT_COUNT> m_text;
    QStringList m_clipboardFiles;
    QVariantList m_operationItems;
    QVariantList m_pasteConflictItems;
};

} // namespace Astrea::Explorer::Native::Backend
