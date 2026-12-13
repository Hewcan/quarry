#include "mod_log_model.h"

#include <QDateTime>

#include <algorithm>

namespace quarry::ui {

using quarry::mods::ModHost;
using quarry::mods::ModLogEntry;
using quarry::mods::ModLogLevel;

namespace {

int levelNumber(ModLogLevel level)
{
    return static_cast<int>(level);
}

} // namespace

ModLogModel::ModLogModel(QObject *parent)
    : QAbstractListModel(parent)
{ }

// NOLINTBEGIN(clang-analyzer-cplusplus.NewDelete): QPointer false positive
void ModLogModel::setHost(ModHost *host)
{
    if (m_host)
        disconnect(m_host, nullptr, this, nullptr);
    m_host = host;
    if (m_host) {
        connect(m_host, &ModHost::logged, this,
                [this](const QString &, const ModLogEntry &entry) { append(entry); });
        connect(m_host, &ModHost::logsCleared, this, &ModLogModel::onCleared);
    }
    reload();
}

void ModLogModel::reload()
{
    const int before = count();
    beginResetModel();
    m_all.clear();
    m_rows.clear();
    if (m_host) {
        for (const ModLogEntry &entry : m_host->logs()) {
            m_all.push_back({ ++m_seq, entry });
            if (passes(entry))
                m_rows.push_back(m_all.back());
        }
    }
    endResetModel();
    if (count() != before)
        emit countChanged();
}
// NOLINTEND(clang-analyzer-cplusplus.NewDelete)

bool ModLogModel::passes(const ModLogEntry &entry) const
{
    return levelNumber(entry.level) >= m_minLevel
        && (m_modFilter.isEmpty() || entry.modId == m_modFilter);
}

void ModLogModel::rebuildRows()
{
    const int before = count();
    beginResetModel();
    m_rows.clear();
    for (const Line &line : m_all)
        if (passes(line.entry))
            m_rows.push_back(line);
    endResetModel();
    if (count() != before)
        emit countChanged();
}

void ModLogModel::setModFilter(const QString &modId)
{
    if (modId == m_modFilter)
        return;
    m_modFilter = modId;
    rebuildRows();
    emit filterChanged();
}

void ModLogModel::setMinLevel(int level)
{
    level = std::clamp(level, 0, 2);
    if (level == m_minLevel)
        return;
    m_minLevel = level;
    rebuildRows();
    emit filterChanged();
}

void ModLogModel::append(const ModLogEntry &entry)
{
    const Line line { ++m_seq, entry };
    m_all.push_back(line);

    // The host keeps kMaxLogEntriesPerMod lines of each mod; so does the model.
    const auto sameMod = [&entry](const Line &l) { return l.entry.modId == entry.modId; };
    if (std::count_if(m_all.begin(), m_all.end(), sameMod) > ModHost::kMaxLogEntriesPerMod) {
        const auto oldest = std::find_if(m_all.begin(), m_all.end(), sameMod);
        const quint64 seq = oldest->seq;
        m_all.erase(oldest);
        const auto shown = std::find_if(m_rows.begin(), m_rows.end(),
                                        [seq](const Line &l) { return l.seq == seq; });
        if (shown != m_rows.end()) {
            const int row = static_cast<int>(shown - m_rows.begin());
            beginRemoveRows({}, row, row);
            m_rows.erase(shown);
            endRemoveRows();
        }
    }

    if (passes(entry)) {
        const int row = count();
        beginInsertRows({}, row, row);
        m_rows.push_back(line);
        endInsertRows();
        emit countChanged();
    }
}

void ModLogModel::onCleared(const QString &modId)
{
    if (modId.isEmpty()) {
        reload();
        return;
    }
    std::erase_if(m_all, [&modId](const Line &l) { return l.entry.modId == modId; });
    rebuildRows();
}

QString ModLogModel::nameOf(const QString &modId) const
{
    const auto manifest = m_host ? m_host->manifest(modId) : std::nullopt;
    return manifest ? manifest->name : modId;
}

QString ModLogModel::lineText(const Line &line) const
{
    const QString level = line.entry.level == ModLogLevel::Error ? tr("Error")
        : line.entry.level == ModLogLevel::Warn                  ? tr("Warning")
                                                                 : tr("Info");
    const QString time = QDateTime::fromMSecsSinceEpoch(line.entry.timestampMs)
                             .toString(QStringLiteral("HH:mm:ss"));
    return QStringLiteral("%1 %2 [%3] %4")
        .arg(time, nameOf(line.entry.modId), level, line.entry.text);
}

QString ModLogModel::filteredText() const
{
    QStringList lines;
    lines.reserve(count());
    for (const Line &line : m_rows)
        lines << lineText(line);
    return lines.join(QLatin1Char('\n'));
}

int ModLogModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : count();
}

QVariant ModLogModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() >= count())
        return {};
    const Line &line = m_rows[static_cast<size_t>(index.row())];
    switch (role) {
    case TimeRole:
        return QDateTime::fromMSecsSinceEpoch(line.entry.timestampMs)
            .toString(QStringLiteral("HH:mm:ss"));
    case ModIdRole:
        return line.entry.modId;
    case ModNameRole:
        return nameOf(line.entry.modId);
    case LevelRole:
        return levelNumber(line.entry.level);
    case LevelTextRole:
        return line.entry.level == ModLogLevel::Error ? tr("Error")
            : line.entry.level == ModLogLevel::Warn   ? tr("Warning")
                                                      : tr("Info");
    case TextRole:
        return line.entry.text;
    case LineRole:
    case Qt::AccessibleTextRole:
        return lineText(line);
    default:
        return {};
    }
}

QHash<int, QByteArray> ModLogModel::roleNames() const
{
    return {
        { TimeRole, "time" },   { ModIdRole, "modId" },         { ModNameRole, "modName" },
        { LevelRole, "level" }, { LevelTextRole, "levelText" }, { TextRole, "text" },
        { LineRole, "line" },
    };
}

} // namespace quarry::ui
