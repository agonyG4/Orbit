#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QSettings>
#include <QScopeGuard>
#include <QtTest>

#include "controllers/open_with_controller.h"
#include "services/desktop_core_bridge.h"

using namespace Astrea::Explorer::Native::Backend;
namespace Services = Astrea::Explorer::Native::Services;

class OpenWithControllerTest final : public QObject
{
    Q_OBJECT

private slots:
    void exposesTypedApplicationCatalogAndSelection();
    void catalogReadinessSurvivesApplicationsBeforeAndAfterDiscovery();
    void desktopCatalogDiscoveryIsGatedAndPublishesOnce();
    void coreCatalogHandleOutlivesService();
    void reentrantDiscoveryKeepsNewestListAndDefault();
    void resolvesDesktopEntryForRecentHistory();
    void resolvesManyDesktopEntriesThroughOneIndexedCatalog();
    void explicitDesktopFilePathTakesPrecedenceOverCatalogId();
    void desktopEntryFilePlanMatchesQt();
    void resolvesNormalizedCatalogIdsThroughRustPolicy();
    void derivesNestedIdsAndPreservesXdgPrecedence();
    void matchesQtDesktopEntryValueSemantics_data();
    void matchesQtDesktopEntryValueSemantics();
    void excludesHiddenAndDirectorySymlinksButKeepsFileSymlinks();
    void keepsSnapshotLookupKeysSeparateFromApplicationIds();
    void keepsIdentityForUnreadableDesktopFiles();
    void mimeCandidatesWalkAliasesAndAncestors();
};

void OpenWithControllerTest::mimeCandidatesWalkAliasesAndAncestors()
{
    // Files with a specific type must still offer apps registered for the broad one.
    const QStringList markdown = OpenWithController::mimeCandidates(QStringLiteral("/tmp/notes.md"));
    QVERIFY2(markdown.contains(QStringLiteral("text/plain")), qPrintable(markdown.join(QLatin1Char(' '))));
    QVERIFY(markdown.indexOf(QStringLiteral("text/plain")) > 0);
    QCOMPARE(markdown.count(QStringLiteral("text/plain")), 1);
    const QStringList exe = OpenWithController::mimeCandidates(QStringLiteral("/tmp/game.exe"));
    QVERIFY2(exe.size() > 1, qPrintable(exe.join(QLatin1Char(' '))));
}

void OpenWithControllerTest::desktopEntryFilePlanMatchesQt()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString fileName = directory.filePath(QStringLiteral("app.desktop"));
    QFile file(fileName);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.close();
    const auto link = directory.filePath(QStringLiteral("link.desktop"));
    QVERIFY(QFile::link(fileName, link));
    QFile replacement(directory.filePath(QStringLiteral("\uFFFD")));
    QVERIFY(replacement.open(QIODevice::WriteOnly));
    replacement.close();
    QString unpaired = directory.path() + QLatin1Char('/');
    unpaired.append(QChar(0xd800));
    const QStringList paths {fileName, link, directory.path(), directory.filePath(QStringLiteral("missing")),
                             QDir::current().relativeFilePath(fileName), QStringLiteral(":/missing"),
                             unpaired};
    for (const auto &path : paths) {
        const auto expected = QFileInfo(path).isFile()
            ? EXPLORER_OPEN_WITH_EXPLICIT_FILE : EXPLORER_OPEN_WITH_CATALOG_KEY;
        QCOMPARE(explorer_open_with_entry_lookup_plan({path.utf16(), size_t(path.size())},
                                                     path.startsWith(QLatin1Char(':')) && QFileInfo(path).isFile(), true),
                 int32_t(expected));
    }
}

