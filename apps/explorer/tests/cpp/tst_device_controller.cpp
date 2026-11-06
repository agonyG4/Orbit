#include <QSignalSpy>
#include <QJsonArray>
#include <QJsonDocument>
#include <QtTest>

#include "backend/fake_backend_client.h"
#include "controllers/device_controller.h"

using namespace Astrea::Explorer::Native::Backend;

class DeviceControllerTest final : public QObject
{
    Q_OBJECT

private slots:
    void loadsTypedDevices();
    void persistsAutoMountIds();
    void completesMountAndUnmountOperations();
    void rejectsEmptyOperations();
    void reservesBeforeSignalsAndKeepsRowsNotificationDuringNextStart();
    void ignoresStaleAndZeroRepliesAndRecoversFromFailure();
    void completionCallbacksCanStartRemountWithoutLosingThePreviousResult();
    void canonicalizesUnicodeIdsWithoutDuplicateNotifications();
};

DeviceEntry deviceEntry(const QString &path)
{
    DeviceEntry device;
    device.id = QStringLiteral("path:") + path;
    device.devicePath = path;
    device.title = QStringLiteral("USB");
    device.subtitle = QStringLiteral("32 GB · FAT32");
    device.icon = QStringLiteral("drive-removable-media");
    device.removable = true;
    device.canMount = true;
    return device;
}

void DeviceControllerTest::loadsTypedDevices()
{
    FakeRustBackendClient client;
    DeviceController controller(&client);
    QSignalSpy changedSpy(&controller, &DeviceController::devicesChanged);

    const BackendRequestId requestId = controller.refresh();
    QCOMPARE(client.deviceRequests().constLast(), QStringList({QStringLiteral("devices")}));

    client.completeDevices(requestId, {deviceEntry(QStringLiteral("/dev/sdb1"))});
    QTRY_COMPARE(changedSpy.count(), 1);
    QCOMPARE(controller.devices().size(), 1);
    QCOMPARE(controller.devices().constFirst().devicePath, QStringLiteral("/dev/sdb1"));
    QCOMPARE(controller.devices().constFirst().title, QStringLiteral("USB"));
    QCOMPARE(controller.devices().constFirst().subtitle, QStringLiteral("32 GB · FAT32"));
    QCOMPARE(controller.devices().constFirst().icon, QStringLiteral("drive-removable-media"));
    QCOMPARE(controller.loading(), false);
    QCOMPARE(controller.error(), QString());
}

void DeviceControllerTest::persistsAutoMountIds()
{
    FakeRustBackendClient client;
    DeviceController controller(&client, nullptr, QStringLiteral("[\"usb-1\"]"));

    QVERIFY(controller.isAutoMount(QStringLiteral("usb-1")));
    QVERIFY(!controller.isAutoMount(QStringLiteral("usb-2")));
    controller.setAutoMount(QStringLiteral("usb-2"), true);
    QVERIFY(controller.isAutoMount(QStringLiteral("usb-2")));
    controller.setAutoMount(QStringLiteral("usb-1"), false);
    QVERIFY(!controller.isAutoMount(QStringLiteral("usb-1")));
    QCOMPARE(controller.autoMountDeviceIdsJson(), QStringLiteral("[\"usb-2\"]"));
}

void DeviceControllerTest::completesMountAndUnmountOperations()
{
    FakeRustBackendClient client;
    DeviceController controller(&client);
    QSignalSpy operationSpy(&controller, &DeviceController::operationFinished);

    const BackendRequestId mountId = controller.requestMount(
        QStringLiteral("/dev/sdb1"),
        false,
        true);
    QCOMPARE(controller.operationType(), QStringLiteral("mount"));
    client.completeDeviceOperation(
        mountId,
        DeviceOperationResult {true, QStringLiteral("/run/media/user/USB"), QStringLiteral("mounted")});
    QTRY_COMPARE(operationSpy.count(), 1);
    QCOMPARE(controller.operationType(), QString());
    QCOMPARE(controller.lastMountPath(), QStringLiteral("/run/media/user/USB"));
    QCOMPARE(controller.operationError(), QString());

    const BackendRequestId unmountId = controller.requestUnmount(
        QStringLiteral("/dev/sdb1"),
        QStringLiteral("/run/media/user/USB"));
    client.completeDeviceOperation(
        unmountId,
        DeviceOperationResult {true, QString(), QStringLiteral("unmounted")});
    QTRY_COMPARE(operationSpy.count(), 2);
    QCOMPARE(controller.lastUnmountedMountPath(), QStringLiteral("/run/media/user/USB"));
}

