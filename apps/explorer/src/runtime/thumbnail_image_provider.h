#pragma once

#include <QQuickImageProvider>
#include <QSize>
#include <QUrl>

namespace Astrea::Explorer::Native::Runtime {

class ThumbnailImageProvider final : public QQuickImageProvider
{
public:
    explicit ThumbnailImageProvider(int cacheKilobytes = 64 * 1024);
    QImage requestImage(const QString &id, QSize *size, const QSize &requestedSize) override;

    // True when requestImage would return decoded pixels from the shared cache.
    static bool contains(const QUrl &source, const QSize &requestedSize);
    // Resident pixels or a small, dimension-bounded standard-cache PNG.
    static bool canLoadSynchronously(const QUrl &source, const QSize &requestedSize);
};

} // namespace Astrea::Explorer::Native::Runtime
