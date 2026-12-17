#include <QtTest/QtTest>

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QKeySequence>
#include <QLabel>
#include <QLineEdit>
#include <QPixmap>
#include <QPushButton>
#include <QSignalSpy>
#include <QSlider>
#include <QSpinBox>
#include <QTabWidget>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QTimer>
#include <QToolButton>

#include <sys/stat.h>

#include "ai/ProviderRegistry.h"
#include "settings/AppConfig.h"
#include "settings/KeybindManager.h"
#include "theme/OmarchyTheme.h"
#include "ui/CanvasView.h"
#include "ui/MainWindow.h"
#include "ui/SettingsDialog.h"
#include "ui/SpringAnimator.h"

namespace {

StoragePaths makeIsolatedPaths(const QTemporaryDir& tmp)
{
    StoragePaths p;
    p.configPath = tmp.filePath(QStringLiteral("cfg/config.json"));
    p.secretsPath = tmp.filePath(QStringLiteral("cfg/secrets.json"));
    p.sessionsDir = tmp.filePath(QStringLiteral("data/sessions"));
    p.recentPath = tmp.filePath(QStringLiteral("data/recent.json"));
    return p;
}

int findComboDataIndex(const QComboBox* combo, const QVariant& data)
{
    if (!combo) {
        return -1;
    }
    for (int i = 0; i < combo->count(); ++i) {
        if (combo->itemData(i) == data) {
            return i;
        }
    }
    return -1;
}

} // namespace

class TestSettingsDialog : public QObject {
    Q_OBJECT

private slots:
    void testAppearanceAndExportRoundTrip();
    void testCancelLeavesConfigAndKeybindsUntouched();
    void testKeybindingRecorderWarnsOnOmarchyConflict();
    void testAiTabListsDiscoveredOmarchyProviders();
    void testMainWindowSettingsIntegration();
};

