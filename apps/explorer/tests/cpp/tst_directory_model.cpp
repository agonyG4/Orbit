#include <QSignalSpy>
#include <QtTest>

#include "models/directory_model.h"

using namespace Astrea::Explorer::Native::Backend;

class DirectoryModelTest final : public QObject
{
    Q_OBJECT

private slots:
    void hydratedThumbnailRetainsItsActualCacheTier();
    void exposesLegacyRolesAndValues();
    void exposesQmlListModelCompatibility();
    void startsEmpty();
    void handlesTenThousandEntriesWithoutIncrementalSignals();
    void rejectsStaleGenerations();
    void acceptsSortOrderReplacement();
    void updatesOnlyMatchingPreview();
    void updatesMetadataWithoutResettingUnrelatedEntries();
    void metadataPatchKeepsQtConversionPresenceAndRoleOrder();
    void variantListConversionMatchesLegacyPolicy();
    void emitsSingleContentChangedForMetadataBatch();
    void exposesVisualMetadataRolesAndPartialUpdates();
    void removesPathsWithStableRowsAndGenerationChecks();
    void exposesRecentOnlyRoles();
    void looksUpEntryByPath();
    void sameIconMetadataDoesNotChangeIconRoles();
    void exactKeysAndDuplicatesKeepFirstUpdateAndRemoveAll();
    void preservesNativeUtf16PathIdentity();
    void resetNotificationsExposeConsistentRowsAndRejectNestedWrites();
    void removalNotificationsExposeCurrentIndexedRows();
    void metadataBatchStopsAfterSameGenerationReset();
    void previewDoesNotPublishContentForAReentrantReplacement();
};

DirectoryEntry makeEntry(
    const QString &name,
    const QString &path,
    bool isDirectory = false)
{
    DirectoryEntry entry;
    entry.fileName = name;
    entry.filePath = path;
    entry.fileUrl = QUrl::fromLocalFile(path);
    entry.fileIsDir = isDirectory;
    entry.fileExecutable = !isDirectory;
    entry.fileHidden = name.startsWith(QLatin1Char('.'));
    entry.fileSize = 42;
    entry.fileModified = QDateTime::fromMSecsSinceEpoch(1723265945000, QTimeZone::UTC);
    entry.fileKind = isDirectory ? QStringLiteral("Folder") : QStringLiteral("TXT");
    entry.fileIconName = QStringLiteral("text-x-generic");
    entry.filePreviewUrl = QUrl(QStringLiteral("file:///tmp/preview.png"));
    entry.fileRemote = true;
    entry.fileMetadataLimited = true;
    entry.fileFilesystem = QStringLiteral("fuse.test");
    return entry;
}

DirectoryEntry legacyVariantEntry(const QVariantMap &item)
{
    DirectoryEntry entry;
    entry.fileName = item.value(QStringLiteral("fileName")).toString();
    entry.filePath = item.value(QStringLiteral("filePath")).toString();
    const auto variantUrl = [](const QVariant &value) {
        if (value.canConvert<QUrl>()) {
            const QUrl url = value.toUrl();
            if (url.isValid() && !url.isEmpty()) return url;
        }
        return QUrl(value.toString());
    };
    const auto variantDateTime = [](const QVariant &value) {
        if (value.canConvert<QDateTime>()) {
            const QDateTime dateTime = value.toDateTime();
            if (dateTime.isValid()) return dateTime;
        }
        bool ok = false;
        const qint64 milliseconds = value.toLongLong(&ok);
        if (ok && milliseconds > 0) return QDateTime::fromMSecsSinceEpoch(milliseconds);
        return QDateTime::fromString(value.toString(), Qt::ISODate);
    };
    const auto variantStringList = [](const QVariant &value) {
        if (value.canConvert<QStringList>()) return value.toStringList();
        QStringList result;
        for (const QVariant &part : value.toList())
            if (part.metaType().id() == QMetaType::QString) result.append(part.toString());
        return result;
    };
    entry.fileUrl = item.contains(QStringLiteral("fileUrl"))
        ? variantUrl(item.value(QStringLiteral("fileUrl"))) : QUrl::fromLocalFile(entry.filePath);
    entry.fileIsDir = item.value(QStringLiteral("fileIsDir")).toBool();
    entry.fileExecutable = item.value(QStringLiteral("fileExecutable")).toBool();
    entry.fileHidden = item.value(QStringLiteral("fileHidden")).toBool();
    entry.fileSize = item.value(QStringLiteral("fileSize")).toLongLong();
    entry.fileModified = variantDateTime(item.value(QStringLiteral("fileModified")));
    entry.fileKind = item.value(QStringLiteral("fileKind")).toString();
    entry.filePreviewUrl = variantUrl(item.value(QStringLiteral("filePreviewUrl")));
    entry.filePreviewTier = item.value(QStringLiteral("filePreviewTier")).toString();
    entry.fileRemote = item.value(QStringLiteral("fileRemote")).toBool();
    entry.fileMetadataLimited = item.value(QStringLiteral("fileMetadataLimited")).toBool();
    entry.fileFilesystem = item.value(QStringLiteral("fileFilesystem")).toString();
    entry.lastAccessed = item.value(QStringLiteral("lastAccessed")).toLongLong();
    entry.recentSource = item.value(QStringLiteral("recentSource")).toString();
    entry.fileIconName = item.value(QStringLiteral("fileIconName")).toString();
    entry.fileIconNames = variantStringList(item.value(QStringLiteral("fileIconNames")));
    entry.fileIconFileUrl = item.contains(QStringLiteral("fileIconFileUrl"))
        ? variantUrl(item.value(QStringLiteral("fileIconFileUrl"))) : QUrl();
    entry.fileIconFileVersion = item.value(QStringLiteral("fileIconFileVersion")).toString();
    entry.fileEmblemNames = variantStringList(item.value(QStringLiteral("fileEmblemNames")));
    entry.fileIconMetadataReady = item.value(QStringLiteral("fileIconMetadataReady")).toBool();
    entry.fileIsSymlink = item.value(QStringLiteral("fileIsSymlink")).toBool();
    entry.fileSymlinkBroken = item.value(QStringLiteral("fileSymlinkBroken")).toBool();
    entry.trashItemId = item.value(QStringLiteral("trashItemId")).toString();
    entry.trashInfoPath = item.value(QStringLiteral("trashInfoPath")).toString();
    entry.trashLocationId = item.value(QStringLiteral("trashLocationId")).toString();
    entry.trashOriginalPath = item.value(QStringLiteral("trashOriginalPath")).toString();
    entry.trashDeletionDate = variantDateTime(item.value(QStringLiteral("trashDeletionDate")));
    entry.trashMountTopdir = item.value(QStringLiteral("trashMountTopdir")).toString();
    entry.trashAvailable = item.value(QStringLiteral("trashAvailable")).toBool();
    entry.trashOrphanState = item.value(QStringLiteral("trashOrphanState")).toString();
    return entry;
}

