#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QDateTime>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QPointer>
#include <QtTest>

#include "controllers/explorer_settings_controller.h"
#include "controllers/sidebar_favorites_controller.h"
#include "models/sidebar_favorites_model.h"
#include "services/settings_service.h"

using namespace Astrea::Explorer::Native::Backend;
using namespace Astrea::Explorer::Native::Services;

class SidebarFavoritesControllerTest final : public QObject
{
    Q_OBJECT

private slots:
    void loadsPersistedCustomFavoritesAndHiddenDefaults();
    void hidesAndRestoresDefaultFavorites();
    void rejectsDuplicateAndInvalidPins();
    void removesCustomFavoritesAndPreservesOrder();
    void dragCancelRestoresOriginalOrder();
    void dragCommitPersistsExactlyOnce();
    void filtersHiddenDefaultsFromProvidedItems();
    void deduplicatesXdgPathsWithoutShiftingMetadata();
    void preservesDistinctXdgMetadata();
    void refreshesUserDirectoriesWithQtUtf8Decoding();
    void preservesLegacyFieldConversionsAndExtraMetadata();
    void preservesMetadataWhenReorderingAndRemoving();
    void filtersWithoutConvertingProvidedVariantValues();
    void noOpDragDoesNotPersistAndSettingsUpdatesCancelDrag();
    void reentrantSettingsChangeDuringCommitIsNotOverwritten();
    void reentrantDragDuringCommitDoesNotReplaceOuterOperation();
    void directModelDragDuringCommitRemainsActive();
    void reentrantCommitDoesNotClearOuterCommitGuard();
    void controllerDestructionDuringCommitSignalIsSafe();
    void modelDestructionDuringCommitSignalIsSafe();
    void reentrantCommitAfterModelDestructionIsRejectedSafely();
    void revisionAdvancesForEachSettingsNotificationIncludingNestedChanges();
};

class HomeEnvironmentGuard final
{
public:
    explicit HomeEnvironmentGuard(const QString &home)
        : m_hadHome(qEnvironmentVariableIsSet("HOME"))
        , m_previousHome(qgetenv("HOME"))
    {
        qputenv("HOME", home.toUtf8());
    }

    ~HomeEnvironmentGuard()
    {
        if (m_hadHome) {
            qputenv("HOME", m_previousHome);
        } else {
            qunsetenv("HOME");
        }
    }

private:
    bool m_hadHome = false;
    QByteArray m_previousHome;
};

SettingsService settingsAt(const QTemporaryDir &directory)
{
    return SettingsService(QDir(directory.path()).filePath(QStringLiteral("explorer.conf")));
}

QString pathAt(const QVariantList &items, int index)
{
    return items.at(index).toMap().value(QStringLiteral("path")).toString();
}

QVariantMap itemAtPath(const QVariantList &items, const QString &path)
{
    for (const QVariant &value : items) {
        const QVariantMap item = value.toMap();
        if (item.value(QStringLiteral("path")).toString() == path) {
            return item;
        }
    }
    return {};
}

bool writeUserDirs(const QString &home, const QByteArray &contents)
{
    if (!QDir().mkpath(QDir(home).filePath(QStringLiteral(".config")))) {
        return false;
    }
    QFile file(QDir(home).filePath(QStringLiteral(".config/user-dirs.dirs")));
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) {
        return false;
    }
    return file.write(contents) == contents.size();
}

void SidebarFavoritesControllerTest::refreshesUserDirectoriesWithQtUtf8Decoding()
{
    QTemporaryDir home;
    HomeEnvironmentGuard homeGuard(home.path());
    QTemporaryDir settingsDirectory;
    SettingsService settings = settingsAt(settingsDirectory);
    ExplorerSettingsController settingsController(&settings);
    SidebarFavoritesController favorites(&settingsController);
    const QByteArray suffix = QByteArrayLiteral("Photo-") + QByteArray::fromHex("ff");
    const QByteArray contents = QByteArray::fromHex("efbbbf")
        + QByteArrayLiteral("XDG_DESKTOP_DIR=\"$HOME/") + suffix + QByteArrayLiteral("\"\n");
    QVERIFY(writeUserDirs(home.path(), contents));
    const auto expected = QDir(home.path()).filePath(QString::fromUtf8(suffix));
    QCOMPARE(favorites.defaultFavoritePaths().first(), expected);
    QVERIFY(writeUserDirs(home.path(), QByteArrayLiteral("XDG_DESKTOP_DIR=\"$HOME/Updated\"\n")));
    QCOMPARE(favorites.defaultFavoritePaths().first(), QDir(home.path()).filePath(QStringLiteral("Updated")));
}

