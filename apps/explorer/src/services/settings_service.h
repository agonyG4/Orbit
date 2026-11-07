#pragma once

#include <QString>

namespace Astrea::Explorer::Native::Services {

struct ExplorerSettings
{
    ExplorerSettings();

    QString currentPath;
    bool showPreview;
    bool previewsEnabled;
    QString viewMode;
    QString sortField;
    bool sortAscending;
    bool showHidden;
    bool foldersFirst;
    bool groupingEnabled;
    double zoomLevel;
    QString autoMountDeviceIdsJson;
    QString sidebarFavoritesJson;
    QString sidebarHiddenDefaultFavoritesJson;
};

class SettingsService final
{
public:
    explicit SettingsService(QString filePath);

    ExplorerSettings load() const;
    bool save(const ExplorerSettings &settings) const;

    QString filePath() const;

private:
    QString m_filePath;
};

} // namespace Astrea::Explorer::Native::Services
