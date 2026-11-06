#pragma once

#include <array>
#include <memory>
#include "device_core.h"
#include <QStringList>
#include <QVector>

#include "backend/rust_backend_client.h"

namespace Astrea::Explorer::Native::Backend {

class DeviceController final : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool loading READ loading NOTIFY loadingChanged)
    Q_PROPERTY(QString error READ error NOTIFY errorChanged)
    Q_PROPERTY(QString operationPath READ operationPath NOTIFY operationChanged)
    Q_PROPERTY(QString operationType READ operationType NOTIFY operationChanged)
    Q_PROPERTY(
        QString operationTargetMountPath READ operationTargetMountPath NOTIFY operationChanged)
    Q_PROPERTY(bool operationOpenAfterMount READ operationOpenAfterMount NOTIFY operationChanged)
    Q_PROPERTY(QString lastMountPath READ lastMountPath NOTIFY operationChanged)
    Q_PROPERTY(QString lastUnmountedMountPath READ lastUnmountedMountPath NOTIFY operationChanged)
    Q_PROPERTY(QString operationError READ operationError NOTIFY operationChanged)
    Q_PROPERTY(QString autoMountDeviceIdsJson READ autoMountDeviceIdsJson NOTIFY autoMountChanged)

  public:
    explicit DeviceController(IRustBackendClient *client, QObject *parent = nullptr,
                              QString autoMountDeviceIdsJson = QStringLiteral("[]"));

    ~DeviceController() override;

    const QVector<DeviceEntry> &devices() const;
    bool loading() const;
    QString error() const;
    QString operationPath() const;
    QString operationType() const;
    QString operationTargetMountPath() const;
    bool operationOpenAfterMount() const;
    QString lastMountPath() const;
    QString lastUnmountedMountPath() const;
    QString operationError() const;
    QString autoMountDeviceIdsJson() const;
    bool isAutoMount(const QString &deviceId) const;

    BackendRequestId refresh();
    BackendRequestId requestMount(const QString &devicePath, bool fromAutoMount,
                                  bool openAfterMount);
    BackendRequestId requestUnmount(const QString &devicePath, const QString &mountPath);
    BackendRequestId requestRemount(const QString &devicePath, const QString &mountPath,
                                    bool openAfterMount);

  public slots:
    void setAutoMount(const QString &deviceId, bool enabled);
    void setAutoMountDeviceIdsJson(const QString &json);

  signals:
    void devicesChanged();
    void loadingChanged();
    void errorChanged();
    void operationChanged();
    void autoMountChanged();
    void operationFinished(const Astrea::Explorer::Native::Backend::DeviceOperationResult &result);

  private slots:
    void handleDevicesReady(BackendRequestId requestId, const QVector<DeviceEntry> &devices);
    void handleDeviceOperationReady(BackendRequestId requestId,
                                    const DeviceOperationResult &result);
    void handleBackendFailure(const BackendError &error);

  private:
    using Snapshot = std::shared_ptr<ExplorerDeviceSnapshot>;
    BackendRequestId apply(int operation, ExplorerDeviceInput input = {},
                           const QVector<DeviceEntry> *devices = nullptr);
    BackendRequestId requestOperation(int operation, const QString &path, const QString &target,
                                      bool openAfterMount, bool automatic = false);
    QString text(int field) const;
    IRustBackendClient *m_client = nullptr;
    QVector<DeviceEntry> m_devices;
    ExplorerDevice *m_core = nullptr;
    Snapshot m_snapshot;
    ExplorerDeviceView m_view{};
    std::array<QString, EXPLORER_DEVICE_TEXT_COUNT> m_text;
};

} // namespace Astrea::Explorer::Native::Backend
