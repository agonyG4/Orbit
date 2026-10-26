#include <QByteArray>
#include <QFile>
#include <QFileInfo>
#include <QKeySequence>
#include <QMetaObject>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QTemporaryDir>
#include <QtTest>
#include <functional>
#include <memory>

#include "backend/fake_backend_client.h"
#include "backend/persistent_worker_transport.h"
#include "backend/rust_backend_client.h"
#include "controllers/app_state_facade.h"
#include "controllers/archive_controller.h"
#include "controllers/navigation_controller.h"
#include "controllers/selection_controller.h"
#include "models/directory_model.h"
#include "services/archive_operation_service.h"
#include "services/directory_watch_service.h"

using namespace Astrea::Explorer::Native::Backend;
using namespace Astrea::Explorer::Native::Services;

namespace {

QQuickItem *findItem(QQuickItem *root, const std::function<bool(QQuickItem *)> &matches)
{
    if (!root)
        return nullptr;
    if (matches(root))
        return root;
    for (auto *child : root->childItems()) {
        if (auto *found = findItem(child, matches))
            return found;
    }
    return nullptr;
}

bool hasProperty(QQuickItem *item, const char *name)
{
    return item->metaObject()->indexOfProperty(name) >= 0;
}

QQuickItem *tileForPath(QQuickItem *root, const QString &path)
{
    // The context menu root also exposes itemPath; tiles are the items without menuOwner.
    return findItem(root, [&](QQuickItem *item) {
        return hasProperty(item, "itemPath") && !hasProperty(item, "menuOwner")
            && item->property("itemPath").toString() == path
            && item->width() > 0 && item->height() > 0;
    });
}

QQuickItem *contextMenuRoot(QQuickItem *root)
{
    return findItem(root, [](QQuickItem *item) { return hasProperty(item, "menuOwner"); });
}

QQuickItem *compressMenuAction(QQuickItem *root)
{
    return findItem(root, [](QQuickItem *item) {
        return hasProperty(item, "hasSubmenu") && item->property("label").toString() == QStringLiteral("Compress");
    });
}

// The dialog is a Popup (a QObject, not an item); the menu declares it, so it is a descendant of the view.
QObject *compressDialog(QObject *root)
{
    return root ? root->findChild<QObject *>(QStringLiteral("compressArchiveDialog"), Qt::FindChildrenRecursively) : nullptr;
}

// Only the SDK Button exposes controlHeight; the file menu's own folder dialog has a look-alike button.
QQuickItem *dialogButton(QQuickItem *root, const QString &label)
{
    return findItem(root, [&](QQuickItem *item) {
        return hasProperty(item, "controlHeight") && hasProperty(item, "primary")
            && item->property("label").toString() == label && item->isVisible();
    });
}

// The name input is the only SDK SearchField with the search icon turned off in the sheet.
QQuickItem *archiveNameField(QQuickItem *root)
{
    return findItem(root, [](QQuickItem *item) {
        return hasProperty(item, "showSearchIcon") && hasProperty(item, "clearOnEscape")
            && !item->property("showSearchIcon").toBool();
    });
}

QPoint centerInWindow(QQuickItem *item)
{
    return item->mapToScene(QPointF(item->width() / 2, item->height() / 2)).toPoint();
}

QVector<DirectoryEntry> fixtureEntries(const QString &folder, int count)
{
    QVector<DirectoryEntry> entries;
    for (int i = 0; i < count; ++i) {
        DirectoryEntry entry;
        entry.fileName = QStringLiteral("file-%1.jpg").arg(i);
        entry.filePath = folder + QStringLiteral("/") + entry.fileName;
        entry.fileUrl = QUrl::fromLocalFile(entry.filePath);
        entry.fileKind = QStringLiteral("Image");
        entry.fileModified = QDateTime::fromSecsSinceEpoch(1700000000);
        entries.append(entry);
    }
    return entries;
}

ArchiveCapability capability(const QString &id, const QString &extension, const QString &label, bool create = true)
{
    ArchiveCapability result;
    result.id = id;
    result.label = label;
    result.extension = extension;
    result.createSupported = create;
    result.extractSupported = true;
    result.profiles = {QStringLiteral("fast"), QStringLiteral("balanced"), QStringLiteral("maximum")};
    result.createProvider = QStringLiteral("test-provider");
    result.extractProvider = QStringLiteral("test-provider");
    return result;
}

// Mirrors the backend's catalog order: zip, 7z, tar, tar.gz, tar.xz, tar.zst, then create-unsupported ones.
QVector<ArchiveCapability> backendCatalog()
{
    return {
        capability(QStringLiteral("zip"), QStringLiteral("zip"), QStringLiteral("ZIP")),
        capability(QStringLiteral("7z"), QStringLiteral("7z"), QStringLiteral("7Z")),
        capability(QStringLiteral("tar"), QStringLiteral("tar"), QStringLiteral("TAR")),
        capability(QStringLiteral("tar.gz"), QStringLiteral("tar.gz"), QStringLiteral("TAR.GZ")),
        capability(QStringLiteral("tar.xz"), QStringLiteral("tar.xz"), QStringLiteral("TAR.XZ")),
        capability(QStringLiteral("tar.zst"), QStringLiteral("tar.zst"), QStringLiteral("TAR.ZST")),
        capability(QStringLiteral("tar.bz2"), QStringLiteral("tar.bz2"), QStringLiteral("TAR.BZ2"), false),
        capability(QStringLiteral("rar"), QStringLiteral("rar"), QStringLiteral("RAR"), false),
    };
}

struct CompressFixture {
    FakeRustBackendClient client;
    DirectoryModel model;
    DirectoryWatchService watcher;
    NavigationController navigation {&client, &model, &watcher};
    SelectionController selection {&model};
    ArchiveOperationService archiveService {&client};
    ArchiveController archive {&archiveService, &navigation};
    AppStateFacade facade {dependencies()};
    QQmlEngine engine;
    QQuickWindow window;
    std::unique_ptr<QObject> object;
    QString error;
    QString folder = QStringLiteral("/fixture");
    int entryCount = 3;

