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
    : QObject(parent), m_paths(std::move(paths)) {}

DesktopApplicationCatalog::~DesktopApplicationCatalog() {
    if (m_discoveryThread != nullptr && m_discoveryThread->isRunning()) {
        m_discoveryThread->requestInterruption();
        m_discoveryThread->wait();
    }
}

const DesktopApplicationCatalog::Snapshot &DesktopApplicationCatalog::snapshot() const {
    return m_snapshot;
}

bool DesktopApplicationCatalog::ready() const { return m_ready; }

void DesktopApplicationCatalog::discover() {
    if (m_ready || (m_discoveryThread != nullptr && m_discoveryThread->isRunning())) {
        return;
    }
    const quint64 generation = ++m_generation;
    const XdgPaths paths = m_paths;
    const QPointer<DesktopApplicationCatalog> self(this);
    QThread *thread = QThread::create([self, paths, generation]() {
        if (!self || QThread::currentThread()->isInterruptionRequested()) {
            return;
        }
        const Snapshot snapshot = build(paths);
        if (!self || QThread::currentThread()->isInterruptionRequested()) {
            return;
        }
        QMetaObject::invokeMethod(
            self,
            [self, snapshot, generation]() {
                if (!self || generation != self->m_generation) {
                    return;
                }
                self->m_snapshot = snapshot;
                self->m_ready = true;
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
    const CoreBridge::Strings input(roots.isEmpty() ? paths.applicationRoots() : roots);
    ExplorerDesktopCatalog *result = nullptr;
    CoreBridge::require(explorer_desktop_build(input.view(), &result));
    const auto release = qScopeGuard([result] { explorer_desktop_catalog_free(result); });
    const auto entries = explorer_desktop_catalog_view(result);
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
    const QByteArray id = desktopId.toUtf8();
    const auto catalog = CoreBridge::importCatalog(snapshot);
    const CoreBridge::Strings roots(DesktopFileId::applicationRoots());
    ExplorerDesktopCatalog *result = nullptr;
    CoreBridge::require(
        explorer_desktop_resolve(CoreBridge::string(id), catalog.get(), roots.view(), &result));
    const auto release = qScopeGuard([result] { explorer_desktop_catalog_free(result); });
    const auto entries = explorer_desktop_catalog_view(result);
    return entries.len ? CoreBridge::application(entries.items[0]) : DesktopApplication{};
}

} // namespace Astrea::Explorer::Native::Services
