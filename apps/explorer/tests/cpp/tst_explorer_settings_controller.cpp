#include <limits>
#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSignalSpy>
#include <QSettings>
#include <QTemporaryDir>
#include <QtTest>

#include "backend/fake_backend_client.h"
#include "controllers/device_controller.h"
#include "controllers/explorer_settings_controller.h"
#include "controllers/navigation_controller.h"
#include "models/directory_model.h"
#include "services/directory_watch_service.h"
#include "services/settings_service.h"

using namespace Astrea::Explorer::Native::Backend;
using namespace Astrea::Explorer::Native::Services;

class ExplorerSettingsControllerTest final : public QObject
{
    Q_OBJECT

private slots:
    void startupSettingsApplyToNavigationAndDevice();
    void previewPanelDoesNotDisableThumbnails();
    void thumbnailToggleRestoresAcrossRestart();
    void navigationChangesPersist();
    void controllerSettingsWritesPersist();
    void zoomLevelIsClamped();
    void repairsInvalidZoomAtStartup();
    void currentPathChangesPersist();
    void runtimeAutoMountChangesPersist();
    void compatibilityJsonUpdatesRuntimeAndCanonicalizesInvalidInput();
    void compatibilityJsonCanonicalizesWithoutDeviceController();
    void reloadingSettingsRestoresCanonicalAutoMountState();
    void unicodeAutoMountPolicyMatchesWithAndWithoutDeviceBinding();
};

struct SettingsFixture
{
    FakeRustBackendClient client;
    DirectoryModel model;
    DirectoryWatchService watcher;
    NavigationController navigation {&client, &model, &watcher};
    DeviceController devices {&client};
};

SettingsService settingsAt(const QTemporaryDir &directory)
{
    return SettingsService(QDir(directory.path()).filePath(QStringLiteral("explorer.conf")));
}

void ExplorerSettingsControllerTest::startupSettingsApplyToNavigationAndDevice()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    SettingsService settings = settingsAt(directory);
    ExplorerSettings expected;
    expected.showPreview = true;
    expected.viewMode = QStringLiteral("icon");
    expected.sortField = QStringLiteral("date");
    expected.sortAscending = false;
    expected.showHidden = true;
    expected.foldersFirst = false;
    expected.groupingEnabled = false;
    expected.zoomLevel = 1.5;
    expected.autoMountDeviceIdsJson = QStringLiteral("[\"usb-1\"]");
    QVERIFY(settings.save(expected));

    SettingsFixture fixture;
    ExplorerSettingsController controller(&settings);
    controller.bindNavigation(&fixture.navigation);
    controller.bindDeviceController(&fixture.devices);

    QCOMPARE(controller.showPreview(), true);
    QCOMPARE(controller.viewMode(), QStringLiteral("icon"));
    QCOMPARE(controller.groupingEnabled(), false);
    QCOMPARE(controller.zoomLevel(), 1.5);
    QCOMPARE(fixture.navigation.previews(), true);
    QCOMPARE(fixture.navigation.sortField(), QStringLiteral("date"));
    QCOMPARE(fixture.navigation.sortAscending(), false);
    QCOMPARE(fixture.navigation.showHidden(), true);
    QCOMPARE(fixture.navigation.foldersFirst(), false);
    QVERIFY(fixture.devices.isAutoMount(QStringLiteral("usb-1")));
    QCOMPARE(fixture.devices.autoMountDeviceIdsJson(), QStringLiteral("[\"usb-1\"]"));
}

void ExplorerSettingsControllerTest::previewPanelDoesNotDisableThumbnails()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    SettingsService settings = settingsAt(directory);
    SettingsFixture fixture;
    ExplorerSettingsController controller(&settings);
    controller.bindNavigation(&fixture.navigation);

    QVERIFY(!controller.showPreview());
    QVERIFY(fixture.navigation.previews());
    controller.setShowPreview(true);
    controller.setShowPreview(false);
    QVERIFY(fixture.navigation.previews());
    QVERIFY(!settings.load().showPreview);

    controller.setShowPreview(true);
    fixture.navigation.setPreviews(false);
    QVERIFY(controller.showPreview());
    QVERIFY(settings.load().showPreview);
}

