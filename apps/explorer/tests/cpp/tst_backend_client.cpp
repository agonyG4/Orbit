#include <limits>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QPointer>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTimer>
#include <QTimeZone>
#include <QtTest>

#include "backend/backend_transport.h"
#include "backend/backend_types.h"
#include "backend/fake_backend_client.h"
#include "backend/one_shot_cli_transport.h"
#include "backend/rust_backend_client.h"

using namespace Astrea::Explorer::Native::Backend;

class InMemoryTransport final : public BackendTransport
{
    Q_OBJECT

public:
    struct StartedRequest
    {
        BackendRequestId id {};
        QStringList arguments;
        QByteArray stdinPayload;
    };

    BackendRequestId start(const QStringList &arguments) override
    {
        return start(arguments, {});
    }

    BackendRequestId start(
        const QStringList &arguments,
        const QByteArray &stdinPayload) override
    {
        const BackendRequestId id = allocateRequestId();
        startedRequests.append({id, arguments, stdinPayload});
        return id;
    }

    void cancel(BackendRequestId requestId) override
    {
        cancelledRequests.append(requestId);
    }

    void succeed(BackendRequestId requestId, const QByteArray &payload)
    {
        emitCompleted(requestId, payload);
    }

    void stream(BackendRequestId requestId, const QByteArray &payload)
    {
        emitStreamed(requestId, payload);
    }

    void fail(BackendRequestId requestId, const QString &code, const QString &message)
    {
        BackendTransportError error;
        error.requestId = requestId;
        error.code = code;
        error.message = message;
        emitFailed(requestId, error);
    }

    void failWithStdout(
        BackendRequestId requestId,
        const QString &code,
        const QString &message,
        const QByteArray &stdoutData)
    {
        BackendTransportError error;
        error.requestId = requestId;
        error.code = code;
        error.message = message;
        error.stdoutData = stdoutData;
        emitFailed(requestId, error);
    }

    QVector<StartedRequest> startedRequests;
    QVector<BackendRequestId> cancelledRequests;
};

class SynchronousTransport final : public BackendTransport
{
    Q_OBJECT

public:
    BackendRequestId start(const QStringList &) override
    {
        const BackendRequestId requestId = allocateRequestId();
        emitCompleted(requestId, QByteArrayLiteral("[]"));
        return requestId;
    }

    void cancel(BackendRequestId requestId) override
    {
        cancelledRequests.append(requestId);
    }

    QVector<BackendRequestId> cancelledRequests;
};

class BackendClientTest final : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void decodesRoleCompatibleListPayload();
    void decodesOptionalVisualMetadataFields();
    void decodesListingIconNames();
    void rejectsMalformedJsonPayload();
    void projectsDynamicUtilityDataWithoutLosingIntegerPrecision();
    void forwardsLegacyCliArgumentsForListAndSearch();
    void decodesDevicesAndForwardsDeviceOperations();
    void decodesFileOperationProgressAndResult();
    void forwardsLiveFileOperationProgressBeforeTerminalResult();
    void encodesArchiveRequestAndDecodesProgressAndResult();
    void encodesDirectoryMetricsRequestAndDecodesProgressAndResult();
    void rejectsMalformedDirectoryMetricsResult();
    void decodesFullWidthDirectoryMetricsCounts();
    void rejectsMissingDirectoryMetricsTerminal();
    void salvagesFileTerminalFromTransportStdout();
    void directoryMetricsTransportFailureWinsOverStreamedTerminal();
    void transportsArchivePasswordOutsideOperationArguments();
    void decodesStructuredArchiveContinuationStates();
    void acceptsSynchronousTransportCompletion();
    void ignoresDuplicateTerminalEvents();
    void forwardsTransportFailuresExactlyOnce();
    void fakeBackendClientEmitsTypedSignalsWithoutProcessDependencies();
    void oneShotTransportMapsNonZeroExitToFailure();
    void oneShotTransportCancelsExactlyOnce();
    void oneShotTransportCancellationIsAsynchronous();
    void oneShotTransportKillsAfterTerminateGraceExpires();
    void oneShotTransportIgnoresLateFinishedAfterCancellation();
    void oneShotTransportDestructionReleasesActiveProcess();
    void oneShotTransportTimesOutExactlyOnce();
    void oneShotTransportCapsOutput();
    void resolvesBackendPathsWithNativeSemantics();
};

void BackendClientTest::resolvesBackendPathsWithNativeSemantics()
{
    QTemporaryDir fixture;
    QVERIFY(fixture.isValid());
    const QDir root(fixture.path());
    QVERIFY(root.mkpath(QStringLiteral("bin")));
    QVERIFY(root.mkpath(QStringLiteral("libexec/explorer_backend")));
    QVERIFY(root.mkpath(QStringLiteral("libexec/astrea")));
    QFile second(root.filePath(QStringLiteral("libexec/astrea/explorer_backend")));
    QVERIFY(second.open(QIODevice::WriteOnly));
    second.close();
    const QString bin = root.filePath(QStringLiteral("bin"));
    const auto resolve = [&](const QString &configured, bool worker) {
        const ExplorerDirectoryKey supplied{configured.utf16(), size_t(configured.size())};
        const ExplorerDirectoryKey base{bin.utf16(), size_t(bin.size())};
        const std::unique_ptr<BackendProgram, decltype(&explorer_backend_program_free)> result(
            explorer_backend_resolve_program(supplied, base, worker), &explorer_backend_program_free);
        if (!result) return QString();
        const auto path = explorer_backend_program_view(result.get());
        return QString::fromUtf16(reinterpret_cast<const char16_t *>(path.data), qsizetype(path.len));
    };
    QCOMPARE(resolve({}, false), QDir::cleanPath(root.filePath(QStringLiteral("libexec/explorer_backend"))));
    QCOMPARE(resolve({}, true), QDir::cleanPath(root.filePath(QStringLiteral("libexec/astrea/explorer_backend"))));
    const QString exact(QChar(0xd800));
    QCOMPARE(resolve(exact, true), exact);
    QVERIFY(second.remove());
    QVERIFY(root.rmdir(QStringLiteral("libexec/explorer_backend")));
    QCOMPARE(resolve({}, false), QDir::cleanPath(root.filePath(QStringLiteral("libexec/explorer_backend"))));
    QCOMPARE(resolve({}, true), QDir::cleanPath(root.filePath(QStringLiteral("bin/explorer_backend"))));
}

void BackendClientTest::initTestCase()
{
    qRegisterMetaType<BackendError>();
    qRegisterMetaType<QVector<DirectoryEntry>>();
}

