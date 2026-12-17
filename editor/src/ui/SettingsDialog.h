#pragma once

#include "ai/ProviderRegistry.h"
#include "settings/AppConfig.h"
#include "settings/KeybindManager.h"
#include "theme/OmarchyTheme.h"

#include <QDialog>
#include <QKeySequence>
#include <QMap>
#include <QPointer>
#include <QPushButton>
#include <QString>
#include <QVector>
#include <QWidget>

class QCheckBox;
class QComboBox;
class QEvent;
class QFocusEvent;
class QFrame;
class QKeyEvent;
class QLabel;
class QLineEdit;
class QPaintEvent;
class QSlider;
class QSpinBox;
class QTabWidget;
class QTableWidget;
class QToolButton;
class SpringAnimator;

class KeyRecorderButton : public QPushButton {
    Q_OBJECT

public:
    explicit KeyRecorderButton(QWidget* parent = nullptr);

    QKeySequence sequence() const { return m_sequence; }
    void setSequence(const QKeySequence& seq);

    bool isRecording() const { return m_recording; }
    void startRecording();
    void cancelRecording();

signals:
    void sequenceCaptured(const QKeySequence& seq);
    void recordingChanged(bool recording);

protected:
    bool event(QEvent* event) override;
    void focusOutEvent(QFocusEvent* event) override;

private:
    void updateVisualState();
    bool handleKeyPress(QKeyEvent* keyEvent);

    QKeySequence m_sequence;
    bool m_recording = false;
};

class WigglePreviewWidget : public QWidget {
    Q_OBJECT

public:
    explicit WigglePreviewWidget(QWidget* parent = nullptr);

    void setThemePalette(const ThemePalette& palette);
    void setIntensity(int percent);
    void triggerWiggle();

    SpringAnimator* animator() const { return m_animator; }

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    QRect tileRectForSide(bool rightSide) const;

    SpringAnimator* m_animator = nullptr;
    ThemePalette m_palette;
    bool m_atRight = false;
};

class SettingsDialog : public QDialog {
    Q_OBJECT

public:
    SettingsDialog(AppConfig& config,
                   KeybindManager& keybinds,
                   OmarchyTheme& theme,
                   ProviderRegistry& providers,
                   QWidget* parent = nullptr);
    ~SettingsDialog() override;

    void accept() override;

    QTabWidget* tabWidget() const { return m_tabs; }

    // Tab 1: General & Export
    QLineEdit* exportDirEdit() const { return m_exportDirEdit; }
    QLineEdit* filenameTemplateEdit() const { return m_filenameTemplateEdit; }
    QComboBox* backdropCombo() const { return m_backdropCombo; }
    QComboBox* boundsCombo() const { return m_boundsCombo; }
    QCheckBox* strictCropCheck() const { return m_strictCropCheck; }
    QSpinBox* exportMarginSpin() const { return m_exportMarginSpin; }
    QCheckBox* includeMarkupCheck() const { return m_includeMarkupCheck; }
    QCheckBox* includeGhostsCheck() const { return m_includeGhostsCheck; }
    QCheckBox* includeDiffOutlinesCheck() const { return m_includeDiffOutlinesCheck; }
    QCheckBox* autoCopyCheck() const { return m_autoCopyCheck; }
    QComboBox* captureModeCombo() const { return m_captureModeCombo; }
    QComboBox* globalActionCombo() const { return m_globalActionCombo; }
    QSpinBox* maxSessionsSpin() const { return m_maxSessionsSpin; }