void DirectoryModelTest::exposesLegacyRolesAndValues()
{
    DirectoryModel model;
    const DirectoryEntry entry = makeEntry(
        QStringLiteral("photo #1.txt"),
        QStringLiteral("/tmp/example/photo #1.txt"));

    const QHash<int, QByteArray> roles = model.roleNames();
    const QList<QByteArray> expectedRoles = {
        QByteArrayLiteral("fileName"),
        QByteArrayLiteral("filePath"),
        QByteArrayLiteral("fileUrl"),
        QByteArrayLiteral("fileIsDir"),
        QByteArrayLiteral("fileExecutable"),
        QByteArrayLiteral("fileHidden"),
        QByteArrayLiteral("fileSize"),
        QByteArrayLiteral("fileModified"),
        QByteArrayLiteral("fileKind"),
        QByteArrayLiteral("filePreviewUrl"),
        QByteArrayLiteral("fileRemote"),
        QByteArrayLiteral("fileMetadataLimited"),
        QByteArrayLiteral("fileFilesystem"),
        QByteArrayLiteral("lastAccessed"),
        QByteArrayLiteral("recentSource"),
        QByteArrayLiteral("fileIconName"),
        QByteArrayLiteral("fileIconNames"),
        QByteArrayLiteral("fileIconFileUrl"),
        QByteArrayLiteral("fileIconFileVersion"),
        QByteArrayLiteral("fileEmblemNames"),
        QByteArrayLiteral("fileIconMetadataReady"),
        QByteArrayLiteral("fileIsSymlink"),
        QByteArrayLiteral("fileSymlinkBroken"),
        QByteArrayLiteral("trashItemId"),
        QByteArrayLiteral("trashInfoPath"),
        QByteArrayLiteral("trashLocationId"),
        QByteArrayLiteral("trashOriginalPath"),
        QByteArrayLiteral("trashDeletionDate"),
        QByteArrayLiteral("trashMountTopdir"),
        QByteArrayLiteral("trashAvailable"),
        QByteArrayLiteral("trashOrphanState"),
    };
    QCOMPARE(roles.size(), expectedRoles.size());
    for (const QByteArray &roleName : expectedRoles) {
        QVERIFY(roles.values().contains(roleName));
    }

    QVERIFY(model.applyEntries({entry}, 1));
    const QModelIndex index = model.index(0, 0);
    QCOMPARE(model.data(index, DirectoryModel::FileNameRole).toString(), entry.fileName);
    QCOMPARE(model.data(index, DirectoryModel::FilePathRole).toString(), entry.filePath);
    QCOMPARE(model.data(index, DirectoryModel::FileUrlRole).toUrl(), entry.fileUrl);
    QCOMPARE(model.data(index, DirectoryModel::FileIsDirRole).toBool(), entry.fileIsDir);
    QCOMPARE(model.data(index, DirectoryModel::FileExecutableRole).toBool(), entry.fileExecutable);
    QCOMPARE(model.data(index, DirectoryModel::FileHiddenRole).toBool(), entry.fileHidden);
    QCOMPARE(model.data(index, DirectoryModel::FileSizeRole).toLongLong(), entry.fileSize);
    QCOMPARE(model.data(index, DirectoryModel::FileModifiedRole).toDateTime(), entry.fileModified);
    QCOMPARE(model.data(index, DirectoryModel::FileKindRole).toString(), entry.fileKind);
    QCOMPARE(model.data(index, DirectoryModel::FileIconNameRole).toString(), entry.fileIconName);
    QCOMPARE(model.data(index, DirectoryModel::FilePreviewUrlRole).toUrl(), entry.filePreviewUrl);
    QCOMPARE(model.data(index, DirectoryModel::FileRemoteRole).toBool(), entry.fileRemote);
    QCOMPARE(
        model.data(index, DirectoryModel::FileMetadataLimitedRole).toBool(),
        entry.fileMetadataLimited);
    QCOMPARE(
        model.data(index, DirectoryModel::FileFilesystemRole).toString(),
        entry.fileFilesystem);
}

void DirectoryModelTest::startsEmpty()
{
    DirectoryModel model;

    QCOMPARE(model.rowCount(), 0);
    QVERIFY(model.paths().isEmpty());
    QVERIFY(!model.data(QModelIndex(), DirectoryModel::FileNameRole).isValid());
}

void DirectoryModelTest::exposesQmlListModelCompatibility()
{
    DirectoryModel model;
    const DirectoryEntry first = makeEntry(
        QStringLiteral("first.txt"),
        QStringLiteral("/tmp/first.txt"));
    const DirectoryEntry second = makeEntry(
        QStringLiteral("second"),
        QStringLiteral("/tmp/second"),
        true);

    QSignalSpy countSpy(&model, &DirectoryModel::countChanged);
    QVERIFY(model.applyEntries({first, second}, 1));

    QCOMPARE(model.count(), 2);
    QCOMPARE(countSpy.count(), 1);
    const QVariantMap firstMap = model.get(0);
    QCOMPARE(firstMap.value(QStringLiteral("fileName")).toString(), first.fileName);
    QCOMPARE(firstMap.value(QStringLiteral("filePath")).toString(), first.filePath);
    QCOMPARE(firstMap.value(QStringLiteral("fileIsDir")).toBool(), first.fileIsDir);
    QVERIFY(model.get(-1).isEmpty());
    QVERIFY(model.get(model.count()).isEmpty());
}