void TestSettingsDialog::testAppearanceAndExportRoundTrip()
{
    AppConfig cfg;
    KeybindManager keybinds;
    OmarchyTheme theme;
    ProviderRegistry providers;

    SettingsDialog dlg(cfg, keybinds, theme, providers);
    dlg.show();
    QVERIFY(QTest::qWaitForWindowExposed(&dlg));

    QSignalSpy appliedSpy(&dlg, &SettingsDialog::configApplied);

    // Tab 1: General & Export
    QVERIFY(dlg.tabWidget()->count() == 4);
    dlg.exportDirEdit()->setText(QStringLiteral("/tmp/omarchy-custom-exports"));
    dlg.filenameTemplateEdit()->setText(QStringLiteral("shot_{date}_{title}"));

    const int transparentIdx =
        findComboDataIndex(dlg.backdropCombo(), static_cast<int>(ExportBackdropMode::Transparent));
    QVERIFY(transparentIdx >= 0);
    dlg.backdropCombo()->setCurrentIndex(transparentIdx);

    const int origFrameIdx =
        findComboDataIndex(dlg.boundsCombo(), static_cast<int>(ExportBoundsMode::OriginalFrame));
    QVERIFY(origFrameIdx >= 0);
    dlg.boundsCombo()->setCurrentIndex(origFrameIdx);

    dlg.strictCropCheck()->setChecked(true);
    dlg.exportMarginSpin()->setValue(24);
    dlg.includeMarkupCheck()->setChecked(false);
    dlg.includeGhostsCheck()->setChecked(true);
    dlg.includeDiffOutlinesCheck()->setChecked(true);
    dlg.autoCopyCheck()->setChecked(true);

    const int scrollIdx =
        findComboDataIndex(dlg.captureModeCombo(), static_cast<int>(CaptureMode::Scroll));
    QVERIFY(scrollIdx >= 0);
    dlg.captureModeCombo()->setCurrentIndex(scrollIdx);

    const int menuActionIdx =
        findComboDataIndex(dlg.globalActionCombo(), static_cast<int>(GlobalShortcutAction::OpenCaptureMenu));
    QVERIFY(menuActionIdx >= 0);
    dlg.globalActionCombo()->setCurrentIndex(menuActionIdx);

    // Tab 2: Appearance & Motion
    dlg.tabWidget()->setCurrentIndex(1);
    dlg.followThemeCheck()->setChecked(false);
    dlg.customAccentEdit()->setText(QStringLiteral("#ff7700"));
    dlg.chromeOpacitySlider()->setValue(80);
    dlg.ghostOpacitySlider()->setValue(40);
    dlg.diffOutlineOpacitySlider()->setValue(30);
    dlg.snapThresholdSlider()->setValue(20);
    dlg.nudgeStepSlider()->setValue(12);
    dlg.motionIntensitySlider()->setValue(35);

    // Test Wiggle preview box runs real SpringAnimator and renders cleanly
    QVERIFY(dlg.testWiggleButton() != nullptr);
    QVERIFY(dlg.wigglePreviewAnimator() != nullptr);
    QTest::mouseClick(dlg.testWiggleButton(), Qt::LeftButton);
    QVERIFY(dlg.wigglePreviewAnimator()->isActive());
    QCOMPARE(dlg.wigglePreviewAnimator()->intensity(), 35);
    dlg.wigglePreviewAnimator()->step(1.0 / 60.0);
    QVERIFY(qAbs(dlg.wigglePreviewAnimator()->transformFor(1).offset.x()) > 1.0);
    const QPixmap previewShot = dlg.wigglePreviewWidget()->grab();
    QVERIFY(!previewShot.isNull());

    // 0% intensity settles immediately on Test Wiggle, then restore 35%
    dlg.motionIntensitySlider()->setValue(0);
    QTest::mouseClick(dlg.testWiggleButton(), Qt::LeftButton);
    QVERIFY(!dlg.wigglePreviewAnimator()->isActive());
    dlg.motionIntensitySlider()->setValue(35);

    // Accept dialog and verify AppConfig reflects exact values
    dlg.accept();
    QCOMPARE(appliedSpy.count(), 1);

    QCOMPARE(cfg.defaultExportDir, QStringLiteral("/tmp/omarchy-custom-exports"));
    QCOMPARE(cfg.filenameTemplate, QStringLiteral("shot_{date}_{title}"));
    QCOMPARE(cfg.backdropMode, ExportBackdropMode::Transparent);
    QCOMPARE(cfg.boundsMode, ExportBoundsMode::OriginalFrame);
    QCOMPARE(cfg.strictOriginalCrop, true);
    QCOMPARE(cfg.exportMarginPx, 24);
    QCOMPARE(cfg.includeMarkupOnExport, false);
    QCOMPARE(cfg.includeGhostsOnExport, true);
    QCOMPARE(cfg.includeDiffOutlinesOnExport, true);
    QCOMPARE(cfg.autoCopyOnExport, true);
    QCOMPARE(cfg.defaultCaptureMode, CaptureMode::Scroll);
    QCOMPARE(cfg.globalShortcutAction, GlobalShortcutAction::OpenCaptureMenu);

    QCOMPARE(cfg.followOmarchyTheme, false);
    QCOMPARE(cfg.customAccentHex, QStringLiteral("#ff7700"));
    QVERIFY(qAbs(cfg.chromeOpacity - 0.80) < 0.005);
    QVERIFY(qAbs(cfg.ghostOpacity - 0.40) < 0.005);
    QVERIFY(qAbs(cfg.diffOutlineOpacity - 0.30) < 0.005);
    QCOMPARE(cfg.snapThresholdPx, 20);
    QCOMPARE(cfg.nudgeStepPx, 12);
    QCOMPARE(cfg.motionIntensity, 35);
}

