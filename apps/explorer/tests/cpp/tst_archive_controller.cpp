#include <QSignalSpy>
#include <QDir>
#include <QFileInfo>
#include <QtTest>

#include "backend/fake_backend_client.h"
#include "controllers/archive_controller.h"
#include "controllers/navigation_controller.h"
#include "models/directory_model.h"
#include "services/archive_operation_service.h"
#include "services/directory_watch_service.h"

using namespace Astrea::Explorer::Native::Backend;
using namespace Astrea::Explorer::Native::Services;

namespace {

ExplorerArchiveQtString archiveQtString(const QString &value)
{
    return {reinterpret_cast<const uint16_t *>(value.utf16()), size_t(value.size())};
}

QString archiveQtOutput(ExplorerArchiveQtBuffer value)
{
    const auto result = QString::fromUtf16(reinterpret_cast<const char16_t *>(value.data),
                                           qsizetype(value.len));
    explorer_archive_qt_buffer_free(value);
    return result;
}

QString rustFileName(const QString &path)
{
    ExplorerArchiveQtBuffer result{};
    if (explorer_archive_qt_file_name(archiveQtString(path), &result) != EXPLORER_CORE_OK)
        qFatal("archive qt file name projection failed");
    return archiveQtOutput(result);
}

QString rustTrimmed(const QString &value)
{
    ExplorerArchiveQtBuffer result{};
    if (explorer_archive_qt_trimmed(archiveQtString(value), &result) != EXPLORER_CORE_OK)
        qFatal("archive qt trim projection failed");
    return archiveQtOutput(result);
}

ArchiveCapability capability(
    const QString &id,
    const QString &extension,
    bool create,
    bool extract,
    const QStringList &profiles = {QStringLiteral("fast"), QStringLiteral("balanced"), QStringLiteral("maximum")})
{
    ArchiveCapability result;
    result.id = id;
    result.label = id.toUpper();
    result.extension = extension;
    result.createSupported = create;
    result.extractSupported = extract;
    result.profiles = profiles;
    result.createProvider = QStringLiteral("test-provider");
    result.extractProvider = QStringLiteral("test-provider");
    return result;
}

} // namespace

class ArchiveControllerTest final : public QObject
{
    Q_OBJECT

private slots:
    void capabilityCatalogDrivesArchiveDetection();
    void createsMixedSourcesAndConsumesRealProgress();
    void extractionActionsUseDistinctDestinationModes();
    void smartExtractionReportsPublishedPathOnlyForCurrentFolder();
    void publishedParentMatchesQtPathRules();
    void createSelectsPublishedArchiveAndReportsRefusedStarts();
    void serializesJobsAndCancelsByRequestIdentity();
    void passwordContinuationUsesStructuredStates();
    void conflictContinuationUsesImplementedPolicies();
    void waitingContinuationsDoNotFinishUntilResolved();
    void cancellingWaitingContinuationFinishesAsCancelled();
    void activeCancellationUsesCancelledWorkflowState();
    void rejectsUnsafeArchiveNames();
    void canonicalArchiveStemSupportsCompoundFormats();
    void pathNameProjectionsMatchQtIncludingUtf16EdgeCases();
    void staleResultsDoNotMutateTheWorkflow();
    void refusedStartsAndContinuationsPreserveTheirFailureStates();
    void completionCallbacksCanStartAnotherLogicalWorkflow();
    void capabilitiesCallbackSeesCommittedStateAndCanStartWork();
};


struct ArchiveFixture
{
    FakeRustBackendClient client;
    ArchiveOperationService service {&client};
    DirectoryModel model;
    DirectoryWatchService watcher;
    NavigationController navigation {&client, &model, &watcher};
    ArchiveController archive {&service, &navigation};

    void loadCapabilities()
    {
        archive.refreshCapabilities();
        const BackendRequestId id = client.archiveOperationRequests().constLast().kind == QStringLiteral("capabilities")
            ? 1
            : 0;
        ArchiveOperationResult result;
        result.operation = QStringLiteral("capabilities");
        result.state = QStringLiteral("success");
        result.capabilities = {
            capability(QStringLiteral("zip"), QStringLiteral("zip"), true, true),
            capability(QStringLiteral("tar.zst"), QStringLiteral("tar.zst"), true, true),
        };
        client.completeArchiveOperation(id, result);
    }
};

