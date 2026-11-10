#include "services/file_uri_list.h"

#include <QUrl>
#include <cstring>
#include <memory>
#include <utility>

#include "clipboard_core.h"

namespace Astrea::Explorer::Native::Services {

PreparedFilePaths prepareFilePaths(const QStringList &paths)
{
    QList<ExplorerDirectoryKey> keys;
    keys.reserve(paths.size());
    for (const auto &path : paths)
        keys.append({path.utf16(), size_t(path.size())});
    const std::unique_ptr<ExplorerClipboardPaths, decltype(&explorer_clipboard_paths_free)> plan(
        explorer_clipboard_paths_new(keys.constData(), size_t(keys.size())),
        &explorer_clipboard_paths_free);
    if (!plan)
        qFatal("Invalid clipboard paths");
    const auto view = explorer_clipboard_paths_view(plan.get());
    PreparedFilePaths prepared;
    prepared.text.resize(qsizetype(view.text.len));
    if (view.text.len)
        std::memcpy(prepared.text.data(), view.text.data, view.text.len * sizeof(uint16_t));
    QList<QByteArray> encoded;
    encoded.reserve(qsizetype(view.len));
    prepared.urls.reserve(qsizetype(view.len));
    for (size_t index = 0; index < view.len; ++index) {
        const auto url = QUrl::fromLocalFile(paths.at(qsizetype(view.indices[index])));
        prepared.urls.append(url);
        encoded.append(url.toEncoded(QUrl::FullyEncoded));
    }

    QList<ExplorerCoreString> urls;
    urls.reserve(encoded.size());
    for (const auto &url : std::as_const(encoded))
        urls.append({reinterpret_cast<const uint8_t *>(url.constData()), size_t(url.size())});

    const auto result = explorer_clipboard_uri_list({urls.constData(), size_t(urls.size())});
    prepared.uriList = QByteArray(reinterpret_cast<const char *>(result.data), qsizetype(result.len));
    explorer_core_bytes_free(result);
    return prepared;
}

QByteArray fileUriListData(const QStringList &paths)
{
    return prepareFilePaths(paths).uriList;
}

} // namespace Astrea::Explorer::Native::Services
