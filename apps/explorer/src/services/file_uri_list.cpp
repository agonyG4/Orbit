#include "services/file_uri_list.h"

#include <QUrl>
#include <utility>

#include "clipboard_core.h"

namespace Astrea::Explorer::Native::Services {

QByteArray fileUriListData(const QStringList &paths)
{
    QList<QByteArray> encoded;
    encoded.reserve(paths.size());
    for (const auto &path : paths) {
        if (!path.isEmpty())
            encoded.append(QUrl::fromLocalFile(path).toEncoded(QUrl::FullyEncoded));
    }

    QList<ExplorerCoreString> urls;
    urls.reserve(encoded.size());
    for (const auto &url : std::as_const(encoded))
        urls.append({reinterpret_cast<const uint8_t *>(url.constData()), size_t(url.size())});

    const auto result = explorer_clipboard_uri_list({urls.constData(), size_t(urls.size())});
    const QByteArray data(reinterpret_cast<const char *>(result.data), qsizetype(result.len));
    explorer_core_bytes_free(result);
    return data;
}

} // namespace Astrea::Explorer::Native::Services
