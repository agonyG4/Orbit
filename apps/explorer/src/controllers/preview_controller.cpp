#include "thumbnail_work_core.h"
#include "controllers/preview_controller.h"
#include <QDateTime>
#include <QJsonArray>
#include <QStringDecoder>
#include <vector>

namespace Astrea::Explorer::Native::Backend
{
namespace
{
    ExplorerCoreString string(const QByteArray& value)
    {
        return { reinterpret_cast<const uint8_t*>(value.constData()), size_t(value.size()) };
    }
    QString string(ExplorerCoreString value)
    {
        QStringDecoder decoder(QStringDecoder::Utf8, QStringConverter::Flag::ConvertInitialBom);
        return decoder(
            QByteArrayView(reinterpret_cast<const char*>(value.data), qsizetype(value.len)));
    }
    struct EntryInput
    {
        QByteArray path, url, tier;
        ExplorerPreviewEntry value { };
        explicit EntryInput(const DirectoryEntry& entry)
            : path(entry.filePath.toUtf8())
            , url(entry.filePreviewUrl.toEncoded())
            , tier(entry.filePreviewTier.toUtf8())
        {
            value.modified
                = entry.fileModified.isValid() ? entry.fileModified.toSecsSinceEpoch() : 0;
            value.size = entry.fileSize;
            value.has_url = !entry.filePreviewUrl.isEmpty();
            value.remote = entry.fileRemote;
            value.directory = entry.fileIsDir;
            value.broken = entry.fileSymlinkBroken;
            value.limited = entry.fileMetadataLimited;
        }
        ExplorerPreviewEntry view() const
        {
            auto result = value;
            result.path = string(path);
            result.url = string(url);
            result.tier = string(tier);
            return result;
        }
    };
    struct EntriesInput
    {
        std::vector<EntryInput> owned;
        std::vector<ExplorerPreviewEntry> views;
        explicit EntriesInput(const QVector<DirectoryEntry>& entries)
        {
            owned.reserve(size_t(entries.size()));
            for (const auto& entry : entries)
                owned.emplace_back(entry);
            views.reserve(owned.size());
            for (const auto& entry : owned)
                views.push_back(entry.view());
        }
        void set(ExplorerPreviewInput& input) const
        {
            input.entries = views.data();
            input.entry_count = views.size();
        }
    };
    void timer(QTimer& timer, int delay)
    {
        if (delay == -1)
            timer.stop();
        else if (delay >= 0)
            timer.start(delay);
    }
}
PreviewController::PreviewController(
    IRustBackendClient* client, DirectoryModel* model, QObject* parent)
    : QObject(parent)
    , m_client(client)
    , m_model(model)
    , m_core(explorer_preview_new())
{
    Q_ASSERT(m_client);
    Q_ASSERT(m_model);
    if (!m_core)
        qFatal("Cannot create Explorer preview core");
    m_dispatchTimer.setSingleShot(true);
    m_deferredRetryTimer.setSingleShot(true);
    connect(&m_dispatchTimer, &QTimer::timeout, this, &PreviewController::dispatchQueued);
    connect(&m_deferredRetryTimer, &QTimer::timeout, this, &PreviewController::handleDeferredRetry);
    connect(m_client, &IRustBackendClient::utilityReady, this,
        &PreviewController::handleUtilityReady, Qt::QueuedConnection);
    connect(m_client, &IRustBackendClient::failed, this, &PreviewController::handleBackendFailure,
        Qt::QueuedConnection);
}
PreviewController::~PreviewController() { explorer_preview_free(m_core); }
PreviewController::Snapshot PreviewController::run(int operation, ExplorerPreviewInput input) const
{
    input.now = QDateTime::currentMSecsSinceEpoch();
    ExplorerPreviewSnapshot* snapshot = nullptr;
    const auto status = explorer_preview_apply(m_core, operation, &input, &snapshot);
    if (status != EXPLORER_CORE_OK)
        qFatal("Explorer preview core failed: %d", status);
    return Snapshot(snapshot, &explorer_preview_snapshot_free);
}
void PreviewController::applyTimers(const Snapshot& snapshot)
{
    const auto view = explorer_preview_view(snapshot.get());
    timer(m_dispatchTimer, view.dispatch_ms);
    timer(m_deferredRetryTimer, view.retry_ms);
}
QVector<DirectoryEntry> PreviewController::visibleEntries(int firstIndex, int lastIndex) const
{
    QVector<DirectoryEntry> entries;
    if (lastIndex < firstIndex)
        return entries;
    const auto paths = m_model->paths();
    const int first = qBound(0, firstIndex, paths.size());
    const int last = qBound(-1, lastIndex, paths.size() - 1);
    for (int index = first; index <= last; ++index)
    {
        DirectoryEntry entry;
        if (m_model->entryForPath(paths.at(index), &entry))
            entries.append(entry);
    }
    return entries;
}
QVector<DirectoryEntry> PreviewController::entriesForPaths(ExplorerCoreStringList paths) const
{
    QVector<DirectoryEntry> entries;
    for (size_t index = 0; index < paths.len; ++index)
    {
        DirectoryEntry entry;
        if (m_model->entryForPath(string(paths.items[index]), &entry))
            entries.append(entry);
    }
    return entries;
}
QUrl PreviewController::previewUrl(const DirectoryEntry& entry, bool remoteDirectoryActive) const
{
    if (!explorer_thumbnail_preview_allowed(remoteDirectoryActive || entry.fileRemote,
                                            entry.fileIsDir, entry.fileSymlinkBroken))
        return { };
    if (!entry.filePreviewUrl.isEmpty())
        return entry.filePreviewUrl;
    const auto path = entry.filePath.toLower().toUtf8();
    bool direct = false;
    const auto status = explorer_preview_direct_image(string(path), &direct);
    if (status != EXPLORER_CORE_OK)
        qFatal("Explorer preview extension check failed: %d", status);
    return direct ? (entry.fileUrl.isEmpty() ? QUrl::fromLocalFile(entry.filePath) : entry.fileUrl)
                  : QUrl();
}
void PreviewController::beginGeneration(quint64 generation, bool remoteDirectoryActive)
{
    emit workRequested();
    ExplorerPreviewInput input { };
    input.generation = generation;
    input.flag = remoteDirectoryActive;
    applyTimers(run(EXPLORER_PREVIEW_BEGIN, input));
}
void PreviewController::setEnabled(bool enabled)
{
    ExplorerPreviewInput input { };
    input.flag = enabled;
    applyTimers(run(EXPLORER_PREVIEW_ENABLE, input));
}
void PreviewController::requestVisibleRange(int firstIndex, int lastIndex, int physicalTarget)
{
    emit workRequested();
    const EntriesInput entries(visibleEntries(firstIndex, lastIndex));
    ExplorerPreviewInput input { };
    entries.set(input);
    input.first = firstIndex;
    input.last = lastIndex;
    input.target = physicalTarget;
    applyTimers(run(EXPLORER_PREVIEW_VISIBLE, input));
}
void PreviewController::requestSelectedPreview(const QString& filePath, int physicalTarget)
{
    emit workRequested();
    DirectoryEntry entry;
    QVector<DirectoryEntry> rows;
    if (m_model->entryForPath(filePath, &entry))
        rows.append(entry);
    const EntriesInput entries(rows);
    const auto path = filePath.toUtf8();
    ExplorerPreviewInput input { };
    entries.set(input);
    input.path = string(path);
    input.target = physicalTarget;
    applyTimers(run(EXPLORER_PREVIEW_SELECT, input));
}
bool PreviewController::applyPreview(
    const QString& filePath, const QUrl& url, quint64 generationToApply)
{
    const auto snapshot = run(EXPLORER_PREVIEW_STATE);
    const auto state = explorer_preview_view(snapshot.get());
    return !state.remote && state.generation == generationToApply && url.isValid()
        && m_model->updatePreview(filePath, url, generationToApply);
}
quint64 PreviewController::generation() const
{
    const auto snapshot = run(EXPLORER_PREVIEW_STATE);
    return explorer_preview_view(snapshot.get()).generation;
}
bool PreviewController::hasPendingWork() const
{
    const auto snapshot = run(EXPLORER_PREVIEW_STATE);
    return explorer_preview_view(snapshot.get()).pending;
}
void PreviewController::handleDeferredRetry()
{
    const auto context = run(EXPLORER_PREVIEW_CONTEXT);
    const auto view = explorer_preview_view(context.get());
    auto rows = visibleEntries(view.first, view.last);
    DirectoryEntry selected;
    if (m_model->entryForPath(string(view.selected_path), &selected))
        rows.append(selected);
    const EntriesInput entries(rows);
    ExplorerPreviewInput input { };
    entries.set(input);
    applyTimers(run(EXPLORER_PREVIEW_RETRY, input));
}
void PreviewController::dispatchQueued()
{
    const auto context = run(EXPLORER_PREVIEW_CONTEXT);
    const EntriesInput entries(entriesForPaths(explorer_preview_view(context.get()).paths));
    ExplorerPreviewInput input { };
    entries.set(input);
    const auto snapshot = run(EXPLORER_PREVIEW_DISPATCH, input);
    const auto batch = explorer_preview_view(snapshot.get());
    applyTimers(snapshot);
    if (!batch.has_batch)
        return;
    UtilityRequest request;
    request.operation = QStringLiteral("thumbnail-batch");
    request.arguments.append(QString::number(batch.target));
    for (size_t index = 0; index < batch.paths.len; ++index)
        request.arguments.append(string(batch.paths.items[index]));
    const auto requestId = m_client->utility(request);
    m_requests.insert(requestId, batch.ticket);
}
void PreviewController::handleUtilityReady(BackendRequestId requestId, const UtilityResult& result)
{
    const auto found = m_requests.find(requestId);
    if (found == m_requests.end())
        return;
    ExplorerPreviewInput input { };
    input.ticket = found.value();
    m_requests.erase(found);
    const auto batch = run(EXPLORER_PREVIEW_TAKE, input);
    if (explorer_preview_view(batch.get()).has_batch
        && result.operation == QStringLiteral("thumbnail-batch"))
    {
        const auto items = result.data.value(QStringLiteral("items")).toArray();
        for (const auto& value : items)
            if (value.isObject())
                applyBatchItem(batch, value.toObject());
    }
    applyTimers(run(EXPLORER_PREVIEW_RESUME));
}
void PreviewController::handleBackendFailure(const BackendError& error)
{
    const auto found = m_requests.find(error.requestId);
    if (found == m_requests.end())
        return;
    ExplorerPreviewInput input { };
    input.ticket = found.value();
    m_requests.erase(found);
    run(EXPLORER_PREVIEW_TAKE, input);
    applyTimers(run(EXPLORER_PREVIEW_RESUME));
}
void PreviewController::applyBatchItem(const Snapshot& batch, const QJsonObject& item)
{
    const auto filePath = item.value(QStringLiteral("filePath")).toString();
    DirectoryEntry entry;
    QVector<DirectoryEntry> rows;
    if (m_model->entryForPath(filePath, &entry))
        rows.append(entry);
    const EntriesInput entries(rows);
    const auto path = filePath.toUtf8();
    const auto version = item.value(QStringLiteral("sourceVersion")).toString().toUtf8();
    const auto status = item.value(QStringLiteral("status")).toString().toUtf8();
    const auto tier = item.value(QStringLiteral("cacheTier")).toString().toUtf8();
    const QUrl url(item.value(QStringLiteral("previewUrl")).toString());
    const auto urlKey = url.toEncoded();
    ExplorerPreviewInput input { };
    entries.set(input);
    input.snapshot = batch.get();
    input.path = string(path);
    input.version = string(version);
    input.status = string(status);
    input.url = string(urlKey);
    input.tier = string(tier);
    input.local_valid = url.isValid() && url.isLocalFile();
    input.retryable = item.value(QStringLiteral("retryable")).toBool(false);
    input.retry_after = item.value(QStringLiteral("retryAfterMs")).toInt();
    const auto update = run(EXPLORER_PREVIEW_ITEM, input);
    applyTimers(update);
    if (!explorer_preview_view(update.get()).has_update)
        return;
    const auto generationToApply = explorer_preview_view(batch.get()).generation;
    const bool applied = applyPreview(filePath, url, generationToApply);
    // updatePreview emits dataChanged: refresh the row and validate again in Rust.
    rows.clear();
    if (m_model->entryForPath(filePath, &entry))
        rows.append(entry);
    const EntriesInput current(rows);
    input = { };
    current.set(input);
    input.snapshot = update.get();
    input.flag = applied;
    applyTimers(run(EXPLORER_PREVIEW_ACK, input));
}
} // namespace Astrea::Explorer::Native::Backend
