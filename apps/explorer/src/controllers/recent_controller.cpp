#include "controllers/recent_controller.h"

#include <utility>

#include <QDateTime>
#include <QPointer>

namespace Astrea::Explorer::Native::Backend {

RecentController::RecentController(RecentStore *store, QObject *parent)
    : QObject(parent)
    , m_store(store)
{
    if (m_store == nullptr) {
        return;
    }
    connect(
        m_store,
        &RecentStore::loadReady,
        this,
        &RecentController::handleStoreLoadReady);
    connect(
        m_store,
        &RecentStore::recordsChanged,
        this,
        &RecentController::handleStoreRecordsChanged);
    connect(
        m_store,
        &RecentStore::saveFinished,
        this,
        &RecentController::handleStoreSaveFinished);
}

BackendRequestId RecentController::loadAsync()
{
    if (m_store == nullptr) {
        return 0;
    }
    const auto reservation = explorer_tracker_reserve(m_requests.get(), true);
    const QPointer<RecentController> self(this);
    const QPointer<RecentStore> store(m_store);
    if (reservation.superseded != 0) {
        store->cancelLoad(reservation.superseded);
    }
    const quint64 storeRequestId = store->load();
    const bool bound =
        self && explorer_tracker_bind(m_requests.get(), reservation.epoch, storeRequestId);
    if (!bound && store) {
        store->cancelLoad(storeRequestId);
    }
    return reservation.epoch;
}

void RecentController::cancelLoad(BackendRequestId requestId)
{
    const quint64 storeRequestId = explorer_tracker_cancel_epoch(m_requests.get(), requestId);
    if (storeRequestId != 0) {
        m_store->cancelLoad(storeRequestId);
    }
}

void RecentController::recordAccess(const DirectoryEntry &entry)
{
    if (m_store == nullptr || entry.filePath.isEmpty()) {
        return;
    }
    RecentRecord record;
    record.entry = entry;
    record.lastAccessed = QDateTime::currentMSecsSinceEpoch();
    record.entry.lastAccessed = record.lastAccessed;
    record.entry.fileModified = QDateTime::fromMSecsSinceEpoch(record.lastAccessed);
    record.source = QStringLiteral("finder");
    m_store->recordAccess(record);
}

QVector<DirectoryEntry> RecentController::currentEntries() const
{
    return m_currentEntries;
}

QVector<DirectoryEntry> RecentController::merge(
    const QVector<RecentRecord> &records,
    int limit) const
{
    const auto selected = RecentStore::mergeRecords(records, limit);
    QVector<DirectoryEntry> result;
    result.reserve(selected.size());
    for (const auto &record : selected) {
        DirectoryEntry entry = record.entry;
        entry.lastAccessed = record.lastAccessed;
        if (entry.lastAccessed > 0)
            entry.fileModified = QDateTime::fromMSecsSinceEpoch(entry.lastAccessed);
        entry.recentSource = record.source;
        result.append(std::move(entry));
    }
    return result;
}

void RecentController::handleStoreLoadReady(
    quint64 storeRequestId,
    const QVector<RecentRecord> &records,
    quintptr workerThreadId)
{
    Q_UNUSED(workerThreadId);
    const BackendRequestId requestId = explorer_tracker_complete(m_requests.get(), storeRequestId);
    if (requestId == 0) {
        return;
    }
    m_currentEntries = merge(records, m_store->limit());
    emit recentReady(requestId, m_currentEntries);
    emit projectionChanged();
}

void RecentController::handleStoreRecordsChanged()
{
    if (m_store == nullptr) {
        return;
    }
    m_currentEntries = merge(m_store->records(), m_store->limit());
    emit projectionChanged();
}

void RecentController::handleStoreSaveFinished(
    quint64 generation,
    bool success,
    const QString &message,
    quintptr workerThreadId)
{
    Q_UNUSED(generation);
    Q_UNUSED(workerThreadId);
    if (!success) {
        emit persistenceFailed(message);
    }
}

void RecentController::rebuildProjection()
{
    if (m_store == nullptr) {
        m_currentEntries.clear();
        return;
    }
    m_currentEntries = merge(m_store->records(), m_store->limit());
}

} // namespace Astrea::Explorer::Native::Backend