void ArchiveControllerTest::capabilityCatalogDrivesArchiveDetection()
{
    ArchiveFixture fixture;
    fixture.loadCapabilities();
    QVERIFY(fixture.archive.capabilities().size() == 2);
    QVERIFY(fixture.archive.canExtractArchive(QStringLiteral("/tmp/a.zip")));
    QVERIFY(fixture.archive.canExtractArchive(QStringLiteral("/tmp/a.tzst")));
    QVERIFY(!fixture.archive.canExtractArchive(QStringLiteral("/tmp/a.rar")));
}

void ArchiveControllerTest::createsMixedSourcesAndConsumesRealProgress()
{
    ArchiveFixture fixture;
    fixture.loadCapabilities();
    QSignalSpy stateSpy(&fixture.archive, &ArchiveController::stateChanged);

    const QStringList sources {
        QStringLiteral("/tmp/report.txt"),
        QStringLiteral("/tmp/photos"),
        QStringLiteral("/tmp/notes"),
    };
    fixture.archive.startArchiveCreation(sources, QStringLiteral("Archive"), QStringLiteral("tar.zst"), QStringLiteral("balanced"));
    QCOMPARE(fixture.client.archiveOperationRequests().size(), 2);
    const ArchiveOperationRequest request = fixture.client.archiveOperationRequests().constLast();
    QCOMPARE(request.kind, QStringLiteral("create"));
    QCOMPARE(request.sources, sources);
    QCOMPARE(request.format, QStringLiteral("tar.zst"));
    QCOMPARE(request.profile, QStringLiteral("balanced"));
    QVERIFY(fixture.archive.running());

    ArchiveOperationProgress progress;
    progress.operation = QStringLiteral("create");
    progress.phase = QStringLiteral("compressing");
    progress.doneCount = 5;
    progress.totalCount = 10;
    progress.bytesDone = 50;
    progress.bytesTotal = 100;
    progress.progress = 0.5;
    progress.percent = 50;
    progress.currentName = QStringLiteral("report.txt");
    progress.statusText = QStringLiteral("Compressing");
    fixture.client.completeArchiveOperationProgress(2, progress);

    QVERIFY(stateSpy.count() > 0);
    QCOMPARE(fixture.archive.percent(), 50);
    QCOMPARE(fixture.archive.progress(), 0.5);
    QCOMPARE(fixture.archive.doneCount(), 5);
    QCOMPARE(fixture.archive.totalCount(), 10);
    QCOMPARE(fixture.archive.bytesDone(), qint64(50));
    QCOMPARE(fixture.archive.bytesTotal(), qint64(100));
    QCOMPARE(fixture.archive.currentName(), QStringLiteral("report.txt"));
}

void ArchiveControllerTest::extractionActionsUseDistinctDestinationModes()
{
    ArchiveFixture fixture;
    fixture.loadCapabilities();

    fixture.archive.startArchiveExtraction(
        QStringLiteral("/tmp/archive.tar.zst"), QStringLiteral("archive"));
    QCOMPARE(fixture.client.archiveOperationRequests().constLast().destinationMode,
        QStringLiteral("new-directory"));
    ArchiveOperationResult cancelled;
    cancelled.operation = QStringLiteral("extract");
    cancelled.state = QStringLiteral("cancelled");
    fixture.client.completeArchiveOperation(2, cancelled);

    fixture.archive.startArchiveExtractionHere(
        QStringLiteral("/tmp/archive.tar.zst"), QStringLiteral("/tmp/current"));
    QCOMPARE(fixture.client.archiveOperationRequests().constLast().destinationMode,
        QStringLiteral("into-directory"));
    fixture.client.completeArchiveOperation(3, cancelled);

    fixture.archive.startArchiveExtractionAuto(
        QStringLiteral("/tmp/archive.tar.zst"), QStringLiteral("/tmp/current"));
    QCOMPARE(fixture.client.archiveOperationRequests().constLast().destinationMode,
        QStringLiteral("auto"));
    QCOMPARE(fixture.client.archiveOperationRequests().constLast().conflictPolicy,
        QStringLiteral("keep-both"));
    QCOMPARE(fixture.client.archiveOperationRequests().constLast().destination,
        QStringLiteral("/tmp/current"));
    fixture.client.completeArchiveOperation(4, cancelled);

    fixture.archive.startArchiveExtractionTo(
        QStringLiteral("/tmp/archive.tar.zst"), QStringLiteral("/tmp/selected"));
    QCOMPARE(fixture.client.archiveOperationRequests().constLast().destinationMode,
        QStringLiteral("auto"));
    QCOMPARE(fixture.client.archiveOperationRequests().constLast().conflictPolicy,
        QStringLiteral("keep-both"));
}

