#include <QtTest/QtTest>

#include <QDir>
#include <QFile>
#include <QImage>
#include <QSet>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QWidget>

#include "theme/IconLoader.h"
#include "theme/OmarchyTheme.h"

class TestThemeAndIcons : public QObject {
    Q_OBJECT

private slots:
    void testParseDarkColorsToml();
    void testParseLightMode();
    void testMalformedAndMissingFallback();
    void testAllBespokeIconsRender();
};

namespace {

int colorDistanceSq(const QColor& a, const QColor& b)
{
    const int dr = a.red() - b.red();
    const int dg = a.green() - b.green();
    const int db = a.blue() - b.blue();
    return dr * dr + dg * dg + db * db;
}

} // namespace

void TestThemeAndIcons::testParseDarkColorsToml()
{
    const QString toml = QStringLiteral(R"(
# Tokyo Night classic colors.toml
background = "#1a1b26"
foreground = "#c0caf5"
accent = "#7aa2f7"
selection_background = "#292e42"

color0 = "#15161e"
color1 = "#f7768e"
color2 = "#9ece6a"
color3 = "#e0af68"
color4 = "#7aa2f7"
color5 = "#bb9af7"
color6 = "#7dcfff"
color7 = "#a9b1d6"
color8 = "#414868"
color9 = "#f7768e"
color10 = "#9ece6a"
color11 = "#e0af68"
color12 = "#7aa2f7"
color13 = "#bb9af7"
color14 = "#7dcfff"
color15 = "#c0caf5"
)");

    const ThemePalette pal = OmarchyTheme::parseColorsToml(toml, false, QStringLiteral("tokyo-night"));
    QCOMPARE(pal.isLight, false);
    QCOMPARE(pal.name, QStringLiteral("tokyo-night"));
    QCOMPARE(pal.background, QColor(QStringLiteral("#1a1b26")));
    QCOMPARE(pal.foreground, QColor(QStringLiteral("#c0caf5")));
    QCOMPARE(pal.accent, QColor(QStringLiteral("#7aa2f7")));
    QCOMPARE(pal.selection, QColor(QStringLiteral("#292e42")));

    QCOMPARE(pal.ansi[0], QColor(QStringLiteral("#15161e")));
    QCOMPARE(pal.ansi[1], QColor(QStringLiteral("#f7768e")));
    QCOMPARE(pal.ansi[4], QColor(QStringLiteral("#7aa2f7")));
    QCOMPARE(pal.ansi[15], QColor(QStringLiteral("#c0caf5")));

    QVERIFY(pal.surface.isValid());
    QVERIFY(pal.surfaceElevated.isValid());
    QVERIFY(pal.border.isValid());
    QVERIFY(pal.foregroundMuted.isValid());
    QVERIFY(pal.accentSoft.isValid());
    QVERIFY(pal.danger.isValid());
    QVERIFY(pal.warning.isValid());
    QVERIFY(pal.success.isValid());

    QVERIFY2(colorDistanceSq(pal.surface, pal.background) >= 64,
             "Derived surface must contrast clearly against background");
    QVERIFY2(colorDistanceSq(pal.surfaceElevated, pal.surface) >= 48,
             "Derived surfaceElevated must contrast clearly against surface");
    QVERIFY2(colorDistanceSq(pal.border, pal.surface) >= 100,
             "Derived border must contrast clearly against surface");
    QVERIFY(pal.surface.lightnessF() > pal.background.lightnessF());
    QVERIFY(pal.surfaceElevated.lightnessF() > pal.surface.lightnessF());
}

