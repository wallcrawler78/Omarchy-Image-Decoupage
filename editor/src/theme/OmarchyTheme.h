#pragma once

#include <QColor>
#include <QFileSystemWatcher>
#include <QObject>
#include <QString>
#include <QTimer>

struct ThemePalette {
    QString name;
    bool isLight = false;
    QColor background;
    QColor surface;
    QColor surfaceElevated;
    QColor border;
    QColor foreground;
    QColor foregroundMuted;
    QColor accent;
    QColor accentSoft;
    QColor selection;
    QColor danger;
    QColor warning;
    QColor success;
    QColor ansi[16];

    bool operator==(const ThemePalette& other) const = default;
};

class OmarchyTheme : public QObject {
    Q_OBJECT

public:
    explicit OmarchyTheme(QObject* parent = nullptr);

    static ThemePalette parseColorsToml(const QString& tomlText,
                                        bool isLight,
                                        const QString& themeName = {});
    static ThemePalette tokyoNightFallback();

    bool loadFromDirectory(const QString& themeDir);
    void watchCurrentTheme();
    const ThemePalette& palette() const;
    QString buildStyleSheet(double chromeOpacity, const QColor& accentOverride = {}) const;

signals:
    void themeChanged(const ThemePalette& palette);

private:
    static bool tryParseColorsToml(const QString& tomlText,
                                   bool isLight,
                                   const QString& themeName,
                                   ThemePalette& outPalette);
    void refreshWatchPaths();

    ThemePalette m_palette;
    QFileSystemWatcher m_watcher;
    QTimer m_reloadTimer;
    QString m_watchedCurrentDir;
    QString m_watchedThemeDir;
};