void SidebarFavoritesControllerTest::loadsPersistedCustomFavoritesAndHiddenDefaults()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    SettingsService settings = settingsAt(directory);
    ExplorerSettings persisted;
    persisted.sidebarFavoritesJson = QStringLiteral(
        "[{\"path\":\"/custom/one\",\"label\":\"One\",\"icon\":\"folder\"}]");
    persisted.sidebarHiddenDefaultFavoritesJson = QStringLiteral("[\"%1\"]").arg(
        QDir::home().filePath(QStringLiteral("Desktop")));
    QVERIFY(settings.save(persisted));

    ExplorerSettingsController settingsController(&settings);
    SidebarFavoritesController favorites(&settingsController);

    QVERIFY(favorites.isFavorite(QStringLiteral("/custom/one")));
    QVERIFY(!favorites.favorites().isEmpty());
    QVERIFY(!favorites.isFavorite(QDir::home().filePath(QStringLiteral("Desktop"))));
}

void SidebarFavoritesControllerTest::hidesAndRestoresDefaultFavorites()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    SettingsService settings = settingsAt(directory);
    ExplorerSettingsController settingsController(&settings);
    SidebarFavoritesController favorites(&settingsController);
    const QString defaultPath = favorites.defaultFavoritePaths().constFirst();

    QVERIFY(favorites.isFavorite(defaultPath));
    favorites.remove(defaultPath);
    QVERIFY(!favorites.isFavorite(defaultPath));
    favorites.pin(defaultPath, QString(), QString());
    QVERIFY(favorites.isFavorite(defaultPath));
}

void SidebarFavoritesControllerTest::rejectsDuplicateAndInvalidPins()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    SettingsService settings = settingsAt(directory);
    ExplorerSettingsController settingsController(&settings);
    SidebarFavoritesController favorites(&settingsController);

    QVERIFY(!favorites.canPin(QStringLiteral("relative/path")));
    QVERIFY(!favorites.canPin(QStringLiteral("trash://")));
    favorites.pin(QStringLiteral("/custom/one"), QStringLiteral("One"), QStringLiteral("folder"));
    const int revision = favorites.revision();
    favorites.pin(QStringLiteral("/custom/one"), QStringLiteral("Duplicate"), QStringLiteral("other"));
    QCOMPARE(favorites.revision(), revision);
    const int customIndex = favorites.favorites().indexOf(
        QVariantMap {{QStringLiteral("path"), QStringLiteral("/custom/one")},
                     {QStringLiteral("label"), QStringLiteral("One")},
                     {QStringLiteral("icon"), QStringLiteral("folder")}});
    QVERIFY(customIndex >= 0);
}

void SidebarFavoritesControllerTest::removesCustomFavoritesAndPreservesOrder()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    SettingsService settings = settingsAt(directory);
    ExplorerSettings persisted;
    persisted.sidebarFavoritesJson = QStringLiteral(
        "[{\"path\":\"/custom/one\"},{\"path\":\"/custom/two\"}]");
    QVERIFY(settings.save(persisted));
    ExplorerSettingsController settingsController(&settings);
    SidebarFavoritesController favorites(&settingsController);

    QCOMPARE(pathAt(favorites.favorites(), 0), QStringLiteral("/custom/one"));
    QCOMPARE(pathAt(favorites.favorites(), 1), QStringLiteral("/custom/two"));
    favorites.remove(QStringLiteral("/custom/one"));
    QCOMPARE(pathAt(favorites.favorites(), 0), QStringLiteral("/custom/two"));
}

void SidebarFavoritesControllerTest::dragCancelRestoresOriginalOrder()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    SettingsService settings = settingsAt(directory);
    ExplorerSettings persisted;
    persisted.sidebarFavoritesJson = QStringLiteral(
        "[{\"path\":\"/custom/one\"},{\"path\":\"/custom/two\"},{\"path\":\"/custom/three\"}]");
    QVERIFY(settings.save(persisted));
    ExplorerSettingsController settingsController(&settings);
    SidebarFavoritesController favorites(&settingsController);

    QVERIFY(favorites.beginDrag(QStringLiteral("/custom/one")));
    QVERIFY(favorites.previewMove(QStringLiteral("/custom/one"), 2));
    favorites.cancelDrag();
    QCOMPARE(pathAt(favorites.favorites(), 0), QStringLiteral("/custom/one"));
    QCOMPARE(pathAt(favorites.favorites(), 1), QStringLiteral("/custom/two"));
    QCOMPARE(pathAt(favorites.favorites(), 2), QStringLiteral("/custom/three"));
}