void DirectoryModelTest::handlesTenThousandEntriesWithoutIncrementalSignals()
{
    DirectoryModel model;
    QSignalSpy resetSpy(&model, &QAbstractItemModel::modelReset);

    QVector<DirectoryEntry> entries;
    entries.reserve(10000);
    for (int i = 0; i < 10000; ++i) {
        entries.append(makeEntry(
            QStringLiteral("file-%1.txt").arg(i),
            QStringLiteral("/tmp/example/file-%1.txt").arg(i)));
    }

    QVERIFY(model.applyEntries(std::move(entries), 1));
    QCOMPARE(model.rowCount(), 10000);
    QCOMPARE(resetSpy.count(), 1);
    QCOMPARE(model.paths().size(), 10000);
    QCOMPARE(model.data(model.index(9999, 0), DirectoryModel::FileNameRole).toString(),
             QStringLiteral("file-9999.txt"));
}

void DirectoryModelTest::rejectsStaleGenerations()
{
    DirectoryModel model;
    QSignalSpy resetSpy(&model, &QAbstractItemModel::modelReset);

    QVERIFY(model.applyEntries(
        {makeEntry(QStringLiteral("new.txt"), QStringLiteral("/tmp/new.txt"))},
        2));
    QVERIFY(!model.applyEntries(
        {makeEntry(QStringLiteral("old.txt"), QStringLiteral("/tmp/old.txt"))},
        1));

    QCOMPARE(resetSpy.count(), 1);
    QCOMPARE(model.rowCount(), 1);
    QCOMPARE(model.data(model.index(0, 0), DirectoryModel::FileNameRole).toString(),
             QStringLiteral("new.txt"));
}

void DirectoryModelTest::acceptsSortOrderReplacement()
{
    DirectoryModel model;
    QSignalSpy resetSpy(&model, &QAbstractItemModel::modelReset);

    QVERIFY(model.applyEntries(
        {makeEntry(QStringLiteral("z.txt"), QStringLiteral("/tmp/z.txt")),
         makeEntry(QStringLiteral("a.txt"), QStringLiteral("/tmp/a.txt"))},
        1));
    QVERIFY(model.applyEntries(
        {makeEntry(QStringLiteral("a.txt"), QStringLiteral("/tmp/a.txt")),
         makeEntry(QStringLiteral("z.txt"), QStringLiteral("/tmp/z.txt"))},
        2));

    QCOMPARE(resetSpy.count(), 2);
    QCOMPARE(model.data(model.index(0, 0), DirectoryModel::FileNameRole).toString(),
             QStringLiteral("a.txt"));
    QCOMPARE(model.data(model.index(1, 0), DirectoryModel::FileNameRole).toString(),
             QStringLiteral("z.txt"));
}

void DirectoryModelTest::updatesOnlyMatchingPreview()
{
    DirectoryModel model;
    const QUrl oldPreview(QStringLiteral("file:///tmp/old.png"));
    const QUrl newPreview(QStringLiteral("file:///tmp/new.png"));
    DirectoryEntry first = makeEntry(QStringLiteral("first.png"), QStringLiteral("/tmp/first.png"));
    DirectoryEntry second = makeEntry(QStringLiteral("second.png"), QStringLiteral("/tmp/second.png"));
    first.filePreviewUrl = oldPreview;
    second.filePreviewUrl = oldPreview;
    QVERIFY(model.applyEntries({first, second}, 4));

    QSignalSpy changedSpy(&model, &QAbstractItemModel::dataChanged);
    QVERIFY(model.updatePreview(second.filePath, newPreview, 4));
    QVERIFY(!model.updatePreview(QStringLiteral("/tmp/missing.png"), newPreview, 4));
    QVERIFY(!model.updatePreview(first.filePath, newPreview, 3));

    QCOMPARE(changedSpy.count(), 1);
    QCOMPARE(model.data(model.index(0, 0), DirectoryModel::FilePreviewUrlRole).toUrl(), oldPreview);
    QCOMPARE(model.data(model.index(1, 0), DirectoryModel::FilePreviewUrlRole).toUrl(), newPreview);
}

void DirectoryModelTest::updatesMetadataWithoutResettingUnrelatedEntries()
{
    DirectoryModel model;
    DirectoryEntry first = makeEntry(
        QStringLiteral("first.txt"), QStringLiteral("/tmp/first.txt"));
    DirectoryEntry second = makeEntry(
        QStringLiteral("second.txt"), QStringLiteral("/tmp/second.txt"));
    first.fileKind = QStringLiteral("TXT");
    second.fileKind = QStringLiteral("TXT");
    QVERIFY(model.applyEntries({first, second}, 7));

    QSignalSpy changedSpy(&model, &QAbstractItemModel::dataChanged);
    QSignalSpy batchSpy(&model, &DirectoryModel::contentChanged);
    QVariantMap update;
    update.insert(QStringLiteral("filePath"), second.filePath);
    update.insert(QStringLiteral("fileKind"), QStringLiteral("IMAGE"));
    update.insert(QStringLiteral("fileSize"), 99);
    update.insert(
        QStringLiteral("filePreviewUrl"), QStringLiteral("file:///tmp/second-preview.png"));

    QCOMPARE(model.updateMetadata({update}, 7), 1);
    QCOMPARE(changedSpy.count(), 1);
    QCOMPARE(batchSpy.count(), 1);
    QCOMPARE(
        model.data(model.index(0, 0), DirectoryModel::FileKindRole).toString(),
        QStringLiteral("TXT"));
    QCOMPARE(
        model.data(model.index(1, 0), DirectoryModel::FileKindRole).toString(),
        QStringLiteral("IMAGE"));
    QCOMPARE(model.data(model.index(1, 0), DirectoryModel::FileSizeRole).toLongLong(), 99);
    QCOMPARE(
        model.data(model.index(1, 0), DirectoryModel::FilePreviewUrlRole).toUrl(),
        QUrl(QStringLiteral("file:///tmp/second-preview.png")));
    QVERIFY(changedSpy.constFirst().at(2).value<QVector<int>>().contains(
        DirectoryModel::FileKindRole));
    QVERIFY(model.updateMetadata({update}, 6) == 0);
}

