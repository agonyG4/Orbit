#include "backend/fake_backend_client.h"
#include "backend/backend_protocol_bridge.h"
#include "controllers/preview_controller.h"
#include "controllers/thumbnail_preparation_controller.h"
#include "models/directory_model.h"
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QScopeGuard>
#include <QStorageInfo>
#include <QTemporaryDir>
#include <QtTest>
#include <algorithm>
#include <cstring>
#include <memory>
#ifdef Q_OS_LINUX
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <unistd.h>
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
    void filesystemScanMatchesQtIteratorAtVisitLimit();
    void filesystemScanMatchesQtForHiddenLinksAndUnreadableEntries();
    void filesystemScanMatchesQtForReadPermissions();
    void folderChecksMatchQt();
    void canonicalFoldersMatchQt();
    void filesystemScanMatchesQtForPreEpochTimestamps();
    void filesystemScanMatchesQtForMissingRoot();
    void resolvesDeviceFromPath();
    void storageProbeMatchesQt();
};

namespace
{
using namespace Astrea::Explorer::Native::Backend;

bool scanLocal(void *, ExplorerCoreString)
{
    return true;
}

uint8_t scanAutomatic(void *, ExplorerCoreString)
{
    return uint8_t(ThumbnailPreparationPolicy::Mode::Automatic);
}

bool scanNotCancelled(void *)
{
    return false;
}

struct Candidate
{
    QString path;
    int64_t modified;
};

QVector<Candidate> qtScanOracle(const QString &root, size_t offset)
{
    const ExplorerDirectoryKey rootKey{root.utf16(), size_t(root.size())};
    const ExplorerDirectoryKey prepared[] = {rootKey};
    const ExplorerDirectoryKey empty{};
    const std::unique_ptr<ExplorerThumbnailScan, decltype(&explorer_thumbnail_scan_free)> scan(
        explorer_thumbnail_scan_new(rootKey, empty, prepared, 1), &explorer_thumbnail_scan_free);
    QVector<Candidate> files;
    while (scan)
    {
        const auto next = explorer_thumbnail_scan_next(scan.get());
        if (next.len == 0)
            break;
        QString directory(qsizetype(next.len), Qt::Uninitialized);
        std::memcpy(directory.data(), next.data, next.len * sizeof(uint16_t));
        QDirIterator it(directory,
                        QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks);
        while (it.hasNext() && explorer_thumbnail_scan_visit(scan.get()))
        {
            it.next();
            const QFileInfo info = it.fileInfo();
            const QString path = info.absoluteFilePath();
            const bool supported = info.isFile() && info.isReadable()
                && explorer_thumbnail_supported(ProtocolBridge::bytes(
                       info.suffix().toLower().toUtf8()), false);
            const bool preparedFile = supported
                && explorer_thumbnail_scan_prepared(
                    scan.get(), {path.utf16(), size_t(path.size())}, scanAutomatic(nullptr, {}));
            const auto action = explorer_thumbnail_scan_entry(
                info.isDir(), info.isFile(), info.isReadable(), info.isSymLink(), supported,
                preparedFile);
            if (action == ExplorerThumbnailScanTraverseDirectory)
                explorer_thumbnail_scan_push(scan.get(), {path.utf16(), size_t(path.size())});
            else if (action == ExplorerThumbnailScanQueueFile)
                files.append({path, info.lastModified().toMSecsSinceEpoch()});
        }
    }

    QVector<ExplorerThumbnailCandidate> candidates;
    candidates.reserve(files.size());
    for (const auto &file : files)
        candidates.append({{file.path.utf16(), size_t(file.path.size())}, file.modified});
    QVector<size_t> indices(candidates.size());
    const auto window = explorer_thumbnail_window(
        candidates.constData(), size_t(candidates.size()), offset, indices.data());
    QVector<Candidate> result;
    result.reserve(qsizetype(window.count));
    for (size_t i = 0; i < window.count; ++i)
        result.append(files.at(qsizetype(indices.at(qsizetype(i)))));
    return result;
}

QVector<Candidate> rustScan(const QString &root, size_t offset)
{
    const auto encodedRoot = root.toUtf8();
    const QStringList prepared{root};
    const ProtocolBridge::Strings encodedPrepared(prepared);
    const std::unique_ptr<ExplorerScannedFiles, decltype(&explorer_thumbnail_scan_files_free)> scan(
        explorer_thumbnail_scan_files(ProtocolBridge::bytes(encodedRoot), {}, encodedPrepared.view(),
                                      offset, nullptr, scanLocal, scanAutomatic,
                                      scanNotCancelled),
        &explorer_thumbnail_scan_files_free);
    QVector<Candidate> result;
    if (!scan)
        return result;
    size_t next = 0;
    const auto count = explorer_thumbnail_scan_files_count(scan.get(), &next);
    result.reserve(qsizetype(count));
    for (size_t i = 0; i < count; ++i)
    {
        int64_t modified = 0;
        result.append({ProtocolBridge::string(
                           explorer_thumbnail_scan_files_item(scan.get(), i, &modified)),
                       modified});
    }
    return result;
}
} // namespace
static void touch(const QString &path)
{
    QFile f(path);
    QVERIFY(f.open(QIODevice::WriteOnly));
    f.write("fixture");
}

