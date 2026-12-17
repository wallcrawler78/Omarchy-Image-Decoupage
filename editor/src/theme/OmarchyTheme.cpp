#include "theme/OmarchyTheme.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMap>
#include <QRegularExpression>
#include <QtGlobal>

namespace {

QColor blendColors(const QColor& a, const QColor& b, qreal t)
{
    const qreal clamped = qBound<qreal>(0.0, t, 1.0);
    const int r = qRound(a.red() * (1.0 - clamped) + b.red() * clamped);
    const int g = qRound(a.green() * (1.0 - clamped) + b.green() * clamped);
    const int bl = qRound(a.blue() * (1.0 - clamped) + b.blue() * clamped);
    return QColor(r, g, bl);
}

int colorDistanceSq(const QColor& a, const QColor& b)
{
    const int dr = a.red() - b.red();
    const int dg = a.green() - b.green();
    const int db = a.blue() - b.blue();
    return dr * dr + dg * dg + db * db;
}

QColor parseHexColor(const QString& text)
{
    static const QRegularExpression re6(QStringLiteral("^#([0-9A-Fa-f]{6})$"));
    static const QRegularExpression re8(QStringLiteral("^#([0-9A-Fa-f]{8})$"));

    if (re6.match(text).hasMatch()) {
        return QColor(text);
    }
    const QRegularExpressionMatch m8 = re8.match(text);
    if (m8.hasMatch()) {
        bool ok = false;
        const quint32 rgba = m8.captured(1).toUInt(&ok, 16);
        if (ok) {
            return QColor(static_cast<int>((rgba >> 24) & 0xff),
                          static_cast<int>((rgba >> 16) & 0xff),
                          static_cast<int>((rgba >> 8) & 0xff),
                          static_cast<int>(rgba & 0xff));
        }
    }
    return {};
}

bool parseTomlLines(const QString& tomlText, QMap<QString, QString>& outKv)
{
    static const QRegularExpression keyRe(QStringLiteral("^[A-Za-z0-9_.-]+$"));
    const QStringList lines = tomlText.split(QLatin1Char('\n'));

    for (const QString& rawLine : lines) {
        const QString line = rawLine.trimmed();
        if (line.isEmpty() || line.startsWith(QLatin1Char('#'))) {
            continue;
        }
        if (line.startsWith(QLatin1Char('['))) {
            if (!line.endsWith(QLatin1Char(']'))) {
                return false;
            }
            continue;
        }

        const int eqPos = line.indexOf(QLatin1Char('='));
        if (eqPos <= 0) {
            return false;
        }

        const QString key = line.left(eqPos).trimmed();
        if (!keyRe.match(key).hasMatch()) {
            return false;
        }

        const QString rhs = line.mid(eqPos + 1).trimmed();
        if (rhs.isEmpty()) {
            return false;
        }

        if (rhs.startsWith(QLatin1Char('"')) || rhs.startsWith(QLatin1Char('\''))) {
            const QChar quote = rhs.at(0);
            int endIdx = -1;
            QString parsed;
            for (int i = 1; i < rhs.size(); ++i) {
                const QChar ch = rhs.at(i);
                if (quote == QLatin1Char('"') && ch == QLatin1Char('\\') && i + 1 < rhs.size()) {
                    parsed.append(rhs.at(++i));
                    continue;
                }
                if (ch == quote) {
                    endIdx = i;
                    break;
                }
                parsed.append(ch);
            }
            if (endIdx < 0) {
                return false;
            }
            const QString trailing = rhs.mid(endIdx + 1).trimmed();
            if (!trailing.isEmpty() && !trailing.startsWith(QLatin1Char('#'))) {
                return false;
            }
            outKv.insert(key, parsed);
        } else {
            const int hashPos = rhs.indexOf(QLatin1Char('#'));
            const QString bare = (hashPos >= 0 ? rhs.left(hashPos) : rhs).trimmed();
            if (bare.isEmpty() || bare.contains(QLatin1Char(' '))
                || bare.contains(QLatin1Char('"')) || bare.contains(QLatin1Char('\''))) {
                return false;
            }
            outKv.insert(key, bare);
        }
    }

    return true;
}

void deriveSemanticSurfaces(ThemePalette& pal,
                            const QColor& lighterBg,
                            const QColor& darkBg,
                            const QColor& mutedColor,
                            const QColor& darkFg)
{
    if (!pal.isLight) {
        if (lighterBg.isValid() && colorDistanceSq(lighterBg, pal.background) >= 100
            && lighterBg.lightnessF() > pal.background.lightnessF()) {
            pal.surface = lighterBg;
        } else {
            pal.surface = blendColors(pal.background, pal.foreground, 0.065);
        }
        if (colorDistanceSq(pal.surface, pal.background) < 100) {
            pal.surface = blendColors(pal.background, QColor(Qt::white), 0.08);
        }

        pal.surfaceElevated = blendColors(pal.surface, pal.foreground, 0.065);
        if (colorDistanceSq(pal.surfaceElevated, pal.surface) < 64) {
            pal.surfaceElevated = blendColors(pal.surface, QColor(Qt::white), 0.08);
        }

        if (mutedColor.isValid() && colorDistanceSq(mutedColor, pal.surface) >= 144
            && colorDistanceSq(mutedColor, pal.background) >= 144) {
            pal.border = mutedColor;
        } else {
            pal.border = blendColors(pal.background, pal.foreground, 0.19);
        }
        if (colorDistanceSq(pal.border, pal.surface) < 144) {
            pal.border = blendColors(pal.surface, pal.foreground, 0.20);
        }

        if (darkFg.isValid() && colorDistanceSq(darkFg, pal.surface) >= 1600) {
            pal.foregroundMuted = darkFg;
        } else {
            pal.foregroundMuted = blendColors(pal.background, pal.foreground, 0.62);
        }
    } else {
        if (darkBg.isValid() && colorDistanceSq(darkBg, pal.background) >= 64) {
            pal.surface = darkBg;
        } else {
            pal.surface = blendColors(pal.background, pal.foreground, 0.045);
        }
        if (colorDistanceSq(pal.surface, pal.background) < 64) {
            pal.surface = blendColors(pal.background, pal.foreground, 0.065);
        }

        if (pal.background.lightnessF() < 0.96) {
            pal.surfaceElevated = blendColors(pal.background, QColor(Qt::white), 0.72);
        } else {
            pal.surfaceElevated = blendColors(pal.surface, pal.foreground, 0.055);
        }
        if (colorDistanceSq(pal.surfaceElevated, pal.surface) < 64
            || colorDistanceSq(pal.surfaceElevated, pal.background) < 36) {
            pal.surfaceElevated = blendColors(pal.surface, pal.foreground, 0.08);
        }

        pal.border = blendColors(pal.background, pal.foreground, 0.17);
        if (colorDistanceSq(pal.border, pal.surface) < 144
            || colorDistanceSq(pal.border, pal.background) < 144) {
            pal.border = blendColors(pal.surface, pal.foreground, 0.20);
        }

        if (darkFg.isValid() && colorDistanceSq(darkFg, pal.surface) >= 1600) {
            pal.foregroundMuted = darkFg;
        } else {
            pal.foregroundMuted = blendColors(pal.background, pal.foreground, 0.60);
        }
    }

    pal.accentSoft = blendColors(pal.background, pal.accent, 0.22);
}

QString rgbaString(const QColor& c, int alphaOverride = -1)
{
    const int alpha = (alphaOverride >= 0) ? qBound(0, alphaOverride, 255) : c.alpha();
    return QStringLiteral("rgba(%1, %2, %3, %4)")
        .arg(c.red())
        .arg(c.green())
        .arg(c.blue())
        .arg(alpha);
}

} // namespace