void DirectoryModelTest::metadataPatchKeepsQtConversionPresenceAndRoleOrder()
{
    DirectoryModel model;
    DirectoryEntry entry = makeEntry(QStringLiteral("before"), QStringLiteral("/tmp/patch"));
    entry.fileKind = QStringLiteral("TXT");
    entry.fileSize = 42;
    entry.fileRemote = true;
    entry.filePreviewTier = QStringLiteral("direct");
    entry.trashItemId = QStringLiteral("existing-trash-id");
    QVERIFY(model.applyEntries({entry}, 3));

    QVariantMap update;
    update.insert(QStringLiteral("filePath"), entry.filePath);
    update.insert(QStringLiteral("fileRemote"), QVariant{});
    update.insert(QStringLiteral("fileKind"), QVariant{});
    update.insert(QStringLiteral("filePreviewTier"), QStringLiteral("large"));
    update.insert(QStringLiteral("trashItemId"), QStringLiteral("new-trash-id"));
    update.insert(QStringLiteral("fileSize"), QStringLiteral("84"));

    QSignalSpy changedSpy(&model, &QAbstractItemModel::dataChanged);
    QSignalSpy contentSpy(&model, &DirectoryModel::contentChanged);
    QCOMPARE(model.updateMetadata({update}, 3), 1);
    QCOMPARE(changedSpy.count(), 1);
    QCOMPARE(contentSpy.count(), 1);
    QCOMPARE(changedSpy.constFirst().at(2).value<QVector<int>>(),
             QVector<int>({DirectoryModel::FileSizeRole, DirectoryModel::FileKindRole,
                           DirectoryModel::FileRemoteRole}));
    const DirectoryEntry patched = model.entries().constFirst();
    QCOMPARE(patched.fileSize, 84);
    QVERIFY(patched.fileKind.isEmpty());
    QVERIFY(!patched.fileRemote);
    QCOMPARE(patched.filePreviewTier, QStringLiteral("direct"));
    QCOMPARE(patched.trashItemId, QStringLiteral("existing-trash-id"));

    changedSpy.clear();
    contentSpy.clear();
    QCOMPARE(model.updateMetadata({update}, 3), 0);
    QCOMPARE(changedSpy.count(), 0);
    QCOMPARE(contentSpy.count(), 0);
}

void DirectoryModelTest::variantListConversionMatchesLegacyPolicy()
{
    QVariantMap complete;
    complete.insert(QStringLiteral("fileName"), QStringLiteral("sample.txt"));
    complete.insert(QStringLiteral("filePath"), QStringLiteral("/tmp/sample.txt"));
    complete.insert(QStringLiteral("fileUrl"), QUrl(QStringLiteral("https://example.test/sample")));
    complete.insert(QStringLiteral("fileIsDir"), true);
    complete.insert(QStringLiteral("fileExecutable"), 1);
    complete.insert(QStringLiteral("fileHidden"), true);
    complete.insert(QStringLiteral("fileSize"), QStringLiteral("84"));
    complete.insert(QStringLiteral("fileModified"), qint64(1723265945000));
    complete.insert(QStringLiteral("fileKind"), QStringLiteral("TXT"));
    complete.insert(QStringLiteral("filePreviewUrl"), QStringLiteral("file:///tmp/preview"));
    complete.insert(QStringLiteral("filePreviewTier"), QStringLiteral("large"));
    complete.insert(QStringLiteral("fileRemote"), true);
    complete.insert(QStringLiteral("fileMetadataLimited"), true);
    complete.insert(QStringLiteral("fileFilesystem"), QStringLiteral("fuse.test"));
    complete.insert(QStringLiteral("lastAccessed"), qint64(1234));
    complete.insert(QStringLiteral("recentSource"), QStringLiteral("recent"));
    complete.insert(QStringLiteral("fileIconName"), QStringLiteral("text-x-generic"));
    complete.insert(QStringLiteral("fileIconNames"), QStringList{QStringLiteral("text-x-generic")});
    complete.insert(QStringLiteral("fileIconFileUrl"), QStringLiteral("file:///tmp/icon.svg"));
    complete.insert(QStringLiteral("fileIconFileVersion"), QStringLiteral("2"));
    complete.insert(QStringLiteral("fileEmblemNames"), QStringList{QStringLiteral("readonly")});
    complete.insert(QStringLiteral("fileIconMetadataReady"), true);
    complete.insert(QStringLiteral("fileIsSymlink"), true);
    complete.insert(QStringLiteral("fileSymlinkBroken"), false);
    complete.insert(QStringLiteral("trashItemId"), QStringLiteral("id"));
    complete.insert(QStringLiteral("trashInfoPath"), QStringLiteral("/trash/info"));
    complete.insert(QStringLiteral("trashLocationId"), QStringLiteral("volume"));
    complete.insert(QStringLiteral("trashOriginalPath"), QStringLiteral("/tmp/original"));
    complete.insert(QStringLiteral("trashDeletionDate"), QStringLiteral("2024-08-10T00:00:00Z"));
    complete.insert(QStringLiteral("trashMountTopdir"), QStringLiteral("/mnt/volume"));
    complete.insert(QStringLiteral("trashAvailable"), true);
    complete.insert(QStringLiteral("trashOrphanState"), QStringLiteral("orphan"));

    QVariantMap absentUrls;
    absentUrls.insert(QStringLiteral("filePath"), QStringLiteral("/tmp/fallback"));
    QVariantMap presentNullUrls;
    presentNullUrls.insert(QStringLiteral("filePath"), QStringLiteral("/tmp/not-used"));
    presentNullUrls.insert(QStringLiteral("fileUrl"), QVariant{});
    presentNullUrls.insert(QStringLiteral("fileIconFileUrl"), QVariant{});
    QString invalidUtf16Path;
    invalidUtf16Path.append(QChar(0xD800));
    QVariantMap invalidPath;
    invalidPath.insert(QStringLiteral("filePath"), invalidUtf16Path);
    invalidPath.insert(QStringLiteral("fileKind"), QStringLiteral("opaque-path"));
    QVariantMap emptyPath;
    emptyPath.insert(QStringLiteral("filePath"), QString{});

    const QVariantList input = {QVariant::fromValue(complete), QVariant::fromValue(absentUrls),
                                QVariant::fromValue(presentNullUrls), QVariant::fromValue(invalidPath),
                                QVariant::fromValue(emptyPath), QStringLiteral("not-a-map")};
    QVector<DirectoryEntry> legacy;
    for (const QVariant &item : input) {
        const DirectoryEntry entry = legacyVariantEntry(item.toMap());
        if (!entry.filePath.isEmpty()) legacy.append(entry);
    }
    const QVector<DirectoryEntry> actual = DirectoryModel::entriesFromVariantList(input);
    QCOMPARE(actual.size(), legacy.size());
    for (qsizetype i = 0; i < actual.size(); ++i) {
        const auto &a = actual.at(i);
        const auto &e = legacy.at(i);
        QCOMPARE(a.fileName, e.fileName); QCOMPARE(a.filePath, e.filePath); QCOMPARE(a.fileUrl, e.fileUrl);
        QCOMPARE(a.fileIsDir, e.fileIsDir); QCOMPARE(a.fileExecutable, e.fileExecutable);
        QCOMPARE(a.fileHidden, e.fileHidden); QCOMPARE(a.fileSize, e.fileSize);
        QCOMPARE(a.fileModified, e.fileModified); QCOMPARE(a.fileKind, e.fileKind);
        QCOMPARE(a.filePreviewUrl, e.filePreviewUrl); QCOMPARE(a.filePreviewTier, e.filePreviewTier);
        QCOMPARE(a.fileRemote, e.fileRemote); QCOMPARE(a.fileMetadataLimited, e.fileMetadataLimited);
        QCOMPARE(a.fileFilesystem, e.fileFilesystem); QCOMPARE(a.lastAccessed, e.lastAccessed);
        QCOMPARE(a.recentSource, e.recentSource); QCOMPARE(a.fileIconName, e.fileIconName);
        QCOMPARE(a.fileIconNames, e.fileIconNames); QCOMPARE(a.fileIconFileUrl, e.fileIconFileUrl);
        QCOMPARE(a.fileIconFileVersion, e.fileIconFileVersion); QCOMPARE(a.fileEmblemNames, e.fileEmblemNames);
        QCOMPARE(a.fileIconMetadataReady, e.fileIconMetadataReady); QCOMPARE(a.fileIsSymlink, e.fileIsSymlink);
        QCOMPARE(a.fileSymlinkBroken, e.fileSymlinkBroken); QCOMPARE(a.trashItemId, e.trashItemId);
        QCOMPARE(a.trashInfoPath, e.trashInfoPath); QCOMPARE(a.trashLocationId, e.trashLocationId);
        QCOMPARE(a.trashOriginalPath, e.trashOriginalPath); QCOMPARE(a.trashDeletionDate, e.trashDeletionDate);
        QCOMPARE(a.trashMountTopdir, e.trashMountTopdir); QCOMPARE(a.trashAvailable, e.trashAvailable);
        QCOMPARE(a.trashOrphanState, e.trashOrphanState);
    }
}

