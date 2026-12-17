#include "settings/AppConfig.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QtGlobal>

namespace {

QString xdgConfigHome()
{
    const QString env = qEnvironmentVariable("XDG_CONFIG_HOME");
    return env.isEmpty() ? QDir::homePath() + QStringLiteral("/.config") : env;
}

QString xdgDataHome()
{
    const QString env = qEnvironmentVariable("XDG_DATA_HOME");
    return env.isEmpty() ? QDir::homePath() + QStringLiteral("/.local/share") : env;
}

QString backdropModeToString(ExportBackdropMode mode)
{
    switch (mode) {
    case ExportBackdropMode::SampledPage:
        return QStringLiteral("sampled_page");
    case ExportBackdropMode::ThemeSurface:
        return QStringLiteral("theme_surface");
    case ExportBackdropMode::SubtleHatched:
        return QStringLiteral("subtle_hatched");
    case ExportBackdropMode::Transparent:
        return QStringLiteral("transparent");
    }
    return QStringLiteral("sampled_page");
}

ExportBackdropMode backdropModeFromString(const QString& value)
{
    const QString lower = value.trimmed().toLower();
    if (lower == QLatin1String("theme_surface")) {
        return ExportBackdropMode::ThemeSurface;
    }
    if (lower == QLatin1String("subtle_hatched")) {
        return ExportBackdropMode::SubtleHatched;
    }
    if (lower == QLatin1String("transparent")) {
        return ExportBackdropMode::Transparent;
    }
    return ExportBackdropMode::SampledPage;
}

QString boundsModeToString(ExportBoundsMode mode)
{
    switch (mode) {
    case ExportBoundsMode::AutoTrim:
        return QStringLiteral("auto_trim");
    case ExportBoundsMode::OriginalFrame:
        return QStringLiteral("original_frame");
    }
    return QStringLiteral("auto_trim");
}

ExportBoundsMode boundsModeFromString(const QString& value)
{
    const QString lower = value.trimmed().toLower();
    if (lower == QLatin1String("original_frame")) {
        return ExportBoundsMode::OriginalFrame;
    }
    return ExportBoundsMode::AutoTrim;
}

QString globalShortcutActionToString(GlobalShortcutAction action)
{
    switch (action) {
    case GlobalShortcutAction::RunDefaultCapture:
        return QStringLiteral("run_default_capture");
    case GlobalShortcutAction::OpenCaptureMenu:
        return QStringLiteral("open_capture_menu");
    }
    return QStringLiteral("run_default_capture");
}

GlobalShortcutAction globalShortcutActionFromString(const QString& value)
{
    const QString lower = value.trimmed().toLower();
    if (lower == QLatin1String("open_capture_menu")) {
        return GlobalShortcutAction::OpenCaptureMenu;
    }
    return GlobalShortcutAction::RunDefaultCapture;
}

bool ensureParentDirectory(const QString& filePath)
{
    const QDir dir = QFileInfo(filePath).dir();
    return dir.exists() || QDir().mkpath(dir.absolutePath());
}

bool readJsonObject(const QString& filePath, QJsonObject& outObj, bool& outExists)
{
    QFile file(filePath);
    outExists = file.exists();
    if (!outExists) {
        return true;
    }
    if (!file.open(QIODevice::ReadOnly)) {
        return false;
    }
    const QByteArray data = file.readAll();
    if (data.trimmed().isEmpty()) {
        outObj = QJsonObject{};
        return true;
    }
    QJsonParseError err{};
    const QJsonDocument doc = QJsonDocument::fromJson(data, &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject()) {
        return false;
    }
    outObj = doc.object();
    return true;
}

} // namespace

QString AppConfig::defaultConfigPath()
{
    return xdgConfigHome() + QStringLiteral("/omarchy-decoupage/config.json");
}

QString AppConfig::defaultSecretsPath()
{
    return xdgConfigHome() + QStringLiteral("/omarchy-decoupage/secrets.json");
}

QString AppConfig::defaultSessionsDir()
{
    return xdgDataHome() + QStringLiteral("/omarchy-decoupage/sessions");
}

QString AppConfig::defaultRecentPath()
{
    return xdgDataHome() + QStringLiteral("/omarchy-decoupage/recent.json");
}

