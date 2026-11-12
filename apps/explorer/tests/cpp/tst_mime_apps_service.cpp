#include <QFile>
#include <QDir>
#include <QTemporaryDir>
#include <memory>
#include <QLockFile>
#include <QtTest>

#include "services/mime_apps_service.h"

using Astrea::Explorer::Native::Services::MimeAppsService;
using Astrea::Explorer::Native::Services::XdgPaths;

namespace {

XdgPaths testPaths(const QTemporaryDir &fixture)
{
    XdgPaths paths = XdgPaths::fromEnvironment();
    paths.home = fixture.path();
    paths.configHome = QDir(fixture.path()).filePath(QStringLiteral("config"));
    paths.configDirs.clear();
    paths.dataHome = QDir(fixture.path()).filePath(QStringLiteral("data"));
    paths.dataDirs.clear();
    QDir().mkpath(QDir(paths.dataHome).filePath(QStringLiteral("applications")));
    return paths;
}

void writeDesktop(const XdgPaths &paths, const QString &id)
{
    const QString applications = QDir(paths.dataHome).filePath(QStringLiteral("applications"));
    QDir().mkpath(applications);
    QFile file(QDir(applications).filePath(id));
    QVERIFY(file.open(QIODevice::WriteOnly));
    QVERIFY(file.write(QByteArrayLiteral(
        "[Desktop Entry]\nType=Application\nName=Test\nExec=test\n")) > 0);
}

void writeDesktopAt(const QString &applications, const QString &id)
{
    QDir().mkpath(applications);
    QFile file(QDir(applications).filePath(id));
    QVERIFY(file.open(QIODevice::WriteOnly));
    QVERIFY(file.write(QByteArrayLiteral(
        "[Desktop Entry]\nType=Application\nName=Test\nExec=test\n")) > 0);
}

} // namespace

class MimeAppsServiceTest final : public QObject
{
    Q_OBJECT

private slots:
    void readsLiteralMimeKeysAndLists();
    void updatesDefaultAndAssociationsAtomically();
    void preservesUnrelatedAndMalformedContent();
    void preservesQtDecodedContentsWhenUpdating();
    void emptyFileRoundTripsThroughFreshService();
    void resolvesDesktopSpecificXdgFilesWithUserPrecedenceAndFallback();
    void resolvesAllCurrentDesktopComponentsAndBaseMimeTypes();
    void respectsExistingWriterLockAndPreservesLockedContents();
    void rejectsInvalidSelectionWithoutCreatingPreferences();
    void preservesNativeQtXdgPathJoining();
    void matchesQtTrimmedExplicitPathSelection();
    void preservesCopyableServiceApi();
    void refreshesImportedCatalogAcrossFallbackTransitions();
};

void MimeAppsServiceTest::refreshesImportedCatalogAcrossFallbackTransitions()
{
    QTemporaryDir fixture;
    QVERIFY(fixture.isValid());
    XdgPaths paths = testPaths(fixture);
    const QString duplicateRoot = fixture.filePath(QStringLiteral("duplicate/applications"));
    paths.dataDirs = {fixture.filePath(QStringLiteral("duplicate"))};

    const QString originalPath = QDir(paths.dataHome).filePath(
        QStringLiteral("applications/org.example.Editor.desktop"));
    QFile original(originalPath);
    QVERIFY(original.open(QIODevice::WriteOnly));
    QVERIFY(original.write(QByteArrayLiteral(
        "[Desktop Entry]\nType=Application\nName=Primary\nExec=editor\n"
        "MimeType=text/plain;\n")) > 0);
    original.close();
    const QString duplicatePath = QDir(duplicateRoot).filePath(
        QStringLiteral("org.example.Editor.desktop"));
    QVERIFY(QDir().mkpath(duplicateRoot));
    QFile duplicate(duplicatePath);
    QVERIFY(duplicate.open(QIODevice::WriteOnly));
    QVERIFY(duplicate.write(QByteArrayLiteral(
        "[Desktop Entry]\nType=Application\nName=Duplicate\nExec=other\n"
        "MimeType=text/plain;\n")) > 0);
    duplicate.close();
    QFile reader(QDir(duplicateRoot).filePath(QStringLiteral("org.example.Reader.desktop")));
    QVERIFY(reader.open(QIODevice::WriteOnly));
    QVERIFY(reader.write(QByteArrayLiteral(
        "[Desktop Entry]\nType=Application\nName=Reader\nExec=reader\n"
        "MimeType=text/plain;\n")) > 0);
    reader.close();

    MimeAppsService service({}, 0, paths);
    const QStringList fallback = service.associationsForMime(QStringLiteral("text/plain"));
    QCOMPARE(fallback, QStringList({QStringLiteral("org.example.Editor.desktop"),
                                    QStringLiteral("org.example.Reader.desktop")}));

    auto catalog = std::make_unique<Astrea::Explorer::Native::Services::DesktopApplicationCatalog>(paths);
    QSignalSpy ready(catalog.get(), &Astrea::Explorer::Native::Services::DesktopApplicationCatalog::catalogReady);
    catalog->discover();
    QVERIFY(ready.wait(5000));
    service.setCatalog(catalog.get());
    QCOMPARE(service.associationsForMime(QStringLiteral("text/plain")), fallback);

    service.setCatalog(nullptr);
    QCOMPARE(service.associationsForMime(QStringLiteral("text/plain")), fallback);
    service.setCatalog(catalog.get());
    QCOMPARE(service.associationsForMime(QStringLiteral("text/plain")), fallback);
    catalog.reset();
    QCOMPARE(service.associationsForMime(QStringLiteral("text/plain")), fallback);
}

