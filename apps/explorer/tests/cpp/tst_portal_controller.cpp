#include <QSignalSpy>
#include <QTemporaryDir>
#include <QFile>
#include <QtTest>

#include "controllers/portal_controller.h"

using namespace Astrea::Explorer::Native::Backend;

class PortalControllerTest final : public QObject
{
    Q_OBJECT

private slots:
    void acceptsExactlyOnce();
    void singleFolderSelectionChecksOnlyFirstPath();
    void multipleFolderSelectionRejectsFile();
    void timeoutDoesNotPreventNextRequest();
    void rejectAndCloseDoNotDuplicateTerminalResult();
};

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