    AppStateFacadeDependencies dependencies()
    {
        AppStateFacadeDependencies result;
        result.navigation = &navigation;
        result.selection = &selection;
        result.model = &model;
        result.archive = &archive;
        return result;
    }

    // Answers the capability request the controller currently has in flight.
    void completeCapabilities(const QVector<ArchiveCapability> &catalog)
    {
        QCOMPARE(client.archiveOperationRequests().constLast().kind, QStringLiteral("capabilities"));
        ArchiveOperationResult result;
        result.operation = QStringLiteral("capabilities");
        result.state = QStringLiteral("success");
        result.capabilities = catalog;
        client.completeArchiveOperation(archive.request(), result);
    }

    QQuickItem *loadView(const QString &viewFile)
    {
        navigation.setSortField(QStringLiteral("date"));
        client.completeList(navigation.navigateTo(folder), fixtureEntries(folder, entryCount));
        QCoreApplication::processEvents();
        qmlRegisterSingletonInstance<AppStateFacade>("Astrea.Explorer.Native", 1, 0, "NativeAppState", &facade);
        engine.addImportPath(QStringLiteral(ASTREA_EXPLORER_RUNTIME_ROOT));
        QQmlComponent component(&engine, QUrl::fromLocalFile(
            QStringLiteral(ASTREA_EXPLORER_RUNTIME_ROOT "/Apps/Explorer/components/views/") + viewFile));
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
        QTest::qWaitForWindowExposed(&window);
        QTest::qWait(60);
        return view;
    }