void ArchiveControllerTest::createSelectsPublishedArchiveAndReportsRefusedStarts()
{
    ArchiveFixture fixture;
    fixture.loadCapabilities();
    fixture.navigation.navigateTo(QStringLiteral("/tmp/current"));
    const QString current = fixture.navigation.currentPath();
    QSignalSpy publishedSpy(&fixture.archive, &ArchiveController::extractedPathReady);

    const QStringList sources {QStringLiteral("/tmp/current/report.txt")};
    QVERIFY(fixture.archive.startArchiveCreation(sources, QStringLiteral("bundle"), QStringLiteral("zip"), QStringLiteral("balanced")));
    const qsizetype requestsWhileRunning = fixture.client.archiveOperationRequests().size();
    // A second create while one runs is refused, and the refusal does not send a request.
    QVERIFY(!fixture.archive.startArchiveCreation(sources, QStringLiteral("again"), QStringLiteral("zip"), QStringLiteral("balanced")));
    QCOMPARE(fixture.client.archiveOperationRequests().size(), requestsWhileRunning);

    ArchiveOperationResult success;
    success.operation = QStringLiteral("create");
    success.state = QStringLiteral("success");
    success.destination = QDir(current).filePath(QStringLiteral("bundle.zip"));
    fixture.client.completeArchiveOperation(fixture.archive.request(), success);
    QCOMPARE(fixture.archive.workflowState(), QStringLiteral("success"));
    QCOMPARE(publishedSpy.count(), 1);
    QCOMPARE(publishedSpy.constFirst().constFirst().toString(), QDir(current).filePath(QStringLiteral("bundle.zip")));

    // Empty sources and unsafe names are refused up front.
    QVERIFY(!fixture.archive.startArchiveCreation({}, QStringLiteral("a"), QStringLiteral("zip"), QStringLiteral("balanced")));
    QVERIFY(!fixture.archive.startArchiveCreation(sources, QStringLiteral("a/b"), QStringLiteral("zip"), QStringLiteral("balanced")));
}

void ArchiveControllerTest::smartExtractionReportsPublishedPathOnlyForCurrentFolder()
{
    ArchiveFixture fixture;
    fixture.loadCapabilities();
    fixture.navigation.navigateTo(QStringLiteral("/tmp/current"));
    const QString current = fixture.navigation.currentPath();
    QVERIFY(!current.isEmpty());
    QSignalSpy publishedSpy(&fixture.archive, &ArchiveController::extractedPathReady);

    fixture.archive.startArchiveExtractionAuto(QStringLiteral("/tmp/archive.zip"), current);
    const BackendRequestId firstRequest = fixture.archive.request();
    ArchiveOperationResult success;
    success.operation = QStringLiteral("extract");
    success.state = QStringLiteral("success");
    success.destination = QDir(current).filePath(QStringLiteral("archive"));
    fixture.client.completeArchiveOperation(firstRequest, success);
    QCOMPARE(fixture.archive.workflowState(), QStringLiteral("success"));
    QCOMPARE(publishedSpy.count(), 1);
    QCOMPARE(publishedSpy.constFirst().constFirst().toString(), success.destination);
    QCOMPARE(fixture.navigation.currentPath(), current);

    fixture.archive.startArchiveExtractionTo(
        QStringLiteral("/tmp/archive.zip"), QStringLiteral("/tmp/elsewhere"));
    ArchiveOperationResult elsewhere = success;
    elsewhere.destination = QStringLiteral("/tmp/elsewhere/archive");
    fixture.client.completeArchiveOperation(fixture.archive.request(), elsewhere);
    QCOMPARE(fixture.archive.destinationResult(), QStringLiteral("/tmp/elsewhere/archive"));
    QCOMPARE(publishedSpy.count(), 1);
    QCOMPARE(fixture.navigation.currentPath(), current);
}

