#include "layout_document.h"

#include "toml_parser.h"

#include <QCoreApplication>
#include <QKeySequence>
#include <QStringList>

namespace quarry::ui {

namespace {

QString tr(const char *text)
{
    return QCoreApplication::translate("LayoutDocument", text);
}

constexpr int kMinPanel = 120;
constexpr int kMaxPanel = 2000;
constexpr double kMinZoom = 0.8; // as ThemeManager::kMinZoom
constexpr double kMaxZoom = 2.0;

// fromString() keeps the parts it does not know as Key_unknown instead of failing.
bool validSequence(const QString &text)
{
    const QKeySequence seq = QKeySequence::fromString(text, QKeySequence::PortableText);
    if (seq.isEmpty())
        return false;
    for (int i = 0; i < seq.count(); ++i)
        if (seq[i].key() == Qt::Key_unknown)
            return false;
    return true;
}

struct Reader
{
    QString error;

    bool failed() const { return !error.isEmpty(); }

    // The sub-table `name`, or an empty one; a value in its place is an error.
    QVariantMap section(const QVariantMap &root, const QString &name)
    {
        const QVariant v = root.value(name);
        if (v.isValid() && v.typeId() != QMetaType::QVariantMap)
            error = tr("\"%1\" must be a [table].").arg(name);
        return v.toMap();
    }

    // Unknown keys are errors: a typo would otherwise be silently ignored.
    void checkKeys(const QVariantMap &table, const QString &name, const QStringList &known)
    {
        for (auto it = table.begin(); it != table.end() && !failed(); ++it) {
            if (!known.contains(it.key()))
                error = tr("Unknown key \"%1\" in [%2]. Known keys: %3.")
                                .arg(it.key(), name, known.join(QLatin1String(", ")));
        }
    }

    void readBool(const QVariantMap &t, const QString &sec, const QString &key,
                  std::optional<bool> &out)
    {
        if (failed() || !t.contains(key))
            return;
        const QVariant v = t.value(key);
        if (v.typeId() != QMetaType::Bool) {
            error = tr("[%1] %2 must be true or false.").arg(sec, key);
            return;
        }
        out = v.toBool();
    }

    void readInt(const QVariantMap &t, const QString &sec, const QString &key, int min, int max,
                 std::optional<int> &out)
    {
        if (failed() || !t.contains(key))
            return;
        const QVariant v = t.value(key);
        if (v.typeId() != QMetaType::LongLong || v.toLongLong() < min || v.toLongLong() > max) {
            error = tr("[%1] %2 must be a whole number from %3 to %4.")
                            .arg(sec, key)
                            .arg(min)
                            .arg(max);
            return;
        }
        out = int(v.toLongLong());
    }

