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
#include <algorithm>
#ifdef Q_OS_LINUX
#include <sys/stat.h>
#include <sys/sysmacros.h>
#endif

namespace Astrea::Explorer::Native::Backend
{
namespace
{
bool under(const QString &path, const QString &root)
{
    return !root.isEmpty() && (path == root || path.startsWith(root + QLatin1Char('/')));
}
bool localFixedStorage(const QString &path)
{
    const QStorageInfo storage(path);
    static const QList<QByteArray> localTypes{"ext4", "ext3",  "ext2",     "btrfs", "xfs",
                                              "zfs",  "f2fs",  "bcachefs", "tmpfs", "overlay",
                                              "ntfs", "ntfs3", "vfat",     "exfat"};
    if (!storage.isValid() || !storage.isReady() || !localTypes.contains(storage.fileSystemType()))
    {
        return false;
    }
#ifdef Q_OS_LINUX
    struct stat st{};
    if (::stat(QFile::encodeName(path).constData(), &st) != 0)
    {
        return false;
    }
    QString device =
        QFileInfo(
            QStringLiteral("/sys/dev/block/%1:%2").arg(major(st.st_dev)).arg(minor(st.st_dev)))
            .canonicalFilePath();
    if (device.contains(QStringLiteral("/usb")))
    {
        return false;
    }
    for (int i = 0; i < 4 && device.startsWith(QStringLiteral("/sys/")); ++i)
    {
        QFile removable(device + QStringLiteral("/removable"));
        if (removable.open(QIODevice::ReadOnly) && removable.read(8).trimmed() == "1")
        {
            return false;
        }
        device = QFileInfo(device).path();
    }
#endif
    return true;
}
bool supported(const QString &path)
{
    static const QStringList suffixes =
        QStringLiteral("jpg jpeg png gif bmp webp svg avif heic heif tiff tif tga ico psd jxl exr "
                       "dds ppm pbm pgm pdf mp4 mkv avi mov webm flv wmv m4v ts 3gp ogv rm rmvb vob "
                       "divx f4v m2ts mts mpg mpeg asf m2v h264 h265 hevc")
            .split(QLatin1Char(' '));
    return suffixes.contains(QFileInfo(path).suffix().toLower());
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
    if (m_foregroundBusy || (m_foreground && m_foreground->hasPendingWork()) ||
        m_activity.elapsed() < m_options.idleMs || m_request != 0 || m_scanning)
    {
        return;
    }
    const auto today = QDateTime::currentDateTimeUtc().date();
    if (!m_candidates.isEmpty())
    {
        UtilityRequest request;
        request.operation = QStringLiteral("thumbnail-batch");
        request.arguments.append(QStringLiteral("256"));
        int bytes = 0;
        while (!m_candidates.isEmpty() && request.arguments.size() < 5)
        {
            const auto file = m_candidates.takeFirst();
            if (!m_policy->shouldPrepare(file.path, today))
            {
                continue;
            }
            const int cost = file.path.toUtf8().size() + 8;
            if (bytes + cost > 262144)
            {
                continue;
            }
            bytes += cost;
            request.arguments.append(file.path);
        }
        if (request.arguments.size() > 1)
        {
            m_request = m_client->utility(request);
        }
        return;
    }
    const auto roots = m_policy->preparedRoots(today);
    const auto now = QDateTime::currentMSecsSinceEpoch();
    QString chosen;
    for (const auto &root : roots)
    {
        if (m_nextScan.value(root, 0) <= now &&
            (chosen.isEmpty() || m_nextScan.value(root, 0) < m_nextScan.value(chosen, 0)))
        {
            chosen = root;
        }
    }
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
        qint64 delay = qMax(100, qMin(60000, m_options.rescanMs));
        for (auto it = m_nextScan.cbegin(); it != m_nextScan.cend(); ++it)
        {
            delay = qMin(delay, qMax<qint64>(10, it.value() - now));
        }
        m_timer.start(int(delay));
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
    if (!m_enabled || !m_cancelled || m_cancelled->load())
    {
        schedule();
        return;
    }
    m_nextScan.insert(result.root,
                      QDateTime::currentMSecsSinceEpoch() + qMax(100, m_options.rescanMs));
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
    if (under(root, cache))
    {
        return result;
    }
    struct Directory
    {
        QString path;
        int depth;
    };
    QVector<Directory> pending{{root, 0}};
    int visited = 0;
    const auto today = QDateTime::currentDateTimeUtc().date();
    const auto preparedRoots = policy.preparedRoots(today);
    const auto prepared = [&policy, &preparedRoots](const QString &path)
    {
        using Mode = Services::ThumbnailPreparationPolicy::Mode;
        if (policy.mode(path) == Mode::OnOpen)
        {
            return false;
        }
        if (policy.mode(path) == Mode::Always)
        {
            return true;
        }
        return std::any_of(preparedRoots.cbegin(), preparedRoots.cend(),
                           [&path](const QString &preparedRoot)
                           { return under(path, preparedRoot); });
    };
    while (!pending.isEmpty() && visited < 4096 && !cancelled->load())
    {
        const auto directory = pending.takeFirst();
        if (directory.path != root && !prepared(directory.path))
        {
            continue;
        }
        if (!localFixedStorage(directory.path))
        {
            continue;
        }
        QDirIterator it(directory.path,
                        QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks);
        while (it.hasNext() && visited++ < 4096 && !cancelled->load())
        {
            it.next();
            const auto info = it.fileInfo();
            if (info.isSymLink() || under(info.absoluteFilePath(), cache))
            {
                continue;
            }
            if (info.isDir())
            {
                if (directory.depth < 4 && pending.size() < 256)
                {
                    pending.append({info.absoluteFilePath(), directory.depth + 1});
                }
            }
            else if (info.isFile() && info.isReadable() && supported(info.fileName()) &&
                     prepared(info.absoluteFilePath()))
            {
                result.files.append(
                    {info.absoluteFilePath(), info.lastModified().toMSecsSinceEpoch()});
            }
        }
    }
    std::sort(result.files.begin(), result.files.end(), [](const Candidate &a, const Candidate &b)
              { return a.modified == b.modified ? a.path < b.path : a.modified > b.modified; });
    if (result.files.size() > 512)
    {
        const int start = qBound(0, offset, int(result.files.size()) - 1);
        result.nextOffset = (start + 512) % result.files.size();
        QVector<Candidate> window;
        window.reserve(512);
        for (int i = 0; i < 512; ++i)
        {
            window.append(result.files.at((start + i) % result.files.size()));
        }
        result.files = std::move(window);
    }
    return result;
}
} // namespace Astrea::Explorer::Native::Backend