void ThumbnailPreparationControllerTest::folderChecksMatchQt()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString folder = dir.filePath(QStringLiteral("folder"));
    QVERIFY(QDir().mkdir(folder));
    const QString link = dir.filePath(QStringLiteral("folder-link"));
    QVERIFY(QFile::link(folder, link));
    const QString file = dir.filePath(QStringLiteral("file"));
    touch(file);
    QVERIFY(QDir().mkdir(dir.filePath(QStringLiteral("\uFFFD"))));
    QString unpaired = dir.path() + QLatin1Char('/');
    unpaired.append(QChar(0xd800));
    const QStringList paths {folder, folder + QLatin1Char('/'), link, link + QLatin1Char('/'),
                             file, dir.filePath(QStringLiteral("missing")), QStringLiteral("."),
                             QStringLiteral(":/missing"), unpaired};
    const auto storage = [](void *context, int32_t fact) {
        const auto &path = *static_cast<const QString *>(context);
        if (fact == ExplorerThumbnailFolderStorage) return true;
        if (!path.startsWith(QLatin1Char(':'))) return false;
        if (fact == ExplorerThumbnailFolderDirectory) return QFileInfo(path).isDir();
        if (fact == ExplorerThumbnailFolderSymlink) return QFileInfo(path).isSymLink();
        return QDir::isAbsolutePath(path);
    };
    for (const auto &path : paths) {
        const QFileInfo info(path);
        const bool directory = info.isDir() && !info.isSymLink();
        const ExplorerDirectoryKey key{path.utf16(), size_t(path.size())};
        QCOMPARE(explorer_thumbnail_folder_observation_eligible(true, key, const_cast<QString *>(&path), storage),
                 QDir::isAbsolutePath(path) && directory);
        QCOMPARE(explorer_thumbnail_folder_mode_request(ProtocolBridge::bytes(QByteArrayLiteral("always")), key,
                                                       const_cast<QString *>(&path), storage),
                 directory ? 1 : -1);
    }
}

void ThumbnailPreparationControllerTest::canonicalFoldersMatchQt()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString folder = dir.filePath(QStringLiteral("folder"));
    QVERIFY(QDir().mkdir(folder));
    const QString link = dir.filePath(QStringLiteral("link"));
    QVERIFY(QFile::link(folder, link));
    QVERIFY(QDir().mkdir(dir.filePath(QStringLiteral("\uFFFD"))));
    QString unpaired = dir.path() + QLatin1Char('/');
    unpaired.append(QChar(0xd800));
    QStringList paths {folder, folder + QStringLiteral("/../folder/."), link,
                       QDir::current().relativeFilePath(folder),
                       dir.filePath(QStringLiteral("missing")), QString(), unpaired};