void BackendClientTest::decodesRoleCompatibleListPayload()
{
    InMemoryTransport transport;
    RustBackendClient client(&transport);

    QSignalSpy readySpy(&client, &IRustBackendClient::listReady);
    QSignalSpy failedSpy(&client, &IRustBackendClient::failed);

    ListRequest request;
    request.path = QStringLiteral("/tmp/example");
    request.showHidden = true;
    request.sortField = QStringLiteral("date");
    request.sortAscending = false;
    request.foldersFirst = true;
    request.previews = true;

    const BackendRequestId requestId = client.list(request);
    QCOMPARE(requestId, BackendRequestId(1));
    QCOMPARE(transport.startedRequests.size(), 1);

    transport.succeed(
        requestId,
        QByteArrayLiteral(
            "[{\"fileName\":\"photo #1.png\",\"filePath\":\"/tmp/example/photo #1.png\","
            "\"fileUrl\":\"file:///tmp/example/photo%20%231.png\",\"fileIsDir\":false,"
            "\"fileExecutable\":false,\"fileHidden\":false,\"fileSize\":42,"
            "\"fileModified\":1723265945000,\"fileKind\":\"PNG\","
            "\"filePreviewUrl\":\"file:///tmp/cache/photo.png\",\"fileRemote\":false,"
            "\"fileMetadataLimited\":false,\"fileFilesystem\":\"ext4\"}]"));

    QTRY_COMPARE(readySpy.count(), 1);
    QCOMPARE(failedSpy.count(), 0);

    const QList<QVariant> signalArguments = readySpy.takeFirst();
    QCOMPARE(signalArguments.at(0).value<BackendRequestId>(), requestId);

    const QVector<DirectoryEntry> entries =
        signalArguments.at(1).value<QVector<DirectoryEntry>>();
    QCOMPARE(entries.size(), 1);
    QCOMPARE(entries.constFirst().fileName, QStringLiteral("photo #1.png"));
    QCOMPARE(entries.constFirst().filePath, QStringLiteral("/tmp/example/photo #1.png"));
    QCOMPARE(entries.constFirst().fileUrl, QUrl(QStringLiteral("file:///tmp/example/photo%20%231.png")));
    QCOMPARE(entries.constFirst().fileIsDir, false);
    QCOMPARE(entries.constFirst().fileExecutable, false);
    QCOMPARE(entries.constFirst().fileHidden, false);
    QCOMPARE(entries.constFirst().fileSize, 42);
    QCOMPARE(
        entries.constFirst().fileModified,
        QDateTime::fromMSecsSinceEpoch(1723265945000, QTimeZone::UTC));
    QCOMPARE(entries.constFirst().fileKind, QStringLiteral("PNG"));
    QCOMPARE(entries.constFirst().filePreviewUrl, QUrl(QStringLiteral("file:///tmp/cache/photo.png")));
    QCOMPARE(entries.constFirst().fileRemote, false);
    QCOMPARE(entries.constFirst().fileMetadataLimited, false);
    QCOMPARE(entries.constFirst().fileFilesystem, QStringLiteral("ext4"));
}

void BackendClientTest::decodesOptionalVisualMetadataFields()
{
    InMemoryTransport transport;
    RustBackendClient client(&transport);

    QSignalSpy readySpy(&client, &IRustBackendClient::listReady);
    QSignalSpy failedSpy(&client, &IRustBackendClient::failed);

    ListRequest request;
    request.path = QStringLiteral("/tmp/example");
    const BackendRequestId requestId = client.list(request);
    transport.succeed(
        requestId,
        QByteArrayLiteral(
            "[{\"fileName\":\"link\",\"filePath\":\"/tmp/example/link\","
            "\"fileUrl\":\"file:///tmp/example/link\",\"fileIsDir\":false,"
            "\"fileExecutable\":false,\"fileHidden\":false,\"fileSize\":7,"
            "\"fileModified\":1723265945000,\"fileKind\":\"SYMLINK\","
            "\"filePreviewUrl\":\"\",\"fileRemote\":false,"
            "\"fileMetadataLimited\":false,\"fileFilesystem\":\"ext4\","
            "\"fileIconNames\":[\"folder-link\",\"inode-directory\"],"
            "\"fileIconFileUrl\":\"file:///tmp/custom.svg\","
            "\"fileIconFileVersion\":\"12-34\","
            "\"fileEmblemNames\":[\"symbolic-link\",\"readonly\"],"
            "\"fileIconMetadataReady\":true,\"fileIsSymlink\":true,"
            "\"fileSymlinkBroken\":false}]"));

    QTRY_COMPARE(readySpy.count(), 1);
    QCOMPARE(failedSpy.count(), 0);
    const DirectoryEntry entry = readySpy.takeFirst().at(1)
        .value<QVector<DirectoryEntry>>()
        .constFirst();
    QCOMPARE(entry.fileIconNames, QStringList({QStringLiteral("folder-link"), QStringLiteral("inode-directory")}));
    QCOMPARE(entry.fileIconFileUrl, QUrl(QStringLiteral("file:///tmp/custom.svg")));
    QCOMPARE(entry.fileIconFileVersion, QStringLiteral("12-34"));
    QCOMPARE(entry.fileEmblemNames, QStringList({QStringLiteral("symbolic-link"), QStringLiteral("readonly")}));
    QCOMPARE(entry.fileIconMetadataReady, true);
    QCOMPARE(entry.fileIsSymlink, true);
    QCOMPARE(entry.fileSymlinkBroken, false);
}

void BackendClientTest::projectsDynamicUtilityDataWithoutLosingIntegerPrecision()
{
    InMemoryTransport transport;
    RustBackendClient client(&transport);
    QSignalSpy ready(&client, &IRustBackendClient::utilityReady);
    QSignalSpy failed(&client, &IRustBackendClient::failed);

    UtilityRequest request;
    request.operation = QStringLiteral("properties");
    const auto id = client.utility(request);
    transport.succeed(id, QByteArrayLiteral(
        "{\"ok\":true,\"operation\":\"properties\",\"items\":[null,"
        "{\"size\":9223372036854775807,\"tags\":[true,1.5,\"folder\"]}]}"));
    QTRY_COMPARE(ready.count(), 1);
    QCOMPARE(failed.count(), 0);
    const auto result = ready.at(0).at(1).value<UtilityResult>();
    QVERIFY(result.ok);
    QCOMPARE(result.operation, request.operation);
    const auto items = result.data.value(QStringLiteral("items")).toArray();
    QCOMPARE(items.size(), 2);
    QVERIFY(items.at(0).isNull());
    const auto item = items.at(1).toObject();
    QCOMPARE(item.value(QStringLiteral("size")).toInteger(), std::numeric_limits<qint64>::max());
    QCOMPARE(item.value(QStringLiteral("tags")).toArray(), (QJsonArray{true, 1.5, QStringLiteral("folder")}));
}

void BackendClientTest::rejectsMalformedJsonPayload()
{
    InMemoryTransport transport;
    RustBackendClient client(&transport);

    QSignalSpy failedSpy(&client, &IRustBackendClient::failed);

    ListRequest request;
    request.path = QStringLiteral("/tmp/example");
    request.sortField = QStringLiteral("name");
    request.sortAscending = true;
    request.foldersFirst = true;
    request.previews = true;

    const BackendRequestId requestId = client.list(request);
    transport.succeed(requestId, QByteArrayLiteral("{not-json"));

    QTRY_COMPARE(failedSpy.count(), 1);
    const BackendError error = failedSpy.takeFirst().constFirst().value<BackendError>();
    QCOMPARE(error.requestId, requestId);
    QCOMPARE(error.code, QStringLiteral("decode_error"));
    QVERIFY(error.message.contains(QStringLiteral("JSON"), Qt::CaseInsensitive));
}