    // Tab 2: Appearance & Motion
    QCheckBox* followThemeCheck() const { return m_followThemeCheck; }
    QLabel* detectedThemeBadge() const { return m_detectedThemeBadge; }
    QLineEdit* customAccentEdit() const { return m_customAccentEdit; }
    QSlider* chromeOpacitySlider() const { return m_chromeOpacitySlider; }
    QSlider* ghostOpacitySlider() const { return m_ghostOpacitySlider; }
    QSlider* diffOutlineOpacitySlider() const { return m_diffOutlineOpacitySlider; }
    QSlider* snapThresholdSlider() const { return m_snapThresholdSlider; }
    QSlider* nudgeStepSlider() const { return m_nudgeStepSlider; }
    QSlider* motionIntensitySlider() const { return m_motionIntensitySlider; }
    QPushButton* testWiggleButton() const { return m_testWiggleBtn; }
    WigglePreviewWidget* wigglePreviewWidget() const { return m_wigglePreview; }
    SpringAnimator* wigglePreviewAnimator() const;

    // Tab 3: AI Agents & Models
    QTableWidget* providersTable() const { return m_providersTable; }
    QComboBox* autoSlicerCombo() const { return m_autoSlicerCombo; }
    QComboBox* chunkFillCombo() const { return m_chunkFillCombo; }
    QPushButton* refreshProvidersButton() const { return m_refreshProvidersBtn; }
    QPushButton* testProviderButton() const { return m_testProviderBtn; }
    QLabel* providerTestStatusLabel() const { return m_providerTestLabel; }
    QLineEdit* geminiKeyEdit() const { return m_geminiKeyEdit; }
    QLineEdit* openaiKeyEdit() const { return m_openaiKeyEdit; }
    QLineEdit* openrouterKeyEdit() const { return m_openrouterKeyEdit; }
    QLineEdit* geminiImageModelEdit() const { return m_geminiImageModelEdit; }
    QLineEdit* geminiVisionModelEdit() const { return m_geminiVisionModelEdit; }
    QLineEdit* openaiImageModelEdit() const { return m_openaiImageModelEdit; }

    // Tab 4: Keybindings
    QLineEdit* keybindSearchEdit() const { return m_keySearchEdit; }
    QTableWidget* keybindsTable() const { return m_keybindsTable; }
    KeyRecorderButton* keyRecorderButton(ActionId id) const;
    bool attemptBindKeySequence(ActionId id, const QKeySequence& seq);
    bool isConflictBannerVisible() const;
    QString conflictBannerText() const;
    QPushButton* swapReassignButton() const { return m_swapReassignBtn; }
    QPushButton* resetKeybindsButton() const { return m_resetKeybindsBtn; }
    QLineEdit* hyprShortcutEdit() const { return m_hyprShortcutEdit; }
    QLineEdit* hyprPreviewEdit() const { return m_hyprPreviewEdit; }
    QPushButton* copyHyprBindButton() const { return m_copyHyprBindBtn; }

    // Dialog buttons
    QPushButton* applyButton() const { return m_applyBtn; }
    QPushButton* okButton() const { return m_okBtn; }
    QPushButton* cancelButton() const { return m_cancelBtn; }

signals:
    void configApplied();

private:
    struct PendingConflict {
        bool active = false;
        ActionId targetAction = ActionId::ToggleGhost;
        QKeySequence desiredSequence;
        QString conflictingActionKey;
    };

    void buildUi();
    QWidget* buildGeneralTab();
    QWidget* buildAppearanceTab();
    QWidget* buildAiTab();
    QWidget* buildKeybindingsTab();

    void loadUiFromDraft();
    void syncDraftFromUi();
    void applyChanges();

    void populateProviders(const QVector<AiProviderInfo>& providers);
    void updateDetectedThemeBadge();
    void updateAccentSwatch();
    void applyThemeStyling();

    void applyKeybindFilter(const QString& filterText);
    void refreshKeybindTableButtons();
    void updateHyprlandPreview();
    void showConflictBanner(const QString& message, bool isOmarchyReserved, const PendingConflict& pending);
    void hideConflictBanner();
    void resolvePendingSwap();

    ThemePalette effectivePreviewPalette() const;
    QColor effectiveAccentColor() const;

