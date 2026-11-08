#include "services/recent_store.h"

#include <QDir>
#include <QFileInfo>
#include <QPointer>
#include <QSaveFile>
#include <QScopeGuard>
#include <QStringDecoder>
#include <QThread>
#include <QThreadPool>
#include <QUrl>

#include <utility>
#include <vector>

namespace Astrea::Explorer::Native::Backend {
namespace {
ExplorerCoreString coreString(const QByteArray &bytes) {
    return {reinterpret_cast<const uint8_t *>(bytes.constData()), size_t(bytes.size())};
}
QString qtString(ExplorerCoreString value) {
    if (value.len == 0)
        return {};
    QStringDecoder decoder(QStringDecoder::Utf8, QStringConverter::Flag::ConvertInitialBom);
    return decoder(
        QByteArrayView(reinterpret_cast<const char *>(value.data), qsizetype(value.len)));
}
void requireSuccess(int32_t status) {
    if (status != EXPLORER_CORE_OK)
        qFatal("Explorer recent core failed with status %d", status);
}
ExplorerRecentTransition transition(ExplorerRecentState *state, int event, quint64 id = 0) {
    ExplorerRecentTransition result{};
    requireSuccess(explorer_recent_transition(state, event, id, &result));
    return result;
}

struct QtRecentPlatform {
    const Services::DesktopApplicationCatalog::Snapshot &catalog;
    QByteArray desktopPath, desktopName, desktopIcon, localPath;