void SidebarFavoritesControllerTest::dragCommitPersistsExactlyOnce()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    SettingsService settings = settingsAt(directory);
    ExplorerSettings persisted;
    persisted.sidebarFavoritesJson = QStringLiteral(
        "[{\"path\":\"/custom/one\"},{\"path\":\"/custom/two\"},{\"path\":\"/custom/three\"}]");
    QVERIFY(settings.save(persisted));
    ExplorerSettingsController settingsController(&settings);
    SidebarFavoritesController favorites(&settingsController);
    QSignalSpy settingsSpy(
        &settingsController,
        &ExplorerSettingsController::sidebarFavoritesJsonChanged);

    QVERIFY(favorites.beginDrag(QStringLiteral("/custom/one")));
    QVERIFY(favorites.previewMove(QStringLiteral("/custom/one"), 2));
    QVERIFY(favorites.commitDrag());
    QCOMPARE(settingsSpy.count(), 1);
    QCOMPARE(pathAt(favorites.favorites(), 0), QStringLiteral("/custom/two"));
    QCOMPARE(pathAt(favorites.favorites(), 2), QStringLiteral("/custom/one"));
}

void SidebarFavoritesControllerTest::filtersHiddenDefaultsFromProvidedItems()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    SettingsService settings = settingsAt(directory);
    ExplorerSettings persisted;
    const QString hiddenPath = QDir::home().filePath(QStringLiteral("Desktop"));
    persisted.sidebarHiddenDefaultFavoritesJson = QStringLiteral("[\"%1\"]").arg(hiddenPath);
    QVERIFY(settings.save(persisted));

    ExplorerSettingsController settingsController(&settings);
    SidebarFavoritesController favorites(&settingsController);
    QVariantMap hiddenItem;
    hiddenItem.insert(QStringLiteral("path"), hiddenPath);
    QVariantMap visibleItem;
    visibleItem.insert(QStringLiteral("path"), QStringLiteral("/custom/visible"));

    const QVariantList filtered = favorites.visibleDefaults({hiddenItem, visibleItem});
    QCOMPARE(filtered.size(), 1);
    QCOMPARE(pathAt(filtered, 0), QStringLiteral("/custom/visible"));
}