void DirectoryModelTest::emitsSingleContentChangedForMetadataBatch()
{
    DirectoryModel model;
    QVector<DirectoryEntry> entries;
    QVariantList updates;
    for (int index = 0; index < 64; ++index) {
        const QString path = QStringLiteral("/tmp/batch-%1.txt").arg(index);
        entries.append(makeEntry(QStringLiteral("batch-%1.txt").arg(index), path));
        QVariantMap update;
        update.insert(QStringLiteral("filePath"), path);
        update.insert(QStringLiteral("fileKind"), QStringLiteral("IMAGE"));
        updates.append(update);
    }
    QVERIFY(model.applyEntries(std::move(entries), 7));

    QSignalSpy changedSpy(&model, &QAbstractItemModel::dataChanged);
    QSignalSpy batchSpy(&model, &DirectoryModel::contentChanged);

    QCOMPARE(model.updateMetadata(updates, 7), 64);
    QCOMPARE(changedSpy.count(), 64);
    QCOMPARE(batchSpy.count(), 1);
}

void DirectoryModelTest::exposesVisualMetadataRolesAndPartialUpdates()
{
    DirectoryModel model;
    DirectoryEntry entry = makeEntry(
        QStringLiteral("photo.png"), QStringLiteral("/tmp/photo.png"));
    QVERIFY(model.applyEntries({entry}, 9));

    QVariantMap update;
    update.insert(QStringLiteral("filePath"), entry.filePath);
    update.insert(QStringLiteral("fileIconNames"), QStringList {QStringLiteral("image-x-generic"), QStringLiteral("image-missing")});
    update.insert(QStringLiteral("fileIconFileUrl"), QStringLiteral("file:///tmp/custom.svg"));
    update.insert(QStringLiteral("fileIconFileVersion"), QStringLiteral("12-34"));
    update.insert(QStringLiteral("fileEmblemNames"), QStringList {QStringLiteral("readonly")});
    update.insert(QStringLiteral("fileIconMetadataReady"), true);
    update.insert(QStringLiteral("fileIsSymlink"), true);
    update.insert(QStringLiteral("fileSymlinkBroken"), false);

    QSignalSpy changedSpy(&model, &QAbstractItemModel::dataChanged);
    QCOMPARE(model.updateMetadata({update}, 9), 1);
    const QModelIndex index = model.index(0, 0);
    QCOMPARE(model.data(index, DirectoryModel::FileIconNamesRole).toStringList(),
             QStringList({QStringLiteral("image-x-generic"), QStringLiteral("image-missing")}));
    QCOMPARE(model.data(index, DirectoryModel::FileIconFileUrlRole).toUrl(),
             QUrl(QStringLiteral("file:///tmp/custom.svg")));
    QCOMPARE(model.data(index, DirectoryModel::FileIconFileVersionRole).toString(), QStringLiteral("12-34"));
    QCOMPARE(model.data(index, DirectoryModel::FileEmblemNamesRole).toStringList(),
             QStringList({QStringLiteral("readonly")}));
    QCOMPARE(model.data(index, DirectoryModel::FileIconMetadataReadyRole).toBool(), true);
    QCOMPARE(model.data(index, DirectoryModel::FileIsSymlinkRole).toBool(), true);
    QCOMPARE(model.data(index, DirectoryModel::FileSymlinkBrokenRole).toBool(), false);
    QVERIFY(changedSpy.count() == 1);
    const QVector<int> roles = changedSpy.constFirst().at(2).value<QVector<int>>();
    QVERIFY(roles.contains(DirectoryModel::FileIconNamesRole));
    QVERIFY(roles.contains(DirectoryModel::FileIconMetadataReadyRole));
}