void MimeAppsServiceTest::matchesQtTrimmedExplicitPathSelection()
{
    QTemporaryDir fixture;
    QVERIFY(fixture.isValid());
    const auto paths = testPaths(fixture);
    writeDesktop(paths, QStringLiteral("editor.desktop"));
    const QString expectedFallback = QDir(paths.configHome).filePath(QStringLiteral("mimeapps.list"));

    // QString::trimmed() treats Unicode whitespace as empty, so Rust's UTF-8
    // path handling must not accidentally make this an explicit override.
    const MimeAppsService unicodeBlank(QString(QChar(0x2003)), 0, paths);
    QCOMPARE(unicodeBlank.filePath(), expectedFallback);

    // A nonblank explicit value is also the sole query path.
    const QString explicitPath = fixture.filePath(QStringLiteral("explicit-mimeapps.list"));
    QFile file(explicitPath);
    QVERIFY(file.open(QIODevice::WriteOnly));
    QVERIFY(file.write(QByteArrayLiteral("[Added Associations]\ntext/plain=editor.desktop;\n")) > 0);
    file.close();
    const MimeAppsService explicitService(explicitPath, 0, paths);
    QCOMPARE(explicitService.filePath(), explicitPath);
    QCOMPARE(explicitService.associationsForMime(QStringLiteral("text/plain")),
             QStringList({QStringLiteral("editor.desktop")}));
}

void MimeAppsServiceTest::preservesCopyableServiceApi()
{
    XdgPaths paths;
    paths.configHome = QStringLiteral("/tmp/mime-copy-test");
    MimeAppsService original({}, 0, paths);
    MimeAppsService copied(original);
    MimeAppsService assigned;
    assigned = copied;
    QCOMPARE(copied.filePath(), original.filePath());
    QCOMPARE(assigned.filePath(), original.filePath());
}

void MimeAppsServiceTest::preservesQtDecodedContentsWhenUpdating()
{
    QTemporaryDir fixture;
    const auto paths = testPaths(fixture);
    writeDesktop(paths, QStringLiteral("editor.desktop"));
    const QString path = fixture.filePath(QStringLiteral("mimeapps.list"));
    const QByteArray raw = QByteArray::fromHex("efbbbf") + QByteArray("# invalid ")
        + QByteArray::fromHex("ff") + QByteArray("\n[Unrelated]\nvalue=keep\n");
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    QCOMPARE(file.write(raw), qint64(raw.size()));
    file.close();
    MimeAppsService service(path, 0, paths);
    QVERIFY(service.setDefault(QStringLiteral("text/plain"), QStringLiteral("editor.desktop")));
    QVERIFY(file.open(QIODevice::ReadOnly));
    QVERIFY(file.readAll().startsWith(QString::fromUtf8(raw).toUtf8()));
}

