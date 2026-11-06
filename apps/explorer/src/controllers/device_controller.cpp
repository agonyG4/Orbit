#include "controllers/device_controller.h"
#include <QStringDecoder>

namespace Astrea::Explorer::Native::Backend {
namespace {
ExplorerCoreString string(const QByteArray &value)
{
    return {reinterpret_cast<const uint8_t *>(value.constData()), size_t(value.size())};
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
        qFatal("Explorer device core failed: %d", status);
}
} // namespace
DeviceController::DeviceController(IRustBackendClient *client, QObject *parent, QString json)
    : QObject(parent), m_client(client)
{
    Q_ASSERT(m_client);
    qRegisterMetaType<QVector<DeviceEntry>>();
    qRegisterMetaType<DeviceOperationResult>();
    const auto bytes = json.toUtf8();
    require(explorer_device_new(string(bytes), &m_core));
    apply(EXPLORER_DEVICE_READ);
    connect(m_client, &IRustBackendClient::devicesReady, this,
            &DeviceController::handleDevicesReady, Qt::QueuedConnection);
    connect(m_client, &IRustBackendClient::deviceOperationReady, this,
            &DeviceController::handleDeviceOperationReady, Qt::QueuedConnection);
    connect(m_client, &IRustBackendClient::failed, this, &DeviceController::handleBackendFailure,
            Qt::QueuedConnection);
}
DeviceController::~DeviceController()
{
    explorer_device_free(m_core);
}
QString DeviceController::text(int field) const
{
    return m_text[size_t(field)];
}
BackendRequestId DeviceController::apply(int operation, ExplorerDeviceInput input,
                                         const QVector<DeviceEntry> *devices)
{
    ExplorerDeviceSnapshot *raw = nullptr;
    require(explorer_device_apply(m_core, operation, &input, &raw));
    const Snapshot snapshot(raw, &explorer_device_snapshot_free);
    const auto view = explorer_device_view(snapshot.get());
    // Rust authorizes row replacement; Qt retains the complete typed projection.
    if (view.accepted && operation == EXPLORER_DEVICE_ROWS_READY && devices)
        m_devices = *devices;
    m_snapshot = snapshot;
    m_view = view;
    for (size_t field = 0; field < m_text.size(); ++field)
        m_text[field] = string(view.text[field]);
    BackendRequestId started = 0;
    for (size_t index = 0; index < view.effect_count; ++index) {
        const auto effect = view.effects[index];
        if (effect == EXPLORER_DEVICE_COMPLETE) {
            emit operationFinished(DeviceOperationResult{
                view.completed_ok, string(view.completed_mount), string(view.completed_message)});
            continue;
        }
        if (effect == EXPLORER_DEVICE_ROWS_CHANGED) {
            emit devicesChanged();
            continue;
        }
        if (m_view.epoch != view.epoch)
            continue;
        switch (effect) {
        case EXPLORER_DEVICE_ERROR_CHANGED:
            emit errorChanged();
            break;
        case EXPLORER_DEVICE_LOADING_CHANGED:
            emit loadingChanged();
            break;
        case EXPLORER_DEVICE_OPERATION_CHANGED:
            emit operationChanged();
            break;
        case EXPLORER_DEVICE_AUTO_CHANGED:
            emit autoMountChanged();
            break;
        case EXPLORER_DEVICE_START: {
            const auto path = string(view.start_path);
            switch (view.start_kind) {
            case 0:
                started = m_client->devices();
                break;
            case 1:
                started = m_client->mount(path);
                break;
            case 2:
                started = m_client->unmount(path);
                break;
            case 3:
                started = m_client->remount(path);
                break;
            default:
                qFatal("Invalid Explorer device backend operation");
            }
            ExplorerDeviceInput bound{};
            bound.id = started;
            bound.epoch = view.epoch;
            apply(EXPLORER_DEVICE_BOUND, bound);
            break;
        }
        default:
            break;
        }
    }
    return started;
}
const QVector<DeviceEntry> &DeviceController::devices() const
{
    return m_devices;
}
bool DeviceController::loading() const
{
    return m_view.loading;
}
QString DeviceController::error() const
{
    return text(EXPLORER_DEVICE_ERROR);
}
QString DeviceController::operationPath() const
{
    return text(EXPLORER_DEVICE_OPERATION_PATH);
}
QString DeviceController::operationType() const
{
    return text(EXPLORER_DEVICE_OPERATION_TYPE);
}
QString DeviceController::operationTargetMountPath() const
{
    return text(EXPLORER_DEVICE_OPERATION_TARGET);
}
bool DeviceController::operationOpenAfterMount() const
{
    return m_view.open_after;
}
QString DeviceController::lastMountPath() const
{
    return text(EXPLORER_DEVICE_LAST_MOUNT);
}
QString DeviceController::lastUnmountedMountPath() const
{
    return text(EXPLORER_DEVICE_LAST_UNMOUNT);
}
QString DeviceController::operationError() const
{
    return text(EXPLORER_DEVICE_OPERATION_ERROR);
}
QString DeviceController::autoMountDeviceIdsJson() const
{
    return text(EXPLORER_DEVICE_AUTO_JSON);
}
bool DeviceController::isAutoMount(const QString &id) const
{
    const auto bytes = id.toUtf8();
    bool result = false;
    require(explorer_device_is_auto_mount(m_core, string(bytes), &result));
    return result;
}
BackendRequestId DeviceController::refresh()
{
    return apply(EXPLORER_DEVICE_REFRESH);
}
BackendRequestId DeviceController::requestOperation(int operation, const QString &path,
                                                    const QString &target, bool openAfterMount,
                                                    bool automatic)
{
    const auto pathBytes = path.toUtf8(), targetBytes = target.toUtf8();
    ExplorerDeviceInput input{};
    input.path = string(pathBytes);
    input.target = string(targetBytes);
    input.open_after = openAfterMount;
    input.automatic = automatic;
    return apply(operation, input);
}
BackendRequestId DeviceController::requestMount(const QString &path, bool automatic, bool open)
{
    return requestOperation(EXPLORER_DEVICE_MOUNT, path, {}, open, automatic);
}
BackendRequestId DeviceController::requestUnmount(const QString &path, const QString &target)
{
    return requestOperation(EXPLORER_DEVICE_UNMOUNT, path, target, false);
}
BackendRequestId DeviceController::requestRemount(const QString &path, const QString &target,
                                                  bool open)
{
    return requestOperation(EXPLORER_DEVICE_REMOUNT, path, target, open);
}
void DeviceController::setAutoMount(const QString &id, bool enabled)
{
    const auto bytes = id.toUtf8();
    ExplorerDeviceInput input{};
    input.text = string(bytes);
    input.enabled = enabled;
    apply(EXPLORER_DEVICE_TOGGLE_AUTO, input);
}
void DeviceController::setAutoMountDeviceIdsJson(const QString &json)
{
    const auto bytes = json.toUtf8();
    ExplorerDeviceInput input{};
    input.text = string(bytes);
    apply(EXPLORER_DEVICE_SET_AUTO_JSON, input);
}
void DeviceController::handleDevicesReady(BackendRequestId id, const QVector<DeviceEntry> &devices)
{
    ExplorerDeviceInput input{};
    input.id = id;
    apply(EXPLORER_DEVICE_ROWS_READY, input, &devices);
}
void DeviceController::handleDeviceOperationReady(BackendRequestId id,
                                                  const DeviceOperationResult &result)
{
    const auto mount = result.mountPath.toUtf8(), message = result.message.toUtf8();
    ExplorerDeviceInput input{};
    input.id = id;
    input.ok = result.ok;
    input.mount_path = string(mount);
    input.message = string(message);
    apply(EXPLORER_DEVICE_OPERATION_READY, input);
}
void DeviceController::handleBackendFailure(const BackendError &error)
{
    const auto message = error.message.toUtf8();
    ExplorerDeviceInput input{};
    input.id = error.requestId;
    input.message = string(message);
    apply(EXPLORER_DEVICE_FAILED, input);
}
} // namespace Astrea::Explorer::Native::Backend
