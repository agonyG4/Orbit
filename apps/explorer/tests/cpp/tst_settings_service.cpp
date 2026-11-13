#include <QDir>
#include <QDataStream>
#include <QDate>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QLockFile>
#include <QSettings>
#include <QTemporaryDir>
#include <QTime>
#include <QTimeZone>
#include <QtTest>

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <ctime>
#include <cstring>
#include <limits>
#include <thread>

#include "services/settings_service.h"
#include "settings_core.h"

using namespace Astrea::Explorer::Native::Services;

static QByteArray qtVariantIniValueFromStream(const QByteArray &streamBytes)
{
    QByteArray encoded = QByteArrayLiteral("@Variant(");
    bool needsQuotes = false;
    bool escapeNextIfDigit = false;
    for (const unsigned char byte : streamBytes) {
        if (escapeNextIfDigit && ((byte >= '0' && byte <= '9')
                                  || (byte >= 'a' && byte <= 'f')
                                  || (byte >= 'A' && byte <= 'F'))) {
            encoded += QByteArrayLiteral("\\x") + QByteArray::number(byte, 16);
            continue;
        }
        escapeNextIfDigit = false;
        switch (byte) {
        case 0: encoded += QByteArrayLiteral("\\0"); escapeNextIfDigit = true; break;
        case '\a': encoded += QByteArrayLiteral("\\a"); break;
        case '\b': encoded += QByteArrayLiteral("\\b"); break;
        case '\f': encoded += QByteArrayLiteral("\\f"); break;
        case '\n': encoded += QByteArrayLiteral("\\n"); break;
        case '\r': encoded += QByteArrayLiteral("\\r"); break;
        case '\t': encoded += QByteArrayLiteral("\\t"); break;
        case '\v': encoded += QByteArrayLiteral("\\v"); break;
        case '"': encoded += QByteArrayLiteral("\\\""); break;
        case '\\': encoded += QByteArrayLiteral("\\\\"); break;
        default:
            if (byte == ';' || byte == ',' || byte == '=')
                needsQuotes = true;
            if (byte <= 0x1f || byte >= 0x7f) {
                encoded += QByteArrayLiteral("\\x") + QByteArray::number(byte, 16);
                escapeNextIfDigit = true;
            } else {
                encoded += char(byte);
            }
            break;
        }
    }
    encoded += ')';
    if (needsQuotes) {
        encoded = '"' + encoded + '"';
    }
    return encoded;
}

static QByteArray qtVariantIniValue(const QVariant &value)
{
    QByteArray streamBytes;
    QDataStream stream(&streamBytes, QIODevice::WriteOnly);
    stream.setVersion(QDataStream::Qt_4_0);
    stream << value;
    return qtVariantIniValueFromStream(streamBytes);
}

static QByteArray qtDateTimeVariantIniValue(const QDate &date, const QTime &time, quint8 spec)
{
    QByteArray streamBytes;
    QDataStream stream(&streamBytes, QIODevice::WriteOnly);
    stream.setVersion(QDataStream::Qt_4_0);
    stream << QVariant::fromValue(
        QDateTime(QDate(2000, 1, 1), QTime(0, 0), QTimeZone::utc()).toUTC());
    Q_ASSERT(streamBytes.size() == 13);
    const auto writeBigEndian = [&streamBytes](qsizetype offset, quint32 value) {
        for (qsizetype index = 0; index < 4; ++index)
            streamBytes[offset + index] = char(value >> (24 - index * 8));
    };
    writeBigEndian(4, quint32(date.toJulianDay()));
    writeBigEndian(8, quint32(time.msecsSinceStartOfDay()));
    streamBytes[12] = char(spec);
    return qtVariantIniValueFromStream(streamBytes);
}

class ScopedTimezone final
{
public:
    ScopedTimezone()
        : previous(qgetenv("TZ")), wasSet(qEnvironmentVariableIsSet("TZ"))
    {}

    ~ScopedTimezone()
    {
        restore();
    }

    void restore()
    {
        if (!active)
            return;
        if (wasSet)
            qputenv("TZ", previous);
        else
            qunsetenv("TZ");
        ::tzset();
        active = false;
    }

    bool set(const QByteArray &timezone)
    {
        const bool changed = qputenv("TZ", timezone);
        ::tzset();
        return changed;
    }

private:
    QByteArray previous;
    bool wasSet;
    bool active = true;
};

class SettingsServiceTest final : public QObject
{
    Q_OBJECT

private slots:
    void returnsLegacyDefaultsWhenFileIsMissing();
    void readsLegacyExplorerCategory();
    void writesLegacyExplorerCategory();
    void preservesQtConversionsAndUnrelatedSettings();
    void readsQtEscapedStringsAndQuotedDelimiters();
    void readsQtEscapedSpacesWithoutFallback();
    void readsQtOctalHexAndControlEscapes();
    void roundTripsQtNamedControlEscapes();
    void convertsQtBooleanStringsWithoutFallback();
    void readsIniListsAndCommentsWithoutFallback();
    void readsEscapedQuotedListsWithoutFallback();
    void readsEscapedListCommasWithoutFallback();
    void readsEscapedCommasInScalarAndQuotedListWithoutFallback();
    void readsUnknownAsciiEscapesAsQSettingsDoesAndMergesOnSave();
    void readsEscapedApostrophesAndUnicodeLikeQSettingsAndMergesOnSave();
    void fallsBackForMalformedUtf8Escapes();
    void fallsBackForUnsupportedListElements();
    void serializesWithQSettingsLockAndMergesRecentExternalChanges();
    void fallsBackForQtVariantValues();
    void comparesQtByteArrayAndStringListConversions();
    void decodesSupportedQtVariantStreamsAndMergesOnSave();
    void decodesQtDateAndTimeVariantStreamsAndMergesOnSave();
    void fallsBackForQtDateTimeLocalWallTimesThatMayNormalize();
    void decodesQtStringListVariantStreamsAndMergesOnSave();
    void decodesQtStringVariantUtf16WithoutLoss();
    void decodesQtIniUtf16StringsWithoutLoss();
    void decodesSignedAndUnsignedQtVariantStreamsAndMergesOnSave();
    void decodesQtByteArrayVariantStreamsAndMergesOnSave();
    void decodesArbitraryQtByteArrayVariantText();
    void fallsBackForMalformedQtIntegerVariantPayloads();
    void decodesQtDoubleVariantStreams();
    void fallsBackForOversizedQtVariantEscapes();
    void comparesQtVariantEscapingAcrossPrintablePayloads();
    void comparesEscapedAndUtf8ByteArrayConversions();
    void comparesByteArrayEscapeMatrixAndConversions();
    void decodesArbitraryQtIniByteArrays();
    void comparesPrintableAsciiByteArrayPayloads();
    void preservesFilePermissionsAndMatchesQtSymlinkBehavior();
    void handlesBomAndPercentEncodedQtKeysWithoutQSettingsFallback();
    void decodesQtUnicodeNamesAndPreservesValuesAndAliases();
    void fallsBackForAmbiguousOrUnverifiedQtPercentEscapes();
    void roundTripsUtf16StringsThroughRustIni();
    void matchesQtDoubleConversionForExtremeStrings();
    void fallsBackForNulAndUnpairedSurrogatePaths();
};

void SettingsServiceTest::readsIniListsAndCommentsWithoutFallback()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QList<QByteArray> values {"a,b", "a, b, c", "a,", ",", "a,,b",
                                    "a;b", "a; comment", "false,true", "42,7",
                                    "\"a,b\"", "\"a\",\"b\"", "a,\"b,c\"",
                                    "\"a,b\",c", "\"a;b\",c", "\"a,b\"; comment"};
    for (qsizetype index = 0; index < values.size(); ++index) {
        const auto path = directory.filePath(QStringLiteral("list-%1.conf").arg(index));
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        const QByteArray numeric = (values[index].contains(',') && !values[index].startsWith('"'))
                || (index >= 10 && index <= 13)
            ? values[index] : QByteArrayLiteral("1");
        const auto contents = QByteArrayLiteral("[Explorer]\ncurrentPath=") + values[index]
            + QByteArrayLiteral("\nshowPreview=") + values[index]
            + QByteArrayLiteral("\nzoomLevel=") + numeric + '\n';
        QCOMPARE(file.write(contents), contents.size());
        file.close();
        QSettings reference(path, QSettings::IniFormat);
        QVERIFY2(explorer_settings_ini_compatible(path.toUtf8().constData()), values[index].constData());
        const auto actual = SettingsService(path).load();
        QCOMPARE(actual.currentPath, reference.value(QStringLiteral("Explorer/currentPath")).toString());
        QCOMPARE(actual.showPreview, reference.value(QStringLiteral("Explorer/showPreview")).toBool());
        QCOMPARE(actual.zoomLevel, reference.value(QStringLiteral("Explorer/zoomLevel")).toDouble());
        QVERIFY(SettingsService(path).save(actual));
        reference.sync();
        QCOMPARE(reference.value(QStringLiteral("Explorer/currentPath")).toString(), actual.currentPath);
        QCOMPARE(reference.value(QStringLiteral("Explorer/showPreview")).toBool(), actual.showPreview);
        QCOMPARE(reference.value(QStringLiteral("Explorer/zoomLevel")).toDouble(), actual.zoomLevel);
    }
}

void SettingsServiceTest::readsEscapedQuotedListsWithoutFallback()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QList<QByteArray> values {"\"a\\\"b\",c", "a,\"b\\\\c\"", "\"a\\nb\",c",
                                    "\"café\",\"文件\"", "\"a,b\",\"c\\\"d\""};
    for (qsizetype index = 0; index < values.size(); ++index) {
        const auto path = directory.filePath(QStringLiteral("escaped-list-%1.conf").arg(index));
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        const auto contents = QByteArrayLiteral("[Explorer]\ncurrentPath=") + values[index]
            + QByteArrayLiteral("\nshowPreview=") + values[index]
            + QByteArrayLiteral("\nzoomLevel=") + values[index] + '\n';
        QCOMPARE(file.write(contents), contents.size());
        file.close();
        QVERIFY2(explorer_settings_ini_compatible(path.toUtf8().constData()), values[index].constData());
        QSettings reference(path, QSettings::IniFormat);
        const auto actual = SettingsService(path).load();
        QCOMPARE(actual.currentPath, reference.value(QStringLiteral("Explorer/currentPath")).toString());
        QCOMPARE(actual.showPreview, reference.value(QStringLiteral("Explorer/showPreview")).toBool());
        QCOMPARE(actual.zoomLevel, reference.value(QStringLiteral("Explorer/zoomLevel")).toDouble());
    }
}

void SettingsServiceTest::fallsBackForUnsupportedListElements()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QList<QByteArray> values {"a,@Variant(unverified)"};
    for (qsizetype index = 0; index < values.size(); ++index) {
        const auto path = directory.filePath(QStringLiteral("unsupported-list-%1.conf").arg(index));
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        const auto contents = QByteArrayLiteral("[Explorer]\ncurrentPath=") + values[index] + '\n';
        QCOMPARE(file.write(contents), contents.size());
        file.close();
        QVERIFY2(!explorer_settings_ini_compatible(path.toUtf8().constData()), values[index].constData());
        QSettings reference(path, QSettings::IniFormat);
        QCOMPARE(SettingsService(path).load().currentPath,
                 reference.value(QStringLiteral("Explorer/currentPath")).toString());
    }
}

void SettingsServiceTest::readsEscapedListCommasWithoutFallback()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString path = directory.filePath(QStringLiteral("escaped-list-comma.conf"));
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    const QByteArray contents = QByteArrayLiteral("[Explorer]\ncurrentPath=a,\\,b\n");
    QCOMPARE(file.write(contents), contents.size());
    file.close();

    QSettings reference(path, QSettings::IniFormat);
    const QString expected = reference.value(QStringLiteral("Explorer/currentPath")).toString();
    QVERIFY2(explorer_settings_ini_compatible(path.toUtf8().constData()),
             "a backslash-escaped list separator should use the Rust codec");
    QCOMPARE(SettingsService(path).load().currentPath, expected);
    QCOMPARE(expected, QStringLiteral(""));
}

void SettingsServiceTest::readsEscapedCommasInScalarAndQuotedListWithoutFallback()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QList<QPair<QString, QByteArray>> fixtures{
        {QStringLiteral("escaped-comma-scalar.conf"), QByteArrayLiteral("a\\,b")},
        {QStringLiteral("escaped-comma-quoted-list.conf"), QByteArrayLiteral("\"a\\,b\",c")},
    };
    for (const auto &[name, rawValue] : fixtures) {
        const QString path = directory.filePath(name);
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        const QByteArray contents = QByteArrayLiteral("[Explorer]\ncurrentPath=") + rawValue + '\n';
        QCOMPARE(file.write(contents), contents.size());
        file.close();

        QSettings reference(path, QSettings::IniFormat);
        const QString expected = reference.value(QStringLiteral("Explorer/currentPath")).toString();
        QVERIFY2(explorer_settings_ini_compatible(path.toUtf8().constData()), rawValue.constData());
        QCOMPARE(SettingsService(path).load().currentPath, expected);
        if (name == QStringLiteral("escaped-comma-scalar.conf"))
            QCOMPARE(expected, QStringLiteral("ab"));
        else {
            const QStringList elements = reference.value(QStringLiteral("Explorer/currentPath")).toStringList();
            QCOMPARE(elements.size(), 2);
            QCOMPARE(elements.at(0), QStringLiteral("ab"));
            QCOMPARE(elements.at(1), QStringLiteral("c"));
            QCOMPARE(expected, QString());
        }
    }
}