    // Right-click a file, then choose Compress from the menu. Returns the open dialog.
    QObject *openCompressDialog(QQuickItem *view, const QString &target)
    {
        auto *tile = tileForPath(view, target);
        if (!tile)
            return nullptr;
        QTest::mouseClick(&window, Qt::RightButton, Qt::NoModifier, centerInWindow(tile));
        auto *menu = contextMenuRoot(view);
        if (!menu || !menu->property("visible").toBool())
            return nullptr;
        QTest::qWait(30);
        auto *compress = compressMenuAction(view);
        if (!compress || !compress->property("actionEnabled").toBool())
            return nullptr;
        QTest::mouseClick(&window, Qt::LeftButton, Qt::NoModifier, centerInWindow(compress));
        QTest::qWait(260); // Let the 180ms sheet entrance finish before anything clicks inside it.
        return compressDialog(object.get());
    }

    // Clicks a text field, selects its content and types the new text with real key events.
    void replaceFieldText(QQuickItem *field, const QString &text)
    {
        window.requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(&window));
        QTest::mouseClick(&window, Qt::LeftButton, Qt::NoModifier, centerInWindow(field));
        QVERIFY(QString::fromLatin1(window.activeFocusItem()->metaObject()->className()).contains(QStringLiteral("TextField")));
        QTest::keySequence(&window, QKeySequence::SelectAll);
        QTest::keyClick(&window, Qt::Key_Backspace);
        for (const QChar c : text)
            QTest::keyClick(&window, c.toLatin1());
    }

    // Opens the format popup button and picks an option by its label, e.g. "7Z (.7z)".
    void pickFormat(const QString &label)
    {
        auto *select = findItem(window.contentItem(), [](QQuickItem *item) {
            return hasProperty(item, "options") && hasProperty(item, "selectedIndex");
        });
        QVERIFY2(select, "Format popup button not found");
        QTest::mouseClick(&window, Qt::LeftButton, Qt::NoModifier, centerInWindow(select));
        QTest::qWait(260);
        auto *option = findItem(window.contentItem(), [&](QQuickItem *item) {
            return hasProperty(item, "text") && item->isVisible()
                && item->property("text").toString() == label;
        });
        QVERIFY2(option, qPrintable(QStringLiteral("Popup option '%1' not visible").arg(label)));
        QTest::mouseClick(&window, Qt::LeftButton, Qt::NoModifier, centerInWindow(option));
        QTest::qWait(260); // The popup closes with a short transition; a click before it ends would hit the popup.
    }

    QQuickItem *nameField()
    {
        return archiveNameField(window.contentItem());
    }

    QQuickItem *createButton()
    {
        return dialogButton(window.contentItem(), QStringLiteral("Compress"));
    }

    QVariantList formatChoices(QObject *dialog)
    {
        return dialog->property("formatChoices").toList();
    }
};

} // namespace

class CompressDialogRuntimeTest final : public QObject
{
    Q_OBJECT

private slots:
    void compressFromContextMenuReachesBackend_data();
    void compressFromContextMenuReachesBackend();
    void dialogListsOnlyCreatableFormatsWithPlainDescriptions();
    void dialogBlocksDuplicateNameAndExplainsWhy();
    void dialogBlocksEmptyNameAndStaysOpenOnStartFailure();
    void dialogFitsWindowKeepingControlsVisible_data();
    void dialogFitsWindowKeepingControlsVisible();
    void renderDialogForReview();
    void realBackendCapabilitiesAndCreateSucceed();
};

void CompressDialogRuntimeTest::compressFromContextMenuReachesBackend_data()
{
    QTest::addColumn<QString>("viewFile");
    QTest::addColumn<bool>("capabilitiesAfterView");
    QTest::newRow("icons") << QStringLiteral("FileIconView.qml") << false;
    QTest::newRow("list") << QStringLiteral("FileListView.qml") << false;
    QTest::newRow("icons-capabilities-after-view") << QStringLiteral("FileIconView.qml") << true;
    QTest::newRow("list-capabilities-after-view") << QStringLiteral("FileListView.qml") << true;
}

