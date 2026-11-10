#include "backend/fake_backend_client.h"
#include "controllers/preview_controller.h"
#include "controllers/thumbnail_preparation_controller.h"
#include "models/directory_model.h"
#include <QDir>
#include <QFile>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <QtTest>
#ifdef Q_OS_LINUX
#include <sys/stat.h>
#include <sys/sysmacros.h>
#endif
using namespace Astrea::Explorer::Native::Backend;
using namespace Astrea::Explorer::Native::Services;
class ThumbnailPreparationControllerTest : public QObject
{
    Q_OBJECT
  private slots:
    void warmsBoundedBatchesAndYieldsToForeground();
    void disabledAndOnOpenDoNotWarm();
    void excludesHiddenSymlinkAndChildOverride();
    void persistsOnlySuccessfulDwellVisits();
    void foregroundRequestPreventsWarmDispatch();
    void excludesSharedThumbnailCache();
    void prioritizesNewestImages();
    void resolvesDeviceFromPath();
};
static void touch(const QString &path)
{
    QFile f(path);
    QVERIFY(f.open(QIODevice::WriteOnly));
    f.write("fixture");
}
static ThumbnailPreparationOptions fastOptions()
{
    return {40, 30, 300, 30};
}
void ThumbnailPreparationControllerTest::resolvesDeviceFromPath()
{
#ifdef Q_OS_LINUX
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QByteArray path = QFile::encodeName(dir.path());
    struct stat info{};
    QCOMPARE(::stat(path.constData(), &info), 0);
    const QByteArray type("ext4");
    const auto str = [](const QByteArray &s) -> ExplorerCoreString {
        return {reinterpret_cast<const uint8_t *>(s.constData()), size_t(s.size())};
    };
    QCOMPARE(explorer_thumbnail_storage_eligible(true, true, str(type), str(path)),
             explorer_thumbnail_fixed_device(major(info.st_dev), minor(info.st_dev)));
    QVERIFY(!explorer_thumbnail_storage_eligible(false, true, str(type), str(path)));
#endif
}
void ThumbnailPreparationControllerTest::prioritizesNewestImages()
{
    QTemporaryDir dir;
    const auto older = dir.filePath("older.png");
    const auto newer = dir.filePath("newer.PNG");
    touch(older);
    touch(newer);
    QFile oldFile(older);
    QVERIFY(oldFile.open(QIODevice::ReadWrite));
    QVERIFY(oldFile.setFileTime(QDateTime::fromSecsSinceEpoch(1'600'000'000), QFileDevice::FileModificationTime));
    oldFile.close();
    QFile newFile(newer);
    QVERIFY(newFile.open(QIODevice::ReadWrite));
    QVERIFY(newFile.setFileTime(QDateTime::fromSecsSinceEpoch(1'700'000'000), QFileDevice::FileModificationTime));
    newFile.close();
    FakeRustBackendClient client;
    ThumbnailPreparationPolicy policy(dir.filePath("state.json"), {dir.path()});
    ThumbnailPreparationController controller(&client, nullptr, &policy, fastOptions());
    controller.setEnabled(true);
    QTRY_COMPARE(client.utilityRequests().size(), 1);
    QCOMPARE(client.utilityRequests().first().arguments, QStringList({"256", newer, older}));
    controller.setEnabled(false);
}
void ThumbnailPreparationControllerTest::warmsBoundedBatchesAndYieldsToForeground()
{
    QTemporaryDir dir;
    for (int i = 0; i < 9; ++i)
    {
        touch(dir.filePath(QString::number(i) + ".png"));
    }
    FakeRustBackendClient client;
    DirectoryModel model;
    PreviewController foreground(&client, &model);
    ThumbnailPreparationPolicy policy(dir.filePath("state.json"), {dir.path()});
    ThumbnailPreparationController c(&client, &foreground, &policy, fastOptions());
    c.setForegroundBusy(true);
    c.setEnabled(true);
    QTest::qWait(150);
    QCOMPARE(client.utilityRequests().size(), 0);
    c.setForegroundBusy(false);
    QTRY_COMPARE(client.utilityRequests().size(), 1);
    const auto request = client.utilityRequests().first();
    QCOMPARE(request.operation, QStringLiteral("thumbnail-batch"));
    QCOMPARE(request.arguments.first(), QStringLiteral("256"));
    QCOMPARE(request.arguments.size(), 5); // target + at most4 paths
    QTest::qWait(100);
    QCOMPARE(client.utilityRequests().size(), 1); // one in flight
    c.setForegroundBusy(true);
    client.completeUtility(1, UtilityResult{0, QStringLiteral("thumbnail-batch"), true, {}});
    QTest::qWait(100);
    QCOMPARE(client.utilityRequests().size(), 1);
    c.setForegroundBusy(false);
    QTRY_COMPARE(client.utilityRequests().size(), 2);
    c.setEnabled(false);
    client.completeUtility(2, UtilityResult{0, QStringLiteral("thumbnail-batch"), true, {}});
    QTest::qWait(100);
    QCOMPARE(client.utilityRequests().size(), 2);
}
void ThumbnailPreparationControllerTest::disabledAndOnOpenDoNotWarm()
{
    QTemporaryDir dir;
    touch(dir.filePath("photo.png"));
    FakeRustBackendClient client;
    ThumbnailPreparationPolicy policy(dir.filePath("state.json"), {dir.path()});
    ThumbnailPreparationController c(&client, nullptr, &policy, fastOptions());
    QTest::qWait(100);
    QCOMPARE(client.utilityRequests().size(), 0);
    QVERIFY(!c.setFolderMode(dir.path(), "ALWAYS"));
    QCOMPARE(c.folderMode(dir.path()), QStringLiteral("automatic"));
    QVERIFY(c.setFolderMode(dir.path(), "on-open"));
    QCOMPARE(c.folderMode(dir.path()), QStringLiteral("on-open"));
    c.setEnabled(true);
    QTest::qWait(150);
    QCOMPARE(client.utilityRequests().size(), 0);
    QVERIFY(c.setFolderMode(dir.path(), "always"));
    QCOMPARE(c.folderMode(dir.path()), QStringLiteral("always"));
    QTRY_COMPARE(client.utilityRequests().size(), 1);
    c.setEnabled(false);
}
void ThumbnailPreparationControllerTest::excludesHiddenSymlinkAndChildOverride()
{
    QTemporaryDir dir;
    QDir(dir.path()).mkdir("excluded");
    QDir(dir.path()).mkdir("included");
    touch(dir.filePath(".hidden.png"));
    touch(dir.filePath("included/photo.png"));
    touch(dir.filePath("excluded/private.png"));
    QVERIFY(QFile::link(dir.filePath("excluded"), dir.filePath("alias")));
    FakeRustBackendClient client;
    ThumbnailPreparationPolicy policy(dir.filePath("state.json"), {dir.path()});
    QVERIFY(policy.setMode(dir.filePath("excluded"), ThumbnailPreparationPolicy::Mode::OnOpen));
    ThumbnailPreparationController c(&client, nullptr, &policy, fastOptions());
    c.setEnabled(true);
    QTRY_COMPARE(client.utilityRequests().size(), 1);
    QCOMPARE(client.utilityRequests().first().arguments,
             QStringList({"256", dir.filePath("included/photo.png")}));
    c.setEnabled(false);
}
void ThumbnailPreparationControllerTest::persistsOnlySuccessfulDwellVisits()
{
    QTemporaryDir dir;
    FakeRustBackendClient client;
    ThumbnailPreparationPolicy policy(dir.filePath("state.json"));
    ThumbnailPreparationController c(&client, nullptr, &policy, fastOptions());
    c.observeFolder(dir.path(), false);
    QTest::qWait(80);
    QVERIFY(!QFile::exists(dir.filePath("state.json")));
    c.observeFolder(dir.path(), true);
    QTRY_VERIFY(QFile::exists(dir.filePath("state.json")));
    QFile state(dir.filePath("state.json"));
    QVERIFY(state.open(QIODevice::ReadOnly));
    const auto first = state.readAll();
    state.close();
    c.observeFolder(dir.path(), true); // refresh does not count
    QTest::qWait(80);
    QVERIFY(state.open(QIODevice::ReadOnly));
    QCOMPARE(state.readAll(), first);
}
void ThumbnailPreparationControllerTest::foregroundRequestPreventsWarmDispatch()
{
    QTemporaryDir dir;
    const auto path = dir.filePath("photo.png");
    touch(path);
    FakeRustBackendClient client;
    DirectoryModel model;
    DirectoryEntry entry;
    entry.filePath = path;
    model.applyEntries({entry}, 1);
    PreviewController foreground(&client, &model);
    foreground.beginGeneration(1, false);
    ThumbnailPreparationPolicy policy(dir.filePath("state.json"), {dir.path()});
    ThumbnailPreparationController c(&client, &foreground, &policy, fastOptions());
    c.setEnabled(true);
    foreground.requestSelectedPreview(path, 512);
    QTRY_COMPARE(client.utilityRequests().size(), 1);
    QCOMPARE(client.utilityRequests().first().arguments.first(), QStringLiteral("512"));
    QTest::qWait(180);
    QCOMPARE(client.utilityRequests().size(), 1);
    client.completeUtility(1, UtilityResult{0, QStringLiteral("thumbnail-batch"), true, {}});
    QTRY_COMPARE(client.utilityRequests().size(), 2);
    QCOMPARE(client.utilityRequests().last().arguments.first(), QStringLiteral("256"));
    c.setEnabled(false);
}
void ThumbnailPreparationControllerTest::excludesSharedThumbnailCache()
{
    QTemporaryDir dir;
    QDir(dir.path()).mkpath("cache/thumbnails/large");
    touch(dir.filePath("photo.png"));
    touch(dir.filePath("cache/thumbnails/large/cached.png"));
    const auto previous = qgetenv("XDG_CACHE_HOME");
    qputenv("XDG_CACHE_HOME", dir.filePath("cache").toUtf8());
    const auto restore = qScopeGuard(
        [previous]()
        {
            if (previous.isNull())
            {
                qunsetenv("XDG_CACHE_HOME");
            }
            else
            {
                qputenv("XDG_CACHE_HOME", previous);
            }
        });
    FakeRustBackendClient client;
    ThumbnailPreparationPolicy policy(dir.filePath("state.json"), {dir.path()});
    ThumbnailPreparationController c(&client, nullptr, &policy, fastOptions());
    c.setEnabled(true);
    QTRY_COMPARE(client.utilityRequests().size(), 1);
    QCOMPARE(client.utilityRequests().first().arguments,
             QStringList({"256", dir.filePath("photo.png")}));
    c.setEnabled(false);
}
QTEST_GUILESS_MAIN(ThumbnailPreparationControllerTest)
#include "tst_thumbnail_preparation_controller.moc"