QString AppConfig::captureModeToString(CaptureMode mode)
{
    switch (mode) {
    case CaptureMode::Region:
        return QStringLiteral("region");
    case CaptureMode::Window:
        return QStringLiteral("window");
    case CaptureMode::Fullscreen:
        return QStringLiteral("fullscreen");
    case CaptureMode::Scroll:
        return QStringLiteral("scroll");
    case CaptureMode::Clipboard:
        return QStringLiteral("clipboard");
    }
    return QStringLiteral("region");
}

CaptureMode AppConfig::captureModeFromString(const QString& value)
{
    const QString lower = value.trimmed().toLower();
    if (lower == QLatin1String("window")) {
        return CaptureMode::Window;
    }
    if (lower == QLatin1String("fullscreen")) {
        return CaptureMode::Fullscreen;
    }
    if (lower == QLatin1String("scroll")) {
        return CaptureMode::Scroll;
    }
    if (lower == QLatin1String("clipboard")) {
        return CaptureMode::Clipboard;
    }
    return CaptureMode::Region;
}

bool AppConfig::loadConfig(const QString& configPath, const QString& secretsPath)
{
    AppConfig loaded;

    QJsonObject cfgObj;
    bool cfgExists = false;
    if (!readJsonObject(configPath, cfgObj, cfgExists)) {
        return false;
    }

    if (cfgExists) {
        if (cfgObj.contains(QStringLiteral("defaultExportDir"))) {
            loaded.defaultExportDir = cfgObj.value(QStringLiteral("defaultExportDir")).toString(loaded.defaultExportDir);
        }
        if (cfgObj.contains(QStringLiteral("filenameTemplate"))) {
            loaded.filenameTemplate = cfgObj.value(QStringLiteral("filenameTemplate")).toString(loaded.filenameTemplate);
        }
        if (cfgObj.contains(QStringLiteral("backdropMode"))) {
            loaded.backdropMode = backdropModeFromString(cfgObj.value(QStringLiteral("backdropMode")).toString());
        }
        if (cfgObj.contains(QStringLiteral("boundsMode"))) {
            loaded.boundsMode = boundsModeFromString(cfgObj.value(QStringLiteral("boundsMode")).toString());
        }
        loaded.strictOriginalCrop = cfgObj.value(QStringLiteral("strictOriginalCrop")).toBool(loaded.strictOriginalCrop);
        loaded.exportMarginPx = qMax(0, cfgObj.value(QStringLiteral("exportMarginPx")).toInt(loaded.exportMarginPx));
        loaded.includeMarkupOnExport = cfgObj.value(QStringLiteral("includeMarkupOnExport")).toBool(loaded.includeMarkupOnExport);
        loaded.includeGhostsOnExport = cfgObj.value(QStringLiteral("includeGhostsOnExport")).toBool(loaded.includeGhostsOnExport);
        loaded.includeDiffOutlinesOnExport = cfgObj.value(QStringLiteral("includeDiffOutlinesOnExport")).toBool(loaded.includeDiffOutlinesOnExport);
        loaded.autoCopyOnExport = cfgObj.value(QStringLiteral("autoCopyOnExport")).toBool(loaded.autoCopyOnExport);

        loaded.followOmarchyTheme = cfgObj.value(QStringLiteral("followOmarchyTheme")).toBool(loaded.followOmarchyTheme);
        loaded.customAccentHex = cfgObj.value(QStringLiteral("customAccentHex")).toString(loaded.customAccentHex);
        loaded.chromeOpacity = qBound(0.0, cfgObj.value(QStringLiteral("chromeOpacity")).toDouble(loaded.chromeOpacity), 1.0);
        loaded.ghostOpacity = qBound(0.0, cfgObj.value(QStringLiteral("ghostOpacity")).toDouble(loaded.ghostOpacity), 1.0);
        loaded.diffOutlineOpacity = qBound(0.0, cfgObj.value(QStringLiteral("diffOutlineOpacity")).toDouble(loaded.diffOutlineOpacity), 1.0);
        loaded.motionIntensity = qBound(0, cfgObj.value(QStringLiteral("motionIntensity")).toInt(loaded.motionIntensity), 200);
        loaded.snapThresholdPx = qMax(0, cfgObj.value(QStringLiteral("snapThresholdPx")).toInt(loaded.snapThresholdPx));
        loaded.nudgeStepPx = qMax(1, cfgObj.value(QStringLiteral("nudgeStepPx")).toInt(loaded.nudgeStepPx));
        loaded.openCanvasStridePx = qMax(1, cfgObj.value(QStringLiteral("openCanvasStridePx")).toInt(loaded.openCanvasStridePx));

        if (cfgObj.contains(QStringLiteral("defaultCaptureMode"))) {
            loaded.defaultCaptureMode = captureModeFromString(cfgObj.value(QStringLiteral("defaultCaptureMode")).toString());
        }
        if (cfgObj.contains(QStringLiteral("globalShortcutAction"))) {
            loaded.globalShortcutAction = globalShortcutActionFromString(cfgObj.value(QStringLiteral("globalShortcutAction")).toString());
        }
        if (cfgObj.contains(QStringLiteral("globalHyprShortcut"))) {
            loaded.globalHyprShortcut = cfgObj.value(QStringLiteral("globalHyprShortcut")).toString(loaded.globalHyprShortcut);
        }
        loaded.showScrollCaptureGuide = cfgObj.value(QStringLiteral("showScrollCaptureGuide")).toBool(loaded.showScrollCaptureGuide);

        if (cfgObj.contains(QStringLiteral("autoSlicerProviderId"))) {
            loaded.autoSlicerProviderId = cfgObj.value(QStringLiteral("autoSlicerProviderId")).toString(loaded.autoSlicerProviderId);
        }
        if (cfgObj.contains(QStringLiteral("chunkFillProviderId"))) {
            loaded.chunkFillProviderId = cfgObj.value(QStringLiteral("chunkFillProviderId")).toString(loaded.chunkFillProviderId);
        }
        if (cfgObj.contains(QStringLiteral("geminiImageModel"))) {
            loaded.geminiImageModel = cfgObj.value(QStringLiteral("geminiImageModel")).toString(loaded.geminiImageModel);
        }
        if (cfgObj.contains(QStringLiteral("geminiVisionModel"))) {
            loaded.geminiVisionModel = cfgObj.value(QStringLiteral("geminiVisionModel")).toString(loaded.geminiVisionModel);
        }
        if (cfgObj.contains(QStringLiteral("openaiImageModel"))) {
            loaded.openaiImageModel = cfgObj.value(QStringLiteral("openaiImageModel")).toString(loaded.openaiImageModel);
        }

        loaded.maxAutoSavedSessions = qMax(1, cfgObj.value(QStringLiteral("maxAutoSavedSessions")).toInt(loaded.maxAutoSavedSessions));

        const QJsonValue kbVal = cfgObj.value(QStringLiteral("keybindings"));
        if (kbVal.isObject()) {
            const QJsonObject kbObj = kbVal.toObject();
            for (auto it = kbObj.constBegin(); it != kbObj.constEnd(); ++it) {
                loaded.keybindings.insert(it.key(), it.value().toString());
            }
        }
    }

    QJsonObject secObj;
    bool secExists = false;
    if (!readJsonObject(secretsPath, secObj, secExists)) {
        return false;
    }

    if (secExists) {
        loaded.secrets.geminiApiKey = secObj.value(QStringLiteral("geminiApiKey")).toString();
        loaded.secrets.openaiApiKey = secObj.value(QStringLiteral("openaiApiKey")).toString();
        loaded.secrets.openrouterApiKey = secObj.value(QStringLiteral("openrouterApiKey")).toString();
    }

    *this = loaded;
    return true;
}