void CompressDialogRuntimeTest::compressFromContextMenuReachesBackend()
{
    QFETCH(QString, viewFile);
    QFETCH(bool, capabilitiesAfterView);
    CompressFixture fixture;
    if (!capabilitiesAfterView) {
        fixture.archive.refreshCapabilities();
        fixture.completeCapabilities(backendCatalog());
    }
    auto *view = fixture.loadView(viewFile);
    QVERIFY2(view, qPrintable(fixture.error));
    if (capabilitiesAfterView) {
        fixture.archive.refreshCapabilities();
        fixture.completeCapabilities(backendCatalog());
        QTest::qWait(30);
    }

    const QString target = QStringLiteral("/fixture/file-1.jpg");
    auto *dialog = fixture.openCompressDialog(view, target);
    QVERIFY2(dialog, "Right-click, then Compress, did not open the compression dialog");
    QVERIFY(dialog->property("visible").toBool());
    QCOMPARE(dialog->property("format").toString(), QStringLiteral("zip"));
    QCOMPARE(dialog->property("outputName").toString(), QStringLiteral("file-1.jpg.zip"));

    fixture.pickFormat(QStringLiteral("7Z (.7z)"));
    QCOMPARE(dialog->property("format").toString(), QStringLiteral("7z"));
    fixture.replaceFieldText(fixture.nameField(), QStringLiteral("bundle"));
    QCOMPARE(dialog->property("outputName").toString(), QStringLiteral("bundle.7z"));
    auto *create = fixture.createButton();
    QVERIFY2(create, "Compress button not found in the compression dialog");
    QVERIFY(create->property("enabled").toBool());
    QTest::mouseClick(&fixture.window, Qt::LeftButton, Qt::NoModifier, centerInWindow(create));
    QTest::qWait(30);

    const auto requests = fixture.client.archiveOperationRequests();
    QVERIFY2(requests.size() >= 2, "Clicking Compress did not send an archive request");
    const ArchiveOperationRequest request = requests.constLast();
    QCOMPARE(request.kind, QStringLiteral("create"));
    QCOMPARE(request.sources, QStringList{target});
    QCOMPARE(request.format, QStringLiteral("7z"));
    QCOMPARE(request.profile, QStringLiteral("balanced"));
    QCOMPARE(request.archivePath, QStringLiteral("/fixture/bundle"));
    QTRY_VERIFY_WITH_TIMEOUT(!dialog->property("visible").toBool(), 3000);
}

void CompressDialogRuntimeTest::dialogListsOnlyCreatableFormatsWithPlainDescriptions()
{
    CompressFixture fixture;
    fixture.archive.refreshCapabilities();
    fixture.completeCapabilities(backendCatalog());
    auto *view = fixture.loadView(QStringLiteral("FileIconView.qml"));
    QVERIFY2(view, qPrintable(fixture.error));
    auto *dialog = fixture.openCompressDialog(view, QStringLiteral("/fixture/file-0.jpg"));
    QVERIFY(dialog);

    const QVariantList choices = fixture.formatChoices(dialog);
    QStringList ids;
    QStringList descriptions;
    for (const QVariant &value : choices) {
        const QVariantMap item = value.toMap();
        ids.append(item.value(QStringLiteral("id")).toString());
        descriptions.append(item.value(QStringLiteral("description")).toString());
    }
    // Create-unsupported formats (tar.bz2, rar) must never be offered.
    QCOMPARE(ids, (QStringList{QStringLiteral("zip"), QStringLiteral("7z"), QStringLiteral("tar"),
                               QStringLiteral("tar.gz"), QStringLiteral("tar.xz"), QStringLiteral("tar.zst")}));
    QCOMPARE(descriptions, (QStringList{
        QStringLiteral("Compatible with all operating systems"),
        QStringLiteral("Smaller archives, but must be installed on Windows and Mac"),
        QStringLiteral("No compression, Linux and Mac only"),
        QStringLiteral("Compatible with most Linux and Mac systems"),
        QStringLiteral("Smaller archives, but Linux and Mac only"),
        QStringLiteral("Fast and compact, mainly for Linux"),
    }));

    // The popup button selects a format and changes the output extension.
    fixture.pickFormat(QStringLiteral("7Z (.7z)"));
    QCOMPARE(dialog->property("format").toString(), QStringLiteral("7z"));
    QVERIFY(dialog->property("outputName").toString().endsWith(QStringLiteral(".7z")));
}

