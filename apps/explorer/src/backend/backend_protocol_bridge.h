#pragma once

#include <QByteArray>
#include <QStringDecoder>
#include <QStringList>
#include <memory>
#include <vector>

#include "backend_protocol_core.h"

namespace Astrea::Explorer::Native::Backend::ProtocolBridge {

using Lifecycle = std::unique_ptr<ExplorerBackendLifecycle, decltype(&explorer_backend_lifecycle_free)>;

inline Lifecycle makeLifecycle()
{
    return Lifecycle(explorer_backend_lifecycle_new(), &explorer_backend_lifecycle_free);
}

inline ExplorerCoreString bytes(const QByteArray &value)
{
    return {reinterpret_cast<const uint8_t *>(value.constData()), size_t(value.size())};
}

inline QByteArray byteArray(ExplorerCoreString value)
{
    return QByteArray(reinterpret_cast<const char *>(value.data), qsizetype(value.len));
}

inline QString string(ExplorerCoreString value)
{
    if (value.len == 0)
        return {};
    QStringDecoder decoder(QStringDecoder::Utf8, QStringConverter::Flag::ConvertInitialBom);
    return decoder(QByteArrayView(reinterpret_cast<const char *>(value.data), qsizetype(value.len)));
}

class Strings
{
public:
    explicit Strings(const QStringList &values)
    {
        m_storage.reserve(size_t(values.size()));
        m_views.reserve(size_t(values.size()));
        for (const auto &value : values) {
            m_storage.push_back(value.toUtf8());
            m_views.push_back(bytes(m_storage.back()));
        }
    }
    ExplorerCoreStringList view() const { return {m_views.data(), m_views.size()}; }

private:
    std::vector<QByteArray> m_storage;
    std::vector<ExplorerCoreString> m_views;
};

inline QStringList command(uint8_t kind, const QStringList &fields = {},
                           const QStringList &items = {}, uint8_t flags = 0)
{
    const Strings encodedFields(fields);
    const Strings encodedItems(items);
    const std::unique_ptr<ExplorerBackendArguments, decltype(&explorer_backend_arguments_free)> args(
        explorer_backend_command(kind, encodedFields.view(), encodedItems.view(), flags),
        &explorer_backend_arguments_free);
    if (!args)
        qFatal("Invalid Explorer backend command");
    const auto count = explorer_backend_arguments_count(args.get());
    QStringList result;
    result.reserve(qsizetype(count));
    for (size_t i = 0; i < count; ++i)
        result.append(string(explorer_backend_argument(args.get(), i)));
    return result;
}

} // namespace Astrea::Explorer::Native::Backend::ProtocolBridge
