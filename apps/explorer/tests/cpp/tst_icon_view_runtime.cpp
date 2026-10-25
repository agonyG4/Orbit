#include <QImage>
#include <QPointer>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QTemporaryDir>
#include <QtTest>
#include <memory>

#include "backend/fake_backend_client.h"
#include "controllers/app_state_facade.h"
#include "controllers/navigation_controller.h"
#include "controllers/selection_controller.h"
#include "models/directory_model.h"
#include "runtime/thumbnail_image_provider.h"
#include "services/directory_watch_service.h"

using namespace Astrea::Explorer::Native::Backend;

namespace {
QList<QQuickItem *> tiles(QQuickItem *root)
{
    QList<QQuickItem *> result;
    if (root->metaObject()->indexOfProperty("itemSourceIndex") >= 0)
        result.append(root);
    for (auto *child : root->childItems())
        result.append(tiles(child));
    return result;
}

QQuickItem *scrollSurface(QQuickItem *root)
{
    if (root->metaObject()->indexOfProperty("contentY") >= 0)
        return root;
    for (auto *child : root->childItems()) {
        if (auto *surface = scrollSurface(child))
            return surface;
    }
    return nullptr;
}

QQuickItem *thumbnailImage(QQuickItem *root)
{
    if (root->property("source").toUrl().host() == QStringLiteral("astrea-thumbnails"))
        return root;
    for (auto *child : root->childItems()) {
        if (auto *image = thumbnailImage(child))
            return image;
    }
    return nullptr;
}

struct ViewFixture {
    FakeRustBackendClient client;
    DirectoryModel model;
    DirectoryWatchService watcher;
    NavigationController navigation {&client, &model, &watcher};
    SelectionController selection {&model};
    AppStateFacade facade {&navigation, &selection, &model};
    QQmlEngine engine;
    QQuickWindow window;
    std::unique_ptr<QObject> object;
    QString error;

    QQuickItem *load(int count)
    {
        navigation.setSortField(QStringLiteral("date"));
        QVector<DirectoryEntry> entries;
        for (int i = 0; i < count; ++i) {
            DirectoryEntry entry;
            entry.fileName = QStringLiteral("file-%1.jpg").arg(i);
            entry.filePath = QStringLiteral("/fixture/") + entry.fileName;
            entry.fileUrl = QUrl::fromLocalFile(entry.filePath);
            entry.fileKind = QStringLiteral("Image");
            entry.fileModified = QDateTime::fromSecsSinceEpoch(1700000000);
            entries.append(entry);
        }
        client.completeList(navigation.navigateTo(QStringLiteral("/fixture")), entries);
        QCoreApplication::processEvents();
        qmlRegisterSingletonInstance<AppStateFacade>("Astrea.Explorer.Native", 1, 0, "NativeAppState", &facade);
        engine.addImportPath(QStringLiteral(ASTREA_EXPLORER_RUNTIME_ROOT));
        engine.addImageProvider(QStringLiteral("astrea-thumbnails"),
            new Astrea::Explorer::Native::Runtime::ThumbnailImageProvider);
        QQmlComponent component(&engine, QUrl::fromLocalFile(QStringLiteral(ASTREA_EXPLORER_RUNTIME_ROOT "/Apps/Explorer/components/views/FileIconView.qml")));
        if (!component.isReady()) {
            error = component.errorString();
            return nullptr;
        }
        object.reset(component.create());
        auto *view = qobject_cast<QQuickItem *>(object.get());
        if (!view) {
            error = component.errorString();
            return nullptr;
        }
        window.resize(600, 400);
        view->setParentItem(window.contentItem());
        view->setSize(QSizeF(600, 400));
        window.show();
        return view;
    }
};
}

class IconViewRuntimeTest final : public QObject {
    Q_OBJECT
private slots:
    void largeDateGroupHasBoundedLiveTilesDuringScroll();
    void thumbnailArrivalPreservesExistingTile();
};

void IconViewRuntimeTest::largeDateGroupHasBoundedLiveTilesDuringScroll()
{
    QTest::failOnWarning(QRegularExpression(QStringLiteral(".*Failed to get image from provider.*")));
    ViewFixture fixture;
    auto *view = fixture.load(1000);
    QVERIFY2(view, qPrintable(fixture.error));
    QVERIFY(QTest::qWaitForWindowExposed(&fixture.window));
    QTRY_VERIFY(!tiles(view).isEmpty());
    const int initialCount = tiles(view).size();
    qInfo() << "Live tiles for 1000 files:" << initialCount;
    QVERIFY2(initialCount < 300, qPrintable(QStringLiteral("Created %1 tiles for a 600x400 viewport").arg(initialCount)));
    auto *surface = scrollSurface(view);
    QVERIFY(surface);
    int peakCount = initialCount;
    for (int i = 0; i < 8; ++i) {
        const qreal bottom = surface->property("contentHeight").toReal() - surface->height();
        surface->setProperty("contentY", i % 2 ? 0 : bottom);
        QTest::qWait(20);
        peakCount = qMax(peakCount, int(tiles(view).size()));
        QVERIFY2(tiles(view).size() < 500, qPrintable(QString::number(tiles(view).size())));
    }
    qInfo() << "Peak live tiles during rapid scrolling:" << peakCount;
    for (auto *tile : tiles(view)) {
        const int index = tile->property("itemSourceIndex").toInt();
        QCOMPARE(tile->property("itemPath").toString(), fixture.model.get(index).value(QStringLiteral("filePath")).toString());
    }
}

void IconViewRuntimeTest::thumbnailArrivalPreservesExistingTile()
{
    QTest::failOnWarning(QRegularExpression(QStringLiteral(".*Failed to get image from provider.*")));
    ViewFixture fixture;
    auto *view = fixture.load(30);
    QVERIFY2(view, qPrintable(fixture.error));
    QVERIFY(QTest::qWaitForWindowExposed(&fixture.window));
    QTRY_VERIFY(!tiles(view).isEmpty());
    QPointer<QQuickItem> first;
    for (auto *tile : tiles(view)) {
        if (tile->property("itemSourceIndex").toInt() == 0)
            first = tile;
    }
    QVERIFY(first);
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    QImage image(16, 16, QImage::Format_ARGB32);
    image.fill(Qt::red);
    const auto file = directory.filePath(QStringLiteral("preview # %.png"));
    QVERIFY(image.save(file));
    const auto url = QUrl::fromLocalFile(file);
    QVERIFY(fixture.model.updatePreview(QStringLiteral("/fixture/file-0.jpg"), url, fixture.model.generation()));
    QTest::qWait(50);
    QVERIFY2(first, "Thumbnail arrival destroyed the existing tile");
    QTRY_COMPARE(first->property("livePreviewUrl").toString(), url.toString());
    QQuickItem *preview = nullptr;
    QTRY_VERIFY((preview = thumbnailImage(first)) != nullptr);
    QTRY_COMPARE(preview->property("status").toInt(), 1); // Image.Ready
}

QTEST_MAIN(IconViewRuntimeTest)
#include "tst_icon_view_runtime.moc"