void SettingsServiceTest::readsUnknownAsciiEscapesAsQSettingsDoesAndMergesOnSave()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    // Include plain and quoted scalars, unknown escapes at both edges, a
    // QStringList, and literal Unicode adjacent to the escaped ASCII bytes.
    QList<QByteArray> rawValues{
        QByteArrayLiteral("a\\qz"), QByteArrayLiteral("\\u0041"),
        QByteArrayLiteral("\\_x\\-\\ ?"), QByteArrayLiteral("\\8x"),
        QByteArrayLiteral("\"café\\q文件\""), QByteArrayLiteral("left\\q"),
        QByteArrayLiteral("\\qright"), QByteArrayLiteral("a\\q,b\\u"),
        QByteArrayLiteral("pre\\?post"), QByteArrayLiteral("\"pre\\?post\""),
        QByteArrayLiteral("pre\\?post,z"),
    };
    // Differentially exercise every printable ASCII escape that is not one
    // of Qt's named, numeric, quote, slash, or list-separator escapes. Test
    // each in scalar, quoted scalar, and list positions, including INI syntax
    // characters such as @, ;, =, #, and brackets.
    const QByteArray recognized = QByteArrayLiteral("abfvsnrt\\\",x01234567?'");
    for (unsigned char escaped = 0x20; escaped <= 0x7e; ++escaped) {
        if (recognized.contains(char(escaped)))
            continue;
        const QByteArray sequence = QByteArrayLiteral("\\") + char(escaped);
        rawValues.append(QByteArrayLiteral("pre") + sequence + QByteArrayLiteral("post"));
        rawValues.append(QByteArrayLiteral("\"pre") + sequence + QByteArrayLiteral("post\""));
        rawValues.append(QByteArrayLiteral("pre") + sequence + QByteArrayLiteral("post,z"));
    }
    for (qsizetype index = 0; index < rawValues.size(); ++index) {
        const QString path = directory.filePath(QStringLiteral("unknown-escape-%1.conf").arg(index));
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        const QByteArray contents = QByteArrayLiteral("[Explorer]\ncurrentPath=") + rawValues[index]
            + QByteArrayLiteral("\n[Other]\nkeep=untouched\n");
        QCOMPARE(file.write(contents), contents.size());
        file.close();

        QSettings reference(path, QSettings::IniFormat);
        const QString expected = reference.value(QStringLiteral("Explorer/currentPath")).toString();
        const bool compatible = explorer_settings_ini_compatible(path.toUtf8().constData());
        QVERIFY2(compatible, rawValues[index].constData());
        const auto actual = SettingsService(path).load();
        QCOMPARE(actual.currentPath, expected);
        QVERIFY(SettingsService(path).save(actual));
        reference.sync();
        QCOMPARE(reference.value(QStringLiteral("Explorer/currentPath")).toString(), expected);
        QCOMPARE(reference.value(QStringLiteral("Other/keep")).toString(), QStringLiteral("untouched"));
    }
}

void SettingsServiceTest::readsEscapedApostrophesAndUnicodeLikeQSettingsAndMergesOnSave()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QList<QByteArray> values{
        QByteArrayLiteral("\\'"), QByteArrayLiteral("pre\\'post"),
        QByteArrayLiteral("\"pre\\'post\""), QByteArrayLiteral("\\☃"),
        QByteArrayLiteral("x\\☃y"), QByteArrayLiteral("pre\\épost"),
        QByteArrayLiteral("\\中"), QByteArrayLiteral("\\🚀"),
        QByteArrayLiteral("\\𐐷"), QByteArrayLiteral("\\𝄞"),
        QByteArrayLiteral("\"left\\☃middle\\'right\""),
        QByteArrayLiteral("pre\\☃,\"café\\é\""),
        QByteArrayLiteral("\\'\\☃,tail"),
    };
    for (qsizetype index = 0; index < values.size(); ++index) {
        const QString path = directory.filePath(QStringLiteral("escaped-apostrophe-unicode-%1.conf").arg(index));
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        const QByteArray contents = QByteArrayLiteral("[Explorer]\ncurrentPath=") + values[index]
            + QByteArrayLiteral("\n[Other]\nkeep=untouched\n");
        QCOMPARE(file.write(contents), contents.size());
        file.close();

        QSettings reference(path, QSettings::IniFormat);
        const QString expected = reference.value(QStringLiteral("Explorer/currentPath")).toString();
        QVERIFY2(explorer_settings_ini_compatible(path.toUtf8().constData()), values[index].constData());
        QCOMPARE(SettingsService(path).load().currentPath, expected);
        QVERIFY(SettingsService(path).save(SettingsService(path).load()));
        reference.sync();
        QCOMPARE(reference.value(QStringLiteral("Explorer/currentPath")).toString(), expected);
        QCOMPARE(reference.value(QStringLiteral("Other/keep")).toString(), QStringLiteral("untouched"));
    }
}

void SettingsServiceTest::fallsBackForMalformedUtf8Escapes()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString path = directory.filePath(QStringLiteral("malformed-utf8-escape.conf"));
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    const QByteArray contents = QByteArrayLiteral("[Explorer]\ncurrentPath=before\\")
        + QByteArray(1, char(0xc3)) + QByteArrayLiteral("after\n");
    QCOMPARE(file.write(contents), contents.size());
    file.close();

    const QByteArray encodedPath = path.toUtf8();
    QVERIFY(!explorer_settings_ini_compatible(encodedPath.constData()));
    QSettings reference(path, QSettings::IniFormat);
    QCOMPARE(SettingsService(path).load().currentPath,
             reference.value(QStringLiteral("Explorer/currentPath")).toString());
}

void SettingsServiceTest::convertsQtBooleanStringsWithoutFallback()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QList<QByteArray> values {"true", "FALSE", "0", "1", "unusual", "no", "off",
                                    "\" false \"", "\" 0 \"", "\"\"", "123",
                                    QByteArrayLiteral("fal\xc5\xbf" "e")};
    for (qsizetype index = 0; index < values.size(); ++index) {
        const QString path = directory.filePath(QStringLiteral("bool-%1.conf").arg(index));
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        const QByteArray contents = QByteArrayLiteral("[Explorer]\nshowPreview=") + values[index] + '\n';
        QCOMPARE(file.write(contents), contents.size());
        file.close();
        const bool expected = QSettings(path, QSettings::IniFormat)
                                  .value(QStringLiteral("Explorer/showPreview")).toBool();
        QVERIFY2(explorer_settings_ini_compatible(path.toUtf8().constData()), values[index].constData());
        QCOMPARE(SettingsService(path).load().showPreview, expected);
    }
}

void SettingsServiceTest::roundTripsQtNamedControlEscapes()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString path = directory.filePath(QStringLiteral("named-controls.conf"));
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    const QByteArray contents = QByteArrayLiteral("[Explorer]\ncurrentPath=before\\a\\b\\f\\vafter\n");
    QCOMPARE(file.write(contents), contents.size());
    file.close();
    QSettings reference(path, QSettings::IniFormat);
    const QString expected = reference.value(QStringLiteral("Explorer/currentPath")).toString();
    QCOMPARE(expected, QString::fromUtf8("before\a\b\f\vafter"));
    QVERIFY(explorer_settings_ini_compatible(path.toUtf8().constData()));
    const auto loaded = SettingsService(path).load();
    QCOMPARE(loaded.currentPath, expected);
    QVERIFY(SettingsService(path).save(loaded));
    QVERIFY(file.open(QIODevice::ReadOnly));
    QVERIFY(file.readAll().contains(QByteArrayLiteral("currentPath=before\\a\\b\\f\\vafter")));
    file.close();
    reference.sync();
    QCOMPARE(reference.value(QStringLiteral("Explorer/currentPath")).toString(), expected);
}

void SettingsServiceTest::preservesQtConversionsAndUnrelatedSettings()
{
    QTemporaryDir directory;
    const QString path = directory.filePath(QStringLiteral("explorer.conf"));
    QSettings persisted(path, QSettings::IniFormat);
    persisted.setValue(QStringLiteral("Other/keep"), QStringLiteral("existing"));
    persisted.setValue(QStringLiteral("Other/nested/keep"), QStringLiteral("nested"));
    persisted.setValue(QStringLiteral("Explorer/unrecognized"), 42);
    persisted.setValue(QStringLiteral("Explorer/currentPath"), QStringLiteral("/teste/文 件"));
    persisted.setValue(QStringLiteral("Explorer/showPreview"), QStringLiteral("unusual"));
    persisted.setValue(QStringLiteral("Explorer/showHidden"), QStringLiteral(" false "));
    persisted.setValue(QStringLiteral("Explorer/zoomLevel"), QStringLiteral("invalid-number"));
    const bool expectedBool = persisted.value(QStringLiteral("Explorer/showPreview")).toBool();
    const bool expectedHidden = persisted.value(QStringLiteral("Explorer/showHidden")).toBool();
    const double expectedZoom = persisted.value(QStringLiteral("Explorer/zoomLevel")).toDouble();
    persisted.sync();
    SettingsService service(path);
    const auto loaded = service.load();
    QCOMPARE(loaded.currentPath, QStringLiteral("/teste/文 件"));
    QCOMPARE(loaded.showPreview, expectedBool);
    QCOMPARE(loaded.showHidden, expectedHidden);
    QCOMPARE(loaded.zoomLevel, expectedZoom);
    QVERIFY(service.save(loaded));
    persisted.sync();
    QCOMPARE(persisted.value(QStringLiteral("Other/keep")).toString(), QStringLiteral("existing"));
    QCOMPARE(persisted.value(QStringLiteral("Other/nested/keep")).toString(), QStringLiteral("nested"));
    QCOMPARE(persisted.value(QStringLiteral("Explorer/unrecognized")).toInt(), 42);
}

void SettingsServiceTest::readsQtEscapedStringsAndQuotedDelimiters()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString path = directory.filePath(QStringLiteral("explorer.conf"));
    const QString special = QStringLiteral("@literal;comma, slash\\ and\nsecond line");
    QSettings persisted(path, QSettings::IniFormat);
    persisted.setValue(QStringLiteral("Explorer/currentPath"), special);
    persisted.setValue(QStringLiteral("Explorer/sidebarFavoritesJson"), QStringLiteral("[\"a;b,c\"]"));
    persisted.sync();
    QCOMPARE(persisted.status(), QSettings::NoError);

    const ExplorerSettings loaded = SettingsService(path).load();
    QCOMPARE(loaded.currentPath, special);
    QCOMPARE(loaded.sidebarFavoritesJson, QStringLiteral("[\"a;b,c\"]"));
    QVERIFY(SettingsService(path).save(loaded));
    persisted.sync();
    QCOMPARE(persisted.value(QStringLiteral("Explorer/currentPath")).toString(), special);
    QCOMPARE(persisted.value(QStringLiteral("Explorer/sidebarFavoritesJson")).toString(),
             QStringLiteral("[\"a;b,c\"]"));
}

void SettingsServiceTest::readsQtEscapedSpacesWithoutFallback()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QList<QByteArray> values {"left\\s", "\\sright", "left\\smiddle",
                                    "one\\s,two", "\"left\\smiddle\"",
                                    "left\\t", "left\\x20", "left\\040", "\"left\\s\""};
    for (qsizetype index = 0; index < values.size(); ++index) {
        const auto path = directory.filePath(QStringLiteral("escaped-space-%1.conf").arg(index));
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        const auto contents = QByteArrayLiteral("[Explorer]\ncurrentPath=") + values[index] + '\n';
        QCOMPARE(file.write(contents), contents.size());
        file.close();

        QSettings reference(path, QSettings::IniFormat);
        const auto expected = reference.value(QStringLiteral("Explorer/currentPath")).toString();
        QVERIFY2(explorer_settings_ini_compatible(path.toUtf8().constData()), values[index].constData());
        QCOMPARE(SettingsService(path).load().currentPath, expected);
    }

    const auto unknownEscapePath = directory.filePath(QStringLiteral("unknown-escape.conf"));
    QFile unknownEscapeFile(unknownEscapePath);
    QVERIFY(unknownEscapeFile.open(QIODevice::WriteOnly));
    const auto unknownEscapeContents = QByteArrayLiteral("[Explorer]\ncurrentPath=left\\qright\n");
    QCOMPARE(unknownEscapeFile.write(unknownEscapeContents), unknownEscapeContents.size());
    unknownEscapeFile.close();
    QVERIFY(explorer_settings_ini_compatible(unknownEscapePath.toUtf8().constData()));
    QSettings unknownEscapeReference(unknownEscapePath, QSettings::IniFormat);
    QCOMPARE(SettingsService(unknownEscapePath).load().currentPath,
             unknownEscapeReference.value(QStringLiteral("Explorer/currentPath")).toString());
}

