// The data a mod may read (schema, results) and the themes it may offer: the parts of ModController
// that touch the models of the window.
#include "mod_controller.h"

#include <quarry/metadata_cache.h>
#include <quarry/object_path.h>
#include <quarry/value_type.h>

#include <QColor>

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace quarry::ui {

namespace {

// Largest whole number a JavaScript number holds exactly.
constexpr qint64 kMaxSafeInteger = 9'007'199'254'740'991;

// "INTEGER NOT NULL PK" (every provider writes the type, then NOT NULL, then PK).
struct ColumnDetail
{
    QString type;
    bool primaryKey = false;
    bool nullable = true;
};

ColumnDetail parseDetail(QString detail)
{
    ColumnDetail out;
    detail = detail.trimmed();
    if (detail == QLatin1String("PK") || detail.endsWith(QLatin1String(" PK"))) {
        out.primaryKey = true;
        detail.chop(2);
        detail = detail.trimmed();
    }
    if (detail == QLatin1String("NOT NULL") || detail.endsWith(QLatin1String(" NOT NULL"))) {
        out.nullable = false;
        detail.chop(8);
        detail = detail.trimmed();
    }
    out.type = detail;
    return out;
}

QVariant nullValue()
{
    // Not fromValue(nullptr): that instantiation trips MSVC's C4702 in release (-WX in the CI).
    return QVariant(QMetaType::fromType<std::nullptr_t>());
}

} // namespace

QVariant ModController::schemaSnapshot() const
{
    QVariantList tables;
    // shortcut: only what the app has loaded already (the autocompletion cache of the current tab's
    // connection, and the columns of the tables it has read); a mod never makes the app read the
    // database. Load the rest in the background when mods need complete schemas.
    if (m_tabs && m_completion) {
        const QString connectionId = m_tabs->connectionIdOf(m_tabs->currentIndex());
        const quarry::MetadataCache *cache
            = connectionId.isEmpty() ? nullptr : m_completion->cache(connectionId);
        if (cache != nullptr && cache->state() == quarry::MetadataCache::State::Ready) {
            for (const quarry::CachedObject &relation : cache->relations()) {
                QVariantList columns;
                if (const auto *loaded = cache->columns(relation.path)) {
                    for (const quarry::CachedObject &column : *loaded) {
                        const ColumnDetail detail = parseDetail(column.detail);
                        columns.append(QVariantMap {
                            { QStringLiteral("name"), column.name },
                            { QStringLiteral("type"), detail.type },
                            { QStringLiteral("primaryKey"), detail.primaryKey },
                            { QStringLiteral("nullable"), detail.nullable },
                        });
                    }
                }
                const QStringList &parts = relation.path.parts;
                tables.append(QVariantMap {
                    { QStringLiteral("schema"),
                      parts.size() >= 2 ? parts.at(parts.size() - 2) : QString() },
                    { QStringLiteral("name"), relation.name },
                    { QStringLiteral("kind"),
                      relation.path.kind == quarry::ObjectKind::Table ? QStringLiteral("table")
                                                                      : QStringLiteral("view") },
                    { QStringLiteral("columns"), columns },
                });
            }
        }
    }
    return QVariantMap { { QStringLiteral("tables"), tables } };
}

QVariant ModController::resultsSnapshot() const
{
    if (!m_queries || m_queries->current() == nullptr)
        return nullValue();
    const ResultTableModel *model = m_queries->current()->results();
    const int columnCount = model->columns();
    if (columnCount == 0)
        return nullValue();

    QStringList names;
    for (int c = 0; c < columnCount; ++c)
        names << model->columnName(c);

    const int rowCount = std::min(model->rows(), kMaxResultRows);
    QVariantList rows;
    rows.reserve(rowCount);
    for (int r = 0; r < rowCount; ++r) {
        QVariantList row;
        row.reserve(columnCount);
        for (int c = 0; c < columnCount; ++c) {
            using quarry::ValueType;
            switch (model->valueTypeAt(r, c)) {
            case ValueType::Null:
                row.append(nullValue());
                break;
            case ValueType::Bool: {
                const QString text = model->textAt(r, c, 16, nullptr).toLower();
                row.append(text == QLatin1String("true") || text == QLatin1String("t")
                           || text == QLatin1String("1"));
                break;
            }
            case ValueType::Int64: {
                bool ok = false;
                const qint64 value = model->textAt(r, c, 64, nullptr).toLongLong(&ok);
                if (ok && value >= -kMaxSafeInteger && value <= kMaxSafeInteger)
                    row.append(value);
                else
                    row.append(model->textAt(r, c, 64, nullptr)); // JavaScript would round it
                break;
            }
            case ValueType::Double: {
                bool ok = false;
                const double value = model->textAt(r, c, 64, nullptr).toDouble(&ok);
                if (ok && std::isfinite(value))
                    row.append(value);
                else
                    row.append(model->textAt(r, c, 64, nullptr));
                break;
            }
            case ValueType::Bytes: {
                qint64 total = 0;
                model->bytesAt(r, c, 0, &total);
                row.append(tr("<%1 bytes>").arg(total));
                break;
            }
            default: {
                bool cut = false;
                QString text = model->textAt(r, c, kMaxCellChars, &cut);
                if (cut)
                    text += QChar(0x2026);
                row.append(text);
                break;
            }
            }
        }
        rows.append(QVariant(row));
    }
    return QVariantMap {
        { QStringLiteral("columns"), names },
        { QStringLiteral("rows"), rows },
        { QStringLiteral("truncated"),
          model->rows() > kMaxResultRows || model->moreAvailable() || model->truncated() },
    };
}

// ---- themes ------------------------------------------------------------------------------------

namespace {

// The names a mod may use for a color (case does not matter): the ones of Theme, and a few plain
// ones for the examples in docs/MODS.md. Others are ignored.
std::optional<Token> tokenForModName(const QString &name)
{
    static const QHash<QString, Token> kNames {
        { QStringLiteral("bgcanvas"), Token::BgCanvas },
        { QStringLiteral("background"), Token::BgCanvas },
        { QStringLiteral("bgsurface"), Token::BgSurface },
        { QStringLiteral("surface"), Token::BgSurface },
        { QStringLiteral("bgraised"), Token::BgRaised },
        { QStringLiteral("bghover"), Token::BgHover },
        { QStringLiteral("bgpressed"), Token::BgPressed },
        { QStringLiteral("fgdefault"), Token::FgDefault },
        { QStringLiteral("text"), Token::FgDefault },
        { QStringLiteral("fgmuted"), Token::FgMuted },
        { QStringLiteral("fgdisabled"), Token::FgDisabled },
        { QStringLiteral("fgonaccent"), Token::FgOnAccent },
        { QStringLiteral("borderdefault"), Token::BorderDefault },
        { QStringLiteral("borderstrong"), Token::BorderStrong },
        { QStringLiteral("focusring"), Token::FocusRing },
        { QStringLiteral("accent"), Token::Accent },
        { QStringLiteral("accenthover"), Token::AccentHover },
        { QStringLiteral("danger"), Token::Danger },
        { QStringLiteral("warning"), Token::Warning },
        { QStringLiteral("success"), Token::Success },
        { QStringLiteral("info"), Token::Info },
        { QStringLiteral("selectionbg"), Token::SelectionBg },
        { QStringLiteral("selectionfg"), Token::SelectionFg },
        { QStringLiteral("gridnull"), Token::GridNull },
        { QStringLiteral("connproduction"), Token::ConnProduction },
    };
    const auto it = kNames.constFind(name.toLower());
    return it == kNames.constEnd() ? std::nullopt : std::optional<Token>(it.value());
}

} // namespace

void ModController::applyTheme(const QString &modId, const QString &themeId)
{
    if (!m_theme)
        return;
    const auto themes = m_host->themes();
    const auto theme = std::ranges::find_if(
        themes, [&](const auto &t) { return t.modId == modId && t.id == themeId; });
    if (theme == themes.end())
        return;

    QHash<int, QRgb> overrides;
    for (auto it = theme->tokens.cbegin(); it != theme->tokens.cend(); ++it) {
        const auto token = tokenForModName(it.key());
        const QColor color(it.value().toString());
        if (token && color.isValid())
            overrides.insert(static_cast<int>(*token), color.rgba());
    }
    QString error;
    if (!m_theme->setCustomTokens(overrides, &error)) {
        const QString text = tr("Theme %1 was not applied: %2").arg(theme->name, error);
        setNotice(text);
        say(text, true);
        return;
    }
    m_themeKey = modId + QLatin1Char('/') + themeId;
    say(tr("Theme %1 applied").arg(theme->name));
}

void ModController::restoreDefaultTheme()
{
    if (m_theme)
        m_theme->clearCustomTokens();
    m_themeKey.clear();
    say(tr("Default theme restored"));
}

} // namespace quarry::ui
