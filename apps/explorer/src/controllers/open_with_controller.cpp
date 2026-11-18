#include "controllers/open_with_controller.h"

#include <QFileInfo>
#include <QMimeDatabase>
#include <QMimeType>

#include <QPointer>

#include <cstring>
#include <utility>

#include "services/desktop_file_id.h"

namespace Astrea::Explorer::Native::Backend {

namespace {

ExplorerDirectoryKey nativeString(const QString &value)
{
    return {value.utf16(), size_t(value.size())};
}

QString qtString(ExplorerDirectoryKey value)
{
    if (value.len == 0)
        return {};
    QString result(qsizetype(value.len), Qt::Uninitialized);
    std::memcpy(result.data(), value.data, value.len * sizeof(uint16_t));
    return result;
}

} // namespace

OpenWithApplication OpenWithController::fromCatalogEntry(
    const Services::DesktopApplication &entry,
    bool isDefault)
{
    return {
        entry.id,
        entry.name,
        entry.icon,
        entry.desktopFile,
        isDefault,
        entry.mimeTypes,
    };
}

OpenWithController::OpenWithController(
    Services::LaunchService *launchService,
    QObject *parent)
    : QObject(parent)
    , m_launchService(launchService)
    , m_ownedMimeAppsService(std::make_unique<Services::MimeAppsService>())
    , m_mimeAppsService(m_ownedMimeAppsService.get())
    , m_ownedCatalog(std::make_unique<Services::DesktopApplicationCatalog>())
    , m_catalogService(m_ownedCatalog.get())
    , m_openWith(explorer_open_with_new(), &explorer_open_with_free)
{
    m_mimeAppsService->setCatalog(m_catalogService);
}

OpenWithController::~OpenWithController() = default;

void OpenWithController::setMimeAppsService(Services::MimeAppsService *mimeAppsService)
{
    if (mimeAppsService == nullptr || mimeAppsService == m_mimeAppsService) {
        return;
    }
    m_ownedMimeAppsService.reset();
    m_mimeAppsService = mimeAppsService;
    m_mimeAppsService->setCatalog(m_catalogService);
}

void OpenWithController::setCatalog(Services::DesktopApplicationCatalog *catalog)
{
    if (catalog == nullptr || catalog == m_catalogService) {
        return;
    }
    m_ownedCatalog.reset();
    m_catalogService = catalog;
    if (m_mimeAppsService != nullptr) {
        m_mimeAppsService->setCatalog(m_catalogService);
    }
}

OpenWithController::DesktopCatalog OpenWithController::buildDesktopCatalog(
    const QStringList &roots)
{
    const auto snapshot = Services::DesktopApplicationCatalog::build(
        Services::XdgPaths::fromEnvironment(),
        roots);
    DesktopCatalog catalog;
    for (const auto &entry : snapshot) {
        catalog.insert(entry.id, fromCatalogEntry(entry));
    }
    return catalog;
}

QVector<OpenWithApplication> OpenWithController::applications() const
{
    return m_applications;
}

QVariantList OpenWithController::applicationList() const
{
    QVariantList values;
    values.reserve(m_applications.size());
    for (const OpenWithApplication &application : m_applications) {
        QVariantMap value;
        value.insert(QStringLiteral("id"), application.id);
        value.insert(QStringLiteral("name"), application.name);
        value.insert(QStringLiteral("icon"), application.icon);
        value.insert(QStringLiteral("desktopFile"), application.desktopFile);
        value.insert(QStringLiteral("isDefault"), application.isDefault);
        values.append(value);
    }
    return values;
}

QString OpenWithController::selectedApplicationId() const
{
    return qtString(explorer_open_with_view(m_openWith.get()).selected);
}

OpenWithApplication OpenWithController::selectedApplication() const
{
    return applicationForId(selectedApplicationId());
}

OpenWithApplication OpenWithController::applicationForId(const QString &desktopId) const
{
    const auto direct = m_catalog.constFind(desktopId);
    const int32_t plan = explorer_open_with_application_lookup_plan(
        direct != m_catalog.constEnd(), m_catalogService != nullptr && m_catalogService->ready());
    if (plan == EXPLORER_OPEN_WITH_EXACT) {
        return direct.value();
    }
    if (plan == EXPLORER_OPEN_WITH_RESOLVE_SNAPSHOT) {
        const auto coreCatalog = m_catalogService->coreCatalog();
        if (coreCatalog) {
            return fromCatalogEntry(
                Services::DesktopApplicationCatalog::resolveCore(desktopId, coreCatalog.get()));
        }
        return fromCatalogEntry(
            Services::DesktopApplicationCatalog::resolve(
                desktopId,
                m_catalogService->snapshot()));
    }
    const QString normalized = Services::DesktopFileId::normalize(desktopId);
    const auto found = m_catalog.constFind(normalized);
    return found == m_catalog.constEnd() ? OpenWithApplication {} : found.value();
}

bool OpenWithController::busy() const
{
    return explorer_open_with_view(m_openWith.get()).busy;
}

QString OpenWithController::error() const
{
    return qtString(explorer_open_with_view(m_openWith.get()).error);
}

OpenWithApplication OpenWithController::resolveDesktopEntry(
    const QString &desktopId,
    const DesktopCatalog *catalog)
{
    const QString normalized = Services::DesktopFileId::normalize(desktopId);
    DesktopCatalog::const_iterator found;
    if (catalog != nullptr)
        found = catalog->constFind(normalized);
    const int32_t plan = explorer_open_with_entry_lookup_plan(
        nativeString(desktopId), desktopId.startsWith(QLatin1Char(':')) && QFileInfo(desktopId).isFile(),
        catalog != nullptr && found != catalog->constEnd());
    if (plan == EXPLORER_OPEN_WITH_EXPLICIT_FILE) {
        return fromCatalogEntry(
            Services::DesktopApplicationCatalog::readDesktopEntry(
                desktopId,
                Services::DesktopFileId::applicationRoots()));
    }
    if (plan == EXPLORER_OPEN_WITH_CATALOG_KEY) {
        return found.value();
    }
    const auto snapshot = Services::DesktopApplicationCatalog::build();
    return fromCatalogEntry(Services::DesktopApplicationCatalog::resolve(normalized, snapshot));
}

void OpenWithController::setApplications(
    const QVector<OpenWithApplication> &applicationsValue)
{
    m_applications = applicationsValue;
    if (!explorer_open_with_catalog_ready(m_openWith.get())) {
        m_catalog.clear();
        for (const OpenWithApplication &application : applicationsValue) {
            m_catalog.insert(application.id, application);
        }
    }
    QList<ExplorerOpenWithChoice> choices;
    choices.reserve(m_applications.size());
    for (const auto &application : std::as_const(m_applications))
        choices.append({nativeString(application.id), {}, application.isDefault});
    if (!explorer_open_with_replace(m_openWith.get(), choices.constData(), size_t(choices.size())))
        qFatal("Invalid Open With application list");

    const QPointer<OpenWithController> self(this);
    emit applicationsChanged();
    if (self)
        emit selectionChanged();
}

QStringList OpenWithController::mimeCandidates(const QString &path)
{
    const QMimeDatabase database;
    const QMimeType type = database.mimeTypeForFile(path);
    QStringList names;
    const auto append = [&names](const QMimeType &value) {
        if (!value.isValid())
            return;
        for (const QString &name : QStringList {value.name()} + value.aliases()) {
            if (!name.isEmpty() && !names.contains(name))
                names.append(name);
        }
    };
    append(type);
    for (const QString &ancestor : type.allAncestors())
        append(database.mimeTypeForName(ancestor));
    return names;
}

void OpenWithController::discover(const QString &path)
{
    const auto generation = explorer_open_with_begin(m_openWith.get());
    disconnect(m_catalogReadyConnection);
    const QPointer<OpenWithController> self(this);
    const auto current = [self, generation] {
        return self && explorer_open_with_current(self->m_openWith.get(), generation);
    };
    emit busyChanged();
    if (!current())
        return;
    emit errorChanged();
    if (!current())
        return;

    const QStringList mimes = mimeCandidates(path);
    const auto applyCatalog = [this, mimes, generation, current]() {
        if (!current() || m_catalogService == nullptr) {
            return;
        }
        m_catalog.clear();
        for (const auto &entry : m_catalogService->snapshot()) {
            m_catalog.insert(entry.id, fromCatalogEntry(entry));
        }
        explorer_open_with_set_catalog_ready(m_openWith.get(), true);

        // Desktop entries declare broad types (text/plain, application/x-ms-dos-executable)
        // while the file's own type is often a more specific one or a newer alias, so
        // walk the whole MIME chain from the most specific type outwards.
        QStringList associated;
        QString defaultId;
        if (m_mimeAppsService != nullptr) {
            for (const QString &mime : mimes) {
                const QStringList found = m_mimeAppsService->associationsForMime(mime);
                if (found.isEmpty())
                    continue;
                if (defaultId.isEmpty())
                    defaultId = m_mimeAppsService->defaultsForMime(mime).value(0);
                for (const QString &id : found) {
                    if (!associated.contains(id))
                        associated.append(id);
                }
            }
        }
        QList<ExplorerDirectoryKey> associationKeys;
        associationKeys.reserve(associated.size());
        for (const auto &id : associated)
            associationKeys.append(nativeString(id));

        QList<ExplorerOpenWithCatalogChoice> catalogChoices;
        QVector<const OpenWithApplication *> catalogApplications;
        QStringList catalogLookupIds;
        QStringList catalogSortKeys;
        catalogChoices.reserve(m_catalog.size());
        catalogApplications.reserve(m_catalog.size());
        catalogLookupIds.reserve(m_catalog.size());
        for (auto it = m_catalog.cbegin(); it != m_catalog.cend(); ++it) {
            catalogApplications.append(&it.value());
            catalogLookupIds.append(it.key());
        }
        for (qsizetype i = 0; i < catalogApplications.size(); ++i)
            catalogChoices.append({nativeString(catalogLookupIds.at(i))});

        QList<size_t> selectedIndexes(associated.size());
        size_t selectedSize = 0;
        if (!explorer_open_with_discover(associationKeys.constData(), size_t(associationKeys.size()),
                                         catalogChoices.constData(), size_t(catalogChoices.size()),
                                         selectedIndexes.data(), &selectedSize))
            qFatal("Invalid Open With ordering input");

        QVector<OpenWithApplication> candidates;
        candidates.reserve(qsizetype(selectedSize));
        for (size_t i = 0; i < selectedSize; ++i)
            candidates.append(*catalogApplications.at(qsizetype(selectedIndexes.at(qsizetype(i)))));
        catalogSortKeys.reserve(qsizetype(selectedSize));
        QList<ExplorerOpenWithChoice> choices;
        choices.reserve(qsizetype(selectedSize));
        for (const auto &candidate : std::as_const(candidates)) {
            catalogSortKeys.append(candidate.name.toCaseFolded());
        }
        for (qsizetype i = 0; i < candidates.size(); ++i)
            choices.append({nativeString(candidates.at(i).id), nativeString(catalogSortKeys.at(i)), false});

        QList<ExplorerOpenWithRanked> ranked;
        ranked.resize(qsizetype(selectedSize));
        if (!explorer_open_with_order(choices.constData(), size_t(choices.size()),
                                      nativeString(defaultId), ranked.data()))
            qFatal("Invalid Open With ordering input");
        QVector<OpenWithApplication> discovered;
        discovered.reserve(ranked.size());
        for (qsizetype i = 0; i < ranked.size(); ++i) {
            const auto &row = ranked.at(i);
            auto application = candidates.at(qsizetype(row.index));
            application.isDefault = row.is_default;
            discovered.append(std::move(application));
        }
        setApplications(discovered);
        if (current() && explorer_open_with_finish(m_openWith.get(), generation))
            emit busyChanged();
    };

    if (m_catalogService != nullptr && m_catalogService->ready()) {
        applyCatalog();
        return;
    }
    if (m_catalogService == nullptr) {
        if (explorer_open_with_finish(m_openWith.get(), generation))
            emit busyChanged();
        return;
    }
    m_catalogReadyConnection = connect(
        m_catalogService,
        &Services::DesktopApplicationCatalog::catalogReady,
        this,
        applyCatalog,
        Qt::SingleShotConnection);
    m_catalogService->discover();
}

void OpenWithController::selectApplication(const QString &id)
{
    if (explorer_open_with_select(m_openWith.get(), nativeString(id)))
        emit selectionChanged();
}

bool OpenWithController::launchSelected(const QString &path)
{
    const OpenWithApplication application = selectedApplication();
    if (!explorer_open_with_prepare_launch(m_openWith.get(), !application.desktopFile.isEmpty(),
                                           m_launchService != nullptr)) {
        emit errorChanged();
        return false;
    }
    const QPointer<OpenWithController> self(this);
    const Services::LaunchResult result = m_launchService->launch(
        m_launchService->desktopLaunch(application.desktopFile, path));
    if (!self)
        return result.started;
    if (!result.started) {
        explorer_open_with_launch_error(m_openWith.get(), nativeString(result.error));
        emit errorChanged();
        return false;
    }
    emit launched(application.id);
    return true;
}

} // namespace Astrea::Explorer::Native::Backend
