#include "services/thumbnail_preparation_policy.h"

#include <algorithm>
#include <cmath>
#include <utility>

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QUrl>

namespace Astrea::Explorer::Native::Services {

namespace {

constexpr qsizetype kMaxStateBytes = 1024 * 1024;
constexpr int kMaxHistoryRecords = 512;
constexpr int kMaxOverrides = 512;
constexpr int kMaxLearnedRoots = 16;
constexpr int kHistoryDays = 28;

bool pathIsValidFilesystemPath(const QString &path)
{
    if (path.isEmpty() || path.contains(QChar::Null) || !QDir::isAbsolutePath(path)) {
        return false;
    }

    const QUrl url(path);
    if (!url.scheme().isEmpty()) {
        const bool windowsDrive = path.size() >= 3 && path.at(1) == QLatin1Char(':')
            && (path.at(2) == QLatin1Char('/') || path.at(2) == QLatin1Char('\\'));
        if (!windowsDrive) {
            return false;
        }
    }
    return true;
}

QString normalizedPath(const QString &path)
{
    return QDir::cleanPath(path);
}

bool isAncestorOrSame(const QString &ancestor, const QString &path)
{
    if (ancestor == path) {
        return true;
    }
    if (ancestor == QStringLiteral("/")) {
        return path.startsWith(QLatin1Char('/'));
    }
    return path.startsWith(ancestor + QLatin1Char('/'));
}

bool isStrictAncestor(const QString &ancestor, const QString &path)
{
    return ancestor != path && isAncestorOrSame(ancestor, path);
}

QString modeName(ThumbnailPreparationPolicy::Mode mode)
{
    switch (mode) {
    case ThumbnailPreparationPolicy::Mode::Always:
        return QStringLiteral("always");
    case ThumbnailPreparationPolicy::Mode::OnOpen:
        return QStringLiteral("on-open");
    case ThumbnailPreparationPolicy::Mode::Automatic:
        return QStringLiteral("automatic");
    }
    return {};
}

bool parseMode(const QJsonValue &value, ThumbnailPreparationPolicy::Mode *mode)
{
    if (!value.isString()) {
        return false;
    }
    const QString name = value.toString();
    if (name == QStringLiteral("always")) {
        *mode = ThumbnailPreparationPolicy::Mode::Always;
    } else if (name == QStringLiteral("on-open")) {
        *mode = ThumbnailPreparationPolicy::Mode::OnOpen;
    } else if (name == QStringLiteral("automatic")) {
        *mode = ThumbnailPreparationPolicy::Mode::Automatic;
    } else {
        return false;
    }
    return true;
}

bool isProtectedHistoryRoot(
    const QString &path,
    const QMap<QString, ThumbnailPreparationPolicy::Mode> &modes,
    const QStringList &defaults)
{
    for (const QString &root : defaults) {
        if (isAncestorOrSame(root, path) || isAncestorOrSame(path, root)) {
            return true;
        }
    }
    for (auto it = modes.cbegin(); it != modes.cend(); ++it) {
        if (it.key() == path || isAncestorOrSame(it.key(), path)) {
            return true;
        }
    }
    return false;
}

} // namespace

ThumbnailPreparationPolicy::ThumbnailPreparationPolicy(QString stateFilePath, QStringList defaultRoots)
    : m_stateFilePath(std::move(stateFilePath))
{
    const QString home = normalizedPath(QDir::homePath());
    for (const QString &root : defaultRoots) {
        if (!pathIsValidFilesystemPath(root)) {
            continue;
        }
        const QString normalized = normalizedPath(root);
        if (normalized == QStringLiteral("/") || normalized == home) {
            continue;
        }
        if (!m_defaultRoots.contains(normalized)) {
            m_defaultRoots.append(normalized);
        }
    }
    std::sort(m_defaultRoots.begin(), m_defaultRoots.end());
}

bool ThumbnailPreparationPolicy::load()
{
    QMap<QString, Mode> loadedModes;
    QMap<QString, History> loadedHistory;

    QFile file(m_stateFilePath);
    if (!file.exists()) {
        m_modes.clear();
        m_history.clear();
        return true;
    }
    if (!file.open(QIODevice::ReadOnly) || file.size() < 0 || file.size() > kMaxStateBytes) {
        return false;
    }
    const QByteArray bytes = file.read(kMaxStateBytes + 1);
    if (bytes.size() > kMaxStateBytes || file.error() != QFileDevice::NoError) {
        return false;
    }

    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(bytes, &parseError);
    if (parseError.error != QJsonParseError::NoError || !document.isObject()) {
        return false;
    }
    const QJsonObject envelope = document.object();
    const QJsonValue versionValue = envelope.value(QStringLiteral("version"));
    const QJsonValue modesValue = envelope.value(QStringLiteral("modes"));
    const QJsonValue historyValue = envelope.value(QStringLiteral("history"));
    if (!versionValue.isDouble() || versionValue.toDouble() != 1.0 || !modesValue.isArray()
        || !historyValue.isArray()) {
        return false;
    }

    const QJsonArray modes = modesValue.toArray();
    for (const QJsonValue &rowValue : modes) {
        if (!rowValue.isObject()) {
            continue;
        }
        const QJsonObject row = rowValue.toObject();
        const QJsonValue pathValue = row.value(QStringLiteral("path"));
        Mode parsedMode = Mode::Automatic;
        if (!pathValue.isString() || !parseMode(row.value(QStringLiteral("mode")), &parsedMode)
            || parsedMode == Mode::Automatic || !pathIsValidFilesystemPath(pathValue.toString())) {
            continue;
        }
        const QString path = normalizedPath(pathValue.toString());
        if (loadedModes.contains(path)) {
            continue;
        }
        if (loadedModes.size() >= kMaxOverrides) {
            break;
        }
        loadedModes.insert(path, parsedMode);
    }

    const QJsonArray history = historyValue.toArray();
    for (const QJsonValue &rowValue : history) {
        if (!rowValue.isObject()) {
            continue;
        }
        const QJsonObject row = rowValue.toObject();
        const QJsonValue pathValue = row.value(QStringLiteral("path"));
        const QJsonValue visitsValue = row.value(QStringLiteral("visits"));
        const QJsonValue promotedValue = row.value(QStringLiteral("promoted"));
        if (!pathValue.isString() || !visitsValue.isArray() || !promotedValue.isBool()
            || !pathIsValidFilesystemPath(pathValue.toString())) {
            continue;
        }
        const QString path = normalizedPath(pathValue.toString());
        if (loadedHistory.contains(path)) {
            continue;
        }
        if (loadedHistory.size() >= kMaxHistoryRecords) {
            break;
        }

        History entry;
        entry.promoted = promotedValue.toBool();
        const QJsonArray visits = visitsValue.toArray();
        for (const QJsonValue &visitValue : visits) {
            if (!visitValue.isString()) {
                continue;
            }
            const QString dateText = visitValue.toString();
            const QDate date = QDate::fromString(dateText, Qt::ISODate);
            if (date.isValid() && date.toString(Qt::ISODate) == dateText) {
                entry.visits.insert(date);
            }
        }
        if (entry.visits.size() > 0) {
            QList<QDate> orderedVisits = entry.visits.values();
            std::sort(orderedVisits.begin(), orderedVisits.end());
            while (orderedVisits.size() > kHistoryDays) {
                entry.visits.remove(orderedVisits.takeFirst());
            }
        }
        if (!entry.visits.isEmpty()) {
            loadedHistory.insert(path, entry);
        }
    }

    m_modes = std::move(loadedModes);
    m_history = std::move(loadedHistory);
    return true;
}

bool ThumbnailPreparationPolicy::save() const
{
    const QFileInfo stateInfo(m_stateFilePath);
    const QString parentPath = stateInfo.absolutePath();
    const bool parentExisted = QFileInfo::exists(parentPath);
    if (!QDir().mkpath(parentPath)) {
        return false;
    }
    if (!parentExisted) {
        if (!QFile::setPermissions(
                parentPath,
                QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner)) {
            return false;
        }
    }

    QJsonArray modes;
    for (auto it = m_modes.cbegin(); it != m_modes.cend(); ++it) {
        modes.append(QJsonObject {{QStringLiteral("path"), it.key()},
                                  {QStringLiteral("mode"), modeName(it.value())}});
    }

    QJsonArray history;
    for (auto it = m_history.cbegin(); it != m_history.cend(); ++it) {
        QList<QDate> visits = it.value().visits.values();
        std::sort(visits.begin(), visits.end());
        QJsonArray visitDates;
        for (const QDate &date : visits) {
            visitDates.append(date.toString(Qt::ISODate));
        }
        history.append(QJsonObject {{QStringLiteral("path"), it.key()},
                                    {QStringLiteral("visits"), visitDates},
                                    {QStringLiteral("promoted"), it.value().promoted}});
    }

    const QJsonObject envelope {{QStringLiteral("version"), 1},
                                {QStringLiteral("modes"), modes},
                                {QStringLiteral("history"), history}};
    const QByteArray bytes = QJsonDocument(envelope).toJson(QJsonDocument::Compact);
    if (bytes.size() > kMaxStateBytes) {
        return false;
    }
    QSaveFile file(m_stateFilePath);
    file.setDirectWriteFallback(false);
    if (!file.open(QIODevice::WriteOnly)) {
        return false;
    }
    if (file.write(bytes) != bytes.size()
        || !file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner)) {
        file.cancelWriting();
        return false;
    }
    return file.commit();
}

