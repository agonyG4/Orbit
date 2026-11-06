#include "controllers/file_operations_controller.h"

#include <QDir>
#include <QFileInfo>
#include <QStringDecoder>
#include <deque>
#include <vector>

#include "services/clipboard_service.h"
#include "services/file_operation_service.h"

namespace Astrea::Explorer::Native::Backend {
namespace {
ExplorerCoreString string(const QByteArray &bytes)
{
    return {reinterpret_cast<const uint8_t *>(bytes.constData()), size_t(bytes.size())};
}
QString string(ExplorerCoreString value)
{
    if (value.len == 0)
        return {};
    QStringDecoder decoder(QStringDecoder::Utf8, QStringConverter::Flag::ConvertInitialBom);
    return decoder(
        QByteArrayView(reinterpret_cast<const char *>(value.data), qsizetype(value.len)));
}
void require(int32_t status)
{
    if (status != EXPLORER_CORE_OK)
        qFatal("Explorer file operations core failed: %d", status);
}
QStringList strings(ExplorerCoreStringList input)
{
    QStringList result;
    for (size_t i = 0; i < input.len; ++i)
        result.append(string(input.items[i]));
    return result;
}
struct Input
{
    std::deque<QByteArray> bytes;
    std::deque<std::vector<ExplorerCoreString>> lists;
    std::vector<ExplorerFileProbe> probes;
    std::vector<ExplorerFileItem> items;
    ExplorerCoreString add(const QString &value)
    {
        bytes.push_back(value.toUtf8());
        return string(bytes.back());
    }
    ExplorerCoreStringList add(const QStringList &values)
    {
        lists.emplace_back();
        auto &list = lists.back();
        list.reserve(size_t(values.size()));
        for (const auto &value : values)
            list.push_back(add(value));
        return {list.data(), list.size()};
    }
    ExplorerFileResult result(const FileOperationResult &r)
    {
        items.reserve(size_t(r.items.size()));
        for (const auto &i : r.items)
            items.push_back({add(i.source), add(i.target), add(i.status), add(i.errorCode),
                             add(i.errorMessage)});
        return {r.requestId,         r.ok,         add(r.mode),  add(r.destination),
                r.doneCount,         r.totalCount, r.percent,    add(r.errorCode),
                add(r.errorMessage), add(r.state), items.data(), items.size()};
    }
};
FileOperationRequest backendRequest(const ExplorerFileRequest &r)
{
    FileOperationRequest result;
    result.sources = strings(r.sources);
    result.destination = string(r.destination);
    result.mode = string(r.mode);
    result.conflictPolicy = string(r.policy);
    result.rename = string(r.rename);
    result.progressMode = string(r.progress_mode);
    return result;
}
FileOperationResult completedResult(const ExplorerFileResult &r)
{
    FileOperationResult result;
    result.requestId = r.id;
    result.ok = r.ok;
    result.mode = string(r.mode);
    result.destination = string(r.destination);
    result.doneCount = r.done;
    result.totalCount = r.total;
    result.percent = r.percent;
    result.errorCode = string(r.code);
    result.errorMessage = string(r.error);
    result.state = string(r.state);
    for (size_t index = 0; index < r.item_count; ++index) {
        const auto &i = r.items[index];
        result.items.append({string(i.source), string(i.target), string(i.status), string(i.code),
                             string(i.error)});
    }
    return result;
}
QVariantList itemMaps(const ExplorerFileItem *items, size_t count)
{
    QVariantList result;
    for (size_t index = 0; index < count; ++index) {
        const auto &i = items[index];
        result.append(QVariantMap{{QStringLiteral("source"), string(i.source)},
                                  {QStringLiteral("target"), string(i.target)},
                                  {QStringLiteral("status"), string(i.status)},
                                  {QStringLiteral("errorCode"), string(i.code)},
                                  {QStringLiteral("errorMessage"), string(i.error)}});
    }
    return result;
}
} // namespace
FileOperationsController::FileOperationsController(Services::FileOperationService *service,
                                                   Services::ClipboardService *clipboardService,
                                                   QObject *parent)
    : QObject(parent), m_service(service), m_clipboardService(clipboardService),
      m_core(explorer_file_ops_new(clipboardService != nullptr))
{
    Q_ASSERT(m_service);
    if (!m_core)
        qFatal("Cannot create Explorer file operations core");
    apply(EXPLORER_FILES_READ);
    connect(m_service, &Services::FileOperationService::progress, this,
            &FileOperationsController::handleProgress);
    connect(m_service, &Services::FileOperationService::finished, this,
            &FileOperationsController::handleFinished);
    connect(m_service, &Services::FileOperationService::failed, this,
            &FileOperationsController::handleFailure);
}
FileOperationsController::~FileOperationsController()
{
    explorer_file_ops_free(m_core);
}
QString FileOperationsController::text(int field) const
{
    return m_text[size_t(field)];
}
BackendRequestId FileOperationsController::apply(int operation, ExplorerFileOpsInput input)
{
    ExplorerFileOpsSnapshot *raw = nullptr;
    require(explorer_file_ops_apply(m_core, operation, &input, &raw));
    const Snapshot snapshot(raw, &explorer_file_ops_snapshot_free);
    const auto view = explorer_file_ops_view(snapshot.get());
    const bool clipboardRowsChanged = view.clipboard.items != m_view.clipboard.items ||
                                  view.clipboard.len != m_view.clipboard.len;
    const bool conflictsChanged = view.conflicts.items != m_view.conflicts.items ||
                                  view.conflicts.len != m_view.conflicts.len;
    const bool itemsChanged = view.items != m_view.items || view.item_count != m_view.item_count;
    m_snapshot = snapshot;
    m_view = view;
    for (size_t field = 0; field < m_text.size(); ++field)
        m_text[field] = string(view.text[field]);
    if (clipboardRowsChanged)
        m_clipboardFiles = strings(view.clipboard);
    if (itemsChanged)
        m_operationItems = itemMaps(view.items, view.item_count);
    if (conflictsChanged) {
        m_pasteConflictItems.clear();
        for (const auto &path : strings(view.conflicts))
            m_pasteConflictItems.append(path);
    }
    BackendRequestId started = 0;
    for (size_t index = 0; index < view.effect_count; ++index) {
        const auto effect = view.effects[index];
        if (effect == EXPLORER_FILES_COMPLETE) {
            emit operationFinished(completedResult(view.completed));
            continue;
        }
        if (effect == EXPLORER_FILES_SYNC_CLIPBOARD || effect == EXPLORER_FILES_CLIPBOARD_CHANGED) {
            if (m_view.clipboard_revision != view.clipboard_revision)
                continue;
            if (effect == EXPLORER_FILES_CLIPBOARD_CHANGED)
                emit clipboardChanged();
            else if (m_clipboardService) {
                const auto paths = strings(view.clipboard);
                if (paths.isEmpty())
                    m_clipboardService->clear();
                else
                    m_clipboardService->publishFilePaths(paths);
            }
            continue;
        }
        if (m_view.epoch != view.epoch)
            continue;
        switch (effect) {
        case EXPLORER_FILES_STATE_CHANGED:
            emit operationStateChanged();
            break;
        case EXPLORER_FILES_CONFLICT_CHANGED:
            emit pasteConflictChanged();
            break;
        case EXPLORER_FILES_READ_CLIPBOARD: {
            Input owned;
            ExplorerFileOpsInput reply{};
            reply.epoch = view.epoch;
            reply.paths = owned.add(m_clipboardService->filePaths());
            started = apply(EXPLORER_FILES_CLIPBOARD_READ, reply);
            break;
        }
        case EXPLORER_FILES_PASTE_IMAGE: {
            QString error;
            const auto path =
                m_clipboardService->pasteImage(string(view.image_destination), &error);
            if (!path.isEmpty())
                emit imagePasted(path);
            break;
        }
        case EXPLORER_FILES_PROBE: {
            Input owned;
            ExplorerFileOpsInput reply{};
            reply.epoch = view.epoch;
            const QDir directory(string(view.request.destination));
            const bool exists = directory.exists();
            for (const auto &source : strings(view.request.sources)) {
                const auto name = QFileInfo(source).fileName();
                owned.probes.push_back(
                    {owned.add(name), exists && QFileInfo::exists(directory.filePath(name))});
            }
            reply.probes = owned.probes.data();
            reply.probe_count = owned.probes.size();
            started = apply(EXPLORER_FILES_PROBED, reply);
            break;
        }
        case EXPLORER_FILES_START: {
            started = m_service->start(backendRequest(view.request));
            ExplorerFileOpsInput bound{};
            bound.epoch = view.epoch;
            bound.id = started;
            apply(EXPLORER_FILES_BOUND, bound);
            break;
        }
        case EXPLORER_FILES_CANCEL_BACKEND:
            m_service->cancel(view.cancel_id);
            break;
        default:
            break;
        }
    }
    return started;
}
QStringList FileOperationsController::clipboardFiles() const
{
    return m_clipboardFiles;
}
QString FileOperationsController::clipboardMode() const
{
    return text(EXPLORER_FILES_CLIPBOARD_MODE);
}
bool FileOperationsController::running() const
{
    return m_view.running;
}
double FileOperationsController::operationProgress() const
{
    return m_view.progress;
}
int FileOperationsController::operationPercent() const
{
    return m_view.percent;
}
QString FileOperationsController::operationFileName() const
{
    return text(EXPLORER_FILES_FILENAME);
}
QString FileOperationsController::operationStatus() const
{
    return text(EXPLORER_FILES_STATUS);
}
QString FileOperationsController::operationError() const
{
    return text(EXPLORER_FILES_ERROR);
}
QString FileOperationsController::operationDestination() const
{
    return text(EXPLORER_FILES_DESTINATION);
}
int FileOperationsController::operationDoneCount() const
{
    return m_view.done;
}
int FileOperationsController::operationTotalCount() const
{
    return m_view.total;
}
QString FileOperationsController::operationMode() const
{
    return text(EXPLORER_FILES_MODE);
}
QString FileOperationsController::operationState() const
{
    return text(EXPLORER_FILES_STATE);
}
QVariantList FileOperationsController::operationItems() const
{
    return m_operationItems;
}
bool FileOperationsController::pasteConflictVisible() const
{
    return m_view.conflict_visible;
}
QVariantList FileOperationsController::pasteConflictItems() const
{
    return m_pasteConflictItems;
}
QString FileOperationsController::pendingPasteRename() const
{
    return text(EXPLORER_FILES_PENDING_RENAME);
}
BackendRequestId FileOperationsController::operationRequestId() const
{
    return m_view.request_id;
}
void FileOperationsController::setSelection(const QStringList &paths)
{
    Input owned;
    ExplorerFileOpsInput input{};
    input.paths = owned.add(paths);
    apply(EXPLORER_FILES_SELECTION, input);
}
void FileOperationsController::copySelection()
{
    apply(EXPLORER_FILES_COPY);
}
void FileOperationsController::cutSelection()
{
    apply(EXPLORER_FILES_CUT);
}
BackendRequestId FileOperationsController::pasteFiles(const QString &destination,
                                                      const QString &policy)
{
    Input owned;
    ExplorerFileOpsInput input{};
    input.destination = owned.add(destination);
    input.policy = owned.add(policy);
    return apply(EXPLORER_FILES_PASTE, input);
}
BackendRequestId FileOperationsController::transferFiles(const QStringList &sources,
                                                         const QString &destination,
                                                         const QString &mode, const QString &policy)
{
    Input owned;
    ExplorerFileOpsInput input{};
    input.paths = owned.add(sources);
    input.destination = owned.add(destination);
    input.mode = owned.add(mode);
    input.policy = owned.add(policy);
    return apply(EXPLORER_FILES_TRANSFER, input);
}
void FileOperationsController::cancelOperation()
{
    apply(EXPLORER_FILES_CANCEL);
}
bool FileOperationsController::isCutPending(const QString &name) const
{
    const auto bytes = name.toUtf8();
    bool result = false;
    require(explorer_file_ops_cut_query(m_core, string(bytes), true, &result));
    return result;
}
bool FileOperationsController::isCutPathPending(const QString &path) const
{
    const auto bytes = path.toUtf8();
    bool result = false;
    require(explorer_file_ops_cut_query(m_core, string(bytes), false, &result));
    return result;
}
void FileOperationsController::setPendingPasteRename(const QString &name)
{
    Input owned;
    ExplorerFileOpsInput input{};
    input.text = owned.add(name);
    apply(EXPLORER_FILES_RENAME, input);
}
void FileOperationsController::resolvePasteConflict(const QString &policy)
{
    Input owned;
    ExplorerFileOpsInput input{};
    input.text = owned.add(policy);
    apply(EXPLORER_FILES_RESOLVE, input);
}
void FileOperationsController::renamePasteConflict(const QString &name)
{
    setPendingPasteRename(name);
    resolvePasteConflict(QStringLiteral("rename"));
}
void FileOperationsController::cancelPasteConflict()
{
    apply(EXPLORER_FILES_CANCEL_CONFLICT);
}
void FileOperationsController::handleProgress(BackendRequestId id,
                                              const FileOperationProgress &progress)
{
    Input owned;
    ExplorerFileOpsInput input{};
    input.id = id;
    input.done = progress.doneCount;
    input.total = progress.totalCount;
    input.percent = progress.percent;
    input.text = owned.add(progress.fileName);
    apply(EXPLORER_FILES_PROGRESS, input);
}
void FileOperationsController::handleFinished(BackendRequestId id,
                                              const FileOperationResult &result)
{
    Input owned;
    ExplorerFileOpsInput input{};
    input.id = id;
    input.result = owned.result(result);
    apply(EXPLORER_FILES_FINISHED, input);
}
void FileOperationsController::handleFailure(const BackendError &error)
{
    Input owned;
    ExplorerFileOpsInput input{};
    input.id = error.requestId;
    input.text = owned.add(error.message);
    apply(EXPLORER_FILES_FAILED, input);
}
} // namespace Astrea::Explorer::Native::Backend
