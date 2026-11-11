#include "controllers/archive_controller.h"

#include <QDir>
#include <QFileInfo>
#include <QStringDecoder>
#include <deque>
#include <vector>

#include "controllers/navigation_controller.h"
#include "services/archive_operation_service.h"

namespace Astrea::Explorer::Native::Backend {
namespace {
ExplorerCoreString string(const QByteArray &bytes)
{
    return {reinterpret_cast<const uint8_t *>(bytes.constData()), size_t(bytes.size())};
}
QString string(ExplorerCoreString value)
{
    if (value.len == 0)
        return {};
    QStringDecoder decoder(QStringDecoder::Utf8, QStringConverter::Flag::ConvertInitialBom);
    return decoder(
        QByteArrayView(reinterpret_cast<const char *>(value.data), qsizetype(value.len)));
}
void require(int32_t status)
{
    if (status != EXPLORER_CORE_OK)
        qFatal("Explorer archive core failed: %d", status);
}
ExplorerArchiveQtString qtString(const QString &value)
{
    return {reinterpret_cast<const uint16_t *>(value.utf16()), size_t(value.size())};
}
QString qtResult(ExplorerArchiveQtBuffer value)
{
    const auto result = QString::fromUtf16(reinterpret_cast<const char16_t *>(value.data),
                                           qsizetype(value.len));
    explorer_archive_qt_buffer_free(value);
    return result;
}
QString archiveFileName(const QString &path)
{
    ExplorerArchiveQtBuffer result{};
    require(explorer_archive_qt_file_name(qtString(path), &result));
    return qtResult(result);
}
QString trimmed(const QString &value)
{
    ExplorerArchiveQtBuffer result{};
    require(explorer_archive_qt_trimmed(qtString(value), &result));
    return qtResult(result);
}
ExplorerArchiveNumbers numbers(int done, int total, qint64 bytesDone, qint64 bytesTotal,
                               double progress, int percent)
{
    return {done, total, bytesDone, bytesTotal, progress, percent};
}
struct Input
{
    std::deque<QByteArray> bytes;
    std::deque<std::vector<ExplorerCoreString>> lists;
    std::vector<ExplorerArchiveCapability> capabilities;
    ExplorerCoreString add(const QString &value)
    {
        bytes.push_back(value.toUtf8());
        return string(bytes.back());
    }
    ExplorerCoreStringList add(const QStringList &values)
    {
        lists.emplace_back();
        auto &list = lists.back();
        list.reserve(size_t(values.size()));
        for (const auto &value : values)
            list.push_back(add(value));
        return {list.data(), list.size()};
    }
    ExplorerArchiveResult result(const ArchiveOperationResult &r)
    {
        capabilities.reserve(size_t(r.capabilities.size()));
        for (const auto &c : r.capabilities) {
            capabilities.push_back(
                {add(c.id), add(c.label), add(c.extension), add(c.extension.toLower()),
                 c.createSupported, c.extractSupported, add(c.profiles), add(c.createProvider),
                 add(c.extractProvider), c.createPasswordSupported, c.extractPasswordSupported});
        }
        return {
            add(r.operation),
            add(r.state),
            add(r.errorCode),
            add(r.errorMessage),
            add(r.destination),
            add(r.phase),
            numbers(r.doneCount, r.totalCount, r.bytesDone, r.bytesTotal, r.progress, r.percent),
            capabilities.data(),
            capabilities.size()};
    }
};
QStringList strings(ExplorerCoreStringList input)
{
    QStringList result;
    for (size_t index = 0; index < input.len; ++index)
        result.append(string(input.items[index]));
    return result;
}
ArchiveOperationRequest backendRequest(const ExplorerArchiveRequest &input)
{
    ArchiveOperationRequest result;
    result.kind = string(input.kind);
    result.sources = strings(input.sources);
    result.archivePath = string(input.path);
    result.destination = string(input.destination);
    result.format = string(input.format);
    result.profile = string(input.profile);
    result.password = string(input.password);
    result.conflictPolicy = string(input.policy);
    result.destinationMode = string(input.mode);
    return result;
}
QVariantMap resultMap(const ExplorerArchiveResult &r, bool waitingCancel)
{
    QVariantMap map{{QStringLiteral("state"), string(r.state)}};
    if (waitingCancel)
        return map;
    map.insert(QStringLiteral("operation"), string(r.operation));
    map.insert(QStringLiteral("errorCode"), string(r.error_code));
    map.insert(QStringLiteral("errorMessage"), string(r.error_message));
    map.insert(QStringLiteral("destination"), string(r.destination));
    map.insert(QStringLiteral("phase"), string(r.phase));
    map.insert(QStringLiteral("doneCount"), r.numbers.done);
    map.insert(QStringLiteral("totalCount"), r.numbers.total);
    map.insert(QStringLiteral("bytesDone"), qint64(r.numbers.bytes_done));
    map.insert(QStringLiteral("bytesTotal"), qint64(r.numbers.bytes_total));
    map.insert(QStringLiteral("progress"), r.numbers.progress);
    map.insert(QStringLiteral("percent"), r.numbers.percent);
    return map;
}
QVariantList capabilityItems(const ExplorerArchiveView &view)
{
    QVariantList result;
    for (size_t index = 0; index < view.capability_count; ++index) {
        const auto &c = view.capabilities[index];
        result.append(
            QVariantMap{{QStringLiteral("id"), string(c.id)},
                        {QStringLiteral("label"), string(c.label)},
                        {QStringLiteral("extension"), string(c.extension)},
                        {QStringLiteral("createSupported"), c.create},
                        {QStringLiteral("extractSupported"), c.extract},
                        {QStringLiteral("profiles"), strings(c.profiles)},
                        {QStringLiteral("createProvider"), string(c.create_provider)},
                        {QStringLiteral("extractProvider"), string(c.extract_provider)},
                        {QStringLiteral("createPasswordSupported"), c.create_password},
                        {QStringLiteral("extractPasswordSupported"), c.extract_password}});
    }
    return result;
}
} // namespace

ArchiveController::ArchiveController(Services::ArchiveOperationService *service,
                                     NavigationController *navigation, QObject *parent)
    : QObject(parent), m_service(service), m_navigation(navigation), m_core(explorer_archive_new())
{
    Q_ASSERT(m_service);
    if (!m_core)
        qFatal("Cannot create Explorer archive core");
    apply(EXPLORER_ARCHIVE_READ);
    connect(m_service, &Services::ArchiveOperationService::progress, this,
            &ArchiveController::handleProgress);
    connect(m_service, &Services::ArchiveOperationService::finished, this,
            &ArchiveController::handleFinished);
    connect(m_service, &Services::ArchiveOperationService::failed, this,
            &ArchiveController::handleFailure);
}
ArchiveController::~ArchiveController()
{
    explorer_archive_free(m_core);
}
QString ArchiveController::text(int field) const
{
    return m_text[size_t(field)];
}
QString ArchiveController::navigationPath() const
{
    return m_navigation ? m_navigation->currentPath() : QString();
}
bool ArchiveController::apply(int operation, ExplorerArchiveInput input)
{
    ExplorerArchiveSnapshot *raw = nullptr;
    require(explorer_archive_apply(m_core, operation, &input, &raw));
    const Snapshot snapshot(raw, &explorer_archive_snapshot_free);
    const auto view = explorer_archive_view(snapshot.get());
    m_snapshot = snapshot;
    m_view = view;
    for (size_t field = 0; field < m_text.size(); ++field)
        m_text[field] = string(view.text[field]);
    if (operation == EXPLORER_ARCHIVE_READ)
        m_capabilityItems = capabilityItems(view);
    for (size_t index = 0; index < view.effect_count; ++index)
        if (view.effects[index] == EXPLORER_ARCHIVE_CAPABILITIES_CHANGED)
            m_capabilityItems = capabilityItems(view);
    bool accepted = view.accepted;
    for (size_t index = 0; index < view.effect_count; ++index) {
        const int effect = view.effects[index];
        // Terminal notifications carry their own completed job identity. A nested
        // start must not suppress them or let their cleanup overwrite the new job.
        if (effect == EXPLORER_ARCHIVE_COMPLETE) {
            emit operationFinished(
                view.completed_id, string(view.completed_operation), view.completed_ok,
                resultMap(view.completed_result, view.waiting_cancel),
                view.completed_ok ? QString() : string(view.completed_result.error_message));
            continue;
        }
        if (m_view.epoch != view.epoch)
            continue;
        switch (effect) {
        case EXPLORER_ARCHIVE_PUBLISH:
            emit stateChanged();
            break;
        case EXPLORER_ARCHIVE_CAPABILITIES_CHANGED:
            emit capabilitiesChanged();
            break;
        case EXPLORER_ARCHIVE_START: {
            const auto id = m_service->start(backendRequest(view.start));
            ExplorerArchiveInput bound{};
            bound.id = id;
            bound.epoch = view.epoch;
            apply(EXPLORER_ARCHIVE_BOUND, bound);
            accepted = id != 0;
            break;
        }
        case EXPLORER_ARCHIVE_CANCEL:
            m_service->cancel(view.cancel_id);
            break;
        case EXPLORER_ARCHIVE_SELECTED:
            emit extractedPathReady(string(view.selected));
            break;
        default:
            break;
        }
    }
    return accepted;
}
bool ArchiveController::running() const
{
    return m_view.running;
}
double ArchiveController::progress() const
{
    return m_view.numbers.progress;
}
int ArchiveController::percent() const
{
    return m_view.numbers.percent;
}
QString ArchiveController::fileName() const
{
    return text(EXPLORER_ARCHIVE_FILENAME);
}
QString ArchiveController::status() const
{
    return text(EXPLORER_ARCHIVE_STATUS);
}
QString ArchiveController::error() const
{
    return text(EXPLORER_ARCHIVE_ERROR);
}
QString ArchiveController::destination() const
{
    return text(EXPLORER_ARCHIVE_DESTINATION);
}
QString ArchiveController::destinationResult() const
{
    return text(EXPLORER_ARCHIVE_DESTINATION_RESULT);
}
int ArchiveController::doneCount() const
{
    return m_view.numbers.done;
}
int ArchiveController::totalCount() const
{
    return m_view.numbers.total;
}
qint64 ArchiveController::bytesDone() const
{
    return m_view.numbers.bytes_done;
}
qint64 ArchiveController::bytesTotal() const
{
    return m_view.numbers.bytes_total;
}
QString ArchiveController::phase() const
{
    return text(EXPLORER_ARCHIVE_PHASE);
}
QString ArchiveController::currentPath() const
{
    return text(EXPLORER_ARCHIVE_CURRENT_PATH);
}
QString ArchiveController::currentName() const
{
    return text(EXPLORER_ARCHIVE_CURRENT_NAME);
}
QString ArchiveController::remainingText() const
{
    return text(EXPLORER_ARCHIVE_REMAINING);
}
QString ArchiveController::operationKind() const
{
    return text(EXPLORER_ARCHIVE_OPERATION_KIND);
}
QString ArchiveController::workflowState() const
{
    return text(EXPLORER_ARCHIVE_WORKFLOW_STATE);
}
bool ArchiveController::passwordPromptVisible() const
{
    return m_view.password_prompt;
}
QString ArchiveController::passwordError() const
{
    return text(EXPLORER_ARCHIVE_PASSWORD_ERROR);
}
bool ArchiveController::conflictVisible() const
{
    return m_view.conflict;
}
QString ArchiveController::conflictDestination() const
{
    return text(EXPLORER_ARCHIVE_CONFLICT_DESTINATION);
}
QString ArchiveController::conflictName() const
{
    return text(EXPLORER_ARCHIVE_CONFLICT_NAME);
}
QString ArchiveController::conflictPolicy() const
{
    return text(EXPLORER_ARCHIVE_CONFLICT_POLICY);
}
BackendRequestId ArchiveController::request() const
{
    return m_view.request;
}
int ArchiveController::stateRevision() const
{
    return m_view.revision;
}
bool ArchiveController::workflowOccupied() const
{
    return m_view.occupied;
}
QVariantList ArchiveController::capabilities() const
{
    return m_capabilityItems;
}

void ArchiveController::refreshCapabilities()
{
    apply(EXPLORER_ARCHIVE_CAPABILITIES);
}
bool ArchiveController::canExtractArchive(const QString &path) const
{
    const auto lower = path.toLower().toUtf8();
    bool result = false;
    require(explorer_archive_can_extract(m_core, string(lower), &result));
    return result;
}
QString ArchiveController::canonicalArchiveStem(const QString &path)
{
    const auto filename = archiveFileName(path);
    const auto bytes = filename.toUtf8(), lower = filename.toCaseFolded().toUtf8();
    ExplorerCoreBytes result{};
    require(explorer_archive_stem(string(bytes), string(lower), &result));
    const auto value = string({result.data, result.len});
    explorer_core_bytes_free(result);
    return value;
}
void ArchiveController::extract(int operation, const QString &path, const QString &destination)
{
    Input owned;
    ExplorerArchiveInput input{};
    const auto filename = archiveFileName(path);
    input.request.path = owned.add(path);
    input.lower_path = owned.add(path.toLower());
    input.filename = owned.add(filename);
    input.lower_filename = owned.add(filename.toCaseFolded());
    input.request.destination = owned.add(destination);
    input.current = owned.add(navigationPath());
    apply(operation, input);
}
void ArchiveController::startArchiveExtraction(const QString &path, const QString &folderName)
{
    extract(EXPLORER_ARCHIVE_EXTRACT_DEFAULT, path, folderName);
}
void ArchiveController::startArchiveExtractionHere(const QString &path, const QString &destination)
{
    extract(EXPLORER_ARCHIVE_EXTRACT_HERE, path, destination);
}
void ArchiveController::startArchiveExtractionAuto(const QString &path, const QString &destination)
{
    extract(EXPLORER_ARCHIVE_EXTRACT_AUTO, path, destination);
}
void ArchiveController::startArchiveExtractionTo(const QString &path, const QString &destination)
{
    startArchiveExtractionAuto(path, destination);
}
bool ArchiveController::startArchiveCreation(const QStringList &sources, const QString &name,
                                             const QString &format, const QString &profile)
{
    Input owned;
    ExplorerArchiveInput input{};
    input.request.sources = owned.add(sources);
    input.request.path = owned.add(trimmed(name));
    input.filename =
        owned.add(sources.isEmpty() ? QString() : archiveFileName(sources.first()));
    input.current = owned.add(navigationPath());
    input.request.format = owned.add(format);
    input.request.profile = owned.add(profile);
    return apply(EXPLORER_ARCHIVE_CREATE, input);
}
void ArchiveController::submitArchivePassword(const QString &password)
{
    Input owned;
    ExplorerArchiveInput input{};
    input.text = owned.add(password);
    apply(EXPLORER_ARCHIVE_PASSWORD, input);
}
void ArchiveController::cancelArchivePassword()
{
    apply(EXPLORER_ARCHIVE_CANCEL_PASSWORD);
}
void ArchiveController::submitArchiveConflict(const QString &policy)
{
    Input owned;
    ExplorerArchiveInput input{};
    input.text = owned.add(policy);
    apply(EXPLORER_ARCHIVE_CONFLICT, input);
}
void ArchiveController::cancelArchiveConflict()
{
    apply(EXPLORER_ARCHIVE_CANCEL_CONFLICT);
}
void ArchiveController::cancelArchiveOperation()
{
    apply(EXPLORER_ARCHIVE_CANCEL_ACTIVE);
}
void ArchiveController::startFolderCompression(const QString &path, const QString &format)
{
    startArchiveCreation({path}, archiveFileName(path), format, QStringLiteral("balanced"));
}
void ArchiveController::handleProgress(BackendRequestId id, const ArchiveOperationProgress &p)
{
    Input owned;
    ExplorerArchiveInput input{};
    input.id = id;
    input.progress = {
        owned.add(p.operation),
        owned.add(p.phase),
        numbers(p.doneCount, p.totalCount, p.bytesDone, p.bytesTotal, p.progress, p.percent),
        owned.add(p.currentPath),
        owned.add(p.currentName),
        owned.add(p.statusText)};
    apply(EXPLORER_ARCHIVE_PROGRESS, input);
}
void ArchiveController::handleFinished(BackendRequestId id, const ArchiveOperationResult &result)
{
    Input owned;
    ExplorerArchiveInput input{};
    input.id = id;
    input.result = owned.result(result);
    const auto current = navigationPath();
    const auto needsQt = [](const QString &path) {
        return path.startsWith(QLatin1Char(':')) || QString::fromUtf8(path.toUtf8()) != path;
    };
    input.qt_path_fallback = needsQt(current) || needsQt(result.destination);
    input.current = owned.add(input.qt_path_fallback && !current.isEmpty() ? QDir::cleanPath(current) : current);
    if (input.qt_path_fallback)
        input.parent = owned.add(QDir::cleanPath(QFileInfo(result.destination).absolutePath()));
    const auto conflictDestination = result.destination.isEmpty()
                                         ? text(EXPLORER_ARCHIVE_REQUESTED_DESTINATION)
                                         : result.destination;
    input.conflict_name = owned.add(archiveFileName(conflictDestination));
    apply(EXPLORER_ARCHIVE_FINISHED, input);
}
void ArchiveController::handleFailure(const BackendError &error)
{
    Input owned;
    ExplorerArchiveInput input{};
    input.id = error.requestId;
    input.result.error_code = owned.add(error.code);
    input.result.error_message = owned.add(error.message);
    apply(EXPLORER_ARCHIVE_FAILED, input);
}
} // namespace Astrea::Explorer::Native::Backend
