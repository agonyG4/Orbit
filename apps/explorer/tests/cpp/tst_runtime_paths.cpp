#include <QFile>
#include <QDir>
#include <QProcessEnvironment>
#include <QTemporaryDir>
#include <QtTest>
#include <algorithm>
#include <clocale>
#include <cstring>
#include <fcntl.h>
#include <unistd.h>
#include <vector>

#include "runtime/explorer_runtime_paths.h"
#include "runtime_paths_core.h"
#include "backend/backend_json_bridge.h"
#include "i18n_core.h"

using Astrea::Explorer::Native::Runtime::ExplorerRuntimePaths;
using Astrea::Explorer::Native::Runtime::ExplorerRuntimeResolver;

extern "C" size_t explorer_i18n_decode_utf8_catalog_name(
    ExplorerI18nRawName name, uint8_t *output, size_t capacity);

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

QString qtDecodeCatalogName(ExplorerI18nRawName name)
{
    return QFile::decodeName(QByteArray(reinterpret_cast<const char *>(name.data), qsizetype(name.len)));
}

thread_local bool qtUnicodeExtensionMatcherCalled = false;
thread_local bool qtUnicodeExtensionMatcherResult = false;
thread_local int qtCatalogSortCalls = 0;
thread_local int qtCatalogCompareCalls = 0;
thread_local int qtCatalogDecodeCalls = 0;
thread_local int qtCatalogMatchCalls = 0;
thread_local QStringList qtCatalogDecodedNames;

int32_t qtCompareCatalogNames(ExplorerI18nRawName left, ExplorerI18nRawName right)
{
    ++qtCatalogCompareCalls;
    return QString::compare(qtDecodeCatalogName(left), qtDecodeCatalogName(right),
                            Qt::CaseInsensitive);
}

void qtSortCatalogNames(ExplorerI18nRawName *names, size_t count)
{
    ++qtCatalogSortCalls;
    if (count < 2)
        return;
    std::sort(names, names + count, [](const auto &left, const auto &right) {
        return QString::compare(qtDecodeCatalogName(left), qtDecodeCatalogName(right),
                                Qt::CaseInsensitive) < 0;
    });
}

bool qtCatalogNameMatches(ExplorerI18nRawName name)
{
    ++qtCatalogMatchCalls;
    const auto decoded = qtDecodeCatalogName(name);
    const bool matches = QDir::match({QStringLiteral("*.json")}, decoded);
    if (decoded == QStringLiteral("fallback.j\u017fon")) {
        qtUnicodeExtensionMatcherCalled = true;
        qtUnicodeExtensionMatcherResult = matches;
    }
    return matches;
}

