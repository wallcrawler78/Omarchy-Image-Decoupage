#include <QtTest/QtTest>

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeyEvent>
#include <QSet>
#include <QTemporaryDir>

#include <sys/stat.h>

#include "settings/AppConfig.h"
#include "settings/KeybindManager.h"

class TestConfigAndKeybinds : public QObject {
    Q_OBJECT

private slots:
    void testConfigRoundTripAndSecretPermissions();
    void testDefaultKeybindsHaveZeroConflicts();
    void testOmarchyReservedConflictDetection();
    void testInternalConflictAndRebind();
};

void TestConfigAndKeybinds::testConfigRoundTripAndSecretPermissions()
{
    // Verify static default paths follow XDG/home layout.
    QVERIFY(AppConfig::defaultConfigPath().endsWith(QStringLiteral("/omarchy-decoupage/config.json")));
    QVERIFY(AppConfig::defaultSecretsPath().endsWith(QStringLiteral("/omarchy-decoupage/secrets.json")));
    QVERIFY(AppConfig::defaultSessionsDir().endsWith(QStringLiteral("/omarchy-decoupage/sessions")));
    QVERIFY(AppConfig::defaultRecentPath().endsWith(QStringLiteral("/omarchy-decoupage/recent.json")));

    QTemporaryDir tmpDir;
    QVERIFY(tmpDir.isValid());

    const QString configPath = tmpDir.filePath(QStringLiteral("nested/config.json"));
    const QString secretsPath = tmpDir.filePath(QStringLiteral("nested/secrets.json"));

    AppConfig cfg;
    cfg.defaultExportDir = QStringLiteral("/tmp/custom-exports");
    cfg.filenameTemplate = QStringLiteral("shot_{date}_{time}_{title}");
    cfg.backdropMode = ExportBackdropMode::Transparent;
    cfg.boundsMode = ExportBoundsMode::OriginalFrame;
    cfg.strictOriginalCrop = true;
    cfg.exportMarginPx = 28;
    cfg.includeMarkupOnExport = false;
    cfg.includeGhostsOnExport = true;
    cfg.includeDiffOutlinesOnExport = true;
    cfg.autoCopyOnExport = true;
    cfg.followOmarchyTheme = false;
    cfg.customAccentHex = QStringLiteral("#ff7700");
    cfg.chromeOpacity = 0.81;
    cfg.ghostOpacity = 0.42;
    cfg.diffOutlineOpacity = 0.33;
    cfg.motionIntensity = 35;
    cfg.snapThresholdPx = 22;
    cfg.nudgeStepPx = 12;
    cfg.openCanvasStridePx = 48;
    cfg.defaultCaptureMode = CaptureMode::Scroll;
    cfg.globalShortcutAction = GlobalShortcutAction::OpenCaptureMenu;
    cfg.globalHyprShortcut = QStringLiteral("SUPER ALT, D");
    cfg.autoSlicerProviderId = QStringLiteral("gemini");
    cfg.chunkFillProviderId = QStringLiteral("openai");
    cfg.geminiImageModel = QStringLiteral("gemini-custom-img");
    cfg.geminiVisionModel = QStringLiteral("gemini-custom-vis");
    cfg.openaiImageModel = QStringLiteral("gpt-image-custom");
    cfg.maxAutoSavedSessions = 40;
    cfg.keybindings.insert(QStringLiteral("toggle_ghost"), QStringLiteral("K"));
    cfg.keybindings.insert(QStringLiteral("ai_fill"), QStringLiteral("Ctrl+F"));

    cfg.secrets.geminiApiKey = QStringLiteral("gem-secret-12345");
    cfg.secrets.openaiApiKey = QStringLiteral("oai-secret-67890");
    cfg.secrets.openrouterApiKey = QStringLiteral("or-secret-abcde");

    QVERIFY(cfg.saveConfig(configPath, secretsPath));
    QVERIFY(QFileInfo::exists(configPath));
    QVERIFY(QFileInfo::exists(secretsPath));

    // Verify POSIX mode 0600 on secrets.json.
    struct stat st {};
    QCOMPARE(::stat(QFile::encodeName(secretsPath).constData(), &st), 0);
    QCOMPARE(static_cast<int>(st.st_mode & 0777), 0600);

    // Verify secrets never leak into config.json, and defaultCaptureMode is lowercase "scroll".
    QFile configFile(configPath);
    QVERIFY(configFile.open(QIODevice::ReadOnly));
    const QByteArray rawConfig = configFile.readAll();
    configFile.close();

    QVERIFY(!rawConfig.contains("gem-secret-12345"));
    QVERIFY(!rawConfig.contains("oai-secret-67890"));
    QVERIFY(!rawConfig.contains("or-secret-abcde"));

    const QJsonDocument cfgDoc = QJsonDocument::fromJson(rawConfig);
    QVERIFY(cfgDoc.isObject());
    QCOMPARE(cfgDoc.object().value(QStringLiteral("defaultCaptureMode")).toString(),
             QStringLiteral("scroll"));

    // Reload and verify all fields match verbatim.
    AppConfig reloaded;
    QVERIFY(reloaded.loadConfig(configPath, secretsPath));
    QCOMPARE(reloaded.defaultExportDir, cfg.defaultExportDir);
    QCOMPARE(reloaded.filenameTemplate, cfg.filenameTemplate);
    QCOMPARE(reloaded.backdropMode, cfg.backdropMode);
    QCOMPARE(reloaded.boundsMode, cfg.boundsMode);
    QCOMPARE(reloaded.strictOriginalCrop, cfg.strictOriginalCrop);
    QCOMPARE(reloaded.exportMarginPx, cfg.exportMarginPx);
    QCOMPARE(reloaded.includeMarkupOnExport, cfg.includeMarkupOnExport);
    QCOMPARE(reloaded.includeGhostsOnExport, cfg.includeGhostsOnExport);
    QCOMPARE(reloaded.includeDiffOutlinesOnExport, cfg.includeDiffOutlinesOnExport);
    QCOMPARE(reloaded.autoCopyOnExport, cfg.autoCopyOnExport);
    QCOMPARE(reloaded.followOmarchyTheme, cfg.followOmarchyTheme);
    QCOMPARE(reloaded.customAccentHex, cfg.customAccentHex);
    QCOMPARE(reloaded.chromeOpacity, cfg.chromeOpacity);
    QCOMPARE(reloaded.ghostOpacity, cfg.ghostOpacity);
    QCOMPARE(reloaded.diffOutlineOpacity, cfg.diffOutlineOpacity);
    QCOMPARE(reloaded.motionIntensity, cfg.motionIntensity);
    QCOMPARE(reloaded.snapThresholdPx, cfg.snapThresholdPx);
    QCOMPARE(reloaded.nudgeStepPx, cfg.nudgeStepPx);
    QCOMPARE(reloaded.openCanvasStridePx, cfg.openCanvasStridePx);
    QCOMPARE(reloaded.defaultCaptureMode, cfg.defaultCaptureMode);
    QCOMPARE(reloaded.globalShortcutAction, cfg.globalShortcutAction);
    QCOMPARE(reloaded.globalHyprShortcut, cfg.globalHyprShortcut);
    QCOMPARE(reloaded.autoSlicerProviderId, cfg.autoSlicerProviderId);
    QCOMPARE(reloaded.chunkFillProviderId, cfg.chunkFillProviderId);
    QCOMPARE(reloaded.geminiImageModel, cfg.geminiImageModel);
    QCOMPARE(reloaded.geminiVisionModel, cfg.geminiVisionModel);
    QCOMPARE(reloaded.openaiImageModel, cfg.openaiImageModel);
    QCOMPARE(reloaded.maxAutoSavedSessions, cfg.maxAutoSavedSessions);
    QCOMPARE(reloaded.keybindings, cfg.keybindings);
    QCOMPARE(reloaded.secrets.geminiApiKey, cfg.secrets.geminiApiKey);
    QCOMPARE(reloaded.secrets.openaiApiKey, cfg.secrets.openaiApiKey);
    QCOMPARE(reloaded.secrets.openrouterApiKey, cfg.secrets.openrouterApiKey);

    // Verify effective*Key() prioritizes secret over env var, and falls back to env var when empty.
    const QByteArray prevGem = qgetenv("GEMINI_API_KEY");
    const QByteArray prevOai = qgetenv("OPENAI_API_KEY");
    const QByteArray prevOr = qgetenv("OPENROUTER_API_KEY");

    qputenv("GEMINI_API_KEY", "env-gem-key");
    qputenv("OPENAI_API_KEY", "env-oai-key");
    qputenv("OPENROUTER_API_KEY", "env-or-key");

    QCOMPARE(reloaded.effectiveGeminiKey(), QStringLiteral("gem-secret-12345"));
    QCOMPARE(reloaded.effectiveOpenAiKey(), QStringLiteral("oai-secret-67890"));
    QCOMPARE(reloaded.effectiveOpenRouterKey(), QStringLiteral("or-secret-abcde"));

    AppConfig envOnly;
    QCOMPARE(envOnly.effectiveGeminiKey(), QStringLiteral("env-gem-key"));
    QCOMPARE(envOnly.effectiveOpenAiKey(), QStringLiteral("env-oai-key"));
    QCOMPARE(envOnly.effectiveOpenRouterKey(), QStringLiteral("env-or-key"));

    auto restoreEnv = [](const char* name, const QByteArray& val) {
        if (val.isNull()) {
            qunsetenv(name);
        } else {
            qputenv(name, val);
        }
    };
    restoreEnv("GEMINI_API_KEY", prevGem);
    restoreEnv("OPENAI_API_KEY", prevOai);
    restoreEnv("OPENROUTER_API_KEY", prevOr);
}