void BackendClientTest::forwardsLegacyCliArgumentsForListAndSearch()
{
    InMemoryTransport transport;
    RustBackendClient client(&transport);

    ListRequest listRequest;
    listRequest.path = QStringLiteral("/tmp/list path");
    listRequest.showHidden = true;
    listRequest.sortField = QStringLiteral("kind");
    listRequest.sortAscending = false;
    listRequest.foldersFirst = false;
    listRequest.previews = false;

    SearchRequest searchRequest;
    searchRequest.rootPath = QStringLiteral("/tmp/search root");
    searchRequest.query = QStringLiteral("Needle");
    searchRequest.showHidden = true;
    searchRequest.sortField = QStringLiteral("date");
    searchRequest.sortAscending = false;
    searchRequest.foldersFirst = true;
    searchRequest.previews = false;

    const BackendRequestId listId = client.list(listRequest);
    const BackendRequestId searchId = client.search(searchRequest);

    QCOMPARE(listId, BackendRequestId(1));
    QCOMPARE(searchId, BackendRequestId(2));
    QCOMPARE(transport.startedRequests.size(), 2);
    QCOMPARE(
        transport.startedRequests.at(0).arguments,
        QStringList(
            {QStringLiteral("list"),
             QStringLiteral("/tmp/list path"),
             QStringLiteral("1"),
             QStringLiteral("kind"),
             QStringLiteral("0"),
             QStringLiteral("0"),
             QStringLiteral("--preview-mode"),
             QStringLiteral("none")}));
    QCOMPARE(
        transport.startedRequests.at(1).arguments,
        QStringList(
            {QStringLiteral("search"),
             QStringLiteral("/tmp/search root"),
             QStringLiteral("Needle"),
             QStringLiteral("1"),
             QStringLiteral("date"),
             QStringLiteral("0"),
             QStringLiteral("1"),
             QStringLiteral("--preview-mode"),
             QStringLiteral("none")}));

    searchRequest.previews = true;
    const BackendRequestId directSearchId = client.search(searchRequest);
    QCOMPARE(directSearchId, BackendRequestId(3));
    QCOMPARE(
        transport.startedRequests.at(2).arguments,
        QStringList(
            {QStringLiteral("search"),
             QStringLiteral("/tmp/search root"),
             QStringLiteral("Needle"),
             QStringLiteral("1"),
             QStringLiteral("date"),
             QStringLiteral("0"),
             QStringLiteral("1"),
             QStringLiteral("--preview-mode"),
             QStringLiteral("direct")}));
}

void BackendClientTest::decodesDevicesAndForwardsDeviceOperations()
{
    InMemoryTransport transport;
    RustBackendClient client(&transport);

    QSignalSpy devicesSpy(&client, &IRustBackendClient::devicesReady);
    QSignalSpy operationSpy(&client, &IRustBackendClient::deviceOperationReady);

    const BackendRequestId devicesId = client.devices();
    QCOMPARE(transport.startedRequests.constLast().arguments, QStringList({QStringLiteral("devices")}));
    transport.succeed(
        devicesId,
        QByteArrayLiteral(
            "[{\"id\":\"path:/dev/sdb1\",\"devicePath\":\"/dev/sdb1\","
            "\"title\":\"USB\",\"subtitle\":\"32 GB · FAT32\","
            "\"mountPath\":\"/run/media/user/USB\",\"desiredMountPath\":\"\","
            "\"mounted\":true,\"canMount\":false,\"canUnmount\":true,"
            "\"canRemount\":false,\"removable\":true,\"icon\":\"drive-removable-media\"}]"));

    QTRY_COMPARE(devicesSpy.count(), 1);
    const QVector<DeviceEntry> devices = devicesSpy.takeFirst().at(1).value<QVector<DeviceEntry>>();
    QCOMPARE(devices.size(), 1);
    QCOMPARE(devices.constFirst().id, QStringLiteral("path:/dev/sdb1"));
    QCOMPARE(devices.constFirst().mounted, true);
    QCOMPARE(devices.constFirst().mountPath, QStringLiteral("/run/media/user/USB"));

    const BackendRequestId mountId = client.mount(QStringLiteral("/dev/sdb1"));
    QCOMPARE(transport.startedRequests.constLast().arguments,
             QStringList({QStringLiteral("mount"), QStringLiteral("/dev/sdb1")}));
    transport.succeed(
        mountId,
        QByteArrayLiteral("{\"ok\":true,\"mountPath\":\"/run/media/user/USB\",\"message\":\"mounted\"}"));
    QTRY_COMPARE(operationSpy.count(), 1);
    const DeviceOperationResult result = operationSpy.takeFirst().at(1)
                                             .value<DeviceOperationResult>();
    QCOMPARE(result.ok, true);
    QCOMPARE(result.mountPath, QStringLiteral("/run/media/user/USB"));
    QCOMPARE(result.message, QStringLiteral("mounted"));
}

void BackendClientTest::decodesFileOperationProgressAndResult()
{
    InMemoryTransport transport;
    RustBackendClient client(&transport);

    QSignalSpy progressSpy(&client, &IRustBackendClient::fileOperationProgress);
    QSignalSpy readySpy(&client, &IRustBackendClient::fileOperationReady);
    QSignalSpy failedSpy(&client, &IRustBackendClient::failed);

    FileOperationRequest request;
    request.mode = QStringLiteral("copy");
    request.destination = QStringLiteral("/tmp/destination");
    request.conflictPolicy = QStringLiteral("keep-both");
    request.progressMode = QStringLiteral("items");
    request.sources = {QStringLiteral("/tmp/source.txt")};

    const BackendRequestId requestId = client.fileOperation(request);
    QCOMPARE(
        transport.startedRequests.constLast().arguments,
        QStringList({QStringLiteral("file-op"), QStringLiteral("--json-events"),
                      QStringLiteral("copy"), QStringLiteral("/tmp/destination"),
                      QStringLiteral("keep-both"), QStringLiteral("--progress"),
                      QStringLiteral("items"), QStringLiteral("/tmp/source.txt")}));

    transport.succeed(
        requestId,
        QByteArrayLiteral(
            "{\"event\":\"start\",\"mode\":\"copy\",\"destination\":\"/tmp/destination\",\"total\":1}\n"
            "{\"event\":\"progress\",\"mode\":\"copy\",\"done\":1,\"total\":1,\"percent\":100,\"path\":\"/tmp/source.txt\",\"name\":\"source.txt\"}\n"
            "{\"event\":\"done\",\"mode\":\"copy\",\"destination\":\"/tmp/destination\",\"done\":1,\"total\":1,\"percent\":100}\n"));

    QTRY_COMPARE(progressSpy.count(), 1);
    QTRY_COMPARE(readySpy.count(), 1);
    QCOMPARE(failedSpy.count(), 0);
    const FileOperationProgress progress =
        progressSpy.takeFirst().at(1).value<FileOperationProgress>();
    QCOMPARE(progress.requestId, requestId);
    QCOMPARE(progress.fileName, QStringLiteral("source.txt"));
    QCOMPARE(progress.percent, 100);
    const FileOperationResult result =
        readySpy.takeFirst().at(1).value<FileOperationResult>();
    QCOMPARE(result.requestId, requestId);
    QCOMPARE(result.ok, true);
    QCOMPARE(result.destination, QStringLiteral("/tmp/destination"));
    QCOMPARE(result.doneCount, 1);
    QCOMPARE(result.totalCount, 1);
}

