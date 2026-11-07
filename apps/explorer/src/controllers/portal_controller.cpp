#include "controllers/portal_controller.h"

#include <QFileInfo>
#include <QPointer>

namespace Astrea::Explorer::Native::Backend {

PortalController::PortalController(QObject *parent)
    : QObject(parent)
    , m_portal(explorer_portal_new(), &explorer_portal_free)
{
}

bool PortalController::active() const
{
    return explorer_portal_active(m_portal.get());
}

QString PortalController::selectionMode() const
{
    return m_options.mode;
}

bool PortalController::multiple() const
{
    return m_options.multiple;
}

bool PortalController::directoryOnly() const
{
    return m_options.directoryOnly;
}

QString PortalController::currentLocation() const
{
    return m_options.currentLocation;
}

QStringList PortalController::selectedPaths() const
{
    return m_selectedPaths;
}

void PortalController::begin(const PortalOptions &options)
{
    m_options = options;
    m_selectedPaths.clear();
    explorer_portal_begin(m_portal.get(), options.multiple, options.directoryOnly);
    const QPointer<PortalController> self(this);
    emit stateChanged();
    if (self)
        emit selectedPathsChanged();
}

void PortalController::setSelectedPaths(const QStringList &paths)
{
    if (!active() || m_selectedPaths == paths) {
        return;
    }
    m_selectedPaths = paths;
    emit selectedPathsChanged();
}

void PortalController::accept()
{
    const auto isDirectory = [](void *context, size_t index) {
        const auto &paths = *static_cast<const QStringList *>(context);
        return QFileInfo(paths.at(qsizetype(index))).isDir();
    };
    publish(explorer_portal_accept(m_portal.get(), size_t(m_selectedPaths.size()),
                                   isDirectory, &m_selectedPaths));
}

void PortalController::reject()
{
    publish(explorer_portal_cancel(m_portal.get(), EXPLORER_PORTAL_REJECT));
}

void PortalController::close()
{
    publish(explorer_portal_cancel(m_portal.get(), EXPLORER_PORTAL_CLOSE));
}

void PortalController::consumerDied()
{
    publish(explorer_portal_cancel(m_portal.get(), EXPLORER_PORTAL_CONSUMER_DIED));
}

void PortalController::timeout()
{
    publish(explorer_portal_cancel(m_portal.get(), EXPLORER_PORTAL_TIMEOUT));
}

void PortalController::publish(ExplorerPortalDecision decision)
{
    if (decision.reason.len == 0)
        return;

    PortalResult result;
    result.accepted = decision.accepted_count != 0;
    if (result.accepted) {
        m_selectedPaths.resize(qsizetype(decision.accepted_count));
        result.paths = m_selectedPaths;
    }
    result.reason = QString::fromLatin1(reinterpret_cast<const char *>(decision.reason.data),
                                        qsizetype(decision.reason.len));
    const QPointer<PortalController> self(this);
    emit stateChanged();
    if (self)
        emit completed(result);
}

} // namespace Astrea::Explorer::Native::Backend