OmarchyTheme::OmarchyTheme(QObject* parent)
    : QObject(parent)
    , m_palette(tokyoNightFallback())
{
    m_reloadTimer.setSingleShot(true);
    m_reloadTimer.setInterval(50);

    connect(&m_watcher, &QFileSystemWatcher::directoryChanged, this, [this]() {
        m_reloadTimer.start();
    });
    connect(&m_watcher, &QFileSystemWatcher::fileChanged, this, [this]() {
        m_reloadTimer.start();
    });
    connect(&m_reloadTimer, &QTimer::timeout, this, [this]() {
        if (!m_watchedThemeDir.isEmpty()) {
            loadFromDirectory(m_watchedThemeDir);
            refreshWatchPaths();
        }
    });
}

ThemePalette OmarchyTheme::tokyoNightFallback()
{
    ThemePalette pal;
    pal.name = QStringLiteral("Tokyo Night");
    pal.isLight = false;
    pal.background = QColor(QStringLiteral("#1a1b26"));
    pal.foreground = QColor(QStringLiteral("#c0caf5"));
    pal.accent = QColor(QStringLiteral("#7aa2f7"));
    pal.selection = QColor(QStringLiteral("#292e42"));
    pal.danger = QColor(QStringLiteral("#f7768e"));
    pal.warning = QColor(QStringLiteral("#e0af68"));
    pal.success = QColor(QStringLiteral("#9ece6a"));

    const char* ansiHex[16] = {
        "#15161e", "#f7768e", "#9ece6a", "#e0af68",
        "#7aa2f7", "#bb9af7", "#7dcfff", "#a9b1d6",
        "#414868", "#ff7a93", "#b9f27c", "#ff9e64",
        "#7da6ff", "#bb9af7", "#0db9d7", "#c0caf5"
    };
    for (int i = 0; i < 16; ++i) {
        pal.ansi[i] = QColor(QLatin1String(ansiHex[i]));
    }

    deriveSemanticSurfaces(pal,
                           QColor(QStringLiteral("#24283b")),
                           QColor(QStringLiteral("#13141c")),
                           QColor(QStringLiteral("#414868")),
                           QColor(QStringLiteral("#565f89")));
    return pal;
}

