#include <QElapsedTimer>
#include <QImage>
#include <QGuiApplication>
#include <QScopeGuard>
#include <QStyleHints>
#include <QWheelEvent>
#include <QPointer>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQmlExpression>
#include <QQuickItem>
#include <QQuickWindow>
#include <QTemporaryDir>
#include <QtTest>
#include <memory>

#include <private/qquickpixmap_p.h>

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

QQuickItem *contextMenuItem(QQuickItem *root)
{
    if (root->metaObject()->indexOfProperty("menuOwner") >= 0)
        return root;
    for (auto *child : root->childItems()) {
        if (auto *menu = contextMenuItem(child))
            return menu;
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

// Image-like items in depth-first order. Each tile's theme fallback precedes its preview.
QList<QQuickItem *> imageItems(QQuickItem *root)
{
    QList<QQuickItem *> result;
    if (root->inherits("QQuickImage"))
        result.append(root);
    for (auto *child : root->childItems())
        result.append(imageItems(child));
    return result;
}

QUrl writePng(const QTemporaryDir &directory, const QString &name, Qt::GlobalColor color)
{
    QImage image(16, 16, QImage::Format_ARGB32);
    image.fill(color);
    const auto file = directory.filePath(name);
    return image.save(file) ? QUrl::fromLocalFile(file) : QUrl();
}

QVector<DirectoryEntry> fixtureEntries(int count)
{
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
    return entries;
}

// Two date groups ("Ontem" and "Ultimos 7 dias") so the grid has section headers.
QVector<DirectoryEntry> datedEntries(int count)
{
    QVector<DirectoryEntry> entries;
    const auto now = QDateTime::currentDateTime();
    for (int i = 0; i < count; ++i) {
        DirectoryEntry entry;
        entry.fileName = QStringLiteral("doc-%1.txt").arg(i);
        entry.filePath = QStringLiteral("/fixture/") + entry.fileName;
        entry.fileUrl = QUrl::fromLocalFile(entry.filePath);
        entry.fileKind = QStringLiteral("Text");
        entry.fileModified = i % 2 ? now.addDays(-1) : now.addDays(-3);
        entries.append(entry);
    }
    return entries;
}

// Source indexes of the tiles currently inside the scroll viewport.
QList<int> visibleSourceIndexes(QQuickItem *view)
{
    QList<int> result;
    auto *surface = scrollSurface(view);
    if (!surface)
        return result;
    for (auto *tile : tiles(view)) {
        const qreal y = tile->mapToItem(surface, 0, 0).y();
        if (y + tile->height() <= 0 || y >= surface->height())
            continue;
        result.append(tile->property("itemSourceIndex").toInt());
    }
    return result;
}

QQuickItem *tileForIndex(QQuickItem *root, int sourceIndex)
{
    for (auto *tile : tiles(root)) {
        if (tile->property("itemSourceIndex").toInt() == sourceIndex)
            return tile;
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

    QQuickItem *load(int count, const QString &viewFile = QStringLiteral("FileIconView.qml"))
    {
        return loadEntries(fixtureEntries(count), viewFile);
    }

    QQuickItem *loadEntries(const QVector<DirectoryEntry> &entries, const QString &viewFile = QStringLiteral("FileIconView.qml"))
    {
        navigation.setSortField(QStringLiteral("date"));
        client.completeList(navigation.navigateTo(QStringLiteral("/fixture")), entries);
        QCoreApplication::processEvents();
        qmlRegisterSingletonInstance<AppStateFacade>("Astrea.Explorer.Native", 1, 0, "NativeAppState", &facade);
        engine.addImportPath(QStringLiteral(ASTREA_EXPLORER_RUNTIME_ROOT));
        engine.addImageProvider(QStringLiteral("astrea-thumbnails"),
            new Astrea::Explorer::Native::Runtime::ThumbnailImageProvider);
        QQmlComponent component(&engine, QUrl::fromLocalFile(QStringLiteral(ASTREA_EXPLORER_RUNTIME_ROOT "/Apps/Explorer/components/views/") + viewFile));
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

void resizeView(ViewFixture &fixture, QQuickItem *view, int width, int height)
{
    fixture.window.resize(width, height);
    view->setSize(QSizeF(width, height));
    QCoreApplication::processEvents();
    QTest::qWait(30);
}

// Enters a child folder, resizes the window while the child is shown, then returns
// to the parent: first the cached restore, then the backend refresh that follows it.
void resizeInChildThenReturn(ViewFixture &fixture, QQuickItem *view, const QVector<DirectoryEntry> &parentEntries,
                             int width, int height)
{
    const auto childRequest = fixture.navigation.navigateTo(QStringLiteral("/fixture/child"));
    fixture.client.completeList(childRequest, fixtureEntries(2));
    QTest::qWait(30);
    resizeView(fixture, view, width, height);
    const auto backRequest = fixture.navigation.navigateTo(QStringLiteral("/fixture"));
    QCoreApplication::processEvents();
    QTest::qWait(30);
    fixture.client.completeList(backRequest, parentEntries);
    QTest::qWait(60);
}

// Layout facts for the icon grid after a return. Tile y values are in the grid viewport.
struct GridState {
    qreal contentY = 0;
    qreal originY = 0;
    qreal contentHeight = 0;
    qreal height = 0;
    qreal topVisibleTileY = 0;
    qreal bottomTileY = 0;
};

GridState gridState(QQuickItem *view)
{
    GridState state;
    auto *surface = scrollSurface(view);
    if (!surface)
        return state;
    state.contentY = surface->property("contentY").toReal();
    state.originY = surface->property("originY").toReal();
    state.contentHeight = surface->property("contentHeight").toReal();
    state.height = surface->height();
    state.topVisibleTileY = 1e9;
    for (auto *tile : tiles(view)) {
        const qreal y = tile->mapToItem(surface, 0, 0).y();
        if (y + tile->height() <= 0 || y >= state.height)
            continue;
        state.topVisibleTileY = qMin(state.topVisibleTileY, y);
        state.bottomTileY = qMax(state.bottomTileY, y + tile->height());
    }
    return state;
}

}

class IconViewRuntimeTest final : public QObject {
    Q_OBJECT
private slots:
    void themeRasterMatchesFinalPhysicalSizeAfterResize();
    void largeDateGroupHasBoundedLiveTilesDuringScroll();
    void thumbnailArrivalPreservesExistingTile();
    void returningToCachedFolderKeepsThumbnailsReady();
    void sidebarReturnBetweenWarmFoldersKeepsEveryPreview_data();
    void sidebarReturnBetweenWarmFoldersKeepsEveryPreview();
    void diskCachedThumbnailIsReadyWithoutThemeFrame_data();
    void diskCachedThumbnailIsReadyWithoutThemeFrame();
    void returningAfterResizeKeepsGridAtTop();
    void returningAfterResizeKeepsLongGridInRange();
    void returningToWindowedKeepsGridAtTop();
    void previewUpgradeKeepsThumbnailVisible();
    void disablingThumbnailsImmediatelyShowsThemeIcon_data();
    void disablingThumbnailsImmediatelyShowsThemeIcon();
    void previewDoesNotCarryOverToAnotherFile();
    void navigationDoesNotShowEmptyTiles();
    void rightClickSelectsOnlyTarget_data();
    void rightClickSelectsOnlyTarget();
    void mouseSelectsFile_data();
    void mouseSelectsFile();
    void backgroundRightClickOpensFolderMenu_data();
    void backgroundRightClickOpensFolderMenu();
    void backgroundLeftClickClearsSelection_data();
    void backgroundLeftClickClearsSelection();
    void wheelUsesSystemDefaults_data();
    void wheelUsesSystemDefaults();
    void firstScreenPreviewsSettleAfterVisiblePreviewsAndLatch();
    void coldNavigationStaysUnreadyUntilFirstScreenIsComplete();
};

void IconViewRuntimeTest::themeRasterMatchesFinalPhysicalSizeAfterResize()
{
    ViewFixture fixture;
    auto *view = fixture.load(3);
    QVERIFY2(view, qPrintable(fixture.error));
    QVERIFY(QTest::qWaitForWindowExposed(&fixture.window));
    qInfo() << "Raster test DPR:" << fixture.window.devicePixelRatio();
    const auto findIcon = [](QQuickItem *item, const auto &recurse) -> QQuickItem * {
        if (item->metaObject()->indexOfProperty("thumbnailSource") >= 0)
            return item;
        for (auto *child : item->childItems()) {
            if (auto *found = recurse(child, recurse))
                return found;
        }
        return nullptr;
    };
    QPointer<QQuickItem> icon;
    QTRY_VERIFY((icon = findIcon(view, findIcon)) != nullptr);
    const auto expectedSize = [&] {
        return QSize(qCeil(icon->width() * fixture.window.devicePixelRatio()),
                     qCeil(icon->height() * fixture.window.devicePixelRatio()));
    };
    QTRY_COMPARE(icon->property("sourceSize").toSize(), expectedSize());
    const QSize previous = icon->property("sourceSize").toSize();
    // Keep resizing for longer than one debounce interval. Raster requests
    // must stay stable until the final geometry has settled.
    for (int step = 1; step <= 6; ++step) {
        resizeView(fixture, view, 600 + step * 2, 400);
        QVERIFY(icon);
        QCOMPARE(icon->property("sourceSize").toSize(), previous);
    }
    QTRY_COMPARE(icon->property("sourceSize").toSize(), expectedSize());
    QVERIFY(icon->property("sourceSize").toSize() != previous);
}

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

void IconViewRuntimeTest::returningToCachedFolderKeepsThumbnailsReady()
{
    QTest::failOnWarning(QRegularExpression(QStringLiteral(".*Failed to get image from provider.*")));
    ViewFixture fixture;
    auto *view = fixture.load(3);
    QVERIFY2(view, qPrintable(fixture.error));
    QVERIFY(QTest::qWaitForWindowExposed(&fixture.window));
    QTRY_VERIFY(!tiles(view).isEmpty());
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    QImage image(16, 16, QImage::Format_ARGB32);
    image.fill(Qt::red);
    const auto file = directory.filePath(QStringLiteral("preview.png"));
    QVERIFY(image.save(file));
    const auto url = QUrl::fromLocalFile(file);
    QVERIFY(fixture.model.updatePreview(QStringLiteral("/fixture/file-0.jpg"), url, fixture.model.generation()));
    QQuickItem *firstPreview = nullptr;
    QTRY_VERIFY((firstPreview = tileForIndex(view, 0) ? thumbnailImage(tileForIndex(view, 0)) : nullptr));
    QTRY_COMPARE(firstPreview->property("status").toInt(), 1); // Image.Ready

    DirectoryEntry folder;
    folder.fileName = QStringLiteral("other-folder");
    folder.filePath = QStringLiteral("/other/other-folder");
    folder.fileUrl = QUrl::fromLocalFile(folder.filePath);
    folder.fileIsDir = true;
    fixture.client.completeList(fixture.navigation.navigateTo(QStringLiteral("/other")), {folder});
    QTRY_COMPARE(tiles(view).size(), 1);

    // Qt's own pixmap cache only keeps a small budget of unreferenced thumbnails.
    // Drop them so the return must be satisfied by the provider's decoded cache.
    QQuickPixmap::purgeCache();
    // Returning is served from the directory cache; the backend list stays pending for the refresh step.
    const auto request = fixture.navigation.navigateTo(QStringLiteral("/fixture"));
    QCoreApplication::processEvents();
    QQuickItem *returned = tileForIndex(view, 0);
    QVERIFY2(returned, "Cached folder did not repopulate in one event pass");
    QQuickItem *preview = thumbnailImage(returned);
    QVERIFY(preview);
    // A cached thumbnail must decode synchronously so the fallback icon never shows.
    QVERIFY2(!preview->property("asynchronous").toBool(), "Cached thumbnail was requested asynchronously");
    QCOMPARE(preview->property("status").toInt(), 1); // Image.Ready

    QPointer<QQuickItem> stableTile(returned);
    fixture.client.completeList(request, fixtureEntries(3));
    QTest::qWait(20); // Lets deferred delegate deletion run if the refresh recreated rows.
    QVERIFY2(stableTile, "Backend refresh recreated the thumbnail tile");
    QCOMPARE(tileForIndex(view, 0), stableTile.data());
    QCOMPARE(thumbnailImage(stableTile)->property("status").toInt(), 1);
}

void IconViewRuntimeTest::diskCachedThumbnailIsReadyWithoutThemeFrame_data()
{
    QTest::addColumn<QString>("viewFile");
    QTest::newRow("icons") << QStringLiteral("FileIconView.qml");
    QTest::newRow("list") << QStringLiteral("FileListView.qml");
}

void IconViewRuntimeTest::diskCachedThumbnailIsReadyWithoutThemeFrame()
{
    QFETCH(QString, viewFile);
    QTemporaryDir directory;
    auto url = writePng(directory, QStringLiteral("page.png"), Qt::blue);
    url.setQuery(QStringLiteral("sourceVersion=123:42&cacheTier=large"));
    auto entry = fixtureEntries(1).first();
    entry.fileName = QStringLiteral("document.pdf");
    entry.filePath = QStringLiteral("/fixture/document.pdf");
    entry.filePreviewUrl = url;
    entry.filePreviewTier = QStringLiteral("large");
    ViewFixture fixture;
    auto *view = fixture.loadEntries({entry}, viewFile);
    QVERIFY2(view, qPrintable(fixture.error));
    QCoreApplication::processEvents();
    QQuickItem *tile = tileForIndex(view, 0);
    QVERIFY(tile);
    QQuickItem *preview = thumbnailImage(tile);
    // Grid and list must use the shared provider and bounded disk-cache path.
    QVERIFY(preview);
    QVERIFY2(!preview->property("asynchronous").toBool(), "Cached PDF was queued behind asynchronous original decodes");
    QCOMPARE(preview->property("status").toInt(), 1);
    const auto away = fixture.navigation.navigateTo(QStringLiteral("/other"));
    auto folder = fixtureEntries(1).first(); folder.filePath = QStringLiteral("/other/folder"); folder.fileIsDir = true;
    fixture.client.completeList(away, {folder});
    QCoreApplication::processEvents();
    QQuickPixmap::purgeCache();
    { Astrea::Explorer::Native::Runtime::ThumbnailImageProvider evict(0); }
    Astrea::Explorer::Native::Runtime::ThumbnailImageProvider restoreBudget;
    QVERIFY(!Astrea::Explorer::Native::Runtime::ThumbnailImageProvider::contains(url, QSize(128, 128)));
    fixture.navigation.navigateTo(QStringLiteral("/fixture"));
    QCoreApplication::processEvents();
    tile = tileForIndex(view, 0); QVERIFY(tile);
    preview = thumbnailImage(tile); QVERIFY(preview);
    QVERIFY(!preview->property("asynchronous").toBool());
    QCOMPARE(preview->property("status").toInt(), 1);
}

void IconViewRuntimeTest::sidebarReturnBetweenWarmFoldersKeepsEveryPreview_data()
{
    QTest::addColumn<QString>("viewFile");
    QTest::newRow("icons") << QStringLiteral("FileIconView.qml");
    QTest::newRow("list") << QStringLiteral("FileListView.qml");
}

void IconViewRuntimeTest::sidebarReturnBetweenWarmFoldersKeepsEveryPreview()
{
    QFETCH(QString, viewFile);
    QTemporaryDir directory;
    auto first = fixtureEntries(12);
    auto second = fixtureEntries(12);
    for (int i = 0; i < first.size(); ++i) {
        auto a = writePng(directory, QStringLiteral("a-%1.png").arg(i), Qt::red);
        auto b = writePng(directory, QStringLiteral("b-%1.png").arg(i), Qt::blue);
        a.setQuery(QStringLiteral("cacheTier=large"));
        b.setQuery(QStringLiteral("cacheTier=large"));
        first[i].filePreviewUrl = a;
        first[i].filePreviewTier = QStringLiteral("large");
        second[i].filePath = QStringLiteral("/alternate/") + second[i].fileName;
        second[i].fileUrl = QUrl::fromLocalFile(second[i].filePath);
        second[i].filePreviewUrl = b;
        second[i].filePreviewTier = QStringLiteral("large");
    }
    ViewFixture fixture;
    auto *view = fixture.loadEntries(first, viewFile);
    QVERIFY2(view, qPrintable(fixture.error));
    QVERIFY(QTest::qWaitForWindowExposed(&fixture.window));
    const auto visibleFiles = [&]() {
        QList<QQuickItem *> result;
        auto *surface = scrollSurface(view);
        if (!surface) return result;
        for (auto *tile : tiles(view)) {
            const int index = tile->property("itemSourceIndex").toInt();
            if (!tile->isVisible() || index < 0 || index >= fixture.model.count()) continue;
            // ListView can retain removed delegates pending cleanup or reuse.
            if (tile->property("itemPath").toString() != fixture.model.get(index).value(QStringLiteral("filePath")).toString()) continue;
            const auto pos = tile->mapToItem(surface, 0, 0);
            if (pos.y() + tile->height() > 0 && pos.y() < surface->height()) result.append(tile);
        }
        return result;
    };
    const auto allVisibleReady = [&]() {
        const auto files = visibleFiles();
        if (files.isEmpty()) return false;
        for (auto *tile : files) {
            const int i = tile->property("itemSourceIndex").toInt();
            auto *image = tile ? thumbnailImage(tile) : nullptr;
            if (!image || image->property("status").toInt() != 1
                || !tile->property("previewShown").toBool() || !image->isVisible()) return false;
            const auto expectedFile = fixture.model.get(i);
            if (tile->property("itemPath").toString() != expectedFile.value(QStringLiteral("filePath")).toString()) return false;
            const QUrl expectedSource(QStringLiteral("image://astrea-thumbnails/") + QString::fromLatin1(
                QUrl::toPercentEncoding(expectedFile.value(QStringLiteral("filePreviewUrl")).toUrl().toString())));
            if (image->property("source").toUrl() != expectedSource) return false;
        }
        return true;
    };
    QTRY_VERIFY_WITH_TIMEOUT(allVisibleReady(), 1500);
    const auto sidebarNavigate = [&](const QString &path) {
        // Sidebar.qml calls this same imported singleton method.
        QQmlExpression navigate(qmlContext(view), view,
            QStringLiteral("AppState.navigateTo('%1')").arg(path));
        const QVariant result = navigate.evaluate();
        if (navigate.hasError()) qWarning() << navigate.error();
        return result.toULongLong();
    };
    const auto away = sidebarNavigate(QStringLiteral("/alternate"));
    QVERIFY(away != 0);
    fixture.client.completeList(away, second);
    QCOMPARE(fixture.navigation.currentPath(), QStringLiteral("/alternate"));
    QTRY_VERIFY(fixture.model.get(0).value(QStringLiteral("filePath")).toString().startsWith(QStringLiteral("/alternate/")));
    QTRY_VERIFY_WITH_TIMEOUT(allVisibleReady(), 1500);
    const auto back = sidebarNavigate(QStringLiteral("/fixture"));
    QVERIFY(back != 0);
    QTest::qWait(100);
    QString details;
    for (auto *tile : visibleFiles()) {
        const int i = tile->property("itemSourceIndex").toInt();
        auto *image = tile ? thumbnailImage(tile) : nullptr;
        if (tile && (!image || !image->isVisible())) {
            details += QStringLiteral("row%1 status=%2 path=%3 shown=%4 source=%5\n")
                .arg(i).arg(image ? image->property("status").toInt() : -1)
                .arg(tile->property("itemPath").toString(), tile->property("shownPreviewPath").toString(),
                     image ? image->property("source").toString() : QString());
        }
    }
    QVERIFY2(allVisibleReady(), qPrintable(details));
    fixture.client.completeList(back, first);
    QTest::qWait(100);
    QVERIFY(allVisibleReady());
}

void IconViewRuntimeTest::returningAfterResizeKeepsGridAtTop()
{
    // A short folder grown to fullscreen, then returned to: it must sit at the top, not be pushed down.
    ViewFixture fixture;
    const auto parent = datedEntries(8);
    auto *view = fixture.loadEntries(parent);
    QVERIFY2(view, qPrintable(fixture.error));
    QVERIFY(QTest::qWaitForWindowExposed(&fixture.window));
    QTRY_COMPARE(tiles(view).size(), 8);

    resizeInChildThenReturn(fixture, view, parent, 1920, 1080);

    const auto state = gridState(view);
    qInfo() << "small windowed->fullscreen: contentY" << state.contentY << "originY" << state.originY
            << "contentHeight" << state.contentHeight << "height" << state.height
            << "topVisibleTileY" << state.topVisibleTileY << "bottomTileY" << state.bottomTileY;
    QCOMPARE(tiles(view).size(), 8);
    QCOMPARE(state.contentY, state.originY);
    QVERIFY2(state.topVisibleTileY >= 0 && state.topVisibleTileY < 40,
             qPrintable(QStringLiteral("First row starts at y=%1, expected near the top").arg(state.topVisibleTileY)));
    QVERIFY2(state.bottomTileY <= state.height,
             qPrintable(QStringLiteral("Last row ends at y=%1, beyond the viewport %2").arg(state.bottomTileY).arg(state.height)));
}

void IconViewRuntimeTest::returningToWindowedKeepsGridAtTop()
{
    // Reverse direction: a short folder left fullscreen, returned to after the window shrinks.
    ViewFixture fixture;
    const auto parent = datedEntries(8);
    auto *view = fixture.loadEntries(parent);
    QVERIFY2(view, qPrintable(fixture.error));
    QVERIFY(QTest::qWaitForWindowExposed(&fixture.window));
    QTRY_COMPARE(tiles(view).size(), 8);

    resizeView(fixture, view, 1920, 1080);
    resizeInChildThenReturn(fixture, view, parent, 600, 400);

    const auto state = gridState(view);
    qInfo() << "small fullscreen->windowed: contentY" << state.contentY << "originY" << state.originY
            << "contentHeight" << state.contentHeight << "height" << state.height
            << "topVisibleTileY" << state.topVisibleTileY << "bottomTileY" << state.bottomTileY;
    QCOMPARE(state.contentY, state.originY);
    QVERIFY2(state.topVisibleTileY >= 0 && state.topVisibleTileY < 40,
             qPrintable(QStringLiteral("First row starts at y=%1, expected near the top").arg(state.topVisibleTileY)));
}

void IconViewRuntimeTest::returningAfterResizeKeepsLongGridInRange()
{
    // A long folder scrolled partway, grown to fullscreen, then returned to: the restored
    // offset must lie inside the new scroll range and leave no gap above the first visible row.
    ViewFixture fixture;
    const auto parent = datedEntries(200);
    auto *view = fixture.loadEntries(parent);
    QVERIFY2(view, qPrintable(fixture.error));
    QVERIFY(QTest::qWaitForWindowExposed(&fixture.window));
    QTRY_VERIFY(!tiles(view).isEmpty());
    auto *surface = scrollSurface(view);
    QVERIFY(surface);
    // Let the initial scroll restore finish first, so it cannot overwrite the offset set below.
    QTest::qWait(50);
    surface->setProperty("contentY", 1500.0);
    QTest::qWait(30);

    resizeInChildThenReturn(fixture, view, parent, 1920, 1080);

    const auto state = gridState(view);
    qInfo() << "long windowed->fullscreen: contentY" << state.contentY << "originY" << state.originY
            << "contentHeight" << state.contentHeight << "height" << state.height
            << "topVisibleTileY" << state.topVisibleTileY << "bottomTileY" << state.bottomTileY;
    const qreal maxY = state.originY + qMax(0.0, state.contentHeight - state.height);
    QVERIFY2(state.contentY >= state.originY - 0.5,
             qPrintable(QStringLiteral("contentY %1 is above originY %2").arg(state.contentY).arg(state.originY)));
    QVERIFY2(state.contentY <= maxY + 0.5,
             qPrintable(QStringLiteral("contentY %1 is past the scroll range end %2").arg(state.contentY).arg(maxY)));
    QVERIFY2(state.topVisibleTileY < 2 * tiles(view).first()->height(),
             qPrintable(QStringLiteral("Blank gap above first visible row: y=%1").arg(state.topVisibleTileY)));
}

void IconViewRuntimeTest::previewUpgradeKeepsThumbnailVisible()
{
    QTest::failOnWarning(QRegularExpression(QStringLiteral(".*Failed to get image from provider.*")));
    // Counts every time the theme fallback or the preview hides or shows during the upgrade.
    int fallbackShown = 0;
    int previewHidden = 0;
    ViewFixture fixture;
    auto *view = fixture.load(3);
    QVERIFY2(view, qPrintable(fixture.error));
    QVERIFY(QTest::qWaitForWindowExposed(&fixture.window));
    QTRY_VERIFY(tileForIndex(view, 0));
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const auto directUrl = writePng(directory, QStringLiteral("direct.png"), Qt::red);
    const auto thumbUrl = writePng(directory, QStringLiteral("thumbnail.png"), Qt::blue);
    QVERIFY(directUrl.isValid());
    QVERIFY(thumbUrl.isValid());
    const auto path = QStringLiteral("/fixture/file-0.jpg");
    QVERIFY(fixture.model.updatePreview(path, directUrl, fixture.model.generation()));
    QTRY_VERIFY(tileForIndex(view, 0) && imageItems(tileForIndex(view, 0)).size() == 2);
    QTRY_COMPARE(imageItems(tileForIndex(view, 0)).value(1)->property("status").toInt(), 1); // Image.Ready

    QQuickItem *tile = tileForIndex(view, 0);
    QQuickItem *fallback = imageItems(tile).value(0);
    QQuickItem *thumb = imageItems(tile).value(1);
    QVERIFY(fallback);
    QVERIFY(thumb);
    QObject::connect(fallback, &QQuickItem::visibleChanged, this, [&] { if (fallback->isVisible()) ++fallbackShown; });
    QObject::connect(thumb, &QQuickItem::visibleChanged, this, [&] { if (!thumb->isVisible()) ++previewHidden; });

    // The cache thumbnail replaces the direct preview for the same file. Until it is Ready,
    // the previous pixels must stay on screen and the theme fallback must never appear.
    QVERIFY(fixture.model.updatePreview(path, thumbUrl, fixture.model.generation()));
    QVERIFY2(!fallback->isVisible(), "Theme fallback showed right after the preview upgrade");
    bool upgraded = false;
    QElapsedTimer timer;
    timer.start();
    while (!upgraded && timer.elapsed() < 5000) {
        upgraded = thumb->property("status").toInt() == 1
                && thumb->property("source").toString().contains(QStringLiteral("thumbnail.png"));
        QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
        QTest::qWait(1);
    }
    QVERIFY2(upgraded, "Upgraded thumbnail never became ready");
    QCOMPARE(fallbackShown, 0);
    QCOMPARE(previewHidden, 0);
    QVERIFY(!fallback->isVisible());
    QVERIFY(thumb->isVisible());
}

void IconViewRuntimeTest::disablingThumbnailsImmediatelyShowsThemeIcon_data()
{
    QTest::addColumn<QString>("viewFile");
    QTest::newRow("icons") << QStringLiteral("FileIconView.qml");
    QTest::newRow("list") << QStringLiteral("FileListView.qml");
}

void IconViewRuntimeTest::disablingThumbnailsImmediatelyShowsThemeIcon()
{
    QFETCH(QString, viewFile);
    ViewFixture fixture;
    auto *view = fixture.load(3, viewFile);
    QVERIFY2(view, qPrintable(fixture.error));
    QVERIFY(QTest::qWaitForWindowExposed(&fixture.window));
    QTemporaryDir directory;
    const auto url = writePng(directory, QStringLiteral("thumbnail.png"), Qt::red);
    const auto path = QStringLiteral("/fixture/file-0.jpg");
    QVERIFY(fixture.model.updatePreview(path, url, fixture.model.generation()));
    QTRY_VERIFY(tileForIndex(view, 0) && imageItems(tileForIndex(view, 0)).size() >= 2);
    auto *tile = tileForIndex(view, 0);
    QQuickItem *fallback = nullptr;
    QQuickItem *thumb = nullptr;
    const auto locate = [&]() {
        for (auto *image : imageItems(tile)) {
            if (image->property("source").toString().contains(QStringLiteral("thumbnail.png"))) thumb = image;
            for (auto *ancestor = image->parentItem(); ancestor && ancestor != tile; ancestor = ancestor->parentItem()) {
                if (ancestor->metaObject()->indexOfProperty("thumbnailSource") >= 0) fallback = ancestor;
            }
        }
        return fallback && thumb;
    };
    QTRY_VERIFY_WITH_TIMEOUT(locate(), 1500);
    QTRY_COMPARE(thumb->property("status").toInt(), 1);
    QVERIFY(thumb->isVisible());
    QVERIFY(!fallback->isVisible());
    fixture.facade.setPreviewsEnabled(false);
    QCoreApplication::processEvents();
    QVERIFY2(fallback->isVisible(), "Disabling thumbnails left the file without an icon");
    QVERIFY(!thumb->isVisible());
    QVERIFY(thumb->property("source").toUrl().isEmpty());
    DirectoryEntry retained;
    QVERIFY(fixture.model.entryForPath(path, &retained));
    QCOMPARE(retained.filePreviewUrl, url); // presentation switch preserves cached metadata
    fixture.facade.setPreviewsEnabled(true);
    QTRY_VERIFY(thumb->isVisible());
    QVERIFY(!fallback->isVisible());
}

void IconViewRuntimeTest::previewDoesNotCarryOverToAnotherFile()
{
    QTest::failOnWarning(QRegularExpression(QStringLiteral(".*Failed to get image from provider.*")));
    ViewFixture fixture;
    auto *view = fixture.load(3);
    QVERIFY2(view, qPrintable(fixture.error));
    QVERIFY(QTest::qWaitForWindowExposed(&fixture.window));
    QTRY_VERIFY(tileForIndex(view, 0));
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const auto redUrl = writePng(directory, QStringLiteral("direct.png"), Qt::red);
    const auto greenUrl = writePng(directory, QStringLiteral("other-a.png"), Qt::green);
    QVERIFY(redUrl.isValid());
    QVERIFY(greenUrl.isValid());
    QVERIFY(fixture.model.updatePreview(QStringLiteral("/fixture/file-0.jpg"), redUrl, fixture.model.generation()));
    QTRY_VERIFY(tileForIndex(view, 0) && imageItems(tileForIndex(view, 0)).size() == 2);
    QTRY_COMPARE(imageItems(tileForIndex(view, 0)).value(1)->property("status").toInt(), 1); // Image.Ready

    // Row 0 now shows a different file whose preview is not decoded yet. The old file's
    // pixels must not be visible under the new path while that preview loads.
    const auto otherPath = QStringLiteral("/other/other-a.png");
    DirectoryEntry other;
    other.fileName = QStringLiteral("other-a.png");
    other.filePath = otherPath;
    other.fileUrl = QUrl::fromLocalFile(otherPath);
    other.fileKind = QStringLiteral("Image");
    other.fileModified = QDateTime::fromSecsSinceEpoch(1700000000);
    other.filePreviewUrl = greenUrl;
    fixture.client.completeList(fixture.navigation.navigateTo(QStringLiteral("/other")), {other});
    QTRY_COMPARE(tiles(view).size(), 1);

    bool shown = false;
    QElapsedTimer timer;
    timer.start();
    while (!shown && timer.elapsed() < 5000) {
        QQuickItem *tile = tileForIndex(view, 0);
        QVERIFY(tile);
        QCOMPARE(tile->property("itemPath").toString(), otherPath);
        QQuickItem *fallback = imageItems(tile).value(0);
        QQuickItem *thumb = imageItems(tile).value(1);
        QVERIFY(fallback);
        QVERIFY(thumb);
        if (thumb->isVisible()) {
            QVERIFY2(thumb->property("status").toInt() == 1
                     && thumb->property("source").toString().contains(QStringLiteral("other-a.png")),
                     "Previous file's preview stayed visible under the new file");
        } else {
            QVERIFY2(fallback->isVisible(), "Neither the preview nor the fallback was visible");
        }
        shown = thumb->isVisible();
        QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
        QTest::qWait(1);
    }
    QVERIFY2(shown, "New file's preview never became visible");
}

void IconViewRuntimeTest::navigationDoesNotShowEmptyTiles()
{
    ViewFixture fixture;
    auto *view = fixture.load(30);
    QVERIFY2(view, qPrintable(fixture.error));
    QVERIFY(QTest::qWaitForWindowExposed(&fixture.window));
    QVERIFY(!tiles(view).isEmpty());
    const auto request = fixture.navigation.navigateTo(QStringLiteral("/other"));
    QTest::qWait(30);
    for (auto *tile : tiles(view))
        QVERIFY2(!tile->property("itemPath").toString().isEmpty(), "Navigation left an empty placeholder tile on screen");
    DirectoryEntry entry;
    entry.fileName = QStringLiteral("new-folder");
    entry.filePath = QStringLiteral("/other/new-folder");
    entry.fileUrl = QUrl::fromLocalFile(entry.filePath);
    entry.fileIsDir = true;
    fixture.client.completeList(request, {entry});
    QTRY_COMPARE(tiles(view).size(), 1);
    QCOMPARE(tiles(view).first()->property("itemPath").toString(), entry.filePath);
}

void IconViewRuntimeTest::rightClickSelectsOnlyTarget_data()
{
    QTest::addColumn<QString>("viewFile");
    QTest::addColumn<bool>("alreadySelected");
    QTest::newRow("icons-new-target") << QStringLiteral("FileIconView.qml") << false;
    QTest::newRow("icons-preserve-multiple") << QStringLiteral("FileIconView.qml") << true;
    QTest::newRow("list-new-target") << QStringLiteral("FileListView.qml") << false;
    QTest::newRow("list-preserve-multiple") << QStringLiteral("FileListView.qml") << true;
}

void IconViewRuntimeTest::rightClickSelectsOnlyTarget()
{
    QFETCH(QString, viewFile);
    QFETCH(bool, alreadySelected);
    ViewFixture fixture;
    auto *view = fixture.load(30, viewFile);
    QVERIFY2(view, qPrintable(fixture.error));
    QVERIFY(QTest::qWaitForWindowExposed(&fixture.window));
    QTest::qWait(30);
    auto items = tiles(view);
    items.removeIf([](QQuickItem *item) { return item->property("itemPath").toString().isEmpty(); });
    QVERIFY(items.size() > 2);
    fixture.selection.selectByPath(items[0]->property("itemPath").toString());
    auto *target = items[1];
    if (alreadySelected)
        fixture.selection.handleSelection(target->property("itemName").toString(), target->property("itemSourceIndex").toInt(), true, false, false);
    const auto expected = alreadySelected ? fixture.selection.selectedPaths()
        : QStringList{target->property("itemPath").toString()};
    const auto point = target->mapToScene(QPointF(target->width() / 2, target->height() / 2)).toPoint();
    QTest::mousePress(&fixture.window, Qt::RightButton, Qt::ControlModifier, point);
    QCOMPARE(fixture.selection.selectedPaths(), expected);
    QTest::mouseRelease(&fixture.window, Qt::RightButton, Qt::ControlModifier, point);
}

void IconViewRuntimeTest::mouseSelectsFile_data()
{
    QTest::addColumn<QString>("viewFile");
    QTest::addColumn<Qt::MouseButton>("button");
    QTest::addColumn<bool>("scrolled");
    QTest::newRow("left-top") << QStringLiteral("FileIconView.qml") << Qt::LeftButton << false;
    QTest::newRow("right-top") << QStringLiteral("FileIconView.qml") << Qt::RightButton << false;
    QTest::newRow("left-scrolled") << QStringLiteral("FileIconView.qml") << Qt::LeftButton << true;
    QTest::newRow("right-scrolled") << QStringLiteral("FileIconView.qml") << Qt::RightButton << true;
    QTest::newRow("list-right-top") << QStringLiteral("FileListView.qml") << Qt::RightButton << false;
    QTest::newRow("list-right-scrolled") << QStringLiteral("FileListView.qml") << Qt::RightButton << true;
    QTest::newRow("list-left-scrolled") << QStringLiteral("FileListView.qml") << Qt::LeftButton << true;
}

void IconViewRuntimeTest::mouseSelectsFile()
{
    QFETCH(QString, viewFile);
    QFETCH(Qt::MouseButton, button);
    QFETCH(bool, scrolled);
    ViewFixture fixture;
    auto *view = fixture.load(1000, viewFile);
    QVERIFY2(view, qPrintable(fixture.error));
    QVERIFY(QTest::qWaitForWindowExposed(&fixture.window));
    auto *surface = scrollSurface(view);
    QVERIFY(surface);
    if (scrolled)
        surface->setProperty("contentY", 2500);
    QTest::qWait(60);
    QQuickItem *target = nullptr;
    QPoint point;
    for (auto *tile : tiles(view)) {
        const auto center = tile->mapToScene(QPointF(tile->width() / 2, tile->height() / 2));
        if (!tile->property("itemPath").toString().isEmpty() && center.y() > 40 && center.y() < 300) {
            target = tile;
            point = center.toPoint();
            break;
        }
    }
    QVERIFY(target);
    const auto path = target->property("itemPath").toString();
    QTest::mouseClick(&fixture.window, button, Qt::NoModifier, point);
    QCOMPARE(fixture.selection.selectedPaths(), QStringList{path});
}

void IconViewRuntimeTest::backgroundRightClickOpensFolderMenu_data()
{
    QTest::addColumn<QString>("viewFile");
    QTest::addColumn<int>("count");
    QTest::addColumn<QString>("mode");
    QTest::newRow("icons-below-content") << QStringLiteral("FileIconView.qml") << 3 << QStringLiteral("below");
    QTest::newRow("icons-beside-last-tile") << QStringLiteral("FileIconView.qml") << 3 << QStringLiteral("beside");
    // 997 is prime, so the last row is partial for any column count above one.
    QTest::newRow("icons-scrolled-beside-last-tile") << QStringLiteral("FileIconView.qml") << 997 << QStringLiteral("scrolled-beside");
    QTest::newRow("icons-scrolled-tile-is-not-background") << QStringLiteral("FileIconView.qml") << 997 << QStringLiteral("scrolled-tile");
    QTest::newRow("list-below-content") << QStringLiteral("FileListView.qml") << 3 << QStringLiteral("below");
}

void IconViewRuntimeTest::backgroundRightClickOpensFolderMenu()
{
    QFETCH(QString, viewFile);
    QFETCH(int, count);
    QFETCH(QString, mode);
    ViewFixture fixture;
    auto *view = fixture.load(count, viewFile);
    QVERIFY2(view, qPrintable(fixture.error));
    QVERIFY(QTest::qWaitForWindowExposed(&fixture.window));
    QTest::qWait(30);
    auto *surface = scrollSurface(view);
    QVERIFY(surface);
    if (mode.startsWith(QStringLiteral("scrolled")))
        surface->setProperty("contentY", surface->property("contentHeight").toReal() - surface->height());
    QTest::qWait(60);

    QPoint point;
    QString targetPath;
    if (mode == QStringLiteral("below")) {
        point = QPoint(300, 380);
    } else if (mode == QStringLiteral("scrolled-tile")) {
        for (auto *tile : tiles(view)) {
            const auto center = tile->mapToScene(QPointF(tile->width() / 2, tile->height() / 2));
            if (!tile->property("itemPath").toString().isEmpty() && center.y() > 40 && center.y() < 300) {
                targetPath = tile->property("itemPath").toString();
                point = center.toPoint();
                break;
            }
        }
        QVERIFY(!targetPath.isEmpty());
    } else {
        QQuickItem *last = nullptr;
        for (auto *tile : tiles(view)) {
            if (tile->property("itemPath").toString().isEmpty())
                continue;
            if (!last || tile->property("itemSourceIndex").toInt() > last->property("itemSourceIndex").toInt())
                last = tile;
        }
        QVERIFY(last);
        const auto center = last->mapToScene(QPointF(last->width() / 2, last->height() / 2));
        point = QPointF(center.x() + last->width(), center.y()).toPoint();
    }
    QVERIFY2(point.x() >= 0 && point.x() < fixture.window.width() && point.y() >= 0 && point.y() < fixture.window.height(),
             qPrintable(QStringLiteral("Click point %1,%2 is outside the window").arg(point.x()).arg(point.y())));

    auto *menu = contextMenuItem(view);
    QVERIFY(menu);
    QVERIFY(!menu->property("visible").toBool());
    QTest::mouseClick(&fixture.window, Qt::RightButton, Qt::NoModifier, point);
    QVERIFY2(menu->property("visible").toBool(), "Right-click did not open the context menu");
    if (targetPath.isEmpty()) {
        QCOMPARE(menu->property("itemPath").toString(), QStringLiteral("/fixture"));
        QVERIFY(menu->property("itemIsDir").toBool());
        QVERIFY(fixture.selection.selectedPaths().isEmpty());
    } else {
        QCOMPARE(menu->property("itemPath").toString(), targetPath);
        QCOMPARE(fixture.selection.selectedPaths(), QStringList{targetPath});
    }
}

void IconViewRuntimeTest::backgroundLeftClickClearsSelection_data()
{
    QTest::addColumn<QString>("viewFile");
    QTest::addColumn<bool>("scrolled");
    QTest::addColumn<int>("count");
    QTest::newRow("icons-beside-last-tile") << QStringLiteral("FileIconView.qml") << false << 3;
    QTest::newRow("icons-scrolled-beside-last-tile") << QStringLiteral("FileIconView.qml") << true << 997;
}

void IconViewRuntimeTest::backgroundLeftClickClearsSelection()
{
    QFETCH(QString, viewFile);
    QFETCH(bool, scrolled);
    QFETCH(int, count);
    ViewFixture fixture;
    auto *view = fixture.load(count, viewFile);
    QVERIFY2(view, qPrintable(fixture.error));
    QVERIFY(QTest::qWaitForWindowExposed(&fixture.window));
    QTest::qWait(30);
    auto *surface = scrollSurface(view);
    QVERIFY(surface);
    if (scrolled)
        surface->setProperty("contentY", surface->property("contentHeight").toReal() - surface->height());
    QTest::qWait(60);
    QQuickItem *last = nullptr;
    QQuickItem *first = nullptr;
    for (auto *tile : tiles(view)) {
        if (tile->property("itemPath").toString().isEmpty())
            continue;
        if (!last || tile->property("itemSourceIndex").toInt() > last->property("itemSourceIndex").toInt())
            last = tile;
        if (!first && tile->property("itemSourceIndex").toInt() == 0)
            first = tile;
    }
    QVERIFY(last);
    QVERIFY(first);
    fixture.selection.selectByPath(first->property("itemPath").toString());
    QCOMPARE(fixture.selection.selectedPaths().size(), 1);
    const auto center = last->mapToScene(QPointF(last->width() / 2, last->height() / 2));
    const auto point = QPointF(center.x() + last->width(), center.y()).toPoint();
    QTest::mouseClick(&fixture.window, Qt::LeftButton, Qt::NoModifier, point);
    QVERIFY(fixture.selection.selectedPaths().isEmpty());
}

void IconViewRuntimeTest::wheelUsesSystemDefaults_data()
{
    QTest::addColumn<QString>("viewFile");
    QTest::newRow("icons") << QStringLiteral("FileIconView.qml");
    QTest::newRow("list") << QStringLiteral("FileListView.qml");
}

void IconViewRuntimeTest::wheelUsesSystemDefaults()
{
    QFETCH(QString, viewFile);
    auto *hints = QGuiApplication::styleHints();
    const int previousLines = hints->wheelScrollLines();
    const auto restore = qScopeGuard([hints, previousLines] { hints->setWheelScrollLines(previousLines); });
    QList<qreal> distances;
    for (const int lines : {1, 5}) {
        hints->setWheelScrollLines(lines);
        ViewFixture fixture;
        auto *view = fixture.load(1000, viewFile);
        QVERIFY2(view, qPrintable(fixture.error));
        QVERIFY(QTest::qWaitForWindowExposed(&fixture.window));
        auto *surface = scrollSurface(view);
        QVERIFY(surface);
        QQmlComponent baseline(&fixture.engine);
        baseline.setData("import QtQuick\nListView {}", QUrl());
        QVERIFY2(baseline.isReady(), qPrintable(baseline.errorString()));
        std::unique_ptr<QObject> defaults(baseline.create());
        QVERIFY(defaults);
        QCOMPARE(surface->property("flickDeceleration"), defaults->property("flickDeceleration"));
        QCOMPARE(surface->property("maximumFlickVelocity"), defaults->property("maximumFlickVelocity"));
        QTest::qWait(50);
        const qreal before = surface->property("contentY").toReal();
        const QPointF local = surface->mapToScene(QPointF(surface->width() / 2, surface->height() / 2));
        QWheelEvent wheel(local, fixture.window.mapToGlobal(local.toPoint()), {}, QPoint(0, -120),
                          Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        QCoreApplication::sendEvent(&fixture.window, &wheel);
        QTRY_VERIFY(surface->property("contentY").toReal() > before);
        QTest::qWait(250);
        distances.append(surface->property("contentY").toReal() - before);
    }
    QVERIFY2(distances[1] > distances[0] * 1.5,
             qPrintable(QStringLiteral("1 line: %1; 5 lines: %2").arg(distances[0]).arg(distances[1])));

}

QTEST_MAIN(IconViewRuntimeTest)
#include "tst_icon_view_runtime.moc"

void IconViewRuntimeTest::firstScreenPreviewsSettleAfterVisiblePreviewsAndLatch()
{
    QTest::failOnWarning(QRegularExpression(QStringLiteral(".*Failed to get image from provider.*")));
    ViewFixture fixture;
    auto *view = fixture.load(60);
    QVERIFY2(view, qPrintable(fixture.error));
    QVERIFY(QTest::qWaitForWindowExposed(&fixture.window));
    QTRY_VERIFY(!visibleSourceIndexes(view).isEmpty());

    // Direct images owe their preview until its URL arrives, so the first screen is not settled yet.
    QVERIFY(!view->property("firstScreenPreviewsSettled").toBool());

    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QList<int> onScreen = visibleSourceIndexes(view);
    for (const int index : onScreen) {
        const QUrl url = writePng(directory, QStringLiteral("shot-%1.png").arg(index), Qt::red);
        QVERIFY(url.isValid());
        QVERIFY(fixture.model.updatePreview(
            QStringLiteral("/fixture/file-%1.jpg").arg(index), url, fixture.model.generation()));
    }
    // URLs are assigned, but the PNGs have not decoded yet, so the flag must still be false.
    QVERIFY(!view->property("firstScreenPreviewsSettled").toBool());

    QTRY_VERIFY_WITH_TIMEOUT(view->property("firstScreenPreviewsSettled").toBool(), 5000);

    // Latched: scrolling to tiles whose previews are still pending must not clear the flag.
    auto *surface = scrollSurface(view);
    QVERIFY(surface);
    surface->setProperty("contentY", surface->property("contentHeight").toReal());
    QTRY_VERIFY(visibleSourceIndexes(view) != onScreen);
    QTest::qWait(100);
    QVERIFY(view->property("firstScreenPreviewsSettled").toBool());
}

void IconViewRuntimeTest::coldNavigationStaysUnreadyUntilFirstScreenIsComplete()
{
    QTest::failOnWarning(QRegularExpression(QStringLiteral(".*Failed to get image from provider.*")));
    ViewFixture fixture;
    auto *view = fixture.load(30);
    QVERIFY2(view, qPrintable(fixture.error));
    QVERIFY(QTest::qWaitForWindowExposed(&fixture.window));
    QTRY_VERIFY(!visibleSourceIndexes(view).isEmpty());

    // Cold navigation: the old folder's tiles are cleared and the new listing is still in flight.
    const BackendRequestId request = fixture.navigation.navigateTo(QStringLiteral("/fixture/child"));
    QVERIFY(!fixture.facade.property("initialContentReady").toBool());
    QTRY_VERIFY(visibleSourceIndexes(view).isEmpty());
    QVERIFY(!view->property("firstScreenPreviewsSettled").toBool());

    // The listing names every icon, so the rows are complete as soon as they are applied.
    QVector<DirectoryEntry> entries = fixtureEntries(6);
    for (DirectoryEntry &entry : entries)
        entry.fileIconNames = {QStringLiteral("image-x-generic")};
    fixture.client.completeList(request, entries);
    QTRY_VERIFY(!visibleSourceIndexes(view).isEmpty());
    QVERIFY(fixture.facade.property("initialContentReady").toBool());
    // Visible direct images still owe a preview until their URLs arrive, so the first screen is not settled.
    QVERIFY(!view->property("firstScreenPreviewsSettled").toBool());

    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QList<int> onScreen = visibleSourceIndexes(view);
    for (const int index : onScreen) {
        const QUrl url = writePng(directory, QStringLiteral("cold-%1.png").arg(index), Qt::blue);
        QVERIFY(url.isValid());
        QVERIFY(fixture.model.updatePreview(
            QStringLiteral("/fixture/file-%1.jpg").arg(index), url, fixture.model.generation()));
    }
    QTRY_VERIFY_WITH_TIMEOUT(view->property("firstScreenPreviewsSettled").toBool(), 5000);

    // Every visible row shows its listed icon and every previewable tile shows its preview.
    const QList<int> finalScreen = visibleSourceIndexes(view);
    QVERIFY(!finalScreen.isEmpty());
    for (const int index : finalScreen) {
        QVERIFY(!fixture.model.data(fixture.model.index(index, 0),
            DirectoryModel::FileIconNamesRole).toStringList().isEmpty());
        QQuickItem *tile = tileForIndex(view, index);
        QVERIFY(tile);
        if (tile->property("isPreviewable").toBool())
            QVERIFY(tile->property("previewShown").toBool());
    }
}