void TestConfigAndKeybinds::testDefaultKeybindsHaveZeroConflicts()
{
    KeybindManager mgr;
    const QList<ActionMeta> actions = KeybindManager::allActions();
    QVERIFY(actions.size() >= 60);

    QSet<QString> seenKeys;
    QSet<QKeySequence> seenSequences;

    for (const ActionMeta& meta : actions) {
        QVERIFY(!meta.key.isEmpty());
        QVERIFY(!meta.label.isEmpty());
        QVERIFY(!meta.category.isEmpty());
        QVERIFY2(!seenKeys.contains(meta.key),
                 qPrintable(QStringLiteral("Duplicate action key: %1").arg(meta.key)));
        seenKeys.insert(meta.key);

        const QKeySequence seq = mgr.binding(meta.id);
        QCOMPARE(seq, QKeySequence(meta.defaultShortcut));

        const ConflictInfo conflict = mgr.checkConflict(meta.id, seq);
        QVERIFY2(!conflict.hasConflict,
                 qPrintable(QStringLiteral("Default action %1 has conflict: %2")
                                .arg(meta.key, conflict.message)));
        QVERIFY2(!conflict.isOmarchyReserved,
                 qPrintable(QStringLiteral("Default action %1 hits Omarchy reserved: %2")
                                .arg(meta.key, conflict.message)));

        if (!seq.isEmpty()) {
            QVERIFY2(!seenSequences.contains(seq),
                     qPrintable(QStringLiteral("Duplicate default shortcut %1 on %2")
                                    .arg(seq.toString(), meta.key)));
            seenSequences.insert(seq);
        }
    }

    QCOMPARE(mgr.binding(ActionId::ToggleGhost), QKeySequence(QStringLiteral("G")));
    QCOMPARE(mgr.binding(ActionId::TogglePin), QKeySequence(QStringLiteral("P")));
    QCOMPARE(mgr.binding(ActionId::ZoomIn), QKeySequence(QStringLiteral("Ctrl+=")));
    QCOMPARE(mgr.binding(ActionId::ZoomOut), QKeySequence(QStringLiteral("Ctrl+-")));
    QCOMPARE(mgr.binding(ActionId::ZoomFit), QKeySequence(QStringLiteral("Ctrl+0")));
    QCOMPARE(mgr.binding(ActionId::Zoom100), QKeySequence(QStringLiteral("Ctrl+1")));
    QCOMPARE(mgr.binding(ActionId::OpenSettings), QKeySequence(QStringLiteral("Ctrl+,")));

    const QString hyprLine = mgr.hyprlandBindLine(
        QStringLiteral("SUPER SHIFT, X"),
        QStringLiteral("~/.local/bin/omarchy-decoupage-capture default"));
    QVERIFY(hyprLine.contains(QStringLiteral("SUPER SHIFT, X")));
    QVERIFY(hyprLine.contains(QStringLiteral("omarchy-decoupage-capture default")));
}