size_t qtCatalogNameDecode(ExplorerI18nRawName name, uint8_t *output, size_t capacity)
{
    ++qtCatalogDecodeCalls;
    const auto qtDecoded = qtDecodeCatalogName(name);
    qtCatalogDecodedNames.append(qtDecoded);
    const auto decoded = qtDecoded.toUtf8();
    const auto required = size_t(decoded.size());
    if (output != nullptr && capacity >= required)
        std::memcpy(output, decoded.constData(), required);
    return required;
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
    void rustNormalizesRuntimeRootsLikeQt();
    void rustProbesRuntimeFilesLikeQt();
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

void RuntimePathsTest::rustProbesRuntimeFilesLikeQt()
{
    QTemporaryDir fixture;
    QVERIFY(fixture.isValid());
    const QString root = fixture.filePath(QStringLiteral("runtime"));
    createRuntimeRoot(root);
    const ExplorerRuntimeInput input {true, {root.utf16(), size_t(root.size())}, {}, {}, {}};
    const QString launcher = QDir(root).filePath(QStringLiteral("bin/astrea-launch"));
    const QString backend = QDir(root).filePath(QStringLiteral("Core/bridge/apps/explorer_backend"));
    const auto check = [&] {
        auto *resolution = explorer_runtime_resolve(&input, nullptr, nullptr);
        QVERIFY(resolution != nullptr);
        const auto view = explorer_runtime_view(resolution);
        QVERIFY(view.valid);
        QCOMPARE(view.launch_available, QFileInfo(launcher).isFile() && QFileInfo(launcher).isExecutable());
        QCOMPARE(view.backend_available, QFileInfo(backend).isFile() && QFileInfo(backend).isExecutable());
        explorer_runtime_free(resolution);
    };
    check();
    const QList<QFileDevice::Permissions> permissions {
        QFileDevice::ReadOwner | QFileDevice::WriteOwner,
        QFileDevice::ReadOwner | QFileDevice::ExeOwner,
        QFileDevice::ReadOwner | QFileDevice::ExeGroup,
        QFileDevice::ReadOwner | QFileDevice::ExeOther,
        QFileDevice::Permissions{}};
    for (const auto mode : permissions) {
        QVERIFY(QFile::setPermissions(launcher, mode));
        check();
    }
    QVERIFY(QFile::remove(launcher));
    QVERIFY(QFile::link(backend, launcher));
    check();
    QVERIFY(QFile::remove(backend));
    check();
}

void RuntimePathsTest::rustNormalizesRuntimeRootsLikeQt()
{
    QString unpaired = QStringLiteral("/tmp/");
    unpaired.append(QChar(0xd800));
    unpaired.append(QStringLiteral("/./root"));
    QString embeddedNul = QStringLiteral("/tmp/before");
    embeddedNul.append(QChar(0));
    embeddedNul.append(QStringLiteral("/after"));
    const QStringList paths {QStringLiteral("relative/../runtime"),
                             QStringLiteral("/tmp//folder/../runtime/"),
                             QStringLiteral("  relative name  "), QStringLiteral("/../../tmp"),
                             unpaired, embeddedNul};
    const auto probe = [](void *, ExplorerDirectoryKey, uint8_t) { return true; };
    for (const auto &path : paths) {
        const ExplorerRuntimeInput input {true, {path.utf16(), size_t(path.size())}, {}, {}, {}};
        auto *resolution = explorer_runtime_resolve(&input, probe, nullptr);
        QVERIFY(resolution != nullptr);
        const auto root = explorer_runtime_view(resolution).root;
        QString actual(qsizetype(root.len), Qt::Uninitialized);
        if (root.len)
            std::memcpy(actual.data(), root.data, root.len * sizeof(uint16_t));
        QCOMPARE(actual, QDir::cleanPath(QFileInfo(path).absoluteFilePath()));
        explorer_runtime_free(resolution);
    }
}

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
        explorer_i18n_load(Bridge::bytes(settings), Bridge::bytes(catalog), qtSortCatalogNames, qtCompareCatalogNames,
                           qtCatalogNameMatches, qtCatalogNameDecode),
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
    auto qtSortedExpected = expected;
    std::sort(qtSortedExpected.begin(), qtSortedExpected.end(), [](const QString &left, const QString &right) {
        return QString::compare(left, right, Qt::CaseInsensitive) < 0;
    });
    QCOMPARE(actual, expected);

    QFile settingsFile(root.filePath(QStringLiteral("settings.json")));
    QVERIFY(settingsFile.open(QIODevice::WriteOnly));
    QVERIFY(settingsFile.write(QByteArrayLiteral("{\"locale\":\"pt_br\"}")) > 0);
    settingsFile.close();
    const auto settings = settingsFile.fileName().toUtf8();
    const auto catalog = directory.path().toUtf8();
    const std::unique_ptr<ExplorerBackendUtility, decltype(&explorer_backend_utility_free)> result(
        explorer_i18n_load(Bridge::bytes(settings), Bridge::bytes(catalog), qtSortCatalogNames, qtCompareCatalogNames,
                           qtCatalogNameMatches, qtCatalogNameDecode),
        &explorer_backend_utility_free);
    QVERIFY(result != nullptr);
    const auto decoded = Bridge::projectJson(result.get(), 0,
        explorer_backend_utility_node(result.get(), 0)).toObject();
    const auto expectedWinner = *std::find_if(qtSortedExpected.cbegin(), qtSortedExpected.cend(), [](const QString &name) {
        return name.compare(QStringLiteral("pt_br"), Qt::CaseInsensitive) == 0;
    });
    QCOMPARE(decoded.value(QStringLiteral("language")).toString(), expectedWinner);

    QVERIFY(root.mkdir(QStringLiteral("ordinary catalogs")));
    const QDir ordinary(root.filePath(QStringLiteral("ordinary catalogs")));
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
    QVERIFY(write(ordinary.filePath(QStringLiteral("pt_BR.extra.json")),
                  QByteArrayLiteral("{\"multiSuffix\":true}")));
    QVERIFY(write(ordinary.filePath(QStringLiteral("archive.tar.JSON")), QByteArrayLiteral("{}")));
    QVERIFY(write(ordinary.filePath(QStringLiteral("fallback.j\u017fon")),
                  QByteArrayLiteral("{\"unicodeExtension\":true}")));
    QVERIFY(write(ordinary.filePath(QStringLiteral("long-s.j\u017fon")), QByteArrayLiteral("{}")));
    QVERIFY(write(ordinary.filePath(QStringLiteral("deceptive.j\u017fox")), QByteArrayLiteral("{}")));
    QVERIFY(write(ordinary.filePath(QStringLiteral("bmp.中json")), QByteArrayLiteral("{}")));
    QVERIFY(write(ordinary.filePath(QStringLiteral("astral.𐐀json")), QByteArrayLiteral("{}")));
    QVERIFY(write(ordinary.filePath(QStringLiteral("\uFEFFbom.json")), QByteArrayLiteral("{}")));
    const QByteArray invalidUtf8Path = QFile::encodeName(ordinary.path()) + "/invalid.j\xffson";
    const int invalidUtf8Fd = ::open(invalidUtf8Path.constData(), O_CREAT | O_WRONLY | O_CLOEXEC, 0600);
    QVERIFY(invalidUtf8Fd >= 0);
    QCOMPARE(::close(invalidUtf8Fd), 0);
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

    auto loadCatalog = [&](const QDir &catalogDirectory, const QString &locale) {
        const auto settingsPath = root.filePath(QStringLiteral("ordinary-settings.json"));
        QFile file(settingsPath);
        const QByteArray settingsContents = QByteArrayLiteral("{\"locale\":\"")
            + locale.toUtf8() + QByteArrayLiteral("\"}");
        if (!file.open(QIODevice::WriteOnly)
            || file.write(settingsContents) != settingsContents.size())
            return QJsonObject();
        file.close();
        const auto settingsBytes = settingsPath.toUtf8();
        const auto directoryBytes = catalogDirectory.path().toUtf8();
        const std::unique_ptr<ExplorerBackendUtility, decltype(&explorer_backend_utility_free)> loaded(
            explorer_i18n_load(Bridge::bytes(settingsBytes), Bridge::bytes(directoryBytes),
                               qtSortCatalogNames, qtCompareCatalogNames, qtCatalogNameMatches, qtCatalogNameDecode),
            &explorer_backend_utility_free);
        if (!loaded)
            return QJsonObject();
        return Bridge::projectJson(loaded.get(), 0,
            explorer_backend_utility_node(loaded.get(), 0)).toObject();
    };
    QCOMPARE(loadCatalog(ordinary, QStringLiteral("pt-br")).value(QStringLiteral("language")).toString(),
             QStringLiteral("pt_BR"));
    QCOMPARE(loadCatalog(ordinary, QStringLiteral("hidden")).value(QStringLiteral("language")).toString(),
             QStringLiteral("en_US"));
    // QDir may match the uppercase extension, but Rust retains the existing .json join behavior.
    QCOMPARE(loadCatalog(ordinary, QStringLiteral("UPPER")).value(QStringLiteral("language")).toString(),
             QStringLiteral("en_US"));
    const auto multiSuffix = loadCatalog(ordinary, QStringLiteral("pt_BR.extra"));
    QCOMPARE(multiSuffix.value(QStringLiteral("language")).toString(), QStringLiteral("pt_BR.extra"));
    QVERIFY(multiSuffix.value(QStringLiteral("messages")).toObject().value(QStringLiteral("multiSuffix")).toBool());
    const bool qtMatchesUnicodeExtension = ordinaryExpected.contains(QStringLiteral("fallback"));
    qtUnicodeExtensionMatcherCalled = false;
    qtUnicodeExtensionMatcherResult = false;
    const auto unicodeExtension = loadCatalog(ordinary, QStringLiteral("fallback"));
    QCOMPARE(qtUnicodeExtensionMatcherCalled, false);
    QCOMPARE(qtMatchesUnicodeExtension, true);
    // If Qt recognizes the Unicode case-folded suffix, catalog loading still appends
    // the canonical ASCII .json extension and falls back when that path is absent.
    QCOMPARE(unicodeExtension.value(QStringLiteral("language")).toString(), QStringLiteral("en_US"));

    QVERIFY(root.mkdir(QStringLiteral("CJK catalogs")));
    const QDir cjkFastPath(root.filePath(QStringLiteral("CJK catalogs")));
    QVERIFY(write(cjkFastPath.filePath(QStringLiteral("中文.json")), QByteArrayLiteral("{}")));
    qtCatalogMatchCalls = 0;
    QVERIFY(loadCatalog(cjkFastPath, QStringLiteral("missing")).contains(QStringLiteral("language")));
    QCOMPARE(qtCatalogMatchCalls, 0);

    // A distinct ASCII-only set can use Rust's bytewise ASCII fold comparator.
    QVERIFY(root.mkdir(QStringLiteral("ascii catalogs")));
    const QDir ascii(root.filePath(QStringLiteral("ascii catalogs")));
    for (const auto &name : {QStringLiteral("zeta.json"), QStringLiteral("Alpha.json"),
                             QStringLiteral("_symbol.json"), QStringLiteral("2number.json")})
        QVERIFY(write(ascii.filePath(name), QByteArrayLiteral("{}")));
    const auto asciiSettings = root.filePath(QStringLiteral("ascii-settings.json"));
    QVERIFY(write(asciiSettings, QByteArrayLiteral("{\"locale\":\"missing\"}")));
    const auto asciiPath = ascii.path().toUtf8();
    const auto asciiSettingsBytes = asciiSettings.toUtf8();
    qtCatalogSortCalls = 0;
    qtCatalogCompareCalls = 0;
    qtCatalogDecodeCalls = 0;
    qtCatalogDecodedNames.clear();
    const std::unique_ptr<ExplorerBackendUtility, decltype(&explorer_backend_utility_free)> asciiResult(
        explorer_i18n_load(Bridge::bytes(asciiSettingsBytes), Bridge::bytes(asciiPath), qtSortCatalogNames, qtCompareCatalogNames,
                           qtCatalogNameMatches, qtCatalogNameDecode),
        &explorer_backend_utility_free);
    QVERIFY(asciiResult != nullptr);
    QCOMPARE(qtCatalogSortCalls, 0);
    QCOMPARE(qtCatalogCompareCalls, 0);
    QCOMPARE(qtCatalogDecodeCalls, 0);
    // QFile::decodeName is the oracle for the ASCII names under the active locale.
    QCOMPARE(qtDecodeCatalogName({reinterpret_cast<const uint8_t *>("Alpha.json"), 10}),
             QStringLiteral("Alpha.json"));

    // Case-insensitive ties keep Qt's std::sort behavior, including its tie order.
    qtCatalogSortCalls = 0;
    qtCatalogCompareCalls = 0;
    const auto tieSettings = root.filePath(QStringLiteral("settings.json")).toUtf8();
    QVERIFY(write(QString::fromUtf8(tieSettings), QByteArrayLiteral("{\"locale\":\"missing\"}")));
    const auto tiePath = directory.path().toUtf8();
    const std::unique_ptr<ExplorerBackendUtility, decltype(&explorer_backend_utility_free)> tieResult(
        explorer_i18n_load(Bridge::bytes(tieSettings), Bridge::bytes(tiePath), qtSortCatalogNames, qtCompareCatalogNames,
                           qtCatalogNameMatches, qtCatalogNameDecode),
        &explorer_backend_utility_free);
    QVERIFY(tieResult != nullptr);
    QCOMPARE(qtCatalogSortCalls, 1);
    QVERIFY(qtCatalogCompareCalls > 0);

    // Exercise the Rust sort and Qt tie fallback from several input orders.
    // Build the oracle from the same unsorted directory order, then apply the
    // exact Qt std::sort callback used by the former implementation.
    const QList<QStringList> catalogPermutations {
        {QStringLiteral("alpha.json"), QStringLiteral("Alpha.json"), QStringLiteral("beta.json"),
         QStringLiteral("Beta.json"), QStringLiteral("gamma.json")},
        {QStringLiteral("Beta.json"), QStringLiteral("gamma.json"), QStringLiteral("Alpha.json"),
         QStringLiteral("beta.json"), QStringLiteral("alpha.json")},
        {QStringLiteral("beta.json"), QStringLiteral("alpha.json"), QStringLiteral("gamma.json"),
         QStringLiteral("Alpha.json"), QStringLiteral("Beta.json")},
    };
    int permutationIndex = 0;
    for (const auto &permutation : catalogPermutations) {
        const auto permutationName = QStringLiteral("catalog permutation %1").arg(permutationIndex++);
        QVERIFY(root.mkdir(permutationName));
        const QDir permutationDirectory(root.filePath(permutationName));
        for (const auto &name : permutation)
            QVERIFY(write(permutationDirectory.filePath(name), QByteArrayLiteral("{\"marker\":true}")));

        const auto initialNames = permutationDirectory.entryList({QStringLiteral("*.json")},
                                                                  QDir::Files, QDir::NoSort);
        std::vector<QByteArray> initialBytes;
        initialBytes.reserve(size_t(initialNames.size()));
        for (const auto &name : initialNames)
            initialBytes.push_back(QFile::encodeName(name));
        std::vector<ExplorerI18nRawName> expectedViews;
        expectedViews.reserve(initialBytes.size());
        for (const auto &name : initialBytes)
            expectedViews.push_back({reinterpret_cast<const uint8_t *>(name.constData()),
                                     size_t(name.size())});
        qtSortCatalogNames(expectedViews.data(), expectedViews.size());
        const auto expectedWinner = std::find_if(expectedViews.cbegin(), expectedViews.cend(),
            [](const ExplorerI18nRawName &name) {
                const auto decodedName = qtDecodeCatalogName(name);
                return QFileInfo(decodedName).completeBaseName().compare(
                    QStringLiteral("alpha"), Qt::CaseInsensitive) == 0;
            });
        QVERIFY(expectedWinner != expectedViews.cend());
        const auto expectedLanguage = QFileInfo(qtDecodeCatalogName(*expectedWinner)).completeBaseName();

        qtCatalogSortCalls = 0;
        qtCatalogCompareCalls = 0;
        const auto actual = loadCatalog(permutationDirectory, QStringLiteral("alpha"));
        QCOMPARE(actual.value(QStringLiteral("language")).toString(), expectedLanguage);
        QCOMPARE(qtCatalogSortCalls, 1);
        QVERIFY(qtCatalogCompareCalls > 0);
    }

    const QByteArray previousLocale = std::setlocale(LC_CTYPE, nullptr);
    const char *utf8Locale = std::setlocale(LC_CTYPE, "C.UTF-8");
    if (utf8Locale == nullptr)
        utf8Locale = std::setlocale(LC_CTYPE, "C.utf8");
    QVERIFY(utf8Locale != nullptr);
    QVERIFY(root.mkdir(QStringLiteral("unicode catalogs")));
    const QDir unicode(root.filePath(QStringLiteral("unicode catalogs")));
    QVERIFY(write(unicode.filePath(QStringLiteral("Åland.json")), QByteArrayLiteral("{}")));
    QVERIFY(write(unicode.filePath(QStringLiteral("pt_BR.json")), QByteArrayLiteral("{\"bom\":true}")));
    QVERIFY(write(unicode.filePath(QStringLiteral("\uFEFFpt_BR.json")), QByteArrayLiteral("{}")));
    QVERIFY(write(unicode.filePath(QStringLiteral("\uFEFF\uFEFFpt_BR.json")), QByteArrayLiteral("{}")));
    QVERIFY(write(unicode.filePath(QStringLiteral("\uFEFF.json")), QByteArrayLiteral("{}")));
    const QString supplementaryName = QString::fromUcs4(U"🐈") + QStringLiteral(".json");
    const QString internalBomName = QStringLiteral("pt\uFEFF_BR.json");
    QVERIFY(write(unicode.filePath(supplementaryName), QByteArrayLiteral("{}")));
    QVERIFY(write(unicode.filePath(internalBomName), QByteArrayLiteral("{}")));
    const auto unicodePath = unicode.path().toUtf8();
    qtCatalogSortCalls = 0;
    qtCatalogCompareCalls = 0;
    qtCatalogDecodeCalls = 0;
    qtCatalogDecodedNames.clear();
    const std::unique_ptr<ExplorerBackendUtility, decltype(&explorer_backend_utility_free)> unicodeResult(
        explorer_i18n_load(Bridge::bytes(tieSettings), Bridge::bytes(unicodePath), qtSortCatalogNames, qtCompareCatalogNames,
                           qtCatalogNameMatches, qtCatalogNameDecode),
        &explorer_backend_utility_free);
    QVERIFY(unicodeResult != nullptr);
    QCOMPARE(qtCatalogSortCalls, 1);
    QVERIFY(qtCatalogCompareCalls > 0);
    QCOMPARE(qtCatalogDecodeCalls, 0);
    QVERIFY(!qtCatalogDecodedNames.contains(QStringLiteral("Åland.json")));
    QVERIFY(!qtCatalogDecodedNames.contains(QStringLiteral("\uFEFFpt_BR.json")));
    QVERIFY(!qtCatalogDecodedNames.contains(supplementaryName));
    QVERIFY(!qtCatalogDecodedNames.contains(internalBomName));
    QCOMPARE(QFile::decodeName(QStringLiteral("Åland.json").toUtf8()), QStringLiteral("Åland.json"));
    QCOMPARE(QFile::decodeName(QStringLiteral("\uFEFFpt_BR.json").toUtf8()),
             QStringLiteral("pt_BR.json"));
    QCOMPARE(QFile::decodeName(QStringLiteral("\uFEFF\uFEFFpt_BR.json").toUtf8()),
             QStringLiteral("\uFEFFpt_BR.json"));
    QCOMPARE(QFile::decodeName(QStringLiteral("\uFEFF.json").toUtf8()), QStringLiteral(".json"));
    QCOMPARE(QFile::decodeName(supplementaryName.toUtf8()), supplementaryName);
    QCOMPARE(QFile::decodeName(internalBomName.toUtf8()), internalBomName);
    QCOMPARE(Bridge::projectJson(unicodeResult.get(), 0,
        explorer_backend_utility_node(unicodeResult.get(), 0)).toObject()
            .value(QStringLiteral("language")).toString(), QStringLiteral("en_US"));

    QVERIFY(write(QString::fromUtf8(tieSettings), QByteArrayLiteral("{\"locale\":\"pt_BR\"}")));
    const auto bomCatalog = loadCatalog(unicode, QStringLiteral("pt_BR"));
    QCOMPARE(bomCatalog.value(QStringLiteral("language")).toString(), QStringLiteral("pt_BR"));

    // Differentially check the BMP CJK domain against Qt's actual decode and
    // case-insensitive order under both UTF-8 and legacy C locales.
    QVERIFY(root.mkdir(QStringLiteral("cjk catalogs")));
    const QDir cjk(root.filePath(QStringLiteral("cjk catalogs")));
    for (const auto &name : {QStringLiteral("猫.json"), QStringLiteral("中.json"),
                             QStringLiteral("b中.json"), QStringLiteral("A猫.json"),
                             QStringLiteral("en_US.json")})
        QVERIFY(write(cjk.filePath(name), QByteArrayLiteral("{\"translated\":true}")));
    QVERIFY(write(cjk.filePath(QStringLiteral("除外.猫")), QByteArrayLiteral("{}")));
    QStringList cjkQtExpected = cjk.entryList({QStringLiteral("*.json")}, QDir::Files);
    std::sort(cjkQtExpected.begin(), cjkQtExpected.end(), [](const QString &left, const QString &right) {
        return QString::compare(left, right, Qt::CaseInsensitive) < 0;
    });
    QCOMPARE(QFile::decodeName(QStringLiteral("猫.json").toUtf8()), QStringLiteral("猫.json"));
    const auto cjkSettings = root.filePath(QStringLiteral("cjk-settings.json")).toUtf8();
    QVERIFY(write(QString::fromUtf8(cjkSettings), QByteArrayLiteral("{\"locale\":\"b中\"}")));
    const auto cjkDirectory = cjk.path().toUtf8();
    qtCatalogSortCalls = 0;
    qtCatalogCompareCalls = 0;
    qtCatalogDecodeCalls = 0;
    qtCatalogMatchCalls = 0;
    const std::unique_ptr<ExplorerBackendUtility, decltype(&explorer_backend_utility_free)> cjkResult(
        explorer_i18n_load(Bridge::bytes(cjkSettings), Bridge::bytes(cjkDirectory), qtSortCatalogNames, qtCompareCatalogNames,
                           qtCatalogNameMatches, qtCatalogNameDecode),
        &explorer_backend_utility_free);
    QVERIFY(cjkResult != nullptr);
    const auto cjkObject = Bridge::projectJson(cjkResult.get(), 0,
        explorer_backend_utility_node(cjkResult.get(), 0)).toObject();
    QCOMPARE(cjkObject.value(QStringLiteral("language")).toString(), QStringLiteral("b中"));
    QCOMPARE(qtCatalogSortCalls, 0);
    QCOMPARE(qtCatalogCompareCalls, 0);
    QCOMPARE(qtCatalogDecodeCalls, 0);
    QCOMPARE(qtCatalogMatchCalls, 0);
    QCOMPARE(cjkQtExpected, QStringList({QStringLiteral("A猫.json"), QStringLiteral("b中.json"),
                                         QStringLiteral("en_US.json"), QStringLiteral("中.json"),
                                         QStringLiteral("猫.json")}));

    // The fast path also covers uncased BMP characters from other scripts.
    // Keep ASCII mixed into the set so the comparison exercises both domains.
    QVERIFY(root.mkdir(QStringLiteral("uncased unicode catalogs")));
    const QDir uncased(root.filePath(QStringLiteral("uncased unicode catalogs")));
    for (const auto &name : {QStringLiteral("zeta.json"), QStringLiteral("あ.json"),
                             QStringLiteral("가.json"), QStringLiteral("猫.json"),
                             QStringLiteral("Alpha.json")})
        QVERIFY(write(uncased.filePath(name), QByteArrayLiteral("{\"translated\":true}")));
    QVERIFY(write(uncased.filePath(QStringLiteral("excluded.あ")), QByteArrayLiteral("{}")));
    QStringList uncasedQtExpected = uncased.entryList({QStringLiteral("*.json")}, QDir::Files);
    std::sort(uncasedQtExpected.begin(), uncasedQtExpected.end(), [](const QString &left, const QString &right) {
        return QString::compare(left, right, Qt::CaseInsensitive) < 0;
    });
    QVERIFY(write(QString::fromUtf8(cjkSettings), QByteArrayLiteral("{\"locale\":\"あ\"}")));
    const auto uncasedDirectory = uncased.path().toUtf8();
    qtCatalogSortCalls = 0;
    qtCatalogCompareCalls = 0;
    qtCatalogDecodeCalls = 0;
    qtCatalogMatchCalls = 0;
    const std::unique_ptr<ExplorerBackendUtility, decltype(&explorer_backend_utility_free)> uncasedResult(
        explorer_i18n_load(Bridge::bytes(cjkSettings), Bridge::bytes(uncasedDirectory), qtSortCatalogNames, qtCompareCatalogNames,
                           qtCatalogNameMatches, qtCatalogNameDecode),
        &explorer_backend_utility_free);
    QVERIFY(uncasedResult != nullptr);
    QCOMPARE(Bridge::projectJson(uncasedResult.get(), 0,
        explorer_backend_utility_node(uncasedResult.get(), 0)).toObject()
            .value(QStringLiteral("language")).toString(), QStringLiteral("あ"));
    QCOMPARE(qtCatalogSortCalls, 0);
    QCOMPARE(qtCatalogCompareCalls, 0);
    QCOMPARE(qtCatalogDecodeCalls, 0);
    QCOMPARE(qtCatalogMatchCalls, 0);
    QCOMPARE(uncasedQtExpected, QStringList({QStringLiteral("Alpha.json"), QStringLiteral("zeta.json"),
                                            QStringLiteral("あ.json"), QStringLiteral("猫.json"),
                                            QStringLiteral("가.json")}));

    // Differential Latin-1 coverage: exercise all of the interesting stable
    // simple-fold boundaries against Qt's actual ordering, including sharp s,
    // multiplication/division signs, and y-diaeresis.
    QVERIFY(root.mkdir(QStringLiteral("latin catalogs")));
    const QDir latin(root.filePath(QStringLiteral("latin catalogs")));
    const QStringList latinNames {QStringLiteral("Österreich.json"), QStringLiteral("Éclair.json"),
        QStringLiteral("Åland.json"), QStringLiteral("ßeta.json"), QStringLiteral("ÿpsilon.json"),
        QStringLiteral("×factor.json"), QStringLiteral("÷ratio.json"), QStringLiteral("Alpha.json")};
    for (const auto &name : latinNames)
        QVERIFY(write(latin.filePath(name), QByteArrayLiteral("{\"translated\":true}")));
    auto latinQtExpected = latin.entryList({QStringLiteral("*.json")}, QDir::Files);
    std::sort(latinQtExpected.begin(), latinQtExpected.end(), [](const QString &left, const QString &right) {
        return QString::compare(left, right, Qt::CaseInsensitive) < 0;
    });
    QCOMPARE(latinQtExpected, QStringList({QStringLiteral("Alpha.json"), QStringLiteral("×factor.json"),
        QStringLiteral("ßeta.json"), QStringLiteral("Åland.json"), QStringLiteral("Éclair.json"),
        QStringLiteral("Österreich.json"), QStringLiteral("÷ratio.json"), QStringLiteral("ÿpsilon.json")}));
    // Check every accepted Latin-1 scalar against the hand-bounded fold keys,
    // pairwise, using this Qt build as the differential oracle. U+00B5 is
    // excluded because its fold crosses into Greek; U+0178 is the one accepted
    // Latin Extended exception.
    QVector<ushort> latinScalars;
    for (ushort value = 0; value <= 0x7f; ++value)
        latinScalars.append(value);
    for (ushort value = 0x00a0; value <= 0x00ff; ++value) {
        if (value != 0x00b5)
            latinScalars.append(value);
    }
    latinScalars.append(0x0178);
    latinScalars.append(0x4e2d); // mixed ASCII/CJK keys
    const auto simpleFold = [](ushort value) {
        if ((value >= 0x0041 && value <= 0x005a)
            || (value >= 0x00c0 && value <= 0x00d6)
            || (value >= 0x00d8 && value <= 0x00de))
            return ushort(value + 0x20);
        if (value == 0x0178)
            return ushort(0x00ff);
        return value;
    };
    const auto sign = [](int value) { return (value > 0) - (value < 0); };
    for (const ushort left : std::as_const(latinScalars)) {
        for (const ushort right : std::as_const(latinScalars)) {
            const QString leftText{QChar(left)};
            const QString rightText{QChar(right)};
            QCOMPARE(sign(QString::compare(leftText, rightText, Qt::CaseInsensitive)),
                     sign(int(simpleFold(left)) - int(simpleFold(right))));
        }
    }
    // Compare mixed strings too: case-folding must preserve QString's
    // lexicographic UTF-16 order across Latin-1, ASCII, and uncased CJK.
    QStringList mixedNames;
    mixedNames.reserve(latinScalars.size() * 4);
    for (const ushort value : std::as_const(latinScalars)) {
        const QString scalar{QChar(value)};
        mixedNames.append(scalar);
        mixedNames.append(scalar + QStringLiteral("A"));
        mixedNames.append(QStringLiteral("z") + scalar);
        mixedNames.append(QStringLiteral("A") + scalar + QStringLiteral("中"));
    }
    const auto foldedKey = [&](const QString &text) {
        QVector<ushort> key;
        key.reserve(text.size());
        for (const QChar character : text)
            key.append(simpleFold(character.unicode()));
        return key;
    };
    for (const QString &left : std::as_const(mixedNames)) {
        for (const QString &right : std::as_const(mixedNames)) {
            const auto leftKey = foldedKey(left);
            const auto rightKey = foldedKey(right);
            const int keyOrder = std::lexicographical_compare(leftKey.cbegin(), leftKey.cend(),
                                                               rightKey.cbegin(), rightKey.cend()) ? -1
                : std::lexicographical_compare(rightKey.cbegin(), rightKey.cend(),
                                               leftKey.cbegin(), leftKey.cend()) ? 1 : 0;
            QCOMPARE(sign(QString::compare(left, right, Qt::CaseInsensitive)), keyOrder);
        }
    }
    qtCatalogSortCalls = 0;
    qtCatalogCompareCalls = 0;
    qtCatalogDecodeCalls = 0;
    qtCatalogMatchCalls = 0;
    const auto latinSettings = root.filePath(QStringLiteral("latin-settings.json")).toUtf8();
    QVERIFY(write(QString::fromUtf8(latinSettings), QByteArrayLiteral("{\"locale\":\"Åland\"}")));
    const auto latinDirectory = latin.path().toUtf8();
    const std::unique_ptr<ExplorerBackendUtility, decltype(&explorer_backend_utility_free)> latinResult(
        explorer_i18n_load(Bridge::bytes(latinSettings), Bridge::bytes(latinDirectory), qtSortCatalogNames, qtCompareCatalogNames,
                           qtCatalogNameMatches, qtCatalogNameDecode),
        &explorer_backend_utility_free);
    QVERIFY(latinResult != nullptr);
    QCOMPARE(Bridge::projectJson(latinResult.get(), 0,
        explorer_backend_utility_node(latinResult.get(), 0)).toObject()
            .value(QStringLiteral("language")).toString(), QStringLiteral("Åland"));
    QCOMPARE(qtCatalogSortCalls, 0);
    QCOMPARE(qtCatalogCompareCalls, 0);
    QCOMPARE(qtCatalogDecodeCalls, 0);
    QCOMPARE(qtCatalogMatchCalls, 0);

    // Case-fold collisions, including Unicode and ASCII mixed together, keep
    // Qt's comparator and therefore its tie order.
    QVERIFY(root.mkdir(QStringLiteral("latin collision catalogs")));
    const QDir latinCollision(root.filePath(QStringLiteral("latin collision catalogs")));
    for (const auto &name : {QStringLiteral("Éclair.json"), QStringLiteral("éclair.json"),
                             QStringLiteral("Alpha.json")})
        QVERIFY(write(latinCollision.filePath(name), QByteArrayLiteral("{}")));
    qtCatalogSortCalls = 0;
    qtCatalogCompareCalls = 0;
    const auto latinCollisionPath = latinCollision.path().toUtf8();
    const std::unique_ptr<ExplorerBackendUtility, decltype(&explorer_backend_utility_free)> latinCollisionResult(
        explorer_i18n_load(Bridge::bytes(latinSettings), Bridge::bytes(latinCollisionPath), qtSortCatalogNames, qtCompareCatalogNames,
                           qtCatalogNameMatches, qtCatalogNameDecode),
        &explorer_backend_utility_free);
    QVERIFY(latinCollisionResult != nullptr);
    QCOMPARE(qtCatalogSortCalls, 1);
    QVERIFY(qtCatalogCompareCalls > 0);

    QVERIFY(std::setlocale(LC_CTYPE, "C") != nullptr);
    qtCatalogSortCalls = 0;
    qtCatalogCompareCalls = 0;
    qtCatalogDecodeCalls = 0;
    qtCatalogMatchCalls = 0;
    const std::unique_ptr<ExplorerBackendUtility, decltype(&explorer_backend_utility_free)> cLocaleResult(
        explorer_i18n_load(Bridge::bytes(cjkSettings), Bridge::bytes(cjkDirectory), qtSortCatalogNames, qtCompareCatalogNames,
                           qtCatalogNameMatches, qtCatalogNameDecode),
        &explorer_backend_utility_free);
    QVERIFY(cLocaleResult != nullptr);
    QCOMPARE(qtCatalogSortCalls, 0);
#ifdef Q_OS_DARWIN
    QVERIFY(qtCatalogCompareCalls > 0);
    QVERIFY(qtCatalogDecodeCalls > 0);
    QVERIFY(qtCatalogMatchCalls > 0);
#else
    QCOMPARE(qtCatalogCompareCalls, 0);
    QCOMPARE(qtCatalogDecodeCalls, 0);
    QCOMPARE(qtCatalogMatchCalls, 0);
#endif

    // Even the same valid UTF-8 names must use QFile's local codec under C.
    qtCatalogSortCalls = 0;
    qtCatalogCompareCalls = 0;
    qtCatalogDecodeCalls = 0;
    qtCatalogMatchCalls = 0;
    const std::unique_ptr<ExplorerBackendUtility, decltype(&explorer_backend_utility_free)> uncasedCLocaleResult(
        explorer_i18n_load(Bridge::bytes(cjkSettings), Bridge::bytes(uncasedDirectory), qtSortCatalogNames, qtCompareCatalogNames,
                           qtCatalogNameMatches, qtCatalogNameDecode),
        &explorer_backend_utility_free);
    QVERIFY(uncasedCLocaleResult != nullptr);
    QCOMPARE(qtCatalogSortCalls, 0);
#ifdef Q_OS_DARWIN
    QVERIFY(qtCatalogCompareCalls > 0);
    QVERIFY(qtCatalogDecodeCalls > 0);
    QVERIFY(qtCatalogMatchCalls > 0);
#else
    QCOMPARE(qtCatalogCompareCalls, 0);
    QCOMPARE(qtCatalogDecodeCalls, 0);
    QCOMPARE(qtCatalogMatchCalls, 0);
#endif
    QVERIFY(std::setlocale(LC_CTYPE, previousLocale.constData()) != nullptr);

    const QByteArray beforeInvalidLocale = std::setlocale(LC_CTYPE, nullptr);
    const char *invalidUtf8Locale = std::setlocale(LC_CTYPE, "C.UTF-8");
    if (invalidUtf8Locale == nullptr)
        invalidUtf8Locale = std::setlocale(LC_CTYPE, "C.utf8");
    QVERIFY(invalidUtf8Locale != nullptr);
    const QByteArray utf8LocaleName(invalidUtf8Locale);

    // Qt's UTF-8 local decoder is the differential oracle for malformed names.
    // Cover every isolated high byte and representative invalid/truncated forms.
    for (int byte = 0x80; byte <= 0xff; ++byte)
        QCOMPARE(QFile::decodeName(QByteArray(1, char(byte))), QString(QChar(0xfffd)));
    const auto rustDecode = [](const QByteArray &input) {
        const ExplorerI18nRawName view {
            reinterpret_cast<const uint8_t *>(input.constData()), size_t(input.size())};
        const auto required = explorer_i18n_decode_utf8_catalog_name(view, nullptr, 0);
        QByteArray output;
        output.resize(qsizetype(required));
        const auto written = explorer_i18n_decode_utf8_catalog_name(
            view, reinterpret_cast<uint8_t *>(output.data()), size_t(output.size()));
        if (written != required)
            return QByteArray{};
        return output;
    };
    // Qt 6's Unix QFile decoder is UTF-8 even while LC_CTYPE is C. Compare
    // every two-byte input against Rust in both locale settings.
    QVERIFY(std::setlocale(LC_CTYPE, "C") != nullptr);
    const auto compareAllBytePairs = [&rustDecode] {
        for (int first = 0; first <= 0xff; ++first) {
            for (int second = 0; second <= 0xff; ++second) {
                const char pair[] {char(first), char(second)};
                const QByteArray input(pair, 2);
                QCOMPARE(rustDecode(input), QFile::decodeName(input).toUtf8());
            }
        }
    };
    compareAllBytePairs();
    QVERIFY(std::setlocale(LC_CTYPE, utf8LocaleName.constData()) != nullptr);
    compareAllBytePairs();
    const QList<QPair<QByteArray, QString>> malformedDecodeCases {
        {QByteArray::fromHex("c0af"), QStringLiteral("\ufffd\ufffd")},
        {QByteArray::fromHex("e228a1"), QStringLiteral("\ufffd(\ufffd")},
        {QByteArray::fromHex("c2"), QStringLiteral("\ufffd")},
        {QByteArray::fromHex("e282"), QStringLiteral("\ufffd\ufffd")},
        {QByteArray::fromHex("f09f92"), QStringLiteral("\ufffd\ufffd\ufffd")},
        {QByteArray::fromHex("f09080"), QStringLiteral("\ufffd\ufffd\ufffd")},
        {QByteArray::fromHex("eda080"), QStringLiteral("\ufffd\ufffd\ufffd")},
        {QByteArray::fromHex("f4908080"), QStringLiteral("\ufffd\ufffd\ufffd\ufffd")},
        {QByteArray::fromHex("e09fbf"), QStringLiteral("\ufffd\ufffd\ufffd")},
        {QByteArray::fromHex("e0a080"), QString::fromUcs4(U"\u0800")},
        {QByteArray::fromHex("ed9fbf"), QString::fromUcs4(U"\ud7ff")},
        {QByteArray::fromHex("ee8080"), QString::fromUcs4(U"\ue000")},
        {QByteArray::fromHex("efbfbf"), QString::fromUcs4(U"\uffff")},
        {QByteArray::fromHex("efbf"), QStringLiteral("\ufffd\ufffd")},
        {QByteArray::fromHex("f08fbfbf"), QStringLiteral("\ufffd\ufffd\ufffd\ufffd")},
        {QByteArray::fromHex("f0908080"), QString::fromUcs4(U"\U00010000")},
        {QByteArray::fromHex("f48fbfbf"), QString::fromUcs4(U"\U0010ffff")},
        {QByteArray::fromHex("f4908080"), QStringLiteral("\ufffd\ufffd\ufffd\ufffd")},
        {QByteArray::fromHex("f18080"), QStringLiteral("\ufffd\ufffd\ufffd")},
        {QByteArray::fromHex("f1"), QStringLiteral("\ufffd")},
        {QByteArray::fromHex("41ff42c3a9"), QStringLiteral("A\ufffdBé")},
        {QByteArray::fromHex("efbbbf78"), QStringLiteral("x")},
        {QByteArray::fromHex("78efbbbf79"), QStringLiteral("x\ufeffy")},
        {QByteArray::fromHex("efbbbfefbbbf"), QStringLiteral("\ufeff")},
        {QByteArray("plain\0text", 10), QStringLiteral("plain\0text")},
    };
    for (const auto &[input, expected] : malformedDecodeCases) {
        QVERIFY2(QFile::decodeName(input) == expected, input.toHex().constData());
        QCOMPARE(rustDecode(input), QFile::decodeName(input).toUtf8());
    }

    QVERIFY(root.mkdir(QStringLiteral("invalid catalogs")));
    const auto invalidCatalogPath = QFile::encodeName(root.filePath(QStringLiteral("invalid catalogs")))
        + QByteArrayLiteral("/bad") + QByteArray(1, char(0xff)) + QByteArrayLiteral(".json");
    const int invalidCatalogFd = ::open(invalidCatalogPath.constData(), O_WRONLY | O_CREAT | O_TRUNC, 0600);
    QVERIFY(invalidCatalogFd >= 0);
    QCOMPARE(::close(invalidCatalogFd), 0);
    const auto surrogateCatalogPath = QFile::encodeName(root.filePath(QStringLiteral("invalid catalogs")))
        + QByteArrayLiteral("/surrogate") + QByteArray::fromHex("eda080") + QByteArrayLiteral(".json");
    const int surrogateCatalogFd = ::open(surrogateCatalogPath.constData(), O_WRONLY | O_CREAT | O_TRUNC, 0600);
    QVERIFY(surrogateCatalogFd >= 0);
    QCOMPARE(::close(surrogateCatalogFd), 0);
    const auto invalidCatalogDirectory = root.filePath(QStringLiteral("invalid catalogs")).toUtf8();
    qtCatalogSortCalls = 0;
    qtCatalogCompareCalls = 0;
    qtCatalogDecodeCalls = 0;
    const std::unique_ptr<ExplorerBackendUtility, decltype(&explorer_backend_utility_free)> invalidNameResult(
        explorer_i18n_load(Bridge::bytes(tieSettings), Bridge::bytes(invalidCatalogDirectory),
                           qtSortCatalogNames, qtCompareCatalogNames, qtCatalogNameMatches, qtCatalogNameDecode),
        &explorer_backend_utility_free);
    QVERIFY(invalidNameResult != nullptr);
    QCOMPARE(qtCatalogSortCalls, 0);
    QVERIFY(qtCatalogCompareCalls > 0);
    QCOMPARE(qtCatalogDecodeCalls, 0);

    const QByteArray invalidPath = ordinaryPath + QByteArrayLiteral("/invalid")
        + QByteArray(1, char(0xff)) + QByteArrayLiteral(".json");
    const int invalidFd = ::open(invalidPath.constData(), O_WRONLY | O_CREAT | O_TRUNC, 0600);
    QVERIFY(invalidFd >= 0);
    const QByteArray invalidContents = QByteArrayLiteral("{\"ignored\":true}");
    QCOMPARE(::write(invalidFd, invalidContents.constData(), size_t(invalidContents.size())),
             ssize_t(invalidContents.size()));
    QCOMPARE(::close(invalidFd), 0);
    const auto invalidLocale = QStringLiteral("invalid\uFFFD");
    QVERIFY(write(ordinary.filePath(invalidLocale + QStringLiteral(".json")),
                  QByteArrayLiteral("{\"decoded\":true}")));
    const auto invalidCatalog = loadCatalog(ordinary, invalidLocale);
    QCOMPARE(invalidCatalog.value(QStringLiteral("language")).toString(), invalidLocale);
    QVERIFY(invalidCatalog.value(QStringLiteral("messages")).toObject()
            .value(QStringLiteral("decoded")).toBool());
    QVERIFY(!invalidCatalog.value(QStringLiteral("messages")).toObject()
            .contains(QStringLiteral("ignored")));
    QCOMPARE(::unlink(invalidPath.constData()), 0);
    QCOMPARE(loadCatalog(ordinary, QStringLiteral("pt-br")).value(QStringLiteral("language")).toString(),
             QStringLiteral("pt_BR"));
    QVERIFY(std::setlocale(LC_CTYPE, beforeInvalidLocale.constData()) != nullptr);

    QVERIFY(root.mkdir(QStringLiteral("ties")));
    const QDir ties(root.filePath(QStringLiteral("ties")));
    for (int mask = 0; mask < 20; ++mask) {
        QString stem = QStringLiteral("abcdef");
        for (int bit = 0; bit < 5; ++bit) {
            if ((mask & (1 << bit)) != 0)
                stem[bit] = stem.at(bit).toUpper();
        }
        QVERIFY(write(ties.filePath(stem + QStringLiteral(".json")),
                      QByteArrayLiteral("{\"winner\":true}")));
    }
    const auto tiesPath = ties.path().toUtf8();
    const auto tieViews = qtCatalogNames(Bridge::bytes(tiesPath));
    QVERIFY(tieViews.len > 16);
    const auto firstQtTie = Bridge::string(tieViews.items[0]);
    const auto selectedTie = loadCatalog(ties, QStringLiteral("abcdef"));
    QCOMPARE(selectedTie.value(QStringLiteral("language")).toString(), firstQtTie);

    const auto missingPath = root.filePath(QStringLiteral("missing-catalog-directory")).toUtf8();
    const auto settingsPath = root.filePath(QStringLiteral("ordinary-settings.json")).toUtf8();
    const std::unique_ptr<ExplorerBackendUtility, decltype(&explorer_backend_utility_free)> missing(
        explorer_i18n_load(Bridge::bytes(settingsPath), Bridge::bytes(missingPath),
                           qtSortCatalogNames, qtCompareCatalogNames, qtCatalogNameMatches, qtCatalogNameDecode),
        &explorer_backend_utility_free);
    QVERIFY(missing != nullptr);
    const auto missingObject = Bridge::projectJson(missing.get(), 0,
        explorer_backend_utility_node(missing.get(), 0)).toObject();
    QCOMPARE(missingObject.value(QStringLiteral("language")).toString(), QStringLiteral("en_US"));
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