void ArchiveControllerTest::publishedParentMatchesQtPathRules()
{
    ArchiveFixture fixture;
    fixture.loadCapabilities();
    fixture.navigation.navigateTo(QStringLiteral("/tmp/current"));
    const auto current = fixture.navigation.currentPath();
    QSignalSpy published(&fixture.archive, &ArchiveController::extractedPathReady);
    const QStringList destinations {QStringLiteral("/tmp/current/file.zip"),
        QStringLiteral("/tmp/current/./file.zip"), QStringLiteral("/tmp/current/a/../file.zip"),
        QStringLiteral("/tmp/current/folder/"), QStringLiteral("/tmp/other/file.zip"),
        QStringLiteral("relative.zip"), QStringLiteral(":/fixture/file.zip")};
    for (const auto &destination : destinations) {
        QVERIFY(fixture.archive.startArchiveCreation({QStringLiteral("/tmp/current/item")},
                    QStringLiteral("bundle"), QStringLiteral("zip"), QStringLiteral("balanced")));
        ArchiveOperationResult result;
        result.operation = QStringLiteral("create");
        result.state = QStringLiteral("success");
        result.destination = destination;
        const auto previous = published.size();
        fixture.client.completeArchiveOperation(fixture.archive.request(), result);
        const bool expected = QDir::cleanPath(current) == QDir::cleanPath(QFileInfo(destination).absolutePath());
        QCOMPARE(published.size() - previous, expected ? 1 : 0);
    }
}

void ArchiveControllerTest::serializesJobsAndCancelsByRequestIdentity()
{
    ArchiveFixture fixture;
    fixture.loadCapabilities();
    fixture.archive.startArchiveCreation({QStringLiteral("/tmp/a")}, QStringLiteral("a"), QStringLiteral("zip"), QStringLiteral("fast"));
    const int requestCount = fixture.client.archiveOperationRequests().size();
    fixture.archive.startArchiveExtraction(QStringLiteral("/tmp/a.zip"), QStringLiteral("a"));
    QCOMPARE(fixture.client.archiveOperationRequests().size(), requestCount);

    fixture.archive.cancelArchiveOperation();
    QCOMPARE(fixture.client.cancelledRequests(), QVector<BackendRequestId>({2}));
}

void ArchiveControllerTest::passwordContinuationUsesStructuredStates()
{
    ArchiveFixture fixture;
    fixture.loadCapabilities();
    QSignalSpy finishedSpy(&fixture.archive, &ArchiveController::operationFinished);
    fixture.archive.startArchiveExtraction(QStringLiteral("/tmp/secret.zip"), QStringLiteral("secret"));
    ArchiveOperationResult required;
    required.operation = QStringLiteral("extract");
    required.state = QStringLiteral("password-required");
    fixture.client.completeArchiveOperation(2, required);
    QVERIFY(fixture.archive.passwordPromptVisible());
    QVERIFY(!fixture.archive.running());
    QCOMPARE(fixture.archive.workflowState(), QStringLiteral("waiting-password"));

    fixture.archive.submitArchivePassword(QStringLiteral("wrong"));
    QCOMPARE(fixture.client.archiveOperationRequests().constLast().password, QStringLiteral("wrong"));
    ArchiveOperationResult bad;
    bad.operation = QStringLiteral("extract");
    bad.state = QStringLiteral("bad-password");
    fixture.client.completeArchiveOperation(3, bad);
    QVERIFY(fixture.archive.passwordPromptVisible());
    QCOMPARE(fixture.archive.workflowState(), QStringLiteral("waiting-password"));
    QVERIFY(!fixture.archive.passwordError().isEmpty());

    fixture.archive.submitArchivePassword(QStringLiteral("correct"));
    QCOMPARE(fixture.client.archiveOperationRequests().constLast().password, QStringLiteral("correct"));
    ArchiveOperationResult success;
    success.operation = QStringLiteral("extract");
    success.state = QStringLiteral("success");
    success.destination = QStringLiteral("/tmp/secret");
    success.progress = 1.0;
    success.percent = 100;
    fixture.client.completeArchiveOperation(4, success);
    QVERIFY(!fixture.archive.passwordPromptVisible());
    QVERIFY(!fixture.archive.running());
    QCOMPARE(fixture.archive.destinationResult(), QStringLiteral("/tmp/secret"));
    QCOMPARE(fixture.archive.workflowState(), QStringLiteral("success"));
    QCOMPARE(finishedSpy.count(), 1);
    QCOMPARE(finishedSpy.constFirst().at(0).toULongLong(), BackendRequestId(2));
    QCOMPARE(fixture.archive.request(), BackendRequestId(0));
}

