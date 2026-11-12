#include "controllers/thumbnail_preparation_controller.h"
#include "controllers/preview_controller.h"
#include "backend/backend_protocol_bridge.h"
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QPointer>
#include <QStandardPaths>
#include <QStorageInfo>
#include <QtConcurrent/QtConcurrentRun>
#include <cstring>
#include <vector>

namespace Astrea::Explorer::Native::Backend
{
namespace
{
ExplorerCoreString bytes(const QByteArray &value)
{
    return {reinterpret_cast<const uint8_t *>(value.constData()), size_t(value.size())};
}

ExplorerDirectoryKey pathKey(const QString &path)
{
    return {path.utf16(), size_t(path.size())};
}

bool localFixedStorage(const QString &path)
{
    const auto encodedPath = path.toUtf8();
    const auto result = explorer_thumbnail_storage_probe(bytes(encodedPath));
    if (result != 2)
        return result == 1;
    const QStorageInfo storage(path);
    const auto filesystem = storage.fileSystemType();
    return explorer_thumbnail_storage_eligible(storage.isValid(), storage.isReady(),
                                               bytes(filesystem), bytes(encodedPath));
}

struct FolderFacts
{
    const QString &path;
    QFileInfo info;
    bool hasInfo = false;

    QFileInfo &fileInfo()
    {
        if (!hasInfo)
        {
            info.setFile(path);
            hasInfo = true;
        }
        return info;
    }
};

QString canonicalFolderPath(FolderFacts &facts)
{
    if (facts.path.startsWith(QLatin1Char(':')))
        return facts.fileInfo().canonicalFilePath();
    const std::unique_ptr<ExplorerBackendBuffer, decltype(&explorer_backend_buffer_free)> result(
        explorer_thumbnail_folder_canonical(pathKey(facts.path)), &explorer_backend_buffer_free);
    return result ? ProtocolBridge::string(explorer_backend_buffer_view(result.get())) : QString();
}

extern "C" bool folderFact(void *opaque, int32_t fact)
{
    auto &facts = *static_cast<FolderFacts *>(opaque);
    switch (fact)
    {
    case ExplorerThumbnailFolderDirectory:
        return facts.fileInfo().isDir();
    case ExplorerThumbnailFolderSymlink:
        return facts.fileInfo().isSymLink();
    case ExplorerThumbnailFolderStorage:
        return localFixedStorage(facts.path);
    default:
        return false;
    }
}
} // namespace
ThumbnailPreparationController::ThumbnailPreparationController(
    IRustBackendClient *client, PreviewController *foreground,
    Services::ThumbnailPreparationPolicy *policy, ThumbnailPreparationOptions options,
    QObject *parent)
    : QObject(parent), m_client(client), m_foreground(foreground), m_policy(policy),
      m_options(options)
{
    Q_ASSERT(m_client && m_policy);
    m_activity.start();
    m_timer.setSingleShot(true);
    connect(&m_timer, &QTimer::timeout, this, &ThumbnailPreparationController::tick);
    connect(&m_scan, &QFutureWatcher<ScanResult>::finished, this,
            &ThumbnailPreparationController::scanFinished);
    connect(
        m_client, &IRustBackendClient::utilityReady, this,
        [this](BackendRequestId id, const UtilityResult &) { finishRequest(id); },
        Qt::QueuedConnection);
    connect(
        m_client, &IRustBackendClient::failed, this, [this](const BackendError &error)
        { finishRequest(error.requestId); }, Qt::QueuedConnection);
    if (m_foreground)
    {
        connect(m_foreground, &PreviewController::workRequested, this,
                &ThumbnailPreparationController::noteActivity);
    }
    m_visitTimer.setSingleShot(true);
    connect(&m_visitTimer, &QTimer::timeout, this,
            [this]()
            {
                const auto path = explorer_thumbnail_folders_confirm(m_folders.get());
                if (path.len == 0)
                    return;
                QString confirmed(qsizetype(path.len), Qt::Uninitialized);
                std::memcpy(confirmed.data(), path.data, path.len * sizeof(uint16_t));
                if (m_policy->recordVisit(confirmed, QDateTime::currentDateTimeUtc().date()))
                {
                    m_policy->save();
                    emit policyChanged();
                }
            });
}
ThumbnailPreparationController::~ThumbnailPreparationController()
{
    if (m_cancelled)
    {
        m_cancelled->store(true);
    }
}
void ThumbnailPreparationController::schedule()
{
    const auto delay = explorer_thumbnail_work_delay(m_work.get(), m_options.batchDelayMs);
    if (delay > 0 && !m_timer.isActive())
    {
        m_timer.start(delay);
    }
}
void ThumbnailPreparationController::setEnabled(bool enabled)
{
    if (!explorer_thumbnail_work_set_enabled(m_work.get(), enabled))
    {
        return;
    }
    if (!enabled)
    {
        m_timer.stop();
        m_candidates.clear();
        if (m_cancelled)
        {
            m_cancelled->store(true);
        }
    }
    else
    {
        noteActivity();
        schedule();
    }
}
void ThumbnailPreparationController::setForegroundBusy(bool busy)
{
    if (!explorer_thumbnail_work_set_foreground_busy(m_work.get(), busy))
    {
        return;
    }
    noteActivity();
}
void ThumbnailPreparationController::noteActivity()
{
    m_activity.restart();
    const auto delay = explorer_thumbnail_work_delay(m_work.get(), m_options.idleMs);
    if (delay > 0)
    {
        m_timer.start(delay);
    }
}
void ThumbnailPreparationController::observeFolder(const QString &path, bool eligible)
{
    noteActivity();
    QString canonical;
    FolderFacts facts{path};
    if (explorer_thumbnail_folder_observation_eligible(eligible, pathKey(path), &facts, folderFact))
        canonical = canonicalFolderPath(facts);
    const auto delay = explorer_thumbnail_folders_observe(
        m_folders.get(), pathKey(canonical), m_options.visitDwellMs);
    if (delay == 0)
        m_visitTimer.stop();
    else if (delay > 0)
        m_visitTimer.start(delay);
}
bool ThumbnailPreparationController::setFolderMode(const QString &path, const QString &mode)
{
    using Mode = Services::ThumbnailPreparationPolicy::Mode;
    const auto modeBytes = mode.toUtf8();
    FolderFacts facts{path};
    const auto parsed = explorer_thumbnail_folder_mode_request(
        bytes(modeBytes), pathKey(path), &facts, folderFact);
    if (parsed < 0)
    {
        return false;
    }
    if (!m_policy->setMode(canonicalFolderPath(facts), Mode(parsed)))
    {
        return false;
    }
    if (m_cancelled)
    {
        m_cancelled->store(true);
    }
    m_candidates.clear();
    explorer_thumbnail_folders_reset_scans(m_folders.get());
    m_policy->save();
    emit policyChanged();
    noteActivity();
    return true;
}
QString ThumbnailPreparationController::folderMode(const QString &path) const
{
    return ProtocolBridge::string(explorer_thumbnail_folder_mode_label(int32_t(m_policy->mode(path))));
}
void ThumbnailPreparationController::tick()
{
    schedule();
    if (!explorer_thumbnail_work_ready(
            m_work.get(), m_foreground && m_foreground->hasPendingWork(), m_activity.elapsed(),
            m_options.idleMs))
    {
        return;
    }
    const auto today = QDateTime::currentDateTimeUtc().date();
    if (!m_candidates.isEmpty())
    {
        UtilityRequest request;
        request.operation = QStringLiteral("thumbnail-batch");
        request.arguments.append(QStringLiteral("256"));
        struct Context {
            ThumbnailPreparationController &controller;
            const QDate &today;
        } context {*this, today};
        const auto candidate = [](void *opaque, size_t index) -> size_t {
            const auto &input = *static_cast<Context *>(opaque);
            const auto &path = input.controller.m_candidates.at(qsizetype(index)).path;
            return input.controller.m_policy->shouldPrepare(path, input.today)
                ? size_t(path.toUtf8().size()) : 0;
        };
        std::vector<size_t> indices(explorer_thumbnail_limits().batch);
        const auto plan = explorer_thumbnail_batch(size_t(m_candidates.size()), candidate,
                                                  &context, indices.data());
        for (size_t index = 0; index < plan.count; ++index)
            request.arguments.append(m_candidates.at(qsizetype(indices[index])).path);
        m_candidates.remove(0, qsizetype(plan.consumed));
        if (request.arguments.size() > 1)
        {
            if (!explorer_thumbnail_work_start_request(m_work.get()))
                return;
            QPointer<ThumbnailPreparationController> guard(this);
            const auto id = m_client->utility(request);
            if (!guard)
                return;
            explorer_thumbnail_work_bind_request(m_work.get(), id);
        }
        return;
    }
    const auto roots = m_policy->preparedRoots(today);
    QList<ExplorerDirectoryKey> keys;
    keys.reserve(roots.size());
    for (const auto &root : roots)
        keys.append(pathKey(root));
    const auto scan = explorer_thumbnail_folders_schedule(
        m_folders.get(), keys.constData(), size_t(keys.size()),
        QDateTime::currentMSecsSinceEpoch(), m_options.rescanMs);
    if (scan.plan.index >= size_t(roots.size()))
    {
        m_timer.start(scan.plan.delay);
        return;
    }
    const QString chosen = roots.at(qsizetype(scan.plan.index));
    m_policy->save();
    m_cancelled = std::make_shared<std::atomic_bool>(false);
    const auto cancelled = m_cancelled;
    const auto policy = *m_policy;
    const int offset = scan.offset;
    if (!explorer_thumbnail_work_begin_scan(m_work.get()))
        return;
    m_scan.setFuture(QtConcurrent::run([chosen, policy, offset, cancelled]()
                                       { return scanRoot(chosen, policy, offset, cancelled); }));
}
void ThumbnailPreparationController::scanFinished()
{
    explorer_thumbnail_work_finish_scan(m_work.get());
    const auto result = m_scan.result();
    if (!explorer_thumbnail_work_accept_scan(m_work.get(), !m_cancelled || m_cancelled->load()))
    {
        schedule();
        return;
    }
    explorer_thumbnail_folders_scanned(
        m_folders.get(), pathKey(result.root), QDateTime::currentMSecsSinceEpoch(),
        m_options.rescanMs, result.nextOffset);
    m_candidates = result.files;
    schedule();
}
void ThumbnailPreparationController::finishRequest(BackendRequestId id)
{
    if (explorer_thumbnail_work_finish_request(m_work.get(), id))
        schedule();
}
ThumbnailPreparationController::ScanResult
ThumbnailPreparationController::scanRoot(const QString &root,
                                         Services::ThumbnailPreparationPolicy policy, int offset,
                                         const std::shared_ptr<std::atomic_bool> &cancelled)
{
    ScanResult result;
    result.root = root;
    const auto cache =
        QDir::cleanPath(QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation)) +
        QStringLiteral("/thumbnails");
    const auto preparedRoots = policy.preparedRoots(QDateTime::currentDateTimeUtc().date());
    const auto encodedRoot = root.toUtf8();
    const auto encodedCache = cache.toUtf8();
    const ProtocolBridge::Strings roots(preparedRoots);
    struct Context {
        Services::ThumbnailPreparationPolicy &policy;
        const std::shared_ptr<std::atomic_bool> &cancelled;
    } context{policy, cancelled};
    const auto local = [](void *, ExplorerCoreString path) {
        return localFixedStorage(ProtocolBridge::string(path));
    };
    const auto mode = [](void *opaque, ExplorerCoreString path) {
        const auto &ctx = *static_cast<Context *>(opaque);
        return uint8_t(ctx.policy.mode(ProtocolBridge::string(path)));
    };
    const auto isCancelled = [](void *opaque) {
        return static_cast<Context *>(opaque)->cancelled->load();
    };
    const std::unique_ptr<ExplorerScannedFiles, decltype(&explorer_thumbnail_scan_files_free)> scan(
        explorer_thumbnail_scan_files(bytes(encodedRoot), bytes(encodedCache), roots.view(),
            size_t(qMax(0, offset)), &context, local, mode, isCancelled),
        &explorer_thumbnail_scan_files_free);
    if (!scan) return result;
    size_t next = 0;
    const auto count = explorer_thumbnail_scan_files_count(scan.get(), &next);
    result.nextOffset = int(next);
    result.files.reserve(qsizetype(count));
    for (size_t index = 0; index < count; ++index) {
        int64_t modified = 0;
        const auto path = explorer_thumbnail_scan_files_item(scan.get(), index, &modified);
        result.files.append({ProtocolBridge::string(path), modified});
    }
    return result;
}
} // namespace Astrea::Explorer::Native::Backend
