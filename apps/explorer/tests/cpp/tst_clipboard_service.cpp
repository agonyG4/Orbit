#include <QImage>
#include <QGuiApplication>
#include <QClipboard>
#include <QFile>
#include <QMimeData>
#include <QTemporaryDir>
#include <QtTest>

#include "services/clipboard_service.h"
#include "services/file_uri_list.h"

using namespace Astrea::Explorer::Native::Services;

class ClipboardServiceTest final : public QObject
{
    Q_OBJECT

private slots:
    void canonicalFileUriListPreservesEncodingAndOrder();
    void createsFileUriListMimeData();
    void preservesTextPathsAndSkipsEmptyEntries();
    void createsPngImageMimeData();
    void rejectsImageWithoutEncodedBytes();
    void rejectsPublishWithoutClipboard();
    void pastesImagesUsingUniqueNames();
};

void ClipboardServiceTest::preservesTextPathsAndSkipsEmptyEntries()
{
    ClipboardService service;
    QVERIFY(!service.fileMimeData({QString(), QString()}));
    const QString unusual = QString::fromUtf16(u"/tmp/line\nfile");
    const QStringList paths {QString(), unusual, QStringLiteral(" "), unusual, QString()};
    const auto mime = service.fileMimeData(paths);
    QVERIFY(mime);
    QCOMPARE(mime->urls().size(), 3);
    QCOMPARE(mime->text(), unusual + QStringLiteral("\n \n") + unusual);
    QCOMPARE(mime->data(QStringLiteral("text/uri-list")), fileUriListData(paths));
}

void ClipboardServiceTest::canonicalFileUriListPreservesEncodingAndOrder()
{
    const QStringList paths {
        QStringLiteral("/tmp/space name.txt"),
        QStringLiteral("/tmp/hash#percent%.txt"),
        QStringLiteral("/tmp/unicode-测试.txt"),
        QString(),
    };
    const QByteArray expected = QByteArrayLiteral(
        "file:///tmp/space%20name.txt\r\n"
        "file:///tmp/hash%23percent%25.txt\r\n"
        "file:///tmp/unicode-%E6%B5%8B%E8%AF%95.txt\r\n");

    QCOMPARE(fileUriListData(paths), expected);
    QByteArray separators = fileUriListData(paths);
    separators.replace(QByteArrayLiteral("\r\n"), QByteArray());
    QVERIFY(!separators.contains('\n'));
}

void ClipboardServiceTest::createsFileUriListMimeData()
{
    ClipboardService service;
    const QStringList paths {
        QStringLiteral("/tmp/space name.txt"),
        QStringLiteral("/tmp/hash#percent%.txt"),
        QStringLiteral("/tmp/unicode-测试.txt"),
    };

    const std::unique_ptr<QMimeData> mime = service.fileMimeData(paths);
    QVERIFY(mime != nullptr);
    const QList<QUrl> expectedUrls {
        QUrl(QStringLiteral("file:///tmp/space%20name.txt")),
        QUrl(QStringLiteral("file:///tmp/hash%23percent%25.txt")),
        QUrl(QStringLiteral("file:///tmp/unicode-%E6%B5%8B%E8%AF%95.txt")),
    };
    QCOMPARE(mime->urls(), expectedUrls);
    QVERIFY(mime->formats().contains(QStringLiteral("text/uri-list")));
    QCOMPARE(
        mime->data(QStringLiteral("text/uri-list")),
        fileUriListData(paths));
}

void ClipboardServiceTest::createsPngImageMimeData()
{
    ClipboardService service;
    QImage image(2, 1, QImage::Format_RGBA8888);
    image.fill(QColor(12, 34, 56, 255));

    const std::unique_ptr<QMimeData> mime = service.imageMimeData(image);
    QVERIFY(mime != nullptr);
    QVERIFY(mime->formats().contains(QStringLiteral("image/png")));
    QVERIFY(!mime->data(QStringLiteral("image/png")).isEmpty());
    QVERIFY(mime->hasImage());
    QCOMPARE(mime->imageData().value<QImage>().size(), image.size());
}

void ClipboardServiceTest::rejectsImageWithoutEncodedBytes()
{
    ClipboardService service;
    const std::unique_ptr<QMimeData> mime = service.imageMimeData(QImage());
    QVERIFY(mime == nullptr);
}

void ClipboardServiceTest::rejectsPublishWithoutClipboard()
{
    ClipboardService service;
    QVERIFY(!service.publishFilePaths({QStringLiteral("/tmp/file.txt")}));
    QVERIFY(!service.publishImage(QImage(1, 1, QImage::Format_RGBA8888)));
}

void ClipboardServiceTest::pastesImagesUsingUniqueNames()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    ClipboardService service(QGuiApplication::clipboard());
    QImage original(2, 2, QImage::Format_RGBA8888);
    original.fill(QColor(12, 34, 56, 255));
    QVERIFY(service.publishImage(original));
    const QString destination = directory.filePath(QStringLiteral("nested/images"));
    const QString first = service.pasteImage(destination);
    const QString second = service.pasteImage(destination);
    QCOMPARE(first, destination + QStringLiteral("/pasted-image.png"));
    QCOMPARE(second, destination + QStringLiteral("/pasted-image 2.png"));
    QCOMPARE(QImage(first).convertToFormat(original.format()), original);
    QCOMPARE(QImage(second).convertToFormat(original.format()), original);
    QFile obstacle(directory.filePath(QStringLiteral("file")));
    QVERIFY(obstacle.open(QIODevice::WriteOnly));
    obstacle.close();
    QString error;
    QVERIFY(service.pasteImage(obstacle.fileName(), &error).isEmpty());
    QCOMPARE(error, QStringLiteral("could not create image destination"));
    service.clear();
}

QTEST_MAIN(ClipboardServiceTest)

#include "tst_clipboard_service.moc"
