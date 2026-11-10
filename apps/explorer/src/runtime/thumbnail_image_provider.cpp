#include "thumbnail_image_provider.h"

#include "backend/backend_protocol_bridge.h"
#include "thumbnail_work_core.h"

#include <QDateTime>
#include <QFileInfo>
#include <QHash>
#include <QImage>
#include <QImageReader>
#include <QMutex>
#include <QMutexLocker>
#include <QUrlQuery>

namespace Astrea::Explorer::Native::Runtime {

namespace {

// Process-wide so QML can ask whether a thumbnail is cached without a provider pointer.
struct DecodedCache {
    QMutex mutex;
    QHash<QString, QImage *> images;
    ThumbnailDecodedCache *policy {explorer_thumbnail_decoded_cache_new()};

    ~DecodedCache()
    {
        for (QImage *image : images)
            delete image;
        explorer_thumbnail_decoded_cache_free(policy);
    }
};

DecodedCache &decodedCache()
{
    static DecodedCache cache;
    return cache;
}

bool resolveLocalSource(const QUrl &source, QFileInfo *file)
{
    if (!source.isValid() || !source.isLocalFile())
        return false;
    *file = QFileInfo(source.toLocalFile());
    return file->isFile();
}

void removeCachedImage(void *context, ExplorerCoreString key)
{
    auto *images = static_cast<QHash<QString, QImage *> *>(context);
    const auto found = images->find(Backend::ProtocolBridge::string(key));
    if (found == images->end())
        return;
    delete found.value();
    images->erase(found);
}

QString cacheKey(const QUrl &source, const QFileInfo &file, const QSize &requestedSize)
{
    namespace Bridge = Backend::ProtocolBridge;
    const auto encoded = source.toEncoded(QUrl::FullyEncoded);
    const std::unique_ptr<ExplorerBackendBuffer, decltype(&explorer_backend_buffer_free)> key(
        explorer_thumbnail_decoded_key(Bridge::bytes(encoded), file.size(),
            file.lastModified().toMSecsSinceEpoch(), requestedSize.width(), requestedSize.height()),
        &explorer_backend_buffer_free);
    return Bridge::string(explorer_backend_buffer_view(key.get()));
}

} // namespace

// QML loads cached thumbnails synchronously (see contains); misses still decode on the loader thread.
ThumbnailImageProvider::ThumbnailImageProvider(int cacheKilobytes)
    : QQuickImageProvider(QQuickImageProvider::Image)
{
    auto &cache = decodedCache();
    QMutexLocker lock(&cache.mutex);
    explorer_thumbnail_decoded_cache_set_budget(cache.policy,
        explorer_thumbnail_cache_budget(cacheKilobytes), &cache.images, removeCachedImage);
}

bool ThumbnailImageProvider::contains(const QUrl &source, const QSize &requestedSize)
{
    QFileInfo file;
    if (!resolveLocalSource(source, &file))
        return false;
    auto &cache = decodedCache();
    QMutexLocker lock(&cache.mutex);
    return cache.images.contains(cacheKey(source, file, requestedSize));
}

bool ThumbnailImageProvider::canLoadSynchronously(const QUrl &source, const QSize &requestedSize)
{
    if (contains(source, requestedSize))
        return true;
    const auto tier = QUrlQuery(source).queryItemValue(QStringLiteral("cacheTier")).toUtf8();
    const auto rank = explorer_thumbnail_tier(
        {reinterpret_cast<const uint8_t *>(tier.constData()), size_t(tier.size())});
    QFileInfo file;
    if (rank == 0 || !resolveLocalSource(source, &file)
        || !explorer_thumbnail_sync_candidate(rank, file.size()))
        return false;
    QImageReader reader(file.absoluteFilePath());
    const QSize extent = reader.size();
    return explorer_thumbnail_sync_image(reader.format() == "png", extent.width(), extent.height());
}

QImage ThumbnailImageProvider::requestImage(const QString &id, QSize *size, const QSize &requestedSize)
{
    if (size)
        *size = {};
    const QUrl source(QUrl::fromPercentEncoding(id.toUtf8()));
    QFileInfo file;
    if (!resolveLocalSource(source, &file))
        return {};
    const QString key = cacheKey(source, file, requestedSize);
    auto &cache = decodedCache();
    {
        QMutexLocker lock(&cache.mutex);
        const auto found = cache.images.constFind(key);
        if (found != cache.images.cend()) {
            const auto encodedKey = key.toUtf8();
            explorer_thumbnail_decoded_cache_touch(cache.policy, Backend::ProtocolBridge::bytes(encodedKey));
            const QImage *cached = found.value();
            if (size)
                *size = cached->size();
            return *cached;
        }
    }

    QImageReader reader(file.absoluteFilePath());
    reader.setAutoTransform(true);
    const QSize original = reader.size();
    if (explorer_thumbnail_needs_downscale(original.width(), original.height(),
                                           requestedSize.width(), requestedSize.height())) {
        reader.setScaledSize(original.scaled(requestedSize, Qt::KeepAspectRatio));
    }
    QImage decoded = reader.read();
    if (decoded.isNull())
        return {};
    {
        QMutexLocker lock(&cache.mutex);
        const auto found = cache.images.constFind(key);
        if (found != cache.images.cend()) {
            const auto encodedKey = key.toUtf8();
            explorer_thumbnail_decoded_cache_touch(cache.policy, Backend::ProtocolBridge::bytes(encodedKey));
            const QImage *cached = found.value();
            decoded = *cached;
        } else {
            const qint64 cost = explorer_thumbnail_decoded_cost(decoded.sizeInBytes());
            const auto encodedKey = key.toUtf8();
            if (explorer_thumbnail_decoded_cache_insert(cache.policy,
                    Backend::ProtocolBridge::bytes(encodedKey), cost, &cache.images, removeCachedImage))
                cache.images.insert(key, new QImage(decoded));
        }
    }
    if (size)
        *size = decoded.size();
    return decoded;
}

} // namespace Astrea::Explorer::Native::Runtime
