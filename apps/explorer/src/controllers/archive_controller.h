#pragma once

#include <QObject>
#include <QVariantList>
#include <memory>
#include <array>
#include "archive_core.h"

#include "backend/backend_types.h"

namespace Astrea::Explorer::Native::Backend {

class NavigationController;
}

namespace Astrea::Explorer::Native::Services {

class ArchiveOperationService;
}

namespace Astrea::Explorer::Native::Backend {

class ArchiveController final : public QObject
{
    Q_OBJECT

  public:
    explicit ArchiveController(Services::ArchiveOperationService *service,
                               NavigationController *navigation, QObject *parent = nullptr);

    ~ArchiveController() override;

    bool running() const;
    double progress() const;
    int percent() const;
    QString fileName() const;
    QString status() const;
    QString error() const;
    QString destination() const;
    QString destinationResult() const;
    int doneCount() const;
    int totalCount() const;
    qint64 bytesDone() const;
    qint64 bytesTotal() const;
    QString phase() const;
    QString currentPath() const;
    QString currentName() const;
    QString remainingText() const;
    QString operationKind() const;
    QString workflowState() const;
    QVariantList capabilities() const;
    bool passwordPromptVisible() const;
    QString passwordError() const;
    bool conflictVisible() const;
    QString conflictDestination() const;
    QString conflictName() const;
    QString conflictPolicy() const;
    BackendRequestId request() const;
    int stateRevision() const;
    bool workflowOccupied() const;

    void refreshCapabilities();
    bool canExtractArchive(const QString &path) const;
    static QString canonicalArchiveStem(const QString &name);

    void startArchiveExtraction(const QString &path, const QString &folderName);
    void startArchiveExtractionHere(const QString &path, const QString &destination);
    void startArchiveExtractionTo(const QString &path, const QString &destination);
    void startArchiveExtractionAuto(const QString &path, const QString &destination);
    // Returns false when the request was not started; the reason is published on the workflow
    // state.
    bool startArchiveCreation(const QStringList &sources, const QString &archiveName,
                              const QString &format, const QString &profile);
    void submitArchivePassword(const QString &password);
    void cancelArchivePassword();
    void submitArchiveConflict(const QString &policy);
    void cancelArchiveConflict();
    void cancelArchiveOperation();

    // Compatibility wrapper for existing non-QML callers during migration.
    void startFolderCompression(const QString &path, const QString &format);

  signals:
    void stateChanged();
    void capabilitiesChanged();
    void operationFinished(Astrea::Explorer::Native::Backend::BackendRequestId requestId,
                           const QString &operation, bool ok, const QVariantMap &data,
                           const QString &error);
    // Emitted when a smart extraction published an item directly into the folder
    // that is currently displayed, so the view can select it once it is listed.
    void extractedPathReady(const QString &path);

  private slots:
    void handleProgress(BackendRequestId requestId, const ArchiveOperationProgress &progress);
    void handleFinished(BackendRequestId requestId, const ArchiveOperationResult &result);
    void handleFailure(const BackendError &error);

  private:
    using Snapshot = std::shared_ptr<ExplorerArchiveSnapshot>;
    bool apply(int operation, ExplorerArchiveInput input = {});
    QString text(int field) const;
    QString navigationPath() const;
    void extract(int operation, const QString &path, const QString &destination);
    Services::ArchiveOperationService *m_service = nullptr;
    NavigationController *m_navigation = nullptr;
    ExplorerArchive *m_core = nullptr;
    Snapshot m_snapshot;
    ExplorerArchiveView m_view{};
    std::array<QString, EXPLORER_ARCHIVE_TEXT_COUNT> m_text;
    QVariantList m_capabilityItems;
};

} // namespace Astrea::Explorer::Native::Backend
