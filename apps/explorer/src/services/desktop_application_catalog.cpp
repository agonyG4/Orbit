#include "services/desktop_application_catalog.h"

#include "services/desktop_core_bridge.h"
#include <QScopeGuard>

#include <utility>

#include "services/desktop_file_id.h"

namespace Astrea::Explorer::Native::Services {

bool DesktopApplication::usable() const {
    const QByteArray kind = type.toUtf8(), command = exec.toUtf8();
    bool result = false;
    CoreBridge::require(explorer_desktop_usable(CoreBridge::string(kind),
                                                CoreBridge::string(command), hidden, &result));
    return result;
}

DesktopApplicationCatalog::DesktopApplicationCatalog(XdgPaths paths, QObject *parent)
    : QObject(parent), m_paths(std::move(paths)),
      m_discovery(explorer_desktop_discovery_new()) {
    if (!m_discovery) qFatal("Cannot create Explorer desktop discovery state");
}

DesktopApplicationCatalog::~DesktopApplicationCatalog() {
    if (m_discoveryThread != nullptr && m_discoveryThread->isRunning()) {
        m_discoveryThread->requestInterruption();
        m_discoveryThread->wait();
    }
    explorer_desktop_discovery_free(m_discovery);
}

const DesktopApplicationCatalog::Snapshot &DesktopApplicationCatalog::snapshot() const {
    return m_snapshot;
}

std::shared_ptr<const ExplorerDesktopCatalog> DesktopApplicationCatalog::coreCatalog() const {
    return m_coreCatalog;
}

bool DesktopApplicationCatalog::ready() const {
    return explorer_desktop_discovery_ready(m_discovery);
}

void DesktopApplicationCatalog::discover() {
    if (ready()) return;
    const bool threadRunning = m_discoveryThread != nullptr && m_discoveryThread->isRunning();
    bool accepted = false;
    uint64_t generation = 0;
    CoreBridge::require(explorer_desktop_discovery_request(
        m_discovery, threadRunning, &accepted, &generation));
    if (!accepted) return;
    const XdgPaths paths = m_paths;
    const QPointer<DesktopApplicationCatalog> self(this);
    QThread *thread = QThread::create([self, paths, generation]() {
        if (!self || QThread::currentThread()->isInterruptionRequested()) {
            return;
        }
        auto core = buildCore(paths);
        const Snapshot snapshot = project(core.get());
        if (!self || QThread::currentThread()->isInterruptionRequested()) {
            return;
        }
        QMetaObject::invokeMethod(
            self,
            [self, core = std::move(core), snapshot, generation]() {
                if (!self) return;
                bool accepted = false;
                CoreBridge::require(explorer_desktop_discovery_accept(
                    self->m_discovery, generation, &accepted));
                if (!accepted) return;
                self->m_snapshot = snapshot;
                self->m_coreCatalog = std::move(core);
                emit self->catalogReady();
            },
            Qt::QueuedConnection);
    });
    m_discoveryThread = thread;
    connect(thread, &QThread::finished, this, [this, thread]() {
        if (m_discoveryThread == thread) {
            m_discoveryThread = nullptr;
        }
    });
    connect(thread, &QThread::finished, thread, &QObject::deleteLater);
    thread->start();
}

DesktopApplicationCatalog::Snapshot DesktopApplicationCatalog::build(XdgPaths paths,
                                                                     const QStringList &roots) {
    return project(buildCore(std::move(paths), roots).get());
}

std::shared_ptr<ExplorerDesktopCatalog> DesktopApplicationCatalog::buildCore(
    XdgPaths paths, const QStringList &roots) {
    const CoreBridge::Strings input(roots.isEmpty() ? paths.applicationRoots() : roots);
    ExplorerDesktopCatalog *result = nullptr;
    CoreBridge::require(explorer_desktop_build(input.view(), &result));
    return std::shared_ptr<ExplorerDesktopCatalog>(result, &explorer_desktop_catalog_free);
}

DesktopApplicationCatalog::Snapshot DesktopApplicationCatalog::project(
    const ExplorerDesktopCatalog *catalog) {
    if (!catalog) return {};
    const auto entries = explorer_desktop_catalog_view(catalog);
    Snapshot snapshot;
    for (size_t index = 0; index < entries.len; ++index) {
        const auto entry = CoreBridge::application(entries.items[index]);
        snapshot.insert(entry.id, entry);
    }
    return snapshot;
}

DesktopApplication
DesktopApplicationCatalog::readDesktopEntry(const QString &desktopFile,
                                            const QStringList &applicationRoots) {
    const QByteArray path = desktopFile.toUtf8();
    const CoreBridge::Strings roots(applicationRoots.isEmpty() ? DesktopFileId::applicationRoots()
                                                               : applicationRoots);
    ExplorerDesktopCatalog *result = nullptr;
    CoreBridge::require(explorer_desktop_read(CoreBridge::string(path), roots.view(), &result));
    const auto release = qScopeGuard([result] { explorer_desktop_catalog_free(result); });
    const auto entries = explorer_desktop_catalog_view(result);
    return entries.len ? CoreBridge::application(entries.items[0]) : DesktopApplication{};
}

DesktopApplication DesktopApplicationCatalog::resolve(const QString &desktopId,
                                                      const Snapshot &snapshot) {
    const auto catalog = CoreBridge::importCatalog(snapshot);
    return resolveCore(desktopId, catalog.get());
}

DesktopApplication DesktopApplicationCatalog::resolveCore(const QString &desktopId,
                                                          const ExplorerDesktopCatalog *catalog) {
    if (!catalog) return {};
    const QByteArray id = desktopId.toUtf8();
    const CoreBridge::Strings roots(DesktopFileId::applicationRoots());
    ExplorerDesktopCatalog *result = nullptr;
    CoreBridge::require(
        explorer_desktop_resolve(CoreBridge::string(id), catalog, roots.view(), &result));
    const auto release = qScopeGuard([result] { explorer_desktop_catalog_free(result); });
    const auto entries = explorer_desktop_catalog_view(result);
    return entries.len ? CoreBridge::application(entries.items[0]) : DesktopApplication{};
}

} // namespace Astrea::Explorer::Native::Services