void SettingsServiceTest::readsQtOctalHexAndControlEscapes()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString path = directory.filePath(QStringLiteral("numeric-escapes.conf"));
    const QByteArray fixture = QByteArrayLiteral(
        "[Explorer]\n"
        "currentPath=/octal-\\101-\\012-end\n"
        "viewMode=/hex-\\x0042-\\x0009-end\n"
        "sortField=/mixed-\\101-\\x0042-\\015-end\n");
    QFile raw(path);
    QVERIFY(raw.open(QIODevice::WriteOnly));
    QCOMPARE(raw.write(fixture), fixture.size());
    raw.close();

    QSettings reference(path, QSettings::IniFormat);
    const QString expectedPath = reference.value(QStringLiteral("Explorer/currentPath")).toString();
    const QString expectedViewMode = reference.value(QStringLiteral("Explorer/viewMode")).toString();
    const QString expectedSortField = reference.value(QStringLiteral("Explorer/sortField")).toString();
    QCOMPARE(expectedPath, QString::fromUtf8("/octal-A-\n-end"));
    QCOMPARE(expectedViewMode, QString::fromUtf8("/hex-B-\t-end"));
    QCOMPARE(expectedSortField, QString::fromUtf8("/mixed-A-B-\r-end"));

    QVERIFY2(explorer_settings_ini_compatible(path.toUtf8().constData()),
             "verified numeric Qt string escapes should use the Rust codec");
    const ExplorerSettings loaded = SettingsService(path).load();
    QCOMPARE(loaded.currentPath, expectedPath);
    QCOMPARE(loaded.viewMode, expectedViewMode);
    QCOMPARE(loaded.sortField, expectedSortField);

    const QList<QByteArray> edgeCases {
        QByteArrayLiteral("\\x00421"), QByteArrayLiteral("\\x0001A"),
        QByteArrayLiteral("\\x0042f"), QByteArrayLiteral("\\777"),
        QByteArrayLiteral("\\400"), QByteArrayLiteral("\\12x"),
        QByteArrayLiteral("\\1x"), QByteArrayLiteral("\\000A"),
        QByteArrayLiteral("\\1234"), QByteArrayLiteral("\\7777"),
        QByteArrayLiteral("\\1238"),
    };
    for (qsizetype i = 0; i < edgeCases.size(); ++i) {
        const auto edgePath = directory.filePath(QStringLiteral("edge-%1.conf").arg(i));
        QFile edgeFile(edgePath);
        QVERIFY(edgeFile.open(QIODevice::WriteOnly));
        const auto contents = QByteArrayLiteral("[Explorer]\ncurrentPath=") + edgeCases.at(i) + '\n';
        QCOMPARE(edgeFile.write(contents), contents.size());
        edgeFile.close();
        const auto expected = QSettings(edgePath, QSettings::IniFormat)
                                  .value(QStringLiteral("Explorer/currentPath")).toString();
        QCOMPARE(SettingsService(edgePath).load().currentPath, expected);
    }

    const QList<QPair<QByteArray, QString>> verifiedLongEscapes {
        {QByteArrayLiteral("\\x"), QString()},
        {QByteArrayLiteral("\\xG"), QStringLiteral("G")},
        {QByteArrayLiteral("\\x00421"), QString(QChar(0x0421))},
        {QByteArrayLiteral("\\x1F680"), QString(QChar(0xF680))},
        {QByteArrayLiteral("\\xFFFFFFFF"), QString(QChar(0xFFFF))},
        {QByteArrayLiteral("\\xD83D\\xDE80"), QString::fromUtf8("🚀")},
        {QByteArrayLiteral("\\7777"), QString(QChar(0x0FFF))},
        {QByteArrayLiteral("\\1234567"), QString(QChar(0x3977))},
        {QByteArrayLiteral("\\777777777777777777777"), QString(QChar(0xFFFF))},
    };
    for (qsizetype i = 0; i < verifiedLongEscapes.size(); ++i) {
        const auto edgePath = directory.filePath(QStringLiteral("verified-long-%1.conf").arg(i));
        QFile edgeFile(edgePath);
        QVERIFY(edgeFile.open(QIODevice::WriteOnly));
        const auto contents = QByteArrayLiteral("[Explorer]\ncurrentPath=")
            + verifiedLongEscapes.at(i).first + '\n';
        QCOMPARE(edgeFile.write(contents), contents.size());
        edgeFile.close();

        const auto expected = QSettings(edgePath, QSettings::IniFormat)
                                  .value(QStringLiteral("Explorer/currentPath")).toString();
        QCOMPARE(expected, verifiedLongEscapes.at(i).second);
        QVERIFY2(explorer_settings_ini_compatible(edgePath.toUtf8().constData()),
                 "verified variable-length numeric escapes should use the Rust codec");
        QCOMPARE(SettingsService(edgePath).load().currentPath, expected);
    }

    const auto unpairedPath = directory.filePath(QStringLiteral("unpaired-numeric-surrogate.conf"));
    QFile unpairedFile(unpairedPath);
    QVERIFY(unpairedFile.open(QIODevice::WriteOnly));
    const auto unpairedContents = QByteArrayLiteral("[Explorer]\ncurrentPath=\\xD83D\n");
    QCOMPARE(unpairedFile.write(unpairedContents), unpairedContents.size());
    unpairedFile.close();
    QVERIFY(explorer_settings_ini_compatible(unpairedPath.toUtf8().constData()));
    QCOMPARE(SettingsService(unpairedPath).load().currentPath,
             QSettings(unpairedPath, QSettings::IniFormat)
                 .value(QStringLiteral("Explorer/currentPath")).toString());
}

void SettingsServiceTest::serializesWithQSettingsLockAndMergesRecentExternalChanges()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString path = directory.filePath(QStringLiteral("explorer.conf"));
    SettingsService service(path);
    ExplorerSettings settings = service.load();

    QSettings external(path, QSettings::IniFormat);
    external.setValue(QStringLiteral("Other/changedAfterLoad"), QStringLiteral("fresh"));
    external.sync();
    QVERIFY(service.save(settings));
    external.sync();
    QCOMPARE(external.value(QStringLiteral("Other/changedAfterLoad")).toString(), QStringLiteral("fresh"));

    std::atomic_bool lockAcquired = false;
    std::thread lockOwner([&] {
        QLockFile qsettingsLock(path + QStringLiteral(".lock"));
        if (!qsettingsLock.tryLock(0)) return;
        lockAcquired.store(true, std::memory_order_release);
        std::this_thread::sleep_for(std::chrono::milliseconds(250));
        qsettingsLock.unlock();
    });
    for (int attempt = 0; attempt < 200 && !lockAcquired.load(std::memory_order_acquire); ++attempt)
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    if (!lockAcquired.load(std::memory_order_acquire)) {
        lockOwner.join();
        QFAIL("Could not acquire the QSettings-compatible lock in the worker thread");
    }
    QElapsedTimer wait;
    wait.start();
    const bool savedAfterLockRelease = service.save(settings);
    lockOwner.join();
    QVERIFY(savedAfterLockRelease);
    QVERIFY(wait.elapsed() >= 100);
}

void SettingsServiceTest::fallsBackForQtVariantValues()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString path = directory.filePath(QStringLiteral("explorer.conf"));
    QSettings persisted(path, QSettings::IniFormat);
    persisted.setValue(QStringLiteral("Explorer/currentPath"), QByteArray("legacy-bytes"));
    persisted.sync();
    const QString expected = persisted.value(QStringLiteral("Explorer/currentPath")).toString();
    const ExplorerSettings loaded = SettingsService(path).load();
    QCOMPARE(loaded.currentPath, expected);
}

void SettingsServiceTest::comparesQtByteArrayAndStringListConversions()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QList<QList<QByteArray>> values{
        {QByteArrayLiteral("@ByteArray(legacy-bytes)"), QByteArrayLiteral("true"),
         QByteArrayLiteral("1")},
        {QByteArrayLiteral("@ByteArray(123.5)"), QByteArrayLiteral("@ByteArray(1)"),
         QByteArrayLiteral("@ByteArray(123.5)")},
        {QByteArrayLiteral("@ByteArray()"), QByteArrayLiteral("@ByteArray(false)"),
         QByteArrayLiteral("@ByteArray(0)")},
        {QByteArrayLiteral("@ByteArray(TRUE)"), QByteArrayLiteral("@ByteArray(-2.5)"),
         QByteArrayLiteral("@ByteArray(-2.5)")},
        {QByteArrayLiteral("@StringList(one, two)"), QByteArrayLiteral("@StringList(one, two)"),
         QByteArrayLiteral("@StringList(one, two)")},
        {QByteArrayLiteral("@StringList(a\\,b, c)"), QByteArrayLiteral("@StringList(a\\,b, c)"),
         QByteArrayLiteral("@StringList(a\\,b, c)")},
        {QByteArrayLiteral("@StringList(\"a,b\", c)"), QByteArrayLiteral("@StringList(\"a,b\", c)"),
         QByteArrayLiteral("@StringList(\"a,b\", c)")},
        {QByteArrayLiteral("@StringList(\"a;b\", c)"), QByteArrayLiteral("@StringList(\"a;b\", c)"),
         QByteArrayLiteral("@StringList(\"a;b\", c)")},
        {QByteArrayLiteral("@StringList((a), b)"), QByteArrayLiteral("@StringList((a), b)"),
         QByteArrayLiteral("@StringList((a), b)")},
        {QByteArrayLiteral("@StringList(café, 文件)"), QByteArrayLiteral("@StringList(café, 文件)"),
         QByteArrayLiteral("@StringList(café, 文件)")},
        {QByteArrayLiteral("@StringList(caf\\xE9, 文件)"),
         QByteArrayLiteral("@StringList(caf\\xE9, 文件)"),
         QByteArrayLiteral("@StringList(caf\\xE9, 文件)")},
    };
    for (qsizetype index = 0; index < values.size(); ++index) {
        const QString path = directory.filePath(QStringLiteral("qt-special-%1.conf").arg(index));
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        const QByteArray contents = QByteArrayLiteral("[Explorer]\ncurrentPath=") + values[index][0]
            + QByteArrayLiteral("\nshowPreview=") + values[index][1]
            + QByteArrayLiteral("\nzoomLevel=") + values[index][2]
            + QByteArrayLiteral("\n[Other]\nkeep=untouched\n");
        QCOMPARE(file.write(contents), contents.size());
        file.close();

        QSettings reference(path, QSettings::IniFormat);
        const auto expectedText = reference.value(QStringLiteral("Explorer/currentPath")).toString();
        const auto expectedBool = reference.value(QStringLiteral("Explorer/showPreview")).toBool();
        const auto expectedNumber = reference.value(QStringLiteral("Explorer/zoomLevel")).toDouble();
        QVERIFY2(explorer_settings_ini_compatible(path.toUtf8().constData()),
                 values[index][0].constData());
        const auto actual = SettingsService(path).load();
        QCOMPARE(actual.currentPath, expectedText);
        QCOMPARE(actual.showPreview, expectedBool);
        QCOMPARE(actual.zoomLevel, expectedNumber);
        QVERIFY(SettingsService(path).save(actual));
        reference.sync();
        QCOMPARE(reference.value(QStringLiteral("Explorer/currentPath")).toString(), expectedText);
        QCOMPARE(reference.value(QStringLiteral("Explorer/showPreview")).toBool(), expectedBool);
        QCOMPARE(reference.value(QStringLiteral("Explorer/zoomLevel")).toDouble(), expectedNumber);
        QCOMPARE(reference.value(QStringLiteral("Other/keep")).toString(), QStringLiteral("untouched"));
    }

    const QString unsupportedPath = directory.filePath(QStringLiteral("qt-special-unsupported.conf"));
    QFile unsupported(unsupportedPath);
    QVERIFY(unsupported.open(QIODevice::WriteOnly));
    const QByteArray unsupportedContents =
        QByteArrayLiteral("[Explorer]\ncurrentPath=@Variant(unverified)\n");
    QCOMPARE(unsupported.write(unsupportedContents), unsupportedContents.size());
    unsupported.close();
    QVERIFY(!explorer_settings_ini_compatible(unsupportedPath.toUtf8().constData()));
    QSettings unsupportedReference(unsupportedPath, QSettings::IniFormat);
    QCOMPARE(SettingsService(unsupportedPath).load().currentPath,
             unsupportedReference.value(QStringLiteral("Explorer/currentPath")).toString());

    const QString singlePath = directory.filePath(QStringLiteral("qt-string-list-single.conf"));
    QFile single(singlePath);
    QVERIFY(single.open(QIODevice::WriteOnly));
    const QByteArray singleContents = QByteArrayLiteral("[Explorer]\ncurrentPath=@StringList(one)\n");
    QCOMPARE(single.write(singleContents), singleContents.size());
    single.close();
    QVERIFY(!explorer_settings_ini_compatible(singlePath.toUtf8().constData()));
    QSettings singleReference(singlePath, QSettings::IniFormat);
    QCOMPARE(SettingsService(singlePath).load().currentPath,
             singleReference.value(QStringLiteral("Explorer/currentPath")).toString());

    const QString escapedCommaPath = directory.filePath(QStringLiteral("qt-string-list-escaped-comma.conf"));
    QFile escapedComma(escapedCommaPath);
    QVERIFY(escapedComma.open(QIODevice::WriteOnly));
    const QByteArray escapedCommaContents =
        QByteArrayLiteral("[Explorer]\ncurrentPath=@StringList(a\\,b)\n");
    QCOMPARE(escapedComma.write(escapedCommaContents), escapedCommaContents.size());
    escapedComma.close();
    QVERIFY(!explorer_settings_ini_compatible(escapedCommaPath.toUtf8().constData()));
    QSettings escapedCommaReference(escapedCommaPath, QSettings::IniFormat);
    QCOMPARE(SettingsService(escapedCommaPath).load().currentPath,
             escapedCommaReference.value(QStringLiteral("Explorer/currentPath")).toString());
}

