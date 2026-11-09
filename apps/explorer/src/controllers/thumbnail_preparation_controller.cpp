#include "thumbnail_work_core.h"
#include "controllers/thumbnail_preparation_controller.h"
#include "controllers/preview_controller.h"
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QStandardPaths>
#include <QStorageInfo>
#include <QtConcurrent/QtConcurrentRun>
#include <cstring>
#include <vector>
#ifdef Q_OS_LINUX
#include <sys/stat.h>
#include <sys/sysmacros.h>
#endif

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
    const QStorageInfo storage(path);
    if (!storage.isValid() || !storage.isReady()
        || !explorer_thumbnail_supported(bytes(storage.fileSystemType()), true))
    {
        return false;
    }
#ifdef Q_OS_LINUX
    struct stat st{};
    if (::stat(QFile::encodeName(path).constData(), &st) != 0)
    {
        return false;
    }
    return explorer_thumbnail_fixed_device(major(st.st_dev), minor(st.st_dev));
#else
    return true;
#endif
}
bool supported(const QString &path)
{
    return explorer_thumbnail_supported(bytes(QFileInfo(path).suffix().toLower().toUtf8()), false);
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
                if (m_observedPath.isEmpty() || m_observedPath == m_confirmedPath)
                {
                    return;
                }
                m_confirmedPath = m_observedPath;
                if (m_policy->recordVisit(m_confirmedPath, QDateTime::currentDateTimeUtc().date()))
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
    if (m_enabled && !m_timer.isActive())
    {
        m_timer.start(qMax(10, m_options.batchDelayMs));
    }
}
void ThumbnailPreparationController::setEnabled(bool enabled)
{
    if (m_enabled == enabled)
    {
        return;
    }
    m_enabled = enabled;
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
    if (m_foregroundBusy == busy)
    {
        return;
    }
    m_foregroundBusy = busy;
    noteActivity();
}
void ThumbnailPreparationController::noteActivity()
{
    m_activity.restart();
    if (m_enabled)
    {
        m_timer.start(qMax(10, m_options.idleMs));
    }
}
void ThumbnailPreparationController::observeFolder(const QString &path, bool eligible)
{
    noteActivity();
    if (!eligible)
    {
        m_visitTimer.stop();
        m_observedPath.clear();
        return;
    }
    const QFileInfo info(path);
    if (!QDir::isAbsolutePath(path) || info.isSymLink() || !info.isDir() ||
        !localFixedStorage(path))
    {
        m_visitTimer.stop();
        m_observedPath.clear();
        return;
    }
    const auto canonical = info.canonicalFilePath();
    if (canonical == m_observedPath)
    {
        return;
    }
    m_observedPath = canonical;
    m_visitTimer.start(qMax(1, m_options.visitDwellMs));
}
bool ThumbnailPreparationController::setFolderMode(const QString &path, const QString &mode)
{
    using Mode = Services::ThumbnailPreparationPolicy::Mode;
    if (mode != "automatic" && mode != "always" && mode != "on-open")
    {
        return false;
    }
    const QFileInfo info(path);
    if (!info.isDir() || info.isSymLink() || !localFixedStorage(path))
    {
        return false;
    }
    const auto selected =
        mode == "always" ? Mode::Always : (mode == "on-open" ? Mode::OnOpen : Mode::Automatic);
    if (!m_policy->setMode(info.canonicalFilePath(), selected))
    {
        return false;
    }
    if (m_cancelled)
    {
        m_cancelled->store(true);
    }
    m_candidates.clear();
    m_nextScan.clear();
    m_scanOffsets.clear();
    m_policy->save();
    emit policyChanged();
    noteActivity();
    return true;
}
QString ThumbnailPreparationController::folderMode(const QString &path) const
{
    using Mode = Services::ThumbnailPreparationPolicy::Mode;
    switch (m_policy->mode(path))
    {
    case Mode::Always:
        return QStringLiteral("always");
    case Mode::OnOpen:
        return QStringLiteral("on-open");
    default:
        return QStringLiteral("automatic");
    }
}
void ThumbnailPreparationController::tick()
{
    if (!m_enabled)
    {
        return;
    }
    schedule();
    if (!explorer_thumbnail_background_ready(
            m_enabled, m_foregroundBusy, m_foreground && m_foreground->hasPendingWork(),
            m_activity.elapsed(), m_options.idleMs, m_request != 0, m_scanning))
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
            m_request = m_client->utility(request);
        }
        return;
    }
    const auto roots = m_policy->preparedRoots(today);
    const auto now = QDateTime::currentMSecsSinceEpoch();
    QList<int64_t> deadlines;
    deadlines.reserve(roots.size());
    for (const auto &root : roots)
        deadlines.append(m_nextScan.value(root, 0));
    const auto plan = explorer_thumbnail_schedule(deadlines.constData(), size_t(deadlines.size()),
                                                  now, m_options.rescanMs);
    const QString chosen = plan.index < size_t(roots.size()) ? roots.at(qsizetype(plan.index)) : QString();
    // Policy state may age out; keep scheduling without growing a tombstone map forever.
    for (auto it = m_nextScan.begin(); it != m_nextScan.end();)
    {
        if (!roots.contains(it.key()))
        {
            m_scanOffsets.remove(it.key());
            it = m_nextScan.erase(it);
        }
        else
        {
            ++it;
        }
    }
    if (chosen.isEmpty())
    {
        m_timer.start(plan.delay);
        return;
    }
    m_policy->save();
    m_cancelled = std::make_shared<std::atomic_bool>(false);
    const auto cancelled = m_cancelled;
    const auto policy = *m_policy;
    const int offset = m_scanOffsets.value(chosen, 0);
    m_scanning = true;
    m_scan.setFuture(QtConcurrent::run([chosen, policy, offset, cancelled]()
                                       { return scanRoot(chosen, policy, offset, cancelled); }));
}
void ThumbnailPreparationController::scanFinished()
{
    m_scanning = false;
    const auto result = m_scan.result();
    if (!explorer_thumbnail_scan_accept(m_enabled, !m_cancelled || m_cancelled->load()))
    {
        schedule();
        return;
    }
    m_nextScan.insert(result.root, explorer_thumbnail_scan_rescan_deadline(
                                      QDateTime::currentMSecsSinceEpoch(), m_options.rescanMs));
    m_scanOffsets.insert(result.root, result.nextOffset);
    m_candidates = result.files;
    schedule();
}
void ThumbnailPreparationController::finishRequest(BackendRequestId id)
{
    if (m_request != id || id == 0)
    {
        return;
    }
    m_request = 0;
    schedule();
}
ThumbnailPreparationController::ScanResult
ThumbnailPreparationController::scanRoot(const QString &root,
                                         Services::ThumbnailPreparationPolicy policy, int offset,
                                         const std::shared_ptr<std::atomic_bool> &cancelled)
{
    ScanResult result;
    result.root = root;
    const QFileInfo rootInfo(root);
    if (cancelled->load() || rootInfo.isSymLink() || !rootInfo.isDir() || !localFixedStorage(root))
    {
        return result;
    }
    const auto cache =
        QDir::cleanPath(QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation)) +
        QStringLiteral("/thumbnails");
    const auto preparedRoots = policy.preparedRoots(QDateTime::currentDateTimeUtc().date());
    QList<ExplorerDirectoryKey> roots;
    roots.reserve(preparedRoots.size());
    for (const auto &path : preparedRoots)
        roots.append(pathKey(path));
    const std::unique_ptr<ExplorerThumbnailScan, decltype(&explorer_thumbnail_scan_free)> scan(
        explorer_thumbnail_scan_new(pathKey(root), pathKey(cache), roots.constData(), size_t(roots.size())),
        &explorer_thumbnail_scan_free);
    if (!scan)
        return result;

    const auto prepared = [&policy, &scan](const QString &path) {
        return explorer_thumbnail_scan_prepared(scan.get(), pathKey(path), uint8_t(policy.mode(path)));
    };
    while (!cancelled->load())
    {
        const auto next = explorer_thumbnail_scan_next(scan.get());
        if (next.len == 0)
            break;
        QString directory(qsizetype(next.len), Qt::Uninitialized);
        std::memcpy(directory.data(), next.data, next.len * sizeof(uint16_t));
        if ((directory != root && !prepared(directory)) || !localFixedStorage(directory))
            continue;

        QDirIterator it(directory,
                        QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks);
        while (!cancelled->load() && it.hasNext() && explorer_thumbnail_scan_visit(scan.get()))
        {
            it.next();
            const auto info = it.fileInfo();
            const auto path = info.absoluteFilePath();
            const bool candidateFacts = info.isFile() && info.isReadable() && !info.isSymLink();
            const bool supportedCandidate = candidateFacts && supported(info.fileName());
            const bool preparedCandidate = supportedCandidate && prepared(path);
            const auto action = explorer_thumbnail_scan_entry(
                info.isDir(), info.isFile(), info.isReadable(), info.isSymLink(),
                supportedCandidate, preparedCandidate);
            if (action == ExplorerThumbnailScanTraverseDirectory)
                explorer_thumbnail_scan_push(scan.get(), pathKey(path));
            else if (action == ExplorerThumbnailScanQueueFile)
                result.files.append({path, info.lastModified().toMSecsSinceEpoch()});
        }
    }
    QList<ExplorerThumbnailCandidate> candidates;
    candidates.reserve(result.files.size());
    for (const auto &file : std::as_const(result.files))
        candidates.append({{file.path.utf16(), size_t(file.path.size())}, file.modified});
    QList<size_t> indices(candidates.size());
    const auto window = explorer_thumbnail_window(candidates.constData(), size_t(candidates.size()),
                                                  size_t(qMax(0, offset)), indices.data());
    result.nextOffset = int(window.next);
    QVector<Candidate> selected;
    selected.reserve(qsizetype(window.count));
    for (size_t i = 0; i < window.count; ++i)
        selected.append(std::move(result.files[qsizetype(indices[qsizetype(i)])]));
    result.files = std::move(selected);
    return result;
}
} // namespace Astrea::Explorer::Native::Backend