    static int32_t resolveDesktop(void *context, ExplorerCoreString id,
                                  ExplorerCoreStringList arguments, ExplorerRecentDesktop *out) {
        auto &self = *static_cast<QtRecentPlatform *>(context);
        QString lookup = qtString(id);
        for (size_t index = 0; index < arguments.len; ++index) {
            const QString argument = qtString(arguments.items[index]);
            if (argument.endsWith(QStringLiteral(".desktop")) && QFileInfo(argument).isFile()) {
                lookup = argument;
                break;
            }
        }
        const auto application = Services::DesktopApplicationCatalog::resolve(lookup, self.catalog);
        if (application.desktopFile.isEmpty())
            return EXPLORER_CORE_INVALID_INPUT;
        self.desktopPath = application.desktopFile.toUtf8();
        self.desktopName = application.name.toUtf8();
        self.desktopIcon = application.icon.toUtf8();
        *out = {coreString(self.desktopPath), coreString(self.desktopName),
                coreString(self.desktopIcon)};
        return EXPLORER_CORE_OK;
    }
    static int32_t toLocalPath(void *context, ExplorerCoreString value, ExplorerCoreString *out) {
        auto &self = *static_cast<QtRecentPlatform *>(context);
        const QUrl url(qtString(value));
        if (!url.isLocalFile())
            return EXPLORER_CORE_INVALID_INPUT;
        self.localPath = url.toLocalFile().toUtf8();
        *out = coreString(self.localPath);
        return EXPLORER_CORE_OK;
    }
    static int64_t timestamp(void *, ExplorerCoreString value) {
        return QDateTime::fromString(qtString(value), Qt::ISODate).toMSecsSinceEpoch();
    }
};

RecentRecord qtRecord(const ExplorerRecentRecord &value) {
    RecentRecord result;
    auto &entry = result.entry;
    entry.fileName = qtString(value.file_name);
    entry.filePath = qtString(value.path);
    entry.fileUrl =
        value.has_file_url ? QUrl(qtString(value.file_url)) : QUrl::fromLocalFile(entry.filePath);
    entry.fileIsDir = value.is_dir;
    entry.fileExecutable = value.executable;
    entry.fileHidden = value.hidden;
    entry.fileSize = value.size;
    entry.fileModified =
        value.has_modified ? QDateTime::fromMSecsSinceEpoch(value.modified_ms) : QDateTime();
    entry.fileKind = qtString(value.kind);
    if (value.has_preview_url)
        entry.filePreviewUrl = QUrl(qtString(value.preview_url));
    else if (value.native_preview)
        entry.filePreviewUrl = QUrl::fromLocalFile(entry.filePath);
    entry.fileIconName = qtString(value.icon_name);
    result.lastAccessed = value.last_accessed;
    result.source = qtString(value.source);
    return result;
}

QVector<RecentRecord> selectRecords(const QVector<RecentRecord> &records, int limit,
                                    bool finderOnly) {
    std::vector<QByteArray> paths, sources;
    paths.reserve(size_t(records.size()));
    sources.reserve(size_t(records.size()));
    for (const auto &record : records) {
        paths.push_back(record.entry.filePath.toUtf8());
        sources.push_back(record.source.toUtf8());
    }
    std::vector<ExplorerRecentKey> keys;
    keys.reserve(paths.size());
    for (size_t index = 0; index < paths.size(); ++index) {
        keys.push_back({coreString(paths[index]), coreString(sources[index]),
                        records[qsizetype(index)].lastAccessed});
    }
    ExplorerRecentIndices selected{};
    requireSuccess(explorer_recent_merge(keys.data(), keys.size(), limit, finderOnly, &selected));
    const auto release = qScopeGuard([selected] { explorer_recent_indices_free(selected); });
    QVector<RecentRecord> result;
    result.reserve(qsizetype(selected.len));
    for (size_t index = 0; index < selected.len; ++index)
        result.append(records.at(qsizetype(selected.items[index])));
    return result;
}

struct EncodedRecord {
    QByteArray name, path, url, kind, preview, icon, source, modified;
    explicit EncodedRecord(const RecentRecord &record)
        : name(record.entry.fileName.toUtf8()), path(record.entry.filePath.toUtf8()),
          url(record.entry.fileUrl.toString().toUtf8()), kind(record.entry.fileKind.toUtf8()),
          preview(record.entry.filePreviewUrl.toString().toUtf8()),
          icon(record.entry.fileIconName.toUtf8()), source(record.source.toUtf8()),
          modified(record.entry.fileModified.toString(Qt::ISODateWithMs).toUtf8()) {}
    ExplorerRecentRecord view(const RecentRecord &record) const {
        const auto &entry = record.entry;
        return {coreString(name),
                coreString(path),
                coreString(url),
                coreString(kind),
                coreString(preview),
                coreString(icon),
                coreString(source),
                coreString(modified),
                entry.fileSize,
                entry.fileModified.toMSecsSinceEpoch(),
                record.lastAccessed,
                entry.fileIsDir,
                entry.fileExecutable,
                entry.fileHidden,
                entry.fileModified.isValid(),
                true,
                true,
                false};
    }
};
} // namespace

RecentStore::RecentStore(RecentSourcePaths paths, QObject *parent, Dispatch dispatch,
                         Services::DesktopApplicationCatalog *catalog)
    : QObject(parent), m_paths(std::move(paths)), m_dispatch(std::move(dispatch)),
      m_catalog(catalog), m_core(explorer_recent_state_new(), &explorer_recent_state_free) {
    if (!m_core)
        qFatal("Could not initialize Explorer recent core");
    qRegisterMetaType<RecentRecord>();
    qRegisterMetaType<QVector<RecentRecord>>();
    if (!m_dispatch) {
        m_dispatch = [](std::function<void()> job) {
            QThreadPool::globalInstance()->start([job = std::move(job)]() mutable { job(); });
        };
    }
}

quint64 RecentStore::load() {
    const quint64 requestId = transition(m_core.get(), EXPLORER_RECENT_BEGIN_LOAD).value;
    m_localRecords.clear();
    const RecentSourcePaths paths = m_paths;
    const Services::DesktopApplicationCatalog::Snapshot catalog =
        m_catalog == nullptr ? Services::DesktopApplicationCatalog::build() : m_catalog->snapshot();
    const QPointer<RecentStore> target(this);
    m_dispatch([target, requestId, paths, catalog]() {
        if (!target) {
            return;
        }
        QVector<RecentRecord> records = loadSources(paths, catalog);
        const quintptr workerThreadId = reinterpret_cast<quintptr>(QThread::currentThreadId());
        QMetaObject::invokeMethod(
            target.data(),
            [target, requestId, records = std::move(records), workerThreadId]() mutable {
                if (!target) {
                    return;
                }
                target->acceptLoadedRecords(requestId, std::move(records), workerThreadId);
            },
            Qt::QueuedConnection);
    });
    return requestId;
}

void RecentStore::cancelLoad(quint64 requestId) {
    if (transition(m_core.get(), EXPLORER_RECENT_CANCEL_LOAD, requestId).accepted) {
        m_localRecords.clear();
    }
}

void RecentStore::recordAccess(const RecentRecord &record) {
    if (record.entry.filePath.isEmpty()) {
        return;
    }
    RecentRecord normalized = record;
    normalized.source = QStringLiteral("finder");
    if (normalized.lastAccessed <= 0) {
        normalized.lastAccessed = QDateTime::currentMSecsSinceEpoch();
    }
    normalized.entry.fileModified = QDateTime::fromMSecsSinceEpoch(normalized.lastAccessed);

    if (transition(m_core.get(), EXPLORER_RECENT_INSPECT).loading) {
        m_localRecords.insert(normalized.entry.filePath, normalized);
    }
    QVector<RecentRecord> next = m_records;
    next.append(normalized);
    m_records = mergeRecords(next, m_paths.limit);
    emit recordsChanged();
    scheduleSave();
}

DirectoryEntry RecentStore::accessFallback(
    const QString &path, bool isDirectory, const QUrl &url)
{
    const QFileInfo info(path);
    ExplorerRecentRecords *snapshot = nullptr;
    requireSuccess(explorer_recent_access_fallback(
        coreString(path.toUtf8()), coreString(info.fileName().toUtf8()),
        coreString(info.suffix().toUtf8()), isDirectory, info.isExecutable(),
        info.exists() ? info.size() : -1, &snapshot));
    const auto release = qScopeGuard([snapshot] { explorer_recent_records_free(snapshot); });
    auto entry = qtRecord(explorer_recent_records_view(snapshot).items[0]).entry;
    if (!url.isEmpty())
        entry.fileUrl = url;
    return entry;
}

QVector<RecentRecord> RecentStore::records() const { return m_records; }

int RecentStore::limit() const { return m_paths.limit; }

quint64 RecentStore::persistenceGeneration() const {
    return transition(m_core.get(), EXPLORER_RECENT_INSPECT).value;
}

QVector<RecentRecord>
RecentStore::loadSources(const RecentSourcePaths &paths,
                         const Services::DesktopApplicationCatalog::Snapshot &catalog) {
    const QByteArray finder = paths.finderPath.toUtf8();
    const QByteArray launch = paths.launchHistoryPath.toUtf8();
    const QByteArray xbel = paths.xbelPath.toUtf8();
    QtRecentPlatform platform{catalog, {}, {}, {}, {}};
    ExplorerRecentPlatform callbacks{&platform, &QtRecentPlatform::resolveDesktop,
                                     &QtRecentPlatform::toLocalPath, &QtRecentPlatform::timestamp};
    ExplorerRecentRecords *snapshot = nullptr;
    requireSuccess(explorer_recent_load(coreString(finder), coreString(launch), coreString(xbel),
                                        paths.limit, callbacks, &snapshot));
    const auto release = qScopeGuard([snapshot] { explorer_recent_records_free(snapshot); });
    const auto view = explorer_recent_records_view(snapshot);
    QVector<RecentRecord> result;
    result.reserve(qsizetype(view.len));
    for (size_t index = 0; index < view.len; ++index)
        result.append(qtRecord(view.items[index]));
    return result;
}

QVector<RecentRecord> RecentStore::mergeRecords(const QVector<RecentRecord> &records, int limit) {
    return selectRecords(records, limit, false);
}

QVector<RecentRecord> RecentStore::persistedRecords(const QVector<RecentRecord> &records,
                                                    int limit) {
    return selectRecords(records, limit, true);
}

bool RecentStore::saveFinderRecords(const QString &path, const QVector<RecentRecord> &records,
                                    QString *error) {
    const QFileInfo info(path);
    if (!QDir().mkpath(info.absolutePath())) {
        if (error)
            *error = QStringLiteral("cannot create Recent storage directory");
        return false;
    }
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) {
        if (error)
            *error = file.errorString();
        return false;
    }
    std::vector<EncodedRecord> encoded;
    encoded.reserve(size_t(records.size()));
    for (const auto &record : records)
        encoded.emplace_back(record);
    std::vector<ExplorerRecentRecord> inputs;
    inputs.reserve(encoded.size());
    for (size_t index = 0; index < encoded.size(); ++index)
        inputs.push_back(encoded[index].view(records[qsizetype(index)]));
    ExplorerCoreBytes bytes{};
    requireSuccess(explorer_recent_serialize(inputs.data(), inputs.size(), &bytes));
    const auto release = qScopeGuard([bytes] { explorer_core_bytes_free(bytes); });
    if (file.write(reinterpret_cast<const char *>(bytes.data), qint64(bytes.len)) !=
            qint64(bytes.len) ||
        !file.commit()) {
        if (error)
            *error = file.errorString().isEmpty() ? QStringLiteral("atomic Recent save failed")
                                                  : file.errorString();
        return false;
    }
    return true;
}