void DeviceControllerTest::rejectsEmptyOperations()
{
    FakeRustBackendClient client;
    DeviceController controller(&client);

    QCOMPARE(controller.requestMount(QString(), false, false), BackendRequestId(0));
    QCOMPARE(controller.requestUnmount(QString(), QString()), BackendRequestId(0));
    QCOMPARE(controller.requestRemount(QString(), QString(), false), BackendRequestId(0));
}

void DeviceControllerTest::reservesBeforeSignalsAndKeepsRowsNotificationDuringNextStart()
{
    FakeRustBackendClient client;
    DeviceController controller(&client);
    bool triedWhileLoading = false;
    BackendRequestId nested = 0;
    connect(&controller, &DeviceController::loadingChanged, &controller, [&] {
        if (controller.loading()) {
            triedWhileLoading = true;
            QCOMPARE(controller.refresh(), BackendRequestId(0));
            QCOMPARE(controller.requestMount(QStringLiteral("/dev/blocked"), false, false), BackendRequestId(0));
        } else if (triedWhileLoading) {
            nested = controller.requestMount(QStringLiteral("/dev/next"), false, true);
        }
    });
    QSignalSpy rows(&controller, &DeviceController::devicesChanged);
    const auto refresh = controller.refresh();
    QVERIFY(triedWhileLoading);
    QCOMPARE(client.deviceRequests().size(), 1);
    client.completeDevices(refresh, {deviceEntry(QStringLiteral("/dev/next"))});
    QTRY_COMPARE(rows.count(), 1);
    QVERIFY(nested != 0 && nested != refresh);
    QCOMPARE(controller.devices().first().devicePath, QStringLiteral("/dev/next"));
    QCOMPARE(controller.operationPath(), QStringLiteral("/dev/next"));
    QCOMPARE(client.deviceRequests().size(), 2);
}

void DeviceControllerTest::ignoresStaleAndZeroRepliesAndRecoversFromFailure()
{
    FakeRustBackendClient client;
    DeviceController controller(&client);
    QSignalSpy rows(&controller, &DeviceController::devicesChanged);
    const auto refresh = controller.refresh();
    client.completeDevices(0, {deviceEntry(QStringLiteral("/dev/wrong"))});
    client.completeDevices(refresh + 99, {deviceEntry(QStringLiteral("/dev/wrong"))});
    client.failRequest(0, QStringLiteral("failed"), QStringLiteral("zero"));
    client.failRequest(refresh + 99, QStringLiteral("failed"), QStringLiteral("stale"));
    QTest::qWait(10);
    QVERIFY(controller.loading());
    QVERIFY(controller.error().isEmpty());
    QCOMPARE(rows.count(), 0);
    client.completeDevices(refresh, {deviceEntry(QStringLiteral("/dev/usb"))});
    QTRY_COMPARE(rows.count(), 1);
    const auto second = controller.refresh();
    client.failRequest(second, QStringLiteral("failed"), QStringLiteral("refresh denied"));
    QTRY_VERIFY(!controller.loading());
    QCOMPARE(controller.error(), QStringLiteral("refresh denied"));
    QCOMPARE(controller.devices().first().devicePath, QStringLiteral("/dev/usb"));
    const auto third = controller.refresh();
    QVERIFY(controller.error().isEmpty());
    client.completeDevices(third, {deviceEntry(QStringLiteral("/dev/usb"))});
    QTRY_COMPARE(rows.count(), 2);
    QSignalSpy finished(&controller, &DeviceController::operationFinished);
    const auto mount = controller.requestMount(QStringLiteral("/dev/usb"), false, true);
    client.completeDeviceOperation(mount + 99, {true, QStringLiteral("/wrong"), {}});
    client.failRequest(mount, QStringLiteral("failed"), QStringLiteral("mount denied"));
    QTRY_COMPARE(finished.count(), 1);
    QVERIFY(controller.operationPath().isEmpty());
    QVERIFY(!controller.operationOpenAfterMount());
    QCOMPARE(controller.operationError(), QStringLiteral("mount denied"));
    client.completeDeviceOperation(mount, {true, QStringLiteral("/stale"), {}});
    client.failRequest(mount, QStringLiteral("failed"), QStringLiteral("duplicate"));
    QTest::qWait(10);
    QCOMPARE(finished.count(), 1);
    QVERIFY(controller.lastMountPath().isEmpty());
}