#ifdef Q_OS_LINUX
    QByteArray rawTarget = QFile::encodeName(dir.path()) + "/invalid";
    rawTarget.append(char(0xff));
    const QByteArray rawLink = QFile::encodeName(dir.filePath(QStringLiteral("invalid-link")));
    QVERIFY(::mkdir(rawTarget.constData(), 0700) == 0);
    QVERIFY(::symlink(rawTarget.constData(), rawLink.constData()) == 0);
    const auto cleanup = qScopeGuard([&] { ::unlink(rawLink.constData()); ::rmdir(rawTarget.constData()); });
    paths.append(dir.filePath(QStringLiteral("invalid-link")));
#endif
    for (const auto &path : paths) {
        const std::unique_ptr<ExplorerBackendBuffer, decltype(&explorer_backend_buffer_free)> result(
            explorer_thumbnail_folder_canonical({path.utf16(), size_t(path.size())}),
            &explorer_backend_buffer_free);
        QVERIFY(result != nullptr);
        QCOMPARE(ProtocolBridge::string(explorer_backend_buffer_view(result.get())),
                 QFileInfo(path).canonicalFilePath());
    }
}

static ThumbnailPreparationOptions fastOptions()
{
    return {40, 30, 300, 30};
}

void ThumbnailPreparationControllerTest::storageProbeMatchesQt()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const auto procLink = dir.filePath(QStringLiteral("proc-link"));
    QVERIFY(QFile::link(QStringLiteral("/proc"), procLink));
    const auto file = dir.filePath(QStringLiteral("sample"));
    touch(file);
    const QStringList paths {dir.path(), QStringLiteral("/"), QStringLiteral("/proc"),
                             QStringLiteral("/dev"), dir.filePath(QStringLiteral("missing")),
                             procLink, file, dir.path() + QStringLiteral("/../")};
    for (const auto &path : paths) {
        const auto encoded = path.toUtf8();
        const QStorageInfo storage(path);
        const auto expected = explorer_thumbnail_storage_eligible(
            storage.isValid(), storage.isReady(), ProtocolBridge::bytes(storage.fileSystemType()),
            ProtocolBridge::bytes(encoded));
        const auto actual = explorer_thumbnail_storage_probe(ProtocolBridge::bytes(encoded));
        QVERIFY2(actual != 2, qPrintable(path));
        QCOMPARE(actual == 1, expected);
    }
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
void ThumbnailPreparationControllerTest::filesystemScanMatchesQtIteratorAtVisitLimit()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    constexpr int fileCount = 4097;
    for (int i = 0; i < fileCount; ++i)
    {
        const QString path = dir.filePath(QStringLiteral("%1.png").arg(i, 4, 10, QLatin1Char('0')));
        touch(path);
        QFile file(path);
        QVERIFY(file.open(QIODevice::ReadWrite));
        QVERIFY(file.setFileTime(QDateTime::fromMSecsSinceEpoch(1'700'000'000'000LL + i % 7),
                                 QFileDevice::FileModificationTime));
    }

    const auto expected = qtScanOracle(dir.path(), 0);
    const auto actual = rustScan(dir.path(), 0);
    QCOMPARE(actual.size(), expected.size());
    for (qsizetype i = 0; i < expected.size(); ++i)
    {
        QCOMPARE(actual.at(i).path, expected.at(i).path);
        QCOMPARE(actual.at(i).modified, expected.at(i).modified);
    }
}
void ThumbnailPreparationControllerTest::filesystemScanMatchesQtForHiddenLinksAndUnreadableEntries()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    touch(dir.filePath("visible.png"));
    touch(dir.filePath(".hidden.png"));
    touch(dir.filePath("unreadable.png"));
    QFile unreadable(dir.filePath("unreadable.png"));
    QVERIFY(unreadable.setPermissions(QFileDevice::WriteOwner));
    const auto restorePermissions = qScopeGuard(
        [&unreadable]() { unreadable.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner); });
    QVERIFY(QFile::link(dir.filePath("visible.png"), dir.filePath("alias.png")));