void ExplorerSettingsControllerTest::thumbnailToggleRestoresAcrossRestart()
{
    QTemporaryDir directory;
    const auto path = QDir(directory.path()).filePath(QStringLiteral("explorer.conf"));
    {
        QSettings initial(path, QSettings::IniFormat);
        initial.setValue(QStringLiteral("Explorer/previewsEnabled"), false);
        initial.sync();
    }
    SettingsService settings(path);
    SettingsFixture fixture;
    ExplorerSettingsController controller(&settings);
    controller.bindNavigation(&fixture.navigation);
    QVERIFY(!fixture.navigation.previews());
    fixture.navigation.setPreviews(true);
    SettingsFixture restored;
    ExplorerSettingsController second(&settings);
    second.bindNavigation(&restored.navigation);
    QVERIFY(restored.navigation.previews());
}

void ExplorerSettingsControllerTest::navigationChangesPersist()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    SettingsService settings = settingsAt(directory);
    SettingsFixture fixture;
    ExplorerSettingsController controller(&settings);
    controller.bindNavigation(&fixture.navigation);

    fixture.navigation.setShowHidden(true);
    fixture.navigation.setSortField(QStringLiteral("kind"));
    fixture.navigation.setSortAscending(false);
    fixture.navigation.setFoldersFirst(false);

    const ExplorerSettings loaded = settings.load();
    QCOMPARE(loaded.showHidden, true);
    QCOMPARE(loaded.sortField, QStringLiteral("kind"));
    QCOMPARE(loaded.sortAscending, false);
    QCOMPARE(loaded.foldersFirst, false);
}

void ExplorerSettingsControllerTest::controllerSettingsWritesPersist()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    SettingsService settings = settingsAt(directory);
    SettingsFixture fixture;
    ExplorerSettingsController controller(&settings);
    controller.bindNavigation(&fixture.navigation);

    controller.setShowPreview(true);
    controller.setViewMode(QStringLiteral("icon"));
    controller.setGroupingEnabled(false);
    controller.setSidebarFavoritesJson(QStringLiteral("[\"/fixture\"]"));
    controller.setSidebarHiddenDefaultFavoritesJson(QStringLiteral("[\"/fixture/Hidden\"]"));

    const ExplorerSettings loaded = settings.load();
    QCOMPARE(loaded.showPreview, true);
    QCOMPARE(loaded.viewMode, QStringLiteral("icon"));
    QCOMPARE(loaded.groupingEnabled, false);
    QCOMPARE(loaded.sidebarFavoritesJson, QStringLiteral("[\"/fixture\"]"));
    QCOMPARE(
        loaded.sidebarHiddenDefaultFavoritesJson,
        QStringLiteral("[\"/fixture/Hidden\"]"));
}

void ExplorerSettingsControllerTest::zoomLevelIsClamped()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    SettingsService settings = settingsAt(directory);
    ExplorerSettingsController controller(&settings);

    controller.setZoomLevel(0.1);
    QCOMPARE(controller.zoomLevel(), 0.75);
    controller.setZoomLevel(3.0);
    QCOMPARE(controller.zoomLevel(), 2.0);
}

void ExplorerSettingsControllerTest::repairsInvalidZoomAtStartup()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    SettingsService settings = settingsAt(directory);
    ExplorerSettings invalid;
    invalid.zoomLevel = 9.0;
    QVERIFY(settings.save(invalid));

    ExplorerSettingsController controller(&settings);
    QCOMPARE(controller.zoomLevel(), 2.0);
    QCOMPARE(settings.load().zoomLevel, 2.0);
    controller.setZoomLevel(std::numeric_limits<double>::quiet_NaN());
    QCOMPARE(controller.zoomLevel(), 1.0);
    QCOMPARE(settings.load().zoomLevel, 1.0);
}

void ExplorerSettingsControllerTest::currentPathChangesPersist()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    SettingsService settings = settingsAt(directory);
    SettingsFixture fixture;
    ExplorerSettingsController controller(&settings);
    controller.bindNavigation(&fixture.navigation);

    fixture.navigation.navigateTo(QStringLiteral("/fixture"));

    QCOMPARE(settings.load().currentPath, QStringLiteral("/fixture"));
}

void ExplorerSettingsControllerTest::runtimeAutoMountChangesPersist()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    SettingsService settings = settingsAt(directory);
    SettingsFixture fixture;
    ExplorerSettingsController controller(&settings);
    controller.bindNavigation(&fixture.navigation);
    controller.bindDeviceController(&fixture.devices);

    fixture.devices.setAutoMount(QStringLiteral("usb-1"), true);
    QCOMPARE(settings.load().autoMountDeviceIdsJson, QStringLiteral("[\"usb-1\"]"));
    fixture.devices.setAutoMount(QStringLiteral("usb-1"), false);
    QCOMPARE(settings.load().autoMountDeviceIdsJson, QStringLiteral("[]"));
}

