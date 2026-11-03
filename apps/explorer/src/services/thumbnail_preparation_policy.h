#pragma once

#include <QDate>
#include <QMap>
#include <QSet>
#include <QString>
#include <QStringList>

namespace Astrea::Explorer::Native::Services {

class ThumbnailPreparationPolicy final
{
public:
    enum class Mode { Automatic, Always, OnOpen };

    explicit ThumbnailPreparationPolicy(QString stateFilePath, QStringList defaultRoots = {});

    bool load();
    bool save() const;
    bool recordVisit(const QString &path, const QDate &day);
    bool setMode(const QString &path, Mode mode);
    Mode mode(const QString &path) const;
    QStringList preparedRoots(const QDate &today);
    bool shouldPrepare(const QString &path, const QDate &today);

private:
    struct History
    {
        QSet<QDate> visits;
        bool promoted = false;
    };

    QString m_stateFilePath;
    QStringList m_defaultRoots;
    QMap<QString, Mode> m_modes;
    QMap<QString, History> m_history;

    double score(const History &history, const QDate &today) const;
    bool evaluatePromotions(const QDate &today);
};

} // namespace Astrea::Explorer::Native::Services