void ArchiveControllerTest::conflictContinuationUsesImplementedPolicies()
{
    ArchiveFixture fixture;
    fixture.loadCapabilities();
    QSignalSpy finishedSpy(&fixture.archive, &ArchiveController::operationFinished);
    fixture.archive.startArchiveExtraction(QStringLiteral("/tmp/archive.zip"), QStringLiteral("archive"));
    ArchiveOperationResult conflict;
    conflict.operation = QStringLiteral("extract");
    conflict.state = QStringLiteral("destination-conflict");
    conflict.destination = QStringLiteral("/tmp/archive");
    fixture.client.completeArchiveOperation(2, conflict);
    QVERIFY(fixture.archive.conflictVisible());
    QCOMPARE(fixture.archive.conflictDestination(), QStringLiteral("/tmp/archive"));
    QCOMPARE(fixture.archive.workflowState(), QStringLiteral("waiting-conflict"));

    fixture.archive.submitArchiveConflict(QStringLiteral("overwrite"));
    QCOMPARE(fixture.client.archiveOperationRequests().constLast().conflictPolicy, QStringLiteral("overwrite"));
    ArchiveOperationResult success;
    success.operation = QStringLiteral("extract");
    success.state = QStringLiteral("success");
    success.destination = QStringLiteral("/tmp/archive");
    fixture.client.completeArchiveOperation(3, success);
    QVERIFY(!fixture.archive.conflictVisible());
    QVERIFY(!fixture.archive.running());
    QCOMPARE(fixture.archive.workflowState(), QStringLiteral("success"));
    QCOMPARE(finishedSpy.count(), 1);
    QCOMPARE(finishedSpy.constFirst().at(0).toULongLong(), BackendRequestId(2));
    QCOMPARE(fixture.archive.request(), BackendRequestId(0));
}

void ArchiveControllerTest::waitingContinuationsDoNotFinishUntilResolved()
{
    ArchiveFixture fixture;
    fixture.loadCapabilities();
    QSignalSpy finishedSpy(&fixture.archive, &ArchiveController::operationFinished);

    fixture.archive.startArchiveExtraction(QStringLiteral("/tmp/secret.zip"), QStringLiteral("secret"));
    ArchiveOperationResult required;
    required.operation = QStringLiteral("extract");
    required.state = QStringLiteral("password-required");
    fixture.client.completeArchiveOperation(2, required);
    QCOMPARE(finishedSpy.count(), 0);

    fixture.archive.submitArchivePassword(QStringLiteral("secret"));
    ArchiveOperationResult conflict;
    conflict.operation = QStringLiteral("extract");
    conflict.state = QStringLiteral("destination-conflict");
    fixture.client.completeArchiveOperation(3, conflict);
    QCOMPARE(finishedSpy.count(), 0);
}

