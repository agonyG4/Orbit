#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QtTest>

#include "services/thumbnail_preparation_policy.h"

using Astrea::Explorer::Native::Services::ThumbnailPreparationPolicy;

class ThumbnailPreparationPolicyTest final : public QObject
{
    Q_OBJECT

private slots:
    void copiesKeepIndependentPolicyState();
    void preservesQtPathAndDateSemantics();
    void loadsUtf8BomAndKeepsUnicodeRootOrdering();
    void futureLoadedDatesDoNotBlockNewVisits();
    void defaultsAreNormalizedAndAlwaysPrepared();
    void explicitModesInheritByDirectoryBoundary();
    void automaticRemovesOnlyExactOverride();
    void threeDistinctVisitsPromoteAndPersist();
    void promotionUsesTrailingTwentyEightDaysAndRetentionHysteresis();
    void invalidAndFutureVisitsDoNotAffectScore();
    void jsonRoundTripsAndMalformedLoadPreservesState();
    void unsupportedVersionAndOversizedInputAreRejected();
    void pathValidationRejectsNonFilesystemPaths();
    void learnedRootsAreScoreRankedAndCapped();
    void overrideAndHistoryCapsAreEnforced();
    void protectedHistoryFallsBackWithoutEvictingModes();
};

namespace {

const QDate kToday(2026, 11, 2);

void visit(ThumbnailPreparationPolicy &policy, const QString &path, int daysAgo)
{
    QVERIFY(policy.recordVisit(path, kToday.addDays(-daysAgo)));
}

void writeJson(const QString &path, const QJsonObject &object)
{
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
    const QByteArray bytes = QJsonDocument(object).toJson(QJsonDocument::Compact);
    QCOMPARE(file.write(bytes), qint64(bytes.size()));
}

} // namespace

void ThumbnailPreparationPolicyTest::copiesKeepIndependentPolicyState()
{
    QTemporaryDir temp;
    ThumbnailPreparationPolicy original(temp.filePath(QStringLiteral("state.json")), {QStringLiteral("/docs")});
    QVERIFY(original.setMode(QStringLiteral("/private"), ThumbnailPreparationPolicy::Mode::OnOpen));
    visit(original, QStringLiteral("/learned"), 0);
    visit(original, QStringLiteral("/learned"), 1);
    ThumbnailPreparationPolicy copy(original);
    QVERIFY(copy.setMode(QStringLiteral("/private"), ThumbnailPreparationPolicy::Mode::Always));
    visit(copy, QStringLiteral("/learned"), 2);
    QVERIFY(copy.shouldPrepare(QStringLiteral("/learned/child"), kToday));
    QVERIFY(!original.shouldPrepare(QStringLiteral("/learned/child"), kToday));
    QCOMPARE(original.mode(QStringLiteral("/private")), ThumbnailPreparationPolicy::Mode::OnOpen);
    ThumbnailPreparationPolicy assigned(temp.filePath(QStringLiteral("other.json")));
    assigned = copy;
    assigned = assigned;
    QVERIFY(copy.setMode(QStringLiteral("/private"), ThumbnailPreparationPolicy::Mode::OnOpen));
    QCOMPARE(assigned.mode(QStringLiteral("/private")), ThumbnailPreparationPolicy::Mode::Always);
    QVERIFY(assigned.save());
    ThumbnailPreparationPolicy restored(temp.filePath(QStringLiteral("state.json")));
    QVERIFY(restored.load());
    QCOMPARE(restored.mode(QStringLiteral("/private")), ThumbnailPreparationPolicy::Mode::Always);
}

