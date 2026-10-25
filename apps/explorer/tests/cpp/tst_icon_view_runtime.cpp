#include <QImage>
#include <QGuiApplication>
#include <QScopeGuard>
#include <QStyleHints>
#include <QWheelEvent>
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

    QQuickItem *load(int count, const QString &viewFile = QStringLiteral("FileIconView.qml"))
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
}

class IconViewRuntimeTest final : public QObject {
    Q_OBJECT
private slots:
    void largeDateGroupHasBoundedLiveTilesDuringScroll();
    void thumbnailArrivalPreservesExistingTile();
    void navigationDoesNotShowEmptyTiles();
    void rightClickSelectsOnlyTarget_data();
    void rightClickSelectsOnlyTarget();
    void mouseSelectsFile_data();
    void mouseSelectsFile();
    void wheelUsesSystemDefaults_data();
    void wheelUsesSystemDefaults();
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
