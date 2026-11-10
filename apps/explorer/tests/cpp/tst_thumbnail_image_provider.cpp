#include <QImage>
#include <QCache>
#include <QFile>
#include <QDateTime>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QUrl>
#include <QUrlQuery>
#include <QtTest>
#include <atomic>
#include <thread>
#include <vector>
#include "runtime/thumbnail_image_provider.h"

using Astrea::Explorer::Native::Runtime::ThumbnailImageProvider;

class ThumbnailImageProviderTest final : public QObject {
    Q_OBJECT
private slots:
    void reusesDecodedPixels();
    void respectsVersionSizeAndMemoryBudget();
    void lruEvictionMatchesQCacheReference();
    void concurrentHitsAndMissesKeepCacheConsistent();
    void changedThumbnailInvalidatesDecodedPixels();
    void cachedLookupMatchesRequestedSize();
    void boundedDiskThumbnailsCanLoadSynchronously();
    void unboundedOrOriginalInputsStayAsynchronous();
};

QUrl sourceUrl(const QString &file, const QString &version = QStringLiteral("1"))
{
    auto url = QUrl::fromLocalFile(file);
    url.setQuery(QStringLiteral("sourceVersion=") + version);
    return url;
}

QString sourceId(const QString &file, const QString &version = QStringLiteral("1"));

void ThumbnailImageProviderTest::lruEvictionMatchesQCacheReference()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    QStringList paths;
    for (int i = 0; i < 3; ++i) {
        const auto path = directory.filePath(QStringLiteral("lru-%1.png").arg(i));
        QImage image(32, 32, QImage::Format_ARGB32);
        image.fill(QColor::fromRgb(i, 0, 0));
        QVERIFY(image.save(path));
        paths.append(path);
    }

    ThumbnailImageProvider clearCache(0);
    ThumbnailImageProvider provider(8);
    QCache<QString, QImage> reference(8);
    QSize size;
    auto request = [&](int index) {
        const auto url = sourceUrl(paths.at(index));
        const QFileInfo info(paths.at(index));
        const auto key = QString::fromLatin1(url.toEncoded(QUrl::FullyEncoded))
            + QStringLiteral("|%1:%2|32x32").arg(info.size())
                  .arg(info.lastModified().toMSecsSinceEpoch());
        QImage image(32, 32, QImage::Format_ARGB32);
        image.fill(QColor::fromRgb(index, 0, 0));
        reference.insert(key, new QImage(image), 4);
        return provider.requestImage(sourceId(paths.at(index)), &size, QSize(32, 32));
    };

    QVERIFY(!request(0).isNull());
    QVERIFY(!request(1).isNull());
    const auto referenceKey = [&](int index) {
        const auto url = sourceUrl(paths.at(index));
        const QFileInfo info(paths.at(index));
        return QString::fromLatin1(url.toEncoded(QUrl::FullyEncoded))
            + QStringLiteral("|%1:%2|32x32").arg(info.size())
                  .arg(info.lastModified().toMSecsSinceEpoch());
    };
    QVERIFY(reference.object(referenceKey(0))); // Promote A before inserting C.
    QVERIFY(!provider.requestImage(sourceId(paths.at(0)), &size, QSize(32, 32)).isNull());
    QVERIFY(!request(2).isNull());
    QCOMPARE(ThumbnailImageProvider::contains(sourceUrl(paths.at(0)), QSize(32, 32)),
             reference.contains(referenceKey(0)));
    QCOMPARE(ThumbnailImageProvider::contains(sourceUrl(paths.at(1)), QSize(32, 32)),
             reference.contains(referenceKey(1)));
    QCOMPARE(ThumbnailImageProvider::contains(sourceUrl(paths.at(2)), QSize(32, 32)),
             reference.contains(referenceKey(2)));
}

void ThumbnailImageProviderTest::concurrentHitsAndMissesKeepCacheConsistent()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const auto file = directory.filePath(QStringLiteral("concurrent.png"));
    QImage image(256, 256, QImage::Format_ARGB32);
    image.fill(Qt::blue);
    QVERIFY(image.save(file));

    ThumbnailImageProvider provider;
    const auto id = sourceId(file);
    std::atomic_bool allValid = true;
    std::vector<std::thread> workers;
    for (int worker = 0; worker < 8; ++worker) {
        workers.emplace_back([&] {
            for (int request = 0; request < 20; ++request) {
                QSize size;
                const auto result = provider.requestImage(id, &size, QSize(256, 256));
                if (result.isNull() || size != QSize(256, 256))
                    allValid.store(false, std::memory_order_relaxed);
            }
        });
    }
    for (auto &worker : workers)
        worker.join();
    QVERIFY(allValid.load(std::memory_order_relaxed));
    QVERIFY(ThumbnailImageProvider::contains(sourceUrl(file), QSize(256, 256)));
}

QString sourceId(const QString &file, const QString &version)
{
    return QString::fromLatin1(QUrl::toPercentEncoding(sourceUrl(file, version).toString(QUrl::FullyEncoded)));
}

void ThumbnailImageProviderTest::reusesDecodedPixels()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const auto file = directory.filePath(QStringLiteral("space # percent%.png"));
    QImage image(64, 32, QImage::Format_ARGB32);
    image.fill(Qt::red);
    QVERIFY(image.save(file));
    ThumbnailImageProvider provider;
    QSize size;
    const auto first = provider.requestImage(sourceId(file), &size, QSize(32, 32));
    QVERIFY(!first.isNull());
    QCOMPARE(size, QSize(32, 16));
    const auto second = provider.requestImage(sourceId(file), &size, QSize(32, 32));
    QCOMPARE(first.cacheKey(), second.cacheKey());
    QCOMPARE(second.pixelColor(0, 0), QColor(Qt::red));
}

