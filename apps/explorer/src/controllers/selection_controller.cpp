#include "controllers/selection_controller.h"

#include <QByteArray>
#include <QDir>
#include <QFileInfo>
#include <QStringDecoder>

#include <utility>
#include <vector>

namespace Astrea::Explorer::Native::Backend {

namespace {

ExplorerCoreString toCoreString(const QByteArray &value)
{
    return {reinterpret_cast<const uint8_t *>(value.constData()), static_cast<size_t>(value.size())};
}

QString fromCoreString(ExplorerCoreString value)
{
    if (value.data == nullptr || value.len == 0) {
        return {};
    }
    // File names are data, so an initial U+FEFF must not be consumed as an
    // encoding marker (QString::fromUtf8 otherwise strips it).
    QStringDecoder decoder(QStringDecoder::Utf8, QStringConverter::Flag::ConvertInitialBom);
    return decoder(QByteArrayView(reinterpret_cast<const char *>(value.data),
                                 static_cast<qsizetype>(value.len)));
}

void checkCoreStatus(int32_t status)
{
    if (status != EXPLORER_CORE_OK) {
        // A caught Rust panic can leave partially updated state. Continuing would
        // present an inconsistent selection to operations such as delete or drag.
        qFatal("Explorer selection core failed with status %d", status);
    }
}

} // namespace

SelectionController::SelectionController(DirectoryModel *model, QObject *parent)
    : QObject(parent), m_model(model), m_core(explorer_core_state_new(), &explorer_core_state_free)
{
    Q_ASSERT(m_model != nullptr);
    if (!m_core) {
        qFatal("Could not initialize Explorer selection core");
    }

    connect(m_model, &QAbstractItemModel::modelReset, this, &SelectionController::reconcileAfterModelChange);
    connect(m_model, &QAbstractItemModel::rowsRemoved, this, &SelectionController::reconcileAfterModelChange);
    connect(m_model, &QAbstractItemModel::rowsInserted, this,
            &SelectionController::reconcileAfterModelChange);
    connect(m_model, &QAbstractItemModel::rowsMoved, this, [this] { reconcileAfterModelChange(); });
    connect(m_model, &QAbstractItemModel::layoutChanged, this, [this] { reconcileAfterModelChange(); });
    connect(m_model, &QAbstractItemModel::dataChanged, this,
            [this](const QModelIndex &, const QModelIndex &, const QList<int> &roles) {
                if (roles.isEmpty() || roles.contains(DirectoryModel::FileNameRole) ||
                    roles.contains(DirectoryModel::FilePathRole)) {
                    reconcileAfterModelChange();
            } else {
                // Metadata changes still normalize anchors and names, but do
                // not require rebuilding the directory identity cache.
                reconcileSelection();
                }
            });

    // The model may already contain rows when the QObject adapter is constructed.
    syncRowsToCore();
}

QString SelectionController::selectedFile() const
{
    return m_selectedFile;
}

QStringList SelectionController::selectedFiles() const
{
    return m_selectedFiles;
}

QStringList SelectionController::selectedPaths() const
{
    return m_selectedPaths;
}

int SelectionController::lastSelectedIndex() const
{
    return m_lastSelectedIndex;
}

bool SelectionController::isSelected(const QString &name) const
{
    const QByteArray utf8 = name.toUtf8();
    return explorer_core_is_name_selected(m_core.get(), toCoreString(utf8));
}

bool SelectionController::isPathSelected(const QString &path) const
{
    const QByteArray utf8 = path.toUtf8();
    return explorer_core_is_path_selected(m_core.get(), toCoreString(utf8));
}

void SelectionController::clearSelection()
{
    checkCoreStatus(explorer_core_clear(m_core.get()));
    refreshSelectionSnapshot();
}

void SelectionController::removePaths(const QStringList &paths)
{
    if (paths.isEmpty() || m_selectedPaths.isEmpty()) {
        return;
    }
    std::vector<QByteArray> utf8Paths;
    std::vector<ExplorerCoreString> corePaths;
    utf8Paths.reserve(static_cast<size_t>(paths.size()));
    corePaths.reserve(static_cast<size_t>(paths.size()));
    for (const QString &path : paths) {
        utf8Paths.push_back(path.toUtf8());
    }
    for (const QByteArray &path : utf8Paths) {
        corePaths.push_back(toCoreString(path));
    }
    checkCoreStatus(explorer_core_remove_paths(m_core.get(), corePaths.data(), corePaths.size()));
    refreshSelectionSnapshot();
}

void SelectionController::selectAll()
{
    checkCoreStatus(explorer_core_select_all(m_core.get()));
    refreshSelectionSnapshot();
}

void SelectionController::selectByName(const QString &name)
{
    const QByteArray utf8 = name.toUtf8();
    checkCoreStatus(explorer_core_select_name(m_core.get(), toCoreString(utf8)));
    refreshSelectionSnapshot();
}

void SelectionController::selectByPath(const QString &path)
{
    const QByteArray utf8 = path.toUtf8();
    checkCoreStatus(explorer_core_select_path(m_core.get(), toCoreString(utf8)));
    refreshSelectionSnapshot();
}

void SelectionController::selectPathWhenAvailable(const QString &path)
{
    if (path.isEmpty()) {
        return;
    }
    m_pendingSelectPath = path;
    applyPendingSelectPath();
}

void SelectionController::discardPendingSelectOutside(const QString &folderPath)
{
    if (!m_pendingSelectPath.isEmpty() &&
        QFileInfo(m_pendingSelectPath).absolutePath() != QDir(folderPath).absolutePath()) {
        m_pendingSelectPath.clear();
    }
}

bool SelectionController::applyPendingSelectPath()
{
    if (m_pendingSelectPath.isEmpty()) {
        return false;
    }
    const QByteArray utf8Path = m_pendingSelectPath.toUtf8();
    if (!explorer_core_has_path(m_core.get(), toCoreString(utf8Path))) {
        return false;
    }
    const QString selectedPath = std::exchange(m_pendingSelectPath, QString());
    selectByPath(selectedPath);
    return true;
}

void SelectionController::prepareSelectionForDrag(const QString &name, int index)
{
    const QByteArray utf8 = name.toUtf8();
    checkCoreStatus(explorer_core_prepare_drag(m_core.get(), toCoreString(utf8), index));
    refreshSelectionSnapshot();
}

void SelectionController::handleSelection(const QString &name, int index, bool ctrlMode, bool shiftMode,
                                          bool preserveCurrentSelection)
{
    const QByteArray utf8 = name.toUtf8();
    checkCoreStatus(explorer_core_select(m_core.get(), toCoreString(utf8), index, ctrlMode, shiftMode,
                                         preserveCurrentSelection));
    refreshSelectionSnapshot();
}

void SelectionController::reconcileAfterModelChange()
{
    syncRowsToCore();
    reconcileSelection();
}

void SelectionController::reconcileSelection()
{
    if (!applyPendingSelectPath()) {
        checkCoreStatus(explorer_core_reconcile(m_core.get()));
        refreshSelectionSnapshot();
    }
}

void SelectionController::syncRowsToCore()
{
    struct EncodedRow
    {
        QByteArray name;
        QByteArray path;
    };

    std::vector<EncodedRow> encodedRows;
    encodedRows.reserve(static_cast<size_t>(m_model->rowCount()));
    for (int row = 0; row < m_model->rowCount(); ++row) {
        const QModelIndex modelIndex = m_model->index(row, 0);
        encodedRows.push_back({m_model->data(modelIndex, DirectoryModel::FileNameRole).toString().toUtf8(),
                               m_model->data(modelIndex, DirectoryModel::FilePathRole).toString().toUtf8()});
    }

    std::vector<ExplorerCoreRow> rows;
    rows.reserve(encodedRows.size());
    for (const EncodedRow &row : encodedRows) {
        rows.push_back({toCoreString(row.name), toCoreString(row.path)});
    }
    checkCoreStatus(explorer_core_set_rows(m_core.get(), rows.data(), rows.size()));
}

void SelectionController::refreshSelectionSnapshot()
{
    QStringList selectedFiles;
    QStringList selectedPaths;
    const size_t pathCount = explorer_core_selected_count(m_core.get());
    const size_t fileCount = explorer_core_selected_files_count(m_core.get());
    selectedFiles.reserve(static_cast<qsizetype>(fileCount));
    selectedPaths.reserve(static_cast<qsizetype>(pathCount));
    for (size_t index = 0; index < fileCount; ++index) {
        selectedFiles.append(fromCoreString(explorer_core_selected_name(m_core.get(), index)));
    }
    for (size_t index = 0; index < pathCount; ++index) {
        selectedPaths.append(fromCoreString(explorer_core_selected_path(m_core.get(), index)));
    }
    const QString selectedFile = fromCoreString(explorer_core_selected_file(m_core.get()));
    const int lastSelectedIndex = static_cast<int>(explorer_core_last_selected_index(m_core.get()));

    const bool fileChanged = m_selectedFile != selectedFile;
    const bool filesChanged = m_selectedFiles != selectedFiles;
    const bool pathsChanged = m_selectedPaths != selectedPaths;
    const bool indexChanged = m_lastSelectedIndex != lastSelectedIndex;
    m_selectedFile = selectedFile;
    m_selectedFiles = std::move(selectedFiles);
    m_selectedPaths = std::move(selectedPaths);
    m_lastSelectedIndex = lastSelectedIndex;

    if (fileChanged)
        emit selectedFileChanged();
    if (filesChanged)
        emit selectedFilesChanged();
    if (pathsChanged)
        emit selectedPathsChanged();
    if (indexChanged)
        emit lastSelectedIndexChanged();
    if (fileChanged || filesChanged || pathsChanged || indexChanged)
        emit selectionChanged();
}

} // namespace Astrea::Explorer::Native::Backend