void OpenWithControllerTest::desktopCatalogDiscoveryIsGatedAndPublishesOnce()
{
    QTemporaryDir fixture;
    QVERIFY(fixture.isValid());
    Services::XdgPaths paths;
    paths.dataHome = fixture.path();
    const QString root = QDir(fixture.path()).filePath(QStringLiteral("applications"));
    QVERIFY(QDir().mkpath(root));
    QFile file(QDir(root).filePath(QStringLiteral("sample.desktop")));
    QVERIFY(file.open(QIODevice::WriteOnly));
    QVERIFY(file.write("[Desktop Entry]\nType=Application\nName=Sample\nExec=sample\n") > 0);
    file.close();

    Services::DesktopApplicationCatalog catalog(paths);
    QSignalSpy ready(&catalog, &Services::DesktopApplicationCatalog::catalogReady);
    catalog.discover();
    catalog.discover();
    QTRY_COMPARE(ready.size(), 1);
    QVERIFY(catalog.ready());
    QVERIFY(catalog.snapshot().contains(QStringLiteral("sample.desktop")));
    const auto coreCatalog = catalog.coreCatalog();
    QVERIFY(coreCatalog);
    const auto coreEntries = explorer_desktop_catalog_view(coreCatalog.get());
    QCOMPARE(coreEntries.len, size_t(catalog.snapshot().size()));
    QCOMPARE(catalog.snapshot().value(QStringLiteral("sample.desktop")).name,
             QStringLiteral("Sample"));
    catalog.discover();
    QCoreApplication::processEvents();
    QCOMPARE(ready.size(), 1);
    QCOMPARE(catalog.coreCatalog().get(), coreCatalog.get());
}

void OpenWithControllerTest::coreCatalogHandleOutlivesService()
{
    QTemporaryDir fixture;
    QVERIFY(fixture.isValid());
    Services::XdgPaths paths;
    paths.dataHome = fixture.path();
    const QString root = QDir(fixture.path()).filePath(QStringLiteral("applications"));
    QVERIFY(QDir().mkpath(root));
    QFile file(QDir(root).filePath(QStringLiteral("retained.desktop")));
    QVERIFY(file.open(QIODevice::WriteOnly));
    QVERIFY(file.write("[Desktop Entry]\nType=Application\nName=Retained\nExec=retained\n") > 0);
    file.close();

    std::shared_ptr<const ExplorerDesktopCatalog> retained;
    {
        Services::DesktopApplicationCatalog catalog(paths);
        QSignalSpy ready(&catalog, &Services::DesktopApplicationCatalog::catalogReady);
        catalog.discover();
        QVERIFY(ready.wait(5000));
        retained = catalog.coreCatalog();
    }

    QVERIFY(retained);
    const auto entries = explorer_desktop_catalog_view(retained.get());
    QCOMPARE(entries.len, size_t(1));
    QCOMPARE(Services::CoreBridge::application(entries.items[0]).name, QStringLiteral("Retained"));
}

void OpenWithControllerTest::keepsIdentityForUnreadableDesktopFiles()
{
    QTemporaryDir directory;
    const QString path = directory.filePath(QStringLiteral("unreadable.desktop"));
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write("[Desktop Entry]\nName=Unreadable\nType=Application\nExec=fixture\n");
    file.close();
    const auto restore = qScopeGuard([path] { QFile::setPermissions(path,QFileDevice::ReadOwner|QFileDevice::WriteOwner); });
    QVERIFY(QFile::setPermissions(path,{}));
    if (file.open(QIODevice::ReadOnly)) QSKIP("Process can read mode-000 files; cannot exercise unreadable input");
    const auto app = Services::DesktopApplicationCatalog::readDesktopEntry(path,{directory.path()});
    QCOMPARE(app.desktopFile,QFileInfo(path).absoluteFilePath());
    QCOMPARE(app.id,QStringLiteral("unreadable.desktop"));
    QCOMPARE(app.name,app.id);
    QVERIFY(!app.usable());
    const auto resolved = Services::DesktopApplicationCatalog::resolve(path,{});
    QCOMPARE(resolved.desktopFile,app.desktopFile);
}

void OpenWithControllerTest::keepsSnapshotLookupKeysSeparateFromApplicationIds()
{
    Services::DesktopApplication application;
    application.id = QStringLiteral("original.desktop");
    application.name = QStringLiteral("Original");
    application.desktopFile = QStringLiteral("/missing-fixture.desktop");
    application.type = QStringLiteral("Application");
    application.exec = QStringLiteral("fixture");
    Services::DesktopApplicationCatalog::Snapshot snapshot;
    snapshot.insert(QStringLiteral("alias.desktop"),application);
    const auto resolved = Services::DesktopApplicationCatalog::resolve(QStringLiteral("alias"),snapshot);
    QCOMPARE(resolved.id,application.id);
    QCOMPARE(resolved.name,application.name);
    QCOMPARE(resolved.desktopFile,application.desktopFile);
}