void ExplorerSettingsControllerTest::compatibilityJsonUpdatesRuntimeAndCanonicalizesInvalidInput()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    SettingsService settings = settingsAt(directory);
    SettingsFixture fixture;
    ExplorerSettingsController controller(&settings);
    controller.bindDeviceController(&fixture.devices);

    controller.setAutoMountDeviceIdsJson(QStringLiteral("[\"compat\", 7, \"\"]"));

    QVERIFY(fixture.devices.isAutoMount(QStringLiteral("compat")));
    QCOMPARE(fixture.devices.autoMountDeviceIdsJson(), QStringLiteral("[\"compat\"]"));
    QCOMPARE(settings.load().autoMountDeviceIdsJson, QStringLiteral("[\"compat\"]"));

    controller.setAutoMountDeviceIdsJson(QStringLiteral("not-json"));

    QVERIFY(!fixture.devices.isAutoMount(QStringLiteral("compat")));
    QCOMPARE(fixture.devices.autoMountDeviceIdsJson(), QStringLiteral("[]"));
    QCOMPARE(settings.load().autoMountDeviceIdsJson, QStringLiteral("[]"));
}

void ExplorerSettingsControllerTest::compatibilityJsonCanonicalizesWithoutDeviceController()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    SettingsService settings = settingsAt(directory);
    ExplorerSettingsController controller(&settings);

    controller.setAutoMountDeviceIdsJson(QStringLiteral("[\"usb-2\", 7, \"usb-1\", \"usb-2\", \"\"]"));

    QCOMPARE(controller.autoMountDeviceIdsJson(), QStringLiteral("[\"usb-1\",\"usb-2\"]"));
    QCOMPARE(settings.load().autoMountDeviceIdsJson, QStringLiteral("[\"usb-1\",\"usb-2\"]"));
}

void ExplorerSettingsControllerTest::reloadingSettingsRestoresCanonicalAutoMountState()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    SettingsService settings = settingsAt(directory);
    SettingsFixture firstFixture;
    ExplorerSettingsController firstController(&settings);
    firstController.bindDeviceController(&firstFixture.devices);
    firstFixture.devices.setAutoMount(QStringLiteral("usb-2"), true);

    SettingsFixture secondFixture;
    ExplorerSettingsController secondController(&settings);
    secondController.bindDeviceController(&secondFixture.devices);

    QVERIFY(secondFixture.devices.isAutoMount(QStringLiteral("usb-2")));
    QCOMPARE(secondFixture.devices.autoMountDeviceIdsJson(), QStringLiteral("[\"usb-2\"]"));
}

void ExplorerSettingsControllerTest::unicodeAutoMountPolicyMatchesWithAndWithoutDeviceBinding()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    SettingsService settings = settingsAt(directory);
    ExplorerSettingsController controller(&settings);
    QStringList ids {QStringLiteral("\uE000"), QStringLiteral("𐀀"), QStringLiteral(" usb ")};
    QJsonArray input;
    for (const auto &id : ids) input.append(id);
    input.append(ids.first()); input.append(false); input.append(QString());
    ids.sort(Qt::CaseSensitive);
    QJsonArray sorted;
    for (const auto &id : ids) sorted.append(id);
    const auto expected = QString::fromUtf8(QJsonDocument(sorted).toJson(QJsonDocument::Compact));
    controller.setAutoMountDeviceIdsJson(QString::fromUtf8(QJsonDocument(input).toJson()));
    QCOMPARE(controller.autoMountDeviceIdsJson(), expected);
    FakeRustBackendClient client;
    DeviceController devices(&client);
    controller.bindDeviceController(&devices);
    QCOMPARE(devices.autoMountDeviceIdsJson(), expected);
    QCOMPARE(settings.load().autoMountDeviceIdsJson, expected);
    QSignalSpy changed(&controller, &ExplorerSettingsController::autoMountDeviceIdsJsonChanged);
    controller.setAutoMountDeviceIdsJson(QString::fromUtf8(QJsonDocument(input).toJson()));
    QCOMPARE(changed.count(), 0);
}

QTEST_GUILESS_MAIN(ExplorerSettingsControllerTest)

#include "tst_explorer_settings_controller.moc"