void BackendClientTest::forwardsLiveFileOperationProgressBeforeTerminalResult()
{
    InMemoryTransport transport;
    RustBackendClient client(&transport);
    QSignalSpy progressSpy(&client, &IRustBackendClient::fileOperationProgress);
    QSignalSpy readySpy(&client, &IRustBackendClient::fileOperationReady);

    FileOperationRequest request;
    request.mode = QStringLiteral("move");
    request.destination = QStringLiteral("/tmp/destination");
    request.sources = {QStringLiteral("/tmp/source.txt")};
    const BackendRequestId requestId = client.fileOperation(request);

    transport.stream(
        requestId,
        QByteArrayLiteral(
            "{\"event\":\"progress\",\"mode\":\"move\",\"done\":1,\"total\":1,"
            "\"percent\":100,\"path\":\"/tmp/source.txt\",\"name\":\"source.txt\"}\n"));
    QTRY_COMPARE(progressSpy.count(), 1);
    QCOMPARE(readySpy.count(), 0);

    transport.succeed(
        requestId,
        QByteArrayLiteral(
            "{\"event\":\"start\",\"mode\":\"move\",\"destination\":\"/tmp/destination\",\"total\":1}\n"
            "{\"event\":\"progress\",\"mode\":\"move\",\"done\":1,\"total\":1,"
            "\"percent\":100,\"path\":\"/tmp/source.txt\",\"name\":\"source.txt\"}\n"
            "{\"event\":\"item\",\"source\":\"/tmp/source.txt\",\"target\":\"/tmp/destination/source.txt\","
            "\"status\":\"moved\",\"errorCode\":\"\",\"message\":\"\"}\n"
            "{\"event\":\"done\",\"mode\":\"move\",\"destination\":\"/tmp/destination\",\"done\":1,\"total\":1,"
            "\"percent\":100,\"state\":\"success\"}\n"));
    QTRY_COMPARE(readySpy.count(), 1);
    QCOMPARE(progressSpy.count(), 1);
    const FileOperationResult result = readySpy.takeFirst().at(1).value<FileOperationResult>();
    QCOMPARE(result.items.size(), 1);
    QCOMPARE(result.items.constFirst().status, QStringLiteral("moved"));
}

void BackendClientTest::encodesArchiveRequestAndDecodesProgressAndResult()
{
    InMemoryTransport transport;
    RustBackendClient client(&transport);

    QSignalSpy progressSpy(&client, &IRustBackendClient::archiveOperationProgress);
    QSignalSpy readySpy(&client, &IRustBackendClient::archiveOperationReady);
    QSignalSpy failedSpy(&client, &IRustBackendClient::failed);

    ArchiveOperationRequest request;
    request.kind = QStringLiteral("create");
    request.sources = {QStringLiteral("/tmp/report.txt"), QStringLiteral("/tmp/photos")};
    request.archivePath = QStringLiteral("/tmp/Archive.tar.zst");
    request.format = QStringLiteral("tar.zst");
    request.profile = QStringLiteral("balanced");
    request.conflictPolicy = QStringLiteral("keep-both");

    const BackendRequestId requestId = client.archiveOperation(request);
    QCOMPARE(
        transport.startedRequests.constLast().arguments.at(0),
        QStringLiteral("archive-operation"));
    QCOMPARE(
        transport.startedRequests.constLast().arguments.at(1),
        QStringLiteral("--json"));
    const QJsonDocument encoded =
        QJsonDocument::fromJson(transport.startedRequests.constLast().arguments.at(2).toUtf8());
    QVERIFY(encoded.isObject());
    QCOMPARE(encoded.object().value(QStringLiteral("kind")).toString(), QStringLiteral("create"));
    QCOMPARE(encoded.object().value(QStringLiteral("sources")).toArray().size(), 2);
    QCOMPARE(
        encoded.object().value(QStringLiteral("format")).toString(),
        QStringLiteral("tar.zst"));

    transport.stream(
        requestId,
        QByteArrayLiteral(
            "{\"event\":\"progress\",\"operation\":\"create\",\"phase\":\"compressing\","
            "\"doneCount\":3,\"totalCount\":10,\"bytesDone\":-1,\"bytesTotal\":-1,"
            "\"progress\":0.3,\"percent\":30,\"currentPath\":\"/tmp/photos/a.jpg\","
            "\"currentName\":\"a.jpg\",\"statusText\":\"Compressing\"}\n"));
    QTRY_COMPARE(progressSpy.count(), 1);
    QCOMPARE(readySpy.count(), 0);

    transport.succeed(
        requestId,
        QByteArrayLiteral(
            "{\"event\":\"result\",\"operation\":\"create\",\"state\":\"success\","
            "\"destination\":\"/tmp/Archive.tar.zst\",\"phase\":\"publishing\","
            "\"doneCount\":10,\"totalCount\":10,\"bytesDone\":-1,\"bytesTotal\":-1,"
            "\"progress\":1,\"percent\":100,\"errorCode\":\"\",\"errorMessage\":\"\"}\n"));

    QTRY_COMPARE(readySpy.count(), 1);
    QCOMPARE(failedSpy.count(), 0);
    const ArchiveOperationProgress progress =
        progressSpy.takeFirst().at(1).value<ArchiveOperationProgress>();
    QCOMPARE(progress.requestId, requestId);
    QCOMPARE(progress.phase, QStringLiteral("compressing"));
    QCOMPARE(progress.doneCount, 3);
    QCOMPARE(progress.totalCount, 10);
    QCOMPARE(progress.percent, 30);
    QCOMPARE(progress.bytesTotal, qint64(-1));

    const ArchiveOperationResult result =
        readySpy.takeFirst().at(1).value<ArchiveOperationResult>();
    QCOMPARE(result.requestId, requestId);
    QCOMPARE(result.operation, QStringLiteral("create"));
    QCOMPARE(result.state, QStringLiteral("success"));
    QCOMPARE(result.destination, QStringLiteral("/tmp/Archive.tar.zst"));
    QCOMPARE(result.doneCount, 10);
    QCOMPARE(result.totalCount, 10);
    QCOMPARE(result.percent, 100);
}