void OpenWithControllerTest::matchesQtDesktopEntryValueSemantics_data()
{
    QTest::addColumn<QByteArray>("value");
    const QList<QByteArray> cases {"simple", "a,b", "\"a,b\"", "a\\sb", "a\\nb", "a\\tb",
        "a\\\\b", "a\\qb", "a\\x41b", "a;b;", "a#b", "false", "FALSE", "0", "00", "yes",
        "@ByteArray(hello)", "@Invalid()", "@@hello", "\"a\" \"b\"", "\"a\"b", "\\a\\b\\f\\r\\v",
        "one\\\n  two", "", "Espa\xc3\xa7o", "a\\\"b", "\"  spaced  \""};
    for (int index=0; index<cases.size(); ++index) QTest::newRow(qPrintable(QString::number(index))) << cases[index];
}

void OpenWithControllerTest::matchesQtDesktopEntryValueSemantics()
{
    QFETCH(QByteArray, value);
    QTemporaryDir directory;
    const QString path = directory.filePath(QStringLiteral("example.desktop"));
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write(QByteArray::fromHex("efbbbf") + "[Desktop Entry]\r\nType=Application\r\nName=" + value
        + "\r\nExec=" + value + "\r\nIcon=" + value + "\r\nMimeType=" + value
        + "\r\nHidden=" + value + "\r\nNoDisplay=" + value + "\r\n");
    file.close();
    QSettings oracle(path, QSettings::IniFormat);
    oracle.beginGroup(QStringLiteral("Desktop Entry"));
    const auto actual = Services::DesktopApplicationCatalog::readDesktopEntry(path, {directory.path()});
    const QString name = oracle.value(QStringLiteral("Name")).toString();
    QCOMPARE(actual.id, QStringLiteral("example.desktop"));
    QCOMPARE(actual.name, name.isEmpty() ? actual.id : name);
    QCOMPARE(actual.exec, oracle.value(QStringLiteral("Exec")).toString());
    QCOMPARE(actual.icon, oracle.value(QStringLiteral("Icon")).toString());
    // QSettings treats ';' as a comment; the desktop-entry spec makes it a list separator.
    const QString mimeValue = value.contains(';')
        ? QString::fromUtf8(value) : oracle.value(QStringLiteral("MimeType")).toString();
    QCOMPARE(actual.mimeTypes, mimeValue.split(QLatin1Char(';'),Qt::SkipEmptyParts));
    QCOMPARE(actual.hidden, oracle.value(QStringLiteral("Hidden"),false).toBool());
    QCOMPARE(actual.noDisplay, oracle.value(QStringLiteral("NoDisplay"),false).toBool());
    QCOMPARE(actual.usable(), !actual.hidden && !actual.exec.trimmed().isEmpty());
}

void OpenWithControllerTest::excludesHiddenAndDirectorySymlinksButKeepsFileSymlinks()
{
    QTemporaryDir directory;
    const QString root = directory.filePath(QStringLiteral("apps"));
    const QString external = directory.filePath(QStringLiteral("external"));
    QVERIFY(QDir().mkpath(root + QStringLiteral("/.hidden")));
    QVERIFY(QDir().mkpath(external));
    const auto write = [](const QString &path) {
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("[Desktop Entry]\nType=Application\nName=Fixture\nExec=fixture\n");
    };
    write(root + QStringLiteral("/.hidden/ignored.desktop"));
    write(root + QStringLiteral("/.ignored.desktop"));
    const QString target = external + QStringLiteral("/target.desktop");
    write(target);
    QVERIFY(QFile::link(external,root + QStringLiteral("/directory-link")));
    QVERIFY(QFile::link(target,root + QStringLiteral("/visible.desktop")));
    const auto catalog = Services::DesktopApplicationCatalog::build({}, {root});
    QCOMPARE(catalog.size(),1);
    QVERIFY(catalog.contains(QStringLiteral("visible.desktop")));
}