    AppConfig& m_liveConfig;
    KeybindManager& m_liveKeybinds;
    OmarchyTheme& m_theme;
    ProviderRegistry& m_providers;

    AppConfig m_draftConfig;
    KeybindManager m_draftKeybinds;
    QVector<AiProviderInfo> m_cachedProviders;
    PendingConflict m_pendingConflict;
    QPointer<KeyRecorderButton> m_activeRecorder;

    QTabWidget* m_tabs = nullptr;

    // Tab 1 controls
    QLineEdit* m_exportDirEdit = nullptr;
    QPushButton* m_browseExportDirBtn = nullptr;
    QLineEdit* m_filenameTemplateEdit = nullptr;
    QComboBox* m_backdropCombo = nullptr;
    QComboBox* m_boundsCombo = nullptr;
    QCheckBox* m_strictCropCheck = nullptr;
    QSpinBox* m_exportMarginSpin = nullptr;
    QCheckBox* m_includeMarkupCheck = nullptr;
    QCheckBox* m_includeGhostsCheck = nullptr;
    QCheckBox* m_includeDiffOutlinesCheck = nullptr;
    QCheckBox* m_autoCopyCheck = nullptr;
    QComboBox* m_captureModeCombo = nullptr;
    QComboBox* m_globalActionCombo = nullptr;
    QSpinBox* m_maxSessionsSpin = nullptr;

    // Tab 2 controls
    QCheckBox* m_followThemeCheck = nullptr;
    QLabel* m_detectedThemeBadge = nullptr;
    QLineEdit* m_customAccentEdit = nullptr;
    QPushButton* m_accentSwatchBtn = nullptr;
    QPushButton* m_accentClearBtn = nullptr;
    QSlider* m_chromeOpacitySlider = nullptr;
    QSlider* m_ghostOpacitySlider = nullptr;
    QSlider* m_diffOutlineOpacitySlider = nullptr;
    QSlider* m_snapThresholdSlider = nullptr;
    QSlider* m_nudgeStepSlider = nullptr;
    QSlider* m_motionIntensitySlider = nullptr;
    WigglePreviewWidget* m_wigglePreview = nullptr;
    QPushButton* m_testWiggleBtn = nullptr;

    // Tab 3 controls
    QTableWidget* m_providersTable = nullptr;
    QPushButton* m_refreshProvidersBtn = nullptr;
    QPushButton* m_testProviderBtn = nullptr;
    QLabel* m_providerTestLabel = nullptr;
    QComboBox* m_autoSlicerCombo = nullptr;
    QComboBox* m_chunkFillCombo = nullptr;
    QLineEdit* m_geminiKeyEdit = nullptr;
    QLineEdit* m_openaiKeyEdit = nullptr;
    QLineEdit* m_openrouterKeyEdit = nullptr;
    QLineEdit* m_geminiImageModelEdit = nullptr;
    QLineEdit* m_geminiVisionModelEdit = nullptr;
    QLineEdit* m_openaiImageModelEdit = nullptr;

    // Tab 4 controls
    QFrame* m_conflictBanner = nullptr;
    QLabel* m_conflictBannerLabel = nullptr;
    QPushButton* m_swapReassignBtn = nullptr;
    QPushButton* m_dismissConflictBtn = nullptr;
    QLineEdit* m_keySearchEdit = nullptr;
    QPushButton* m_resetKeybindsBtn = nullptr;
    QTableWidget* m_keybindsTable = nullptr;
    QMap<ActionId, KeyRecorderButton*> m_recorderButtons;
    QMap<ActionId, int> m_actionRows;
    QLineEdit* m_hyprShortcutEdit = nullptr;
    QLineEdit* m_hyprPreviewEdit = nullptr;
    QPushButton* m_copyHyprBindBtn = nullptr;

    // Footer buttons
    QPushButton* m_applyBtn = nullptr;
    QPushButton* m_cancelBtn = nullptr;
    QPushButton* m_okBtn = nullptr;
};