void ThumbnailPreparationPolicyTest::preservesQtPathAndDateSemantics()
{
    QTemporaryDir temp;
    ThumbnailPreparationPolicy policy(temp.filePath(QStringLiteral("state.json")));
    QVERIFY(policy.setMode(QStringLiteral("/a/../../b"), ThumbnailPreparationPolicy::Mode::Always));
    QCOMPARE(policy.mode(QStringLiteral("/../b/child")), ThumbnailPreparationPolicy::Mode::Always);
    QCOMPARE(policy.mode(QStringLiteral("/b")), ThumbnailPreparationPolicy::Mode::Automatic);
    QVERIFY(policy.setMode(QStringLiteral("//docs//a/../"), ThumbnailPreparationPolicy::Mode::Always));
    QVERIFY(policy.shouldPrepare(QStringLiteral("/docs/child"), QDate()));
    QVERIFY(!policy.recordVisit(QStringLiteral("/invalid"), QDate()));
    for (int year : {-1, 1, 9999, 10000}) {
        const QDate day(year, 3, 3);
        const QString path = QStringLiteral("/year/%1").arg(year);
        QVERIFY(policy.recordVisit(path, day.addDays(-2)));
        QVERIFY(policy.recordVisit(path, day.addDays(-1)));
        QVERIFY(policy.recordVisit(path, day));
        QVERIFY(policy.shouldPrepare(path, day));
    }
}

void ThumbnailPreparationPolicyTest::loadsUtf8BomAndKeepsUnicodeRootOrdering()
{
    QTemporaryDir temp;
    const QString state = temp.filePath(QStringLiteral("state.json"));
    QFile file(state);
    QVERIFY(file.open(QIODevice::WriteOnly));
    const QByteArray json = QByteArray::fromHex("efbbbf")
        + QByteArrayLiteral("{\"version\":1.0,\"modes\":[{\"path\":\"/docs\",\"mode\":\"always\"}],\"history\":[]}");
    QCOMPARE(file.write(json), qint64(json.size()));
    file.close();
    ThumbnailPreparationPolicy policy(state);
    QVERIFY(policy.load());
    const QString supplementary = QString::fromUtf8("/\xf0\x90\x80\x80");
    const QString bmp = QString::fromUtf8("/\xee\x80\x80");
    QVERIFY(policy.setMode(bmp, ThumbnailPreparationPolicy::Mode::Always));
    QVERIFY(policy.setMode(supplementary, ThumbnailPreparationPolicy::Mode::Always));
    QCOMPARE(policy.preparedRoots(kToday), QStringList({QStringLiteral("/docs"), supplementary, bmp}));
}

void ThumbnailPreparationPolicyTest::defaultsAreNormalizedAndAlwaysPrepared()
{
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    ThumbnailPreparationPolicy policy(
        temp.filePath(QStringLiteral("state.json")),
        {QStringLiteral("/docs/"), QStringLiteral("/docs"), QStringLiteral("/pics"),
         QStringLiteral("/"), QDir::homePath()});

    QCOMPARE(policy.preparedRoots(kToday), QStringList({QStringLiteral("/docs"), QStringLiteral("/pics")}));
    QVERIFY(policy.shouldPrepare(QStringLiteral("/docs/child"), kToday));
    QVERIFY(policy.shouldPrepare(QStringLiteral("/pics"), kToday));
    QVERIFY(!policy.shouldPrepare(QStringLiteral("/docs2"), kToday));
}

void ThumbnailPreparationPolicyTest::explicitModesInheritByDirectoryBoundary()
{
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    ThumbnailPreparationPolicy policy(temp.filePath(QStringLiteral("state.json")), {});

    QVERIFY(policy.setMode(QStringLiteral("/media"), ThumbnailPreparationPolicy::Mode::Always));
    QVERIFY(policy.setMode(QStringLiteral("/media/private"), ThumbnailPreparationPolicy::Mode::OnOpen));
    QVERIFY(policy.setMode(QStringLiteral("/media/private/keep"), ThumbnailPreparationPolicy::Mode::Always));
    QVERIFY(policy.shouldPrepare(QStringLiteral("/media/public"), kToday));
    QVERIFY(!policy.shouldPrepare(QStringLiteral("/media/private/file"), kToday));
    QVERIFY(policy.shouldPrepare(QStringLiteral("/media/private/keep/file"), kToday));
    QVERIFY(!policy.shouldPrepare(QStringLiteral("/media2/file"), kToday));
    QCOMPARE(policy.mode(QStringLiteral("/media/private/keep/file")), ThumbnailPreparationPolicy::Mode::Always);
    QCOMPARE(policy.preparedRoots(kToday), QStringList({QStringLiteral("/media"), QStringLiteral("/media/private/keep")}));
}

