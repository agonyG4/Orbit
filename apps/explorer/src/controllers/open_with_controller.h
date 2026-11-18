#pragma once

#include <QHash>
#include <QVariantList>
#include <QVector>

#include "open_with_core.h"
#include "services/launch_service.h"
#include "services/mime_apps_service.h"
#include "services/desktop_application_catalog.h"

#include <memory>

namespace Astrea::Explorer::Native::Backend {

struct OpenWithApplication
{
    QString id;
    QString name;
    QString icon;
    QString desktopFile;
    bool isDefault = false;
    QStringList mimeTypes;
};

class OpenWithController final : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QVariantList applicationList READ applicationList NOTIFY applicationsChanged)
    Q_PROPERTY(QString selectedApplicationId READ selectedApplicationId NOTIFY selectionChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
    Q_PROPERTY(QString error READ error NOTIFY errorChanged)

public:
    using DesktopCatalog = QHash<QString, OpenWithApplication>;

    explicit OpenWithController(
        Services::LaunchService *launchService = nullptr,
        QObject *parent = nullptr);
    ~OpenWithController() override;

    void setMimeAppsService(Services::MimeAppsService *mimeAppsService);
    void setCatalog(Services::DesktopApplicationCatalog *catalog);

    QVector<OpenWithApplication> applications() const;
    QVariantList applicationList() const;
    QString selectedApplicationId() const;
    OpenWithApplication selectedApplication() const;
    OpenWithApplication applicationForId(const QString &desktopId) const;
    bool busy() const;
    QString error() const;

    static QStringList mimeCandidates(const QString &path);
    static DesktopCatalog buildDesktopCatalog(const QStringList &roots = {});
    static OpenWithApplication resolveDesktopEntry(
        const QString &desktopId,
        const DesktopCatalog *catalog = nullptr);

    void setApplications(const QVector<OpenWithApplication> &applications);
    Q_INVOKABLE void discover(const QString &path);
    Q_INVOKABLE void selectApplication(const QString &id);
    Q_INVOKABLE bool launchSelected(const QString &path);

signals:
    void applicationsChanged();
    void selectionChanged();
    void busyChanged();
    void errorChanged();
    void launched(const QString &applicationId);

private:
    static OpenWithApplication fromCatalogEntry(
        const Services::DesktopApplication &entry,
        bool isDefault = false);

    Services::LaunchService *m_launchService = nullptr;
    std::unique_ptr<Services::MimeAppsService> m_ownedMimeAppsService;
    Services::MimeAppsService *m_mimeAppsService = nullptr;
    std::unique_ptr<Services::DesktopApplicationCatalog> m_ownedCatalog;
    Services::DesktopApplicationCatalog *m_catalogService = nullptr;
    QVector<OpenWithApplication> m_applications;
    std::unique_ptr<ExplorerOpenWith, decltype(&explorer_open_with_free)> m_openWith;
    DesktopCatalog m_catalog;
    QMetaObject::Connection m_catalogReadyConnection;
};

} // namespace Astrea::Explorer::Native::Backend

Q_DECLARE_METATYPE(Astrea::Explorer::Native::Backend::OpenWithApplication)
Q_DECLARE_METATYPE(QVector<Astrea::Explorer::Native::Backend::OpenWithApplication>)