void BackendClientTest::transportsArchivePasswordOutsideOperationArguments()
{
    InMemoryTransport transport;
    RustBackendClient client(&transport);

    ArchiveOperationRequest request;
    request.kind = QStringLiteral("extract");
    request.archivePath = QStringLiteral("/tmp/protected.7z");
    request.destination = QStringLiteral("/tmp/extracted");
    request.password = QStringLiteral("correct horse battery staple");

    const BackendRequestId requestId = client.archiveOperation(request);
    Q_UNUSED(requestId)
    const InMemoryTransport::StartedRequest started = transport.startedRequests.constLast();
    const QJsonDocument encoded =
        QJsonDocument::fromJson(started.arguments.constLast().toUtf8());
    QVERIFY(encoded.isObject());
    QVERIFY(!encoded.object().contains(QStringLiteral("password")));
    QVERIFY(!started.arguments.constLast().contains(QStringLiteral("correct horse")));
    QVERIFY(!started.arguments.constLast().contains(QStringLiteral("password")));
    QCOMPARE(started.stdinPayload, request.password.toUtf8());
}

void BackendClientTest::encodesDirectoryMetricsRequestAndDecodesProgressAndResult()
{
    InMemoryTransport transport;
    RustBackendClient client(&transport);
    QSignalSpy progressSpy(&client, &IRustBackendClient::directoryMetricsProgress);
    QSignalSpy readySpy(&client, &IRustBackendClient::directoryMetricsReady);
    QSignalSpy failedSpy(&client, &IRustBackendClient::failed);

    DirectoryMetricsRequest request;
    request.paths = {QStringLiteral("/tmp/one"), QStringLiteral("/tmp/two")};
    const BackendRequestId requestId = client.directoryMetrics(request);
    QCOMPARE(transport.startedRequests.constLast().arguments.at(0), QStringLiteral("directory-metrics"));
    const QJsonDocument encoded = QJsonDocument::fromJson(
        transport.startedRequests.constLast().arguments.at(2).toUtf8());
    QCOMPARE(encoded.object().value(QStringLiteral("paths")).toArray().size(), 2);

    transport.stream(
        requestId,
        QByteArrayLiteral(
            "{\"event\":\"progress\",\"operation\":\"directory-metrics\","
            "\"state\":\"running\",\"bytes\":12,\"fileCount\":2,"
            "\"directoryCount\":1,\"unreadableCount\":0,\"scannedEntryCount\":3}"));
    QTRY_COMPARE(progressSpy.count(), 1);
    QCOMPARE(progressSpy.at(0).at(1).value<DirectoryMetricsProgress>().bytes, qint64(12));

    transport.succeed(
        requestId,
        QByteArrayLiteral(
            "{\"event\":\"result\",\"operation\":\"directory-metrics\","
            "\"ok\":true,\"state\":\"success\",\"bytes\":12,"
            "\"fileCount\":2,\"directoryCount\":1,\"unreadableCount\":0,"
            "\"scannedEntryCount\":3,\"errorCode\":\"\",\"errorMessage\":\"\"}"));
    QTRY_COMPARE(readySpy.count(), 1);
    QCOMPARE(failedSpy.count(), 0);
    const DirectoryMetricsResult result =
        readySpy.at(0).at(1).value<DirectoryMetricsResult>();
    QCOMPARE(result.requestId, requestId);
    QCOMPARE(result.state, QStringLiteral("success"));
    QCOMPARE(result.fileCount, qint64(2));
}

void BackendClientTest::decodesFullWidthDirectoryMetricsCounts()
{
    InMemoryTransport transport;
    RustBackendClient client(&transport);
    QSignalSpy readySpy(&client, &IRustBackendClient::directoryMetricsReady);
    QSignalSpy failedSpy(&client, &IRustBackendClient::failed);

    DirectoryMetricsRequest request;
    request.paths = {QStringLiteral("/tmp/one")};
    const auto id = client.directoryMetrics(request);
    transport.succeed(id, QByteArrayLiteral(
        "{\"event\":\"result\",\"operation\":\"directory-metrics\","
        "\"ok\":true,\"state\":\"success\",\"bytes\":9223372036854775807,"
        "\"fileCount\":1,\"directoryCount\":0,\"unreadableCount\":0,\"scannedEntryCount\":1}"));

    QTRY_COMPARE(readySpy.count(), 1);
    QCOMPARE(failedSpy.count(), 0);
    QCOMPARE(readySpy.at(0).at(1).value<DirectoryMetricsResult>().bytes,
             std::numeric_limits<qint64>::max());
}

void BackendClientTest::rejectsMalformedDirectoryMetricsResult()
{
    InMemoryTransport transport;
    RustBackendClient client(&transport);
    QSignalSpy failedSpy(&client, &IRustBackendClient::failed);

    DirectoryMetricsRequest request;
    request.paths = {QStringLiteral("/tmp/one")};
    const BackendRequestId requestId = client.directoryMetrics(request);
    transport.succeed(requestId, QByteArrayLiteral("{\"event\":\"result\"}"));
    QTRY_COMPARE(failedSpy.count(), 1);
    QCOMPARE(failedSpy.at(0).at(0).value<BackendError>().code, QStringLiteral("decode_error"));
}

void BackendClientTest::rejectsMissingDirectoryMetricsTerminal()
{
    InMemoryTransport transport;
    RustBackendClient client(&transport);
    QSignalSpy failedSpy(&client, &IRustBackendClient::failed);

    DirectoryMetricsRequest request;
    request.paths = {QStringLiteral("/tmp/one")};
    const BackendRequestId requestId = client.directoryMetrics(request);
    transport.succeed(
        requestId,
        QByteArrayLiteral(
            "{\"event\":\"progress\",\"operation\":\"directory-metrics\","
            "\"state\":\"running\",\"bytes\":1,\"fileCount\":1,"
            "\"directoryCount\":0,\"unreadableCount\":0,\"scannedEntryCount\":1}"));

    QTRY_COMPARE(failedSpy.count(), 1);
    QCOMPARE(failedSpy.at(0).at(0).value<BackendError>().requestId, requestId);
    QCOMPARE(failedSpy.at(0).at(0).value<BackendError>().code, QStringLiteral("decode_error"));
}

void BackendClientTest::directoryMetricsTransportFailureWinsOverStreamedTerminal()
{
    InMemoryTransport transport;
    RustBackendClient client(&transport);
    QSignalSpy readySpy(&client, &IRustBackendClient::directoryMetricsReady);
    QSignalSpy failedSpy(&client, &IRustBackendClient::failed);

    DirectoryMetricsRequest request;
    request.paths = {QStringLiteral("/tmp/one")};
    const BackendRequestId requestId = client.directoryMetrics(request);
    transport.stream(
        requestId,
        QByteArrayLiteral(
            "{\"event\":\"progress\",\"operation\":\"directory-metrics\","
            "\"state\":\"running\",\"bytes\":1,\"fileCount\":1,"
            "\"directoryCount\":0,\"unreadableCount\":0,\"scannedEntryCount\":1}"));
    transport.stream(
        requestId,
        QByteArrayLiteral(
            "{\"event\":\"result\",\"operation\":\"directory-metrics\","
            "\"ok\":true,\"state\":\"success\",\"bytes\":99,"
            "\"fileCount\":9,\"directoryCount\":2,\"unreadableCount\":0,"
            "\"scannedEntryCount\":11,\"errorCode\":\"\",\"errorMessage\":\"\"}"));
    transport.failWithStdout(
        requestId,
        QStringLiteral("backend_exit"),
        QStringLiteral("worker failed"),
        QByteArrayLiteral(
            "{\"event\":\"result\",\"operation\":\"directory-metrics\","
            "\"ok\":true,\"state\":\"success\",\"bytes\":99,"
            "\"fileCount\":9,\"directoryCount\":2,\"unreadableCount\":0,"
            "\"scannedEntryCount\":11,\"errorCode\":\"\",\"errorMessage\":\"\"}"));

    QTRY_COMPARE(failedSpy.count(), 1);
    QCOMPARE(readySpy.count(), 0);
    const BackendError error =
        failedSpy.at(0).constFirst().value<BackendError>();
    QCOMPARE(error.code, QStringLiteral("backend_exit"));
    QCOMPARE(error.message, QStringLiteral("worker failed"));
}