void TestConfigAndKeybinds::testOmarchyReservedConflictDetection()
{
    KeybindManager mgr;

    const QList<QKeySequence> reserved = {
        QKeySequence(QStringLiteral("Print")),
        QKeySequence(QStringLiteral("Alt+Print")),
        QKeySequence(QStringLiteral("Meta+Print")),
        QKeySequence(QStringLiteral("Meta+Ctrl+Print")),
        QKeySequence(QStringLiteral("Meta+Ctrl+C")),
        QKeySequence(QStringLiteral("Meta+Ctrl+Alt+C")),
        QKeySequence(QStringLiteral("Meta+H")),
    };

    for (const QKeySequence& seq : reserved) {
        const ConflictInfo info = mgr.checkConflict(ActionId::AiFill, seq);
        QVERIFY2(info.hasConflict, qPrintable(seq.toString()));
        QVERIFY2(info.isOmarchyReserved, qPrintable(seq.toString()));
        QVERIFY(!info.message.isEmpty());

        // Even with allowOverrideInternal=true, Omarchy reserved chords must be rejected.
        QVERIFY(!mgr.setBinding(ActionId::AiFill, seq, true));
    }

    QCOMPARE(mgr.binding(ActionId::AiFill), QKeySequence(QStringLiteral("F")));
}