void DirectoryModelTest::removesPathsWithStableRowsAndGenerationChecks()
{
    DirectoryModel model;
    QVERIFY(model.applyEntries(
        {makeEntry(QStringLiteral("first"), QStringLiteral("/tmp/first")),
         makeEntry(QStringLiteral("second"), QStringLiteral("/tmp/second")),
         makeEntry(QStringLiteral("third"), QStringLiteral("/tmp/third"))},
        4));

    QSignalSpy rowsRemovedSpy(&model, &QAbstractItemModel::rowsRemoved);
    QSignalSpy countSpy(&model, &DirectoryModel::countChanged);
    QCOMPARE(
        model.removePaths({QStringLiteral("/tmp/second"), QStringLiteral("/tmp/missing")}, 4),
        1);
    QCOMPARE(model.paths(), QVector<QString>({QStringLiteral("/tmp/first"), QStringLiteral("/tmp/third")}));
    QCOMPARE(rowsRemovedSpy.count(), 1);
    QCOMPARE(countSpy.count(), 1);
    QCOMPARE(model.removePaths({QStringLiteral("/tmp/first")}, 3), 0);
    QCOMPARE(model.count(), 2);
}

void DirectoryModelTest::exposesRecentOnlyRoles()
{
    DirectoryModel model;
    DirectoryEntry entry = makeEntry(
        QStringLiteral("recent.txt"),
        QStringLiteral("/tmp/recent.txt"));
    entry.lastAccessed = 1723265945000;
    entry.recentSource = QStringLiteral("finder");

    const QHash<int, QByteArray> roles = model.roleNames();
    QCOMPARE(roles.values().count(QByteArrayLiteral("lastAccessed")), 1);
    QCOMPARE(roles.values().count(QByteArrayLiteral("recentSource")), 1);

    QVERIFY(model.applyEntries({entry}, 1));
    const QModelIndex index = model.index(0, 0);
    QCOMPARE(model.data(index, DirectoryModel::LastAccessedRole).toLongLong(), entry.lastAccessed);
    QCOMPARE(model.data(index, DirectoryModel::RecentSourceRole).toString(), entry.recentSource);
}

void DirectoryModelTest::looksUpEntryByPath()
{
    DirectoryModel model;
    const DirectoryEntry expected = makeEntry(
        QStringLiteral("notes.txt"), QStringLiteral("/tmp/notes.txt"));
    QVERIFY(model.applyEntries({expected}, 1));

    DirectoryEntry actual;
    QVERIFY(model.entryForPath(expected.filePath, &actual));
    QCOMPARE(actual.fileName, expected.fileName);
    QCOMPARE(actual.fileUrl, expected.fileUrl);
    QVERIFY(!model.entryForPath(QStringLiteral("/tmp/missing.txt"), &actual));
}

void DirectoryModelTest::hydratedThumbnailRetainsItsActualCacheTier()
{
    DirectoryModel model;
    DirectoryEntry entry;
    entry.filePath = QStringLiteral("/fixture/photo.png");
    entry.filePreviewTier = QStringLiteral("direct");
    model.applyEntries({entry}, 1);
    QSignalSpy changed(&model, &DirectoryModel::dataChanged);
    QVERIFY(model.updatePreview(entry.filePath, QUrl(QStringLiteral("file:///cache/large/page.png?cacheTier=large")), 1));
    DirectoryEntry updated;
    QVERIFY(model.entryForPath(entry.filePath, &updated));
    QCOMPARE(updated.filePreviewTier, QStringLiteral("large"));
    QVERIFY(!changed.isEmpty());

    QVERIFY(model.updatePreview(entry.filePath,
        QUrl(QStringLiteral("file:///fixture/photo.png?cacheTier=direct")), 1));
    QVERIFY(model.entryForPath(entry.filePath, &updated));
    QCOMPARE(updated.filePreviewTier, QStringLiteral("direct"));

    QVERIFY(model.updatePreview(entry.filePath,
        QUrl(QStringLiteral("file:///cache/page.png?cacheTier=unknown")), 1));
    QVERIFY(model.entryForPath(entry.filePath, &updated));
    QVERIFY(updated.filePreviewTier.isEmpty());
}

QTEST_MAIN(DirectoryModelTest)

#include "tst_directory_model.moc"

