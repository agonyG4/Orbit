#include "services/clipboard_service.h"
#include "services/file_uri_list.h"
#include "backend/backend_protocol_bridge.h"
#include "clipboard_core.h"

#include <QBuffer>
#include <QClipboard>
#include <QDir>
#include <QFileInfo>
#include <QSaveFile>
#include <QUrl>
#include <QVariant>

namespace Astrea::Explorer::Native::Services {

ClipboardService::ClipboardService(QClipboard *clipboard)
    : m_clipboard(clipboard)
{
}

std::unique_ptr<QMimeData> ClipboardService::fileMimeData(const QStringList &paths) const
{
    QList<QUrl> urls;
    QStringList textPaths;
    for (const QString &path : paths) {
        if (path.isEmpty()) {
            continue;
        }
        const QUrl url = QUrl::fromLocalFile(path);
        urls.append(url);
        textPaths.append(path);
    }
    if (urls.isEmpty()) {
        return nullptr;
    }

    auto mimeData = std::make_unique<QMimeData>();
    mimeData->setUrls(urls);
    mimeData->setData(QStringLiteral("text/uri-list"), fileUriListData(paths));
    mimeData->setText(textPaths.join(QLatin1Char('\n')));
    return mimeData;
}

std::unique_ptr<QMimeData> ClipboardService::imageMimeData(const QImage &image) const
{
    if (image.isNull()) {
        return nullptr;
    }

    QByteArray pngBytes;
    QBuffer buffer(&pngBytes);
    if (!buffer.open(QIODevice::WriteOnly) || !image.save(&buffer, "PNG") || pngBytes.isEmpty()) {
        return nullptr;
    }

    auto mimeData = std::make_unique<QMimeData>();
    mimeData->setData(QStringLiteral("image/png"), pngBytes);
    mimeData->setImageData(QVariant::fromValue(image));
    return mimeData;
}

bool ClipboardService::publishFilePaths(const QStringList &paths) const
{
    return publish(fileMimeData(paths));
}

bool ClipboardService::publishImage(const QImage &image) const
{
    return publish(imageMimeData(image));
}

bool ClipboardService::clear() const
{
    if (m_clipboard == nullptr) {
        return false;
    }
    m_clipboard->clear(QClipboard::Clipboard);
    return true;
}

QStringList ClipboardService::filePaths() const
{
    if (m_clipboard == nullptr || m_clipboard->mimeData() == nullptr) {
        return {};
    }
    QStringList paths;
    for (const QUrl &url : m_clipboard->mimeData()->urls()) {
        if (url.isLocalFile()) {
            paths.append(url.toLocalFile());
        }
    }
    return paths;
}

QImage ClipboardService::image() const
{
    if (m_clipboard == nullptr || m_clipboard->mimeData() == nullptr) {
        return {};
    }
    const QMimeData *mimeData = m_clipboard->mimeData();
    if (mimeData->imageData().canConvert<QImage>()) {
        return qvariant_cast<QImage>(mimeData->imageData());
    }
    const auto formats = mimeData->formats();
    const Backend::ProtocolBridge::Strings names(formats);
    struct DecodeContext { const QMimeData &data; const QStringList &formats; QImage image; };
    DecodeContext context{*mimeData, formats, {}};
    const auto decode = [](void *opaque, size_t index) {
        auto &context = *static_cast<DecodeContext *>(opaque);
        context.image = QImage::fromData(context.data.data(context.formats.at(qsizetype(index))));
        return !context.image.isNull();
    };
    explorer_clipboard_decode_image(names.view(), decode, &context);
    return context.image;
}

QString ClipboardService::pasteImage(const QString &directory, QString *error) const
{
    const QImage clipboardImage = image();
    if (clipboardImage.isNull()) {
        if (error != nullptr) {
            *error = QStringLiteral("clipboard does not contain an image");
        }
        return {};
    }
    QDir destination(directory);
    if (!destination.exists() && !QDir().mkpath(directory)) {
        if (error != nullptr) {
            *error = QStringLiteral("could not create image destination");
        }
        return {};
    }
    const auto exists = [](void *context, ExplorerCoreString name) {
        const auto &dir = *static_cast<const QDir *>(context);
        return QFileInfo::exists(dir.filePath(QString::fromLatin1(
            reinterpret_cast<const char *>(name.data), qsizetype(name.len))));
    };
    const auto name = explorer_clipboard_image_name(exists, &destination);
    if (name.len == 0) {
        if (error != nullptr)
            *error = QStringLiteral("could not choose a clipboard image filename");
        return {};
    }
    const QString target = destination.filePath(QString::fromLatin1(
        reinterpret_cast<const char *>(name.data), qsizetype(name.len)));
    explorer_core_bytes_free(name);
    QSaveFile output(target);
    if (!output.open(QIODevice::WriteOnly) || !clipboardImage.save(&output, "PNG")
        || !output.commit()) {
        if (error != nullptr) {
            *error = QStringLiteral("could not write clipboard image");
        }
        return {};
    }
    return target;
}

bool ClipboardService::publish(std::unique_ptr<QMimeData> mimeData) const
{
    if (m_clipboard == nullptr || mimeData == nullptr) {
        return false;
    }
    m_clipboard->setMimeData(mimeData.release());
    return true;
}

} // namespace Astrea::Explorer::Native::Services