#ifdef Q_OS_LINUX
    QByteArray invalidUtf8 = QFile::encodeName(dir.path()) + "/invalid";
    invalidUtf8.append(char(0xff));
    invalidUtf8 += ".png";
    const int descriptor = ::open(invalidUtf8.constData(), O_CREAT | O_WRONLY | O_TRUNC, 0600);
    QVERIFY(descriptor >= 0);
    ::close(descriptor);
    const auto removeInvalidUtf8 = qScopeGuard(
        [&invalidUtf8]() { ::unlink(invalidUtf8.constData()); });
#endif

    const auto expected = qtScanOracle(dir.path(), 0);
    const auto actual = rustScan(dir.path(), 0);
    QCOMPARE(actual.size(), expected.size());
    for (qsizetype i = 0; i < expected.size(); ++i)
    {
        QCOMPARE(actual.at(i).path, expected.at(i).path);
        QCOMPARE(actual.at(i).modified, expected.at(i).modified);
    }
    QVERIFY(std::any_of(actual.cbegin(), actual.cend(), [&](const Candidate &candidate)
                        { return candidate.path == dir.filePath("visible.png"); }));
}

void ThumbnailPreparationControllerTest::filesystemScanMatchesQtForReadPermissions()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QList<QFileDevice::Permissions> permissions {
        QFileDevice::Permissions{}, QFileDevice::WriteOwner,
        QFileDevice::ReadOwner, QFileDevice::ReadGroup, QFileDevice::ReadOther};
    for (qsizetype i = 0; i < permissions.size(); ++i) {
        const auto path = dir.filePath(QStringLiteral("image-%1.png").arg(i));
        touch(path);
        QVERIFY(QFile::setPermissions(path, permissions[i]));
    }
    const auto expected = qtScanOracle(dir.path(), 0);
    const auto actual = rustScan(dir.path(), 0);
    QCOMPARE(actual.size(), expected.size());
    for (qsizetype i = 0; i < expected.size(); ++i) {
        QCOMPARE(actual.at(i).path, expected.at(i).path);
        QCOMPARE(actual.at(i).modified, expected.at(i).modified);
    }
}

void ThumbnailPreparationControllerTest::filesystemScanMatchesQtForPreEpochTimestamps()
{
#ifdef Q_OS_LINUX
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString first = dir.filePath("minus-one-ms.png");
    const QString second = dir.filePath("minus-one-second-one-ms.png");
    touch(first);
    touch(second);
    const auto setMtime = [](const QString &path, time_t seconds, long nanoseconds)
    {
        const QByteArray encoded = QFile::encodeName(path);
        const timespec times[2] = {{0, UTIME_OMIT}, {seconds, nanoseconds}};
        return ::utimensat(AT_FDCWD, encoded.constData(), times, 0) == 0;
    };
    QVERIFY(setMtime(first, -1, 999'000'000));
    QVERIFY(setMtime(second, -2, 999'000'000));

    const auto expected = qtScanOracle(dir.path(), 0);
    const auto actual = rustScan(dir.path(), 0);
    QCOMPARE(actual.size(), expected.size());
    for (qsizetype i = 0; i < expected.size(); ++i)
    {
        QCOMPARE(actual.at(i).path, expected.at(i).path);
        QCOMPARE(actual.at(i).modified, expected.at(i).modified);
    }
    QCOMPARE(actual.first().modified, int64_t(-1));
    QCOMPARE(actual.last().modified, int64_t(-1001));
#endif
}
void ThumbnailPreparationControllerTest::filesystemScanMatchesQtForMissingRoot()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString missing = dir.filePath("removed-root");
    QVERIFY(QDir().mkdir(missing));
    QVERIFY(QDir(missing).removeRecursively());
    QVERIFY(qtScanOracle(missing, 0).isEmpty());
    QVERIFY(rustScan(missing, 0).isEmpty());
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
