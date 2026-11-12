#include <QSignalSpy>
#include <QTemporaryDir>
#include <QFile>
#include <QFileInfo>
#include <QDir>
#include <QtTest>

#include "controllers/portal_controller.h"

using namespace Astrea::Explorer::Native::Backend;

class PortalControllerTest final : public QObject
{
    Q_OBJECT

private slots:
    void acceptsExactlyOnce();
    void selectionEqualityPreservesExactUtf16AndOrder();
    void selectedPathsProjectCurrentCoreSelection();
    void completionKeepsAcceptedSelectionAcrossReentrantBegin();
    void singleFolderSelectionChecksOnlyFirstPath();
    void multipleFolderSelectionRejectsFile();
    void folderProbeMatchesQtWithoutCallingAdapter();
    void timeoutDoesNotPreventNextRequest();
    void rejectAndCloseDoNotDuplicateTerminalResult();
};

void PortalControllerTest::folderProbeMatchesQtWithoutCallingAdapter()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString link = directory.filePath(QStringLiteral("folder-link"));
    QVERIFY(QFile::link(directory.path(), link));
    const auto filePath = directory.filePath(QStringLiteral("file"));
    QFile file(filePath);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.close();
    QVERIFY(QDir().mkdir(directory.filePath(QStringLiteral("\uFFFD"))));
    QString unpaired = directory.path() + QLatin1Char('/');
    unpaired.append(QChar(0xd800));
    const QStringList paths {directory.path(), link, filePath, directory.filePath(QStringLiteral("missing")),
                             QStringLiteral("."), unpaired, QStringLiteral(":/missing")};
    struct Context { QString path; int calls = 0; };
    const auto item = [](void *opaque, size_t, const uint16_t **data, size_t *len) {
        const auto &path = static_cast<Context *>(opaque)->path;
        *data = path.utf16();
        *len = size_t(path.size());
        return true;
    };
    const auto resource = [](void *opaque, size_t) {
        auto &context = *static_cast<Context *>(opaque);
        ++context.calls;
        return QFileInfo(context.path).isDir();
    };
    for (const auto &path : paths) {
        Context context{path};
        const std::unique_ptr<ExplorerPortal, decltype(&explorer_portal_free)> portal(
            explorer_portal_new(), &explorer_portal_free);
        explorer_portal_begin(portal.get(), false, true);
        QVERIFY(explorer_portal_set_selection(portal.get(), 1, item, &context));
        const auto decision = explorer_portal_accept(portal.get(), resource, &context);
        QCOMPARE(decision.accepted_count != 0, QFileInfo(path).isDir());
        QCOMPARE(context.calls, path.startsWith(QLatin1Char(':')) ? 1 : 0);
    }
}

void PortalControllerTest::acceptsExactlyOnce()
{
    PortalController controller;
    QSignalSpy completedSpy(&controller, &PortalController::completed);
    controller.begin({QStringLiteral("open"), false, false, QStringLiteral("/tmp")});
    controller.setSelectedPaths({QStringLiteral("/tmp/file.txt")});
    controller.accept();
    controller.accept();

    QTRY_COMPARE(completedSpy.count(), 1);
    const PortalResult result = completedSpy.takeFirst().at(0).value<PortalResult>();
    QCOMPARE(result.accepted, true);
    QCOMPARE(result.paths, QStringList({QStringLiteral("/tmp/file.txt")}));
}

void PortalControllerTest::selectionEqualityPreservesExactUtf16AndOrder()
{
    QString exact;
    exact.resize(2);
    exact[0] = QChar(0xfeff);
    exact[1] = QChar(0xd800);
    const QStringList paths{exact, QStringLiteral("duplicate"), QStringLiteral("duplicate")};

    PortalController controller;
    QSignalSpy changedSpy(&controller, &PortalController::selectedPathsChanged);
    controller.begin({});
    changedSpy.clear();
    controller.setSelectedPaths(paths);
    QCOMPARE(changedSpy.count(), 1);
    QCOMPARE(controller.selectedPaths(), paths);
    QCOMPARE(controller.selectedPaths().first().at(0).unicode(), ushort(0xfeff));
    QCOMPARE(controller.selectedPaths().first().at(1).unicode(), ushort(0xd800));

    controller.setSelectedPaths(paths);
    QCOMPARE(changedSpy.count(), 1);

    QStringList reordered{paths.at(1), paths.at(0), paths.at(2)};
    controller.setSelectedPaths(reordered);
    QCOMPARE(changedSpy.count(), 2);
    QCOMPARE(controller.selectedPaths(), reordered);
}