void SettingsServiceTest::decodesSupportedQtVariantStreamsAndMergesOnSave()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    struct Fixture {
        QVariant path;
        QVariant showPreview;
        QVariant previewsEnabled;
        QVariant zoomLevel;
    };
    const QList<Fixture> fixtures{
        {QStringLiteral("variant text, with; delimiters=ok"), QStringLiteral("false"), true, true},
        {42.0, false, QStringLiteral("0"), QStringLiteral("12.5")},
        {true, QStringLiteral("0"), true, 2.5},
        {QVariant{}, QVariant{}, QVariant{}, QVariant{}},
        {QVariant::fromValue(QString{}), QVariant::fromValue(QString{}),
         QVariant::fromValue(QString{}), QVariant::fromValue(QString{})},
    };

    for (qsizetype index = 0; index < fixtures.size(); ++index) {
        const QString path = directory.filePath(QStringLiteral("variant-stream-%1.conf").arg(index));
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        const QByteArray contents = QByteArrayLiteral("[Explorer]\ncurrentPath=")
            + qtVariantIniValue(fixtures[index].path)
            + QByteArrayLiteral("\nshowPreview=")
            + qtVariantIniValue(fixtures[index].showPreview)
            + QByteArrayLiteral("\npreviewsEnabled=")
            + qtVariantIniValue(fixtures[index].previewsEnabled)
            + QByteArrayLiteral("\nzoomLevel=")
            + qtVariantIniValue(fixtures[index].zoomLevel)
            + QByteArrayLiteral("\n[Other]\nkeep=preserved\n");
        QCOMPARE(file.write(contents), contents.size());
        file.close();

        QSettings reference(path, QSettings::IniFormat);
        const QString expectedPath = reference.value(QStringLiteral("Explorer/currentPath")).toString();
        const bool expectedPreview = reference.value(QStringLiteral("Explorer/showPreview")).toBool();
        const bool expectedPreviewsEnabled = reference.value(QStringLiteral("Explorer/previewsEnabled")).toBool();
        const double expectedZoom = reference.value(QStringLiteral("Explorer/zoomLevel")).toDouble();
        QVERIFY2(explorer_settings_ini_compatible(path.toUtf8().constData()), contents.constData());
        const ExplorerSettings actual = SettingsService(path).load();
        QCOMPARE(actual.currentPath, expectedPath);
        QCOMPARE(actual.showPreview, expectedPreview);
        QCOMPARE(actual.previewsEnabled, expectedPreviewsEnabled);
        QCOMPARE(actual.zoomLevel, expectedZoom);

        QVERIFY(SettingsService(path).save(actual));
        QSettings merged(path, QSettings::IniFormat);
        merged.sync();
        QCOMPARE(merged.value(QStringLiteral("Explorer/currentPath")).toString(), expectedPath);
        QCOMPARE(merged.value(QStringLiteral("Explorer/showPreview")).toBool(), expectedPreview);
        QCOMPARE(merged.value(QStringLiteral("Explorer/previewsEnabled")).toBool(), expectedPreviewsEnabled);
        QCOMPARE(merged.value(QStringLiteral("Explorer/zoomLevel")).toDouble(), expectedZoom);
        QCOMPARE(merged.value(QStringLiteral("Other/keep")).toString(), QStringLiteral("preserved"));
    }

    const QString unsupportedPath = directory.filePath(QStringLiteral("variant-stream-unsupported.conf"));
    QFile unsupported(unsupportedPath);
    QVERIFY(unsupported.open(QIODevice::WriteOnly));
    const QByteArray unsupportedContents = QByteArrayLiteral("[Explorer]\ncurrentPath=")
        + qtVariantIniValue(QDate(2026, 11, 12)) + '\n';
    QCOMPARE(unsupported.write(unsupportedContents), unsupportedContents.size());
    unsupported.close();
    QVERIFY(explorer_settings_ini_compatible(unsupportedPath.toUtf8().constData()));
    QSettings unsupportedReference(unsupportedPath, QSettings::IniFormat);
    QCOMPARE(SettingsService(unsupportedPath).load().currentPath,
             unsupportedReference.value(QStringLiteral("Explorer/currentPath")).toString());
}

void SettingsServiceTest::decodesQtDateAndTimeVariantStreamsAndMergesOnSave()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QList<QVariant> supportedValues{
        QVariant::fromValue(QDate()),
        QVariant::fromValue(QTime()),
        QVariant::fromValue(QDate(1, 1, 1)), // Gregorian lower bound, before Unix epoch.
        QVariant::fromValue(QDate(1582, 10, 15)),
        QVariant::fromValue(QDate(2000, 2, 29)),
        QVariant::fromValue(QDate(9999, 12, 31)),
        QVariant::fromValue(QDate(10000, 1, 1)),
        QVariant::fromValue(QDate(100000, 1, 1)),
        QVariant::fromValue(QDate(-1, 1, 1)),
        QVariant::fromValue(QDate(-4712, 1, 1)),
        QVariant::fromValue(QTime(0, 0, 0)),
        QVariant::fromValue(QTime(12, 34, 56)),
        QVariant::fromValue(QTime(23, 59, 59, 999)),
        QVariant::fromValue(QDateTime(QDate(2024, 2, 29), QTime(12, 34, 56, 789), QTimeZone::utc()).toUTC()),
        QVariant::fromValue(QDateTime(QDate(2024, 2, 29), QTime(12, 34, 56), QTimeZone::utc()).toUTC()),
    };

    for (qsizetype index = 0; index < supportedValues.size(); ++index) {
        const QString path = directory.filePath(QStringLiteral("date-time-variant-%1.conf").arg(index));
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        const QByteArray contents = QByteArrayLiteral("[Explorer]\ncurrentPath=")
            + qtVariantIniValue(supportedValues[index])
            + QByteArrayLiteral("\nshowPreview=") + qtVariantIniValue(supportedValues[index])
            + QByteArrayLiteral("\npreviewsEnabled=") + qtVariantIniValue(supportedValues[index])
            + QByteArrayLiteral("\nzoomLevel=") + qtVariantIniValue(supportedValues[index])
            + QByteArrayLiteral("\n[Other]\nkeep=preserved\n");
        QCOMPARE(file.write(contents), contents.size());
        file.close();

        QSettings reference(path, QSettings::IniFormat);
        const QString expected = reference.value(QStringLiteral("Explorer/currentPath")).toString();
        const bool expectedPreview = reference.value(QStringLiteral("Explorer/showPreview")).toBool();
        const bool expectedPreviewsEnabled = reference.value(QStringLiteral("Explorer/previewsEnabled")).toBool();
        const double expectedZoom = reference.value(QStringLiteral("Explorer/zoomLevel")).toDouble();
        QVERIFY2(explorer_settings_ini_compatible(path.toUtf8().constData()), contents.constData());
        const ExplorerSettings loaded = SettingsService(path).load();
        QCOMPARE(loaded.currentPath, expected);
        QCOMPARE(loaded.showPreview, expectedPreview);
        QCOMPARE(loaded.previewsEnabled, expectedPreviewsEnabled);
        QCOMPARE(loaded.zoomLevel, expectedZoom);
        QVERIFY(SettingsService(path).save(loaded));
        QSettings merged(path, QSettings::IniFormat);
        QCOMPARE(merged.value(QStringLiteral("Explorer/currentPath")).toString(), expected);
        QCOMPARE(merged.value(QStringLiteral("Explorer/showPreview")).toBool(), expectedPreview);
        QCOMPARE(merged.value(QStringLiteral("Explorer/previewsEnabled")).toBool(), expectedPreviewsEnabled);
        QCOMPARE(merged.value(QStringLiteral("Explorer/zoomLevel")).toDouble(), expectedZoom);
        QCOMPARE(merged.value(QStringLiteral("Other/keep")).toString(), QStringLiteral("preserved"));
    }

    const QList<QVariant> unsupportedValues{
        QVariant::fromValue(QDateTime()),
        QVariant::fromValue(QDateTime(QDate(2024, 2, 29), QTime(12, 34),
                                      QTimeZone::fromSecondsAheadOfUtc(3600))),
        QVariant::fromValue(QDateTime(QDate(2024, 2, 29), QTime(12, 34),
                                      QTimeZone(QByteArrayLiteral("Europe/Paris")))),
    };
    for (qsizetype index = 0; index < unsupportedValues.size(); ++index) {
        const QString path = directory.filePath(QStringLiteral("date-time-fallback-%1.conf").arg(index));
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        const QByteArray contents = QByteArrayLiteral("[Explorer]\ncurrentPath=")
            + qtVariantIniValue(unsupportedValues[index]) + '\n';
        QCOMPARE(file.write(contents), contents.size());
        file.close();
        QVERIFY2(!explorer_settings_ini_compatible(path.toUtf8().constData()), contents.constData());
        QSettings reference(path, QSettings::IniFormat);
        QCOMPARE(SettingsService(path).load().currentPath,
                 reference.value(QStringLiteral("Explorer/currentPath")).toString());
    }
}

void SettingsServiceTest::fallsBackForQtDateTimeLocalWallTimesThatMayNormalize()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const bool originalTimezoneWasSet = qEnvironmentVariableIsSet("TZ");
    const QByteArray originalTimezone = qgetenv("TZ");
    ScopedTimezone timezone;
    struct Fixture {
        QByteArray zone;
        QDate date;
        QTime time;
        quint8 spec;
    };
    const QList<Fixture> fixtures{
        {QByteArrayLiteral("America/New_York"), QDate(2024, 3, 10), QTime(2, 30), 0},
        {QByteArrayLiteral("America/New_York"), QDate(2024, 3, 10), QTime(2, 30), 1},
        {QByteArrayLiteral("America/New_York"), QDate(2024, 3, 10), QTime(2, 30), 255},
        {QByteArrayLiteral("America/New_York"), QDate(2024, 11, 3), QTime(1, 30), 0},
        {QByteArrayLiteral("America/New_York"), QDate(2024, 11, 3), QTime(1, 30), 1},
        {QByteArrayLiteral("America/New_York"), QDate(2024, 11, 3), QTime(1, 30), 255},
        {QByteArrayLiteral("America/Sao_Paulo"), QDate(2018, 11, 4), QTime(0, 30), 0},
        {QByteArrayLiteral("America/Sao_Paulo"), QDate(2018, 11, 4), QTime(0, 30), 1},
        {QByteArrayLiteral("America/Sao_Paulo"), QDate(2018, 11, 4), QTime(0, 30), 255},
        {QByteArrayLiteral("UTC"), QDate(2024, 3, 10), QTime(2, 30), 0},
        {QByteArrayLiteral("UTC"), QDate(2024, 3, 10), QTime(2, 30), 1},
        {QByteArrayLiteral("UTC"), QDate(2024, 3, 10), QTime(2, 30), 255},
    };

    for (qsizetype index = 0; index < fixtures.size(); ++index) {
        const auto &fixture = fixtures[index];
        QVERIFY(timezone.set(fixture.zone));
        const QString path = directory.filePath(QStringLiteral("local-datetime-%1.conf").arg(index));
        const QByteArray value = qtDateTimeVariantIniValue(fixture.date, fixture.time, fixture.spec);
        const QByteArray contents = QByteArrayLiteral("[Explorer]\ncurrentPath=") + value
            + QByteArrayLiteral("\nshowPreview=") + value
            + QByteArrayLiteral("\nzoomLevel=") + value
            + QByteArrayLiteral("\n[Other]\nkeep=preserved\n");
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write(contents), contents.size());
        file.close();

        QSettings reference(path, QSettings::IniFormat);
        const QString expectedPath = reference.value(QStringLiteral("Explorer/currentPath")).toString();
        const bool expectedPreview = reference.value(QStringLiteral("Explorer/showPreview")).toBool();
        const double expectedZoom = reference.value(QStringLiteral("Explorer/zoomLevel")).toDouble();
        if (index == 0)
            QCOMPARE(expectedPath, QStringLiteral("2024-03-10T03:30:00.000"));
        QVERIFY2(!explorer_settings_ini_compatible(path.toUtf8().constData()), contents.constData());
        const ExplorerSettings loaded = SettingsService(path).load();
        QCOMPARE(loaded.currentPath, expectedPath);
        QCOMPARE(loaded.showPreview, expectedPreview);
        QCOMPARE(loaded.zoomLevel, expectedZoom);
        QVERIFY(SettingsService(path).save(loaded));
        QSettings merged(path, QSettings::IniFormat);
        QCOMPARE(merged.value(QStringLiteral("Explorer/currentPath")).toString(), expectedPath);
        QCOMPARE(merged.value(QStringLiteral("Explorer/showPreview")).toBool(), expectedPreview);
        QCOMPARE(merged.value(QStringLiteral("Explorer/zoomLevel")).toDouble(), expectedZoom);
        QCOMPARE(merged.value(QStringLiteral("Other/keep")).toString(), QStringLiteral("preserved"));
    }
    timezone.restore();
    QCOMPARE(qEnvironmentVariableIsSet("TZ"), originalTimezoneWasSet);
    if (originalTimezoneWasSet)
        QCOMPARE(qgetenv("TZ"), originalTimezone);
}