void OpenWithControllerTest::exposesTypedApplicationCatalogAndSelection()
{
    OpenWithController controller;
    const QVector<OpenWithApplication> applications {
        {QStringLiteral("org.example.Editor"), QStringLiteral("Editor"),
         QStringLiteral("accessories-text-editor"), QStringLiteral("/tmp/editor.desktop"), true},
        {QStringLiteral("org.example.Viewer"), QStringLiteral("Viewer"),
         QStringLiteral("image-viewer"), QStringLiteral("/tmp/viewer.desktop"), false},
    };
    controller.setApplications(applications);

    QCOMPARE(controller.applications().size(), 2);
    QCOMPARE(controller.selectedApplicationId(), QStringLiteral("org.example.Editor"));
    controller.selectApplication(QStringLiteral("org.example.Viewer"));
    QCOMPARE(controller.selectedApplicationId(), QStringLiteral("org.example.Viewer"));
    QCOMPARE(controller.selectedApplication().name, QStringLiteral("Viewer"));
}

void OpenWithControllerTest::catalogReadinessSurvivesApplicationsBeforeAndAfterDiscovery()
{
    QTemporaryDir fixture;
    QVERIFY(fixture.isValid());
    Services::XdgPaths paths;
    paths.dataHome = fixture.path();
    const QString root = QDir(fixture.path()).filePath(QStringLiteral("applications"));
    QVERIFY(QDir().mkpath(root));
    QFile file(QDir(root).filePath(QStringLiteral("foo-bar.desktop")));
    QVERIFY(file.open(QIODevice::WriteOnly));
    QVERIFY(file.write("[Desktop Entry]\nType=Application\nName=Catalog Foo\nExec=foo\n") > 0);
    file.close();

    Services::DesktopApplicationCatalog catalog(paths);
    Services::MimeAppsService mimeApps(fixture.filePath(QStringLiteral("mimeapps.list")), 5000, paths);
    OpenWithController controller;
    controller.setCatalog(&catalog);
    controller.setMimeAppsService(&mimeApps);
    controller.setApplications({{
        QStringLiteral("manual.desktop"), QStringLiteral("Manual"), {}, QStringLiteral("/manual.desktop")
    }});
    QCOMPARE(controller.applicationForId(QStringLiteral("manual")).name, QStringLiteral("Manual"));

    controller.discover(fixture.filePath(QStringLiteral("image.png")));
    QTRY_VERIFY(!controller.busy());
    QCOMPARE(controller.applicationForId(QStringLiteral("foo/bar")).name, QStringLiteral("Catalog Foo"));
    const auto retainedCatalog = catalog.coreCatalog();
    QVERIFY(retainedCatalog);
    for (const QString &id : {QStringLiteral("foo/bar"), file.fileName(), QStringLiteral("missing")}) {
        const auto fromSnapshot = Services::DesktopApplicationCatalog::resolve(id, catalog.snapshot());
        const auto fromCore = Services::DesktopApplicationCatalog::resolveCore(id, retainedCatalog.get());
        QCOMPARE(fromCore.id, fromSnapshot.id);
        QCOMPARE(fromCore.name, fromSnapshot.name);
        QCOMPARE(fromCore.desktopFile, fromSnapshot.desktopFile);
        QCOMPARE(fromCore.exec, fromSnapshot.exec);
        QCOMPARE(fromCore.mimeTypes, fromSnapshot.mimeTypes);
    }

    controller.setApplications({{
        QStringLiteral("later.desktop"), QStringLiteral("Later"), {}, QStringLiteral("/later.desktop")
    }});
    QCOMPARE(controller.applications().size(), 1);
    QCOMPARE(controller.applicationForId(QStringLiteral("foo/bar")).name, QStringLiteral("Catalog Foo"));
    QVERIFY(controller.applicationForId(QStringLiteral("later")).name.isEmpty());
}