bool ThumbnailPreparationPolicy::recordVisit(const QString &path, const QDate &day)
{
    if (!pathIsValidFilesystemPath(path) || !day.isValid()) {
        return false;
    }
    const QString normalized = normalizedPath(path);
    auto historyIt = m_history.find(normalized);
    if (historyIt == m_history.end()) {
        if (m_history.size() >= kMaxHistoryRecords) {
            auto eviction = m_history.end();
            QDate oldest;
            auto findOldest = [this, &eviction, &oldest](bool skipProtected) {
                for (auto it = m_history.begin(); it != m_history.end(); ++it) {
                    if (skipProtected && isProtectedHistoryRoot(it.key(), m_modes, m_defaultRoots)) {
                        continue;
                    }
                    QDate latest;
                    for (const QDate &visitDate : it.value().visits) {
                        if (!latest.isValid() || visitDate > latest) {
                            latest = visitDate;
                        }
                    }
                    const bool earlier = !latest.isValid() ? oldest.isValid()
                                                           : oldest.isValid() && latest < oldest;
                    if (eviction == m_history.end() || earlier) {
                        eviction = it;
                        oldest = latest;
                    }
                }
            };
            findOldest(true);
            if (eviction == m_history.end()) {
                // History can be discarded independently; explicit mode rows remain intact.
                findOldest(false);
            }
            if (eviction == m_history.end()) {
                return false;
            }
            m_history.erase(eviction);
        }
        historyIt = m_history.insert(normalized, History{});
    }

    if (historyIt->visits.contains(day)) {
        return true;
    }
    // A restored clock must not leave a far-future row blocking real visits.
    // Preserve out-of-order visits within one history window.
    for (auto it = historyIt->visits.begin(); it != historyIt->visits.end();) {
        if (*it > day.addDays(kHistoryDays - 1)) {
            it = historyIt->visits.erase(it);
        } else {
            ++it;
        }
    }
    QDate newest = day;
    for (const QDate &visitDate : historyIt->visits) {
        if (visitDate > newest) {
            newest = visitDate;
        }
    }
    if (day < newest.addDays(-(kHistoryDays - 1))) {
        return true;
    }
    historyIt->visits.insert(day);
    const QDate cutoff = newest.addDays(-(kHistoryDays - 1));
    for (auto it = historyIt->visits.begin(); it != historyIt->visits.end();) {
        if (*it < cutoff) {
            it = historyIt->visits.erase(it);
        } else {
            ++it;
        }
    }
    return true;
}

