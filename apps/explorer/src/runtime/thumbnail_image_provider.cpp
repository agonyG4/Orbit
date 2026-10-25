#include "thumbnail_image_provider.h"

#include <QDateTime>
#include <QFileInfo>
#include <QImageReader>
#include <QMutexLocker>
#include <QUrl>

namespace Astrea::Explorer::Native::Runtime {

ThumbnailImageProvider::ThumbnailImageProvider(int cacheKilobytes)
    : QQuickImageProvider(QQuickImageProvider::Image, QQuickImageProvider::ForceAsynchronousImageLoading)
    , m_images(qMax(0, cacheKilobytes))
{
}

QImage ThumbnailImageProvider::requestImage(const QString &id, QSize *size, const QSize &requestedSize)
{
    if (size)
        *size = {};
    const QUrl source(QUrl::fromPercentEncoding(id.toUtf8()));
    if (!source.isValid() || !source.isLocalFile())
        return {};
    const QFileInfo file(source.toLocalFile());
    if (!file.isFile())
        return {};
    const QString key = source.toString(QUrl::FullyEncoded)
        + QStringLiteral("|%1:%2|%3x%4")
              .arg(file.size()).arg(file.lastModified().toMSecsSinceEpoch())
              .arg(requestedSize.width()).arg(requestedSize.height());
    {
        QMutexLocker lock(&m_mutex);
        if (const QImage *cached = m_images.object(key)) {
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
        QMutexLocker lock(&m_mutex);
        if (const QImage *cached = m_images.object(key)) {
            decoded = *cached;
        } else {
            const qint64 cost = qMax<qint64>(1, (decoded.sizeInBytes() + 1023) / 1024);
            if (cost <= m_images.maxCost())
                m_images.insert(key, new QImage(decoded), int(cost));
        }
    }
    if (size)
        *size = decoded.size();
    return decoded;
}

} // namespace Astrea::Explorer::Native::Runtime