void OpenWithControllerTest::reentrantDiscoveryKeepsNewestListAndDefault()
{
    QTemporaryDir fixture;
    QVERIFY(fixture.isValid());
    Services::XdgPaths paths;
    paths.dataHome = fixture.path();
    const QString root = fixture.filePath(QStringLiteral("applications"));
    QVERIFY(QDir().mkpath(root));
    const auto write = [](const QString &path, const QByteArray &bytes) {
        QFile file(path);
        return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size();
    };
    const auto desktop = [&](const QString &id, const QByteArray &name, const QByteArray &mime) {
        return write(QDir(root).filePath(id),
            "[Desktop Entry]\nType=Application\nExec=fixture\nName=" + name + "\nMimeType=" + mime + ";\n");
    };
    QVERIFY(desktop(QStringLiteral("text.desktop"), "Editor", "text/plain"));
    QVERIFY(desktop(QStringLiteral("a-image.desktop"), "Stra\xc3\x9f" "e", "image/png"));
    QVERIFY(desktop(QStringLiteral("b-image.desktop"), "STRASSE", "image/png"));
    QVERIFY(desktop(QStringLiteral("z-image.desktop"), "Zulu", "image/png"));
    const QString preferences = fixture.filePath(QStringLiteral("mimeapps.list"));
    QVERIFY(write(preferences,
        "[Default Applications]\nimage/png=z-image.desktop;\n"
        "[Added Associations]\nimage/png=b-image.desktop;missing.desktop;a-image.desktop;b-image.desktop;\n"));

    Services::DesktopApplicationCatalog catalog(paths);
    Services::MimeAppsService mimeApps(preferences, 5000, paths);
    OpenWithController controller;
    controller.setCatalog(&catalog);
    controller.setMimeAppsService(&mimeApps);
    bool redirected = false;
    connect(&controller, &OpenWithController::applicationsChanged, &controller, [&] {
        if (!redirected) {
            redirected = true;
            controller.discover(fixture.filePath(QStringLiteral("image.png")));
        }
    });
    QSignalSpy busySignals(&controller, &OpenWithController::busyChanged);
    controller.discover(fixture.filePath(QStringLiteral("note.txt")));
    QTRY_VERIFY(redirected && !controller.busy());
    QCOMPARE(busySignals.size(), 3);

    const auto apps = controller.applications();
    QCOMPARE(apps.size(), 3);
    QCOMPARE(apps.at(0).id, QStringLiteral("b-image.desktop"));
    QCOMPARE(apps.at(1).id, QStringLiteral("a-image.desktop"));
    QCOMPARE(apps.at(2).id, QStringLiteral("z-image.desktop"));
    QVERIFY(apps.at(2).isDefault);
    QCOMPARE(controller.selectedApplicationId(), apps.at(2).id);
    controller.selectApplication(QStringLiteral("text.desktop"));
    QCOMPARE(controller.selectedApplicationId(), apps.at(2).id);
    QVERIFY(!controller.launchSelected(QStringLiteral("/fixture/image.png")));
    QCOMPARE(controller.error(), QStringLiteral("application_not_selected"));
}

void OpenWithControllerTest::resolvesDesktopEntryForRecentHistory()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString desktopFile = QDir(directory.path()).filePath(QStringLiteral("example.desktop"));
    QFile file(desktopFile);
    QVERIFY(file.open(QIODevice::WriteOnly));
    QVERIFY(file.write(QByteArrayLiteral(
        "[Desktop Entry]\n"
        "Type=Application\n"
        "Name=Example Application\n"
        "Icon=example-icon\n"
        "Exec=example\n")) > 0);
    file.close();

    const OpenWithApplication application =
        OpenWithController::resolveDesktopEntry(desktopFile);
    QVERIFY(application.id.isEmpty());
    QCOMPARE(application.name, QStringLiteral("Example Application"));
    QCOMPARE(application.icon, QStringLiteral("example-icon"));
    QCOMPARE(application.desktopFile, QFileInfo(desktopFile).absoluteFilePath());
}

void OpenWithControllerTest::resolvesManyDesktopEntriesThroughOneIndexedCatalog()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    for (int index = 0; index < 8; ++index) {
        const QString desktopFile = QDir(directory.path()).filePath(
            QStringLiteral("example-%1.desktop").arg(index));
        QFile file(desktopFile);
        QVERIFY(file.open(QIODevice::WriteOnly));
        QVERIFY(file.write(QStringLiteral(
            "[Desktop Entry]\n"
            "Type=Application\n"
            "Name=Example %1\n"
            "Icon=example-%1\n"
            "Exec=example-%1\n").arg(index).toUtf8()) > 0);
        file.close();
    }

    const OpenWithController::DesktopCatalog catalog =
        OpenWithController::buildDesktopCatalog({directory.path()});
    QCOMPARE(catalog.size(), 8);
    for (int index = 0; index < 8; ++index) {
        const OpenWithApplication application = OpenWithController::resolveDesktopEntry(
            QStringLiteral("example-%1.desktop").arg(index),
            &catalog);
        QCOMPARE(application.name, QStringLiteral("Example %1").arg(index));
        QCOMPARE(application.icon, QStringLiteral("example-%1").arg(index));
    }
}

