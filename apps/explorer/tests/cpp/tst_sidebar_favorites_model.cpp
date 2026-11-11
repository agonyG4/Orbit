#include <QSignalSpy>
#include <QDir>
#include <QtTest>

#include "models/sidebar_favorites_model.h"

using namespace Astrea::Explorer::Native::Backend;

class SidebarFavoritesModelTest final : public QObject
{
    Q_OBJECT

private slots:
    void exposesFavoriteRoles();
    void findsFirstFavoriteByCleanedPath();
    void rustMatchesQtPathNormalization();
    void movesRowsWithQtMoveSignals();
    void commitsOnlyAfterExplicitCommit();
    void cancelsBackToOriginalOrder();
};

QVariantMap favorite(const QString &path, const QString &label)
{
    return {
        {QStringLiteral("path"), path},
        {QStringLiteral("label"), label},
        {QStringLiteral("icon"), QStringLiteral("inode-directory")},
    };
}

void SidebarFavoritesModelTest::exposesFavoriteRoles()
{
    SidebarFavoritesModel model;
    model.setItems({favorite(QStringLiteral("/one"), QStringLiteral("One"))});

    const QHash<int, QByteArray> roles = model.roleNames();
    QCOMPARE(roles.value(SidebarFavoritesModel::PathRole), QByteArrayLiteral("path"));
    QCOMPARE(roles.value(SidebarFavoritesModel::LabelRole), QByteArrayLiteral("label"));
    QCOMPARE(roles.value(SidebarFavoritesModel::IconRole), QByteArrayLiteral("icon"));
    QCOMPARE(
        model.data(model.index(0, 0), SidebarFavoritesModel::PathRole).toString(),
        QStringLiteral("/one"));
}

void SidebarFavoritesModelTest::findsFirstFavoriteByCleanedPath()
{
    SidebarFavoritesModel model;
    model.setItems({favorite(QStringLiteral("/favorite/../one"), QStringLiteral("First")),
                    favorite(QStringLiteral("/one"), QStringLiteral("Second")),
                    favorite(QStringLiteral("relative/../one"), QStringLiteral("Relative"))});

    QCOMPARE(model.indexOfPath(QStringLiteral("/one")), 0);
    QCOMPARE(model.indexOfPath(QStringLiteral("relative/../one")), 2);
    QCOMPARE(model.indexOfPath(QStringLiteral("/missing")), -1);
}

void SidebarFavoritesModelTest::rustMatchesQtPathNormalization()
{
    QString surrogate = QStringLiteral("/raw/");
    surrogate.append(QChar(0xd800));
    surrogate.append(QStringLiteral("/../end"));
    QString retainedSurrogate = QStringLiteral("/raw/");
    retainedSurrogate.append(QChar(0xd800));
    retainedSurrogate.append(QStringLiteral("//end/."));
    const QStringList paths {QStringLiteral("/a/../b"), QStringLiteral("//a///./b/"),
                             QStringLiteral("/a/../../b"), QStringLiteral("/../.."),
                             QStringLiteral("/a//"), surrogate, retainedSurrogate};
    const auto pathAt = [](void *context, intptr_t, ExplorerDirectoryKey *output) {
        const auto &path = *static_cast<const QString *>(context);
        *output = {path.utf16(), size_t(path.size())};
        return true;
    };
    for (const QString &path : paths) {
        const QString clean = QDir::cleanPath(path);
        QCOMPARE(explorer_favorite_index_of_path({clean.utf16(), size_t(clean.size())}, 1,
                                                 pathAt, const_cast<QString *>(&path)), 0);
        QCOMPARE(explorer_favorite_index_of_path({path.utf16(), size_t(path.size())}, 1,
                                                 pathAt, const_cast<QString *>(&clean)), 0);
    }
    QString relative = QStringLiteral("a/../b");
    const QString relativeClean = QStringLiteral("b");
    QCOMPARE(explorer_favorite_index_of_path({relativeClean.utf16(), size_t(relativeClean.size())},
                                             1, pathAt, &relative), -1);
    auto *drag = explorer_favorite_drag_new();
    const QString original = QStringLiteral("/a/../b");
    const QString equivalent = QStringLiteral("/b/.");
    QVERIFY(explorer_favorite_drag_begin(drag, {original.utf16(), size_t(original.size())}, 0));
    QCOMPARE(explorer_favorite_drag_target(drag, {equivalent.utf16(), size_t(equivalent.size())},
                                          0, 1, 2), 1);
    explorer_favorite_drag_free(drag);
}

void SidebarFavoritesModelTest::movesRowsWithQtMoveSignals()
{
    SidebarFavoritesModel model;
    model.setItems({favorite(QStringLiteral("/one"), QStringLiteral("One")),
                    favorite(QStringLiteral("/two"), QStringLiteral("Two")),
                    favorite(QStringLiteral("/three"), QStringLiteral("Three"))});
    QSignalSpy movedSpy(&model, &QAbstractItemModel::rowsMoved);

    QVERIFY(model.beginDrag(QStringLiteral("/one")));
    QVERIFY(model.moveFavorite(QStringLiteral("/one"), 2));
    QCOMPARE(model.indexOfPath(QStringLiteral("/one")), 2);
    QCOMPARE(movedSpy.count(), 1);
    QCOMPARE(movedSpy.constFirst().at(1).toInt(), 0);
    QCOMPARE(movedSpy.constFirst().at(2).toInt(), 0);
    QCOMPARE(movedSpy.constFirst().at(4).toInt(), 3);
}

void SidebarFavoritesModelTest::commitsOnlyAfterExplicitCommit()
{
    SidebarFavoritesModel model;
    model.setItems({favorite(QStringLiteral("/one"), QStringLiteral("One")),
                    favorite(QStringLiteral("/two"), QStringLiteral("Two"))});

    QVERIFY(model.beginDrag(QStringLiteral("/two")));
    QVERIFY(model.moveFavorite(QStringLiteral("/two"), 0));
    QCOMPARE(model.items().constFirst().toMap().value(QStringLiteral("path")).toString(),
             QStringLiteral("/two"));
    QCOMPARE(model.commitDrag().constFirst().toMap().value(QStringLiteral("path")).toString(),
             QStringLiteral("/two"));
    QVERIFY(!model.dragActive());
}

void SidebarFavoritesModelTest::cancelsBackToOriginalOrder()
{
    SidebarFavoritesModel model;
    model.setItems({favorite(QStringLiteral("/one"), QStringLiteral("One")),
                    favorite(QStringLiteral("/two"), QStringLiteral("Two"))});
    QSignalSpy resetSpy(&model, &QAbstractItemModel::modelReset);

    QVERIFY(model.beginDrag(QStringLiteral("/one")));
    QVERIFY(model.moveFavorite(QStringLiteral("/one"), 1));
    model.cancelDrag();

    QCOMPARE(model.indexOfPath(QStringLiteral("/one")), 0);
    QCOMPARE(model.indexOfPath(QStringLiteral("/two")), 1);
    QVERIFY(!model.dragActive());
    QCOMPARE(resetSpy.count(), 1);
}

QTEST_GUILESS_MAIN(SidebarFavoritesModelTest)

#include "tst_sidebar_favorites_model.moc"