void CompressDialogRuntimeTest::dialogBlocksDuplicateNameAndExplainsWhy()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString folder = directory.path();
    for (const QString name : {QStringLiteral("file-1.jpg"), QStringLiteral("bundle.zip")}) {
        QFile file(directory.filePath(name));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("x");
    }

    CompressFixture fixture;
    fixture.folder = folder;
    fixture.archive.refreshCapabilities();
    fixture.completeCapabilities(backendCatalog());
    auto *view = fixture.loadView(QStringLiteral("FileIconView.qml"));
    QVERIFY2(view, qPrintable(fixture.error));
    auto *dialog = fixture.openCompressDialog(view, folder + QStringLiteral("/file-1.jpg"));
    QVERIFY(dialog);

    fixture.replaceFieldText(fixture.nameField(), QStringLiteral("bundle"));
    QCOMPARE(dialog->property("outputName").toString(), QStringLiteral("bundle.zip"));
    QVERIFY(dialog->property("outputExists").toBool());
    QVERIFY2(dialog->property("reasonText").toString().contains(QStringLiteral("bundle.zip")),
             qPrintable(dialog->property("reasonText").toString()));
    QVERIFY(!fixture.createButton()->property("enabled").toBool());

    // Enter must not submit while the name is blocked.
    QTest::keyClick(&fixture.window, Qt::Key_Return);
    QCOMPARE(fixture.client.archiveOperationRequests().constLast().kind, QStringLiteral("capabilities"));

    fixture.replaceFieldText(fixture.nameField(), QStringLiteral("other"));
    QVERIFY(dialog->property("reasonText").toString().isEmpty());
    QVERIFY(fixture.createButton()->property("enabled").toBool());
    QTest::keyClick(&fixture.window, Qt::Key_Return);
    const ArchiveOperationRequest request = fixture.client.archiveOperationRequests().constLast();
    QCOMPARE(request.kind, QStringLiteral("create"));
    QCOMPARE(request.archivePath, folder + QStringLiteral("/other"));
    QCOMPARE(request.format, QStringLiteral("zip"));
}

void CompressDialogRuntimeTest::dialogBlocksEmptyNameAndStaysOpenOnStartFailure()
{
    CompressFixture fixture;
    fixture.archive.refreshCapabilities();
    fixture.completeCapabilities(backendCatalog());
    auto *view = fixture.loadView(QStringLiteral("FileIconView.qml"));
    QVERIFY2(view, qPrintable(fixture.error));
    auto *dialog = fixture.openCompressDialog(view, QStringLiteral("/fixture/file-0.jpg"));
    QVERIFY(dialog);

    fixture.replaceFieldText(fixture.nameField(), QString());
    QVERIFY(dialog->property("reasonText").toString().contains(QStringLiteral("Enter a name")));
    QVERIFY(!fixture.createButton()->property("enabled").toBool());

    fixture.replaceFieldText(fixture.nameField(), QStringLiteral("a/b"));
    QVERIFY(dialog->property("reasonText").toString().contains(QStringLiteral("cannot contain")));

    fixture.replaceFieldText(fixture.nameField(), QStringLiteral("ok"));
    // A refused start keeps the dialog open and says why, instead of closing silently.
    QVERIFY(QMetaObject::invokeMethod(dialog, "reportStart", Q_ARG(QVariant, QVariant(false))));
    QVERIFY(dialog->property("visible").toBool());
    QVERIFY(dialog->property("reasonText").toString().contains(QStringLiteral("could not be started")));
}