void MimeAppsServiceTest::preservesNativeQtXdgPathJoining()
{
    const QStringList bases {QString(),QStringLiteral("."),QStringLiteral("./config/../settings"),
        QStringLiteral("/cfg/a/../b//"),QStringLiteral("/a/../../b"),QStringLiteral("//host/path/")};
    for (const auto &base:bases) {
        XdgPaths paths;
        paths.configHome=base;
        QStringList expected;
        if (!base.trimmed().isEmpty()) expected.append(QDir(base).filePath(QStringLiteral("mimeapps.list")));
        expected.append(QDir(QDir(paths.dataHome).filePath(QStringLiteral("applications"))).filePath(QStringLiteral("mimeapps.list")));
        QCOMPARE(paths.mimeAppsSearchPaths(),expected);
        QCOMPARE(paths.applicationRoots(),QStringList({QStringLiteral("applications")}));
    }
    QProcessEnvironment environment;
    environment.insert(QStringLiteral("HOME"),QStringLiteral("/home/test//"));
    const auto paths=XdgPaths::fromEnvironment(environment);
    QCOMPARE(paths.configHome,QDir(paths.home).filePath(QStringLiteral(".config")));
}

void MimeAppsServiceTest::respectsExistingWriterLockAndPreservesLockedContents()
{
    QTemporaryDir fixture;
    const auto paths = testPaths(fixture);
    writeDesktop(paths,QStringLiteral("editor.desktop"));
    const QString path = fixture.filePath(QStringLiteral("mimeapps.list"));
    QLockFile writer(path + QStringLiteral(".lock"));
    QVERIFY(writer.tryLock(0));
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    const QByteArray contents("# external writer\n[Unrelated]\nvalue=keep\n");
    file.write(contents);
    file.close();
    MimeAppsService service(path,0,paths);
    QVERIFY(!service.setDefault(QStringLiteral("text/plain"),QStringLiteral("editor.desktop")));
    QVERIFY(file.open(QIODevice::ReadOnly));
    QCOMPARE(file.readAll(),contents);
    file.close();
    writer.unlock();
    QVERIFY(service.setDefault(QStringLiteral("text/plain"),QStringLiteral("editor.desktop")));
    QVERIFY(file.open(QIODevice::ReadOnly));
    QVERIFY(file.readAll().startsWith(contents));
    QCOMPARE(service.defaultsForMime(QStringLiteral("text/plain")),QStringList({QStringLiteral("editor.desktop")}));
}

void MimeAppsServiceTest::rejectsInvalidSelectionWithoutCreatingPreferences()
{
    QTemporaryDir fixture;
    const auto paths = testPaths(fixture);
    const QString path = fixture.filePath(QStringLiteral("nested/mimeapps.list"));
    MimeAppsService service(path,0,paths);
    QVERIFY(!service.setDefault(QStringLiteral("text/plain"),QStringLiteral("missing.desktop")));
    QVERIFY(!QFile::exists(path));
    QVERIFY(!QFile::exists(path + QStringLiteral(".lock")));
}

void MimeAppsServiceTest::readsLiteralMimeKeysAndLists()
{
    QTemporaryDir fixture;
    QVERIFY(fixture.isValid());
    const XdgPaths paths = testPaths(fixture);
    writeDesktop(paths, QStringLiteral("org.example.Editor.desktop"));
    writeDesktop(paths, QStringLiteral("org.example.Fallback.desktop"));
    writeDesktop(paths, QStringLiteral("org.example.Pdf.desktop"));
    const QString path = fixture.filePath(QStringLiteral("mimeapps.list"));
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    QVERIFY(file.write(QByteArrayLiteral(
        "[Default Applications]\n"
        "text/plain=org.example.Editor.desktop;org.example.Fallback.desktop;\n"
        "application/pdf=org.example.Pdf.desktop;\n"
        "\n"
        "[Added Associations]\n"
        "text/plain=org.example.Editor.desktop;\n")) > 0);
    file.close();

    MimeAppsService service(path, 5000, paths);
    QCOMPARE(
        service.defaultsForMime(QStringLiteral("text/plain")),
        QStringList({QStringLiteral("org.example.Editor.desktop"),
                     QStringLiteral("org.example.Fallback.desktop")}));
    QCOMPARE(
        service.defaultsForMime(QStringLiteral("application/pdf")),
        QStringList({QStringLiteral("org.example.Pdf.desktop")}));
    QCOMPARE(
        service.associationsForMime(QStringLiteral("text/plain")),
        QStringList({QStringLiteral("org.example.Editor.desktop"),
                     QStringLiteral("org.example.Fallback.desktop")}));
}