void SidebarFavoritesControllerTest::deduplicatesXdgPathsWithoutShiftingMetadata()
{
    QTemporaryDir home;
    QVERIFY(home.isValid());
    HomeEnvironmentGuard homeGuard(home.path());
    QVERIFY(writeUserDirs(
        home.path(),
        QByteArrayLiteral(
            "XDG_DESKTOP_DIR=\"$HOME\"\n"
            "XDG_DOCUMENTS_DIR=\"$HOME\"\n"
            "XDG_DOWNLOAD_DIR=\"$HOME/Downloads\"\n"
            "XDG_PICTURES_DIR=\"$HOME/Pictures\"\n"
            "XDG_MUSIC_DIR=\"$HOME/Music\"\n"
            "XDG_VIDEOS_DIR=\"$HOME/Videos\"\n"
            "XDG_PUBLICSHARE_DIR=\"$HOME/Public\"\n"
            "XDG_TEMPLATES_DIR=\"$HOME/Templates\"\n")));

    QTemporaryDir settingsDirectory;
    QVERIFY(settingsDirectory.isValid());
    SettingsService settings = settingsAt(settingsDirectory);
    ExplorerSettingsController settingsController(&settings);
    SidebarFavoritesController favorites(&settingsController);

    const QString homePath = QDir::cleanPath(home.path());
    const QStringList expectedPaths {
        homePath,
        QDir(homePath).filePath(QStringLiteral("Downloads")),
        QDir(homePath).filePath(QStringLiteral("Pictures")),
        QDir(homePath).filePath(QStringLiteral("Music")),
        QDir(homePath).filePath(QStringLiteral("Videos")),
        QDir(homePath).filePath(QStringLiteral("Public")),
        QDir(homePath).filePath(QStringLiteral("Templates")),
    };
    QCOMPARE(favorites.defaultFavoritePaths(), expectedPaths);

    const QVariantList items = favorites.favorites();
    QCOMPARE(items.size(), expectedPaths.size());

    const QVariantMap desktop = itemAtPath(items, homePath);
    QCOMPARE(desktop.value(QStringLiteral("label")).toString(), QStringLiteral("Desktop"));
    QCOMPARE(desktop.value(QStringLiteral("icon")).toString(), QStringLiteral("user-desktop"));
    QCOMPARE(desktop.value(QStringLiteral("id")).toString(), QStringLiteral("builtin:0"));

    const QString downloadsPath = QDir(homePath).filePath(QStringLiteral("Downloads"));
    const QVariantMap downloads = itemAtPath(items, downloadsPath);
    QCOMPARE(downloads.value(QStringLiteral("label")).toString(), QStringLiteral("Downloads"));
    QCOMPARE(downloads.value(QStringLiteral("icon")).toString(), QStringLiteral("folder-download"));
    QCOMPARE(downloads.value(QStringLiteral("id")).toString(), QStringLiteral("builtin:2"));

    const QString picturesPath = QDir(homePath).filePath(QStringLiteral("Pictures"));
    const QVariantMap pictures = itemAtPath(items, picturesPath);
    QCOMPARE(pictures.value(QStringLiteral("label")).toString(), QStringLiteral("Pictures"));
    QCOMPARE(pictures.value(QStringLiteral("icon")).toString(), QStringLiteral("folder-pictures"));
    QCOMPARE(pictures.value(QStringLiteral("id")).toString(), QStringLiteral("builtin:3"));
}

void SidebarFavoritesControllerTest::preservesDistinctXdgMetadata()
{
    QTemporaryDir home;
    QVERIFY(home.isValid());
    HomeEnvironmentGuard homeGuard(home.path());
    QVERIFY(writeUserDirs(
        home.path(),
        QByteArrayLiteral(
            "XDG_DESKTOP_DIR=\"$HOME/Desktop\"\n"
            "XDG_DOCUMENTS_DIR=\"$HOME/Documents\"\n"
            "XDG_DOWNLOAD_DIR=\"$HOME/Downloads\"\n"
            "XDG_PICTURES_DIR=\"$HOME/Pictures\"\n"
            "XDG_MUSIC_DIR=\"$HOME/Music\"\n"
            "XDG_VIDEOS_DIR=\"$HOME/Videos\"\n"
            "XDG_PUBLICSHARE_DIR=\"$HOME/Public\"\n"
            "XDG_TEMPLATES_DIR=\"$HOME/Templates\"\n")));

    QTemporaryDir settingsDirectory;
    QVERIFY(settingsDirectory.isValid());
    SettingsService settings = settingsAt(settingsDirectory);
    ExplorerSettingsController settingsController(&settings);
    SidebarFavoritesController favorites(&settingsController);

    const QString homePath = QDir::cleanPath(home.path());
    const QStringList paths {
        QDir(homePath).filePath(QStringLiteral("Desktop")),
        QDir(homePath).filePath(QStringLiteral("Documents")),
        QDir(homePath).filePath(QStringLiteral("Downloads")),
        QDir(homePath).filePath(QStringLiteral("Pictures")),
        QDir(homePath).filePath(QStringLiteral("Music")),
        QDir(homePath).filePath(QStringLiteral("Videos")),
        QDir(homePath).filePath(QStringLiteral("Public")),
        QDir(homePath).filePath(QStringLiteral("Templates")),
    };
    const QStringList labels {
        QStringLiteral("Desktop"), QStringLiteral("Documents"), QStringLiteral("Downloads"),
        QStringLiteral("Pictures"), QStringLiteral("Music"), QStringLiteral("Videos"),
        QStringLiteral("Public"), QStringLiteral("Templates"),
    };
    const QStringList icons {
        QStringLiteral("user-desktop"), QStringLiteral("folder-documents"),
        QStringLiteral("folder-download"), QStringLiteral("folder-pictures"),
        QStringLiteral("folder-music"), QStringLiteral("folder-videos"),
        QStringLiteral("folder-publicshare"), QStringLiteral("folder-templates"),
    };

    QCOMPARE(favorites.defaultFavoritePaths(), paths);
    const QVariantList items = favorites.favorites();
    QCOMPARE(items.size(), paths.size());
    for (int index = 0; index < paths.size(); ++index) {
        const QVariantMap item = itemAtPath(items, paths.at(index));
        QCOMPARE(item.value(QStringLiteral("label")).toString(), labels.at(index));
        QCOMPARE(item.value(QStringLiteral("icon")).toString(), icons.at(index));
        QCOMPARE(item.value(QStringLiteral("id")).toString(), QStringLiteral("builtin:%1").arg(index));
    }
}