void ArchiveControllerTest::cancellingWaitingContinuationFinishesAsCancelled()
{
    ArchiveFixture fixture;
    fixture.loadCapabilities();
    QSignalSpy finishedSpy(&fixture.archive, &ArchiveController::operationFinished);

    fixture.archive.startArchiveExtraction(QStringLiteral("/tmp/secret.zip"), QStringLiteral("secret"));
    ArchiveOperationResult required;
    required.operation = QStringLiteral("extract");
    required.state = QStringLiteral("password-required");
    fixture.client.completeArchiveOperation(2, required);
    fixture.archive.cancelArchivePassword();
    QCOMPARE(fixture.archive.workflowState(), QStringLiteral("cancelled"));
    QVERIFY(!fixture.archive.passwordPromptVisible());
    QCOMPARE(finishedSpy.count(), 1);
    QCOMPARE(finishedSpy.constFirst().at(2).toBool(), false);

    ArchiveFixture conflictFixture;
    conflictFixture.loadCapabilities();
    QSignalSpy conflictFinished(&conflictFixture.archive, &ArchiveController::operationFinished);
    conflictFixture.archive.startArchiveExtraction(QStringLiteral("/tmp/archive.zip"), QStringLiteral("archive"));
    ArchiveOperationResult conflict;
    conflict.operation = QStringLiteral("extract");
    conflict.state = QStringLiteral("destination-conflict");
    conflictFixture.client.completeArchiveOperation(2, conflict);
    conflictFixture.archive.cancelArchiveConflict();
    QCOMPARE(conflictFixture.archive.workflowState(), QStringLiteral("cancelled"));
    QCOMPARE(conflictFinished.count(), 1);
}

void ArchiveControllerTest::activeCancellationUsesCancelledWorkflowState()
{
    ArchiveFixture fixture;
    fixture.loadCapabilities();
    fixture.archive.startArchiveCreation(
        {QStringLiteral("/tmp/a")}, QStringLiteral("a"), QStringLiteral("zip"), QStringLiteral("balanced"));
    fixture.archive.cancelArchiveOperation();
    ArchiveOperationResult cancelled;
    cancelled.operation = QStringLiteral("create");
    cancelled.state = QStringLiteral("cancelled");
    fixture.client.completeArchiveOperation(2, cancelled);
    QCOMPARE(fixture.archive.workflowState(), QStringLiteral("cancelled"));
    QCOMPARE(fixture.archive.status(), QStringLiteral("Cancelled"));
    QVERIFY(fixture.archive.error().isEmpty());
}

void ArchiveControllerTest::rejectsUnsafeArchiveNames()
{
    ArchiveFixture fixture;
    fixture.loadCapabilities();
    for (const QString &name : {QStringLiteral("../escape"), QStringLiteral("folder/name"), QStringLiteral("folder\\name")}) {
        fixture.archive.startArchiveCreation(
            {QStringLiteral("/tmp/source")}, name, QStringLiteral("zip"), QStringLiteral("balanced"));
    }
    QCOMPARE(fixture.client.archiveOperationRequests().size(), 1);
}

void ArchiveControllerTest::canonicalArchiveStemSupportsCompoundFormats()
{
    const QStringList names {
        QStringLiteral("Archive.zip"), QStringLiteral("Archive.7z"),
        QStringLiteral("Archive.rar"), QStringLiteral("Archive.tar"),
        QStringLiteral("Archive.tar.gz"), QStringLiteral("Archive.tgz"),
        QStringLiteral("Archive.tar.bz2"), QStringLiteral("Archive.tbz2"),
        QStringLiteral("Archive.tar.xz"), QStringLiteral("Archive.txz"),
        QStringLiteral("Archive.tar.zst"), QStringLiteral("Archive.tzst"),
    };
    for (const QString &name : names) {
        QCOMPARE(ArchiveController::canonicalArchiveStem(name), QStringLiteral("Archive"));
    }
    const QString unicode = QStringLiteral("Archive.tar.zſt");
    const auto expected = unicode.endsWith(QStringLiteral(".tar.zst"), Qt::CaseInsensitive)
        ? QStringLiteral("Archive") : unicode;
    QCOMPARE(ArchiveController::canonicalArchiveStem(unicode), expected);
}

