#pragma once

#include "ai/AutoSlicerWorker.h"
#include "ai/ChunkFillWorker.h"
#include "ai/ProviderRegistry.h"
#include "core/SessionStore.h"
#include "core/UndoCommands.h"
#include "settings/AppConfig.h"
#include "settings/KeybindManager.h"
#include "theme/OmarchyTheme.h"
#include "ui/CanvasView.h"

#include <QMainWindow>
#include <QMap>
#include <QPointer>
#include <QRect>
#include <QString>
#include <QTimer>
#include <QUndoStack>
#include <QVector>

#include <functional>

class AiPromptPopup;
class QAbstractButton;
class QButtonGroup;
class QCheckBox;
class QCloseEvent;
class QDialog;
class QEvent;
class QFrame;
class QHBoxLayout;
class QKeyEvent;
class QLabel;
class QMenu;
class QProcess;
class QPushButton;
class QScrollArea;
class QShortcut;
class QSlider;
class QToolButton;
class QVBoxLayout;

struct StoragePaths {
    QString configPath;
    QString secretsPath;
    QString sessionsDir;
    QString recentPath;

    static StoragePaths defaults();
};

class MainWindow : public QMainWindow {
    Q_OBJECT

public:
    explicit MainWindow(const StoragePaths& paths = {}, QWidget* parent = nullptr);
    ~MainWindow() override;

    bool openImageFile(const QString& pngPath, const QString& titleOverride = {});
    bool openSessionDir(const QString& decoupageDir);
    bool openFromClipboard();
    void startInAppCapture(CaptureMode mode);
    void setCaptureHelperOverrideForTest(const QString& helperPath);
    bool saveCurrentSession();
    bool saveSessionAs(const QString& decoupageDir);

    QString quickExportToDefaultFolder();
    bool exportSingleImageTo(const QString& pngPath);
    bool exportSlicesTo(const QString& dirPath);
    bool copyAssembledImageToClipboard();
    bool copyImageAndClose();
    bool quickExportAndClose();
    void copyNotesToClipboard();

    bool triggerAction(ActionId action);
    QString saveRevision(const QString& name = {});
    bool switchToRevision(const QString& revisionId);
    bool deleteRevisionById(const QString& revisionId);
    ChunkFillRequest buildChunkFillRequest(int targetChunkId,
                                           const QRect& canvasRect,
                                           const QRect& localSubRect,
                                           const QString& prompt) const;

    virtual void openSettingsDialog();
    void setSettingsDialogHook(std::function<void()> hook);
    void openHelpGuideDialog();
    QDialog* createHelpGuideDialog(QWidget* parent = nullptr);
    QDialog* createScrollCaptureGuideDialog(QCheckBox** outDontShowAgain = nullptr,
                                            QWidget* parent = nullptr);
    void applyConfigChanges();

    // Accessors for tests and downstream modules
    CanvasView* canvas() const { return m_canvas; }
    const SessionData& session() const { return m_session; }
    const DocumentState& documentState() const { return m_docState; }
    QUndoStack* undoStack() const { return m_undoStack; }
    AppConfig& config() { return m_config; }
    const AppConfig& config() const { return m_config; }
    OmarchyTheme& theme() { return m_theme; }
    const OmarchyTheme& theme() const { return m_theme; }
    KeybindManager& keybinds() { return m_keybinds; }
    const KeybindManager& keybinds() const { return m_keybinds; }
    ProviderRegistry* providerRegistry() const { return m_providerRegistry; }
    AiPromptPopup* aiPromptPopup() const { return m_aiPopup; }