void SidebarFavoritesControllerTest::preservesLegacyFieldConversionsAndExtraMetadata()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    SettingsService settings = settingsAt(directory);
    ExplorerSettingsController settingsController(&settings);
    const QString saved = QStringLiteral(
        "[\"/custom/a/../one\",{\"path\":\"/custom/one\",\"label\":\"ignored\"},"
        "{\"path\":1.23456789012345,\"label\":false,\"icon\":42,\"extra\":{\"nested\":[true,3]}},"
        "{\"path\":\"relative/../literal\",\"label\":[],\"icon\":null},false,{},\"\"]");
    settingsController.setSidebarFavoritesJson(saved);
    SidebarFavoritesController favorites(&settingsController);
    const auto items = favorites.favorites();
    QCOMPARE(pathAt(items, 0), QStringLiteral("/custom/one"));
    QCOMPARE(items.at(0).toMap().value(QStringLiteral("label")).toString(), QStringLiteral("one"));
    auto expected = QJsonDocument::fromJson(saved.toUtf8()).array().at(2).toObject().toVariantMap();
    expected.insert(QStringLiteral("path"), expected.value(QStringLiteral("path")).toString());
    QCOMPARE(items.at(1).toMap(), expected);
    QCOMPARE(pathAt(items, 2), QStringLiteral("relative/../literal"));
    QCOMPARE(items.at(2).toMap().value(QStringLiteral("label")).toString(), QStringLiteral("literal"));
    QCOMPARE(items.at(2).toMap().value(QStringLiteral("icon")).toString(), QStringLiteral("inode-directory"));
    QVERIFY(favorites.isFavorite(QStringLiteral("relative/../literal")));
    QVERIFY(!favorites.canPin(QStringLiteral("relative/../literal")));
}

void SidebarFavoritesControllerTest::preservesMetadataWhenReorderingAndRemoving()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    SettingsService settings = settingsAt(directory);
    ExplorerSettingsController settingsController(&settings);
    settingsController.setSidebarFavoritesJson(QStringLiteral(
        "[{\"path\":\"/custom/one\",\"label\":\"One\",\"extra\":{\"写真\":[1,true]}},"
        "{\"path\":\"/custom/two\",\"label\":\"Two\"}]") );
    SidebarFavoritesController favorites(&settingsController);
    const auto original = itemAtPath(favorites.favorites(), QStringLiteral("/custom/one"));
    QSignalSpy writes(&settingsController, &ExplorerSettingsController::sidebarFavoritesJsonChanged);
    favorites.move(QStringLiteral("/custom/one"), 1);
    QCOMPARE(writes.count(), 1);
    QCOMPARE(pathAt(favorites.favorites(), 1), QStringLiteral("/custom/one"));
    favorites.remove(QStringLiteral("/custom/two"));
    QCOMPARE(writes.count(), 2);
    QCOMPARE(itemAtPath(favorites.favorites(), QStringLiteral("/custom/one")), original);
    QCOMPARE(settingsController.sidebarFavoritesJson().toUtf8(),
        QJsonDocument::fromJson(settingsController.sidebarFavoritesJson().toUtf8()).toJson(QJsonDocument::Compact));
}

void SidebarFavoritesControllerTest::filtersWithoutConvertingProvidedVariantValues()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    SettingsService settings = settingsAt(directory);
    ExplorerSettingsController settingsController(&settings);
    settingsController.setSidebarHiddenDefaultFavoritesJson(QStringLiteral("[\"/hidden/./folder\",\"\"]"));
    SidebarFavoritesController favorites(&settingsController);
    const QVariantMap keep {{QStringLiteral("path"), QStringLiteral("/visible")},
        {QStringLiteral("nativeDate"), QDateTime::fromSecsSinceEpoch(123)},
        {QStringLiteral("bytes"), QByteArray("native")}};
    const QVariantMap hide {{QStringLiteral("path"), QStringLiteral("/hidden/folder")}};
    QCOMPARE(favorites.visibleDefaults({hide, keep, QStringLiteral("not a map")}), QVariantList({keep}));
}

