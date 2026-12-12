#include "theme_manager.h"

#include <QCoreApplication>
#include <QEvent>
#include <QFont>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QMetaEnum>
#include <QSettings>
#include <QStyleHints>
#include <QtGui/qaccessibilityhints.h>

#include <algorithm>
#include <cmath>

namespace quarry::ui {

namespace {

constexpr QLatin1StringView kKeyMode { "ui/themeMode" };
constexpr QLatin1StringView kKeyAnimations { "ui/animations" };
constexpr QLatin1StringView kKeyDensity { "ui/density" };
constexpr QLatin1StringView kKeyZoom { "ui/zoom" };

// Windows high-contrast mode recolors the palette; elsewhere HC uses the fixed tables.
#ifdef Q_OS_WIN
constexpr bool kHighContrastFromPalette = true;
#else
constexpr bool kHighContrastFromPalette = false;
#endif

template<class E> E enumFromSetting(const QSettings &s, QLatin1StringView key, E fallback)
{
    bool ok = false;
    const int v
        = QMetaEnum::fromType<E>().keyToValue(s.value(key).toString().toUtf8().constData(), &ok);
    return ok ? static_cast<E>(v) : fallback;
}

template<class E> void saveEnum(QLatin1StringView key, E value)
{
    QSettings().setValue(
        key, QString::fromLatin1(QMetaEnum::fromType<E>().valueToKey(static_cast<int>(value))));
}

} // namespace

ThemeManager::ThemeManager(QObject *parent)
    : QObject(parent)
{
    const QSettings s;
    m_mode = enumFromSetting(s, kKeyMode, Mode::System);
    m_animations = enumFromSetting(s, kKeyAnimations, Animations::System);
    m_density = enumFromSetting(s, kKeyDensity, Density::Compact);
    m_zoom = std::clamp(s.value(kKeyZoom, 1.0).toDouble(), kMinZoom, kMaxZoom);

    const qreal pt = QGuiApplication::font().pointSizeF();
    m_basePointSize = pt > 0 ? pt : 9.0;
    m_monoFamily = QFontDatabase::systemFont(QFontDatabase::FixedFont).family();

    refresh(); // nothing is connected yet, so no signal reaches anyone
    if (QGuiApplication::instance()) {
        const QStyleHints *hints = QGuiApplication::styleHints();
        connect(hints, &QStyleHints::colorSchemeChanged, this, &ThemeManager::refresh);
        const QAccessibilityHints *a11y = hints->accessibility();
        connect(a11y, &QAccessibilityHints::contrastPreferenceChanged, this,
                &ThemeManager::refresh);
        connect(a11y, &QAccessibilityHints::motionPreferenceChanged, this, &ThemeManager::refresh);
    }
}

ThemeManager::SystemState ThemeManager::systemState() const
{
    if (m_hasOverride)
        return m_override;
    if (!QGuiApplication::instance())
        return {};
    const QStyleHints *hints = QGuiApplication::styleHints();
    return { hints->colorScheme(), hints->accessibility()->contrastPreference(),
             hints->accessibility()->motionPreference() };
}

void ThemeManager::setSystemStateOverride(const SystemState &state)
{
    m_override = state;
    m_hasOverride = true;
    refresh();
}

void ThemeManager::clearSystemStateOverride()
{
    m_hasOverride = false;
    refresh();
}

void ThemeManager::refresh()
{
    const SystemState sys = systemState();
    const bool systemHc
        = m_mode == Mode::System && sys.contrast == Qt::ContrastPreference::HighContrast;
    const bool hc = m_mode == Mode::HighContrast || systemHc;
    const bool fromPalette
        = systemHc && kHighContrastFromPalette && QGuiApplication::instance() != nullptr;

    bool dark = false;
    TokenSet tokens;
    ThemeId id = ThemeId::Light;
    if (fromPalette) {
        tokens = tokensFromPalette(QGuiApplication::palette());
        dark = QColor::fromRgba(tokens[tokenIndex(Token::BgCanvas)]).lightness() < 128;
        id = dark ? ThemeId::HighContrastDark : ThemeId::HighContrastLight;
    } else {
        dark = m_mode == Mode::Dark
            || (m_mode != Mode::Light && sys.colorScheme == Qt::ColorScheme::Dark);
        id = hc ? (dark ? ThemeId::HighContrastDark : ThemeId::HighContrastLight)
                : (dark ? ThemeId::Dark : ThemeId::Light);
        tokens = fixedTokens(id);
    }
    watchPalette(fromPalette);
    // A mod's colors go over the normal theme, never over high contrast (that mode is there so
    // that nothing can make the text harder to read).
    if (!hc && !m_custom.isEmpty())
        composeCustom(m_custom, tokens, dark, id);

    const bool reduced = m_animations == Animations::Off
        || (m_animations == Animations::System
            && sys.motion == Qt::MotionPreference::ReducedMotion);

    const bool themeDiffers = tokens != m_tokens || dark != m_dark || hc != m_highContrast;
    m_themeId = id;
    m_tokens = tokens;
    m_dark = dark;
    m_highContrast = hc;
    if (themeDiffers)
        emit themeChanged();

    if (reduced != m_reducedMotion) {
        m_reducedMotion = reduced;
        emit motionChanged();
    }
}

void ThemeManager::watchPalette(bool on)
{
    QCoreApplication *app = QCoreApplication::instance();
    if (on == m_watchingPalette || app == nullptr)
        return;
    m_watchingPalette = on;
    // Installed only in OS high-contrast mode: an application-wide filter sees every event.
    if (on)
        app->installEventFilter(this);
    else
        app->removeEventFilter(this);
}

bool ThemeManager::eventFilter(QObject *watched, QEvent *event)
{
    if (event->type() == QEvent::ApplicationPaletteChange
        && watched == QCoreApplication::instance())
        refresh();
    return QObject::eventFilter(watched, event);
}

// The colors of a mod over the light or the dark theme, whichever its canvas colour calls for: the
// syntax colors, which a mod does not set, keep their guaranteed contrast on that canvas.
void ThemeManager::composeCustom(const QHash<int, QRgb> &custom, TokenSet &tokens, bool &dark,
                                 ThemeId &id)
{
    const auto canvas = custom.constFind(static_cast<int>(Token::BgCanvas));
    if (canvas != custom.constEnd()) {
        dark = QColor::fromRgba(canvas.value()).lightness() < 128;
        id = dark ? ThemeId::Dark : ThemeId::Light;
        tokens = fixedTokens(id);
    }
    for (auto it = custom.constBegin(); it != custom.constEnd(); ++it)
        tokens[static_cast<std::size_t>(it.key())] = it.value();
}

bool ThemeManager::setCustomTokens(const QHash<int, QRgb> &overrides, QString *error)
{
    const auto fail = [error](const QString &why) {
        if (error != nullptr)
            *error = why;
        return false;
    };
    if (overrides.isEmpty())
        return fail(tr("The theme sets no colors Quarry knows."));
    if (m_highContrast)
        return fail(tr("High contrast is on, and a mod theme would not keep it readable."));

    // What the app would show with these colors, checked before anything changes.
    const SystemState sys = systemState();
    const bool dark = m_mode == Mode::Dark
        || (m_mode != Mode::Light && sys.colorScheme == Qt::ColorScheme::Dark);
    TokenSet tokens = fixedTokens(dark ? ThemeId::Dark : ThemeId::Light);
    bool candidateDark = dark;
    ThemeId id = dark ? ThemeId::Dark : ThemeId::Light;
    composeCustom(overrides, tokens, candidateDark, id);

    const auto at = [&tokens](Token t) { return QColor::fromRgba(tokens[tokenIndex(t)]); };
    constexpr double kMinContrast = 4.5;
    if (contrastRatio(at(Token::FgDefault), at(Token::BgCanvas)) < kMinContrast)
        return fail(tr("The text color does not stand out enough from the background (4.5:1 "
                       "needed)."));
    if (contrastRatio(at(Token::FgOnAccent), at(Token::Accent)) < kMinContrast)
        return fail(tr("The text on the accent color does not stand out enough (4.5:1 needed)."));

    m_custom = overrides;
    refresh();
    return true;
}

void ThemeManager::clearCustomTokens()
{
    if (m_custom.isEmpty())
        return;
    m_custom.clear();
    refresh();
}

void ThemeManager::setMode(Mode mode)
{
    if (mode == m_mode)
        return;
    m_mode = mode;
    saveEnum(kKeyMode, mode);
    refresh();
    emit modeChanged();
}

void ThemeManager::setAnimations(Animations a)
{
    if (a == m_animations)
        return;
    m_animations = a;
    saveEnum(kKeyAnimations, a);
    refresh();
    emit animationsChanged();
}

void ThemeManager::setDensity(Density d)
{
    if (d == m_density)
        return;
    m_density = d;
    saveEnum(kKeyDensity, d);
    emit densityChanged();
    emit metricsChanged();
}

void ThemeManager::setZoom(qreal zoom)
{
    const qreal z = std::clamp(std::round(zoom * 100) / 100, kMinZoom, kMaxZoom);
    if (qFuzzyCompare(z, m_zoom))
        return;
    m_zoom = z;
    QSettings().setValue(kKeyZoom, z);
    emit zoomChanged();
    emit metricsChanged();
}

int ThemeManager::controlHeight() const
{
    const qreal base = m_density == Density::Compact ? 24 : 32;
    return std::max(kMinTarget, static_cast<int>(std::lround(base * m_zoom)));
}

int ThemeManager::spacing() const
{
    return static_cast<int>(std::lround((m_density == Density::Compact ? 4 : 6) * m_zoom));
}

int ThemeManager::radius() const
{
    return static_cast<int>(std::lround((m_density == Density::Compact ? 4 : 6) * m_zoom));
}

QColor ThemeManager::connectionColor(int i) const
{
    return (i >= 0 && i < kConnectionColorCount) ? color(connectionToken(i)) : QColor();
}

QString ThemeManager::connectionColorName(int i) const
{
    return (i >= 0 && i < kConnectionColorCount)
        ? QCoreApplication::translate("Theme", quarry::ui::connectionColorName(i))
        : QString();
}

double ThemeManager::contrastRatio(const QColor &a, const QColor &b)
{
    const auto luminance = [](const QColor &c) {
        const auto channel = [](double v) {
            return v <= 0.03928 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4);
        };
        return 0.2126 * channel(c.redF()) + 0.7152 * channel(c.greenF())
            + 0.0722 * channel(c.blueF());
    };
    const double la = luminance(a);
    const double lb = luminance(b);
    return (std::max(la, lb) + 0.05) / (std::min(la, lb) + 0.05);
}

QColor ThemeManager::onColor(const QColor &background) const
{
    constexpr double kMinRatio = 4.5;
    const auto better = [&](const QColor &x, const QColor &y) {
        return contrastRatio(x, background) >= contrastRatio(y, background) ? x : y;
    };
    const QColor token = better(fgDefault(), bgSurface());
    if (contrastRatio(token, background) >= kMinRatio)
        return token;
    return better(QColor(Qt::black), QColor(Qt::white)); // always >= 4.58 for any color
}

} // namespace quarry::ui