    QToolButton* actionButton(ActionId action) const;
    QToolButton* chunksLayerButton() const { return m_chunksLayerBtn; }
    QToolButton* markupLayerButton() const { return m_markupLayerBtn; }
    QPushButton* stagingTrayCardButton(int chunkId) const;
    QToolButton* workingDraftButton() const { return m_workingDraftBtn; }
    QToolButton* revisionButton(const QString& revisionId) const;
    QPushButton* saveRevisionButton() const { return m_saveRevisionBtn; }
    QToolButton* exportButton() const { return m_exportBtn; }
    QToolButton* helpButton() const { return m_helpBtn; }
    QToolButton* closeButton() const { return m_closeBtn; }
    QSlider* opacitySlider() const { return m_opacitySlider; }
    void reportErrorStatusForTest(const QString& rawError);

protected:
    void closeEvent(QCloseEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    struct IconBinding {
        QPointer<QAbstractButton> button;
        QString iconName;
        int px = 18;
        bool useAccentWhenChecked = true;
    };

    static StoragePaths resolveStoragePaths(const StoragePaths& paths);
    ThemePalette effectivePalette() const;
    QColor effectiveAccentOverride() const;

    void buildUi();
    QWidget* buildHeaderBar();
    QWidget* buildLeftToolbars();
    QWidget* buildRightDock();
    QWidget* buildRevisionsFooter();
    QFrame* buildWelcomeOverlay();
    QString resolveCaptureHelperPath() const;

    QToolButton* makeToolActionButton(ActionId action,
                                        const QString& iconName,
                                        const QString& label,
                                        bool checkable,
                                        bool isMarkupGroup,
                                        int iconPx = 18);
    void registerWindowShortcuts();
    void refreshShortcutsAndTooltips();
    void showContextualToolHint(EditorTool tool);
    bool confirmScrollCaptureGuide();
    void applyThemeAndIcons();
    void refreshLayerPanelStyles();
    void refreshAllIcons();

    void syncLayerAndToolButtons();
    void syncCutModeButton();
    void syncActionEnablement();
    void refreshHeaderSessionInfo();
    void refreshStagingTray();
    void refreshChunkInspector();
    void refreshRevisionsStrip();
    void refreshZoomLabel();
    void refreshWelcomeOverlay();

    void populateRecentMenu();
    void openImageDialog();
    void openSessionDialog();
    void saveSessionAsDialog();
    void exportSingleImageDialog();
    void exportSlicesDialog();

    void onDocumentMutated();
    void onUndoIndexChanged(int idx);
    void syncAfterExternalStateChange();
    bool currentStateMatchesViewedRevision() const;
    DocumentState deserializeRevisionState(const LayoutRevision& rev) const;

    void unstageChunkFromTray(int chunkId);
    void commitInspectorOpacity(qreal opacity);

    void onAiAutoSliceRequested();
    void onAiPromptRequested(int targetChunkId, const QRect& canvasRect, const QRect& localSubRect);
    void onAiPromptSubmitted(const QString& prompt, const QString& providerId);
    void onAutoSlicerFinished(const AutoSliceProposal& proposal);
    void onAutoSlicerFailed(const QString& error);
    void onChunkFillFinished(const ChunkFillResult& result);
    void onChunkFillFailed(const QString& error);

    void showStatusHint(const QString& text, bool isError = false, const QString& fullCopyText = {});
    void flashButtonLabel(QToolButton* btn,
                          const QString& flashText,
                          const QString& restoreText,
                          int durationMs = 1800);
    void copyTextToClipboard(const QString& text) const;
    void cancelPendingSessionWork();
    void closeActiveSessionAndReleaseLock(bool flushSave);
    void bindLoadedSession(SessionData loaded);
    QImage renderPreviewThumbnail() const;
    QString expandUserPath(const QString& rawPath) const;

    StoragePaths m_paths;
    AppConfig m_config;
    KeybindManager m_keybinds;
    OmarchyTheme m_theme;

    SessionData m_session;
    DocumentState m_docState;
    QUndoStack* m_undoStack = nullptr;

    ProviderRegistry* m_providerRegistry = nullptr;
    AutoSlicerWorker* m_autoSlicerWorker = nullptr;
    ChunkFillWorker* m_chunkFillWorker = nullptr;

    QTimer m_autoSaveTimer;
    bool m_destroying = false;
    bool m_updatingInspector = false;
    bool m_rightDockCollapsed = false;
    std::function<void()> m_settingsDialogHook;

    // Header bar widgets
    QFrame* m_headerFrame = nullptr;
    QFrame* m_layerPillFrame = nullptr;
    QButtonGroup* m_layerBtnGroup = nullptr;
    QToolButton* m_chunksLayerBtn = nullptr;
    QToolButton* m_markupLayerBtn = nullptr;
    QLabel* m_sessionTitleLabel = nullptr;
    QLabel* m_dirtyDotLabel = nullptr;
    QToolButton* m_recentBtn = nullptr;
    QMenu* m_recentMenu = nullptr;
    QToolButton* m_undoBtn = nullptr;
    QToolButton* m_redoBtn = nullptr;
    QToolButton* m_copyImageBtn = nullptr;
    QMenu* m_copyMenu = nullptr;
    QAction* m_copyAndCloseAction = nullptr;
    QToolButton* m_copyNotesBtn = nullptr;
    QToolButton* m_exportBtn = nullptr;
    QMenu* m_exportMenu = nullptr;
    QAction* m_exportQuickAction = nullptr;
    QAction* m_exportQuickAndCloseAction = nullptr;
    QAction* m_exportAsAction = nullptr;
    QAction* m_exportSlicesAction = nullptr;
    QToolButton* m_helpBtn = nullptr;
    QToolButton* m_settingsBtn = nullptr;
    QToolButton* m_closeBtn = nullptr;

    // Left split toolbar panels
    QScrollArea* m_leftScroll = nullptr;
    QFrame* m_chunksCard = nullptr;
    QFrame* m_markupCard = nullptr;
    QMap<ActionId, QToolButton*> m_actionButtons;
    QVector<QPushButton*> m_swatchButtons;
    QVector<QColor> m_swatchColors;
    QSlider* m_strokeSlider = nullptr;
    QLabel* m_strokeValueLabel = nullptr;
    QToolButton* m_fillToggleBtn = nullptr;

    // Central canvas & overlays
    CanvasView* m_canvas = nullptr;
    AiPromptPopup* m_aiPopup = nullptr;
    QFrame* m_emptyCanvasBanner = nullptr;

    // In-app capture runner
    QPointer<QProcess> m_captureProc;
    QString m_captureHelperOverride;
    QVector<QToolButton*> m_captureButtons;
    QString m_pendingCaptureTitlePrefix;
    bool m_captureHidWindow = false;

    // Right collapsible dock (Staging Tray + Chunk Inspector)
    QFrame* m_rightDockFrame = nullptr;
    QWidget* m_rightDockContent = nullptr;
    QToolButton* m_dockCollapseBtn = nullptr;
    QLabel* m_stagingHeaderLabel = nullptr;
    QVBoxLayout* m_stagingCardsLayout = nullptr;
    QLabel* m_stagingEmptyLabel = nullptr;
    QMap<int, QPushButton*> m_stagingCardButtons;

    QLabel* m_inspectorTargetLabel = nullptr;
    QSlider* m_opacitySlider = nullptr;
    QLabel* m_opacityValueLabel = nullptr;
    QToolButton* m_prevVariantBtn = nullptr;
    QLabel* m_variantValueLabel = nullptr;
    QToolButton* m_nextVariantBtn = nullptr;
    QToolButton* m_regenVariantBtn = nullptr;
    QToolButton* m_inspectorPinBtn = nullptr;
    QToolButton* m_inspectorGhostBtn = nullptr;
    QToolButton* m_inspectorGroupBtn = nullptr;
    QToolButton* m_inspectorResetBtn = nullptr;
    int m_inspectorOpacityBeforeDrag = 100;

    // Bottom Revisions Strip & Status/Zoom Bar
    QFrame* m_footerFrame = nullptr;
    QLabel* m_revisionsIconLabel = nullptr;
    QButtonGroup* m_revisionBtnGroup = nullptr;
    QToolButton* m_workingDraftBtn = nullptr;
    QWidget* m_revisionsContainer = nullptr;
    QHBoxLayout* m_revisionsLayout = nullptr;
    QMap<QString, QToolButton*> m_revisionButtons;
    QPushButton* m_saveRevisionBtn = nullptr;
    QLabel* m_statusHintLabel = nullptr;
    QToolButton* m_copyErrorBtn = nullptr;
    QToolButton* m_dismissErrorBtn = nullptr;
    QString m_lastErrorCopyText;
    bool m_statusIsError = false;
    QLabel* m_zoomLabel = nullptr;

    QVector<IconBinding> m_iconBindings;
    QVector<QShortcut*> m_windowShortcuts;
};