void DirectoryModelTest::sameIconMetadataDoesNotChangeIconRoles()
{
    DirectoryModel model;
    DirectoryEntry entry = makeEntry(QStringLiteral("a.png"), QStringLiteral("/fixture/a.png"));
    entry.fileIconNames = {QStringLiteral("image-png"), QStringLiteral("image-x-generic")};
    model.applyEntries({entry}, 1);
    QSignalSpy changedSpy(&model, &QAbstractItemModel::dataChanged);

    // The metadata pass names the same icon: only the refinement flag may change.
    QVariantMap sameIcon;
    sameIcon.insert(QStringLiteral("filePath"), QStringLiteral("/fixture/a.png"));
    sameIcon.insert(QStringLiteral("fileIconNames"), QVariantList {QStringLiteral("image-png"), QStringLiteral("image-x-generic")});
    sameIcon.insert(QStringLiteral("fileIconFileUrl"), QString());
    sameIcon.insert(QStringLiteral("fileIconFileVersion"), QString());
    sameIcon.insert(QStringLiteral("fileEmblemNames"), QVariantList {});
    sameIcon.insert(QStringLiteral("fileIconMetadataReady"), true);
    model.updateMetadata({sameIcon}, 1);

    for (const QList<QVariant> &signalArguments : std::as_const(changedSpy)) {
        const QVector<int> roles = signalArguments.at(2).value<QVector<int>>();
        QVERIFY(!roles.contains(DirectoryModel::FileIconNamesRole));
        QVERIFY(!roles.contains(DirectoryModel::FileIconNameRole));
        QVERIFY(!roles.contains(DirectoryModel::FileIconFileUrlRole));
        QVERIFY(!roles.contains(DirectoryModel::FileIconFileVersionRole));
    }

    // Emblems are the refinement the pass adds: they change, and only the emblem role is reported.
    changedSpy.clear();
    QVariantMap emblem = sameIcon;
    emblem.insert(QStringLiteral("fileEmblemNames"), QVariantList {QStringLiteral("readonly-symbolic")});
    model.updateMetadata({emblem}, 1);
    QCOMPARE(changedSpy.count(), 1);
    const QVector<int> emblemRoles = changedSpy.constFirst().at(2).value<QVector<int>>();
    QVERIFY(emblemRoles.contains(DirectoryModel::FileEmblemNamesRole));
    QVERIFY(!emblemRoles.contains(DirectoryModel::FileIconNamesRole));
    QCOMPARE(model.data(model.index(0, 0), DirectoryModel::FileIconNamesRole).toStringList(),
             (QStringList {QStringLiteral("image-png"), QStringLiteral("image-x-generic")}));
}


void DirectoryModelTest::exactKeysAndDuplicatesKeepFirstUpdateAndRemoveAll()
{
    DirectoryModel model;
    const QString path = QStringLiteral("/fixture/a");
    model.applyEntries({makeEntry(QStringLiteral("first"), path), makeEntry(QStringLiteral("duplicate"), path),
        makeEntry(QStringLiteral("empty"), {}), makeEntry(QStringLiteral("literal"), path + QStringLiteral("/."))}, 3);
    DirectoryEntry found;
    QVERIFY(model.entryForPath(path, &found)); QCOMPARE(found.fileName, QStringLiteral("first"));
    QVERIFY(!model.entryForPath({}, &found));
    const QUrl url(QStringLiteral("file:///cache/preview"));
    QVERIFY(model.updatePreview(path, url, 3));
    QCOMPARE(model.data(model.index(0, 0), DirectoryModel::FilePreviewUrlRole).toUrl(), url);
    QVERIFY(model.data(model.index(1, 0), DirectoryModel::FilePreviewUrlRole).toUrl() != url);
    QVERIFY(model.updatePreview({}, url, 3));
    QCOMPARE(model.updateMetadata({QVariantMap {{QStringLiteral("filePath"), path},
        {QStringLiteral("fileName"), QStringLiteral("changed")}}}, 3), 1);
    QCOMPARE(model.data(model.index(0, 0), DirectoryModel::FileNameRole).toString(), QStringLiteral("changed"));
    QCOMPARE(model.data(model.index(1, 0), DirectoryModel::FileNameRole).toString(), QStringLiteral("duplicate"));
    QCOMPARE(model.removePaths({path, path, QString()}, 3), 3);
    QCOMPARE(model.paths(), QVector<QString>({path + QStringLiteral("/.")}));
    QVERIFY(!model.entryForPath(path, &found));
    QVERIFY(model.entryForPath(path + QStringLiteral("/."), &found));
    QCOMPARE(found.fileName, QStringLiteral("literal"));
}

void DirectoryModelTest::preservesNativeUtf16PathIdentity()
{
    DirectoryModel model;
    const QString high = QStringLiteral("/fixture/") + QChar(ushort(0xd800));
    const QString low = QStringLiteral("/fixture/") + QChar(ushort(0xdc00));
    const QString nul = QStringLiteral("/fixture/\0tail");
    const QString bom = QStringLiteral("/fixture/\uFEFF写真");
    model.applyEntries({makeEntry(QStringLiteral("high"), high), makeEntry(QStringLiteral("low"), low),
        makeEntry(QStringLiteral("nul"), nul), makeEntry(QStringLiteral("bom"), bom)}, 1);
    DirectoryEntry found;
    QVERIFY(model.entryForPath(high, &found)); QCOMPARE(found.fileName, QStringLiteral("high"));
    QVERIFY(model.entryForPath(low, &found)); QCOMPARE(found.fileName, QStringLiteral("low"));
    QVERIFY(model.entryForPath(nul, &found)); QCOMPARE(found.fileName, QStringLiteral("nul"));
    QVERIFY(model.entryForPath(bom, &found)); QCOMPARE(found.fileName, QStringLiteral("bom"));
    QCOMPARE(model.removePaths({high}, 1), 1);
    QVERIFY(model.entryForPath(low, &found)); QCOMPARE(found.fileName, QStringLiteral("low"));
}