void PortalControllerTest::selectedPathsProjectCurrentCoreSelection()
{
    PortalController controller;
    QSignalSpy changedSpy(&controller, &PortalController::selectedPathsChanged);
    controller.begin({});
    controller.setSelectedPaths({QStringLiteral("/first")});
    QCOMPARE(controller.selectedPaths(), QStringList{QStringLiteral("/first")});

    controller.begin({});
    QVERIFY(controller.selectedPaths().isEmpty());
    QCOMPARE(changedSpy.count(), 3);
}

void PortalControllerTest::completionKeepsAcceptedSelectionAcrossReentrantBegin()
{
    PortalController controller;
    QSignalSpy completedSpy(&controller, &PortalController::completed);
    controller.begin({});
    const QStringList acceptedPaths{QStringLiteral("/accepted")};
    controller.setSelectedPaths(acceptedPaths);

    bool reentered = false;
    connect(&controller, &PortalController::stateChanged, &controller, [&] {
        if (reentered)
            return;
        reentered = true;
        controller.begin({});
    });

    controller.accept();
    QCOMPARE(completedSpy.count(), 1);
    const auto result = completedSpy.takeFirst().at(0).value<PortalResult>();
    QVERIFY(result.accepted);
    QCOMPARE(result.paths, acceptedPaths);
    QVERIFY(controller.selectedPaths().isEmpty());
}

void PortalControllerTest::rejectAndCloseDoNotDuplicateTerminalResult()
{
    PortalController controller;
    QSignalSpy completedSpy(&controller, &PortalController::completed);
    controller.begin({QStringLiteral("save"), false, false, QStringLiteral("/tmp")});
    controller.reject();
    controller.close();
    controller.consumerDied();

    QTRY_COMPARE(completedSpy.count(), 1);
    const PortalResult result = completedSpy.takeFirst().at(0).value<PortalResult>();
    QCOMPARE(result.accepted, false);
    QVERIFY(result.reason == QStringLiteral("rejected"));
}

void PortalControllerTest::singleFolderSelectionChecksOnlyFirstPath()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    PortalController controller;
    QSignalSpy completed(&controller, &PortalController::completed);
    controller.begin({QStringLiteral("open"), false, true, dir.path()});
    controller.setSelectedPaths({dir.path(), dir.filePath(QStringLiteral("missing"))});
    controller.accept();

    QCOMPARE(completed.size(), 1);
    const auto result = completed.at(0).at(0).value<PortalResult>();
    QVERIFY(result.accepted);
    QCOMPARE(result.paths, QStringList{dir.path()});
    QCOMPARE(controller.selectedPaths(), result.paths);
}

void PortalControllerTest::multipleFolderSelectionRejectsFile()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    QFile file(dir.filePath(QStringLiteral("file.txt")));
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.close();

    PortalController controller;
    QSignalSpy completed(&controller, &PortalController::completed);
    controller.begin({QStringLiteral("open"), true, true, dir.path()});
    controller.setSelectedPaths({dir.path(), file.fileName()});
    controller.accept();
    controller.reject();

    QCOMPARE(completed.size(), 1);
    const auto result = completed.at(0).at(0).value<PortalResult>();
    QVERIFY(!result.accepted);
    QCOMPARE(result.reason, QStringLiteral("directory_required"));
    QVERIFY(result.paths.isEmpty());
}

void PortalControllerTest::timeoutDoesNotPreventNextRequest()
{
    PortalController controller;
    QSignalSpy completed(&controller, &PortalController::completed);
    controller.begin({});
    controller.timeout();
    controller.close();
    QCOMPARE(completed.size(), 1);
    QCOMPARE(completed.at(0).at(0).value<PortalResult>().reason, QStringLiteral("timeout"));

    controller.begin({});
    controller.accept();
    QCOMPARE(completed.size(), 2);
    QCOMPARE(completed.at(1).at(0).value<PortalResult>().reason, QStringLiteral("selection_required"));
}

QTEST_GUILESS_MAIN(PortalControllerTest)

#include "tst_portal_controller.moc"