bool ThumbnailPreparationPolicy::setMode(const QString &path, Mode modeValue)
{
    if (!pathIsValidFilesystemPath(path)
        || (modeValue != Mode::Automatic && modeValue != Mode::Always && modeValue != Mode::OnOpen)) {
        return false;
    }
    const QString normalized = normalizedPath(path);
    if (modeValue == Mode::Automatic) {
        m_modes.remove(normalized);
        return true;
    }
    if (!m_modes.contains(normalized) && m_modes.size() >= kMaxOverrides) {
        return false;
    }
    m_modes.insert(normalized, modeValue);
    return true;
}

ThumbnailPreparationPolicy::Mode ThumbnailPreparationPolicy::mode(const QString &path) const
{
    if (!pathIsValidFilesystemPath(path)) {
        return Mode::Automatic;
    }
    const QString normalized = normalizedPath(path);
    int longestMatch = -1;
    Mode result = Mode::Automatic;
    for (auto it = m_modes.cbegin(); it != m_modes.cend(); ++it) {
        if (isAncestorOrSame(it.key(), normalized) && it.key().size() > longestMatch) {
            longestMatch = it.key().size();
            result = it.value();
        }
    }
    return result;
}

double ThumbnailPreparationPolicy::score(const History &history, const QDate &today) const
{
    if (!today.isValid()) {
        return 0.0;
    }
    const QDate firstDay = today.addDays(-(kHistoryDays - 1));
    double total = 0.0;
    for (const QDate &visitDate : history.visits) {
        if (!visitDate.isValid() || visitDate < firstDay || visitDate > today) {
            continue;
        }
        const int ageDays = visitDate.daysTo(today);
        total += std::exp2(-static_cast<double>(ageDays) / 7.0);
    }
    return total;
}