void SettingsServiceTest::decodesQtStringListVariantStreamsAndMergesOnSave()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QList<QStringList> fixtures{
        {},
        {QStringLiteral("single")},
        {QStringLiteral("true")},
        {QStringLiteral("12.5")},
        {QString()},
        {QString(QChar(0xd800))},
        {QString(QChar(0xdc00))},
        {QStringLiteral("before") + QChar(0) + QStringLiteral("after")},
        {QString(QChar(0xd800)), QStringLiteral("after") + QChar(0)},
        {QString(), QStringLiteral("café"), QString::fromUtf8("文件 🚀"), QStringLiteral("0")},
    };

    for (qsizetype index = 0; index < fixtures.size(); ++index) {
        const QString path = directory.filePath(QStringLiteral("string-list-variant-%1.conf").arg(index));
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        const QVariant variant = QVariant::fromValue(fixtures[index]);
        const QByteArray contents = QByteArrayLiteral("[Explorer]\ncurrentPath=")
            + qtVariantIniValue(variant)
            + QByteArrayLiteral("\nshowPreview=")
            + qtVariantIniValue(variant)
            + QByteArrayLiteral("\nzoomLevel=")
            + qtVariantIniValue(variant)
            + QByteArrayLiteral("\n[Other]\nkeep=preserved\n");
        QCOMPARE(file.write(contents), contents.size());
        file.close();

        QSettings reference(path, QSettings::IniFormat);
        const QString expectedPath = reference.value(QStringLiteral("Explorer/currentPath")).toString();
        const bool expectedPreview = reference.value(QStringLiteral("Explorer/showPreview")).toBool();
        const double expectedZoom = reference.value(QStringLiteral("Explorer/zoomLevel")).toDouble();
        QVERIFY2(explorer_settings_ini_compatible(path.toUtf8().constData()), contents.constData());
        const ExplorerSettings actual = SettingsService(path).load();
        QCOMPARE(actual.currentPath, expectedPath);
        QCOMPARE(actual.showPreview, expectedPreview);
        QCOMPARE(actual.zoomLevel, expectedZoom);

        QVERIFY(SettingsService(path).save(actual));
        QSettings merged(path, QSettings::IniFormat);
        merged.sync();
        QCOMPARE(merged.value(QStringLiteral("Explorer/currentPath")).toString(), expectedPath);
        QCOMPARE(merged.value(QStringLiteral("Explorer/showPreview")).toBool(), expectedPreview);
        QCOMPARE(merged.value(QStringLiteral("Explorer/zoomLevel")).toDouble(), expectedZoom);
        QCOMPARE(merged.value(QStringLiteral("Other/keep")).toString(), QStringLiteral("preserved"));
    }

    // Unknown/malformed metatypes remain outside the verified Rust subset.
    const QList<QByteArray> malformedStreams{
        QByteArrayLiteral("\\0\\0\\0\\v\\xff\\xff\\xff\\xff"), // hostile count
        QByteArrayLiteral("\\0\\0\\0\\v\\0\\0\\0\\1\\0\\0\\0\\1x"), // odd length
        QByteArrayLiteral("\\0\\0\\0\\v\\0\\0\\0\\1\\0\\0\\0\\2\\0"), // truncated
        QByteArrayLiteral("\\0\\0\\0\\v\\0\\0\\0\\0x"), // trailing bytes
    };
    for (qsizetype index = 0; index < malformedStreams.size(); ++index) {
        const QString malformedPath = directory.filePath(QStringLiteral("string-list-malformed-%1.conf").arg(index));
        QFile malformed(malformedPath);
        QVERIFY(malformed.open(QIODevice::WriteOnly));
        const QByteArray malformedContents = QByteArrayLiteral("[Explorer]\ncurrentPath=@Variant(")
            + malformedStreams[index] + QByteArrayLiteral(")\n");
        QCOMPARE(malformed.write(malformedContents), malformedContents.size());
        malformed.close();
        QVERIFY2(!explorer_settings_ini_compatible(malformedPath.toUtf8().constData()),
                 malformedStreams[index].constData());
        QSettings malformedReference(malformedPath, QSettings::IniFormat);
        QCOMPARE(SettingsService(malformedPath).load().currentPath,
                 malformedReference.value(QStringLiteral("Explorer/currentPath")).toString());
    }
}

void SettingsServiceTest::decodesSignedAndUnsignedQtVariantStreamsAndMergesOnSave()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QList<QVariant> values{
        QVariant::fromValue(qint32(std::numeric_limits<qint32>::min())),
        QVariant::fromValue(qint32(std::numeric_limits<qint32>::max())),
        QVariant::fromValue(quint32(std::numeric_limits<quint32>::max())),
        QVariant::fromValue(qint64(std::numeric_limits<qint64>::min())),
        QVariant::fromValue(qint64(std::numeric_limits<qint64>::max())),
        QVariant::fromValue(quint64(std::numeric_limits<quint64>::max())),
        QVariant::fromValue(qint64(-1)),
        QVariant::fromValue(quint64(0)),
    };

    for (qsizetype index = 0; index < values.size(); ++index) {
        const QString path = directory.filePath(QStringLiteral("integer-variant-%1.conf").arg(index));
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        const QByteArray contents = QByteArrayLiteral("[Explorer]\ncurrentPath=")
            + qtVariantIniValue(values[index])
            + QByteArrayLiteral("\nshowPreview=")
            + qtVariantIniValue(values[index])
            + QByteArrayLiteral("\nzoomLevel=")
            + qtVariantIniValue(values[index])
            + QByteArrayLiteral("\n[Other]\nkeep=preserved\n");
        QCOMPARE(file.write(contents), contents.size());
        file.close();

        QSettings reference(path, QSettings::IniFormat);
        const QString expectedPath = reference.value(QStringLiteral("Explorer/currentPath")).toString();
        const bool expectedPreview = reference.value(QStringLiteral("Explorer/showPreview")).toBool();
        const double expectedZoom = reference.value(QStringLiteral("Explorer/zoomLevel")).toDouble();
        QVERIFY2(explorer_settings_ini_compatible(path.toUtf8().constData()), contents.constData());
        const ExplorerSettings actual = SettingsService(path).load();
        QCOMPARE(actual.currentPath, expectedPath);
        QCOMPARE(actual.showPreview, expectedPreview);
        QCOMPARE(actual.zoomLevel, expectedZoom);

        QVERIFY(SettingsService(path).save(actual));
        QSettings merged(path, QSettings::IniFormat);
        merged.sync();
        QCOMPARE(merged.value(QStringLiteral("Explorer/currentPath")).toString(), expectedPath);
        QCOMPARE(merged.value(QStringLiteral("Explorer/showPreview")).toBool(), expectedPreview);
        QCOMPARE(merged.value(QStringLiteral("Explorer/zoomLevel")).toDouble(), expectedZoom);
        QCOMPARE(merged.value(QStringLiteral("Other/keep")).toString(), QStringLiteral("preserved"));
    }
}

void SettingsServiceTest::decodesQtByteArrayVariantStreamsAndMergesOnSave()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    struct Fixture {
        QByteArray path;
        QByteArray showPreview;
        QByteArray zoomLevel;
        bool rustCompatible = true;
    };
    const QList<Fixture> fixtures{
        {QByteArrayLiteral("legacy-bytes"), QByteArrayLiteral("false"), QByteArrayLiteral("12.5")},
        {QByteArrayLiteral("café"), QByteArrayLiteral("true"), QByteArrayLiteral("0.5")},
        {QByteArrayLiteral("0"), QByteArrayLiteral("0"), QByteArrayLiteral("0")},
        {QByteArray::fromHex("efbbbf") + QByteArrayLiteral("path"), QByteArrayLiteral("false"), QByteArrayLiteral("1.25")},
        {QByteArray::fromHex("efbbbfefbbbf") + QByteArrayLiteral("path"), QByteArrayLiteral("true"), QByteArrayLiteral("2.5")},
        {QByteArrayLiteral("path"), QByteArray::fromHex("efbbbf") + QByteArrayLiteral("false"), QByteArrayLiteral("2.5")},
        {QByteArrayLiteral("left") + QByteArray::fromHex("efbbbf") + QByteArrayLiteral("middle"),
         QByteArrayLiteral("false"), QByteArrayLiteral("3.5")},
        {QByteArrayLiteral(""), QByteArrayLiteral("true"), QByteArrayLiteral("4.5")},
        {QString::fromUtf8("café é 文件 🚀 𐐷").toUtf8(), QByteArrayLiteral("false"), QByteArrayLiteral("5.5")},
    };

    for (qsizetype index = 0; index < fixtures.size(); ++index) {
        const QString path = directory.filePath(QStringLiteral("byte-array-variant-%1.conf").arg(index));
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        const QByteArray contents = QByteArrayLiteral("[Explorer]\ncurrentPath=")
            + qtVariantIniValue(QVariant::fromValue(fixtures[index].path))
            + QByteArrayLiteral("\nshowPreview=")
            + qtVariantIniValue(QVariant::fromValue(fixtures[index].showPreview))
            + QByteArrayLiteral("\nzoomLevel=")
            + qtVariantIniValue(QVariant::fromValue(fixtures[index].zoomLevel))
            + QByteArrayLiteral("\n[Other]\nkeep=preserved\n");
        QCOMPARE(file.write(contents), contents.size());
        file.close();

        QSettings reference(path, QSettings::IniFormat);
        const QString expectedPath = reference.value(QStringLiteral("Explorer/currentPath")).toString();
        const bool expectedPreview = reference.value(QStringLiteral("Explorer/showPreview")).toBool();
        const double expectedZoom = reference.value(QStringLiteral("Explorer/zoomLevel")).toDouble();
        const bool compatible = explorer_settings_ini_compatible(path.toUtf8().constData());
        QCOMPARE(compatible, fixtures[index].rustCompatible);
        const ExplorerSettings actual = SettingsService(path).load();
        QCOMPARE(actual.currentPath, expectedPath);
        QCOMPARE(actual.showPreview, expectedPreview);
        QCOMPARE(actual.zoomLevel, expectedZoom);


        QVERIFY(SettingsService(path).save(actual));
        QSettings merged(path, QSettings::IniFormat);
        merged.sync();
        QCOMPARE(merged.value(QStringLiteral("Explorer/currentPath")).toString(), expectedPath);
        QCOMPARE(merged.value(QStringLiteral("Explorer/showPreview")).toBool(), expectedPreview);
        QCOMPARE(merged.value(QStringLiteral("Explorer/zoomLevel")).toDouble(), expectedZoom);
        QCOMPARE(merged.value(QStringLiteral("Other/keep")).toString(), QStringLiteral("preserved"));
    }

    const QString malformedPath = directory.filePath(QStringLiteral("byte-array-null.conf"));
    QFile malformed(malformedPath);
    QVERIFY(malformed.open(QIODevice::WriteOnly));
    const QByteArray malformedContents = QByteArrayLiteral("[Explorer]\ncurrentPath=")
        + qtVariantIniValue(QVariant::fromValue(QByteArray())) + '\n';
    QCOMPARE(malformed.write(malformedContents), malformedContents.size());
    malformed.close();
    QVERIFY(explorer_settings_ini_compatible(malformedPath.toUtf8().constData()));
    QSettings malformedReference(malformedPath, QSettings::IniFormat);
    QCOMPARE(SettingsService(malformedPath).load().currentPath,
             malformedReference.value(QStringLiteral("Explorer/currentPath")).toString());

    const QList<QByteArray> malformedStreams{
        QByteArrayLiteral("\\0\\0\\0\\f\\0\\0\\0\\x05xx"), // declared length exceeds payload
        QByteArrayLiteral("\\0\\0\\0\\f\\0\\0\\0\\0x"), // trailing byte
    };
    for (qsizetype index = 0; index < malformedStreams.size(); ++index) {
        const QString path = directory.filePath(QStringLiteral("byte-array-malformed-%1.conf").arg(index));
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        const QByteArray contents = QByteArrayLiteral("[Explorer]\ncurrentPath=@Variant(")
            + malformedStreams[index] + QByteArrayLiteral(")\n");
        QCOMPARE(file.write(contents), contents.size());
        file.close();
        QVERIFY2(!explorer_settings_ini_compatible(path.toUtf8().constData()), malformedStreams[index].constData());
        QSettings reference(path, QSettings::IniFormat);
        QCOMPARE(SettingsService(path).load().currentPath,
                 reference.value(QStringLiteral("Explorer/currentPath")).toString());
    }

    const QString invalidUtf8Path = directory.filePath(QStringLiteral("byte-array-invalid-utf8.conf"));
    QFile invalidUtf8(invalidUtf8Path);
    QVERIFY(invalidUtf8.open(QIODevice::WriteOnly));
    const QByteArray invalidUtf8Contents = QByteArrayLiteral("[Explorer]\ncurrentPath=")
        + qtVariantIniValue(QVariant::fromValue(QByteArray(1, char(0xff)))) + '\n';
    QCOMPARE(invalidUtf8.write(invalidUtf8Contents), invalidUtf8Contents.size());
    invalidUtf8.close();
    QVERIFY(explorer_settings_ini_compatible(invalidUtf8Path.toUtf8().constData()));
    QSettings invalidUtf8Reference(invalidUtf8Path, QSettings::IniFormat);
    QCOMPARE(SettingsService(invalidUtf8Path).load().currentPath,
             invalidUtf8Reference.value(QStringLiteral("Explorer/currentPath")).toString());
}

void SettingsServiceTest::fallsBackForMalformedQtIntegerVariantPayloads()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QList<QByteArray> malformedPayloads{
        QByteArrayLiteral("\\0\\0\\0\\0"), // Invalid QVariant requires the null length marker.
        QByteArrayLiteral("\\0\\0\\0\\0\\0\\0\\0\\0\\0"), // Invalid QVariant cannot carry trailing bytes.
        QByteArrayLiteral("\\0\\0\\0\\2\\0"), // Int must contain four bytes.
        QByteArrayLiteral("\\0\\0\\0\\3\\0\\0\\0\\0\\0"), // UInt must contain four bytes.
        QByteArrayLiteral("\\0\\0\\0\\4\\0\\0\\0\\0"), // LongLong must contain eight bytes.
        QByteArrayLiteral("\\0\\0\\0\\5\\0\\0\\0\\0"), // ULongLong must contain eight bytes.
    };

    for (qsizetype index = 0; index < malformedPayloads.size(); ++index) {
        const QString path = directory.filePath(QStringLiteral("malformed-integer-%1.conf").arg(index));
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        const QByteArray contents = QByteArrayLiteral("[Explorer]\ncurrentPath=@Variant(")
            + malformedPayloads[index] + QByteArrayLiteral(")\n");
        QCOMPARE(file.write(contents), contents.size());
        file.close();

        QVERIFY(!explorer_settings_ini_compatible(path.toUtf8().constData()));
        QSettings reference(path, QSettings::IniFormat);
        QCOMPARE(SettingsService(path).load().currentPath,
                 reference.value(QStringLiteral("Explorer/currentPath")).toString());
    }
}

