#include "thumbnail_image_provider.h"

#include <QCache>
#include <QDateTime>
#include <QFileInfo>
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
    QCache<QString, QImage> images {64 * 1024};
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

QString cacheKey(const QUrl &source, const QFileInfo &file, const QSize &requestedSize)
{
    return source.toString(QUrl::FullyEncoded)
        + QStringLiteral("|%1:%2|%3x%4")
              .arg(file.size()).arg(file.lastModified().toMSecsSinceEpoch())
              .arg(requestedSize.width()).arg(requestedSize.height());
}

} // namespace

// QML loads cached thumbnails synchronously (see contains); misses still decode on the loader thread.
ThumbnailImageProvider::ThumbnailImageProvider(int cacheKilobytes)
    : QQuickImageProvider(QQuickImageProvider::Image)
{
    auto &cache = decodedCache();
    QMutexLocker lock(&cache.mutex);
    cache.images.setMaxCost(qMax(0, cacheKilobytes));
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
    const QString tier = QUrlQuery(source).queryItemValue(QStringLiteral("cacheTier"));
    if (tier != QStringLiteral("normal") && tier != QStringLiteral("large")
        && tier != QStringLiteral("x-large") && tier != QStringLiteral("xx-large"))
        return false;
    QFileInfo file;
    // Only bounded cached PNGs may use the immediate path. Original photos and
    // unusually large/corrupt cache entries keep decoding on the loader thread.
    if (!resolveLocalSource(source, &file) || file.size() <= 0 || file.size() > 1024 * 1024)
        return false;
    QImageReader reader(file.absoluteFilePath());
    const QSize extent = reader.size();
    return reader.format() == "png" && extent.width() > 0 && extent.height() > 0
        && extent.width() <= 1024 && extent.height() <= 1024;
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
        if (const QImage *cached = cache.images.object(key)) {
            if (size)
                *size = cached->size();
            return *cached;
        }
    }

    QImageReader reader(file.absoluteFilePath());
    reader.setAutoTransform(true);
    const QSize original = reader.size();
    if (original.isValid() && requestedSize.isValid()
        && (original.width() > requestedSize.width() || original.height() > requestedSize.height())) {
        reader.setScaledSize(original.scaled(requestedSize, Qt::KeepAspectRatio));
    }
    QImage decoded = reader.read();
    if (decoded.isNull())
        return {};
    {
        QMutexLocker lock(&cache.mutex);
        if (const QImage *cached = cache.images.object(key)) {
            decoded = *cached;
        } else {
            const qint64 cost = qMax<qint64>(1, (decoded.sizeInBytes() + 1023) / 1024);
            if (cost <= cache.images.maxCost())
                cache.images.insert(key, new QImage(decoded), int(cost));
        }
    }
    if (size)
        *size = decoded.size();
    return decoded;
}

} // namespace Astrea::Explorer::Native::Runtime