bool AppConfig::saveConfig(const QString& configPath, const QString& secretsPath) const
{
    if (!ensureParentDirectory(configPath) || !ensureParentDirectory(secretsPath)) {
        return false;
    }

    QJsonObject cfgObj;
    cfgObj.insert(QStringLiteral("defaultExportDir"), defaultExportDir);
    cfgObj.insert(QStringLiteral("filenameTemplate"), filenameTemplate);
    cfgObj.insert(QStringLiteral("backdropMode"), backdropModeToString(backdropMode));
    cfgObj.insert(QStringLiteral("boundsMode"), boundsModeToString(boundsMode));
    cfgObj.insert(QStringLiteral("strictOriginalCrop"), strictOriginalCrop);
    cfgObj.insert(QStringLiteral("exportMarginPx"), exportMarginPx);
    cfgObj.insert(QStringLiteral("includeMarkupOnExport"), includeMarkupOnExport);
    cfgObj.insert(QStringLiteral("includeGhostsOnExport"), includeGhostsOnExport);
    cfgObj.insert(QStringLiteral("includeDiffOutlinesOnExport"), includeDiffOutlinesOnExport);
    cfgObj.insert(QStringLiteral("autoCopyOnExport"), autoCopyOnExport);

    cfgObj.insert(QStringLiteral("followOmarchyTheme"), followOmarchyTheme);
    cfgObj.insert(QStringLiteral("customAccentHex"), customAccentHex);
    cfgObj.insert(QStringLiteral("chromeOpacity"), chromeOpacity);
    cfgObj.insert(QStringLiteral("ghostOpacity"), ghostOpacity);
    cfgObj.insert(QStringLiteral("diffOutlineOpacity"), diffOutlineOpacity);
    cfgObj.insert(QStringLiteral("motionIntensity"), motionIntensity);
    cfgObj.insert(QStringLiteral("snapThresholdPx"), snapThresholdPx);
    cfgObj.insert(QStringLiteral("nudgeStepPx"), nudgeStepPx);
    cfgObj.insert(QStringLiteral("openCanvasStridePx"), openCanvasStridePx);

    cfgObj.insert(QStringLiteral("defaultCaptureMode"), captureModeToString(defaultCaptureMode));
    cfgObj.insert(QStringLiteral("globalShortcutAction"), globalShortcutActionToString(globalShortcutAction));
    cfgObj.insert(QStringLiteral("globalHyprShortcut"), globalHyprShortcut);
    cfgObj.insert(QStringLiteral("showScrollCaptureGuide"), showScrollCaptureGuide);

    cfgObj.insert(QStringLiteral("autoSlicerProviderId"), autoSlicerProviderId);
    cfgObj.insert(QStringLiteral("chunkFillProviderId"), chunkFillProviderId);
    cfgObj.insert(QStringLiteral("geminiImageModel"), geminiImageModel);
    cfgObj.insert(QStringLiteral("geminiVisionModel"), geminiVisionModel);
    cfgObj.insert(QStringLiteral("openaiImageModel"), openaiImageModel);

    cfgObj.insert(QStringLiteral("maxAutoSavedSessions"), maxAutoSavedSessions);

    QJsonObject kbObj;
    for (auto it = keybindings.constBegin(); it != keybindings.constEnd(); ++it) {
        kbObj.insert(it.key(), it.value());
    }
    cfgObj.insert(QStringLiteral("keybindings"), kbObj);

    QSaveFile cfgFile(configPath);
    if (!cfgFile.open(QIODevice::WriteOnly)) {
        return false;
    }
    const QByteArray cfgJson = QJsonDocument(cfgObj).toJson(QJsonDocument::Indented);
    if (cfgFile.write(cfgJson) != cfgJson.size() || !cfgFile.commit()) {
        return false;
    }

    QJsonObject secObj;
    secObj.insert(QStringLiteral("geminiApiKey"), secrets.geminiApiKey);
    secObj.insert(QStringLiteral("openaiApiKey"), secrets.openaiApiKey);
    secObj.insert(QStringLiteral("openrouterApiKey"), secrets.openrouterApiKey);

    const QFileDevice::Permissions ownerOnly =
        QFileDevice::ReadOwner | QFileDevice::WriteOwner;

    QSaveFile secFile(secretsPath);
    if (!secFile.open(QIODevice::WriteOnly)) {
        return false;
    }
    secFile.setPermissions(ownerOnly);
    const QByteArray secJson = QJsonDocument(secObj).toJson(QJsonDocument::Indented);
    if (secFile.write(secJson) != secJson.size() || !secFile.commit()) {
        return false;
    }

    if (!QFile::setPermissions(secretsPath, ownerOnly)) {
        return false;
    }

    return true;
}

QString AppConfig::effectiveGeminiKey() const
{
    if (!secrets.geminiApiKey.isEmpty()) {
        return secrets.geminiApiKey;
    }
    return qEnvironmentVariable("GEMINI_API_KEY");
}

QString AppConfig::effectiveOpenAiKey() const
{
    if (!secrets.openaiApiKey.isEmpty()) {
        return secrets.openaiApiKey;
    }
    return qEnvironmentVariable("OPENAI_API_KEY");
}

QString AppConfig::effectiveOpenRouterKey() const
{
    if (!secrets.openrouterApiKey.isEmpty()) {
        return secrets.openrouterApiKey;
    }
    return qEnvironmentVariable("OPENROUTER_API_KEY");
}