void SettingsServiceTest::decodesArbitraryQtByteArrayVariantText()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    QList<QByteArray> fixtures{QByteArray::fromHex("00"), QByteArray::fromHex("c080"),
                               QByteArray::fromHex("e282"), QByteArray::fromHex("eda080"),
                               QByteArray::fromHex("efbbbfefbbbf"),
                               QByteArray("false\0", 6), QByteArray("0\0", 2),
                               QByteArray("\0false", 6)};
    for (int byte = 0; byte <= 255; ++byte)
        fixtures.append(QByteArray(1, char(byte)));
    for (qsizetype index = 0; index < fixtures.size(); ++index) {
        const QString path = directory.filePath(QStringLiteral("arbitrary-byte-%1.conf").arg(index));
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        const auto encoded = qtVariantIniValue(fixtures[index]);
        file.write("[Explorer]\ncurrentPath=" + encoded + "\nshowPreview=" + encoded + '\n');
        file.close();
        QSettings reference(path, QSettings::IniFormat);
        QVERIFY2(explorer_settings_ini_compatible(path.toUtf8().constData()), qPrintable(QString::number(index)));
        QCOMPARE(SettingsService(path).load().currentPath,
                 reference.value(QStringLiteral("Explorer/currentPath")).toString());
        QCOMPARE(SettingsService(path).load().showPreview,
                 reference.value(QStringLiteral("Explorer/showPreview")).toBool());
    }
}

void SettingsServiceTest::decodesQtStringVariantUtf16WithoutLoss()
{
    QTemporaryDir directory;
    const QList<QString> values{
        QString::fromUtf8("embedded\0nul", 12), QString(QChar(0xd800)),
        QString(QChar(0xdc00)), QStringLiteral("false") + QChar(0),
        QStringLiteral("12") + QChar(0) + QStringLiteral("3")};
    for (qsizetype index = 0; index < values.size(); ++index) {
        const QString path = directory.filePath(QStringLiteral("utf16-variant-%1.conf").arg(index));
        const auto encoded = qtVariantIniValue(QVariant(values[index]));
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("[Explorer]\ncurrentPath=" + encoded + "\nshowPreview=" + encoded
                   + "\nzoomLevel=" + encoded + '\n');
        file.close();
        QVERIFY2(explorer_settings_ini_compatible(path.toUtf8().constData()), qPrintable(QString::number(index)));
        QSettings reference(path, QSettings::IniFormat);
        const auto loaded = SettingsService(path).load();
        QCOMPARE(loaded.currentPath, reference.value(QStringLiteral("Explorer/currentPath")).toString());
        QCOMPARE(loaded.showPreview, reference.value(QStringLiteral("Explorer/showPreview")).toBool());
        QCOMPARE(loaded.zoomLevel, reference.value(QStringLiteral("Explorer/zoomLevel")).toDouble());
        QVERIFY(SettingsService(path).save(loaded));
        QSettings persisted(path, QSettings::IniFormat);
        QCOMPARE(persisted.value(QStringLiteral("Explorer/currentPath")).toString(), loaded.currentPath);
    }
}

void SettingsServiceTest::decodesQtIniUtf16StringsWithoutLoss()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    QList<QString> values{
        QStringLiteral("a") + QChar(0) + QStringLiteral("f"),
        QString(QChar(0xd800)), QString(QChar(0xdc00)),
        QStringLiteral("false") + QChar(0), QStringLiteral("12") + QChar(0) + QStringLiteral("3"),
        QStringLiteral("a,;") + QChar(0xd800) + QStringLiteral("f"),
        QStringLiteral("@prefix,;=\"") + QChar(0) + QStringLiteral("f")};
    for (ushort code = 0; code <= 0xff; ++code)
        values.append(QStringLiteral("x") + QChar(0) + QChar(code));
    for (qsizetype index = 0; index < values.size(); ++index) {
        const QString path = directory.filePath(QStringLiteral("native-utf16-%1.conf").arg(index));
        if (index == 1 || index == 2 || index == 5) {
            const QByteArray encoded = index == 1 ? QByteArrayLiteral("\\xd800")
                : index == 2 ? QByteArrayLiteral("\\xdc00")
                             : QByteArrayLiteral("\"a,;\\xd800\\x66\"");
            QFile raw(path);
            QVERIFY(raw.open(QIODevice::WriteOnly));
            raw.write("[Explorer]\ncurrentPath=" + encoded + "\nshowPreview=" + encoded
                      + "\nzoomLevel=" + encoded + '\n');
        } else {
            QSettings writer(path, QSettings::IniFormat);
            writer.setValue(QStringLiteral("Explorer/currentPath"), values[index]);
            writer.setValue(QStringLiteral("Explorer/showPreview"), values[index]);
            writer.setValue(QStringLiteral("Explorer/zoomLevel"), values[index]);
            writer.sync();
            QCOMPARE(writer.status(), QSettings::NoError);
        }
        QSettings reference(path, QSettings::IniFormat);
        QFile input(path);
        QVERIFY(input.open(QIODevice::ReadOnly));
        const auto source = input.readAll();
        QVERIFY2(explorer_settings_ini_compatible(path.toUtf8().constData()), source.constData());
        const auto loaded = SettingsService(path).load();
        QVERIFY2(loaded.currentPath == reference.value(QStringLiteral("Explorer/currentPath")).toString(), source.constData());
        QCOMPARE(loaded.showPreview, reference.value(QStringLiteral("Explorer/showPreview")).toBool());
        QCOMPARE(loaded.zoomLevel, reference.value(QStringLiteral("Explorer/zoomLevel")).toDouble());
    }
}

void SettingsServiceTest::decodesQtDoubleVariantStreams()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    QList<double> values{-0.0, 0.5, -0.5, std::nextafter(0.5, 0.0),
                         std::nextafter(-0.5, 0.0), 1.25, 1.2345678, 1e-5, 1e6, 1e-4, 1e-3, 1e5,
                         1.2345678901234567, std::numeric_limits<double>::denorm_min(),
                         std::numeric_limits<double>::max(),
                         std::numeric_limits<double>::infinity(),
                         -std::numeric_limits<double>::infinity(),
                         std::numeric_limits<double>::quiet_NaN()};
    const qsizetype ambiguousIndex = values.size();
    values.append(2181495296738027.25);
    quint64 bits = 0x243f6a8885a308d3ULL;
    for (int i = 0; i < 10000; ++i) {
        bits ^= bits << 13; bits ^= bits >> 7; bits ^= bits << 17;
        double value;
        std::memcpy(&value, &bits, sizeof(value));
        if (std::isfinite(value)) values.append(value);
    }
    for (qsizetype index = 0; index < values.size(); ++index) {
        const QString path = directory.filePath(QStringLiteral("variant-double-%1.conf").arg(index));
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        const QByteArray encoded = qtVariantIniValue(QVariant(values[index]));
        const QByteArray contents = QByteArrayLiteral("[Explorer]\ncurrentPath=") + encoded
            + QByteArrayLiteral("\nshowPreview=") + encoded
            + QByteArrayLiteral("\nzoomLevel=") + encoded + '\n';
        QCOMPARE(file.write(contents), contents.size());
        file.close();
        const bool direct = explorer_settings_ini_compatible(path.toUtf8().constData());
        if (index == 0 || index == 1 || index == 5)
            QVERIFY2(direct, qPrintable(QString::number(index)));
        if (index == ambiguousIndex)
            QVERIFY(!direct);
        QSettings reference(path, QSettings::IniFormat);
        const auto loaded = SettingsService(path).load();
        QCOMPARE(loaded.currentPath, reference.value(QStringLiteral("Explorer/currentPath")).toString());
        QVERIFY2(loaded.showPreview == reference.value(QStringLiteral("Explorer/showPreview")).toBool(),
                 qPrintable(QString::number(values[index], 'g', 17)));
        const double expected = reference.value(QStringLiteral("Explorer/zoomLevel")).toDouble();
        if (std::isnan(expected)) QVERIFY(std::isnan(loaded.zoomLevel));
        else QCOMPARE(loaded.zoomLevel, expected);
    }
}

void SettingsServiceTest::comparesQtVariantEscapingAcrossPrintablePayloads()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    for (ushort code = 0; code <= 0xff; ++code) {
        const QString path = directory.filePath(QStringLiteral("variant-byte-%1.conf").arg(code));
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        const QByteArray contents = QByteArrayLiteral("[Explorer]\ncurrentPath=")
            + qtVariantIniValue(QString(QChar(code))) + '\n';
        QCOMPARE(file.write(contents), contents.size());
        file.close();

        QSettings reference(path, QSettings::IniFormat);
        const QString expected = reference.value(QStringLiteral("Explorer/currentPath")).toString();
        const bool compatible = explorer_settings_ini_compatible(path.toUtf8().constData());
        QVERIFY(compatible);
        const ExplorerSettings actual = SettingsService(path).load();
        QCOMPARE(actual.currentPath, expected);
        if (compatible) {
            QVERIFY2(actual.currentPath == expected, qPrintable(QString::number(code)));
        }
    }
}

void SettingsServiceTest::fallsBackForOversizedQtVariantEscapes()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QList<QByteArray> escapedStreams{
        QByteArrayLiteral("\\x10000\\x0\\x0\\xa\\x0\\x0\\x0\\x2\\x0x"),
        QByteArrayLiteral("\\777\\0\\0\\n\\0\\0\\0\\2\\0x"),
    };
    for (qsizetype index = 0; index < escapedStreams.size(); ++index) {
        const QString path = directory.filePath(QStringLiteral("variant-oversized-escape-%1.conf").arg(index));
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        const QByteArray contents = QByteArrayLiteral("[Explorer]\ncurrentPath=@Variant(")
            + escapedStreams[index] + QByteArrayLiteral(")\n");
        QCOMPARE(file.write(contents), contents.size());
        file.close();

        QVERIFY(!explorer_settings_ini_compatible(path.toUtf8().constData()));
        QSettings reference(path, QSettings::IniFormat);
        QCOMPARE(SettingsService(path).load().currentPath,
                 reference.value(QStringLiteral("Explorer/currentPath")).toString());
    }
}

void SettingsServiceTest::comparesEscapedAndUtf8ByteArrayConversions()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QList<QList<QByteArray>> values{
        {QByteArrayLiteral("@ByteArray(escaped\\nline)"), QByteArrayLiteral("@ByteArray(true)"), QByteArrayLiteral("@ByteArray(123\\x2e)")},
        {QByteArrayLiteral("@ByteArray(caf\\xC3\\xA9-\\xE6\\x96\\x87\\xE4\\xBB\\xB6)"), QByteArrayLiteral("@ByteArray(false)"), QByteArrayLiteral("@ByteArray(-2.5)")},
        {QByteArrayLiteral("@ByteArray(café-文件)"), QByteArrayLiteral("@ByteArray(true)"), QByteArrayLiteral("@ByteArray(0)")},
        {QByteArrayLiteral("@ByteArray(\\x00)"), QByteArrayLiteral("@ByteArray(true)"), QByteArrayLiteral("@ByteArray(0)")},
    };
    for (qsizetype i = 0; i < values.size(); ++i) {
        const QString path = directory.filePath(QStringLiteral("byte-array-%1.conf").arg(i));
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        const QByteArray contents = QByteArrayLiteral("[Explorer]\ncurrentPath=") + values[i][0]
            + QByteArrayLiteral("\nshowPreview=") + values[i][1]
            + QByteArrayLiteral("\nzoomLevel=") + values[i][2]
            + QByteArrayLiteral("\n[Other]\nkeep=preserved\n");
        QCOMPARE(file.write(contents), contents.size());
        file.close();
        QSettings reference(path, QSettings::IniFormat);
        const QString expectedText = reference.value(QStringLiteral("Explorer/currentPath")).toString();
        const bool expectedBool = reference.value(QStringLiteral("Explorer/showPreview")).toBool();
        const double expectedNumber = reference.value(QStringLiteral("Explorer/zoomLevel")).toDouble();
        QVERIFY2(explorer_settings_ini_compatible(path.toUtf8().constData()), values[i][0].constData());
        const auto actual = SettingsService(path).load();
        QCOMPARE(actual.currentPath, expectedText);
        QCOMPARE(actual.showPreview, expectedBool);
        QCOMPARE(actual.zoomLevel, expectedNumber);
        QVERIFY(SettingsService(path).save(actual));
        reference.sync();
        QCOMPARE(reference.value(QStringLiteral("Explorer/currentPath")).toString(), expectedText);
        QCOMPARE(reference.value(QStringLiteral("Explorer/showPreview")).toBool(), expectedBool);
        QCOMPARE(reference.value(QStringLiteral("Explorer/zoomLevel")).toDouble(), expectedNumber);
        QCOMPARE(reference.value(QStringLiteral("Other/keep")).toString(), QStringLiteral("preserved"));
    }
}