bool OmarchyTheme::tryParseColorsToml(const QString& tomlText,
                                      bool isLight,
                                      const QString& themeName,
                                      ThemePalette& outPalette)
{
    if (tomlText.trimmed().isEmpty()) {
        return false;
    }

    QMap<QString, QString> kv;
    if (!parseTomlLines(tomlText, kv)) {
        return false;
    }

    auto readColor = [&](const QString& key, bool* ok = nullptr) -> QColor {
        if (!kv.contains(key)) {
            if (ok) {
                *ok = true;
            }
            return {};
        }
        const QColor c = parseHexColor(kv.value(key));
        if (ok) {
            *ok = c.isValid();
        }
        return c;
    };

    for (auto it = kv.cbegin(); it != kv.cend(); ++it) {
        if (it.value().startsWith(QLatin1Char('#')) && !parseHexColor(it.value()).isValid()) {
            return false;
        }
    }

    bool bgOk = false;
    bool fgOk = false;
    const QColor bg = readColor(QStringLiteral("background"), &bgOk);
    const QColor fg = readColor(QStringLiteral("foreground"), &fgOk);
    if (!bgOk || !fgOk || !bg.isValid() || !fg.isValid()) {
        return false;
    }

    const QString modeVal = kv.value(QStringLiteral("mode")).toLower();
    const bool effectiveLight = isLight || (modeVal == QStringLiteral("light"));

    ThemePalette pal = tokyoNightFallback();
    pal.name = themeName.isEmpty() ? QStringLiteral("Omarchy") : themeName;
    pal.isLight = effectiveLight;
    pal.background = bg;
    pal.foreground = fg;

    auto applyNamedAnsi = [&](const QString& key, int index) {
        const QColor c = readColor(key);
        if (c.isValid()) {
            pal.ansi[index] = c;
        }
    };

    applyNamedAnsi(QStringLiteral("dark_background"), 0);
    applyNamedAnsi(QStringLiteral("red"), 1);
    applyNamedAnsi(QStringLiteral("green"), 2);
    applyNamedAnsi(QStringLiteral("yellow"), 3);
    applyNamedAnsi(QStringLiteral("blue"), 4);
    applyNamedAnsi(QStringLiteral("magenta"), 5);
    applyNamedAnsi(QStringLiteral("cyan"), 6);
    pal.ansi[7] = fg;
    applyNamedAnsi(QStringLiteral("dark_foreground"), 8);
    applyNamedAnsi(QStringLiteral("muted"), 8);
    applyNamedAnsi(QStringLiteral("bright_red"), 9);
    applyNamedAnsi(QStringLiteral("bright_green"), 10);
    applyNamedAnsi(QStringLiteral("bright_yellow"), 11);
    applyNamedAnsi(QStringLiteral("bright_blue"), 12);
    applyNamedAnsi(QStringLiteral("bright_magenta"), 13);
    applyNamedAnsi(QStringLiteral("bright_cyan"), 14);
    applyNamedAnsi(QStringLiteral("bright_foreground"), 15);

    for (int i = 0; i < 16; ++i) {
        const QString key = QStringLiteral("color%1").arg(i);
        const QColor c = readColor(key);
        if (c.isValid()) {
            pal.ansi[i] = c;
        }
    }

    const QColor parsedAccent = readColor(QStringLiteral("accent"));
    if (parsedAccent.isValid()) {
        pal.accent = parsedAccent;
    } else if (pal.ansi[4].isValid()) {
        pal.accent = pal.ansi[4];
    }

    const QColor selBg = readColor(QStringLiteral("selection_background"));
    const QColor sel = readColor(QStringLiteral("selection"));
    if (selBg.isValid()) {
        pal.selection = selBg;
    } else if (sel.isValid()) {
        pal.selection = sel;
    } else {
        pal.selection = blendColors(pal.background, pal.accent, 0.28);
    }

    const QColor red = readColor(QStringLiteral("red"));
    pal.danger = red.isValid() ? red : pal.ansi[1];

    const QColor yellow = readColor(QStringLiteral("yellow"));
    pal.warning = yellow.isValid() ? yellow : pal.ansi[3];

    const QColor green = readColor(QStringLiteral("green"));
    pal.success = green.isValid() ? green : pal.ansi[2];

    deriveSemanticSurfaces(pal,
                           readColor(QStringLiteral("lighter_background")),
                           readColor(QStringLiteral("dark_background")),
                           readColor(QStringLiteral("muted")),
                           readColor(QStringLiteral("dark_foreground")));

    outPalette = pal;
    return true;
}