void ThumbnailPreparationPolicyTest::automaticRemovesOnlyExactOverride()
{
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    ThumbnailPreparationPolicy policy(temp.filePath(QStringLiteral("state.json")), {});
    QVERIFY(policy.setMode(QStringLiteral("/photos"), ThumbnailPreparationPolicy::Mode::Always));
    QVERIFY(policy.setMode(QStringLiteral("/photos/private"), ThumbnailPreparationPolicy::Mode::OnOpen));
    QVERIFY(policy.setMode(QStringLiteral("/photos/private"), ThumbnailPreparationPolicy::Mode::Automatic));

    QVERIFY(policy.shouldPrepare(QStringLiteral("/photos/private/file"), kToday));
    QCOMPARE(policy.mode(QStringLiteral("/photos/private/file")), ThumbnailPreparationPolicy::Mode::Always);
}

void ThumbnailPreparationPolicyTest::threeDistinctVisitsPromoteAndPersist()
{
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    const QString state = temp.filePath(QStringLiteral("nested/state.json"));
    ThumbnailPreparationPolicy policy(state, {});
    visit(policy, QStringLiteral("/archive"), 0);
    QVERIFY(!policy.shouldPrepare(QStringLiteral("/archive/file"), kToday));
    visit(policy, QStringLiteral("/archive"), 1);
    QVERIFY(!policy.shouldPrepare(QStringLiteral("/archive/file"), kToday));
    visit(policy, QStringLiteral("/archive"), 2);
    QVERIFY(policy.shouldPrepare(QStringLiteral("/archive/file"), kToday));
    QVERIFY(!QFile::exists(state));
    QVERIFY(policy.save());

    ThumbnailPreparationPolicy restored(state, {});
    QVERIFY(restored.load());
    QVERIFY(restored.shouldPrepare(QStringLiteral("/archive/file"), kToday));
}

void ThumbnailPreparationPolicyTest::promotionUsesTrailingTwentyEightDaysAndRetentionHysteresis()
{
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    ThumbnailPreparationPolicy policy(temp.filePath(QStringLiteral("state.json")), {});
    visit(policy, QStringLiteral("/weekly"), 0);
    visit(policy, QStringLiteral("/weekly"), 1);
    visit(policy, QStringLiteral("/weekly"), 2);
    QVERIFY(policy.shouldPrepare(QStringLiteral("/weekly/item"), kToday));
    QVERIFY(policy.shouldPrepare(QStringLiteral("/weekly/item"), kToday.addDays(12)));
    QVERIFY(!policy.shouldPrepare(QStringLiteral("/weekly/item"), kToday.addDays(14)));
}

void ThumbnailPreparationPolicyTest::invalidAndFutureVisitsDoNotAffectScore()
{
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    const QString state = temp.filePath(QStringLiteral("state.json"));
    QJsonArray dates;
    dates.append(QStringLiteral("2026-11-03"));
    dates.append(QStringLiteral("not-a-date"));
    dates.append(QStringLiteral("2026-10-31"));
    QJsonObject record {{QStringLiteral("path"), QStringLiteral("/future")},
                        {QStringLiteral("visits"), dates},
                        {QStringLiteral("promoted"), false}};
    writeJson(state, {{QStringLiteral("version"), 1},
                      {QStringLiteral("modes"), QJsonArray{}},
                      {QStringLiteral("history"), QJsonArray{record}}});
    ThumbnailPreparationPolicy policy(state, {});
    QVERIFY(policy.load());
    QVERIFY(!policy.shouldPrepare(QStringLiteral("/future/file"), kToday));
}