void RecentStore::scheduleSave() {
    PendingSave save;
    const auto action = transition(m_core.get(), EXPLORER_RECENT_SCHEDULE_SAVE);
    save.generation = action.value;
    save.records = persistedRecords(m_records, m_paths.limit);
    if (!action.dispatch) {
        m_pendingSave = std::move(save);
        return;
    }
    startSave(std::move(save));
}

void RecentStore::startSave(PendingSave save) {
    const QString path = m_paths.finderPath;
    const QPointer<RecentStore> target(this);
    m_dispatch([target, path, save = std::move(save)]() mutable {
        if (!target) {
            return;
        }
        QString error;
        const bool success = saveFinderRecords(path, save.records, &error);
        const quintptr workerThreadId = reinterpret_cast<quintptr>(QThread::currentThreadId());
        QMetaObject::invokeMethod(
            target.data(),
            [target, generation = save.generation, success, error, workerThreadId]() {
                if (target) {
                    target->finishSave(generation, success, error, workerThreadId);
                }
            },
            Qt::QueuedConnection);
    });
}

void RecentStore::acceptLoadedRecords(quint64 requestId, QVector<RecentRecord> records,
                                      quintptr workerThreadId) {
    if (!transition(m_core.get(), EXPLORER_RECENT_ACCEPT_LOAD, requestId).accepted) {
        return;
    }
    for (auto it = m_localRecords.cbegin(); it != m_localRecords.cend(); ++it) {
        records.append(it.value());
    }
    m_localRecords.clear();
    m_records = mergeRecords(records, m_paths.limit);
    emit loadReady(requestId, m_records, workerThreadId);
    emit recordsChanged();
}

void RecentStore::finishSave(quint64 generation, bool success, const QString &message,
                             quintptr workerThreadId) {
    const auto action = transition(m_core.get(), EXPLORER_RECENT_FINISH_SAVE, generation);
    if (!action.accepted)
        return;
    // Detach the accepted pending snapshot before notifying Qt observers, which
    // may record another access and enqueue a newer snapshot reentrantly.
    std::optional<PendingSave> next;
    if (action.dispatch) {
        next = std::move(m_pendingSave);
        m_pendingSave.reset();
        if (!next || next->generation != action.value)
            qFatal("Recent save snapshot mismatch");
    }
    emit saveFinished(generation, success, message, workerThreadId);
    if (next)
        startSave(std::move(*next));
}

} // namespace Astrea::Explorer::Native::Backend