void SettingsServiceTest::decodesArbitraryQtIniByteArrays()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    QList<QByteArray> values{QByteArrayLiteral("\\0"), QByteArrayLiteral("\\xef\\xbb\\xbf"),
                             QByteArrayLiteral("\\xef\\xbb\\xbffalse"),
                             QByteArrayLiteral("false\\0"), QByteArrayLiteral("0\\0"),
                             QByteArrayLiteral("\\xc0\\x80"), QByteArrayLiteral("\\xe2\\x82"),
                             QStringLiteral("café-文件-🚀").toUtf8(),
                             QByteArrayLiteral("\\") + QStringLiteral("é文件🚀").toUtf8()};
    for (int byte = 0; byte <= 255; ++byte)
        values.append(QByteArrayLiteral("\\x") + QByteArray::number(byte, 16));
    for (ushort scalar = 0x80; scalar <= 0xff; ++scalar)
        values.append(QString(QChar(scalar)).toUtf8());
    for (char32_t scalar : {char32_t(0x100), char32_t(0x7ff), char32_t(0x800),
                            char32_t(0xd7ff), char32_t(0xe000), char32_t(0xfeff),
                            char32_t(0x10000), char32_t(0x10ffff)})
        values.append(QString::fromUcs4(&scalar, 1).toUtf8());
    for (qsizetype index = 0; index < values.size(); ++index) {
        const QString path = directory.filePath(QStringLiteral("ini-bytes-%1.conf").arg(index));
        const auto encoded = QByteArrayLiteral("@ByteArray(") + values[index] + ')';
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("[Explorer]\ncurrentPath=" + encoded + "\nshowPreview=" + encoded + '\n');
        file.close();
        QSettings reference(path, QSettings::IniFormat);
        QVERIFY2(explorer_settings_ini_compatible(path.toUtf8().constData()), encoded.constData());
        const auto loaded = SettingsService(path).load();
        QCOMPARE(loaded.currentPath, reference.value(QStringLiteral("Explorer/currentPath")).toString());
        QCOMPARE(loaded.showPreview, reference.value(QStringLiteral("Explorer/showPreview")).toBool());
    }
}

void SettingsServiceTest::comparesByteArrayEscapeMatrixAndConversions()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QList<QByteArray> escapes{
        QByteArrayLiteral("a\\sb"), QByteArrayLiteral("a\\,b"),
        QByteArrayLiteral("a\\\"b"), QByteArrayLiteral("a\\\\b"),
        QByteArrayLiteral("a\\'b"), QByteArrayLiteral("a\\?b"),
        QByteArrayLiteral("a\\qb"), QByteArrayLiteral("\\101"),
        QByteArrayLiteral("\\xG"), QByteArrayLiteral("x(a);b"),
        QByteArrayLiteral("a\\n\\t\\r\\a\\b\\f\\v"),
        QByteArrayLiteral("caf\\xC3\\xA9"), QByteArrayLiteral("@@tag"),
        QByteArrayLiteral("a,b"), QByteArrayLiteral("a;b"),
    };
    for (qsizetype i = 0; i < escapes.size(); ++i) {
        const QString path = directory.filePath(QStringLiteral("byte-escape-%1.conf").arg(i));
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        const QByteArray contents = QByteArrayLiteral("[Explorer]\ncurrentPath=@ByteArray(") + escapes[i]
            + QByteArrayLiteral(")\nshowPreview=@ByteArray(f\\x61lse)\nzoomLevel=@ByteArray(1\\x2e)\n")
            + QByteArrayLiteral("[Other]\nkeep=preserved\n");
        QCOMPARE(file.write(contents), contents.size());
        file.close();
        QSettings reference(path, QSettings::IniFormat);
        const QString expectedText = reference.value(QStringLiteral("Explorer/currentPath")).toString();
        const bool expectedBool = reference.value(QStringLiteral("Explorer/showPreview")).toBool();
        const double expectedNumber = reference.value(QStringLiteral("Explorer/zoomLevel")).toDouble();
        const bool compatible = explorer_settings_ini_compatible(path.toUtf8().constData());
        const bool ambiguous = i == 1 || i == 9 || i == 13 || i == 14;
        QVERIFY2(compatible == !ambiguous, qPrintable(QString::number(i)));
        const auto actual = SettingsService(path).load();
        QCOMPARE(actual.currentPath, expectedText);
        QCOMPARE(actual.showPreview, expectedBool);
        QCOMPARE(actual.zoomLevel, expectedNumber);
        QVERIFY(SettingsService(path).save(actual));
        reference.sync();
        QCOMPARE(reference.value(QStringLiteral("Other/keep")).toString(), QStringLiteral("preserved"));
        QCOMPARE(reference.value(QStringLiteral("Explorer/currentPath")).toString(), expectedText);
        QCOMPARE(reference.value(QStringLiteral("Explorer/showPreview")).toBool(), expectedBool);
        QCOMPARE(reference.value(QStringLiteral("Explorer/zoomLevel")).toDouble(), expectedNumber);
    }

    const QString booleanPath = directory.filePath(QStringLiteral("byte-bool.conf"));
    QFile booleanFile(booleanPath);
    QVERIFY(booleanFile.open(QIODevice::WriteOnly));
    const QByteArray booleanContents = QByteArrayLiteral(
        "[Explorer]\ncurrentPath=plain\nshowPreview=@ByteArray(f\\x61lse)\nzoomLevel=@ByteArray(1\\x2e)\n");
    QCOMPARE(booleanFile.write(booleanContents), booleanContents.size());
    booleanFile.close();
    QVERIFY(explorer_settings_ini_compatible(booleanPath.toUtf8().constData()));
    QSettings booleanReference(booleanPath, QSettings::IniFormat);
    const auto booleanActual = SettingsService(booleanPath).load();
    QCOMPARE(booleanActual.showPreview, booleanReference.value(QStringLiteral("Explorer/showPreview")).toBool());
    QCOMPARE(booleanActual.zoomLevel, booleanReference.value(QStringLiteral("Explorer/zoomLevel")).toDouble());
    QVERIFY(SettingsService(booleanPath).save(booleanActual));
    booleanReference.sync();
    QCOMPARE(booleanReference.value(QStringLiteral("Explorer/showPreview")).toBool(), booleanActual.showPreview);
    QCOMPARE(booleanReference.value(QStringLiteral("Explorer/zoomLevel")).toDouble(), booleanActual.zoomLevel);
}

void SettingsServiceTest::comparesPrintableAsciiByteArrayPayloads()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    int fixture = 0;
    for (int code = 0x20; code <= 0x7e; ++code) {
        for (int placement = 0; placement < 2; ++placement) {
            QByteArray payload;
            if (placement == 1) payload = QByteArrayLiteral("pre");
            payload.append(char(code));
            if (placement == 1) payload.append(QByteArrayLiteral("post"));
            const QString path = directory.filePath(QStringLiteral("printable-%1.conf").arg(fixture++));
            QFile file(path);
            QVERIFY(file.open(QIODevice::WriteOnly));
            const QByteArray contents = QByteArrayLiteral("[Explorer]\ncurrentPath=@ByteArray(") + payload
                + QByteArrayLiteral(")\n");
            QCOMPARE(file.write(contents), contents.size());
            file.close();

            QSettings reference(path, QSettings::IniFormat);
            const QString expectedText = reference.value(QStringLiteral("Explorer/currentPath")).toString();
            const bool compatible = explorer_settings_ini_compatible(path.toUtf8().constData());
            const auto actual = SettingsService(path).load();
            QCOMPARE(actual.currentPath, expectedText);
            if (compatible) {
                QVERIFY2(actual.currentPath == expectedText,
                         qPrintable(QStringLiteral("ASCII %1 placement %2")
                                        .arg(code).arg(placement)));
            }
        }
    }
}

void SettingsServiceTest::preservesFilePermissionsAndMatchesQtSymlinkBehavior()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString serviceTarget = directory.filePath(QStringLiteral("service-target.conf"));
    const QString qtTarget = directory.filePath(QStringLiteral("qt-target.conf"));
    const QString serviceLink = directory.filePath(QStringLiteral("service-link.conf"));
    const QString qtLink = directory.filePath(QStringLiteral("qt-link.conf"));
    for (const QString &path : {serviceTarget, qtTarget}) {
        QSettings settings(path, QSettings::IniFormat);
        settings.setValue(QStringLiteral("Other/retain"), QStringLiteral("yes"));
        settings.sync();
        QVERIFY(settings.status() == QSettings::NoError);
    }
    QVERIFY(QFile::setPermissions(serviceTarget, QFile::ReadOwner | QFile::WriteOwner
                                                     | QFile::ReadGroup));
    QVERIFY(QFile::setPermissions(qtTarget, QFile::ReadOwner | QFile::WriteOwner
                                               | QFile::ReadGroup));

    ExplorerSettings settings;
    settings.currentPath = QStringLiteral("/permissions");
    QVERIFY(SettingsService(serviceTarget).save(settings));
    QSettings qtSettings(qtTarget, QSettings::IniFormat);
    qtSettings.setValue(QStringLiteral("Explorer/currentPath"), settings.currentPath);
    qtSettings.sync();
    QCOMPARE(QFileInfo(serviceTarget).permissions(), QFileInfo(qtTarget).permissions());

    QVERIFY(QFile::link(serviceTarget, serviceLink));
    QVERIFY(QFile::link(qtTarget, qtLink));
    settings.currentPath = QStringLiteral("/symlink");
    QVERIFY(SettingsService(serviceLink).save(settings));
    QSettings qtSymlink(qtLink, QSettings::IniFormat);
    qtSymlink.setValue(QStringLiteral("Explorer/currentPath"), settings.currentPath);
    qtSymlink.sync();
    QCOMPARE(QFileInfo(serviceLink).isSymLink(), QFileInfo(qtLink).isSymLink());
    QCOMPARE(QSettings(serviceLink, QSettings::IniFormat)
                 .value(QStringLiteral("Explorer/currentPath")).toString(),
             QSettings(qtLink, QSettings::IniFormat)
                 .value(QStringLiteral("Explorer/currentPath")).toString());
}

void SettingsServiceTest::handlesBomAndPercentEncodedQtKeysWithoutQSettingsFallback()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QList<QPair<QString, QByteArray>> fixtures{
        {QStringLiteral("percent.conf"),
         QByteArrayLiteral("[Explorer]\ncurrent%50ath=/escaped-key\nshowPreview=true\nOther%2Ekeep=retained\n")},
        {QStringLiteral("bom.conf"),
         QByteArray::fromHex("efbbbf")
             + QByteArrayLiteral("[Explorer]\ncurrentPath=/bom\nshowPreview=true\n")},
    };
    for (const auto &[name, bytes] : fixtures) {
        const QString path = directory.filePath(name);
        QFile raw(path);
        QVERIFY(raw.open(QIODevice::WriteOnly));
        QCOMPARE(raw.write(bytes), bytes.size());
        raw.close();

        const QByteArray encodedPath = QFile::encodeName(path);
        QVERIFY2(explorer_settings_ini_compatible(encodedPath.constData()),
                 "valid Qt BOM/percent syntax should use the Rust codec");

        QSettings reference(path, QSettings::IniFormat);
        const QString expectedPath = reference.value(QStringLiteral("Explorer/currentPath")).toString();
        const bool expectedPreview = reference.value(QStringLiteral("Explorer/showPreview")).toBool();
        QCOMPARE(expectedPath, name == QStringLiteral("percent.conf")
                                   ? QStringLiteral("/escaped-key")
                                   : QStringLiteral("/bom"));
        QVERIFY(expectedPreview);
        const ExplorerSettings loaded = SettingsService(path).load();
        QCOMPARE(loaded.currentPath, expectedPath);
        QCOMPARE(loaded.showPreview, expectedPreview);

        ExplorerSettings updated = loaded;
        updated.currentPath += QStringLiteral("/saved");
        QVERIFY(SettingsService(path).save(updated));
        QSettings afterSave(path, QSettings::IniFormat);
        QCOMPARE(afterSave.value(QStringLiteral("Explorer/currentPath")).toString(), updated.currentPath);
        if (name == QStringLiteral("percent.conf"))
            QCOMPARE(afterSave.value(QStringLiteral("Explorer/Other.keep")).toString(), QStringLiteral("retained"));
        if (name == QStringLiteral("bom.conf")) {
            QFile saved(path);
            QVERIFY(saved.open(QIODevice::ReadOnly));
            QVERIFY(saved.readAll().startsWith(QByteArray::fromHex("efbbbf")));
        }
    }
}