void CompressDialogRuntimeTest::dialogFitsWindowKeepingControlsVisible_data()
{
    QTest::addColumn<int>("width");
    QTest::addColumn<int>("height");
    QTest::newRow("600x400") << 600 << 400;
    QTest::newRow("1280x800") << 1280 << 800;
}

// The sheet is opaque, dimmed behind, and its controls stay inside the window at both sizes.
void CompressDialogRuntimeTest::dialogFitsWindowKeepingControlsVisible()
{
    QFETCH(int, width);
    QFETCH(int, height);
    CompressFixture fixture;
    fixture.entryCount = 16;
    fixture.archive.refreshCapabilities();
    fixture.completeCapabilities(backendCatalog());
    auto *view = fixture.loadView(QStringLiteral("FileIconView.qml"));
    QVERIFY2(view, qPrintable(fixture.error));
    fixture.window.resize(width, height);
    view->setSize(QSizeF(width, height));
    QTest::qWait(60);
    auto *dialog = fixture.openCompressDialog(view, QStringLiteral("/fixture/file-0.jpg"));
    QVERIFY(dialog);

    const QRectF window(0, 0, width, height);
    const qreal dialogY = dialog->property("y").toReal();
    const qreal dialogHeight = dialog->property("height").toReal();
    const qreal dialogWidth = dialog->property("width").toReal();
    qInfo("dialog at %dx%d: width %.0f height %.0f y %.0f", width, height, dialogWidth, dialogHeight, dialogY);
    QVERIFY2(dialogHeight <= height, "dialog is taller than the window");
    QVERIFY2(dialogWidth <= width, "dialog is wider than the window");
    QVERIFY(dialogY >= 0);
    QVERIFY(dialogY + dialogHeight <= height);

    // Opaque sheet: the translucent SDK window token must not be the background.
    auto *panel = qobject_cast<QQuickItem *>(dialog->findChild<QObject *>(QStringLiteral("sheetPanel"), Qt::FindChildrenRecursively));
    QVERIFY2(panel, "opaque sheet panel not found");
    QVERIFY2(panel->property("color").value<QColor>().alphaF() == 1.0,
             "sheet panel is translucent; tiles would show through");

    // Modal dim behind the sheet: a full-window translucent rectangle in the overlay.
    auto *dim = findItem(fixture.window.contentItem(), [&](QQuickItem *item) {
        if (!hasProperty(item, "color") || !item->isVisible())
            return false;
        const QColor color = item->property("color").value<QColor>();
        return color.alphaF() > 0.3 && color.alphaF() < 0.9
            && qFuzzyCompare(item->width(), qreal(width)) && qFuzzyCompare(item->height(), qreal(height));
    });
    QVERIFY2(dim, "no modal dim overlay behind the dialog");

    // Every control must be inside the window, not scrolled or pushed off.
    auto insideWindow = [&](QQuickItem *item) {
        const QRectF rect = item->mapRectToScene(QRectF(QPointF(0, 0), item->size()));
        return window.contains(rect);
    };
    QQuickItem *nameField = fixture.nameField();
    QVERIFY(nameField);
    QVERIFY2(insideWindow(nameField), "name field is outside the window");
    auto *formatPopup = findItem(fixture.window.contentItem(), [](QQuickItem *item) {
        return hasProperty(item, "options") && hasProperty(item, "selectedIndex");
    });
    QVERIFY2(formatPopup && insideWindow(formatPopup), "format popup is outside the window");
    auto *create = fixture.createButton();
    QVERIFY2(create, "Compress button not found");
    QVERIFY2(insideWindow(create), "Compress button is outside the window");
    auto *cancel = dialogButton(fixture.window.contentItem(), QStringLiteral("Cancel"));
    QVERIFY2(cancel && insideWindow(cancel), "Cancel button is outside the window");

    // The create path still works at this size.
    fixture.replaceFieldText(nameField, QStringLiteral("bundle"));
    QTest::mouseClick(&fixture.window, Qt::LeftButton, Qt::NoModifier, centerInWindow(create));
    QCOMPARE(fixture.client.archiveOperationRequests().constLast().kind, QStringLiteral("create"));
}