void TestThemeAndIcons::testParseLightMode()
{
    QTemporaryDir tmpDir;
    QVERIFY(tmpDir.isValid());

    QFile colorsFile(tmpDir.filePath(QStringLiteral("colors.toml")));
    QVERIFY(colorsFile.open(QIODevice::WriteOnly | QIODevice::Text));
    colorsFile.write(R"(
accent = "#1e66f5"
selection = "#ccd0da"
background = "#eff1f5"
foreground = "#4c4f69"
red = "#d20f39"
yellow = "#df8e1d"
green = "#40a02b"
blue = "#1e66f5"
)");
    colorsFile.close();

    QFile lightModeFile(tmpDir.filePath(QStringLiteral("light.mode")));
    QVERIFY(lightModeFile.open(QIODevice::WriteOnly));
    lightModeFile.close();

    OmarchyTheme theme;
    QSignalSpy spy(&theme, &OmarchyTheme::themeChanged);
    QVERIFY(theme.loadFromDirectory(tmpDir.path()));
    QCOMPARE(spy.count(), 1);

    const ThemePalette& pal = theme.palette();
    QCOMPARE(pal.isLight, true);
    QCOMPARE(pal.background, QColor(QStringLiteral("#eff1f5")));
    QCOMPARE(pal.foreground, QColor(QStringLiteral("#4c4f69")));
    QCOMPARE(pal.accent, QColor(QStringLiteral("#1e66f5")));
    QVERIFY(colorDistanceSq(pal.surface, pal.background) >= 36);
    QVERIFY(colorDistanceSq(pal.border, pal.background) >= 144);

    const QString qss = theme.buildStyleSheet(0.88);
    QVERIFY(!qss.isEmpty());
    QVERIFY(qss.contains(QStringLiteral("rgba(")));
    QVERIFY(qss.contains(QStringLiteral("#1e66f5"), Qt::CaseInsensitive));

    const QString overrideQss = theme.buildStyleSheet(0.90, QColor(QStringLiteral("#ff5500")));
    QVERIFY(overrideQss.contains(QStringLiteral("#ff5500"), Qt::CaseInsensitive));

    QWidget testWidget;
    testWidget.setStyleSheet(overrideQss);

    // Also support modern Omarchy colors.toml with mode = "light" and no light.mode file.
    const ThemePalette modeLight = OmarchyTheme::parseColorsToml(
        QStringLiteral("mode = \"light\"\nbackground = \"#fffcf0\"\nforeground = \"#100f0f\"\naccent = \"#205ea6\"\n"),
        false,
        QStringLiteral("flexoki-light"));
    QCOMPARE(modeLight.isLight, true);
    QCOMPARE(modeLight.accent, QColor(QStringLiteral("#205ea6")));
    QVERIFY(colorDistanceSq(modeLight.surface, modeLight.background) >= 36);
}

void TestThemeAndIcons::testMalformedAndMissingFallback()
{
    const ThemePalette fallback = OmarchyTheme::tokyoNightFallback();
    QVERIFY(fallback.background.isValid());
    QVERIFY(fallback.foreground.isValid());
    QVERIFY(fallback.accent.isValid());
    QCOMPARE(fallback.isLight, false);

    OmarchyTheme theme;
    QVERIFY(!theme.loadFromDirectory(QStringLiteral("/nonexistent/omarchy/theme/dir/12345")));
    QCOMPARE(theme.palette(), fallback);

    QTemporaryDir badDir;
    QVERIFY(badDir.isValid());
    QFile badToml(badDir.filePath(QStringLiteral("colors.toml")));
    QVERIFY(badToml.open(QIODevice::WriteOnly | QIODevice::Text));
    badToml.write("background = \"#1a1b26\"\n<<<corrupt truncated garbage #zzzz\n");
    badToml.close();

    QVERIFY(!theme.loadFromDirectory(badDir.path()));
    QCOMPARE(theme.palette(), fallback);

    const ThemePalette parsedTruncated = OmarchyTheme::parseColorsToml(
        QStringLiteral("background = \"#1a1b26\"\nforeground = \"#c0caf5\"\naccent = \"#7aa"),
        false);
    QCOMPARE(parsedTruncated, fallback);

    const ThemePalette parsedEmpty = OmarchyTheme::parseColorsToml(QString(), false);
    QCOMPARE(parsedEmpty, fallback);

    OmarchyTheme watcherTheme;
    watcherTheme.watchCurrentTheme();
    QVERIFY(watcherTheme.palette().background.isValid());
    QVERIFY(watcherTheme.palette().foreground.isValid());
}