void ArchiveControllerTest::pathNameProjectionsMatchQtIncludingUtf16EdgeCases()
{
    QString unpaired;
    const char16_t unpairedUnits[] = {u'/', u'x', 0xd800, u'/', u'y'};
    unpaired = QString::fromUtf16(unpairedUnits, qsizetype(std::size(unpairedUnits)));
    QString embeddedNul;
    const char16_t nulUnits[] = {u'/', u'a', 0, u'b'};
    embeddedNul = QString::fromUtf16(nulUnits, qsizetype(std::size(nulUnits)));

    const QStringList paths {
        QString(), QStringLiteral("/"), QStringLiteral("//"), QStringLiteral("a/"),
        QStringLiteral("a//b"), QStringLiteral("a/../b"), QStringLiteral(".hidden"),
        QStringLiteral("../relative/file.tar.gz"), QStringLiteral("/a/../../b"),
        unpaired, embeddedNul,
    };
    for (const auto &path : paths) {
        QCOMPARE(rustFileName(path), QFileInfo(path).fileName());
    }

    const QStringList segments {QString(), QStringLiteral("."), QStringLiteral(".."),
                                QStringLiteral("a"), QStringLiteral("b")};
    for (const auto &first : segments) {
        for (const auto &second : segments) {
            for (const auto &third : segments) {
                const QString relative = QStringList{first, second, third}.join(QLatin1Char('/'));
                for (const auto &path : {relative, QLatin1Char('/') + relative}) {
                    QCOMPARE(rustFileName(path), QFileInfo(path).fileName());
                }
            }
        }
    }

    const QStringList names {
        QString(), QStringLiteral("  archive.zip  "), QString::fromUtf8("\xc2\xa0" "archive" "\xe2\x80\xaf"),
        QString::fromUtf8("\xe3\x80\x80" "archive" "\xe3\x80\x80"), embeddedNul, unpaired,
    };
    for (const auto &name : names)
        QCOMPARE(rustTrimmed(name), name.trimmed());

    for (uint32_t unit = 0; unit <= 0xffff; ++unit) {
        const char16_t units[] = {char16_t(unit), u'a', char16_t(unit)};
        const QString value = QString::fromUtf16(units, 3);
        QCOMPARE(rustTrimmed(value), value.trimmed());
    }
}

void ArchiveControllerTest::staleResultsDoNotMutateTheWorkflow()
{
    ArchiveFixture fixture;
    fixture.loadCapabilities();
    fixture.archive.startArchiveCreation({QStringLiteral("/tmp/a")}, QStringLiteral("a"), QStringLiteral("zip"), QStringLiteral("balanced"));
    ArchiveOperationResult stale;
    stale.operation = QStringLiteral("create");
    stale.state = QStringLiteral("success");
    stale.destination = QStringLiteral("/tmp/stale.zip");
    fixture.client.completeArchiveOperation(99, stale);
    QVERIFY(fixture.archive.running());
    QCOMPARE(fixture.archive.destinationResult(), QString());
}

void ArchiveControllerTest::refusedStartsAndContinuationsPreserveTheirFailureStates()
{
    ArchiveFixture fixture;
    fixture.loadCapabilities();
    ArchiveOperationRequest external;
    external.kind = QStringLiteral("capabilities");
    const auto occupied = fixture.service.start(external);
    QVERIFY(occupied != 0);
    QVERIFY(!fixture.archive.startArchiveCreation({QStringLiteral("/tmp/a")},
        QStringLiteral("bundle"), QStringLiteral("zip"), {}));
    QVERIFY(!fixture.archive.running());
    QCOMPARE(fixture.archive.workflowState(), QStringLiteral("failed"));
    QVERIFY(!fixture.archive.error().isEmpty());
    const auto revision = fixture.archive.stateRevision();
    fixture.archive.refreshCapabilities();
    QCOMPARE(fixture.archive.stateRevision(), revision);
    fixture.archive.startArchiveExtractionAuto(QStringLiteral("/tmp/a.zip"), QStringLiteral("/tmp/out"));
    QCOMPARE(fixture.archive.workflowState(), QStringLiteral("failed"));
    QCOMPARE(fixture.archive.status(), QStringLiteral("Extracting..."));
    QVERIFY(fixture.archive.error().isEmpty());
    ArchiveOperationResult done;
    done.state = QStringLiteral("success");
    fixture.client.completeArchiveOperation(occupied, done);

    fixture.archive.startArchiveExtractionAuto(QStringLiteral("/tmp/a.zip"), QStringLiteral("/tmp/out"));
    const auto logical = fixture.archive.request();
    ArchiveOperationResult required;
    required.operation = QStringLiteral("extract");
    required.state = QStringLiteral("password-required");
    fixture.client.completeArchiveOperation(logical, required);
    const auto blocked = fixture.service.start(external);
    QVERIFY(blocked != 0);
    fixture.archive.submitArchivePassword(QStringLiteral("fixture-password"));
    QVERIFY(!fixture.archive.running());
    QVERIFY(fixture.archive.passwordPromptVisible());
    QCOMPARE(fixture.archive.workflowState(), QStringLiteral("waiting-password"));
    QSignalSpy finished(&fixture.archive, &ArchiveController::operationFinished);
    fixture.archive.cancelArchivePassword();
    QCOMPARE(finished.count(), 1);
    QCOMPARE(finished.first().at(0).toULongLong(), logical);
}