void SidebarFavoritesControllerTest::noOpDragDoesNotPersistAndSettingsUpdatesCancelDrag()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    SettingsService settings = settingsAt(directory);
    ExplorerSettingsController settingsController(&settings);
    settingsController.setSidebarFavoritesJson(QStringLiteral("[\"/custom/one\",\"/custom/two\"]"));
    SidebarFavoritesController favorites(&settingsController);
    QSignalSpy writes(&settingsController, &ExplorerSettingsController::sidebarFavoritesJsonChanged);
    QVERIFY(favorites.beginDrag(QStringLiteral("/custom/one")));
    QVERIFY(!favorites.commitDrag());
    QCOMPARE(writes.count(), 0);
    QVERIFY(favorites.beginDrag(QStringLiteral("/custom/one")));
    QVERIFY(favorites.previewMove(QStringLiteral("/custom/one"), 1));
    settingsController.setSidebarFavoritesJson(QStringLiteral("[\"/custom/replaced\"]"));
    QVERIFY(!favorites.commitDrag());
    QCOMPARE(writes.count(), 1);
    QCOMPARE(pathAt(favorites.favorites(), 0), QStringLiteral("/custom/replaced"));
    const auto model = qobject_cast<SidebarFavoritesModel *>(favorites.model());
    QVERIFY(model);
    QVERIFY(!model->dragActive());
    QCOMPARE(pathAt(model->items(), 0), QStringLiteral("/custom/replaced"));
}

void SidebarFavoritesControllerTest::reentrantSettingsChangeDuringCommitIsNotOverwritten()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    SettingsService settings = settingsAt(directory);
    ExplorerSettingsController settingsController(&settings);
    const QString original = QStringLiteral("[\"/custom/one\",\"/custom/two\"]");
    const QString replacement = QStringLiteral("[\"/custom/replaced\"]");
    settingsController.setSidebarFavoritesJson(original);
    SidebarFavoritesController favorites(&settingsController);
    auto *model = qobject_cast<SidebarFavoritesModel *>(favorites.model());
    QVERIFY(model);

    QVERIFY(favorites.beginDrag(QStringLiteral("/custom/one")));
    QVERIFY(favorites.previewMove(QStringLiteral("/custom/one"), 1));
    connect(model, &SidebarFavoritesModel::dragActiveChanged, &favorites,
            [&settingsController, replacement] {
                settingsController.setSidebarFavoritesJson(replacement);
            }, Qt::SingleShotConnection);

    QVERIFY(!favorites.commitDrag());
    QCOMPARE(settingsController.sidebarFavoritesJson(), replacement);
    QCOMPARE(pathAt(favorites.favorites(), 0), QStringLiteral("/custom/replaced"));
}

void SidebarFavoritesControllerTest::reentrantDragDuringCommitDoesNotReplaceOuterOperation()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    SettingsService settings = settingsAt(directory);
    ExplorerSettingsController settingsController(&settings);
    settingsController.setSidebarFavoritesJson(
        QStringLiteral("[\"/custom/one\",\"/custom/two\",\"/custom/three\"]"));
    SidebarFavoritesController favorites(&settingsController);
    auto *model = qobject_cast<SidebarFavoritesModel *>(favorites.model());
    QVERIFY(model);

    QVERIFY(favorites.beginDrag(QStringLiteral("/custom/one")));
    QVERIFY(favorites.previewMove(QStringLiteral("/custom/one"), 2));
    bool nestedDragStarted = true;
    connect(model, &SidebarFavoritesModel::dragActiveChanged, &favorites,
            [&favorites, &nestedDragStarted] {
                nestedDragStarted = favorites.beginDrag(QStringLiteral("/custom/two"));
                if (nestedDragStarted)
                    favorites.previewMove(QStringLiteral("/custom/two"), 0);
            }, Qt::SingleShotConnection);

    QVERIFY(favorites.commitDrag());
    QVERIFY(!nestedDragStarted);
    QVERIFY(settingsController.sidebarFavoritesJson().contains(QStringLiteral("/custom/one")));
    QVERIFY(settingsController.sidebarFavoritesJson().contains(QStringLiteral("/custom/two")));
    QCOMPARE(pathAt(favorites.favorites(), 0), QStringLiteral("/custom/two"));
    QCOMPARE(pathAt(favorites.favorites(), 1), QStringLiteral("/custom/three"));
    QCOMPARE(pathAt(favorites.favorites(), 2), QStringLiteral("/custom/one"));
    QVERIFY(!model->dragActive());
}

