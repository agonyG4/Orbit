#pragma once

#include <QByteArray>
#include <QStringList>
#include <QUrl>

namespace Astrea::Explorer::Native::Services {

struct PreparedFilePaths {
    QList<QUrl> urls;
    QString text;
    QByteArray uriList;
};

PreparedFilePaths prepareFilePaths(const QStringList &paths);
QByteArray fileUriListData(const QStringList &paths);

} // namespace Astrea::Explorer::Native::Services
