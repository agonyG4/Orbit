#pragma once

#include <QHash>
#include <QProcess>

#include "launch_policy_core.h"

namespace Astrea::Explorer::Native::Services {

class WallpaperService final : public QObject
{
    Q_OBJECT

public:
    explicit WallpaperService(QObject *parent = nullptr);
    ~WallpaperService() override;
    quint64 apply(const QString &path);

signals:
    void finished(quint64 requestId, bool ok, const QString &error);

private:
    struct ActiveProcess
    {
        QProcess *process = nullptr;
    };

    QHash<quint64, ActiveProcess> m_active;
    ExplorerWallpaperRequests *m_requests = nullptr;
};

} // namespace Astrea::Explorer::Native::Services