void BackendClientTest::salvagesFileTerminalFromTransportStdout()
{
    InMemoryTransport transport;
    RustBackendClient client(&transport);
    QSignalSpy progressSpy(&client, &IRustBackendClient::fileOperationProgress);
    QSignalSpy readySpy(&client, &IRustBackendClient::fileOperationReady);
    QSignalSpy failedSpy(&client, &IRustBackendClient::failed);

    FileOperationRequest request;
    request.mode = QStringLiteral("copy");
    request.destination = QStringLiteral("/tmp/destination");
    request.sources = {QStringLiteral("/tmp/source.txt")};
    const BackendRequestId requestId = client.fileOperation(request);

    const QByteArray progress = QByteArrayLiteral(
        "{\"event\":\"progress\",\"mode\":\"copy\",\"done\":1,\"total\":1,"
        "\"percent\":100,\"path\":\"/tmp/source.txt\",\"name\":\"source.txt\"}\n");
    transport.stream(requestId, progress);
    QTRY_COMPARE(progressSpy.count(), 1);

    transport.failWithStdout(
        requestId,
        QStringLiteral("backend_exit"),
        QStringLiteral("worker exited after writing result"),
        progress + QByteArrayLiteral(
            "{\"event\":\"done\",\"mode\":\"copy\",\"destination\":\"/tmp/destination\","
            "\"done\":1,\"total\":1,\"percent\":100,\"state\":\"success\"}\n"));

    QTRY_COMPARE(readySpy.count(), 1);
    QCOMPARE(progressSpy.count(), 1);
    QCOMPARE(failedSpy.count(), 0);
}

void BackendClientTest::decodesStructuredArchiveContinuationStates()
{
    InMemoryTransport transport;
    RustBackendClient client(&transport);
    QSignalSpy readySpy(&client, &IRustBackendClient::archiveOperationReady);

    ArchiveOperationRequest request;
    request.kind = QStringLiteral("extract");
    request.archivePath = QStringLiteral("/tmp/protected.zip");
    request.destination = QStringLiteral("/tmp/protected");
    request.conflictPolicy = QStringLiteral("keep-both");
    const BackendRequestId passwordRequest = client.archiveOperation(request);

    transport.succeed(
        passwordRequest,
        QByteArrayLiteral(
            "{\"event\":\"result\",\"operation\":\"extract\","
            "\"state\":\"password-required\",\"destination\":\"/tmp/protected\","
            "\"errorCode\":\"password-required\",\"errorMessage\":\"\"}\n"));
    QTRY_COMPARE(readySpy.count(), 1);
    ArchiveOperationResult result =
        readySpy.takeFirst().at(1).value<ArchiveOperationResult>();
    QCOMPARE(result.state, QStringLiteral("password-required"));
    QCOMPARE(result.errorCode, QStringLiteral("password-required"));

    const BackendRequestId conflictRequest = client.archiveOperation(request);
    transport.succeed(
        conflictRequest,
        QByteArrayLiteral(
            "{\"event\":\"result\",\"operation\":\"extract\","
            "\"state\":\"destination-conflict\",\"destination\":\"/tmp/protected\","
            "\"errorCode\":\"destination-conflict\",\"errorMessage\":\"\"}\n"));
    QTRY_COMPARE(readySpy.count(), 1);
    result = readySpy.takeFirst().at(1).value<ArchiveOperationResult>();
    QCOMPARE(result.state, QStringLiteral("destination-conflict"));
    QCOMPARE(result.errorCode, QStringLiteral("destination-conflict"));

    transport.succeed(
        passwordRequest,
        QByteArrayLiteral(
            "{\"event\":\"result\",\"operation\":\"extract\",\"state\":\"success\"}\n"));
    QCOMPARE(readySpy.count(), 0);
}

void BackendClientTest::acceptsSynchronousTransportCompletion()
{
    SynchronousTransport transport;
    RustBackendClient client(&transport);

    QSignalSpy readySpy(&client, &IRustBackendClient::listReady);
    QSignalSpy failedSpy(&client, &IRustBackendClient::failed);

    ListRequest request;
    request.path = QStringLiteral("/tmp/example");
    request.sortField = QStringLiteral("name");
    request.sortAscending = true;
    request.foldersFirst = true;
    request.previews = true;

    const BackendRequestId requestId = client.list(request);

    QTRY_COMPARE(readySpy.count(), 1);
    QCOMPARE(failedSpy.count(), 0);
    QCOMPARE(readySpy.takeFirst().at(0).value<BackendRequestId>(), requestId);
}

void BackendClientTest::ignoresDuplicateTerminalEvents()
{
    InMemoryTransport transport;
    RustBackendClient client(&transport);

    QSignalSpy readySpy(&client, &IRustBackendClient::listReady);
    QSignalSpy failedSpy(&client, &IRustBackendClient::failed);

    ListRequest request;
    request.path = QStringLiteral("/tmp/example");
    request.sortField = QStringLiteral("name");
    request.sortAscending = true;
    request.foldersFirst = true;
    request.previews = true;

    const BackendRequestId requestId = client.list(request);
    transport.succeed(requestId, QByteArrayLiteral("[]"));
    transport.fail(requestId, QStringLiteral("backend_exit"), QStringLiteral("late failure"));
    transport.succeed(requestId, QByteArrayLiteral("[{\"fileName\":\"ignored\"}]"));

    QTRY_COMPARE(readySpy.count(), 1);
    QCOMPARE(failedSpy.count(), 0);
}

void BackendClientTest::forwardsTransportFailuresExactlyOnce()
{
    InMemoryTransport transport;
    RustBackendClient client(&transport);

    QSignalSpy failedSpy(&client, &IRustBackendClient::failed);

    SearchRequest request;
    request.rootPath = QStringLiteral("/tmp/example");
    request.query = QStringLiteral("needle");
    request.showHidden = false;
    request.sortField = QStringLiteral("name");
    request.sortAscending = true;
    request.foldersFirst = true;

    const BackendRequestId requestId = client.search(request);
    transport.fail(requestId, QStringLiteral("backend_exit"), QStringLiteral("exit code 7"));
    transport.fail(requestId, QStringLiteral("backend_exit"), QStringLiteral("duplicate"));

    QTRY_COMPARE(failedSpy.count(), 1);
    const BackendError error = failedSpy.takeFirst().constFirst().value<BackendError>();
    QCOMPARE(error.requestId, requestId);
    QCOMPARE(error.code, QStringLiteral("backend_exit"));
    QCOMPARE(error.message, QStringLiteral("exit code 7"));
}