void MimeAppsServiceTest::updatesDefaultAndAssociationsAtomically()
{
    QTemporaryDir fixture;
    QVERIFY(fixture.isValid());
    const XdgPaths paths = testPaths(fixture);
    writeDesktop(paths, QStringLiteral("org.example.Editor.desktop"));
    writeDesktop(paths, QStringLiteral("org.example.Fallback.desktop"));
    writeDesktop(paths, QStringLiteral("org.example.Old.desktop"));
    const QString path = fixture.filePath(QStringLiteral("mimeapps.list"));
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    QVERIFY(file.write(QByteArrayLiteral(
        "[Default Applications]\n"
        "text/plain=org.example.Fallback.desktop;org.example.Old.desktop;\n"
        "\n"
        "[Added Associations]\n"
        "text/plain=org.example.Old.desktop;\n")) > 0);
    file.close();

    MimeAppsService service(path, 5000, paths);
    QVERIFY(service.setDefault(
        QStringLiteral("text/plain"),
        QStringLiteral("org.example.Editor")));

    QCOMPARE(
        service.defaultsForMime(QStringLiteral("text/plain")),
        QStringList({QStringLiteral("org.example.Editor.desktop"),
                     QStringLiteral("org.example.Fallback.desktop"),
                     QStringLiteral("org.example.Old.desktop")}));
    const QStringList associations = service.associationsForMime(QStringLiteral("text/plain"));
    QVERIFY(associations.contains(QStringLiteral("org.example.Editor.desktop")));
    QVERIFY(associations.contains(QStringLiteral("org.example.Old.desktop")));
    QVERIFY(!associations.contains(QStringLiteral("org.example.Editor")));

    MimeAppsService fresh(path, 5000, paths);
    QCOMPARE(fresh.defaultsForMime(QStringLiteral("text/plain")).constFirst(),
             QStringLiteral("org.example.Editor.desktop"));
}

void MimeAppsServiceTest::preservesUnrelatedAndMalformedContent()
{
    QTemporaryDir fixture;
    QVERIFY(fixture.isValid());
    const XdgPaths paths = testPaths(fixture);
    writeDesktop(paths, QStringLiteral("org.example.Pdf.desktop"));
    const QString path = fixture.filePath(QStringLiteral("mimeapps.list"));
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    QVERIFY(file.write(QByteArrayLiteral(
        "# keep this comment\n"
        "malformed line\n"
        "[Default Applications]\n"
        "text/plain=org.example.Old.desktop;;\n"
        "not-an-assignment\n"
        "[Unrelated]\n"
        "answer=42\n")) > 0);
    file.close();

    MimeAppsService service(path, 5000, paths);
    QVERIFY(service.setDefault(
        QStringLiteral("application/pdf"),
        QStringLiteral("org.example.Pdf.desktop")));

    QVERIFY(file.open(QIODevice::ReadOnly));
    const QString contents = QString::fromUtf8(file.readAll());
    QVERIFY(contents.contains(QStringLiteral("# keep this comment")));
    QVERIFY(contents.contains(QStringLiteral("malformed line")));
    QVERIFY(contents.contains(QStringLiteral("[Unrelated]")));
    QVERIFY(contents.contains(QStringLiteral("answer=42")));
    QCOMPARE(
        service.defaultsForMime(QStringLiteral("application/pdf")),
        QStringList({QStringLiteral("org.example.Pdf.desktop")}));
}

void MimeAppsServiceTest::emptyFileRoundTripsThroughFreshService()
{
    QTemporaryDir fixture;
    QVERIFY(fixture.isValid());
    const XdgPaths paths = testPaths(fixture);
    writeDesktop(paths, QStringLiteral("org.example.Editor.desktop"));
    const QString path = fixture.filePath(QStringLiteral("mimeapps.list"));
    MimeAppsService service(path, 5000, paths);
    QVERIFY(service.setDefault(
        QStringLiteral("text/plain"),
        QStringLiteral("org.example.Editor.desktop")));

    MimeAppsService fresh(path, 5000, paths);
    QCOMPARE(
        fresh.defaultsForMime(QStringLiteral("text/plain")),
        QStringList({QStringLiteral("org.example.Editor.desktop")}));
    QVERIFY(fresh.associationsForMime(QStringLiteral("text/plain"))
                .contains(QStringLiteral("org.example.Editor.desktop")));
}