ThemePalette OmarchyTheme::parseColorsToml(const QString& tomlText,
                                           bool isLight,
                                           const QString& themeName)
{
    ThemePalette parsed;
    if (tryParseColorsToml(tomlText, isLight, themeName, parsed)) {
        return parsed;
    }
    return tokyoNightFallback();
}

bool OmarchyTheme::loadFromDirectory(const QString& themeDir)
{
    auto resetToFallback = [this]() {
        const ThemePalette fallback = tokyoNightFallback();
        const bool changed = (m_palette != fallback);
        m_palette = fallback;
        if (changed) {
            emit themeChanged(m_palette);
        }
        return false;
    };

    const QDir dir(themeDir);
    if (!dir.exists()) {
        return resetToFallback();
    }

    QFile colorsFile(dir.filePath(QStringLiteral("colors.toml")));
    if (!colorsFile.exists() || !colorsFile.open(QIODevice::ReadOnly | QIODevice::Text)) {
        return resetToFallback();
    }

    const QString tomlText = QString::fromUtf8(colorsFile.readAll());
    const bool hasLightMarker = QFileInfo::exists(dir.filePath(QStringLiteral("light.mode")));

    const QFileInfo dirInfo(themeDir);
    QString resolvedName = QFileInfo(dirInfo.canonicalFilePath()).fileName();
    if (resolvedName.isEmpty() || resolvedName == QStringLiteral("theme")) {
        resolvedName = dir.dirName();
    }

    ThemePalette parsed;
    if (!tryParseColorsToml(tomlText, hasLightMarker, resolvedName, parsed)) {
        return resetToFallback();
    }

    const bool changed = (m_palette != parsed);
    m_palette = parsed;
    if (changed) {
        emit themeChanged(m_palette);
    }
    return true;
}

void OmarchyTheme::watchCurrentTheme()
{
    m_watchedCurrentDir = QDir::homePath() + QStringLiteral("/.config/omarchy/current");
    m_watchedThemeDir = m_watchedCurrentDir + QStringLiteral("/theme");
    loadFromDirectory(m_watchedThemeDir);
    refreshWatchPaths();
}

void OmarchyTheme::refreshWatchPaths()
{
    if (!m_watcher.directories().isEmpty()) {
        m_watcher.removePaths(m_watcher.directories());
    }
    if (!m_watcher.files().isEmpty()) {
        m_watcher.removePaths(m_watcher.files());
    }

    if (!m_watchedCurrentDir.isEmpty() && QDir(m_watchedCurrentDir).exists()) {
        m_watcher.addPath(m_watchedCurrentDir);
    }
    if (!m_watchedThemeDir.isEmpty() && QDir(m_watchedThemeDir).exists()) {
        m_watcher.addPath(m_watchedThemeDir);
        const QString colorsPath = m_watchedThemeDir + QStringLiteral("/colors.toml");
        if (QFileInfo::exists(colorsPath)) {
            m_watcher.addPath(colorsPath);
        }
        const QString lightPath = m_watchedThemeDir + QStringLiteral("/light.mode");
        if (QFileInfo::exists(lightPath)) {
            m_watcher.addPath(lightPath);
        }
    }
}