void OpenWithControllerTest::explicitDesktopFilePathTakesPrecedenceOverCatalogId()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString desktopFile = QDir(directory.path()).filePath(QStringLiteral("foo.desktop"));
    QFile file(desktopFile);
    QVERIFY(file.open(QIODevice::WriteOnly));
    QVERIFY(file.write(QByteArrayLiteral(
        "[Desktop Entry]\nType=Application\nName=Path Entry\nExec=path-entry\n")) > 0);
    file.close();

    OpenWithController::DesktopCatalog catalog;
    catalog.insert(QStringLiteral("foo.desktop"), {
        QStringLiteral("foo.desktop"), QStringLiteral("Catalog Entry"), {}, QStringLiteral("/catalog/foo.desktop")
    });
    const auto resolved = OpenWithController::resolveDesktopEntry(desktopFile, &catalog);
    QCOMPARE(resolved.name, QStringLiteral("Path Entry"));
    QCOMPARE(resolved.desktopFile, QFileInfo(desktopFile).absoluteFilePath());
    const auto relative = QDir::current().relativeFilePath(desktopFile);
    const auto resolvedRelative = OpenWithController::resolveDesktopEntry(relative, &catalog);
    QCOMPARE(resolvedRelative.name, resolved.name);
    QCOMPARE(resolvedRelative.desktopFile, resolved.desktopFile);
    QCOMPARE(resolvedRelative.id, resolved.id);
}

void OpenWithControllerTest::resolvesNormalizedCatalogIdsThroughRustPolicy()
{
    OpenWithController::DesktopCatalog catalog;
    catalog.insert(QStringLiteral("foo-bar.desktop"), {
        QStringLiteral("foo-bar.desktop"), QStringLiteral("Nested Entry"), {}, QStringLiteral("/foo-bar.desktop")
    });
    const auto resolved = OpenWithController::resolveDesktopEntry(QStringLiteral("foo/bar"), &catalog);
    QCOMPARE(resolved.name, QStringLiteral("Nested Entry"));
}

void OpenWithControllerTest::derivesNestedIdsAndPreservesXdgPrecedence()
{
    QTemporaryDir fixture;
    QVERIFY(fixture.isValid());
    const QString userRoot = QDir(fixture.path()).filePath(QStringLiteral("user/applications"));
    const QString systemRoot = QDir(fixture.path()).filePath(QStringLiteral("system/applications"));
    QVERIFY(QDir().mkpath(QDir(userRoot).filePath(QStringLiteral("foo"))));
    QVERIFY(QDir().mkpath(systemRoot));

    auto writeDesktop = [](const QString &path, const QString &name) {
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        QVERIFY(file.write(QStringLiteral(
            "[Desktop Entry]\n"
            "Type=Application\n"
            "Name=%1\n"
            "Exec=example\n").arg(name).toUtf8()) > 0);
    };
    writeDesktop(QDir(userRoot).filePath(QStringLiteral("foo.desktop")), QStringLiteral("User"));
    writeDesktop(QDir(systemRoot).filePath(QStringLiteral("foo.desktop")), QStringLiteral("System"));
    writeDesktop(QDir(userRoot).filePath(QStringLiteral("foo/bar.desktop")), QStringLiteral("Nested"));

    const OpenWithController::DesktopCatalog catalog =
        OpenWithController::buildDesktopCatalog({userRoot, systemRoot});

    QCOMPARE(catalog.value(QStringLiteral("foo.desktop")).name, QStringLiteral("User"));
    QCOMPARE(catalog.value(QStringLiteral("foo-bar.desktop")).name, QStringLiteral("Nested"));
    QCOMPARE(catalog.size(), 2);
}

QTEST_GUILESS_MAIN(OpenWithControllerTest)

#include "tst_open_with_controller.moc"