void ArchiveControllerTest::completionCallbacksCanStartAnotherLogicalWorkflow()
{
    ArchiveFixture fixture;
    fixture.loadCapabilities();
    QSignalSpy finished(&fixture.archive, &ArchiveController::operationFinished);
    fixture.archive.startArchiveExtractionAuto(QStringLiteral("/tmp/first.zip"), QStringLiteral("/tmp/first"));
    const auto first = fixture.archive.request();
    ArchiveOperationResult required;
    required.operation = QStringLiteral("extract");
    required.state = QStringLiteral("password-required");
    fixture.client.completeArchiveOperation(first, required);
    fixture.archive.submitArchivePassword(QStringLiteral("first-password"));
    const auto continuation = fixture.archive.request();
    bool started = false;
    connect(&fixture.archive, &ArchiveController::stateChanged, &fixture.archive, [&] {
        if (started || fixture.archive.workflowState() != QStringLiteral("success")) return;
        started = true;
        fixture.archive.startArchiveExtractionAuto(QStringLiteral("/tmp/second.zip"), QStringLiteral("/tmp/second"));
    });
    ArchiveOperationResult success;
    success.operation = QStringLiteral("extract");
    success.state = QStringLiteral("success");
    fixture.client.completeArchiveOperation(continuation, success);
    QVERIFY(started);
    QVERIFY(fixture.archive.running());
    const auto second = fixture.archive.request();
    QVERIFY(second != 0 && second != first && second != continuation);
    QCOMPARE(finished.count(), 1);
    QCOMPARE(finished.first().at(0).toULongLong(), first);
    fixture.client.completeArchiveOperation(second, required);
    fixture.archive.cancelArchivePassword();
    QCOMPARE(finished.count(), 2);
    QCOMPARE(finished.last().at(0).toULongLong(), second);
    QCOMPARE(fixture.archive.workflowState(), QStringLiteral("cancelled"));
}

void ArchiveControllerTest::capabilitiesCallbackSeesCommittedStateAndCanStartWork()
{
    ArchiveFixture fixture;
    QSignalSpy finished(&fixture.archive, &ArchiveController::operationFinished);
    bool started = false;
    connect(&fixture.archive, &ArchiveController::capabilitiesChanged, &fixture.archive, [&] {
        QVERIFY(!fixture.archive.running());
        QVERIFY(fixture.archive.canExtractArchive(QStringLiteral("/tmp/a.zip")));
        started = fixture.archive.startArchiveCreation({QStringLiteral("/tmp/a")},
            QStringLiteral("bundle"), QStringLiteral("zip"), {});
    });
    fixture.loadCapabilities();
    QVERIFY(started);
    QVERIFY(fixture.archive.running());
    QCOMPARE(fixture.archive.operationKind(), QStringLiteral("create"));
    QCOMPARE(fixture.archive.workflowState(), QStringLiteral("running"));
    QCOMPARE(fixture.archive.request(), BackendRequestId(2));
    QCOMPARE(finished.count(), 1);
    QCOMPARE(finished.first().at(0).toULongLong(), BackendRequestId(1));
    QCOMPARE(finished.first().at(1).toString(), QStringLiteral("capabilities"));
}

QTEST_MAIN(ArchiveControllerTest)
#include "tst_archive_controller.moc"