bool ThumbnailPreparationPolicy::evaluatePromotions(const QDate &today)
{
    if (!today.isValid()) {
        return false;
    }
    bool changed = false;
    for (auto it = m_history.begin(); it != m_history.end(); ++it) {
        int distinctRecentVisits = 0;
        const QDate firstDay = today.addDays(-(kHistoryDays - 1));
        for (const QDate &visitDate : it.value().visits) {
            if (visitDate.isValid() && visitDate >= firstDay && visitDate <= today) {
                ++distinctRecentVisits;
            }
        }
        const double visitScore = score(it.value(), today);
        bool promoted = it.value().promoted;
        if (!promoted && distinctRecentVisits >= 3 && visitScore >= 2.5) {
            promoted = true;
        } else if (promoted && visitScore < 0.75) {
            promoted = false;
        }
        if (promoted != it.value().promoted) {
            it.value().promoted = promoted;
            changed = true;
        }
    }
    return changed;
}

QStringList ThumbnailPreparationPolicy::preparedRoots(const QDate &today)
{
    evaluatePromotions(today);

    QStringList result;
    auto appendIfAllowed = [this, &result](const QString &root, bool explicitAlways) {
        const Mode effectiveMode = mode(root);
        if (effectiveMode == Mode::OnOpen && !explicitAlways) {
            return;
        }
        if (!result.contains(root)) {
            result.append(root);
        }
    };

    for (const QString &root : m_defaultRoots) {
        appendIfAllowed(root, false);
    }
    for (auto it = m_modes.cbegin(); it != m_modes.cend(); ++it) {
        if (it.value() == Mode::Always) {
            appendIfAllowed(it.key(), true);
        }
    }

    struct RankedRoot
    {
        QString path;
        double score = 0.0;
    };
    QList<RankedRoot> learned;
    for (auto it = m_history.cbegin(); it != m_history.cend(); ++it) {
        if (!it.value().promoted || result.contains(it.key()) || mode(it.key()) == Mode::OnOpen) {
            continue;
        }
        learned.append({it.key(), score(it.value(), today)});
    }
    std::sort(learned.begin(), learned.end(), [](const RankedRoot &left, const RankedRoot &right) {
        if (left.score != right.score) {
            return left.score > right.score;
        }
        return left.path < right.path;
    });
    int learnedCount = 0;
    for (const RankedRoot &root : learned) {
        if (learnedCount >= kMaxLearnedRoots) {
            break;
        }
        appendIfAllowed(root.path, false);
        if (result.contains(root.path)) {
            ++learnedCount;
        }
    }
    return result;
}

bool ThumbnailPreparationPolicy::shouldPrepare(const QString &path, const QDate &today)
{
    if (!pathIsValidFilesystemPath(path)) {
        return false;
    }
    evaluatePromotions(today);
    const QString normalized = normalizedPath(path);
    const Mode explicitMode = mode(normalized);
    if (explicitMode == Mode::Always) {
        return true;
    }
    if (explicitMode == Mode::OnOpen) {
        return false;
    }
    for (const QString &root : m_defaultRoots) {
        if (isAncestorOrSame(root, normalized)) {
            return true;
        }
    }
    const QStringList roots = preparedRoots(today);
    for (const QString &root : roots) {
        if (isAncestorOrSame(root, normalized)) {
            return true;
        }
    }
    return false;
}

} // namespace Astrea::Explorer::Native::Services