void SidebarFavoritesControllerTest::directModelDragDuringCommitRemainsActive()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    SettingsService settings = settingsAt(directory);
    ExplorerSettingsController settingsController(&settings);
    const QString original = QStringLiteral("[\"/custom/one\",\"/custom/two\",\"/custom/three\"]");
    settingsController.setSidebarFavoritesJson(original);
    SidebarFavoritesController favorites(&settingsController);
    auto *model = qobject_cast<SidebarFavoritesModel *>(favorites.model());
    QVERIFY(model);
    QSignalSpy writes(&settingsController, &ExplorerSettingsController::sidebarFavoritesJsonChanged);

    QVERIFY(favorites.beginDrag(QStringLiteral("/custom/one")));
    QVERIFY(favorites.previewMove(QStringLiteral("/custom/one"), 2));
    bool nestedDragStarted = false;
    connect(model, &SidebarFavoritesModel::dragActiveChanged, &favorites,
            [model, &nestedDragStarted] {
                nestedDragStarted = model->beginDrag(QStringLiteral("/custom/two"));
                if (nestedDragStarted)
                    model->moveFavorite(QStringLiteral("/custom/two"), 2);
            }, Qt::SingleShotConnection);

    QVERIFY(!favorites.commitDrag());
    QVERIFY(nestedDragStarted);
    QVERIFY(model->dragActive());
    QCOMPARE(writes.count(), 0);
    QCOMPARE(settingsController.sidebarFavoritesJson(), original);
    QCOMPARE(pathAt(model->items(), 0), QStringLiteral("/custom/three"));
    QCOMPARE(pathAt(model->items(), 2), QStringLiteral("/custom/two"));

    QVERIFY(favorites.commitDrag());
    QCOMPARE(pathAt(favorites.favorites(), 0), QStringLiteral("/custom/three"));
    QCOMPARE(pathAt(favorites.favorites(), 2), QStringLiteral("/custom/two"));
}

void SidebarFavoritesControllerTest::reentrantCommitDoesNotClearOuterCommitGuard()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    SettingsService settings = settingsAt(directory);
    ExplorerSettingsController settingsController(&settings);
    const QString original = QStringLiteral("[\"/custom/one\",\"/custom/two\",\"/custom/three\"]");
    settingsController.setSidebarFavoritesJson(original);
    SidebarFavoritesController favorites(&settingsController);
    auto *model = qobject_cast<SidebarFavoritesModel *>(favorites.model());
    QVERIFY(model);
    QSignalSpy writes(&settingsController, &ExplorerSettingsController::sidebarFavoritesJsonChanged);

    QVERIFY(favorites.beginDrag(QStringLiteral("/custom/one")));
    QVERIFY(favorites.previewMove(QStringLiteral("/custom/one"), 2));
    bool nestedDragStarted = false;
    bool nestedCommitAccepted = true;
    connect(model, &SidebarFavoritesModel::dragActiveChanged, &favorites,
            [&favorites, model, &nestedDragStarted, &nestedCommitAccepted] {
                nestedDragStarted = model->beginDrag(QStringLiteral("/custom/two"));
                if (nestedDragStarted) {
                    model->moveFavorite(QStringLiteral("/custom/two"), 2);
                    nestedCommitAccepted = favorites.commitDrag();
                }
            }, Qt::SingleShotConnection);

    QVERIFY(!favorites.commitDrag());
    QVERIFY(nestedDragStarted);
    QVERIFY(!nestedCommitAccepted);
    QVERIFY(model->dragActive());
    QCOMPARE(writes.count(), 0);
    QCOMPARE(settingsController.sidebarFavoritesJson(), original);
    QVERIFY(favorites.commitDrag());
    QVERIFY(!model->dragActive());
    QCOMPARE(pathAt(favorites.favorites(), 0), QStringLiteral("/custom/three"));
    QCOMPARE(pathAt(favorites.favorites(), 2), QStringLiteral("/custom/two"));
}

