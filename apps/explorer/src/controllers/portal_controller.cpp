#include "controllers/portal_controller.h"

#include <QFileInfo>
#include <QPointer>

#include <cstdint>
#include <cstring>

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
    explorer_portal_begin(m_portal.get(), options.multiple, options.directoryOnly);
    refreshSelectedPaths();
    const QPointer<PortalController> self(this);
    emit stateChanged();
    if (self)
        emit selectedPathsChanged();
}

void PortalController::setSelectedPaths(const QStringList &paths)
{
    const auto item = [](void *context, size_t index, const uint16_t **data, size_t *len) {
        const auto &values = *static_cast<const QStringList *>(context);
        const QString &path = values.at(qsizetype(index));
        *data = reinterpret_cast<const uint16_t *>(path.utf16());
        *len = size_t(path.size());
        return true;
    };
    if (!explorer_portal_set_selection(m_portal.get(), size_t(paths.size()), item,
                                       const_cast<QStringList *>(&paths))) {
        return;
    }
    refreshSelectedPaths();
    emit selectedPathsChanged();
}

void PortalController::accept()
{
    const auto resourceDirectory = [](void *context, size_t index) {
        const auto &paths = *static_cast<const QStringList *>(context);
        return QFileInfo(paths.at(qsizetype(index))).isDir();
    };
    publish(explorer_portal_accept(m_portal.get(), resourceDirectory, &m_selectedPaths));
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
        refreshSelectedPaths();
        result.paths = m_selectedPaths;
    }
    result.reason = QString::fromLatin1(reinterpret_cast<const char *>(decision.reason.data),
                                        qsizetype(decision.reason.len));
    const QPointer<PortalController> self(this);
    emit stateChanged();
    if (self)
        emit completed(result);
}

void PortalController::refreshSelectedPaths()
{
    QStringList paths;
    const size_t count = explorer_portal_selected_count(m_portal.get());
    paths.reserve(qsizetype(count));
    for (size_t i = 0; i < count; ++i) {
        const ExplorerPortalUtf16String path = explorer_portal_selected_path(m_portal.get(), i);
        QString value;
        value.resize(qsizetype(path.len));
        if (path.len != 0)
            std::memcpy(value.data(), path.data, path.len * sizeof(uint16_t));
        paths.append(std::move(value));
    }
    m_selectedPaths = std::move(paths);
}

} // namespace Astrea::Explorer::Native::Backend
