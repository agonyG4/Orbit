#include "models/sidebar_favorites_model.h"

#include <QDir>

namespace Astrea::Explorer::Native::Backend {

namespace {

ExplorerDirectoryKey nativeString(const QString &path)
{
    return {path.utf16(), size_t(path.size())};
}

QString normalizedPath(const QString &path)
{
    return path.startsWith(QLatin1Char('/')) ? QDir::cleanPath(path) : path;
}

struct FavoritePathContext
{
    const QVariantList *items = nullptr;
    QString candidate;
};

bool favoritePathAt(void *context, intptr_t row, ExplorerDirectoryKey *outPath)
{
    auto *paths = static_cast<FavoritePathContext *>(context);
    if (!paths || !paths->items || !outPath || row < 0 || row >= paths->items->size())
        return false;

    paths->candidate = normalizedPath(
        paths->items->at(int(row)).toMap().value(QStringLiteral("path")).toString());
    *outPath = nativeString(paths->candidate);
    return true;
}

} // namespace

SidebarFavoritesModel::SidebarFavoritesModel(QObject *parent)
    : QAbstractListModel(parent)
    , m_drag(explorer_favorite_drag_new(), &explorer_favorite_drag_free)
{
}

int SidebarFavoritesModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : m_items.size();
}

QVariant SidebarFavoritesModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.column() != 0 || index.row() < 0
        || index.row() >= m_items.size()) {
        return {};
    }

    const QVariantMap item = m_items.at(index.row()).toMap();
    switch (role) {
    case Qt::DisplayRole:
        return item;
    case PathRole:
        return item.value(QStringLiteral("path"));
    case LabelRole:
        return item.value(QStringLiteral("label"));
    case IconRole:
        return item.value(QStringLiteral("icon"));
    default:
        return {};
    }
}

QHash<int, QByteArray> SidebarFavoritesModel::roleNames() const
{
    return {
        {PathRole, QByteArrayLiteral("path")},
        {LabelRole, QByteArrayLiteral("label")},
        {IconRole, QByteArrayLiteral("icon")},
    };
}

QVariantList SidebarFavoritesModel::items() const
{
    return m_items;
}

void SidebarFavoritesModel::setItems(const QVariantList &items)
{
    if (m_items == items && !dragActive()) {
        return;
    }
    beginResetModel();
    m_items = items;
    m_dragOriginalItems.clear();
    endResetModel();
    endDrag();
}

int SidebarFavoritesModel::indexOfPath(const QString &path) const
{
    const QString normalized = normalizedPath(path);
    FavoritePathContext context{&m_items, {}};
    return int(explorer_favorite_index_of_path(nativeString(normalized), m_items.size(),
                                               &favoritePathAt, &context));
}

bool SidebarFavoritesModel::dragActive() const
{
    return explorer_favorite_drag_active(m_drag.get());
}

bool SidebarFavoritesModel::beginDrag(const QString &path)
{
    const auto normalized = normalizedPath(path);
    if (!explorer_favorite_drag_begin(m_drag.get(), nativeString(normalized), indexOfPath(path)))
        return false;
    m_dragOriginalItems = m_items;
    emit dragActiveChanged();
    return true;
}

bool SidebarFavoritesModel::moveFavorite(const QString &path, int finalIndex)
{
    const auto normalized = normalizedPath(path);
    const auto source = indexOfPath(path);
    const auto target = explorer_favorite_drag_target(m_drag.get(), nativeString(normalized),
                                                       source, finalIndex, m_items.size());
    return target >= 0 && moveRow(source, int(target));
}

QVariantList SidebarFavoritesModel::commitDrag()
{
    const QVariantList result = m_items;
    m_dragOriginalItems.clear();
    endDrag();
    return result;
}

void SidebarFavoritesModel::cancelDrag()
{
    if (!dragActive()) {
        return;
    }
    const QVariantList original = m_dragOriginalItems;
    setItems(original);
}

bool SidebarFavoritesModel::moveRow(int sourceIndex, int targetIndex)
{
    if (sourceIndex == targetIndex || sourceIndex < 0 || targetIndex < 0
        || sourceIndex >= m_items.size() || targetIndex >= m_items.size()) {
        return false;
    }

    const int destinationChild = targetIndex > sourceIndex ? targetIndex + 1 : targetIndex;
    if (!beginMoveRows(QModelIndex(), sourceIndex, sourceIndex, QModelIndex(), destinationChild)) {
        return false;
    }
    const QVariant item = m_items.takeAt(sourceIndex);
    m_items.insert(targetIndex, item);
    endMoveRows();
    return true;
}

void SidebarFavoritesModel::endDrag()
{
    if (explorer_favorite_drag_end(m_drag.get()))
        emit dragActiveChanged();
}

} // namespace Astrea::Explorer::Native::Backend