void SettingsServiceTest::decodesQtUnicodeNamesAndPreservesValuesAndAliases()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString path = directory.filePath(QStringLiteral("unicode-escapes.conf"));
    const QByteArray fixture = QByteArrayLiteral(
        "[Explorer]\n"
        "currentPath=/café/🚀\n"
        "showPreview=true\n"
        "[Other%U0020Settings]\n"
        "keep%U0020%UD83D%UDE80=retained\n");
    QFile raw(path);
    QVERIFY(raw.open(QIODevice::WriteOnly));
    QCOMPARE(raw.write(fixture), fixture.size());
    raw.close();

    QSettings reference(path, QSettings::IniFormat);
    const QString expectedPath = reference.value(QStringLiteral("Explorer/currentPath")).toString();
    QVERIFY2(explorer_settings_ini_compatible(path.toUtf8().constData()),
             "%U UTF-16 escapes with a valid surrogate pair should use the Rust codec");
    const ExplorerSettings loaded = SettingsService(path).load();
    QCOMPARE(loaded.currentPath, expectedPath);
    QCOMPARE(loaded.currentPath, QString::fromUtf8("/café/🚀"));
    QVERIFY(loaded.showPreview);

    ExplorerSettings updated = loaded;
    updated.currentPath += QStringLiteral("/saved");
    QVERIFY(SettingsService(path).save(updated));
    QSettings afterSave(path, QSettings::IniFormat);
    QCOMPARE(afterSave.value(QStringLiteral("Explorer/currentPath")).toString(), updated.currentPath);
    QCOMPARE(afterSave.value(QStringLiteral("Other Settings/keep 🚀")).toString(),
             QStringLiteral("retained"));

    // Qt reserves %Uxxxx for encoded names; in values these spellings are
    // ordinary text and must remain unchanged by the Rust codec too.
    const QString valuePath = directory.filePath(QStringLiteral("unicode-value.conf"));
    QFile valueFile(valuePath);
    QVERIFY(valueFile.open(QIODevice::WriteOnly));
    const QByteArray valueFixture = QByteArrayLiteral(
        "[Explorer]\ncurrentPath=/literal-%U00E9-%U0041\nshowPreview=true\n");
    QCOMPARE(valueFile.write(valueFixture), valueFixture.size());
    valueFile.close();
    QSettings valueReference(valuePath, QSettings::IniFormat);
    const QString expectedLiteral =
        valueReference.value(QStringLiteral("Explorer/currentPath")).toString();
    QCOMPARE(expectedLiteral, QStringLiteral("/literal-%U00E9-%U0041"));
    QVERIFY(explorer_settings_ini_compatible(valuePath.toUtf8().constData()));
    SettingsService valueService(valuePath);
    const ExplorerSettings valueSettings = valueService.load();
    QCOMPARE(valueSettings.currentPath, expectedLiteral);
    QVERIFY(valueService.save(valueSettings));
    valueReference.sync();
    QCOMPARE(valueReference.value(QStringLiteral("Explorer/currentPath")).toString(),
             expectedLiteral);

    // QSettings treats differently encoded spellings of the same key as an
    // alias. The Rust validator must retain its duplicate-key fallback.
    const QString aliasPath = directory.filePath(QStringLiteral("unicode-alias.conf"));
    QFile alias(aliasPath);
    QVERIFY(alias.open(QIODevice::WriteOnly));
    const QByteArray aliasFixture = QByteArrayLiteral(
        "[Explorer]\ncurrentPath=/first\ncurrent%U0050ath=/second\n");
    QCOMPARE(alias.write(aliasFixture), aliasFixture.size());
    alias.close();
    QVERIFY(!explorer_settings_ini_compatible(aliasPath.toUtf8().constData()));
    QSettings aliasReference(aliasPath, QSettings::IniFormat);
    QCOMPARE(SettingsService(aliasPath).load().currentPath,
             aliasReference.value(QStringLiteral("Explorer/currentPath")).toString());
}

void SettingsServiceTest::fallsBackForAmbiguousOrUnverifiedQtPercentEscapes()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QList<QPair<QString, QByteArray>> fixtures{
        {QStringLiteral("duplicate-section.conf"),
         QByteArrayLiteral("[Explorer]\ncurrentPath=/first\n[%45xplorer]\ncurrentPath=/second\n")},
        {QStringLiteral("duplicate-key.conf"),
         QByteArrayLiteral("[Explorer]\ncurrentPath=/first\ncurrent%50ath=/second\n")},
        {QStringLiteral("malformed-name.conf"),
         QByteArrayLiteral("[Explorer]\ncurrent%ZZpath=/wrong\ncurrentPath=/right\n")},
        {QStringLiteral("malformed-unicode-name.conf"),
         QByteArrayLiteral("[Explorer]\ncurrent%U00G9Path=/wrong\ncurrentPath=/right\n")},
        {QStringLiteral("unpaired-unicode-surrogate-name.conf"),
         QByteArrayLiteral("[Explorer]\ncurrent%UD800Path=/wrong\ncurrentPath=/right\n")},
    };
    for (const auto &[name, bytes] : fixtures) {
        const QString path = directory.filePath(name);
        QFile raw(path);
        QVERIFY(raw.open(QIODevice::WriteOnly));
        QCOMPARE(raw.write(bytes), bytes.size());
        raw.close();

        const QByteArray encodedPath = path.toUtf8();
        QVERIFY2(!explorer_settings_ini_compatible(encodedPath.constData()),
                 "ambiguous or unverified Qt percent syntax must use QSettings");

        QSettings reference(path, QSettings::IniFormat);
        const QString expectedPath = reference.value(QStringLiteral("Explorer/currentPath")).toString();
        QCOMPARE(SettingsService(path).load().currentPath, expectedPath);
    }
}

void SettingsServiceTest::roundTripsUtf16StringsThroughRustIni()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    QString value = QStringLiteral("/before");
    value.append(QChar(0));
    value.append(QChar(1));
    value.append(QStringLiteral("after"));

    QList<QString> values{value, QString(QChar(0xd800)), QString(QChar(0xdc00)),
                          QStringLiteral("x,=;") + QChar(0xd800) + QStringLiteral("f0")};
    for (ushort code = 0; code <= 0xff; ++code)
        values.append(QString(QChar(0xd800)) + QChar(code));
    for (qsizetype index = 0; index < values.size(); ++index) {
        const QString path = directory.filePath(QStringLiteral("controls-%1.conf").arg(index));
        ExplorerSettings settings;
        settings.currentPath = values[index];
        QVERIFY(SettingsService(path).save(settings));
        QFile file(path);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QVERIFY(file.readAll().contains("@Variant("));
        QSettings reference(path, QSettings::IniFormat);
        reference.sync();
        QCOMPARE(reference.status(), QSettings::NoError);
        QCOMPARE(reference.value(QStringLiteral("Explorer/currentPath")).toString(), values[index]);
        QCOMPARE(SettingsService(path).load().currentPath, values[index]);
    }
}

void SettingsServiceTest::matchesQtDoubleConversionForExtremeStrings()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QList<QString> inputs{
        QStringLiteral("1.25"), QStringLiteral("inf"), QStringLiteral("-inf"),
        QStringLiteral("nan"), QStringLiteral("1e9999"), QStringLiteral(" 1.25 "),
        QStringLiteral("invalid-number"),
    };
    for (qsizetype index = 0; index < inputs.size(); ++index) {
        const QString path = directory.filePath(QString::number(index) + QStringLiteral(".conf"));
        QSettings reference(path, QSettings::IniFormat);
        reference.setValue(QStringLiteral("Explorer/zoomLevel"), inputs[index]);
        reference.sync();
        const double expected = reference.value(QStringLiteral("Explorer/zoomLevel")).toDouble();
        const double actual = SettingsService(path).load().zoomLevel;
        if (std::isnan(expected)) {
            QVERIFY(std::isnan(actual));
        } else {
            QCOMPARE(actual, expected);
        }
    }
}

void SettingsServiceTest::fallsBackForNulAndUnpairedSurrogatePaths()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString prefixPath = directory.filePath(QStringLiteral("prefix.conf"));
    QSettings prefix(prefixPath, QSettings::IniFormat);
    prefix.setValue(QStringLiteral("Explorer/currentPath"), QStringLiteral("/prefix"));
    prefix.sync();

    const QString nulPath = prefixPath + QChar(0) + QStringLiteral("ignored");
    QSettings nulReference(nulPath, QSettings::IniFormat);
    nulReference.sync();
    QCOMPARE(SettingsService(nulPath).load().currentPath,
             nulReference.value(QStringLiteral("Explorer/currentPath")).toString());

    QString unpairedPath = directory.filePath(QStringLiteral("unpaired"));
    unpairedPath.append(QChar(0xd800));
    QSettings surrogateReference(unpairedPath, QSettings::IniFormat);
    surrogateReference.sync();
    QCOMPARE(SettingsService(unpairedPath).load().currentPath,
             surrogateReference.value(QStringLiteral("Explorer/currentPath")).toString());
}

void SettingsServiceTest::returnsLegacyDefaultsWhenFileIsMissing()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());

    SettingsService service(QDir(directory.path()).filePath(QStringLiteral("explorer.conf")));
    const ExplorerSettings settings = service.load();

    QCOMPARE(settings.currentPath, QString());
    QCOMPARE(settings.showPreview, false);
    QCOMPARE(settings.viewMode, QStringLiteral("list"));
    QCOMPARE(settings.sortField, QStringLiteral("name"));
    QCOMPARE(settings.sortAscending, true);
    QCOMPARE(settings.showHidden, false);
    QCOMPARE(settings.foldersFirst, true);
    QCOMPARE(settings.groupingEnabled, true);
    QCOMPARE(settings.zoomLevel, 1.0);
    QCOMPARE(settings.autoMountDeviceIdsJson, QStringLiteral("[]"));
    QCOMPARE(settings.sidebarFavoritesJson, QStringLiteral("[]"));
    QCOMPARE(settings.sidebarHiddenDefaultFavoritesJson, QStringLiteral("[]"));
}

void SettingsServiceTest::readsLegacyExplorerCategory()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString path = QDir(directory.path()).filePath(QStringLiteral("explorer.conf"));

    QSettings persisted(path, QSettings::IniFormat);
    persisted.beginGroup(QStringLiteral("Explorer"));
    persisted.setValue(QStringLiteral("currentPath"), QStringLiteral("/fixture/Home"));
    persisted.setValue(QStringLiteral("showPreview"), true);
    persisted.setValue(QStringLiteral("viewMode"), QStringLiteral("icon"));
    persisted.setValue(QStringLiteral("sortField"), QStringLiteral("date"));
    persisted.setValue(QStringLiteral("sortAsc"), false);
    persisted.setValue(QStringLiteral("showHidden"), true);
    persisted.setValue(QStringLiteral("foldersFirst"), false);
    persisted.setValue(QStringLiteral("groupingEnabled"), false);
    persisted.setValue(QStringLiteral("zoomLevel"), 1.65);
    persisted.setValue(QStringLiteral("autoMountDeviceIdsJson"), QStringLiteral("[\"usb-1\"]"));
    persisted.setValue(QStringLiteral("sidebarFavoritesJson"), QStringLiteral("[\"/fixture\"]"));
    persisted.setValue(
        QStringLiteral("sidebarHiddenDefaultFavoritesJson"),
        QStringLiteral("[\"/fixture/Hidden\"]"));
    persisted.endGroup();
    QVERIFY(persisted.status() == QSettings::NoError);

    const ExplorerSettings settings = SettingsService(path).load();
    QCOMPARE(settings.currentPath, QStringLiteral("/fixture/Home"));
    QCOMPARE(settings.showPreview, true);
    QCOMPARE(settings.viewMode, QStringLiteral("icon"));
    QCOMPARE(settings.sortField, QStringLiteral("date"));
    QCOMPARE(settings.sortAscending, false);
    QCOMPARE(settings.showHidden, true);
    QCOMPARE(settings.foldersFirst, false);
    QCOMPARE(settings.groupingEnabled, false);
    QCOMPARE(settings.zoomLevel, 1.65);
    QCOMPARE(settings.autoMountDeviceIdsJson, QStringLiteral("[\"usb-1\"]"));
    QCOMPARE(settings.sidebarFavoritesJson, QStringLiteral("[\"/fixture\"]"));
    QCOMPARE(settings.sidebarHiddenDefaultFavoritesJson, QStringLiteral("[\"/fixture/Hidden\"]"));
}

void SettingsServiceTest::writesLegacyExplorerCategory()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString path = QDir(directory.path()).filePath(QStringLiteral("explorer.conf"));

    ExplorerSettings expected;
    expected.currentPath = QStringLiteral("/fixture/Write");
    expected.showPreview = true;
    expected.viewMode = QStringLiteral("icon");
    expected.sortField = QStringLiteral("kind");
    expected.sortAscending = false;
    expected.showHidden = true;
    expected.foldersFirst = false;
    expected.groupingEnabled = false;
    expected.zoomLevel = 1.25;
    expected.autoMountDeviceIdsJson = QStringLiteral("[\"network-1\"]");
    expected.sidebarFavoritesJson = QStringLiteral("[\"/fixture/Favorites\"]");
    expected.sidebarHiddenDefaultFavoritesJson = QStringLiteral("[\"/fixture/Hidden\"]");

    SettingsService service(path);
    QVERIFY(service.save(expected));

    QSettings persisted(path, QSettings::IniFormat);
    persisted.beginGroup(QStringLiteral("Explorer"));
    QCOMPARE(persisted.value(QStringLiteral("currentPath")).toString(), expected.currentPath);
    QCOMPARE(persisted.value(QStringLiteral("showPreview")).toBool(), expected.showPreview);
    QCOMPARE(persisted.value(QStringLiteral("viewMode")).toString(), expected.viewMode);
    QCOMPARE(persisted.value(QStringLiteral("sortField")).toString(), expected.sortField);
    QCOMPARE(persisted.value(QStringLiteral("sortAsc")).toBool(), expected.sortAscending);
    QCOMPARE(persisted.value(QStringLiteral("showHidden")).toBool(), expected.showHidden);
    QCOMPARE(persisted.value(QStringLiteral("foldersFirst")).toBool(), expected.foldersFirst);
    QCOMPARE(
        persisted.value(QStringLiteral("groupingEnabled")).toBool(),
        expected.groupingEnabled);
    QCOMPARE(persisted.value(QStringLiteral("zoomLevel")).toDouble(), expected.zoomLevel);
    QCOMPARE(
        persisted.value(QStringLiteral("autoMountDeviceIdsJson")).toString(),
        expected.autoMountDeviceIdsJson);
    QCOMPARE(
        persisted.value(QStringLiteral("sidebarFavoritesJson")).toString(),
        expected.sidebarFavoritesJson);
    QCOMPARE(
        persisted.value(QStringLiteral("sidebarHiddenDefaultFavoritesJson")).toString(),
        expected.sidebarHiddenDefaultFavoritesJson);
}

QTEST_MAIN(SettingsServiceTest)

#include "tst_settings_service.moc"