void BackendClientTest::fakeBackendClientEmitsTypedSignalsWithoutProcessDependencies()
{
    FakeRustBackendClient client;
    QSignalSpy readySpy(&client, &IRustBackendClient::listReady);

    ListRequest request;
    request.path = QStringLiteral("/tmp/example");
    request.sortField = QStringLiteral("name");
    request.sortAscending = true;
    request.foldersFirst = true;
    request.previews = true;

    const BackendRequestId requestId = client.list(request);

    DirectoryEntry entry;
    entry.fileName = QStringLiteral("typed.txt");
    entry.filePath = QStringLiteral("/tmp/example/typed.txt");
    entry.fileUrl = QUrl(QStringLiteral("file:///tmp/example/typed.txt"));
    entry.fileKind = QStringLiteral("TXT");

    client.completeList(requestId, {entry});

    QTRY_COMPARE(readySpy.count(), 1);
    const QList<QVariant> signalArguments = readySpy.takeFirst();
    QCOMPARE(signalArguments.at(0).value<BackendRequestId>(), requestId);
    const QVector<DirectoryEntry> entries =
        signalArguments.at(1).value<QVector<DirectoryEntry>>();
    QCOMPARE(entries.size(), 1);
    QCOMPARE(entries.constFirst().fileName, QStringLiteral("typed.txt"));
}

void BackendClientTest::oneShotTransportMapsNonZeroExitToFailure()
{
    const QString python = QStandardPaths::findExecutable(QStringLiteral("python3"));
    QVERIFY2(!python.isEmpty(), "python3 must be available for transport tests");

    OneShotCliTransportOptions options;
    options.backendProgram = python;
    options.timeoutMs = 3000;
    options.maxStdoutBytes = 4096;
    options.maxStderrBytes = 4096;
    OneShotCliTransport transport(options);

    QSignalSpy completedSpy(&transport, &BackendTransport::completed);
    QSignalSpy failedSpy(&transport, &BackendTransport::failed);

    const BackendRequestId requestId = transport.start(
        {QStringLiteral("-c"),
         QStringLiteral("import sys; sys.stderr.write('boom\\n'); sys.exit(7)")});

    QTRY_COMPARE(failedSpy.count(), 1);
    QCOMPARE(completedSpy.count(), 0);

    const QList<QVariant> signalArguments = failedSpy.takeFirst();
    QCOMPARE(signalArguments.at(0).value<BackendRequestId>(), requestId);
    const BackendTransportError error =
        signalArguments.at(1).value<BackendTransportError>();
    QCOMPARE(error.requestId, requestId);
    QCOMPARE(error.code, QStringLiteral("backend_exit"));
    QVERIFY(error.message.contains(QStringLiteral("7")));
    QVERIFY(error.message.contains(QStringLiteral("boom")));
}

void BackendClientTest::oneShotTransportCancelsExactlyOnce()
{
    const QString python = QStandardPaths::findExecutable(QStringLiteral("python3"));
    QVERIFY2(!python.isEmpty(), "python3 must be available for transport tests");

    OneShotCliTransportOptions options;
    options.backendProgram = python;
    options.timeoutMs = 5000;
    options.maxStdoutBytes = 4096;
    options.maxStderrBytes = 4096;
    OneShotCliTransport transport(options);

    QSignalSpy completedSpy(&transport, &BackendTransport::completed);
    QSignalSpy failedSpy(&transport, &BackendTransport::failed);
    QSignalSpy releasedSpy(&transport, &OneShotCliTransport::requestReleased);

    const BackendRequestId requestId = transport.start(
        {QStringLiteral("-c"),
         QStringLiteral("import time; time.sleep(10)")});
    transport.cancel(requestId);

    QTRY_COMPARE(failedSpy.count(), 1);
    QTRY_COMPARE(releasedSpy.count(), 1);
    QCOMPARE(completedSpy.count(), 0);

    const BackendTransportError error =
        failedSpy.takeFirst().at(1).value<BackendTransportError>();
    QCOMPARE(error.requestId, requestId);
    QCOMPARE(error.code, QStringLiteral("cancelled"));
}

void BackendClientTest::oneShotTransportCancellationIsAsynchronous()
{
    const QString python = QStandardPaths::findExecutable(QStringLiteral("python3"));
    QVERIFY2(!python.isEmpty(), "python3 must be available for transport tests");

    OneShotCliTransportOptions options;
    options.backendProgram = python;
    options.timeoutMs = 5000;
    options.terminationGraceMs = 100;
    OneShotCliTransport transport(options);

    QSignalSpy completedSpy(&transport, &BackendTransport::completed);
    QSignalSpy failedSpy(&transport, &BackendTransport::failed);
    QSignalSpy terminateSpy(&transport, &OneShotCliTransport::processTerminateRequested);
    QSignalSpy killSpy(&transport, &OneShotCliTransport::processKillRequested);
    QSignalSpy releasedSpy(&transport, &OneShotCliTransport::requestReleased);

    const BackendRequestId requestId = transport.start(
        {QStringLiteral("-c"),
         QStringLiteral("import time; print('late', flush=True); time.sleep(10)")});
    transport.cancel(requestId);
    transport.cancel(requestId);

    QCOMPARE(failedSpy.count(), 1);
    QCOMPARE(completedSpy.count(), 0);
    QTRY_COMPARE(terminateSpy.count(), 1);
    QCOMPARE(killSpy.count(), 0);
    QTRY_COMPARE(releasedSpy.count(), 1);
    QCOMPARE(failedSpy.count(), 1);
    QCOMPARE(completedSpy.count(), 0);
}

void BackendClientTest::oneShotTransportKillsAfterTerminateGraceExpires()
{
    const QString python = QStandardPaths::findExecutable(QStringLiteral("python3"));
    QVERIFY2(!python.isEmpty(), "python3 must be available for transport tests");

    OneShotCliTransportOptions options;
    options.backendProgram = python;
    options.timeoutMs = 5000;
    options.terminationGraceMs = 25;
    OneShotCliTransport transport(options);
    QTemporaryDir readyDir;
    QVERIFY(readyDir.isValid());
    const QString readyPath = readyDir.filePath(QStringLiteral("ready"));

    QSignalSpy failedSpy(&transport, &BackendTransport::failed);
    QSignalSpy terminateSpy(&transport, &OneShotCliTransport::processTerminateRequested);
    QSignalSpy killSpy(&transport, &OneShotCliTransport::processKillRequested);
    QSignalSpy releasedSpy(&transport, &OneShotCliTransport::requestReleased);

    const BackendRequestId requestId = transport.start(
        {QStringLiteral("-c"),
         QStringLiteral(
             "import signal, sys, time; "
             "signal.pthread_sigmask(signal.SIG_BLOCK, {signal.SIGTERM}); "
             "open(sys.argv[1], 'w').close(); time.sleep(10)"),
         readyPath});
    QTRY_VERIFY(QFileInfo::exists(readyPath));
    transport.cancel(requestId);

    QCOMPARE(failedSpy.count(), 1);
    QTRY_COMPARE(terminateSpy.count(), 1);
    QTRY_COMPARE(killSpy.count(), 1);
    QTRY_COMPARE(releasedSpy.count(), 1);
    QCOMPARE(failedSpy.count(), 1);
}