void TestSettingsDialog::testCancelLeavesConfigAndKeybindsUntouched()
{
    AppConfig cfg;
    cfg.motionIntensity = 70;
    cfg.chromeOpacity = 0.94;
    cfg.backdropMode = ExportBackdropMode::SampledPage;

    KeybindManager keybinds;
    OmarchyTheme theme;
    ProviderRegistry providers;

    const AppConfig originalCfg = cfg;
    const QKeySequence originalGhostSeq = keybinds.binding(ActionId::ToggleGhost);

    SettingsDialog dlg(cfg, keybinds, theme, providers);
    dlg.show();
    QVERIFY(QTest::qWaitForWindowExposed(&dlg));

    QSignalSpy appliedSpy(&dlg, &SettingsDialog::configApplied);

    dlg.motionIntensitySlider()->setValue(10);
    dlg.chromeOpacitySlider()->setValue(55);
    const int transIdx =
        findComboDataIndex(dlg.backdropCombo(), static_cast<int>(ExportBackdropMode::Transparent));
    dlg.backdropCombo()->setCurrentIndex(transIdx);
    dlg.geminiKeyEdit()->setText(QStringLiteral("unsaved-secret"));
    QVERIFY(dlg.attemptBindKeySequence(ActionId::ToggleGhost, QKeySequence(QStringLiteral("K"))));

    QTest::mouseClick(dlg.cancelButton(), Qt::LeftButton);
    QCOMPARE(appliedSpy.count(), 0);
    QCOMPARE(cfg, originalCfg);
    QCOMPARE(keybinds.binding(ActionId::ToggleGhost), originalGhostSeq);
}

