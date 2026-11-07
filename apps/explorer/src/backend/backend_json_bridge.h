#pragma once

#include <QJsonArray>
#include <QJsonObject>
#include <QJsonValue>

#include "backend/backend_protocol_bridge.h"
#include "backend_utility_core.h"

namespace Astrea::Explorer::Native::Backend::ProtocolBridge {

inline QJsonValue projectJson(const ExplorerBackendUtility *decoded, size_t index,
                          ExplorerBackendUtilityNode node)
{
    switch (node.kind) {
    case EXPLORER_UTILITY_BOOL:
        return bool(node.integer);
    case EXPLORER_UTILITY_INTEGER:
        return QJsonValue(qint64(node.integer));
    case EXPLORER_UTILITY_NUMBER:
        return node.number;
    case EXPLORER_UTILITY_STRING:
        return string(node.string);
    case EXPLORER_UTILITY_ARRAY: {
        QJsonArray result;
        for (size_t i = index + 1; i < node.end;) {
            const auto child = explorer_backend_utility_node(decoded, i);
            result.append(projectJson(decoded, i, child));
            i = child.end;
        }
        return result;
    }
    case EXPLORER_UTILITY_OBJECT: {
        QJsonObject result;
        for (size_t i = index + 1; i < node.end;) {
            const auto child = explorer_backend_utility_node(decoded, i);
            result.insert(string(child.key), projectJson(decoded, i, child));
            i = child.end;
        }
        return result;
    }
    default:
        return QJsonValue();
    }
}

} // namespace Astrea::Explorer::Native::Backend::ProtocolBridge