void BackendClientTest::oneShotTransportIgnoresLateFinishedAfterCancellation()
{
    const QString python = QStandardPaths::findExecutable(QStringLiteral("python3"));
    QVERIFY2(!python.isEmpty(), "python3 must be available for transport tests");

    OneShotCliTransportOptions options;
    options.backendProgram = python;
    options.timeoutMs = 5000;
    options.terminationGraceMs = 100;
    OneShotCliTransport transport(options);

    QSignalSpy completedSpy(&transport, &BackendTransport::completed);
    QSignalSpy failedSpy(&transport, &BackendTransport::failed);
    QSignalSpy releasedSpy(&transport, &OneShotCliTransport::requestReleased);

    const BackendRequestId requestId = transport.start(
        {QStringLiteral("-c"), QStringLiteral("import time; time.sleep(10)")});
    transport.cancel(requestId);

    QTRY_COMPARE(failedSpy.count(), 1);
    QTRY_COMPARE(releasedSpy.count(), 1);
    QCOMPARE(completedSpy.count(), 0);
    QCOMPARE(failedSpy.count(), 1);
}

void BackendClientTest::oneShotTransportDestructionReleasesActiveProcess()
{
    const QString python = QStandardPaths::findExecutable(QStringLiteral("python3"));
    QVERIFY2(!python.isEmpty(), "python3 must be available for transport tests");

    OneShotCliTransportOptions options;
    options.backendProgram = python;
    options.timeoutMs = 5000;
    options.terminationGraceMs = 25;
    auto *transport = new OneShotCliTransport(options);
    QPointer<OneShotCliTransport> guard(transport);

    transport->start({QStringLiteral("-c"), QStringLiteral("import time; time.sleep(10)")});
    transport->deleteLater();

    QTRY_VERIFY(guard.isNull());
}

void BackendClientTest::oneShotTransportTimesOutExactlyOnce()
{
    const QString python = QStandardPaths::findExecutable(QStringLiteral("python3"));
    QVERIFY2(!python.isEmpty(), "python3 must be available for transport tests");

    OneShotCliTransportOptions options;
    options.backendProgram = python;
    options.timeoutMs = 50;
    options.maxStdoutBytes = 4096;
    options.maxStderrBytes = 4096;
    OneShotCliTransport transport(options);

    QSignalSpy completedSpy(&transport, &BackendTransport::completed);
    QSignalSpy failedSpy(&transport, &BackendTransport::failed);

    const BackendRequestId requestId = transport.start(
        {QStringLiteral("-c"),
         QStringLiteral("import time; time.sleep(2)")});

    QTRY_COMPARE(failedSpy.count(), 1);
    QCOMPARE(completedSpy.count(), 0);

    const QList<QVariant> signalArguments = failedSpy.takeFirst();
    QCOMPARE(signalArguments.at(0).value<BackendRequestId>(), requestId);
    const BackendTransportError error =
        signalArguments.at(1).value<BackendTransportError>();
    QCOMPARE(error.requestId, requestId);
    QCOMPARE(error.code, QStringLiteral("timeout"));
}

void BackendClientTest::oneShotTransportCapsOutput()
{
    const QString python = QStandardPaths::findExecutable(QStringLiteral("python3"));
    QVERIFY2(!python.isEmpty(), "python3 must be available for transport tests");

    OneShotCliTransportOptions options;
    options.backendProgram = python;
    options.timeoutMs = 3000;
    options.maxStdoutBytes = 8;
    options.maxStderrBytes = 1024;
    OneShotCliTransport transport(options);

    QSignalSpy completedSpy(&transport, &BackendTransport::completed);
    QSignalSpy failedSpy(&transport, &BackendTransport::failed);

    const BackendRequestId requestId = transport.start(
        {QStringLiteral("-c"),
         QStringLiteral("print('0123456789abcdef')")});

    QTRY_COMPARE(failedSpy.count(), 1);
    QCOMPARE(completedSpy.count(), 0);

    const BackendTransportError error =
        failedSpy.takeFirst().at(1).value<BackendTransportError>();
    QCOMPARE(error.requestId, requestId);
    QCOMPARE(error.code, QStringLiteral("output_limit_exceeded"));
}

QTEST_MAIN(BackendClientTest)

#include "tst_backend_client.moc"

void BackendClientTest::decodesListingIconNames()
{
    InMemoryTransport transport;
    RustBackendClient client(&transport);
    QSignalSpy readySpy(&client, &IRustBackendClient::listReady);

    ListRequest request;
    request.path = QStringLiteral("/tmp/example");
    const BackendRequestId requestId = client.list(request);
    transport.succeed(
        requestId,
        QByteArrayLiteral(
            "[{\"fileName\":\"Downloads\",\"filePath\":\"/tmp/example/Downloads\","
            "\"fileUrl\":\"file:///tmp/example/Downloads\",\"fileIsDir\":true,"
            "\"fileExecutable\":false,\"fileHidden\":false,\"fileSize\":0,"
            "\"fileModified\":1723265945000,\"fileKind\":\"Folder\","
            "\"filePreviewUrl\":\"\",\"fileRemote\":false,\"fileMetadataLimited\":false,"
            "\"fileFilesystem\":\"ext4\",\"fileIconNames\":[\"folder-download\",\"folder\"]},"
            "{\"fileName\":\"a.png\",\"filePath\":\"/tmp/example/a.png\","
            "\"fileUrl\":\"file:///tmp/example/a.png\",\"fileIsDir\":false,"
            "\"fileExecutable\":false,\"fileHidden\":false,\"fileSize\":1,"
            "\"fileModified\":1723265945000,\"fileKind\":\"PNG\","
            "\"filePreviewUrl\":\"\",\"fileRemote\":false,\"fileMetadataLimited\":false,"
            "\"fileFilesystem\":\"ext4\",\"fileIconNames\":[\"image-png\",\"image-x-generic\"],"
            "\"filePreviewTier\":\"large\"}]"));

    QTRY_COMPARE(readySpy.count(), 1);
    const QVector<DirectoryEntry> entries =
        readySpy.takeFirst().at(1).value<QVector<DirectoryEntry>>();
    QCOMPARE(entries.size(), 2);
    // The listing carries the icon names, so the first frame needs no visual-metadata pass.
    QCOMPARE(entries.at(0).fileIconNames, (QStringList {QStringLiteral("folder-download"), QStringLiteral("folder")}));
    QCOMPARE(entries.at(1).fileIconNames, (QStringList {QStringLiteral("image-png"), QStringLiteral("image-x-generic")}));
    QCOMPARE(entries.at(1).fileIconMetadataReady, false);
    // A cached thumbnail named by the listing carries its tier; the directory itself has none.
    QCOMPARE(entries.at(0).filePreviewTier, QString());
    QCOMPARE(entries.at(1).filePreviewTier, QStringLiteral("large"));
}