void TestThemeAndIcons::testAllBespokeIconsRender()
{
    const QStringList requiredIcons = {
        QStringLiteral("select-hand"),
        QStringLiteral("slice-h"),
        QStringLiteral("slice-v"),
        QStringLiteral("mode-cull"),
        QStringLiteral("mode-stop"),
        QStringLiteral("slice-eraser"),
        QStringLiteral("auto-slice"),
        QStringLiteral("apply-cuts"),
        QStringLiteral("ghost"),
        QStringLiteral("pin"),
        QStringLiteral("stage-tray"),
        QStringLiteral("duplicate"),
        QStringLiteral("delete-hole"),
        QStringLiteral("ripple-h"),
        QStringLiteral("ripple-v"),
        QStringLiteral("weld"),
        QStringLiteral("group"),
        QStringLiteral("edge-align"),
        QStringLiteral("reset-pos"),
        QStringLiteral("diff-outline"),
        QStringLiteral("ai-sparkle"),
        QStringLiteral("pencil"),
        QStringLiteral("arrow"),
        QStringLiteral("rect"),
        QStringLiteral("ellipse"),
        QStringLiteral("line"),
        QStringLiteral("text"),
        QStringLiteral("callout-badge"),
        QStringLiteral("markup-eraser"),
        QStringLiteral("settings-cog"),
        QStringLiteral("help-guide"),
        QStringLiteral("close-window"),
        QStringLiteral("revisions"),
        QStringLiteral("copy"),
        QStringLiteral("copy-notes"),
        QStringLiteral("export-single"),
        QStringLiteral("export-slices"),
        QStringLiteral("undo"),
        QStringLiteral("redo"),
        QStringLiteral("zoom-in"),
        QStringLiteral("zoom-out"),
        QStringLiteral("zoom-fit"),
        QStringLiteral("capture-region"),
        QStringLiteral("capture-window"),
        QStringLiteral("capture-fullscreen"),
        QStringLiteral("capture-scroll"),
        QStringLiteral("capture-clipboard"),
        QStringLiteral("capture-open"),
        QStringLiteral("layers-chunks"),
        QStringLiteral("layers-markup"),
        QStringLiteral("save"),
    };

    const QStringList allNames = IconLoader::allIconNames();
    QVERIFY2(allNames.size() >= 36, "Icon pack must expose at least 36 distinct icons");

    const QSet<QString> nameSet(allNames.cbegin(), allNames.cend());
    QCOMPARE(nameSet.size(), allNames.size());

    for (const QString& req : requiredIcons) {
        QVERIFY2(nameSet.contains(req), qPrintable(QStringLiteral("Missing required icon: %1").arg(req)));
    }

    const QColor tint(QStringLiteral("#7aa2f7"));
    for (const QString& name : allNames) {
        const QPixmap pm = IconLoader::renderPixmap(name, tint, 24, 2.0);
        QVERIFY2(!pm.isNull(), qPrintable(QStringLiteral("Icon rendered null pixmap: %1").arg(name)));
        QCOMPARE(pm.size(), QSize(48, 48));
        QCOMPARE(pm.devicePixelRatio(), 2.0);

        const QImage img = pm.toImage().convertToFormat(QImage::Format_ARGB32);
        int opaqueCount = 0;
        bool foundTintedPixel = false;
        for (int y = 0; y < img.height(); ++y) {
            const QRgb* row = reinterpret_cast<const QRgb*>(img.constScanLine(y));
            for (int x = 0; x < img.width(); ++x) {
                const int alpha = qAlpha(row[x]);
                if (alpha > 0) {
                    ++opaqueCount;
                    if (alpha >= 200) {
                        const int r = qRed(row[x]);
                        const int g = qGreen(row[x]);
                        const int b = qBlue(row[x]);
                        if (qAbs(r - tint.red()) <= 12
                            && qAbs(g - tint.green()) <= 12
                            && qAbs(b - tint.blue()) <= 12) {
                            foundTintedPixel = true;
                        }
                    }
                }
            }
        }
        QVERIFY2(opaqueCount >= 20,
                 qPrintable(QStringLiteral("Icon has too few rendered pixels: %1 (%2)").arg(name).arg(opaqueCount)));
        QVERIFY2(foundTintedPixel,
                 qPrintable(QStringLiteral("Icon pixels were not tinted to #7aa2f7: %1").arg(name)));

        const QIcon icon = IconLoader::load(name, tint, 20);
        QVERIFY2(!icon.isNull(), qPrintable(QStringLiteral("QIcon is null: %1").arg(name)));
        QVERIFY(!icon.pixmap(20, 20).isNull());
    }
}

QTEST_MAIN(TestThemeAndIcons)
#include "test_theme_and_icons.moc"
