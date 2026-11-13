#pragma once

#include <QHash>
#include <QPointer>
#include <QThread>
#include <QObject>
#include <QString>
#include <QStringList>
#include <memory>

#include "services/xdg_paths.h"
#include "desktop_core.h"

namespace Astrea::Explorer::Native::Services {

struct DesktopApplication
{
    QString id;
    QString name;
    QString icon;
    QString desktopFile;
    QString exec;
    QString type;
    QStringList mimeTypes;
    bool hidden = false;
    bool noDisplay = false;

    bool usable() const;
};

class DesktopApplicationCatalog final : public QObject
{
    Q_OBJECT

public:
    using Snapshot = QHash<QString, DesktopApplication>;

    explicit DesktopApplicationCatalog(
        XdgPaths paths = XdgPaths::fromEnvironment(),
        QObject *parent = nullptr);
    ~DesktopApplicationCatalog() override;

    const Snapshot &snapshot() const;
    // Shared immutable Rust catalog; callers may retain it beyond this service's lifetime.
    std::shared_ptr<const ExplorerDesktopCatalog> coreCatalog() const;
    bool ready() const;
    void discover();

    static Snapshot build(
        XdgPaths paths = XdgPaths::fromEnvironment(),
        const QStringList &roots = {});
    static std::shared_ptr<ExplorerDesktopCatalog> buildCore(
        XdgPaths paths = XdgPaths::fromEnvironment(),
        const QStringList &roots = {});
    static DesktopApplication readDesktopEntry(
        const QString &desktopFile,
        const QStringList &applicationRoots = {});
    static DesktopApplication resolve(
        const QString &desktopId,
        const Snapshot &snapshot);
    static DesktopApplication resolveCore(
        const QString &desktopId,
        const ExplorerDesktopCatalog *catalog);

signals:
    void catalogReady();

private:
    static Snapshot project(const ExplorerDesktopCatalog *catalog);

    XdgPaths m_paths;
    Snapshot m_snapshot;
    std::shared_ptr<ExplorerDesktopCatalog> m_coreCatalog;
    QPointer<QThread> m_discoveryThread;
    ExplorerDesktopDiscovery *m_discovery = nullptr;
};

} // namespace Astrea::Explorer::Native::Services

Q_DECLARE_METATYPE(Astrea::Explorer::Native::Services::DesktopApplication)
Q_DECLARE_METATYPE(Astrea::Explorer::Native::Services::DesktopApplicationCatalog::Snapshot)