// Writes the open sheet over a populated icon view for visual review. Set COMPRESS_SHEET_PNG to a path.
void CompressDialogRuntimeTest::renderDialogForReview()
{
    const QString target = qEnvironmentVariable("COMPRESS_SHEET_PNG");
    if (target.isEmpty())
        QSKIP("COMPRESS_SHEET_PNG is not set");
    CompressFixture fixture;
    fixture.entryCount = 16;
    fixture.archive.refreshCapabilities();
    fixture.completeCapabilities(backendCatalog());
    auto *view = fixture.loadView(QStringLiteral("FileIconView.qml"));
    QVERIFY2(view, qPrintable(fixture.error));
    fixture.window.resize(1130, 694);
    view->setSize(QSizeF(1130, 694));
    QTest::qWait(60);
    auto *dialog = fixture.openCompressDialog(view, QStringLiteral("/fixture/file-1.jpg"));
    QVERIFY(dialog);
    QTest::qWait(120);
    const QImage image = fixture.window.grabWindow();
    QVERIFY(image.save(target));
    qInfo("rendered %s (%dx%d)", qPrintable(target), image.width(), image.height());
    qInfo("header icon source: '%s'", qPrintable(dialog->property("iconSource").toString()));
}

void CompressDialogRuntimeTest::realBackendCapabilitiesAndCreateSucceed()
{
    // Same transport chain as explorer_application.cpp: persistent worker -> RustBackendClient -> ArchiveController.
    const QString backendProgram = QStringLiteral(ASTREA_EXPLORER_RUNTIME_ROOT "/Core/bridge/apps/explorer_backend");
    QVERIFY2(QFileInfo::exists(backendProgram), qPrintable(backendProgram));

    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString source = directory.filePath(QStringLiteral("file-1.jpg"));
    {
        QFile file(source);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("hello");
    }

    PersistentWorkerTransportOptions options;
    options.backendProgram = backendProgram;
    options.requestTimeoutMs = 0;
    PersistentWorkerTransport transport(options);
    RustBackendClient backend(&transport);

    FakeRustBackendClient navigationClient;
    DirectoryModel model;
    DirectoryWatchService watcher;
    NavigationController navigation {&navigationClient, &model, &watcher};
    ArchiveOperationService service {&backend};
    ArchiveController archive {&service, &navigation};
    const BackendRequestId listId = navigation.navigateTo(directory.path());
    navigationClient.completeList(listId, {});

    archive.refreshCapabilities();
    QTRY_VERIFY_WITH_TIMEOUT(!archive.workflowOccupied(), 30000);
    bool zipCreatable = false;
    for (const QVariant &value : archive.capabilities()) {
        const QVariantMap item = value.toMap();
        zipCreatable = zipCreatable
            || (item.value(QStringLiteral("id")).toString() == QStringLiteral("zip")
                && item.value(QStringLiteral("createSupported")).toBool());
    }
    QVERIFY2(zipCreatable, "Real backend did not advertise zip creation");

    QVERIFY(archive.startArchiveCreation({source}, QStringLiteral("bundle"), QStringLiteral("zip"), QStringLiteral("balanced")));
    QTRY_VERIFY_WITH_TIMEOUT(!archive.workflowOccupied(), 30000);
    QVERIFY2(archive.workflowState() == QStringLiteral("success"),
             qPrintable(QStringLiteral("create finished as '%1': %2").arg(archive.workflowState(), archive.error())));
    QVERIFY(QFileInfo::exists(directory.filePath(QStringLiteral("bundle.zip"))));
}

QTEST_MAIN(CompressDialogRuntimeTest)

#include "tst_compress_dialog_runtime.moc"