void MimeAppsServiceTest::resolvesDesktopSpecificXdgFilesWithUserPrecedenceAndFallback()
{
    QTemporaryDir fixture;
    QVERIFY(fixture.isValid());
    XdgPaths paths = testPaths(fixture);
    paths.currentDesktop = QStringLiteral("AstreaTest");
    const QString systemConfig = fixture.filePath(QStringLiteral("system-config"));
    const QString systemApplications = fixture.filePath(QStringLiteral("system-data/applications"));
    paths.configDirs = {systemConfig};
    paths.dataDirs = {fixture.filePath(QStringLiteral("system-data"))};
    writeDesktop(paths, QStringLiteral("org.user.Editor.desktop"));
    writeDesktopAt(systemApplications, QStringLiteral("org.system.Viewer.desktop"));

    QVERIFY(QDir().mkpath(systemConfig));
    QFile systemMime(QDir(systemConfig).filePath(QStringLiteral("mimeapps.list")));
    QVERIFY(systemMime.open(QIODevice::WriteOnly));
    QVERIFY(systemMime.write(QByteArrayLiteral(
        "[Default Applications]\n"
        "text/plain=org.system.Viewer.desktop;\n"
        "[Added Associations]\n"
        "text/plain=org.system.Viewer.desktop;\n")) > 0);
    systemMime.close();

    QVERIFY(QDir().mkpath(paths.configHome));
    QFile userMime(QDir(paths.configHome).filePath(QStringLiteral("astreatest-mimeapps.list")));
    QVERIFY(userMime.open(QIODevice::WriteOnly));
    QVERIFY(userMime.write(QByteArrayLiteral(
        "[Default Applications]\n"
        "text/plain=org.invalid.Missing.desktop;\n"
        "[Added Associations]\n"
        "text/plain=org.user.Editor.desktop;\n"
        "[Removed Associations]\n"
        "text/plain=org.system.Viewer.desktop;\n")) > 0);
    userMime.close();

    MimeAppsService service({}, 5000, paths);
    QCOMPARE(
        service.defaultsForMime(QStringLiteral("text/plain")),
        QStringList({QStringLiteral("org.user.Editor.desktop")}));
    QCOMPARE(
        service.associationsForMime(QStringLiteral("text/plain")),
        QStringList({QStringLiteral("org.user.Editor.desktop")}));
    QCOMPARE(
        service.filePath(),
        QDir(paths.configHome).filePath(QStringLiteral("mimeapps.list")));
}

void MimeAppsServiceTest::resolvesAllCurrentDesktopComponentsAndBaseMimeTypes()
{
    QTemporaryDir fixture;
    QVERIFY(fixture.isValid());
    XdgPaths paths = testPaths(fixture);
    paths.currentDesktop = QStringLiteral("GNOME:Astrea:GNOME");
    writeDesktop(paths, QStringLiteral("org.example.Base.desktop"));
    const QString basePath = QDir(paths.dataHome).filePath(
        QStringLiteral("applications/org.example.Base.desktop"));
    QFile base(basePath);
    QVERIFY(base.open(QIODevice::WriteOnly));
    QVERIFY(base.write(QByteArrayLiteral(
        "[Desktop Entry]\nType=Application\nName=Base\nExec=base\nMimeType=text/plain;\n")) > 0);
    base.close();

    QVERIFY(QDir().mkpath(paths.configHome));
    QFile astrea(QDir(paths.configHome).filePath(QStringLiteral("astrea-mimeapps.list")));
    QVERIFY(astrea.open(QIODevice::WriteOnly));
    QVERIFY(astrea.write(QByteArrayLiteral(
        "[Added Associations]\ntext/plain=org.example.Base.desktop;\n")) > 0);
    astrea.close();

    const QStringList names = paths.desktopNames();
    QCOMPARE(names, QStringList({QStringLiteral("gnome"), QStringLiteral("astrea")}));
    const QStringList search = paths.mimeAppsSearchPaths();
    QVERIFY(search.indexOf(QDir(paths.configHome).filePath(QStringLiteral("gnome-mimeapps.list")))
            < search.indexOf(QDir(paths.configHome).filePath(QStringLiteral("astrea-mimeapps.list"))));

    MimeAppsService service({}, 5000, paths);
    QCOMPARE(service.associationsForMime(QStringLiteral("text/plain")),
             QStringList({QStringLiteral("org.example.Base.desktop")}));
}

QTEST_GUILESS_MAIN(MimeAppsServiceTest)

#include "tst_mime_apps_service.moc"
