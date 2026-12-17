#pragma once

#include <QMap>
#include <QString>

enum class ExportBackdropMode {
    SampledPage,
    ThemeSurface,
    SubtleHatched,
    Transparent,
};

enum class ExportBoundsMode {
    AutoTrim,
    OriginalFrame,
};

enum class CaptureMode {
    Region,
    Window,
    Fullscreen,
    Scroll,
    Clipboard,
};

enum class GlobalShortcutAction {
    RunDefaultCapture,
    OpenCaptureMenu,
};

struct ApiSecrets {
    QString geminiApiKey;
    QString openaiApiKey;
    QString openrouterApiKey;

    bool operator==(const ApiSecrets& other) const = default;
};

struct AppConfig {
    // General & Export
    QString defaultExportDir = QStringLiteral("~/Pictures/OmarchyDecoupage");
    QString filenameTemplate = QStringLiteral("decoupage_{date}_{time}");
    ExportBackdropMode backdropMode = ExportBackdropMode::SampledPage;
    ExportBoundsMode boundsMode = ExportBoundsMode::AutoTrim;
    bool strictOriginalCrop = false;
    int exportMarginPx = 16;
    bool includeMarkupOnExport = true;
    bool includeGhostsOnExport = false;
    bool includeDiffOutlinesOnExport = false;
    bool autoCopyOnExport = false;

    // Appearance & Motion
    bool followOmarchyTheme = true;
    QString customAccentHex;
    double chromeOpacity = 0.94;
    double ghostOpacity = 0.55;
    double diffOutlineOpacity = 0.45;
    int motionIntensity = 70;
    int snapThresholdPx = 14;
    int nudgeStepPx = 8;
    int openCanvasStridePx = 64;

    // Capture & Global Shortcut
    CaptureMode defaultCaptureMode = CaptureMode::Region;
    GlobalShortcutAction globalShortcutAction = GlobalShortcutAction::RunDefaultCapture;
    QString globalHyprShortcut = QStringLiteral("SUPER SHIFT, X");
    bool showScrollCaptureGuide = true;

    // AI Agents & Models
    QString autoSlicerProviderId = QStringLiteral("auto");
    QString chunkFillProviderId = QStringLiteral("auto");
    QString geminiImageModel = QStringLiteral("gemini-nano-banana-3");
    QString geminiVisionModel = QStringLiteral("gemini-4-hydrogen");
    QString openaiImageModel = QStringLiteral("gpt-image-1");

    // Sessions
    int maxAutoSavedSessions = 25;

    // Keybindings: action key -> QKeySequence portable string
    QMap<QString, QString> keybindings;

    // API secrets: stored ONLY in secrets.json (mode 0600), NEVER in config.json
    ApiSecrets secrets;

    bool operator==(const AppConfig& other) const = default;

    static QString defaultConfigPath();
    static QString defaultSecretsPath();
    static QString defaultSessionsDir();
    static QString defaultRecentPath();

    static QString captureModeToString(CaptureMode mode);
    static CaptureMode captureModeFromString(const QString& value);

    bool loadConfig(const QString& configPath = defaultConfigPath(),
                    const QString& secretsPath = defaultSecretsPath());
    bool saveConfig(const QString& configPath = defaultConfigPath(),
                    const QString& secretsPath = defaultSecretsPath()) const;

    QString effectiveGeminiKey() const;
    QString effectiveOpenAiKey() const;
    QString effectiveOpenRouterKey() const;
};