void SidebarFavoritesControllerTest::controllerDestructionDuringCommitSignalIsSafe()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    SettingsService settings = settingsAt(directory);
    ExplorerSettingsController settingsController(&settings);
    settingsController.setSidebarFavoritesJson(QStringLiteral("[\"/custom/one\",\"/custom/two\"]"));
    auto *favorites = new SidebarFavoritesController(&settingsController);
    QPointer<SidebarFavoritesController> guard(favorites);
    auto *model = qobject_cast<SidebarFavoritesModel *>(favorites->model());
    QVERIFY(model);
    QVERIFY(favorites->beginDrag(QStringLiteral("/custom/one")));
    QVERIFY(favorites->previewMove(QStringLiteral("/custom/one"), 1));
    connect(model, &SidebarFavoritesModel::dragActiveChanged, model,
            [favorites] { delete favorites; }, Qt::SingleShotConnection);

    QVERIFY(!favorites->commitDrag());
    QVERIFY(guard.isNull());
    QCOMPARE(settingsController.sidebarFavoritesJson(),
             QStringLiteral("[\"/custom/one\",\"/custom/two\"]"));
}

void SidebarFavoritesControllerTest::modelDestructionDuringCommitSignalIsSafe()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    SettingsService settings = settingsAt(directory);
    ExplorerSettingsController settingsController(&settings);
    const QString original = QStringLiteral("[\"/custom/one\",\"/custom/two\"]");
    settingsController.setSidebarFavoritesJson(original);
    SidebarFavoritesController favorites(&settingsController);
    auto *model = qobject_cast<SidebarFavoritesModel *>(favorites.model());
    QVERIFY(model);
    QPointer<SidebarFavoritesModel> guard(model);
    QVERIFY(favorites.beginDrag(QStringLiteral("/custom/one")));
    QVERIFY(favorites.previewMove(QStringLiteral("/custom/one"), 1));
    connect(model, &SidebarFavoritesModel::dragActiveChanged, model,
            [model] { delete model; }, Qt::SingleShotConnection);

    QVERIFY(!favorites.commitDrag());
    QVERIFY(guard.isNull());
    QCOMPARE(settingsController.sidebarFavoritesJson(), original);
}

void SidebarFavoritesControllerTest::reentrantCommitAfterModelDestructionIsRejectedSafely()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    SettingsService settings = settingsAt(directory);
    ExplorerSettingsController settingsController(&settings);
    settingsController.setSidebarFavoritesJson(QStringLiteral("[\"/custom/one\",\"/custom/two\"]"));
    SidebarFavoritesController favorites(&settingsController);
    auto *model = qobject_cast<SidebarFavoritesModel *>(favorites.model());
    QVERIFY(model);
    QVERIFY(favorites.beginDrag(QStringLiteral("/custom/one")));
    QVERIFY(favorites.previewMove(QStringLiteral("/custom/one"), 1));

    bool nestedCommitAccepted = true;
    connect(model, &SidebarFavoritesModel::dragActiveChanged, model,
            [model, &favorites, &nestedCommitAccepted] {
                delete model;
                nestedCommitAccepted = favorites.commitDrag();
            }, Qt::SingleShotConnection);

    QVERIFY(!favorites.commitDrag());
    QVERIFY(!nestedCommitAccepted);
    QCOMPARE(settingsController.sidebarFavoritesJson(), QStringLiteral("[\"/custom/one\",\"/custom/two\"]"));
}

void SidebarFavoritesControllerTest::revisionAdvancesForEachSettingsNotificationIncludingNestedChanges()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    SettingsService settings = settingsAt(directory);
    ExplorerSettingsController settingsController(&settings);
    SidebarFavoritesController favorites(&settingsController);
    QCOMPARE(favorites.revision(), 0);

    bool nested = false;
    connect(&favorites, &SidebarFavoritesController::favoritesChanged, &favorites,
            [&favorites, &settingsController, &nested] {
                if (!nested) {
                    nested = true;
                    settingsController.setSidebarFavoritesJson(QStringLiteral("[\"/nested\"]"));
                }
            }, Qt::SingleShotConnection);
    settingsController.setSidebarHiddenDefaultFavoritesJson(QStringLiteral("[\"/hidden\"]"));
    QVERIFY(nested);
    QCOMPARE(favorites.revision(), 2);
}

QTEST_GUILESS_MAIN(SidebarFavoritesControllerTest)

#include "tst_sidebar_favorites_controller.moc"