void ThumbnailPreparationPolicyTest::jsonRoundTripsAndMalformedLoadPreservesState()
{
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    const QString state = temp.filePath(QStringLiteral("private/state.json"));
    ThumbnailPreparationPolicy policy(state, {});
    QVERIFY(policy.setMode(QStringLiteral("/photos/private"), ThumbnailPreparationPolicy::Mode::OnOpen));
    visit(policy, QStringLiteral("/archive"), 0);
    visit(policy, QStringLiteral("/archive"), 1);
    visit(policy, QStringLiteral("/archive"), 2);
    QVERIFY(policy.shouldPrepare(QStringLiteral("/archive/item"), kToday));
    QVERIFY(!QFileInfo::exists(QFileInfo(state).absolutePath()));
    QVERIFY(policy.save());
    const QFileDevice::Permissions directoryPermissions = QFileInfo(QFileInfo(state).absolutePath()).permissions();
    QVERIFY(directoryPermissions.testFlag(QFileDevice::ReadOwner));
    QVERIFY(directoryPermissions.testFlag(QFileDevice::WriteOwner));
    QVERIFY(directoryPermissions.testFlag(QFileDevice::ExeOwner));
    QVERIFY(!(directoryPermissions & (QFileDevice::ReadGroup | QFileDevice::WriteGroup
                                     | QFileDevice::ExeGroup | QFileDevice::ReadOther
                                     | QFileDevice::WriteOther | QFileDevice::ExeOther)));
    const QFileDevice::Permissions filePermissions = QFileInfo(state).permissions();
    QVERIFY(filePermissions.testFlag(QFileDevice::ReadOwner));
    QVERIFY(filePermissions.testFlag(QFileDevice::WriteOwner));
    QVERIFY(!(filePermissions & (QFileDevice::ReadGroup | QFileDevice::WriteGroup
                                 | QFileDevice::ExeGroup | QFileDevice::ReadOther
                                 | QFileDevice::WriteOther | QFileDevice::ExeOther)));

    ThumbnailPreparationPolicy restored(state, {});
    QVERIFY(restored.load());
    QCOMPARE(restored.mode(QStringLiteral("/photos/private/child")), ThumbnailPreparationPolicy::Mode::OnOpen);
    QVERIFY(restored.shouldPrepare(QStringLiteral("/archive/item"), kToday));

    QFile file(state);
    QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
    QCOMPARE(file.write(QByteArrayLiteral("{")), qint64(1));
    file.close();
    QVERIFY(!restored.load());
    QVERIFY(restored.shouldPrepare(QStringLiteral("/archive/item"), kToday));
}

void ThumbnailPreparationPolicyTest::unsupportedVersionAndOversizedInputAreRejected()
{
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    const QString state = temp.filePath(QStringLiteral("state.json"));
    ThumbnailPreparationPolicy policy(state, {});
    QVERIFY(policy.setMode(QStringLiteral("/safe"), ThumbnailPreparationPolicy::Mode::Always));

    writeJson(state, {{QStringLiteral("version"), 2},
                      {QStringLiteral("modes"), QJsonArray{}},
                      {QStringLiteral("history"), QJsonArray{}}});
    QVERIFY(!policy.load());
    QVERIFY(policy.shouldPrepare(QStringLiteral("/safe/file"), kToday));

    QFile file(state);
    QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
    QByteArray bytes(1024 * 1024 + 1, ' ');
    QCOMPARE(file.write(bytes), qint64(bytes.size()));
    QVERIFY(!policy.load());
    QVERIFY(policy.shouldPrepare(QStringLiteral("/safe/file"), kToday));
}

void ThumbnailPreparationPolicyTest::pathValidationRejectsNonFilesystemPaths()
{
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    ThumbnailPreparationPolicy policy(temp.filePath(QStringLiteral("state.json")), {});
    QVERIFY(!policy.setMode(QStringLiteral("relative/path"), ThumbnailPreparationPolicy::Mode::Always));
    QVERIFY(!policy.setMode(QStringLiteral("file:///tmp/photos"), ThumbnailPreparationPolicy::Mode::Always));
    QVERIFY(!policy.recordVisit(QStringLiteral("https://example.test/a"), kToday));
    QVERIFY(!policy.recordVisit(QStringLiteral("/bad\0path"), kToday));
    QVERIFY(!policy.recordVisit(QStringLiteral("/photos"), QDate()));
    QVERIFY(policy.recordVisit(QStringLiteral("/photos"), kToday.addDays(1)));
    QVERIFY(!policy.shouldPrepare(QStringLiteral("/photos"), kToday));
    QVERIFY(!policy.shouldPrepare(QStringLiteral("/"), kToday));
}

void ThumbnailPreparationPolicyTest::learnedRootsAreScoreRankedAndCapped()
{
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    ThumbnailPreparationPolicy policy(temp.filePath(QStringLiteral("state.json")), {});
    for (int i = 0; i < 17; ++i) {
        const QString path = QStringLiteral("/learned/%1").arg(i, 2, 10, QLatin1Char('0'));
        visit(policy, path, 0);
        visit(policy, path, 1);
        visit(policy, path, 2);
    }
    const QStringList roots = policy.preparedRoots(kToday);
    QCOMPARE(roots.size(), 16);
    QVERIFY(roots.contains(QStringLiteral("/learned/00")));
    QVERIFY(!roots.contains(QStringLiteral("/learned/16")));
    QVERIFY(policy.shouldPrepare(QStringLiteral("/learned/00/child"), kToday));
    QVERIFY(!policy.shouldPrepare(QStringLiteral("/learned/16/child"), kToday));
}

