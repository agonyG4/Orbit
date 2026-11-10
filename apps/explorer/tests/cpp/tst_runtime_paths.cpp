#include <QFile>
#include <QDir>
#include <QProcessEnvironment>
#include <QTemporaryDir>
#include <QtTest>
#include <algorithm>
#include <fcntl.h>
#include <unistd.h>
#include <vector>

#include "runtime/explorer_runtime_paths.h"
#include "backend/backend_json_bridge.h"
#include "i18n_core.h"

using Astrea::Explorer::Native::Runtime::ExplorerRuntimePaths;
using Astrea::Explorer::Native::Runtime::ExplorerRuntimeResolver;

namespace {

ExplorerCoreStringList qtCatalogNames(ExplorerCoreString directory)
{
    namespace Bridge = Astrea::Explorer::Native::Backend::ProtocolBridge;
    struct Storage { std::vector<QByteArray> bytes; std::vector<ExplorerCoreString> views; };
    thread_local Storage storage;
    storage.bytes.clear();
    storage.views.clear();
    const QDir root(Bridge::string(directory));
    for (const auto &file : root.entryList({QStringLiteral("*.json")}, QDir::Files))
        storage.bytes.push_back(QFileInfo(file).completeBaseName().toUtf8());
    storage.views.reserve(storage.bytes.size());
    for (const auto &name : storage.bytes)
        storage.views.push_back(Bridge::bytes(name));
    return {storage.views.data(), storage.views.size()};
}

bool qtCatalogNameMatches(ExplorerCoreString name)
{
    namespace Bridge = Astrea::Explorer::Native::Backend::ProtocolBridge;
    return QDir::match({QStringLiteral("*.json")}, Bridge::string(name));
}

int32_t qtCatalogNameCompare(ExplorerCoreString left, ExplorerCoreString right)
{
    namespace Bridge = Astrea::Explorer::Native::Backend::ProtocolBridge;
    return QString::compare(Bridge::string(left), Bridge::string(right), Qt::CaseInsensitive);
}

void createRuntimeRoot(const QString &root, bool optionalFiles = true)
{
    const QDir runtime(root);
    QVERIFY(runtime.mkpath(QStringLiteral("Apps/Explorer")));
    QVERIFY(runtime.mkpath(QStringLiteral("Apps/Explorer/components/common")));
    QVERIFY(runtime.mkpath(QStringLiteral("Apps/Explorer/components/layout")));
    QVERIFY(runtime.mkpath(QStringLiteral("Apps/Explorer/components/views")));
    QVERIFY(runtime.mkpath(QStringLiteral("Apps/Explorer/state")));
    QVERIFY(runtime.mkpath(QStringLiteral("Core/components")));
    QVERIFY(runtime.mkpath(QStringLiteral("Features/Files")));
    QVERIFY(runtime.mkpath(QStringLiteral("System/i18n")));
    QVERIFY(runtime.mkpath(QStringLiteral("Astrea/Components")));
    QVERIFY(runtime.mkpath(QStringLiteral("Astrea/Files")));
    QVERIFY(runtime.mkpath(QStringLiteral("Astrea/I18n")));

    const QStringList requiredFiles {
        QStringLiteral("Apps/Explorer/Main.qml"),
        QStringLiteral("Apps/Explorer/qmldir"),
        QStringLiteral("Apps/Explorer/Theme.qml"),
        QStringLiteral("Apps/Explorer/AppState.qml"),
        QStringLiteral("Apps/Explorer/components/layout/Sidebar.qml"),
        QStringLiteral("Apps/Explorer/components/layout/Toolbar.qml"),
        QStringLiteral("Apps/Explorer/components/layout/PreviewPanel.qml"),
        QStringLiteral("Apps/Explorer/components/layout/StatusBar.qml"),
        QStringLiteral("Apps/Explorer/components/views/FileListView.qml"),
        QStringLiteral("Apps/Explorer/components/views/FileIconView.qml"),
        QStringLiteral("Apps/Explorer/components/common/NavButton.qml"),
        QStringLiteral("Apps/Explorer/components/common/FileContextMenu.qml"),
        QStringLiteral("Apps/Explorer/FileDialog.qml"),
        QStringLiteral("Astrea/Files/qmldir"),
        QStringLiteral("Astrea/Files/DragDropSupport.js"),
        QStringLiteral("Astrea/Files/ui/OperationProgressCard.qml"),
        QStringLiteral("Astrea/I18n/qmldir"),
        QStringLiteral("Astrea/I18n/I18n.qml"),
        QStringLiteral("Astrea/Components/qmldir"),
        QStringLiteral("Astrea/Components/theme/Theme.qml"),
        QStringLiteral("Astrea/Components/theme/Borealis/qmldir"),
        QStringLiteral("Astrea/Components/theme/Borealis/Theme.qml"),
        QStringLiteral("Astrea/Components/theme/Borealis/State.qml"),
        QStringLiteral("Astrea/Components/theme/Borealis/Tokens.qml"),
        QStringLiteral("Astrea/Components/theme/Borealis/Shell.qml"),
        QStringLiteral("Apps/Explorer/PortalDialog.qml"),
        QStringLiteral("Astrea/Components/AppIcon.qml"),
        QStringLiteral("Core/components/Theme.qml"),
        QStringLiteral("Core/components/qmldir"),
        QStringLiteral("Core/components/theme/Theme.qml"),
        QStringLiteral("Core/components/theme/Borealis/qmldir"),
        QStringLiteral("Core/components/theme/Borealis/Theme.qml"),
        QStringLiteral("Features/Files/DragDropSupport.js"),
        QStringLiteral("Features/Files/qmldir"),
        QStringLiteral("System/i18n/I18n.qml"),
        QStringLiteral("System/i18n/qmldir"),
    };
    for (const QString &relativePath : requiredFiles) {
        QVERIFY(runtime.mkpath(QFileInfo(relativePath).path()));
        QFile file(runtime.filePath(relativePath));
        QVERIFY2(file.open(QIODevice::WriteOnly), qPrintable(relativePath));
        file.write("fixture");
    }

    if (!optionalFiles) {
        return;
    }

    QVERIFY(runtime.mkpath(QStringLiteral("Core/bridge/apps")));
    QVERIFY(runtime.mkpath(QStringLiteral("bin")));
    QVERIFY(runtime.mkpath(QStringLiteral("System/scripts")));
    const QStringList optionalPaths {
        QStringLiteral("Core/bridge/apps/explorer_backend"),
        QStringLiteral("bin/astrea-launch"),
    };
    for (const QString &relativePath : optionalPaths) {
        QFile file(runtime.filePath(relativePath));
        QVERIFY2(file.open(QIODevice::WriteOnly), qPrintable(relativePath));
        file.write("fixture");
        QVERIFY(file.setPermissions(
            QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
    }
}

QProcessEnvironment environmentWithoutRoot()
{
    QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
    environment.remove(QStringLiteral("ASTREA_ROOT"));
    environment.remove(QStringLiteral("ASTREA_ORBIT_DEVELOPMENT_RUNTIME_ROOT"));
    return environment;
}

} // namespace

class RuntimePathsTest final : public QObject
{
    Q_OBJECT

private slots:
    void explicitRootWins();
    void explicitRootPreservesWhitespaceAndCleansSegments();
    void explicitEmptyRootIsRejectedWithoutFallback();
    void invalidExplicitRootIsRejectedWithoutFallback();
    void invalidInstalledRootFallsThroughToDevelopment();
    void installedPrefixRootBeatsUserAndDevelopment();
    void configuredDevelopmentRootBeatsUserRoot();
    void configuredDevelopmentRootIsUsed();
    void optionalRuntimePathsStayUnderResolvedRoot();
    void resourceAndExecutableCapabilitiesAreSeparate();
    void missingBackendDoesNotReportNormalRuntimeReady();
    void missingFileDialogIsRejected();
    void loadsTranslationCatalogsWithFallback();
    void i18nDiscoveryMatchesQDirOrderingAndFiltering();
};

void RuntimePathsTest::explicitRootPreservesWhitespaceAndCleansSegments()
{
    QTemporaryDir fixture;
    QVERIFY(fixture.isValid());
    const QString root = fixture.filePath(QStringLiteral(" runtime "));
    createRuntimeRoot(root);
    QProcessEnvironment environment = environmentWithoutRoot();
    environment.insert(QStringLiteral("ASTREA_ROOT"), root + QStringLiteral("/Apps/.."));
    const auto result = ExplorerRuntimeResolver::resolve({}, {}, environment);
    QVERIFY(result.valid);
    QCOMPARE(result.root, root);
}

void RuntimePathsTest::loadsTranslationCatalogsWithFallback()
{
    QTemporaryDir fixture;
    QVERIFY(fixture.isValid());
    const QDir root(fixture.path());
    QVERIFY(root.mkdir(QStringLiteral("i18n")));
    const auto write = [](const QString &path, const QByteArray &contents) {
        QFile file(path);
        return file.open(QIODevice::WriteOnly) && file.write(contents) == contents.size();
    };
    QVERIFY(write(root.filePath(QStringLiteral("settings.json")), QByteArrayLiteral("{\"locale\":\"pt-br\"}")));
    QVERIFY(write(root.filePath(QStringLiteral("i18n/en_US.json")), QByteArrayLiteral("{\"fallback\":\"yes\"}")));
    QVERIFY(write(root.filePath(QStringLiteral("i18n/pt_BR.json")), QByteArrayLiteral("{\"translated\":\"sim\"}")));
    namespace Bridge = Astrea::Explorer::Native::Backend::ProtocolBridge;
    const auto settings = root.filePath(QStringLiteral("settings.json")).toUtf8();
    const auto catalog = root.filePath(QStringLiteral("i18n")).toUtf8();
    const std::unique_ptr<ExplorerBackendUtility, decltype(&explorer_backend_utility_free)> result(
        explorer_i18n_load(Bridge::bytes(settings), Bridge::bytes(catalog), qtCatalogNames,
                           qtCatalogNameMatches, qtCatalogNameCompare),
        &explorer_backend_utility_free);
    QVERIFY(result != nullptr);
    const auto object = Bridge::projectJson(result.get(), 0, explorer_backend_utility_node(result.get(), 0)).toObject();
    QCOMPARE(object.value(QStringLiteral("language")).toString(), QStringLiteral("pt_BR"));
    QCOMPARE(object.value(QStringLiteral("messages")).toObject().value(QStringLiteral("fallback")).toString(), QStringLiteral("yes"));
    QCOMPARE(object.value(QStringLiteral("messages")).toObject().value(QStringLiteral("translated")).toString(), QStringLiteral("sim"));
}

void RuntimePathsTest::i18nDiscoveryMatchesQDirOrderingAndFiltering()
{
    QTemporaryDir fixture;
    QVERIFY(fixture.isValid());
    const QDir root(fixture.path());
    QVERIFY(root.mkdir(QStringLiteral("i18n")));
    const QDir directory(root.filePath(QStringLiteral("i18n")));
    for (const auto &name : {QStringLiteral("pt_BR.json"), QStringLiteral("PT_br.json"),
                             QStringLiteral("Åland.json"), QStringLiteral(".hidden.json"),
                             QStringLiteral("notes.JSON")}) {
        QFile file(directory.filePath(name));
        QVERIFY(file.open(QIODevice::WriteOnly));
        if (name.endsWith(QStringLiteral(".json")) && !name.startsWith(QLatin1Char('.')))
            QVERIFY(file.write(QByteArrayLiteral("{\"winner\":true}")) > 0);
    }
    QVERIFY(directory.mkdir(QStringLiteral("folder.json")));
    const auto encoded = directory.path().toUtf8();
    namespace Bridge = Astrea::Explorer::Native::Backend::ProtocolBridge;
    const auto actualViews = qtCatalogNames(Bridge::bytes(encoded));
    QStringList actual;
    for (size_t index = 0; index < actualViews.len; ++index)
        actual.append(Bridge::string(actualViews.items[index]));
    QStringList expected;
    for (const auto &file : directory.entryList({QStringLiteral("*.json")}, QDir::Files))
        expected.append(QFileInfo(file).completeBaseName());
    QCOMPARE(actual, expected);

    QFile settingsFile(root.filePath(QStringLiteral("settings.json")));
    QVERIFY(settingsFile.open(QIODevice::WriteOnly));
    QVERIFY(settingsFile.write(QByteArrayLiteral("{\"locale\":\"pt_br\"}")) > 0);
    settingsFile.close();
    const auto settings = settingsFile.fileName().toUtf8();
    const auto catalog = directory.path().toUtf8();
    const std::unique_ptr<ExplorerBackendUtility, decltype(&explorer_backend_utility_free)> result(
        explorer_i18n_load(Bridge::bytes(settings), Bridge::bytes(catalog), qtCatalogNames,
                           qtCatalogNameMatches, qtCatalogNameCompare),
        &explorer_backend_utility_free);
    QVERIFY(result != nullptr);
    const auto decoded = Bridge::projectJson(result.get(), 0,
        explorer_backend_utility_node(result.get(), 0)).toObject();
    const auto expectedWinner = *std::find_if(expected.cbegin(), expected.cend(), [](const QString &name) {
        return name.compare(QStringLiteral("pt_br"), Qt::CaseInsensitive) == 0;
    });
    QCOMPARE(decoded.value(QStringLiteral("language")).toString(), expectedWinner);

    QVERIFY(root.mkdir(QStringLiteral("ordinary")));
    const QDir ordinary(root.filePath(QStringLiteral("ordinary")));
    const auto write = [](const QString &path, const QByteArray &bytes) {
        QFile file(path);
        return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size();
    };
    QVERIFY(write(ordinary.filePath(QStringLiteral("en_US.json")), QByteArrayLiteral("{\"fallback\":true}")));
    QVERIFY(write(ordinary.filePath(QStringLiteral("source.json")), QByteArrayLiteral("{\"translated\":true}")));
    QVERIFY(QFile::link(ordinary.filePath(QStringLiteral("source.json")),
                        ordinary.filePath(QStringLiteral("pt_BR.json"))));
    QVERIFY(write(ordinary.filePath(QStringLiteral(".hidden.json")), QByteArrayLiteral("{}")));
    QVERIFY(write(ordinary.filePath(QStringLiteral("UPPER.JSON")), QByteArrayLiteral("{}")));
    QVERIFY(ordinary.mkdir(QStringLiteral("folder.json")));
    const auto ordinaryPath = ordinary.path().toUtf8();
    const auto qtNames = qtCatalogNames(Bridge::bytes(ordinaryPath));
    QStringList ordinaryActual;
    for (size_t index = 0; index < qtNames.len; ++index)
        ordinaryActual.append(Bridge::string(qtNames.items[index]));
    QStringList ordinaryExpected;
    for (const auto &file : ordinary.entryList({QStringLiteral("*.json")}, QDir::Files))
        ordinaryExpected.append(QFileInfo(file).completeBaseName());
    QCOMPARE(ordinaryActual, ordinaryExpected);

    auto loadLanguage = [&](const QString &locale) {
        const auto settingsPath = root.filePath(QStringLiteral("ordinary-settings.json"));
        QFile file(settingsPath);
        const QByteArray settingsContents = QByteArrayLiteral("{\"locale\":\"")
            + locale.toUtf8() + QByteArrayLiteral("\"}");
        if (!file.open(QIODevice::WriteOnly)
            || file.write(settingsContents) != settingsContents.size())
            return QString();
        file.close();
        const auto settingsBytes = settingsPath.toUtf8();
        const std::unique_ptr<ExplorerBackendUtility, decltype(&explorer_backend_utility_free)> loaded(
            explorer_i18n_load(Bridge::bytes(settingsBytes), Bridge::bytes(ordinaryPath),
                               qtCatalogNames, qtCatalogNameMatches, qtCatalogNameCompare),
            &explorer_backend_utility_free);
        if (!loaded)
            return QString();
        return Bridge::projectJson(loaded.get(), 0,
            explorer_backend_utility_node(loaded.get(), 0)).toObject()
            .value(QStringLiteral("language")).toString();
    };
    QCOMPARE(loadLanguage(QStringLiteral("pt-br")), QStringLiteral("pt_BR"));
    QCOMPARE(loadLanguage(QStringLiteral("hidden")), QStringLiteral("en_US"));
    // QDir may match the uppercase extension, but Rust retains the existing .json join behavior.
    QCOMPARE(loadLanguage(QStringLiteral("UPPER")), QStringLiteral("en_US"));

    const QByteArray invalidPath = ordinaryPath + QByteArrayLiteral("/invalid")
        + QByteArray(1, char(0xff)) + QByteArrayLiteral(".json");
    const int invalidFd = ::open(invalidPath.constData(), O_WRONLY | O_CREAT | O_TRUNC, 0600);
    QVERIFY(invalidFd >= 0);
    const QByteArray invalidContents = QByteArrayLiteral("{\"ignored\":true}");
    QCOMPARE(::write(invalidFd, invalidContents.constData(), size_t(invalidContents.size())),
             ssize_t(invalidContents.size()));
    QCOMPARE(::close(invalidFd), 0);
    QCOMPARE(loadLanguage(QStringLiteral("pt-br")), QStringLiteral("pt_BR"));
}

void RuntimePathsTest::explicitRootWins()
{
    QTemporaryDir fixture;
    QVERIFY(fixture.isValid());
    const QString explicitRoot = fixture.filePath(QStringLiteral("explicit"));
    const QString installedRoot = fixture.filePath(QStringLiteral("home/.local/share/Astrea"));
    const QString developmentRoot = fixture.filePath(QStringLiteral("development"));
    createRuntimeRoot(explicitRoot);
    createRuntimeRoot(installedRoot);
    createRuntimeRoot(developmentRoot);

    QProcessEnvironment environment = environmentWithoutRoot();
    environment.insert(QStringLiteral("ASTREA_ROOT"), explicitRoot);
    const ExplorerRuntimePaths result = ExplorerRuntimeResolver::resolve(
        fixture.filePath(QStringLiteral("development/build/native")),
        fixture.filePath(QStringLiteral("home")),
        environment);

    QVERIFY(result.valid);
    QCOMPARE(result.root, QDir::cleanPath(explicitRoot));
}

void RuntimePathsTest::explicitEmptyRootIsRejectedWithoutFallback()
{
    QTemporaryDir fixture;
    QVERIFY(fixture.isValid());
    createRuntimeRoot(fixture.filePath(QStringLiteral("home/.local/share/Astrea")));

    QProcessEnvironment environment = environmentWithoutRoot();
    environment.insert(QStringLiteral("ASTREA_ROOT"), QString());
    const ExplorerRuntimePaths result = ExplorerRuntimeResolver::resolve(
        fixture.filePath(QStringLiteral("development/build")),
        fixture.filePath(QStringLiteral("home")),
        environment);

    QVERIFY(!result.valid);
    QVERIFY(result.diagnostics.join(QLatin1Char('\n')).contains(QStringLiteral("ASTREA_ROOT")));
}

void RuntimePathsTest::invalidExplicitRootIsRejectedWithoutFallback()
{
    QTemporaryDir fixture;
    QVERIFY(fixture.isValid());
    createRuntimeRoot(fixture.filePath(QStringLiteral("home/.local/share/Astrea")));

    QProcessEnvironment environment = environmentWithoutRoot();
    environment.insert(
        QStringLiteral("ASTREA_ROOT"),
        fixture.filePath(QStringLiteral("explicit-incomplete")));
    const ExplorerRuntimePaths result = ExplorerRuntimeResolver::resolve(
        fixture.filePath(QStringLiteral("development/build")),
        fixture.filePath(QStringLiteral("home")),
        environment);

    QVERIFY(!result.valid);
    QCOMPARE(result.root, QString());
}

void RuntimePathsTest::invalidInstalledRootFallsThroughToDevelopment()
{
    QTemporaryDir fixture;
    QVERIFY(fixture.isValid());
    const QString developmentRoot = fixture.filePath(QStringLiteral("checkout/runtime"));
    createRuntimeRoot(developmentRoot);
    QVERIFY(QDir().mkpath(fixture.filePath(QStringLiteral("home/.local/share/Astrea"))));
    QFile incomplete(fixture.filePath(QStringLiteral("home/.local/share/Astrea/README")));
    QVERIFY(incomplete.open(QIODevice::WriteOnly));

    QProcessEnvironment environment = environmentWithoutRoot();
    environment.insert(QStringLiteral("ASTREA_ORBIT_DEVELOPMENT_RUNTIME_ROOT"), developmentRoot);
    const ExplorerRuntimePaths result = ExplorerRuntimeResolver::resolve(
        fixture.filePath(QStringLiteral("checkout/runtime/build/native")),
        fixture.filePath(QStringLiteral("home")),
        environment);

    QVERIFY(result.valid);
    QCOMPARE(result.root, QDir::cleanPath(developmentRoot));
}

void RuntimePathsTest::installedPrefixRootBeatsUserAndDevelopment()
{
    QTemporaryDir fixture;
    QVERIFY(fixture.isValid());
    const QString prefix = fixture.filePath(QStringLiteral("prefix"));
    const QString prefixRoot = QDir(prefix).filePath(QStringLiteral("share/Astrea"));
    const QString userRoot = fixture.filePath(QStringLiteral("home/.local/share/Astrea"));
    const QString developmentRoot = fixture.filePath(QStringLiteral("checkout/runtime"));
    QVERIFY(QDir().mkpath(QDir(prefix).filePath(QStringLiteral("bin"))));
    createRuntimeRoot(prefixRoot);
    createRuntimeRoot(userRoot);
    createRuntimeRoot(developmentRoot);

    const ExplorerRuntimePaths result = ExplorerRuntimeResolver::resolve(
        QDir(prefix).filePath(QStringLiteral("bin")),
        fixture.filePath(QStringLiteral("home")),
        environmentWithoutRoot());

    QVERIFY(result.valid);
    QCOMPARE(result.root, QDir::cleanPath(prefixRoot));
}

void RuntimePathsTest::configuredDevelopmentRootBeatsUserRoot()
{
    QTemporaryDir fixture;
    QVERIFY(fixture.isValid());
    const QString installedRoot = fixture.filePath(QStringLiteral("home/.local/share/Astrea"));
    const QString developmentRoot = fixture.filePath(QStringLiteral("checkout/runtime"));
    createRuntimeRoot(installedRoot);
    createRuntimeRoot(developmentRoot);

    QProcessEnvironment environment = environmentWithoutRoot();
    environment.insert(QStringLiteral("ASTREA_ORBIT_DEVELOPMENT_RUNTIME_ROOT"), developmentRoot);
    const ExplorerRuntimePaths result = ExplorerRuntimeResolver::resolve(
        fixture.filePath(QStringLiteral("checkout/runtime/build/native")),
        fixture.filePath(QStringLiteral("home")),
        environment);

    QVERIFY(result.valid);
    QCOMPARE(result.root, QDir::cleanPath(developmentRoot));
}

void RuntimePathsTest::configuredDevelopmentRootIsUsed()
{
    QTemporaryDir fixture;
    QVERIFY(fixture.isValid());
    const QString developmentRoot = fixture.filePath(QStringLiteral("checkout/runtime"));
    createRuntimeRoot(developmentRoot);

    QProcessEnvironment environment = environmentWithoutRoot();
    environment.insert(QStringLiteral("ASTREA_ORBIT_DEVELOPMENT_RUNTIME_ROOT"), developmentRoot);
    const ExplorerRuntimePaths result = ExplorerRuntimeResolver::resolve(
        fixture.filePath(QStringLiteral("checkout/runtime/build")),
        fixture.filePath(QStringLiteral("home-without-installed-root")),
        environment);

    QVERIFY(result.valid);
    QCOMPARE(result.root, QDir::cleanPath(developmentRoot));
    QCOMPARE(
        result.explorerMainQml,
        QDir(developmentRoot).filePath(QStringLiteral("Apps/Explorer/Main.qml")));
}

void RuntimePathsTest::optionalRuntimePathsStayUnderResolvedRoot()
{
    QTemporaryDir fixture;
    QVERIFY(fixture.isValid());
    const QString root = fixture.filePath(QStringLiteral("runtime"));
    createRuntimeRoot(root);

    QProcessEnvironment environment = environmentWithoutRoot();
    environment.insert(QStringLiteral("ASTREA_ROOT"), root);
    const ExplorerRuntimePaths result = ExplorerRuntimeResolver::resolve(
        fixture.filePath(QStringLiteral("unused")),
        fixture.filePath(QStringLiteral("unused-home")),
        environment);

    QVERIFY(result.valid);
    QVERIFY(result.backendProgram.startsWith(QDir::cleanPath(root) + QLatin1Char('/')));
    QVERIFY(result.launcherProgram.startsWith(QDir::cleanPath(root) + QLatin1Char('/')));
    QVERIFY(!result.importPaths.isEmpty());
}

void RuntimePathsTest::resourceAndExecutableCapabilitiesAreSeparate()
{
    QTemporaryDir fixture;
    QVERIFY(fixture.isValid());
    const QString root = fixture.filePath(QStringLiteral("runtime"));
    createRuntimeRoot(root);

    QProcessEnvironment environment = environmentWithoutRoot();
    environment.insert(QStringLiteral("ASTREA_ROOT"), root);
    const ExplorerRuntimePaths result = ExplorerRuntimeResolver::resolve(
        fixture.filePath(QStringLiteral("unused")),
        fixture.filePath(QStringLiteral("unused-home")),
        environment);

    QVERIFY(result.resourceRootValid);
    QVERIFY(result.backendAvailable);
    QVERIFY(result.launchAvailable);
    QVERIFY(result.normalRuntimeReady);
    QVERIFY(result.portalRuntimeReady);
}

void RuntimePathsTest::missingBackendDoesNotReportNormalRuntimeReady()
{
    QTemporaryDir fixture;
    QVERIFY(fixture.isValid());
    const QString root = fixture.filePath(QStringLiteral("runtime"));
    createRuntimeRoot(root);
    QVERIFY(QFile::remove(QDir(root).filePath(QStringLiteral("Core/bridge/apps/explorer_backend"))));

    QProcessEnvironment environment = environmentWithoutRoot();
    environment.insert(QStringLiteral("ASTREA_ROOT"), root);
    const ExplorerRuntimePaths result = ExplorerRuntimeResolver::resolve(
        fixture.filePath(QStringLiteral("unused")),
        fixture.filePath(QStringLiteral("unused-home")),
        environment);

    QVERIFY(result.resourceRootValid);
    QVERIFY(result.valid);
    QVERIFY(!result.backendAvailable);
    QVERIFY(!result.normalRuntimeReady);
    QVERIFY(!result.portalRuntimeReady);
    QVERIFY(result.diagnostics.join(QLatin1Char('\n')).contains(QStringLiteral("backend")));
}

void RuntimePathsTest::missingFileDialogIsRejected()
{
    QTemporaryDir fixture;
    QVERIFY(fixture.isValid());
    const QString root = fixture.filePath(QStringLiteral("runtime"));
    createRuntimeRoot(root);
    QVERIFY(QFile::remove(QDir(root).filePath(QStringLiteral("Apps/Explorer/FileDialog.qml"))));

    QProcessEnvironment environment = environmentWithoutRoot();
    environment.insert(QStringLiteral("ASTREA_ROOT"), root);
    const ExplorerRuntimePaths result = ExplorerRuntimeResolver::resolve(
        fixture.filePath(QStringLiteral("unused")),
        fixture.filePath(QStringLiteral("unused-home")),
        environment);

    QVERIFY(!result.valid);
    QVERIFY(!result.resourceRootValid);
    QVERIFY(result.diagnostics.join(QLatin1Char('\n')).contains(
        QStringLiteral("Apps/Explorer/FileDialog.qml")));
}

QTEST_APPLESS_MAIN(RuntimePathsTest)

#include "tst_runtime_paths.moc"