void TestSettingsDialog::testKeybindingRecorderWarnsOnOmarchyConflict()
{
    AppConfig cfg;
    KeybindManager keybinds;
    OmarchyTheme theme;
    ProviderRegistry providers;

    SettingsDialog dlg(cfg, keybinds, theme, providers);
    dlg.show();
    QVERIFY(QTest::qWaitForWindowExposed(&dlg));
    dlg.tabWidget()->setCurrentIndex(3);

    QVERIFY(!dlg.isConflictBannerVisible());

    KeyRecorderButton* ghostBtn = dlg.keyRecorderButton(ActionId::ToggleGhost);
    QVERIFY(ghostBtn != nullptr);
    QCOMPARE(ghostBtn->sequence(), QKeySequence(QStringLiteral("G")));

    // Escape cancels recording cleanly without closing dialog or altering binding
    QTest::mouseClick(ghostBtn, Qt::LeftButton);
    QVERIFY(ghostBtn->isRecording());
    QTest::keyClick(ghostBtn, Qt::Key_Escape);
    QVERIFY(!ghostBtn->isRecording());
    QVERIFY(dlg.isVisible());
    QCOMPARE(ghostBtn->sequence(), QKeySequence(QStringLiteral("G")));
    QVERIFY(!dlg.isConflictBannerVisible());

    // Record `Print` -> Omarchy screenshot conflict -> warning visible & binding rejected
    QTest::mouseClick(ghostBtn, Qt::LeftButton);
    QVERIFY(ghostBtn->isRecording());
    QTest::keyClick(ghostBtn, Qt::Key_Print);
    QVERIFY(!ghostBtn->isRecording());
    QVERIFY(dlg.isConflictBannerVisible());
    QVERIFY(dlg.conflictBannerText().contains(QStringLiteral("Print"), Qt::CaseInsensitive)
            || dlg.conflictBannerText().contains(QStringLiteral("Omarchy"), Qt::CaseInsensitive));
    QCOMPARE(ghostBtn->sequence(), QKeySequence(QStringLiteral("G")));
    QVERIFY(!dlg.swapReassignButton()->isVisible());

    // Record `Meta+Ctrl+C` -> Omarchy color picker conflict -> warning visible & binding rejected
    QTest::mouseClick(ghostBtn, Qt::LeftButton);
    QVERIFY(ghostBtn->isRecording());
    QTest::keyClick(ghostBtn, Qt::Key_C, Qt::MetaModifier | Qt::ControlModifier);
    QVERIFY(!ghostBtn->isRecording());
    QVERIFY(dlg.isConflictBannerVisible());
    QVERIFY(dlg.conflictBannerText().contains(QStringLiteral("Omarchy"), Qt::CaseInsensitive));
    QCOMPARE(ghostBtn->sequence(), QKeySequence(QStringLiteral("G")));
    QVERIFY(!dlg.swapReassignButton()->isVisible());

    // Internal conflict: try assigning `P` (TogglePin) -> warns and offers Swap / Reassign
    QTest::mouseClick(ghostBtn, Qt::LeftButton);
    QVERIFY(ghostBtn->isRecording());
    QTest::keyClick(ghostBtn, Qt::Key_P);
    QVERIFY(dlg.isConflictBannerVisible());
    QVERIFY(dlg.swapReassignButton()->isVisible());
    QCOMPARE(ghostBtn->sequence(), QKeySequence(QStringLiteral("G")));

    // Clicking Swap / Reassign swaps G <-> P cleanly and hides banner
    KeyRecorderButton* pinBtn = dlg.keyRecorderButton(ActionId::TogglePin);
    QVERIFY(pinBtn != nullptr);
    QTest::mouseClick(dlg.swapReassignButton(), Qt::LeftButton);
    QVERIFY(!dlg.isConflictBannerVisible());
    QCOMPARE(ghostBtn->sequence(), QKeySequence(QStringLiteral("P")));
    QCOMPARE(pinBtn->sequence(), QKeySequence(QStringLiteral("G")));

    // Reset to Defaults restores G and P
    QTest::mouseClick(dlg.resetKeybindsButton(), Qt::LeftButton);
    QCOMPARE(ghostBtn->sequence(), QKeySequence(QStringLiteral("G")));
    QCOMPARE(pinBtn->sequence(), QKeySequence(QStringLiteral("P")));

    // Recording Return does NOT trigger dialog accept; Tab does NOT escape recorder
    QTest::mouseClick(ghostBtn, Qt::LeftButton);
    QVERIFY(ghostBtn->isRecording());
    QTest::keyClick(ghostBtn, Qt::Key_Return);
    QVERIFY(dlg.isVisible());
    QVERIFY(!ghostBtn->isRecording());
    QVERIFY(dlg.isConflictBannerVisible()); // Return collides internally with ApplyCuts

    QTest::mouseClick(ghostBtn, Qt::LeftButton);
    QVERIFY(ghostBtn->isRecording());
    QTest::keyClick(ghostBtn, Qt::Key_Tab);
    QVERIFY(!ghostBtn->isRecording());
    QVERIFY(dlg.isConflictBannerVisible()); // Tab collides internally with ToggleLayer

    // Binding clean K clears conflict banner and binds K
    QTest::mouseClick(ghostBtn, Qt::LeftButton);
    QVERIFY(ghostBtn->isRecording());
    QTest::keyClick(ghostBtn, Qt::Key_K);
    QVERIFY(!ghostBtn->isRecording());
    QVERIFY(!dlg.isConflictBannerVisible());
    QCOMPARE(ghostBtn->sequence(), QKeySequence(QStringLiteral("K")));

    // Search filter narrows visible rows
    dlg.keybindSearchEdit()->setText(QStringLiteral("Ghost"));
    int visibleRows = 0;
    for (int r = 0; r < dlg.keybindsTable()->rowCount(); ++r) {
        if (!dlg.keybindsTable()->isRowHidden(r)) {
            ++visibleRows;
        }
    }
    QVERIFY(visibleRows >= 1 && visibleRows < dlg.keybindsTable()->rowCount());
    dlg.keybindSearchEdit()->clear();

    // Hyprland snippet live preview & one-click copy
    dlg.hyprShortcutEdit()->setText(QStringLiteral("SUPER ALT, D"));
    QVERIFY(dlg.hyprPreviewEdit()->text().contains(QStringLiteral("SUPER ALT, D")));
    QVERIFY(dlg.hyprPreviewEdit()->text().contains(QStringLiteral("omarchy-decoupage-capture")));
    QTest::mouseClick(dlg.copyHyprBindButton(), Qt::LeftButton);
    QCOMPARE(QGuiApplication::clipboard()->text(), dlg.hyprPreviewEdit()->text());

    // Accept -> persists cleanly to KeybindManager and AppConfig
    dlg.accept();
    QCOMPARE(keybinds.binding(ActionId::ToggleGhost), QKeySequence(QStringLiteral("K")));
    QCOMPARE(cfg.keybindings.value(QStringLiteral("toggle_ghost")), QStringLiteral("K"));
    QCOMPARE(cfg.globalHyprShortcut, QStringLiteral("SUPER ALT, D"));
}