void TestConfigAndKeybinds::testInternalConflictAndRebind()
{
    KeybindManager mgr;

    QVERIFY(mgr.setBinding(ActionId::ToggleGhost, QKeySequence(QStringLiteral("K"))));
    QCOMPARE(mgr.binding(ActionId::ToggleGhost), QKeySequence(QStringLiteral("K")));

    const ConflictInfo conflict = mgr.checkConflict(ActionId::TogglePin, QKeySequence(QStringLiteral("K")));
    QVERIFY(conflict.hasConflict);
    QVERIFY(!conflict.isOmarchyReserved);
    QCOMPARE(conflict.conflictingActionId, QStringLiteral("toggle_ghost"));

    // Without override flag, binding fails.
    QVERIFY(!mgr.setBinding(ActionId::TogglePin, QKeySequence(QStringLiteral("K")), false));
    QCOMPARE(mgr.binding(ActionId::TogglePin), QKeySequence(QStringLiteral("P")));

    // With override flag, TogglePin takes "K" and ToggleGhost is cleared.
    QVERIFY(mgr.setBinding(ActionId::TogglePin, QKeySequence(QStringLiteral("K")), true));
    QCOMPARE(mgr.binding(ActionId::TogglePin), QKeySequence(QStringLiteral("K")));
    QVERIFY(mgr.binding(ActionId::ToggleGhost).isEmpty());

    // Round-trip through AppConfig.
    AppConfig cfg;
    mgr.saveToConfig(cfg);
    KeybindManager mgrReloaded;
    mgrReloaded.loadFromConfig(cfg);
    QCOMPARE(mgrReloaded.binding(ActionId::TogglePin), QKeySequence(QStringLiteral("K")));
    QVERIFY(mgrReloaded.binding(ActionId::ToggleGhost).isEmpty());

    // Reset restores defaults.
    mgr.resetToDefaults();
    QCOMPARE(mgr.binding(ActionId::ToggleGhost), QKeySequence(QStringLiteral("G")));
    QCOMPARE(mgr.binding(ActionId::TogglePin), QKeySequence(QStringLiteral("P")));

    // Swapped keybindings must survive saveToConfig -> loadFromConfig round-trip.
    QVERIFY(mgr.setBinding(ActionId::TogglePin, QKeySequence(QStringLiteral("G")), true));
    QVERIFY(mgr.setBinding(ActionId::ToggleGhost, QKeySequence(QStringLiteral("P")), true));
    AppConfig swappedCfg;
    mgr.saveToConfig(swappedCfg);
    KeybindManager swappedReloaded;
    swappedReloaded.loadFromConfig(swappedCfg);
    QCOMPARE(swappedReloaded.binding(ActionId::TogglePin), QKeySequence(QStringLiteral("G")));
    QCOMPARE(swappedReloaded.binding(ActionId::ToggleGhost), QKeySequence(QStringLiteral("P")));

    // Reserved entry in hand-edited config falls back to default when conflict-free.
    swappedCfg.keybindings.insert(QStringLiteral("ai_fill"), QStringLiteral("Meta+H"));
    swappedReloaded.loadFromConfig(swappedCfg);
    QCOMPARE(swappedReloaded.binding(ActionId::AiFill), QKeySequence(QStringLiteral("F")));
    QCOMPARE(swappedReloaded.binding(ActionId::TogglePin), QKeySequence(QStringLiteral("G")));
    QCOMPARE(swappedReloaded.binding(ActionId::ToggleGhost), QKeySequence(QStringLiteral("P")));

    mgr.resetToDefaults();

    // matchKeyEvent checks.
    QKeyEvent ctrlEq(QEvent::KeyPress, Qt::Key_Equal, Qt::ControlModifier);
    QCOMPARE(mgr.matchKeyEvent(&ctrlEq), std::optional<ActionId>(ActionId::ZoomIn));

    QKeyEvent ctrlPlus(QEvent::KeyPress, Qt::Key_Plus, Qt::ControlModifier | Qt::ShiftModifier);
    QCOMPARE(mgr.matchKeyEvent(&ctrlPlus), std::optional<ActionId>(ActionId::ZoomIn));

    QKeyEvent delKey(QEvent::KeyPress, Qt::Key_Delete, Qt::NoModifier);
    QCOMPARE(mgr.matchKeyEvent(&delKey), std::optional<ActionId>(ActionId::DeleteChunk));

    QKeyEvent backspaceKey(QEvent::KeyPress, Qt::Key_Backspace, Qt::NoModifier);
    QCOMPARE(mgr.matchKeyEvent(&backspaceKey), std::optional<ActionId>(ActionId::DeleteChunk));

    QKeyEvent bareCtrl(QEvent::KeyPress, Qt::Key_Control, Qt::ControlModifier);
    QVERIFY(!mgr.matchKeyEvent(&bareCtrl).has_value());
}

QTEST_MAIN(TestConfigAndKeybinds)
#include "test_config_and_keybinds.moc"