    void readChoice(const QVariantMap &t, const QString &sec, const QString &key,
                    const QStringList &choices, std::optional<QString> &out)
    {
        if (failed() || !t.contains(key))
            return;
        const QVariant v = t.value(key);
        if (v.typeId() != QMetaType::QString || !choices.contains(v.toString())) {
            error = tr("[%1] %2 must be one of: %3.")
                            .arg(sec, key, choices.join(QLatin1String(", ")));
            return;
        }
        out = v.toString();
    }
};

} // namespace

QVariantMap LayoutDocument::toMap() const
{
    QVariantMap m;
    const auto put = [&m](const char *key, const auto &opt) {
        if (opt)
            m.insert(QLatin1String(key), QVariant::fromValue(*opt));
    };
    put("sidebarVisible", sidebarVisible);
    put("sidebarWidth", sidebarWidth);
    put("resultsVisible", resultsVisible);
    put("resultsHeight", resultsHeight);
    put("aiChatWidth", aiChatWidth);
    put("recordWidth", recordWidth);
    put("showTabCloseButtons", showTabCloseButtons);
    put("themeMode", themeMode);
    put("density", density);
    put("animations", animations);
    put("zoom", zoom);
    return m;
}

QString defaultLayoutText()
{
    return QStringLiteral(
            "# Quarry layout. Save this file and the change applies at once; if it has an\n"
            "# error, the last valid layout stays and the error is shown. See docs/LAYOUTS.md.\n"
            "version = 1\n"
            "\n"
            "[sidebar]\n"
            "visible = true\n"
            "# width = 320          # pixels, 120 to 2000\n"
            "\n"
            "[results]\n"
            "visible = false\n"
            "# height = 256         # pixels, 120 to 2000\n"
            "\n"
            "[panels]\n"
            "# ai_chat_width = 380  # the AI chat panel\n"
            "# record_width = 320   # the record panel of a data tab\n"
            "\n"
            "[tabs]\n"
            "show_close_buttons = true\n"
            "\n"
            "[theme]\n"
            "# mode = \"system\"      # system, light, dark or high-contrast\n"
            "# density = \"compact\"  # compact or comfortable\n"
            "# animations = \"system\" # system, on or off\n"
            "# zoom = 1.0           # 0.8 to 2.0\n"
            "\n"
            "[shortcuts]\n"
            "# \"command.id\" = \"Ctrl+K\"   # \"\" removes the shortcut of that command\n"
            "# \"editor.runStatement\" = \"Ctrl+Return\"\n");
}

LayoutParseResult parseLayout(const QString &text)
{
    LayoutParseResult out;
    const TomlResult toml = parseToml(text);
    if (!toml.ok()) {
        out.error = toml.error;
        out.errorLine = toml.errorLine;
        return out;
    }

    Reader r;
    const QVariantMap &root = toml.table;
    LayoutDocument &d = out.document;

    r.checkKeys(root, QStringLiteral("(top level)"),
                { QStringLiteral("version"), QStringLiteral("sidebar"), QStringLiteral("results"),
                  QStringLiteral("panels"), QStringLiteral("tabs"), QStringLiteral("theme"),
                  QStringLiteral("shortcuts") });
    if (!r.failed() && root.contains(QStringLiteral("version"))
        && root.value(QStringLiteral("version")) != QVariant(qlonglong(1)))
        r.error = tr("Unsupported layout version. This Quarry reads version 1.");

    const QString sidebar = QStringLiteral("sidebar");
    const QVariantMap sb = r.section(root, sidebar);
    r.checkKeys(sb, sidebar, { QStringLiteral("visible"), QStringLiteral("width") });
    r.readBool(sb, sidebar, QStringLiteral("visible"), d.sidebarVisible);
    r.readInt(sb, sidebar, QStringLiteral("width"), kMinPanel, kMaxPanel, d.sidebarWidth);

    const QString results = QStringLiteral("results");
    const QVariantMap rs = r.section(root, results);
    r.checkKeys(rs, results, { QStringLiteral("visible"), QStringLiteral("height") });
    r.readBool(rs, results, QStringLiteral("visible"), d.resultsVisible);
    r.readInt(rs, results, QStringLiteral("height"), kMinPanel, kMaxPanel, d.resultsHeight);

    const QString panels = QStringLiteral("panels");
    const QVariantMap pn = r.section(root, panels);
    r.checkKeys(pn, panels, { QStringLiteral("ai_chat_width"), QStringLiteral("record_width") });
    r.readInt(pn, panels, QStringLiteral("ai_chat_width"), kMinPanel, kMaxPanel, d.aiChatWidth);
    r.readInt(pn, panels, QStringLiteral("record_width"), kMinPanel, kMaxPanel, d.recordWidth);

    const QString tabs = QStringLiteral("tabs");
    const QVariantMap tb = r.section(root, tabs);
    r.checkKeys(tb, tabs, { QStringLiteral("show_close_buttons") });
    r.readBool(tb, tabs, QStringLiteral("show_close_buttons"), d.showTabCloseButtons);

    const QString theme = QStringLiteral("theme");
    const QVariantMap th = r.section(root, theme);
    r.checkKeys(th, theme,
                { QStringLiteral("mode"), QStringLiteral("density"), QStringLiteral("animations"),
                  QStringLiteral("zoom") });
    r.readChoice(th, theme, QStringLiteral("mode"),
                 { QStringLiteral("system"), QStringLiteral("light"), QStringLiteral("dark"),
                   QStringLiteral("high-contrast") },
                 d.themeMode);
    r.readChoice(th, theme, QStringLiteral("density"),
                 { QStringLiteral("compact"), QStringLiteral("comfortable") }, d.density);
    r.readChoice(th, theme, QStringLiteral("animations"),
                 { QStringLiteral("system"), QStringLiteral("on"), QStringLiteral("off") },
                 d.animations);
    if (!r.failed() && th.contains(QStringLiteral("zoom"))) {
        const QVariant z = th.value(QStringLiteral("zoom"));
        const bool numeric = z.typeId() == QMetaType::Double || z.typeId() == QMetaType::LongLong;
        if (!numeric || z.toDouble() < kMinZoom || z.toDouble() > kMaxZoom)
            r.error = tr("[theme] zoom must be a number from 0.8 to 2.0.");
        else
            d.zoom = z.toDouble();
    }

    const QVariantMap sc = r.section(root, QStringLiteral("shortcuts"));
    for (auto it = sc.begin(); it != sc.end() && !r.failed(); ++it) {
        if (it.value().typeId() != QMetaType::QString) {
            r.error = tr("[shortcuts] \"%1\" must be text such as \"Ctrl+K\".").arg(it.key());
            break;
        }
        const QString seq = it.value().toString();
        if (!seq.isEmpty() && !validSequence(seq)) {
            r.error = tr("[shortcuts] \"%1\": \"%2\" is not a valid key combination.")
                              .arg(it.key(), seq);
            break;
        }
        d.shortcuts.insert(it.key(), seq);
    }

    if (r.failed()) {
        out.error = r.error;
        out.document = {};
    }
    return out;
}

} // namespace quarry::ui