void TestSettingsDialog::testAiTabListsDiscoveredOmarchyProviders()
{
    AppConfig cfg;
    KeybindManager keybinds;
    OmarchyTheme theme;
    ProviderRegistry providers;

    providers.setProvidersForTest({
        AiProviderInfo{QStringLiteral("agy"),
                       QStringLiteral("Antigravity (agy)"),
                       QStringLiteral("agy"),
                       QStringLiteral("Installed via Omarchy"),
                       true,
                       true,
                       true,
                       true,
                       {},
                       {}},
        AiProviderInfo{QStringLiteral("claude"),
                       QStringLiteral("Claude"),
                       QStringLiteral("claude"),
                       QStringLiteral("Signed in (Max 20x)"),
                       true,
                       true,
                       false,
                       true,
                       {},
                       {}},
        AiProviderInfo{QStringLiteral("codex"),
                       QStringLiteral("Codex"),
                       QStringLiteral("codex"),
                       QStringLiteral("Signed in (Prolite)"),
                       true,
                       true,
                       false,
                       true,
                       {},
                       {}},
        AiProviderInfo{QStringLiteral("gemini"),
                       QStringLiteral("Google Gemini"),
                       QStringLiteral("gemini"),
                       QStringLiteral("API key configured"),
                       true,
                       true,
                       true,
                       true,
                       QStringLiteral("https://generativelanguage.googleapis.com/v1beta"),
                       QStringLiteral("gemini-nano-banana-3")},
    });

    SettingsDialog dlg(cfg, keybinds, theme, providers);
    dlg.show();
    QVERIFY(QTest::qWaitForWindowExposed(&dlg));
    dlg.tabWidget()->setCurrentIndex(2);

    // Table lists all 4 injected providers
    QCOMPARE(dlg.providersTable()->rowCount(), 4);

    // Auto-Slicer dropdown has Auto + 4 AutoSlice providers
    QComboBox* slicerCombo = dlg.autoSlicerCombo();
    QCOMPARE(slicerCombo->count(), 5);
    QCOMPARE(slicerCombo->itemData(0).toString(), QStringLiteral("auto"));
    QVERIFY(findComboDataIndex(slicerCombo, QStringLiteral("agy")) > 0);
    QVERIFY(findComboDataIndex(slicerCombo, QStringLiteral("claude")) > 0);
    QVERIFY(findComboDataIndex(slicerCombo, QStringLiteral("codex")) > 0);
    QVERIFY(findComboDataIndex(slicerCombo, QStringLiteral("gemini")) > 0);

    // Chunk Fill dropdown has Auto + 4 ChunkFill providers with Raster / UI-SVG tags
    QComboBox* fillCombo = dlg.chunkFillCombo();
    QCOMPARE(fillCombo->count(), 5);
    QCOMPARE(fillCombo->itemData(0).toString(), QStringLiteral("auto"));

    const int agyFillIdx = findComboDataIndex(fillCombo, QStringLiteral("agy"));
    const int claudeFillIdx = findComboDataIndex(fillCombo, QStringLiteral("claude"));
    const int codexFillIdx = findComboDataIndex(fillCombo, QStringLiteral("codex"));
    const int geminiFillIdx = findComboDataIndex(fillCombo, QStringLiteral("gemini"));
    QVERIFY(agyFillIdx > 0 && claudeFillIdx > 0 && codexFillIdx > 0 && geminiFillIdx > 0);

    QVERIFY(fillCombo->itemText(agyFillIdx).contains(QStringLiteral("Raster")));
    QVERIFY(fillCombo->itemText(geminiFillIdx).contains(QStringLiteral("Raster")));
    QVERIFY(fillCombo->itemText(claudeFillIdx).contains(QStringLiteral("SVG")));
    QVERIFY(!fillCombo->itemText(claudeFillIdx).contains(QStringLiteral("Raster")));
    QVERIFY(fillCombo->itemText(codexFillIdx).contains(QStringLiteral("SVG")));
    QVERIFY(!fillCombo->itemText(codexFillIdx).contains(QStringLiteral("Raster")));

    // API key fields default to Password echo mode; Test Provider surfaces status cleanly without key leak
    QCOMPARE(dlg.geminiKeyEdit()->echoMode(), QLineEdit::Password);
    QCOMPARE(dlg.openaiKeyEdit()->echoMode(), QLineEdit::Password);
    QCOMPARE(dlg.openrouterKeyEdit()->echoMode(), QLineEdit::Password);

    // Clicking Test Provider with Gemini selected & empty key reports failure without leaking secrets
    dlg.providersTable()->selectRow(3); // gemini
    QSignalSpy testedSpy(&providers, &ProviderRegistry::providerTested);
    QTest::mouseClick(dlg.testProviderButton(), Qt::LeftButton);
    QVERIFY(testedSpy.wait(2000));
    QVERIFY(dlg.providerTestStatusLabel()->text().contains(QStringLiteral("gemini")));
    QVERIFY(!dlg.providerTestStatusLabel()->text().contains(QStringLiteral("gem-test-key-xyz")));

    // Select providers, enter key and model override, accept
    slicerCombo->setCurrentIndex(findComboDataIndex(slicerCombo, QStringLiteral("claude")));
    fillCombo->setCurrentIndex(findComboDataIndex(fillCombo, QStringLiteral("gemini")));
    dlg.geminiKeyEdit()->setText(QStringLiteral("gem-test-key-xyz"));
    dlg.geminiImageModelEdit()->setText(QStringLiteral("gemini-nano-banana-pro"));
    dlg.accept();

    QCOMPARE(cfg.autoSlicerProviderId, QStringLiteral("claude"));
    QCOMPARE(cfg.chunkFillProviderId, QStringLiteral("gemini"));
    QCOMPARE(cfg.secrets.geminiApiKey, QStringLiteral("gem-test-key-xyz"));
    QCOMPARE(cfg.geminiImageModel, QStringLiteral("gemini-nano-banana-pro"));
}

