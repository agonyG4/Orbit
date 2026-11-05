#pragma once

#include <QDate>
#include <QString>
#include <QStringList>
#include <memory>

#include "explorer_core.h"

namespace Astrea::Explorer::Native::Services {

class ThumbnailPreparationPolicy final
{
public:
    enum class Mode { Automatic, Always, OnOpen };

    explicit ThumbnailPreparationPolicy(QString stateFilePath, QStringList defaultRoots = {});
    ThumbnailPreparationPolicy(const ThumbnailPreparationPolicy &other);
    ThumbnailPreparationPolicy &operator=(const ThumbnailPreparationPolicy &other);
    ThumbnailPreparationPolicy(ThumbnailPreparationPolicy &&) noexcept = default;
    ThumbnailPreparationPolicy &operator=(ThumbnailPreparationPolicy &&) noexcept = default;

    bool load();
    bool save() const;
    bool recordVisit(const QString &path, const QDate &day);
    bool setMode(const QString &path, Mode mode);
    Mode mode(const QString &path) const;
    QStringList preparedRoots(const QDate &today);
    bool shouldPrepare(const QString &path, const QDate &today);

private:
    QString m_stateFilePath;
    std::unique_ptr<ExplorerThumbnailPolicy, decltype(&explorer_thumbnail_policy_free)> m_core;
};

} // namespace Astrea::Explorer::Native::Services