void DeviceControllerTest::completionCallbacksCanStartRemountWithoutLosingThePreviousResult()
{
    FakeRustBackendClient client;
    DeviceController controller(&client);
    bool checkedReservation = false;
    BackendRequestId remount = 0;
    connect(&controller, &DeviceController::operationChanged, &controller, [&] {
        if (!controller.operationPath().isEmpty() && !checkedReservation) {
            checkedReservation = true;
            QCOMPARE(controller.requestUnmount(QStringLiteral("/dev/blocked"), {}), BackendRequestId(0));
        } else if (controller.operationPath().isEmpty() && remount == 0) {
            remount = controller.requestRemount(QStringLiteral("/dev/usb"), QStringLiteral("/media/USB"), true);
        }
    });
    QSignalSpy finished(&controller, &DeviceController::operationFinished);
    const auto mount = controller.requestMount(QStringLiteral("/dev/usb"), true, true);
    QVERIFY(checkedReservation);
    QCOMPARE(controller.operationType(), QStringLiteral("mount-auto"));
    QVERIFY(controller.operationOpenAfterMount());
    client.completeDeviceOperation(mount, {true, QStringLiteral("/media/USB"), QStringLiteral("mounted")});
    QTRY_COMPARE(finished.count(), 1);
    QVERIFY(remount != 0 && remount != mount);
    QCOMPARE(qvariant_cast<DeviceOperationResult>(finished.first().first()).message, QStringLiteral("mounted"));
    QCOMPARE(controller.operationType(), QStringLiteral("remount"));
    QCOMPARE(controller.operationTargetMountPath(), QStringLiteral("/media/USB"));
    QVERIFY(controller.operationOpenAfterMount());
    client.completeDeviceOperation(remount, {false, {}, QStringLiteral("remount denied")});
    QTRY_COMPARE(finished.count(), 2);
    QCOMPARE(controller.operationError(), QStringLiteral("remount denied"));
    QCOMPARE(controller.lastMountPath(), QStringLiteral("/media/USB"));
    QVERIFY(controller.lastUnmountedMountPath().isEmpty());
}

void DeviceControllerTest::canonicalizesUnicodeIdsWithoutDuplicateNotifications()
{
    FakeRustBackendClient client;
    DeviceController controller(&client);
    QStringList ids {QStringLiteral("\uE000"), QStringLiteral("𐀀"),
        QStringLiteral("line\n\"\\"), QStringLiteral(" usb "), QStringLiteral("\uFEFFusb")};
    QJsonArray input;
    for (const auto &id : ids) input.append(id);
    input.append(ids.first()); input.append(7); input.append(QString());
    ids.sort(Qt::CaseSensitive);
    QJsonArray expected;
    for (const auto &id : ids) expected.append(id);
    const auto raw = QString::fromUtf8(QJsonDocument(input).toJson());
    QSignalSpy changed(&controller, &DeviceController::autoMountChanged);
    controller.setAutoMountDeviceIdsJson(raw);
    QCOMPARE(changed.count(), 1);
    QCOMPARE(controller.autoMountDeviceIdsJson(), QString::fromUtf8(QJsonDocument(expected).toJson(QJsonDocument::Compact)));
    controller.setAutoMountDeviceIdsJson(raw);
    controller.setAutoMount(ids.first(), true);
    controller.setAutoMount(QString(), true);
    QCOMPARE(changed.count(), 1);
    for (const auto &id : ids) QVERIFY(controller.isAutoMount(id));
}

QTEST_GUILESS_MAIN(DeviceControllerTest)

#include "tst_device_controller.moc"