void ThumbnailImageProviderTest::respectsVersionSizeAndMemoryBudget()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const auto file = directory.filePath(QStringLiteral("preview.png"));
    QImage image(32, 32, QImage::Format_ARGB32);
    image.fill(Qt::red);
    QVERIFY(image.save(file));
    ThumbnailImageProvider provider(8); // Two 32x32 RGBA images.
    QSize size;
    const auto first = provider.requestImage(sourceId(file), &size, QSize(32, 32));
    const auto changedVersion = provider.requestImage(sourceId(file, QStringLiteral("2")), &size, QSize(32, 32));
    QVERIFY(first.cacheKey() != changedVersion.cacheKey());
    const auto third = provider.requestImage(sourceId(file, QStringLiteral("3")), &size, QSize(32, 32));
    QVERIFY(!third.isNull());
    const auto redecoded = provider.requestImage(sourceId(file), &size, QSize(32, 32));
    QVERIFY(first.cacheKey() != redecoded.cacheKey());
    const auto smaller = provider.requestImage(sourceId(file), &size, QSize(16, 16));
    QCOMPARE(smaller.size(), QSize(16, 16));
    QVERIFY(smaller.cacheKey() != redecoded.cacheKey());
    QVERIFY(provider.requestImage(QStringLiteral("https://example.com/x.png"), &size, QSize(32, 32)).isNull());
}

void ThumbnailImageProviderTest::changedThumbnailInvalidatesDecodedPixels()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const auto path = directory.filePath(QStringLiteral("changed.png"));
    QImage image(32, 32, QImage::Format_ARGB32);
    image.fill(Qt::red);
    QVERIFY(image.save(path));
    ThumbnailImageProvider provider;
    QSize size;
    const auto before = provider.requestImage(sourceId(path), &size, QSize(32, 32));
    image.fill(Qt::green);
    QVERIFY(image.save(path));
    QFile file(path);
    QVERIFY(file.open(QIODevice::ReadWrite));
    QVERIFY(file.setFileTime(QDateTime::currentDateTimeUtc().addSecs(2), QFileDevice::FileModificationTime));
    file.close();
    const auto after = provider.requestImage(sourceId(path), &size, QSize(32, 32));
    QCOMPARE(before.pixelColor(0, 0), QColor(Qt::red));
    QCOMPARE(after.pixelColor(0, 0), QColor(Qt::green));
    QVERIFY(before.cacheKey() != after.cacheKey());
}

void ThumbnailImageProviderTest::cachedLookupMatchesRequestedSize()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const auto file = directory.filePath(QStringLiteral("cached.png"));
    QImage image(32, 32, QImage::Format_ARGB32);
    image.fill(Qt::red);
    QVERIFY(image.save(file));
    ThumbnailImageProvider provider;
    QSize size;
    const auto url = sourceUrl(file);
    QVERIFY(!ThumbnailImageProvider::contains(url, QSize(32, 32)));
    QVERIFY(!provider.requestImage(sourceId(file), &size, QSize(32, 32)).isNull());
    QVERIFY(ThumbnailImageProvider::contains(url, QSize(32, 32)));
    QVERIFY(!ThumbnailImageProvider::contains(url, QSize(16, 16)));
    QVERIFY(!ThumbnailImageProvider::contains(QUrl(QStringLiteral("https://example.com/x.png")), QSize(32, 32)));
}

void ThumbnailImageProviderTest::boundedDiskThumbnailsCanLoadSynchronously()
{
    QTemporaryDir directory;
    const auto file = directory.filePath(QStringLiteral("cached-page.png"));
    QImage image(256, 128, QImage::Format_ARGB32);
    image.fill(Qt::red);
    QVERIFY(image.save(file));
    auto url = sourceUrl(file);
    url.setQuery(QStringLiteral("sourceVersion=1&cacheTier=large"));
    ThumbnailImageProvider provider;
    QVERIFY(!ThumbnailImageProvider::contains(url, QSize(256, 256)));
    QVERIFY(ThumbnailImageProvider::canLoadSynchronously(url, QSize(256, 256)));
}

void ThumbnailImageProviderTest::unboundedOrOriginalInputsStayAsynchronous()
{
    QTemporaryDir directory;
    const auto file = directory.filePath(QStringLiteral("image.png"));
    QImage image(2048, 2048, QImage::Format_ARGB32);
    image.fill(Qt::red);
    QVERIFY(image.save(file));
    auto url = sourceUrl(file);
    ThumbnailImageProvider provider;
    QVERIFY(!ThumbnailImageProvider::canLoadSynchronously(url, QSize(256, 256)));
    url.setQuery(QStringLiteral("cacheTier=large"));
    QVERIFY(!ThumbnailImageProvider::canLoadSynchronously(url, QSize(256, 256)));
    QFile broken(directory.filePath(QStringLiteral("broken.png")));
    QVERIFY(broken.open(QIODevice::WriteOnly)); broken.write("broken PNG"); broken.close();
    auto invalid = sourceUrl(broken.fileName()); invalid.setQuery(QStringLiteral("cacheTier=large"));
    QVERIFY(!ThumbnailImageProvider::canLoadSynchronously(invalid, QSize(256, 256)));
}

QTEST_GUILESS_MAIN(ThumbnailImageProviderTest)
#include "tst_thumbnail_image_provider.moc"
