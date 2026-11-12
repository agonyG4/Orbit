#include "controllers/sidebar_favorites_controller.h"

#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonValue>
#include <QPointer>
#include <QStringDecoder>
#include <vector>

#include "controllers/explorer_settings_controller.h"
#include "models/sidebar_favorites_model.h"

namespace Astrea::Explorer::Native::Backend {
class SidebarFavoritesDragCommitScope final
{
  public:
    explicit SidebarFavoritesDragCommitScope(SidebarFavoritesController *controller)
        : m_controller(controller)
    {}
    ~SidebarFavoritesDragCommitScope()
    {
        if (m_controller)
            m_controller->endDragCommit();
    }
    SidebarFavoritesDragCommitScope(const SidebarFavoritesDragCommitScope &) = delete;
    SidebarFavoritesDragCommitScope &operator=(const SidebarFavoritesDragCommitScope &) = delete;

  private:
    QPointer<SidebarFavoritesController> m_controller;
};

namespace {
ExplorerCoreString string(const QByteArray &value)
{
    return {reinterpret_cast<const uint8_t *>(value.constData()), size_t(value.size())};
}
QString string(ExplorerCoreString value)
{
    QStringDecoder decoder(QStringDecoder::Utf8, QStringConverter::Flag::ConvertInitialBom);
    return decoder(
        QByteArrayView(reinterpret_cast<const char *>(value.data), qsizetype(value.len)));
}
QByteArray bytes(ExplorerCoreString value)
{
    return QByteArray(reinterpret_cast<const char *>(value.data), qsizetype(value.len));
}
void require(int32_t status)
{
    if (status != EXPLORER_CORE_OK)
        qFatal("Explorer favorites core failed: %d", status);
}
QVariantList list(ExplorerCoreString json)
{
    return QJsonDocument::fromJson(bytes(json)).array().toVariantList();
}
int32_t numberText(void *context, ExplorerCoreString json, ExplorerCoreString *out)
{
    // Keep Qt's legacy QVariant numeric conversion without any policy in this callback.
    auto &storage = *static_cast<QByteArray *>(context);
    storage = QJsonDocument::fromJson(bytes(json)).array().at(0).toVariant().toString().toUtf8();
    *out = string(storage);
    return EXPLORER_CORE_OK;
}
} // namespace

SidebarFavoritesController::SidebarFavoritesController(ExplorerSettingsController *settings,
                                                       QObject *parent)
    : QObject(parent), m_settings(settings), m_model(new SidebarFavoritesModel(this))
{
    Q_ASSERT(m_settings != nullptr);
    ExplorerFavoritesControllerState *state = nullptr;
    require(explorer_favorites_controller_state_new(&state));
    m_controllerState.reset(state);
    connect(m_settings, &ExplorerSettingsController::sidebarFavoritesJsonChanged, this,
            &SidebarFavoritesController::syncFromSettings);
    connect(m_settings, &ExplorerSettingsController::sidebarHiddenDefaultFavoritesJsonChanged, this,
            &SidebarFavoritesController::syncFromSettings);
    connect(m_settings, &ExplorerSettingsController::sidebarFavoritesJsonChanged, this,
            &SidebarFavoritesController::favoritesJsonChanged);
    connect(m_settings, &ExplorerSettingsController::sidebarHiddenDefaultFavoritesJsonChanged, this,
            &SidebarFavoritesController::hiddenDefaultFavoritesJsonChanged);
    syncModel(false);
}

SidebarFavoritesController::Core SidebarFavoritesController::current() const
{
    const auto saved = m_settings->sidebarFavoritesJson().toUtf8();
    const auto hidden = m_settings->sidebarHiddenDefaultFavoritesJson().toUtf8();
    const auto home = QDir::homePath().toUtf8();
    const auto dataHome = qEnvironmentVariable("XDG_DATA_HOME").toUtf8();
    QByteArray numberStorage;
    const ExplorerFavoritesInput input{string(saved),    string(hidden),   string(home),
                                       string(dataHome), {}, &numberStorage,
                                       &numberText};
    ExplorerFavorites *core = nullptr;
    require(explorer_favorites_new_from_home(&input, &core));
    return Core(core, &explorer_favorites_free);
}

QAbstractItemModel *SidebarFavoritesController::model() const
{
    return m_model;
}
QVariantList SidebarFavoritesController::favorites() const
{
    const auto core = current();
    return list(explorer_favorites_view(core.get()).favorites_json);
}
QVariantList SidebarFavoritesController::hiddenDefaultFavorites() const
{
    const auto core = current();
    return list(explorer_favorites_view(core.get()).hidden_json);
}
int SidebarFavoritesController::revision() const
{
    int revision = 0;
    require(explorer_favorites_controller_state_revision(m_controllerState.get(), &revision));
    return revision;
}
QStringList SidebarFavoritesController::defaultFavoritePaths() const
{
    const auto core = current();
    const auto paths = explorer_favorites_view(core.get()).default_paths;
    QStringList result;
    for (size_t index = 0; index < paths.len; ++index)
        result.append(string(paths.items[index]));
    return result;
}
bool SidebarFavoritesController::canPin(const QString &path) const
{
    const auto input = path.toUtf8();
    const auto home = QDir::homePath().toUtf8();
    const auto dataHome = qEnvironmentVariable("XDG_DATA_HOME").toUtf8();
    bool result = false;
    require(explorer_favorites_can_pin(string(input), string(home), string(dataHome), &result));
    return result;
}
bool SidebarFavoritesController::isFavorite(const QString &path) const
{
    const auto core = current();
    const auto input = path.toUtf8();
    bool result = false;
    require(explorer_favorites_query(core.get(), 1, string(input), &result));
    return result;
}
QVariantList SidebarFavoritesController::visibleDefaults(const QVariantList &items) const
{
    const auto core = current();
    std::vector<QByteArray> paths;
    paths.reserve(size_t(items.size()));
    for (const auto &value : items)
        paths.push_back(value.toMap().value(QStringLiteral("path")).toString().toUtf8());
    std::vector<ExplorerCoreString> views;
    views.reserve(paths.size());
    for (const auto &path : paths)
        views.push_back(string(path));
    QByteArray visible(items.size(), Qt::Uninitialized);
    require(explorer_favorites_visible(core.get(), {views.data(), views.size()},
                                       reinterpret_cast<uint8_t *>(visible.data())));
    QVariantList result;
    for (qsizetype index = 0; index < items.size(); ++index)
        if (visible.at(index))
            result.append(items.at(index));
    return result;
}
bool SidebarFavoritesController::persistEdit(const Core &core, int operation, const QString &path,
                                             const QString &label, const QString &icon,
                                             const QString &itemsJson)
{
    const auto pathBytes = path.toUtf8(), labelBytes = label.toUtf8(), iconBytes = icon.toUtf8();
    const auto items = itemsJson.toUtf8();
    ExplorerFavoritesEdit *raw = nullptr;
    require(explorer_favorites_edit(core.get(), operation, string(pathBytes), string(labelBytes),
                                    string(iconBytes), string(items), &raw));
    const std::unique_ptr<ExplorerFavoritesEdit, decltype(&explorer_favorites_edit_free)> edit(
        raw, &explorer_favorites_edit_free);
    const auto view = explorer_favorites_edit_view(edit.get());
    if (view.destination == 0)
        return false;
    // Rust chooses the complete persisted value. Qt retains its canonical native
    // JSON byte representation, including key order and number formatting.
    const auto json =
        QString::fromUtf8(QJsonDocument::fromJson(bytes(view.json)).toJson(QJsonDocument::Compact));
    if (view.destination == 1)
        m_settings->setSidebarFavoritesJson(json);
    else
        m_settings->setSidebarHiddenDefaultFavoritesJson(json);
    return true;
}
void SidebarFavoritesController::pin(const QString &path, const QString &label, const QString &icon)
{
    const auto core = current();
    persistEdit(core, 0, path, label, icon);
}
void SidebarFavoritesController::remove(const QString &path)
{
    const auto core = current();
    persistEdit(core, 1, path);
}
void SidebarFavoritesController::move(const QString &path, int targetIndex)
{
    if (!beginDrag(path))
        return;
    if (!previewMove(path, targetIndex)) {
        cancelDrag();
        return;
    }
    commitDrag();
}
bool SidebarFavoritesController::beginDrag(const QString &path)
{
    bool inProgress = false;
    require(explorer_favorites_controller_state_drag_commit_in_progress(m_controllerState.get(),
                                                                       &inProgress));
    if (inProgress)
        return false;
    return m_model->beginDrag(path);
}
bool SidebarFavoritesController::previewMove(const QString &path, int finalIndex)
{
    return m_model->moveFavorite(path, finalIndex);
}
bool SidebarFavoritesController::commitDrag()
{
    bool inProgress = false;
    require(explorer_favorites_controller_state_drag_commit_in_progress(m_controllerState.get(),
                                                                       &inProgress));
    if (inProgress || !m_model->dragActive() || !beginDragCommit())
        return false;
    SidebarFavoritesDragCommitScope commitScope(this);
    QPointer<SidebarFavoritesController> controllerGuard(this);
    QPointer<SidebarFavoritesModel> modelGuard(m_model);
    QPointer<ExplorerSettingsController> settingsGuard(m_settings);
    const auto snapshot = current();
    const auto committed = m_model->commitDrag();
    if (!controllerGuard || !modelGuard || !settingsGuard)
        return false;
    // Direct model callers can start another drag from the synchronous signal.
    // Leave that newer operation active and let its own commit persist it.
    if (modelGuard->dragActive())
        return false;
    // commitDrag emits dragActiveChanged synchronously. Reentrant observers may
    // update settings there, so only persist if the Rust snapshot is still current.
    const auto core = current();
    bool snapshotMatches = false;
    require(explorer_favorites_drag_snapshot_matches(snapshot.get(), core.get(),
                                                      &snapshotMatches));
    if (!snapshotMatches)
        return false;
    return persistEdit(
        core, 2, {}, {}, {},
        QString::fromUtf8(
            QJsonDocument(QJsonArray::fromVariantList(committed)).toJson(QJsonDocument::Compact)));
}
void SidebarFavoritesController::cancelDrag()
{
    m_model->cancelDrag();
}
void SidebarFavoritesController::syncFromSettings()
{
    syncModel();
}
void SidebarFavoritesController::syncModel(bool publishChanges)
{
    m_model->setItems(favorites());
    if (!publishChanges)
        return;
    int revision = 0;
    require(explorer_favorites_controller_state_advance_revision(m_controllerState.get(),
                                                                  &revision));
    emit favoritesChanged();
}

bool SidebarFavoritesController::beginDragCommit()
{
    bool acquired = false;
    require(explorer_favorites_controller_state_begin_drag_commit(m_controllerState.get(),
                                                                  &acquired));
    return acquired;
}

void SidebarFavoritesController::endDragCommit()
{
    require(explorer_favorites_controller_state_end_drag_commit(m_controllerState.get()));
}
} // namespace Astrea::Explorer::Native::Backend