const ThemePalette& OmarchyTheme::palette() const
{
    return m_palette;
}

QString OmarchyTheme::buildStyleSheet(double chromeOpacity, const QColor& accentOverride) const
{
    const qreal opacity = qBound<qreal>(0.15, chromeOpacity, 1.0);
    const int chromeAlpha = qRound(opacity * 255.0);
    const int panelAlpha = qBound(40, qRound(opacity * 245.0), 255);

    const QColor accent = accentOverride.isValid() ? accentOverride : m_palette.accent;
    const QColor accentSoft = blendColors(m_palette.background, accent, 0.22);
    const QColor accentText = accent.lightnessF() > 0.62 ? QColor(QStringLiteral("#11131b"))
                                                         : QColor(QStringLiteral("#ffffff"));

    return QStringLiteral(R"(
QMainWindow, QDialog {
    background-color: %1;
    color: %2;
}
QWidget {
    color: %2;
    font-size: 12px;
}
QFrame[toolbarSection="true"], QToolBar, QStatusBar {
    background-color: %3;
    border: 1px solid %4;
    border-radius: 8px;
}
QFrame[card="true"], QDockWidget::title {
    background-color: %5;
    border: 1px solid %4;
    border-radius: 8px;
}
QPushButton, QToolButton {
    background-color: %5;
    color: %2;
    border: 1px solid %4;
    border-radius: 6px;
    padding: 4px 8px;
}
QPushButton:hover, QToolButton:hover {
    background-color: %6;
    border-color: %7;
}
QPushButton:checked, QToolButton:checked {
    background-color: %8;
    color: %7;
    border: 1px solid %7;
}
QPushButton[primary="true"] {
    background-color: %7;
    color: %9;
    border: 1px solid %7;
    font-weight: 600;
}
QLineEdit, QComboBox, QSpinBox, QTableWidget {
    background-color: %10;
    color: %2;
    border: 1px solid %4;
    border-radius: 6px;
    padding: 4px 6px;
    selection-background-color: %11;
}
QHeaderView::section {
    background-color: %5;
    color: %12;
    border: none;
    border-bottom: 1px solid %4;
    padding: 5px 8px;
}
QTabWidget::pane {
    background-color: %10;
    border: 1px solid %4;
    border-radius: 8px;
}
QTabBar::tab {
    background-color: %5;
    color: %12;
    border: 1px solid %4;
    border-bottom: none;
    border-top-left-radius: 6px;
    border-top-right-radius: 6px;
    padding: 6px 12px;
    margin-right: 3px;
}
QTabBar::tab:selected {
    background-color: %8;
    color: %7;
    border-color: %7;
}
QMenu {
    background-color: %6;
    color: %2;
    border: 1px solid %4;
    border-radius: 6px;
    padding: 4px;
}
QToolTip {
    background-color: %6;
    color: %2;
    border: 1px solid %7;
    border-radius: 7px;
    padding: 7px 10px;
}
QMenu::item:selected {
    background-color: %8;
    color: %7;
}
QScrollArea, QScrollArea > QWidget, QScrollArea > QWidget > QWidget, QAbstractScrollArea::corner {
    background: transparent;
    border: none;
}
QScrollBar:vertical, QScrollBar:horizontal {
    background: transparent;
    width: 8px;
    height: 8px;
}
QScrollBar::handle:vertical, QScrollBar::handle:horizontal {
    background: %4;
    border-radius: 4px;
    min-height: 24px;
    min-width: 24px;
}
)")
        .arg(rgbaString(m_palette.background, chromeAlpha),
             m_palette.foreground.name(QColor::HexRgb),
             rgbaString(m_palette.surface, panelAlpha),
             m_palette.border.name(QColor::HexRgb),
             rgbaString(m_palette.surface, chromeAlpha),
             rgbaString(m_palette.surfaceElevated, chromeAlpha),
             accent.name(QColor::HexRgb),
             accentSoft.name(QColor::HexRgb),
             accentText.name(QColor::HexRgb),
             rgbaString(m_palette.background, panelAlpha),
             m_palette.selection.name(QColor::HexRgb),
             m_palette.foregroundMuted.name(QColor::HexRgb));
}