void DirectoryModelTest::resetNotificationsExposeConsistentRowsAndRejectNestedWrites()
{
    DirectoryModel model;
    model.applyEntries({makeEntry(QStringLiteral("old"), QStringLiteral("/old"))}, 1);
    int before = 0, after = 0;
    connect(&model, &QAbstractItemModel::modelAboutToBeReset, &model, [&] {
        ++before;
        QCOMPARE(model.rowCount(), 1);
        QCOMPARE(model.count(), 1);
        DirectoryEntry found;
        QVERIFY(model.entryForPath(QStringLiteral("/old"), &found));
        QCOMPARE(model.generation(), quint64(1));
        QVERIFY(!model.applyEntries({makeEntry(QStringLiteral("nested"), QStringLiteral("/nested"))}, 10));
        QCOMPARE(model.removePaths({QStringLiteral("/old")}, 1), 0);
        QVERIFY(!model.updatePreview(QStringLiteral("/old"), QUrl(QStringLiteral("file:///nested")), 1));
        QCOMPARE(model.updateMetadata({QVariantMap {{QStringLiteral("filePath"), QStringLiteral("/old")},
            {QStringLiteral("fileName"), QStringLiteral("nested")}}}, 1), 0);
    });
    connect(&model, &QAbstractItemModel::modelReset, &model, [&] {
        ++after;
        QCOMPARE(model.rowCount(), 1);
        QCOMPARE(model.count(), 1);
        DirectoryEntry found;
        QVERIFY(model.entryForPath(QStringLiteral("/new"), &found));
        QCOMPARE(found.fileName, QStringLiteral("new")); QCOMPARE(model.generation(), quint64(2));
        QVERIFY(!model.applyEntries({}, 20));
    });
    QVERIFY(model.applyEntries({makeEntry(QStringLiteral("new"), QStringLiteral("/new"))}, 2));
    QCOMPARE(before, 1); QCOMPARE(after, 1);
    QCOMPARE(model.removePaths({QStringLiteral("/new")}, 2), 1);
}

void DirectoryModelTest::removalNotificationsExposeCurrentIndexedRows()
{
    DirectoryModel model;
    model.applyEntries({makeEntry(QStringLiteral("first-a"), QStringLiteral("a")),
        makeEntry(QStringLiteral("b"), QStringLiteral("b")), makeEntry(QStringLiteral("second-a"), QStringLiteral("a")),
        makeEntry(QStringLiteral("c"), QStringLiteral("c")), makeEntry(QStringLiteral("d"), QStringLiteral("d"))}, 4);
    int removedSignals = 0;
    connect(&model, &QAbstractItemModel::rowsAboutToBeRemoved, &model, [&](const QModelIndex &, int first, int last) {
        QCOMPARE(first, last);
        QCOMPARE(model.rowCount(), 5 - removedSignals);
        QCOMPARE(model.count(), 5 - removedSignals);
        DirectoryEntry found;
        QVERIFY(model.entryForPath(QStringLiteral("a"), &found)); QCOMPARE(found.fileName, QStringLiteral("first-a"));
        QVERIFY(model.entryForPath(QStringLiteral("c"), &found)); QCOMPARE(found.fileName, QStringLiteral("c"));
        QCOMPARE(model.removePaths({QStringLiteral("d")}, 4), 0);
        QVERIFY(!model.applyEntries({}, 5));
        QVERIFY(!model.updatePreview(QStringLiteral("a"), QUrl(QStringLiteral("file:///nested")), 4));
        QCOMPARE(model.updateMetadata({QVariantMap {{QStringLiteral("filePath"), QStringLiteral("a")},
            {QStringLiteral("fileName"), QStringLiteral("nested")}}}, 4), 0);
    });
    connect(&model, &QAbstractItemModel::rowsRemoved, &model, [&](const QModelIndex &, int first, int last) {
        ++removedSignals; QCOMPARE(first, last);
        QCOMPARE(model.rowCount(), 5 - removedSignals);
        DirectoryEntry found;
        QVERIFY(model.entryForPath(QStringLiteral("c"), &found)); QCOMPARE(found.fileName, QStringLiteral("c"));
        QVERIFY(model.entryForPath(QStringLiteral("d"), &found)); QCOMPARE(found.fileName, QStringLiteral("d"));
        QCOMPARE(model.entryForPath(QStringLiteral("a"), &found), removedSignals == 1);
        QCOMPARE(model.count(), 5 - removedSignals);
    });
    QSignalSpy count(&model, &DirectoryModel::countChanged);
    QCOMPARE(model.removePaths({QStringLiteral("a")}, 4), 2);
    QCOMPARE(removedSignals, 2); QCOMPARE(count.count(), 1);
    QCOMPARE(model.paths(), QVector<QString>({QStringLiteral("b"), QStringLiteral("c"), QStringLiteral("d")}));
}

void DirectoryModelTest::metadataBatchStopsAfterSameGenerationReset()
{
    DirectoryModel model;
    auto first = makeEntry(QStringLiteral("a"), QStringLiteral("a"));
    auto second = makeEntry(QStringLiteral("b"), QStringLiteral("b"));
    model.applyEntries({first, second}, 7);
    first.fileKind = QStringLiteral("FRESH"); second.fileKind = QStringLiteral("FRESH");
    bool reset = false;
    connect(&model, &QAbstractItemModel::dataChanged, &model, [&] {
        if (reset) return;
        reset = true; QVERIFY(model.applyEntries({first, second}, 7));
    });
    QSignalSpy content(&model, &DirectoryModel::contentChanged);
    const QVariantList updates {
        QVariantMap {{QStringLiteral("filePath"), QStringLiteral("a")}, {QStringLiteral("fileKind"), QStringLiteral("OLD-A")}},
        QVariantMap {{QStringLiteral("filePath"), QStringLiteral("b")}, {QStringLiteral("fileKind"), QStringLiteral("OLD-B")}}};
    QCOMPARE(model.updateMetadata(updates, 7), 1);
    QVERIFY(reset); QCOMPARE(content.count(), 0);
    QCOMPARE(model.get(0).value(QStringLiteral("fileKind")).toString(), QStringLiteral("FRESH"));
    QCOMPARE(model.get(1).value(QStringLiteral("fileKind")).toString(), QStringLiteral("FRESH"));
}

void DirectoryModelTest::previewDoesNotPublishContentForAReentrantReplacement()
{
    DirectoryModel model;
    auto entry = makeEntry(QStringLiteral("a"), QStringLiteral("a"));
    model.applyEntries({entry}, 1);
    connect(&model, &QAbstractItemModel::dataChanged, &model, [&] { QVERIFY(model.applyEntries({entry}, 1)); });
    QSignalSpy content(&model, &DirectoryModel::contentChanged);
    QVERIFY(model.updatePreview(QStringLiteral("a"), QUrl(QStringLiteral("file:///cache/new")), 1));
    QCOMPARE(content.count(), 0);
    QCOMPARE(model.get(0).value(QStringLiteral("filePreviewUrl")).toUrl(), entry.filePreviewUrl);
}
