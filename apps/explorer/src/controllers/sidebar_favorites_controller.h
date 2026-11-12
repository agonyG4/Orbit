#pragma once

#include <QAbstractItemModel>
#include <QObject>
#include <QVariantList>
#include <QStringList>
#include <QVector>
#include <memory>
#include "favorites_core.h"

namespace Astrea::Explorer::Native::Backend {

class ExplorerSettingsController;
class SidebarFavoritesModel;
class SidebarFavoritesDragCommitScope;

class SidebarFavoritesController final : public QObject
{
    Q_OBJECT

  public:
    explicit SidebarFavoritesController(ExplorerSettingsController *settings,
                                        QObject *parent = nullptr);

    QAbstractItemModel *model() const;
    QVariantList favorites() const;
    QVariantList hiddenDefaultFavorites() const;
    int revision() const;
    QStringList defaultFavoritePaths() const;

    bool canPin(const QString &path) const;
    bool isFavorite(const QString &path) const;
    QVariantList visibleDefaults(const QVariantList &items) const;
    void pin(const QString &path, const QString &label, const QString &icon);
    void remove(const QString &path);
    void move(const QString &path, int targetIndex);
    bool beginDrag(const QString &path);
    bool previewMove(const QString &path, int finalIndex);
    bool commitDrag();
    void cancelDrag();

  signals:
    void favoritesJsonChanged();
    void hiddenDefaultFavoritesJsonChanged();
    void favoritesChanged();

  private slots:
    void syncFromSettings();

  private:
    friend class SidebarFavoritesDragCommitScope;
    using Core = std::unique_ptr<ExplorerFavorites, decltype(&explorer_favorites_free)>;
    using ControllerState = std::unique_ptr<ExplorerFavoritesControllerState,
                                             decltype(&explorer_favorites_controller_state_free)>;
    Core current() const;
    bool beginDragCommit();
    void endDragCommit();
    bool persistEdit(const Core &core, int operation, const QString &path = {},
                     const QString &label = {}, const QString &icon = {},
                     const QString &itemsJson = {});
    void syncModel(bool publishChanges = true);

    ExplorerSettingsController *m_settings = nullptr;
    SidebarFavoritesModel *m_model = nullptr;
    ControllerState m_controllerState{nullptr, &explorer_favorites_controller_state_free};
};

} // namespace Astrea::Explorer::Native::Backend
