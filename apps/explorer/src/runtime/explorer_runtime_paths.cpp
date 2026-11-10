#include "runtime/explorer_runtime_paths.h"

#include <QDir>
#include <QFileInfo>

#include <cstring>
#include <memory>

#include "runtime_paths_core.h"

namespace Astrea::Explorer::Native::Runtime {
namespace {

QString absoluteCleanPath(const QString &path)
{
    if (path.trimmed().isEmpty())
        return {};
    return QDir::cleanPath(QFileInfo(path).absoluteFilePath());
}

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

bool probePath(void *, ExplorerDirectoryKey path, uint8_t kind)
{
    const QFileInfo info(qtString(path));
    switch (kind) {
    case EXPLORER_RUNTIME_FILE:
        return info.isFile();
    case EXPLORER_RUNTIME_DIRECTORY:
        return info.isDir();
    case EXPLORER_RUNTIME_EXECUTABLE:
        return info.isFile() && info.isExecutable();
    default:
        return false;
    }
}

ExplorerDirectoryKey normalizePath(void *context, ExplorerDirectoryKey base,
                                  ExplorerDirectoryKey relative, bool join)
{
    auto &storage = *static_cast<QString *>(context);
    const QString path = qtString(base);
    storage = absoluteCleanPath(join ? QDir(path).filePath(qtString(relative)) : path);
    return nativeString(storage);
}

} // namespace

ExplorerRuntimePaths ExplorerRuntimeResolver::resolve(
    const QString &executableDirectory,
    const QString &homeDirectory,
    const QProcessEnvironment &environment)
{
    const bool explicitSet = environment.contains(QStringLiteral("ASTREA_ROOT"));
    const QString supplied = environment.value(QStringLiteral("ASTREA_ROOT"));
    const QString development =
        environment.value(QStringLiteral("ASTREA_ORBIT_DEVELOPMENT_RUNTIME_ROOT"));
    const ExplorerRuntimeInput input {
        explicitSet, nativeString(supplied), nativeString(executableDirectory),
        nativeString(development), nativeString(homeDirectory),
    };
    QString normalizedPath;
    const std::unique_ptr<ExplorerRuntimeResolution, decltype(&explorer_runtime_free)> resolution(
        explorer_runtime_resolve(&input, probePath, normalizePath, &normalizedPath),
        &explorer_runtime_free);
    if (!resolution)
        qFatal("Invalid Explorer runtime resolver input");

    const auto view = explorer_runtime_view(resolution.get());
    ExplorerRuntimePaths result;
    result.root = qtString(view.root);
    result.explorerDirectory = qtString(view.explorer_directory);
    result.explorerMainQml = qtString(view.main_qml);
    result.backendProgram = qtString(view.backend);
    result.launcherProgram = qtString(view.launcher);
    result.valid = view.valid;
    result.resourceRootValid = view.valid;
    result.backendAvailable = view.backend_available;
    result.launchAvailable = view.launch_available;
    result.normalRuntimeReady = view.normal_ready;
    result.portalRuntimeReady = view.portal_ready;
    result.importPaths.reserve(qsizetype(view.import_count));
    for (size_t i = 0; i < view.import_count; ++i)
        result.importPaths.append(qtString(explorer_runtime_list_item(resolution.get(), false, i)));
    result.diagnostics.reserve(qsizetype(view.diagnostic_count));
    for (size_t i = 0; i < view.diagnostic_count; ++i)
        result.diagnostics.append(qtString(explorer_runtime_list_item(resolution.get(), true, i)));
    return result;
}

} // namespace Astrea::Explorer::Native::Runtime
