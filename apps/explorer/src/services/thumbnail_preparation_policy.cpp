#include "services/thumbnail_preparation_policy.h"

#include <QByteArray>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QScopeGuard>
#include <QSaveFile>
#include <QStringDecoder>

#include <utility>
#include <vector>

namespace Astrea::Explorer::Native::Services {
namespace {
constexpr qsizetype kMaxStateBytes = 1024 * 1024;

ExplorerCoreString coreString(const QByteArray &bytes)
{
    return {reinterpret_cast<const uint8_t *>(bytes.constData()), size_t(bytes.size())};
}

QString qtString(ExplorerCoreString value)
{
    if (value.len == 0) {
        return {};
    }
    QStringDecoder decoder(QStringDecoder::Utf8, QStringConverter::Flag::ConvertInitialBom);
    return decoder(QByteArrayView(reinterpret_cast<const char *>(value.data), qsizetype(value.len)));
}

bool accepted(int32_t status)
{
    if (status == EXPLORER_CORE_PANIC) {
        qFatal("Explorer thumbnail policy panicked");
    }
    return status == EXPLORER_CORE_OK;
}

void requireSuccess(int32_t status)
{
    if (!accepted(status)) {
        qFatal("Explorer thumbnail policy integration failed with status %d", status);
    }
}
} // namespace

ThumbnailPreparationPolicy::ThumbnailPreparationPolicy(QString stateFilePath, QStringList defaultRoots)
    : m_stateFilePath(std::move(stateFilePath)), m_core(nullptr, &explorer_thumbnail_policy_free)
{
    std::vector<QByteArray> encoded;
    encoded.reserve(size_t(defaultRoots.size()));
    for (const QString &root : defaultRoots) {
        encoded.push_back(root.toUtf8());
    }
    std::vector<ExplorerCoreString> roots;
    roots.reserve(encoded.size());
    for (const QByteArray &root : encoded) {
        roots.push_back(coreString(root));
    }
    const QByteArray home = QDir::homePath().toUtf8();
    ExplorerThumbnailPolicy *state = nullptr;
    requireSuccess(explorer_thumbnail_policy_new(roots.data(), roots.size(), coreString(home), &state));
    m_core.reset(state);
}

ThumbnailPreparationPolicy::ThumbnailPreparationPolicy(const ThumbnailPreparationPolicy &other)
    : m_stateFilePath(other.m_stateFilePath), m_core(nullptr, &explorer_thumbnail_policy_free)
{
    ExplorerThumbnailPolicy *state = nullptr;
    requireSuccess(explorer_thumbnail_policy_clone(other.m_core.get(), &state));
    m_core.reset(state);
}

ThumbnailPreparationPolicy &ThumbnailPreparationPolicy::operator=(const ThumbnailPreparationPolicy &other)
{
    if (this != &other) {
        ThumbnailPreparationPolicy copy(other);
        m_stateFilePath.swap(copy.m_stateFilePath);
        m_core.swap(copy.m_core);
    }
    return *this;
}

bool ThumbnailPreparationPolicy::load()
{
    QFile file(m_stateFilePath);
    if (!file.exists()) {
        const QByteArray empty = QByteArrayLiteral("{\"version\":1,\"modes\":[],\"history\":[]}");
        return accepted(explorer_thumbnail_policy_load(m_core.get(), coreString(empty)));
    }
    if (!file.open(QIODevice::ReadOnly) || file.size() < 0 || file.size() > kMaxStateBytes) {
        return false;
    }
    const QByteArray bytes = file.read(kMaxStateBytes + 1);
    if (bytes.size() > kMaxStateBytes || file.error() != QFileDevice::NoError) {
        return false;
    }
    return accepted(explorer_thumbnail_policy_load(m_core.get(), coreString(bytes)));
}

bool ThumbnailPreparationPolicy::save() const
{
    ExplorerCoreBytes bytes {};
    if (!accepted(explorer_thumbnail_policy_save(m_core.get(), &bytes))) {
        return false;
    }
    const auto release = qScopeGuard([bytes] { explorer_core_bytes_free(bytes); });
    const QFileInfo stateInfo(m_stateFilePath);
    const QString parentPath = stateInfo.absolutePath();
    const bool parentExisted = QFileInfo::exists(parentPath);
    if (!QDir().mkpath(parentPath)) {
        return false;
    }
    if (!parentExisted && !QFile::setPermissions(parentPath,
            QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner)) {
        return false;
    }
    QSaveFile file(m_stateFilePath);
    file.setDirectWriteFallback(false);
    if (!file.open(QIODevice::WriteOnly)) {
        return false;
    }
    if (file.write(reinterpret_cast<const char *>(bytes.data), qint64(bytes.len)) != qint64(bytes.len)
        || !file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner)) {
        file.cancelWriting();
        return false;
    }
    return file.commit();
}

bool ThumbnailPreparationPolicy::recordVisit(const QString &path, const QDate &day)
{
    const QByteArray encodedPath = path.toUtf8();
    return accepted(explorer_thumbnail_policy_record_visit(m_core.get(), coreString(encodedPath), day.toJulianDay()));
}

bool ThumbnailPreparationPolicy::setMode(const QString &path, Mode modeValue)
{
    const QByteArray encodedPath = path.toUtf8();
    return accepted(explorer_thumbnail_policy_set_mode(m_core.get(), coreString(encodedPath), int32_t(modeValue)));
}

ThumbnailPreparationPolicy::Mode ThumbnailPreparationPolicy::mode(const QString &path) const
{
    const QByteArray encodedPath = path.toUtf8();
    int32_t result = int32_t(Mode::Automatic);
    requireSuccess(explorer_thumbnail_policy_mode(m_core.get(), coreString(encodedPath), &result));
    return Mode(result);
}

QStringList ThumbnailPreparationPolicy::preparedRoots(const QDate &today)
{
    ExplorerThumbnailRoots *snapshot = nullptr;
    requireSuccess(explorer_thumbnail_policy_roots(m_core.get(), today.toJulianDay(), &snapshot));
    const auto release = qScopeGuard([snapshot] { explorer_thumbnail_roots_free(snapshot); });
    const auto roots = explorer_thumbnail_roots_view(snapshot);
    QStringList result;
    result.reserve(qsizetype(roots.len));
    for (size_t index = 0; index < roots.len; ++index) {
        result.append(qtString(roots.items[index]));
    }
    return result;
}

bool ThumbnailPreparationPolicy::shouldPrepare(const QString &path, const QDate &today)
{
    const QByteArray encodedPath = path.toUtf8();
    bool result = false;
    requireSuccess(explorer_thumbnail_policy_should_prepare(m_core.get(), coreString(encodedPath), today.toJulianDay(), &result));
    return result;
}

} // namespace Astrea::Explorer::Native::Services