void ThumbnailPreparationPolicyTest::overrideAndHistoryCapsAreEnforced()
{
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    ThumbnailPreparationPolicy policy(temp.filePath(QStringLiteral("state.json")), {});
    for (int i = 0; i < 512; ++i) {
        QVERIFY(policy.setMode(QStringLiteral("/override/%1").arg(i), ThumbnailPreparationPolicy::Mode::Always));
    }
    QVERIFY(!policy.setMode(QStringLiteral("/override/overflow"), ThumbnailPreparationPolicy::Mode::Always));
    QVERIFY(policy.setMode(QStringLiteral("/override/0"), ThumbnailPreparationPolicy::Mode::Automatic));
    QVERIFY(policy.setMode(QStringLiteral("/override/overflow"), ThumbnailPreparationPolicy::Mode::OnOpen));

    for (int i = 0; i < 513; ++i) {
        visit(policy, QStringLiteral("/history/%1").arg(i), 0);
    }
    QVERIFY(!policy.shouldPrepare(QStringLiteral("/history/0/item"), kToday));
    visit(policy, QStringLiteral("/history/512"), 1);
    visit(policy, QStringLiteral("/history/512"), 2);
    QVERIFY(policy.shouldPrepare(QStringLiteral("/history/512/item"), kToday));
}

void ThumbnailPreparationPolicyTest::protectedHistoryFallsBackWithoutEvictingModes()
{
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    const QString state = temp.filePath(QStringLiteral("state.json"));
    ThumbnailPreparationPolicy policy(state, {QStringLiteral("/docs")});
    QVERIFY(policy.setMode(QStringLiteral("/docs/folder000"), ThumbnailPreparationPolicy::Mode::Always));
    for (int i = 0; i < 512; ++i) {
        QVERIFY(policy.recordVisit(QStringLiteral("/docs/folder%1").arg(i, 3, 10, QLatin1Char('0')), kToday));
    }
    QVERIFY(policy.recordVisit(QStringLiteral("/outside"), kToday));
    QVERIFY(policy.mode(QStringLiteral("/docs/folder000/child")) == ThumbnailPreparationPolicy::Mode::Always);
    QVERIFY(policy.save());

    QFile file(state);
    QVERIFY(file.open(QIODevice::ReadOnly));
    const QJsonObject envelope = QJsonDocument::fromJson(file.readAll()).object();
    const QJsonArray history = envelope.value(QStringLiteral("history")).toArray();
    QCOMPARE(history.size(), 512);
    bool foundOutside = false;
    for (const QJsonValue &row : history) {
        if (row.toObject().value(QStringLiteral("path")).toString() == QStringLiteral("/outside")) {
            foundOutside = true;
        }
    }
    QVERIFY(foundOutside);
}

void ThumbnailPreparationPolicyTest::futureLoadedDatesDoNotBlockNewVisits()
{
    QTemporaryDir directory;
    const auto filePath = directory.filePath(QStringLiteral("state.json"));
    QFile file(filePath);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write(R"({"version":1,"modes":[],"history":[{"path":"/future","visits":["2030-01-01"],"promoted":false}]})");
    file.close();
    ThumbnailPreparationPolicy policy(filePath);
    QVERIFY(policy.load());
    const QDate today(2026, 11, 2);
    QVERIFY(policy.recordVisit(QStringLiteral("/future"), today.addDays(-2)));
    QVERIFY(policy.recordVisit(QStringLiteral("/future"), today.addDays(-1)));
    QVERIFY(policy.recordVisit(QStringLiteral("/future"), today));
    QVERIFY(policy.shouldPrepare(QStringLiteral("/future/photo.png"), today));
}

QTEST_GUILESS_MAIN(ThumbnailPreparationPolicyTest)
#include "tst_thumbnail_preparation_policy.moc"