void TestSettingsDialog::testMainWindowSettingsIntegration()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const StoragePaths paths = makeIsolatedPaths(tmp);

    MainWindow win(paths);
    win.resize(1200, 760);
    win.show();
    QVERIFY(QTest::qWaitForWindowExposed(&win));

    QToolButton* settingsBtn = win.actionButton(ActionId::OpenSettings);
    QVERIFY(settingsBtn != nullptr);

    bool sawDialog = false;
    QTimer::singleShot(0, &win, [&]() {
        SettingsDialog* dlg = nullptr;
        for (QWidget* w : QApplication::topLevelWidgets()) {
            dlg = qobject_cast<SettingsDialog*>(w);
            if (dlg && dlg->isVisible()) {
                break;
            }
        }
        if (!dlg) {
            return;
        }
        sawDialog = true;
        dlg->motionIntensitySlider()->setValue(45);
        QTest::mouseClick(dlg->applyButton(), Qt::LeftButton);
        QVERIFY(dlg->isVisible());
        QCOMPARE(win.config().motionIntensity, 45);
        QCOMPARE(win.canvas()->animator()->intensity(), 45);

        dlg->motionIntensitySlider()->setValue(25);
        dlg->chromeOpacitySlider()->setValue(82);
        dlg->geminiKeyEdit()->setText(QStringLiteral("mw-secret-999"));
        QVERIFY(dlg->attemptBindKeySequence(ActionId::ToggleGhost, QKeySequence(QStringLiteral("K"))));
        QTest::mouseClick(dlg->okButton(), Qt::LeftButton);
    });

    QTest::mouseClick(settingsBtn, Qt::LeftButton);
    QVERIFY(sawDialog);

    QCOMPARE(win.config().motionIntensity, 25);
    QCOMPARE(win.canvas()->animator()->intensity(), 25);
    QVERIFY(qAbs(win.config().chromeOpacity - 0.82) < 0.005);
    QCOMPARE(win.keybinds().binding(ActionId::ToggleGhost), QKeySequence(QStringLiteral("K")));
    QVERIFY(win.actionButton(ActionId::ToggleGhost)->toolTip().contains(QStringLiteral("(K)")));

    QVERIFY(QFileInfo::exists(paths.configPath));
    QVERIFY(QFileInfo::exists(paths.secretsPath));

    struct stat st {};
    QCOMPARE(::stat(QFile::encodeName(paths.secretsPath).constData(), &st), 0);
    QCOMPARE(static_cast<int>(st.st_mode & 0777), 0600);

    QFile cfgFile(paths.configPath);
    QVERIFY(cfgFile.open(QIODevice::ReadOnly));
    QVERIFY(!cfgFile.readAll().contains("mw-secret-999"));
}

QTEST_MAIN(TestSettingsDialog)
#include "test_settings_dialog.moc"
