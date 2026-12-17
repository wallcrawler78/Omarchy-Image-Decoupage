#include "ui/MainWindow.h"

#include "core/Exporter.h"
#include "theme/IconLoader.h"
#include "ui/AiPromptPopup.h"
#include "ui/SettingsDialog.h"
#include "ui/SpringAnimator.h"

#include <QAbstractButton>
#include <QAction>
#include <QApplication>
#include <QBuffer>
#include <QButtonGroup>
#include <QCheckBox>
#include <QClipboard>
#include <QCloseEvent>
#include <QDateTime>
#include <QDialog>
#include <QDir>
#include <QEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QFrame>
#include <QGridLayout>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPainter>
#include <QPixmap>
#include <QProcess>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollArea>
#include <QShortcut>
#include <QSlider>
#include <QStandardPaths>
#include <QStyle>
#include <QTabWidget>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <memory>

namespace {

bool isHeadlessOffscreen()
{
    return qEnvironmentVariable("QT_QPA_PLATFORM") == QLatin1String("offscreen")
        || QGuiApplication::platformName() == QLatin1String("offscreen");
}

bool variantsMatchIgnoringAssetHash(const ChunkVariant& a, const ChunkVariant& b)
{
    if (a.id != b.id || a.prompt != b.prompt || a.provider != b.provider
        || a.subRegion != b.subRegion || a.image.size() != b.image.size()) {
        return false;
    }
    if (a.image.isNull() && b.image.isNull()) {
        return true;
    }
    return a.image == b.image
        || a.image.convertToFormat(QImage::Format_ARGB32)
            == b.image.convertToFormat(QImage::Format_ARGB32);
}

bool chunksMatchIgnoringAssetHash(const Chunk& a, const Chunk& b)
{
    if (a.id != b.id || a.originalRect != b.originalRect || a.pos != b.pos || a.size != b.size
        || !qFuzzyCompare(1.0 + a.opacity, 1.0 + b.opacity) || a.pinned != b.pinned
        || a.ghosted != b.ghosted || a.staged != b.staged || a.groupId != b.groupId
        || a.isAiCreated != b.isAiCreated || a.activeVariant != b.activeVariant
        || a.variants.size() != b.variants.size()) {
        return false;
    }
    for (int i = 0; i < a.variants.size(); ++i) {
        if (!variantsMatchIgnoringAssetHash(a.variants[i], b.variants[i])) {
            return false;
        }
    }
    return true;
}

bool statesMatchIgnoringRevisionId(const DocumentState& a, const DocumentState& b)
{
    if (a.slicedPhase != b.slicedPhase || !(a.sliceGraph == b.sliceGraph)
        || !(a.markup == b.markup)
        || a.chunks.deletedOriginalRects() != b.chunks.deletedOriginalRects()
        || a.chunks.chunks().size() != b.chunks.chunks().size()) {
        return false;
    }
    const auto& ca = a.chunks.chunks();
    const auto& cb = b.chunks.chunks();
    for (int i = 0; i < ca.size(); ++i) {
        if (!chunksMatchIgnoringAssetHash(ca[i], cb[i])) {
            return false;
        }
    }
    return true;
}

QFrame* makeHairline(QFrame::Shape shape, QWidget* parent)
{
    auto* line = new QFrame(parent);
    line->setFrameShape(shape);
    line->setFrameShadow(QFrame::Plain);
    if (shape == QFrame::VLine) {
        line->setFixedWidth(1);
    } else {
        line->setFixedHeight(1);
    }
    return line;
}

QString sanitizeFilenameStem(const QString& raw)
{
    QString s = raw.trimmed();
    static const QRegularExpression invalidRe(QStringLiteral("[^A-Za-z0-9._-]+"));
    s.replace(invalidRe, QStringLiteral("_"));
    while (s.startsWith(QLatin1Char('_'))) {
        s.remove(0, 1);
    }
    while (s.endsWith(QLatin1Char('_'))) {
        s.chop(1);
    }
    return s.isEmpty() ? QStringLiteral("decoupage") : s;
}

QImage buildMaskImage(QSize size, const QRect& targetRect)
{
    if (!size.isValid() || size.width() <= 0 || size.height() <= 0) {
        return {};
    }
    QImage mask(size, QImage::Format_ARGB32);
    mask.fill(Qt::black);
    const QRect clipped = targetRect.intersected(QRect(QPoint(0, 0), size));
    if (!clipped.isEmpty()) {
        QPainter p(&mask);
        p.fillRect(clipped, Qt::white);
    }
    return mask;
}

bool hasRevisionId(const SessionData& session, const QString& revisionId)
{
    if (revisionId.isEmpty()) {
        return false;
    }
    for (const LayoutRevision& rev : session.revisions) {
        if (rev.id == revisionId) {
            return true;
        }
    }
    return false;
}

QColor resolveContextBackdropColor(const QImage& source,
                                   const ThemePalette& pal,
                                   const ExportOptions& opts)
{
    const QColor surfaceFallback =
        pal.surface.isValid() ? pal.surface : QColor(0x24, 0x28, 0x3b);
    switch (opts.backdrop) {
    case ExportBackdropMode::Transparent:
        return QColor(0, 0, 0, 0);
    case ExportBackdropMode::SampledPage:
        return Exporter::samplePageBackdrop(source, surfaceFallback);
    case ExportBackdropMode::ThemeSurface:
    case ExportBackdropMode::SubtleHatched:
        return surfaceFallback;
    }
    return surfaceFallback;
}

struct ActionHelpText {
    QString description;
    QString tip;
};

QString formatRichToolTip(const QString& title,
                          const QString& shortcut,
                          const QString& description,
                          const QString& tip = {})
{
    const QString shortcutHtml = shortcut.isEmpty()
        ? QString()
        : QStringLiteral("&nbsp;&nbsp;<code>(%1)</code>").arg(shortcut.toHtmlEscaped());
    const QString descHtml = description.isEmpty()
        ? QString()
        : QStringLiteral("<br/>%1").arg(description.toHtmlEscaped());
    const QString tipHtml = tip.isEmpty()
        ? QString()
        : QStringLiteral("<br/><i>Tip: %1</i>").arg(tip.toHtmlEscaped());

    const bool useWideWrap = (description.size() + tip.size()) > 52;
    if (useWideWrap) {
        return QStringLiteral("<table cellspacing='0' cellpadding='0' width='290'><tr><td>"
                              "<b>%1</b>%2%3%4"
                              "</td></tr></table>")
            .arg(title.toHtmlEscaped(), shortcutHtml, descHtml, tipHtml);
    }
    return QStringLiteral("<b>%1</b>%2%3%4")
        .arg(title.toHtmlEscaped(), shortcutHtml, descHtml, tipHtml);
}

ActionHelpText actionHelpSpec(ActionId action, bool stopCutMode)
{
    switch (action) {
    case ActionId::SelectMove:
        return {QStringLiteral("Select and rearrange sliced chunks like magnetic puzzle pieces—chunks never resize or overlap unless Ghosted."),
                QStringLiteral("Arrow keys slide/leap edge-to-edge · Shift+Arrow swaps · Ctrl+Arrow nudges · Shift+Click selects multiple.")};
    case ActionId::SliceH:
        return {QStringLiteral("Place a horizontal cut line across the screenshot (or re-split an individual chunk after cuts are applied)."),
                QStringLiteral("Click anywhere to drop a cut, drag lines to reposition, then press Enter to apply cuts.")};
    case ActionId::SliceV:
        return {QStringLiteral("Place a vertical cut line across the screenshot (or re-split an individual chunk after cuts are applied)."),
                QStringLiteral("Toggle Cull vs. Stop (T) to decide whether new cuts pass through existing lines or form T-junctions.")};
    case ActionId::ToggleCutMode:
        if (stopCutMode) {
            return {QStringLiteral("Currently in Stop-at-Path mode: new slice lines stop when they meet an existing cut line (clean T-junctions)."),
                    QStringLiteral("Click or press T to switch back to Cull (Pass-Through) mode.")};
        }
        return {QStringLiteral("Currently in Cull (Pass-Through) mode: new slice lines cut all the way across other lines."),
                QStringLiteral("Click or press T to switch to Stop-at-Path mode for T-junction cuts.")};
    case ActionId::SliceEraser:
        return {QStringLiteral("Remove unwanted cut segments during Slice Planning."),
                QStringLiteral("Click a segment between two intersections to remove just that span, or Shift+Click to erase the entire line.")};
    case ActionId::AiAutoSlice:
        return {QStringLiteral("Ask your configured AI vision agent to detect UI sections and propose clean slice lines automatically."),
                QStringLiteral("You can tweak, add, or erase any proposed line before pressing Apply Cuts (Enter).")};
    case ActionId::ApplyCuts:
        return {QStringLiteral("Finalize your planned slice lines and cut the screenshot into independent movable chunks."),
                QStringLiteral("Press Ctrl+Z anytime if you want to step back into Slice Planning.")};
    case ActionId::ToggleGhost:
        return {QStringLiteral("Put the selected chunk in Ghost mode so it can temporarily overlap other chunks while you move it to a new home."),
                QStringLiteral("Press G again to solidify it—it will snap cleanly into the nearest non-overlapping spot.")};
    case ActionId::TogglePin:
        return {QStringLiteral("Pin the selected chunk in place as a solid wall so neighboring slides, swaps, and ripples flow around it."),
                QStringLiteral("Great for locking a header, nav bar, or sidebar while rearranging cards around it.")};
    case ActionId::StageChunk:
        return {QStringLiteral("Park the selected chunk off-canvas in the Staging Tray on the right to clear room while rearranging."),
                QStringLiteral("Click its thumbnail card in the Staging Tray whenever you're ready to drop it back in.")};
    case ActionId::DuplicateChunk:
        return {QStringLiteral("Clone the selected chunk beside itself without overlapping existing pieces."),
                QStringLiteral("Handy for mocking up extra cards, list rows, or toolbar buttons.")};
    case ActionId::DeleteChunk:
        return {QStringLiteral("Remove the selected chunk and leave an empty hole on the canvas."),
                QStringLiteral("Slide another chunk into the hole or use AI Fill / Slot (F) to generate new UI inside it.")};
    case ActionId::EdgeAlignCycle:
        return {QStringLiteral("Cycle the selected chunk's flush alignment (Top/Middle/Bottom or Left/Center/Right) against its touching neighbor."),
                QStringLiteral("Press A repeatedly to step through alignment anchors.")};
    case ActionId::WeldChunks:
        return {QStringLiteral("Merge 2 or more selected touching chunks back into one solid piece (when their combined bounds form a rectangle)."),
                QStringLiteral("Shift+Click touching chunks, then press W to weld them.")};
    case ActionId::RippleBand:
        return {QStringLiteral("Insert or close vertical/horizontal space across an entire row or column of chunks at once."),
                QStringLiteral("Drag on the canvas to push everything below or beside together; press B again to flip Horizontal/Vertical.")};
    case ActionId::ResetChunk:
        return {QStringLiteral("Snap the selected chunk back to its original captured position (pushing or ghosting cleanly if occupied)."),
                {}};
    case ActionId::ToggleDiffOutlines:
        return {QStringLiteral("Show dashed outlines at every moved chunk's original position so changes are obvious at a glance."),
                QStringLiteral("You can optionally include diff outlines on export in Settings.")};
    case ActionId::AiFill:
        return {QStringLiteral("Generate or replace UI inside a selected chunk, or drag an empty hole/slot on the canvas and describe what to build."),
                QStringLiteral("Example prompt: \"insert a gear settings button matching this dark theme\". Use , and . to compare variants.")};
    case ActionId::MarkupSelect:
        return {QStringLiteral("Select, move, or delete annotations on the Markup layer without touching your image chunks."),
                QStringLiteral("Press Delete to remove a selected annotation.")};
    case ActionId::MarkupPencil:
        return {QStringLiteral("Freehand sketch on the Markup layer to circle areas or sketch quick ideas."),
                QStringLiteral("Choosing any markup tool automatically switches to the Markup layer so chunks stay safe.")};
    case ActionId::MarkupArrow:
        return {QStringLiteral("Draw crisp directional callout arrows on the Markup layer to point coding agents at changes."),
                {}};
    case ActionId::MarkupRect:
        return {QStringLiteral("Draw rectangle highlight boxes on the Markup layer."),
                QStringLiteral("Toggle Fill Shapes below for translucent tinted boxes.")};
    case ActionId::MarkupEllipse:
        return {QStringLiteral("Draw circles and ellipses on the Markup layer to highlight buttons or badges."),
                {}};
    case ActionId::MarkupLine:
        return {QStringLiteral("Draw straight divider or guide lines on the Markup layer."),
                {}};
    case ActionId::MarkupText:
        return {QStringLiteral("Click on the canvas to place a crisp text instruction note for your coding agent."),
                {}};
    case ActionId::MarkupBadge:
        return {QStringLiteral("Click to drop auto-numbered callout badges (1, 2, 3…) on the Markup layer."),
                QStringLiteral("Pair numbered badges with Layout Notes so an agent can follow steps in exact order.")};
    case ActionId::MarkupEraser:
        return {QStringLiteral("Click any annotation on the Markup layer to erase it without affecting image chunks."),
                {}};
    case ActionId::SaveSession:
        return {QStringLiteral("Save your current .decoupage session now (sessions also auto-save automatically after edits)."),
                {}};
    case ActionId::SaveRevision:
        return {QStringLiteral("Snapshot the current layout as an immutable Revision so you can compare A/B options later."),
                QStringLiteral("Right-click any revision pill in the footer to rename, update, or delete it.")};
    case ActionId::PrevRevision:
        return {QStringLiteral("Switch to the previous saved Layout Revision."),
                {}};
    case ActionId::NextRevision:
        return {QStringLiteral("Switch to the next saved Layout Revision."),
                {}};
    case ActionId::PrevVariant:
        return {QStringLiteral("Switch the selected chunk to its previous AI-generated variant (or original image)."),
                {}};
    case ActionId::NextVariant:
        return {QStringLiteral("Switch the selected chunk to its next AI-generated variant."),
                {}};
    case ActionId::Undo:
        return {QStringLiteral("Undo the last slice, chunk move, AI fill, or markup edit."),
                {}};
    case ActionId::Redo:
        return {QStringLiteral("Redo the previously undone edit."),
                {}};
    case ActionId::CopyImage:
        return {QStringLiteral("Copy the assembled screenshot (chunks + markup) as a single PNG straight to your clipboard."),
                QStringLiteral("Click the small dropdown arrow (or press Ctrl+Shift+C) for Copy PNG & Close so you can paste straight into your coding agent.")};
    case ActionId::QuickExport:
        return {QStringLiteral("Save the assembled PNG straight to your default export folder (no dialog needed)."),
                QStringLiteral("Click the small dropdown arrow beside Export for Save As… or Export Individual Slices…")};
    case ActionId::ZoomIn:
        return {QStringLiteral("Zoom in on the canvas (you can also use Ctrl+Scroll wheel)."),
                {}};
    case ActionId::ZoomOut:
        return {QStringLiteral("Zoom out to see more of a tall scrolling screenshot (or Ctrl+Scroll wheel)."),
                {}};
    case ActionId::ZoomFit:
        return {QStringLiteral("Fit the entire screenshot cleanly inside the canvas viewport."),
                {}};
    case ActionId::Zoom100:
        return {QStringLiteral("Reset zoom to 100% pixel-for-pixel view."),
                {}};
    case ActionId::OpenSettings:
        return {QStringLiteral("Configure Export folder & backdrop, Motion/Wiggle feel, AI Providers & Models, and Keybindings."),
                {}};
    default:
        return {{}, {}};
    }
}

QString toolStatusHint(EditorTool tool, bool slicedPhase, bool stopCutMode)
{
    switch (tool) {
    case EditorTool::SliceH:
        if (!slicedPhase) {
            return QStringLiteral("H-Slice (%1): Click to place horizontal cut · Drag line to adjust · T toggles Cull/Stop · Enter applies cuts")
                .arg(stopCutMode ? QStringLiteral("Stop-at-Path") : QStringLiteral("Cull"));
        }
        return QStringLiteral("H-Slice (Re-Split): Click inside any chunk to split it horizontally");
    case EditorTool::SliceV:
        if (!slicedPhase) {
            return QStringLiteral("V-Slice (%1): Click to place vertical cut · Drag line to adjust · T toggles Cull/Stop · Enter applies cuts")
                .arg(stopCutMode ? QStringLiteral("Stop-at-Path") : QStringLiteral("Cull"));
        }
        return QStringLiteral("V-Slice (Re-Split): Click inside any chunk to split it vertically");
    case EditorTool::SliceEraser:
        return QStringLiteral("Slice Eraser: Click a cut segment to remove it · Shift+Click removes the full line");
    case EditorTool::SelectMove:
        return slicedPhase
            ? QStringLiteral("Move: Click chunk · Arrows slide/leap · Shift+Arrows swap · Ctrl+Arrows nudge · G Ghost · P Pin · S Stage")
            : QStringLiteral("Move: Switch to H-Slice (H) or V-Slice (V) to plan cuts, then press Enter to cut into chunks");
    case EditorTool::RippleH:
        return QStringLiteral("Ripple H: Drag vertically on the canvas to open or close space across all chunks below · Press B for Ripple V");
    case EditorTool::RippleV:
        return QStringLiteral("Ripple V: Drag horizontally on the canvas to open or close space across all chunks beside · Press B for Ripple H");
    case EditorTool::AiSlot:
        return QStringLiteral("AI Fill / Slot: Click a chunk or drag an empty hole/slot on the canvas to prompt AI generation");
    case EditorTool::MarkupSelect:
        return QStringLiteral("Markup Select: Click an annotation to move it · Delete removes selected · Tab returns to Chunks");
    case EditorTool::MarkupPencil:
        return QStringLiteral("Markup Pencil: Drag to sketch freely on the Markup layer · Tab returns to Chunks");
    case EditorTool::MarkupArrow:
        return QStringLiteral("Markup Arrow: Drag from start to target to place a callout arrow · Tab returns to Chunks");
    case EditorTool::MarkupRect:
        return QStringLiteral("Markup Rectangle: Drag to highlight an area · Toggle Fill Shapes for tinted boxes");
    case EditorTool::MarkupEllipse:
        return QStringLiteral("Markup Ellipse: Drag to circle an area on the Markup layer");
    case EditorTool::MarkupLine:
        return QStringLiteral("Markup Line: Drag to draw a straight line on the Markup layer");
    case EditorTool::MarkupText:
        return QStringLiteral("Markup Text: Click anywhere on the canvas to add a text note");
    case EditorTool::MarkupBadge:
        return QStringLiteral("Markup Badge: Click to place numbered callout badges (1, 2, 3…)");
    case EditorTool::MarkupEraser:
        return QStringLiteral("Markup Eraser: Click any markup annotation to erase it");
    }
    return QStringLiteral("Ready · Tab toggles Chunks/Markup · Space+Drag pans · F1 opens Quick Guide");
}

} // namespace

StoragePaths StoragePaths::defaults()
{
    return StoragePaths{
        AppConfig::defaultConfigPath(),
        AppConfig::defaultSecretsPath(),
        AppConfig::defaultSessionsDir(),
        AppConfig::defaultRecentPath(),
    };
}

StoragePaths MainWindow::resolveStoragePaths(const StoragePaths& paths)
{
    const StoragePaths defs = StoragePaths::defaults();
    return StoragePaths{
        paths.configPath.isEmpty() ? defs.configPath : paths.configPath,
        paths.secretsPath.isEmpty() ? defs.secretsPath : paths.secretsPath,
        paths.sessionsDir.isEmpty() ? defs.sessionsDir : paths.sessionsDir,
        paths.recentPath.isEmpty() ? defs.recentPath : paths.recentPath,
    };
}

MainWindow::MainWindow(const StoragePaths& paths, QWidget* parent)
    : QMainWindow(parent)
    , m_paths(resolveStoragePaths(paths))
    , m_undoStack(new QUndoStack(this))
    , m_providerRegistry(new ProviderRegistry(this))
    , m_autoSlicerWorker(new AutoSlicerWorker(this))
    , m_chunkFillWorker(new ChunkFillWorker(this))
{
    setWindowTitle(QStringLiteral("Omarchy Image Decoupage"));
    resize(1340, 840);

    m_config.loadConfig(m_paths.configPath, m_paths.secretsPath);
    if (!m_config.keybindings.isEmpty()) {
        m_keybinds.loadFromConfig(m_config);
    }

    if (m_config.followOmarchyTheme) {
        m_theme.watchCurrentTheme();
    }

    m_autoSaveTimer.setSingleShot(true);
    m_autoSaveTimer.setInterval(1500);
    connect(&m_autoSaveTimer, &QTimer::timeout, this, [this]() { saveCurrentSession(); });

    buildUi();
    registerWindowShortcuts();

    m_canvas->bindState(
        &m_docState, m_undoStack, &m_session.sourceImage, &m_theme, &m_config, &m_keybinds);
    m_canvas->installEventFilter(this);

    connect(m_canvas, &CanvasView::layerChanged, this, [this](ActiveLayer) {
        syncLayerAndToolButtons();
        syncActionEnablement();
        refreshLayerPanelStyles();
    });
    connect(m_canvas, &CanvasView::toolChanged, this, [this](EditorTool tool) {
        syncLayerAndToolButtons();
        showContextualToolHint(tool);
    });
    connect(m_canvas, &CanvasView::cutModeChanged, this, [this](CutMode) {
        syncCutModeButton();
        if (m_canvas) {
            showContextualToolHint(m_canvas->activeTool());
        }
    });
    connect(m_canvas, &CanvasView::selectionChanged, this, [this](const QVector<int>&) {
        refreshChunkInspector();
        syncActionEnablement();
    });
    connect(m_canvas, &CanvasView::documentMutated, this, &MainWindow::onDocumentMutated);
    connect(m_canvas, &CanvasView::statusHint, this,
            [this](const QString& hint) { showStatusHint(hint); });
    connect(m_canvas, &CanvasView::aiPromptRequested, this, &MainWindow::onAiPromptRequested);
    connect(m_canvas, &CanvasView::unhandledActionRequested, this, [this](ActionId action) {
        triggerAction(action);
    });

    connect(m_undoStack, &QUndoStack::indexChanged, this, &MainWindow::onUndoIndexChanged);
    connect(m_undoStack, &QUndoStack::canUndoChanged, this, [this](bool can) {
        if (m_undoBtn) {
            m_undoBtn->setEnabled(can);
        }
    });
    connect(m_undoStack, &QUndoStack::canRedoChanged, this, [this](bool can) {
        if (m_redoBtn) {
            m_redoBtn->setEnabled(can);
        }
    });

    connect(&m_theme, &OmarchyTheme::themeChanged, this, [this](const ThemePalette&) {
        if (m_config.followOmarchyTheme) {
            applyThemeAndIcons();
        }
    });
    connect(&m_keybinds, &KeybindManager::bindingsChanged, this, [this]() {
        refreshShortcutsAndTooltips();
    });

    connect(m_aiPopup, &AiPromptPopup::submitted, this, &MainWindow::onAiPromptSubmitted);
    connect(m_aiPopup, &AiPromptPopup::cancelled, this, [this]() {
        showStatusHint(QStringLiteral("AI prompt cancelled."));
        m_canvas->setFocus();
    });

    connect(m_providerRegistry, &ProviderRegistry::providersUpdated, this,
            [this](const QVector<AiProviderInfo>& providers) {
                if (m_aiPopup) {
                    const auto resolved = m_providerRegistry->resolveChunkFill(m_config);
                    m_aiPopup->setProviders(
                        providers, resolved.has_value() ? resolved->id : m_config.chunkFillProviderId);
                }
            });

    connect(m_autoSlicerWorker, &AutoSlicerWorker::finished, this, &MainWindow::onAutoSlicerFinished);
    connect(m_autoSlicerWorker, &AutoSlicerWorker::failed, this, &MainWindow::onAutoSlicerFailed);
    connect(m_chunkFillWorker, &ChunkFillWorker::finished, this, &MainWindow::onChunkFillFinished);
    connect(m_chunkFillWorker, &ChunkFillWorker::failed, this, &MainWindow::onChunkFillFailed);

    applyThemeAndIcons();
    refreshShortcutsAndTooltips();
    syncLayerAndToolButtons();
    syncCutModeButton();
    syncActionEnablement();
    refreshHeaderSessionInfo();
    refreshStagingTray();
    refreshChunkInspector();
    refreshRevisionsStrip();
    refreshZoomLabel();
    refreshWelcomeOverlay();
    m_canvas->setFocus();

    m_providerRegistry->refreshAsync(m_config);
}

MainWindow::~MainWindow()
{
    m_destroying = true;
    m_autoSaveTimer.stop();
    if (m_undoStack) {
        m_undoStack->disconnect(this);
    }
    if (m_canvas) {
        m_canvas->disconnect(this);
        m_canvas->removeEventFilter(this);
        m_canvas->bindState(nullptr, nullptr, nullptr, nullptr, nullptr, nullptr);
    }
    m_theme.disconnect(this);
    m_keybinds.disconnect(this);
    if (m_providerRegistry) {
        m_providerRegistry->disconnect(this);
    }
    if (m_autoSlicerWorker) {
        m_autoSlicerWorker->disconnect(this);
        m_autoSlicerWorker->cancel();
    }
    if (m_chunkFillWorker) {
        m_chunkFillWorker->disconnect(this);
        m_chunkFillWorker->cancel();
    }
    if (m_captureProc) {
        m_captureProc->disconnect(this);
        if (m_captureProc->state() != QProcess::NotRunning) {
            m_captureProc->terminate();
            m_captureProc->waitForFinished(300);
        }
        m_captureProc->deleteLater();
        m_captureProc = nullptr;
    }
    if (!m_session.sessionDir.isEmpty()) {
        SessionStore::releaseLock(m_session.sessionDir);
    }
}

ThemePalette MainWindow::effectivePalette() const
{
    ThemePalette pal =
        m_config.followOmarchyTheme ? m_theme.palette() : OmarchyTheme::tokyoNightFallback();
    const QColor overrideCol = effectiveAccentOverride();
    if (overrideCol.isValid()) {
        pal.accent = overrideCol;
    }
    return pal;
}

QColor MainWindow::effectiveAccentOverride() const
{
    if (m_config.customAccentHex.trimmed().isEmpty()) {
        return {};
    }
    const QColor c(m_config.customAccentHex.trimmed());
    return c.isValid() ? c : QColor();
}

void MainWindow::buildUi()
{
    auto* central = new QWidget(this);
    central->setObjectName(QStringLiteral("CentralRoot"));
    setCentralWidget(central);

    auto* rootLayout = new QVBoxLayout(central);
    rootLayout->setContentsMargins(8, 8, 8, 8);
    rootLayout->setSpacing(6);

    rootLayout->addWidget(buildHeaderBar());

    auto* bodyLayout = new QHBoxLayout();
    bodyLayout->setContentsMargins(0, 0, 0, 0);
    bodyLayout->setSpacing(6);

    bodyLayout->addWidget(buildLeftToolbars());

    m_canvas = new CanvasView(central);
    m_canvas->setObjectName(QStringLiteral("CanvasView"));
    m_canvas->setMinimumSize(420, 320);

    m_emptyCanvasBanner = buildWelcomeOverlay();

    m_aiPopup = new AiPromptPopup(m_canvas);

    bodyLayout->addWidget(m_canvas, 1);
    bodyLayout->addWidget(buildRightDock());

    rootLayout->addLayout(bodyLayout, 1);
    rootLayout->addWidget(buildRevisionsFooter());
}

QWidget* MainWindow::buildHeaderBar()
{
    m_headerFrame = new QFrame(this);
    m_headerFrame->setObjectName(QStringLiteral("HeaderBar"));
    m_headerFrame->setProperty("toolbarSection", true);
    m_headerFrame->setFixedHeight(48);

    auto* layout = new QHBoxLayout(m_headerFrame);
    layout->setContentsMargins(8, 5, 8, 5);
    layout->setSpacing(5);

    // Prominent Segmented Active Layer Pill
    m_layerPillFrame = new QFrame(m_headerFrame);
    m_layerPillFrame->setObjectName(QStringLiteral("ActiveLayerPill"));
    auto* pillLayout = new QHBoxLayout(m_layerPillFrame);
    pillLayout->setContentsMargins(2, 2, 2, 2);
    pillLayout->setSpacing(2);

    m_chunksLayerBtn = new QToolButton(m_layerPillFrame);
    m_chunksLayerBtn->setObjectName(QStringLiteral("ChunksLayerBtn"));
    m_chunksLayerBtn->setText(QStringLiteral("Chunks"));
    m_chunksLayerBtn->setCheckable(true);
    m_chunksLayerBtn->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_chunksLayerBtn->setIconSize(QSize(16, 16));
    m_chunksLayerBtn->setFocusPolicy(Qt::NoFocus);
    m_chunksLayerBtn->setCursor(Qt::PointingHandCursor);
    m_chunksLayerBtn->setToolTip(formatRichToolTip(
        QStringLiteral("Chunks Layer"),
        QStringLiteral("Tab"),
        QStringLiteral("Slice the screenshot and slide, swap, pin, ghost, or AI-fill image chunks. Markup stays locked out of the way."),
        QStringLiteral("Picking any Slice or Chunk tool automatically activates this layer.")));
    m_iconBindings.push_back({m_chunksLayerBtn, QStringLiteral("layers-chunks"), 16, false});

    m_markupLayerBtn = new QToolButton(m_layerPillFrame);
    m_markupLayerBtn->setObjectName(QStringLiteral("MarkupLayerBtn"));
    m_markupLayerBtn->setText(QStringLiteral("Markup"));
    m_markupLayerBtn->setCheckable(true);
    m_markupLayerBtn->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_markupLayerBtn->setIconSize(QSize(16, 16));
    m_markupLayerBtn->setFocusPolicy(Qt::NoFocus);
    m_markupLayerBtn->setCursor(Qt::PointingHandCursor);
    m_markupLayerBtn->setToolTip(formatRichToolTip(
        QStringLiteral("Markup Layer"),
        QStringLiteral("Tab"),
        QStringLiteral("Draw arrows, boxes, sketches, text notes, and numbered callout badges on top of your layout without accidentally moving chunks."),
        QStringLiteral("Picking any Markup tool automatically activates this layer.")));
    m_iconBindings.push_back({m_markupLayerBtn, QStringLiteral("layers-markup"), 16, false});

    connect(m_chunksLayerBtn, &QToolButton::clicked, this, [this]() {
        m_canvas->setActiveLayer(ActiveLayer::Chunks);
        m_canvas->setFocus();
    });
    connect(m_markupLayerBtn, &QToolButton::clicked, this, [this]() {
        m_canvas->setActiveLayer(ActiveLayer::Markup);
        m_canvas->setFocus();
    });

    m_layerBtnGroup = new QButtonGroup(m_layerPillFrame);
    m_layerBtnGroup->setExclusive(true);
    m_layerBtnGroup->addButton(m_chunksLayerBtn);
    m_layerBtnGroup->addButton(m_markupLayerBtn);

    pillLayout->addWidget(m_chunksLayerBtn);
    pillLayout->addWidget(m_markupLayerBtn);
    layout->addWidget(m_layerPillFrame);

    layout->addWidget(makeHairline(QFrame::VLine, m_headerFrame));

    // Session title + dirty dot + Recent / Open menu + Save button
    m_sessionTitleLabel = new QLabel(QStringLiteral("No Image Open"), m_headerFrame);
    m_sessionTitleLabel->setObjectName(QStringLiteral("SessionTitleLabel"));
    m_sessionTitleLabel->setMinimumWidth(48);
    m_sessionTitleLabel->setMaximumWidth(135);
    layout->addWidget(m_sessionTitleLabel);

    m_dirtyDotLabel = new QLabel(QStringLiteral("●"), m_headerFrame);
    m_dirtyDotLabel->setObjectName(QStringLiteral("DirtyDotLabel"));
    m_dirtyDotLabel->setToolTip(QStringLiteral("Unsaved changes in Working Draft"));
    m_dirtyDotLabel->hide();
    layout->addWidget(m_dirtyDotLabel);

    m_recentBtn = new QToolButton(m_headerFrame);
    m_recentBtn->setObjectName(QStringLiteral("OpenRecentBtn"));
    m_recentBtn->setText(QStringLiteral("Open"));
    m_recentBtn->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_recentBtn->setPopupMode(QToolButton::InstantPopup);
    m_recentBtn->setIconSize(QSize(16, 16));
    m_recentBtn->setFocusPolicy(Qt::NoFocus);
    m_recentBtn->setToolTip(formatRichToolTip(
        QStringLiteral("Open Image or Recent Session"),
        {},
        QStringLiteral("Open an existing PNG/JPG, load a saved .decoupage session, paste from clipboard, or resume recent work.")));
    m_recentMenu = new QMenu(m_recentBtn);
    connect(m_recentMenu, &QMenu::aboutToShow, this, &MainWindow::populateRecentMenu);
    m_recentBtn->setMenu(m_recentMenu);
    m_iconBindings.push_back({m_recentBtn, QStringLiteral("capture-open"), 16, false});
    layout->addWidget(m_recentBtn);

    auto* saveBtn = new QToolButton(m_headerFrame);
    saveBtn->setObjectName(QStringLiteral("SaveSessionBtn"));
    saveBtn->setIconSize(QSize(16, 16));
    saveBtn->setFocusPolicy(Qt::NoFocus);
    connect(saveBtn, &QToolButton::clicked, this, [this]() { triggerAction(ActionId::SaveSession); });
    m_actionButtons.insert(ActionId::SaveSession, saveBtn);
    m_iconBindings.push_back({saveBtn, QStringLiteral("save"), 16, false});
    layout->addWidget(saveBtn);

    layout->addWidget(makeHairline(QFrame::VLine, m_headerFrame));

    // Undo / Redo
    m_undoBtn = new QToolButton(m_headerFrame);
    m_undoBtn->setObjectName(QStringLiteral("UndoBtn"));
    m_undoBtn->setIconSize(QSize(16, 16));
    m_undoBtn->setFocusPolicy(Qt::NoFocus);
    m_undoBtn->setEnabled(false);
    connect(m_undoBtn, &QToolButton::clicked, this, [this]() { triggerAction(ActionId::Undo); });
    m_actionButtons.insert(ActionId::Undo, m_undoBtn);
    m_iconBindings.push_back({m_undoBtn, QStringLiteral("undo"), 16, false});
    layout->addWidget(m_undoBtn);

    m_redoBtn = new QToolButton(m_headerFrame);
    m_redoBtn->setObjectName(QStringLiteral("RedoBtn"));
    m_redoBtn->setIconSize(QSize(16, 16));
    m_redoBtn->setFocusPolicy(Qt::NoFocus);
    m_redoBtn->setEnabled(false);
    connect(m_redoBtn, &QToolButton::clicked, this, [this]() { triggerAction(ActionId::Redo); });
    m_actionButtons.insert(ActionId::Redo, m_redoBtn);
    m_iconBindings.push_back({m_redoBtn, QStringLiteral("redo"), 16, false});
    layout->addWidget(m_redoBtn);

    layout->addWidget(makeHairline(QFrame::VLine, m_headerFrame));

    // In-app Capture buttons (Whole Screen, Active/Pick Window, Full Page Scroll, Region)
    auto* captureFrame = new QFrame(m_headerFrame);
    captureFrame->setObjectName(QStringLiteral("CapturePillFrame"));
    auto* capLayout = new QHBoxLayout(captureFrame);
    capLayout->setContentsMargins(3, 2, 3, 2);
    capLayout->setSpacing(3);

    auto addHeaderCaptureBtn = [&](const QString& objName,
                                   const QString& iconName,
                                   const QString& text,
                                   const QString& tip,
                                   CaptureMode mode) {
        auto* btn = new QToolButton(captureFrame);
        btn->setObjectName(objName);
        btn->setText(text);
        btn->setToolTip(tip);
        btn->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        btn->setIconSize(QSize(15, 15));
        btn->setFocusPolicy(Qt::NoFocus);
        btn->setCursor(Qt::PointingHandCursor);
        connect(btn, &QToolButton::clicked, this, [this, mode]() { startInAppCapture(mode); });
        m_iconBindings.push_back({btn, iconName, 15, false});
        m_captureButtons.push_back(btn);
        capLayout->addWidget(btn);
    };

    addHeaderCaptureBtn(
        QStringLiteral("CaptureFullscreenBtn"),
        QStringLiteral("capture-fullscreen"),
        QStringLiteral("Screen"),
        formatRichToolTip(
            QStringLiteral("Capture Whole Screen"),
            {},
            QStringLiteral("Hides Decoupage briefly and captures your entire focused display immediately.")),
        CaptureMode::Fullscreen);
    addHeaderCaptureBtn(
        QStringLiteral("CaptureWindowBtn"),
        QStringLiteral("capture-window"),
        QStringLiteral("Window"),
        formatRichToolTip(
            QStringLiteral("Capture Window"),
            {},
            QStringLiteral("Hides Decoupage briefly so you can click any visible window on your workspace to capture it cleanly."),
            QStringLiteral("Press Esc to cancel.")),
        CaptureMode::Window);
    addHeaderCaptureBtn(
        QStringLiteral("CaptureScrollBtn"),
        QStringLiteral("capture-scroll"),
        QStringLiteral("Full Page"),
        formatRichToolTip(
            QStringLiteral("Capture Full Scrollable Page (Pill-Free)"),
            {},
            QStringLiteral("Captures tall web pages or scrollable panels beyond your screen with zero overlays or pills: 1) Click a window or drag over the page area, 2) Keep your mouse still while Decoupage auto-scrolls & stitches to the bottom, 3) Move your mouse anytime to stop early."),
            QStringLiteral("Automatically deduplicates sticky headers/footers and excludes scrollbars. Press Esc during selection to cancel.")),
        CaptureMode::Scroll);
    addHeaderCaptureBtn(
        QStringLiteral("CaptureRegionBtn"),
        QStringLiteral("capture-region"),
        QStringLiteral("Region"),
        formatRichToolTip(
            QStringLiteral("Capture Custom Region"),
            {},
            QStringLiteral("Hides Decoupage briefly so you can drag a freeform rectangle anywhere on screen."),
            QStringLiteral("Press Esc to cancel.")),
        CaptureMode::Region);

    layout->addWidget(captureFrame);

    layout->addStretch(1);

    // Copy Image (with Copy & Close menu), Copy Notes, Export Split Button, Help, Settings Cog, Close
    m_copyImageBtn = new QToolButton(m_headerFrame);
    m_copyImageBtn->setObjectName(QStringLiteral("CopyImageBtn"));
    m_copyImageBtn->setText(QStringLiteral("Copy"));
    m_copyImageBtn->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_copyImageBtn->setPopupMode(QToolButton::MenuButtonPopup);
    m_copyImageBtn->setIconSize(QSize(16, 16));
    m_copyImageBtn->setFocusPolicy(Qt::NoFocus);
    m_copyImageBtn->setCursor(Qt::PointingHandCursor);
    m_copyMenu = new QMenu(m_copyImageBtn);
    QAction* copyImgAct = m_copyMenu->addAction(QStringLiteral("Copy Assembled PNG (Ctrl+C)"));
    m_copyAndCloseAction = m_copyMenu->addAction(QStringLiteral("Copy PNG & Close (Ctrl+Shift+C)"));
    m_copyMenu->addSeparator();
    QAction* copyNotesAct = m_copyMenu->addAction(QStringLiteral("Copy Layout Notes"));
    QAction* copyNotesCloseAct = m_copyMenu->addAction(QStringLiteral("Copy Layout Notes & Close"));
    connect(copyImgAct, &QAction::triggered, this, [this]() { triggerAction(ActionId::CopyImage); });
    connect(m_copyAndCloseAction, &QAction::triggered, this, &MainWindow::copyImageAndClose);
    connect(copyNotesAct, &QAction::triggered, this, &MainWindow::copyNotesToClipboard);
    connect(copyNotesCloseAct, &QAction::triggered, this, [this]() {
        copyNotesToClipboard();
        close();
    });
    m_copyImageBtn->setMenu(m_copyMenu);
    connect(m_copyImageBtn, &QToolButton::clicked, this,
            [this]() { triggerAction(ActionId::CopyImage); });
    m_actionButtons.insert(ActionId::CopyImage, m_copyImageBtn);
    m_iconBindings.push_back({m_copyImageBtn, QStringLiteral("copy"), 16, false});
    layout->addWidget(m_copyImageBtn);

    m_copyNotesBtn = new QToolButton(m_headerFrame);
    m_copyNotesBtn->setObjectName(QStringLiteral("CopyNotesBtn"));
    m_copyNotesBtn->setText(QStringLiteral("Notes"));
    m_copyNotesBtn->setToolTip(formatRichToolTip(
        QStringLiteral("Copy Layout Notes"),
        {},
        QStringLiteral("Copies a structured Markdown summary of every moved, deleted, staged, or AI-generated chunk to your clipboard."),
        QStringLiteral("Paste right below your screenshot so AI coding agents know exact pixel deltas and intent.")));
    m_copyNotesBtn->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_copyNotesBtn->setIconSize(QSize(16, 16));
    m_copyNotesBtn->setFocusPolicy(Qt::NoFocus);
    connect(m_copyNotesBtn, &QToolButton::clicked, this, &MainWindow::copyNotesToClipboard);
    m_iconBindings.push_back({m_copyNotesBtn, QStringLiteral("copy-notes"), 16, false});
    layout->addWidget(m_copyNotesBtn);

    m_exportBtn = new QToolButton(m_headerFrame);
    m_exportBtn->setObjectName(QStringLiteral("ExportSplitBtn"));
    m_exportBtn->setText(QStringLiteral("Export"));
    m_exportBtn->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_exportBtn->setPopupMode(QToolButton::MenuButtonPopup);
    m_exportBtn->setIconSize(QSize(16, 16));
    m_exportBtn->setFocusPolicy(Qt::NoFocus);
    m_exportMenu = new QMenu(m_exportBtn);
    m_exportMenu->setToolTipsVisible(true);
    m_exportQuickAction = m_exportMenu->addAction(QStringLiteral("Quick Save to Default Folder"));
    m_exportAsAction = m_exportMenu->addAction(QStringLiteral("Export Single PNG As…"));
    m_exportSlicesAction = m_exportMenu->addAction(QStringLiteral("Export Individual Slices to Folder…"));
    m_exportMenu->addSeparator();
    m_exportQuickAndCloseAction = m_exportMenu->addAction(QStringLiteral("Quick Save & Close"));
    connect(m_exportQuickAction, &QAction::triggered, this, [this]() { triggerAction(ActionId::QuickExport); });
    connect(m_exportAsAction, &QAction::triggered, this, [this]() { triggerAction(ActionId::ExportAs); });
    connect(m_exportSlicesAction, &QAction::triggered, this, &MainWindow::exportSlicesDialog);
    connect(m_exportQuickAndCloseAction, &QAction::triggered, this, &MainWindow::quickExportAndClose);
    m_exportBtn->setMenu(m_exportMenu);
    connect(m_exportBtn, &QToolButton::clicked, this,
            [this]() { triggerAction(ActionId::QuickExport); });
    m_actionButtons.insert(ActionId::QuickExport, m_exportBtn);
    m_iconBindings.push_back({m_exportBtn, QStringLiteral("export-single"), 16, false});
    layout->addWidget(m_exportBtn);

    m_helpBtn = new QToolButton(m_headerFrame);
    m_helpBtn->setObjectName(QStringLiteral("HelpGuideBtn"));
    m_helpBtn->setIconSize(QSize(17, 17));
    m_helpBtn->setFocusPolicy(Qt::NoFocus);
    m_helpBtn->setCursor(Qt::PointingHandCursor);
    m_helpBtn->setToolTip(formatRichToolTip(
        QStringLiteral("Quick Guide & Documentation"),
        QStringLiteral("F1"),
        QStringLiteral("Open the built-in step-by-step guide for Capturing (including Full Page Scroll), Slicing, Magnetic Chunks, Markup, AI Fill, and Revisions.")));
    connect(m_helpBtn, &QToolButton::clicked, this, &MainWindow::openHelpGuideDialog);
    m_iconBindings.push_back({m_helpBtn, QStringLiteral("help-guide"), 17, false});
    layout->addWidget(m_helpBtn);

    m_settingsBtn = new QToolButton(m_headerFrame);
    m_settingsBtn->setObjectName(QStringLiteral("SettingsCogBtn"));
    m_settingsBtn->setIconSize(QSize(17, 17));
    m_settingsBtn->setFocusPolicy(Qt::NoFocus);
    m_settingsBtn->setCursor(Qt::PointingHandCursor);
    connect(m_settingsBtn, &QToolButton::clicked, this,
            [this]() { triggerAction(ActionId::OpenSettings); });
    m_actionButtons.insert(ActionId::OpenSettings, m_settingsBtn);
    m_iconBindings.push_back({m_settingsBtn, QStringLiteral("settings-cog"), 17, false});
    layout->addWidget(m_settingsBtn);

    layout->addWidget(makeHairline(QFrame::VLine, m_headerFrame));

    m_closeBtn = new QToolButton(m_headerFrame);
    m_closeBtn->setObjectName(QStringLiteral("CloseWindowBtn"));
    m_closeBtn->setIconSize(QSize(16, 16));
    m_closeBtn->setFocusPolicy(Qt::NoFocus);
    m_closeBtn->setCursor(Qt::PointingHandCursor);
    m_closeBtn->setToolTip(formatRichToolTip(
        QStringLiteral("Close Editor"),
        QStringLiteral("Ctrl+Q / Ctrl+W"),
        QStringLiteral("Auto-saves your active .decoupage session and closes Decoupage cleanly."),
        QStringLiteral("Resume anytime from Recent Sessions in the Omarchy bar popout. Use Ctrl+Shift+C to Copy PNG & Close in one step.")));
    connect(m_closeBtn, &QToolButton::clicked, this, &QWidget::close);
    m_iconBindings.push_back({m_closeBtn, QStringLiteral("close-window"), 16, false});
    layout->addWidget(m_closeBtn);

    return m_headerFrame;
}

QToolButton* MainWindow::makeToolActionButton(ActionId action,
                                              const QString& iconName,
                                              const QString& label,
                                              bool checkable,
                                              bool isMarkupGroup,
                                              int iconPx)
{
    auto* btn = new QToolButton(this);
    btn->setText(label);
    btn->setCheckable(checkable);
    btn->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    btn->setIconSize(QSize(iconPx, iconPx));
    btn->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    btn->setMinimumHeight(25);
    btn->setFocusPolicy(Qt::NoFocus);
    btn->setCursor(Qt::PointingHandCursor);

    m_actionButtons.insert(action, btn);
    m_iconBindings.push_back({btn, iconName, iconPx, true});

    connect(btn, &QToolButton::clicked, this, [this, action, isMarkupGroup]() {
        if (isMarkupGroup) {
            m_canvas->setActiveLayer(ActiveLayer::Markup);
        } else {
            m_canvas->setActiveLayer(ActiveLayer::Chunks);
        }
        triggerAction(action);
        m_canvas->setFocus();
    });

    return btn;
}

QWidget* MainWindow::buildLeftToolbars()
{
    m_leftScroll = new QScrollArea(this);
    m_leftScroll->setObjectName(QStringLiteral("LeftToolbarScroll"));
    m_leftScroll->setWidgetResizable(true);
    m_leftScroll->setFrameShape(QFrame::NoFrame);
    m_leftScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_leftScroll->setFocusPolicy(Qt::NoFocus);
    m_leftScroll->setFixedWidth(216);

    auto* container = new QWidget(m_leftScroll);
    auto* vLayout = new QVBoxLayout(container);
    vLayout->setContentsMargins(0, 0, 2, 0);
    vLayout->setSpacing(6);

    // Card 1: SLICE & CHUNKS
    m_chunksCard = new QFrame(container);
    m_chunksCard->setObjectName(QStringLiteral("ChunksToolbarCard"));
    m_chunksCard->setProperty("card", true);
    auto* chunksOuter = new QVBoxLayout(m_chunksCard);
    chunksOuter->setContentsMargins(7, 6, 7, 6);
    chunksOuter->setSpacing(4);

    auto* chunksHeader = new QLabel(QStringLiteral("SLICE & CHUNKS"), m_chunksCard);
    chunksHeader->setObjectName(QStringLiteral("ChunksCardHeader"));
    chunksOuter->addWidget(chunksHeader);

    auto* sliceSub = new QLabel(QStringLiteral("SLICE PLAN"), m_chunksCard);
    sliceSub->setObjectName(QStringLiteral("SectionSubLabel"));
    chunksOuter->addWidget(sliceSub);

    auto* sliceGrid = new QGridLayout();
    sliceGrid->setContentsMargins(0, 0, 0, 0);
    sliceGrid->setSpacing(3);
    sliceGrid->addWidget(
        makeToolActionButton(ActionId::SelectMove, QStringLiteral("select-hand"), QStringLiteral("Move"), true, false),
        0, 0);
    sliceGrid->addWidget(
        makeToolActionButton(ActionId::SliceH, QStringLiteral("slice-h"), QStringLiteral("H-Slice"), true, false),
        0, 1);
    sliceGrid->addWidget(
        makeToolActionButton(ActionId::SliceV, QStringLiteral("slice-v"), QStringLiteral("V-Slice"), true, false),
        1, 0);
    sliceGrid->addWidget(
        makeToolActionButton(ActionId::ToggleCutMode, QStringLiteral("mode-cull"), QStringLiteral("Cull"), true, false),
        1, 1);
    sliceGrid->addWidget(
        makeToolActionButton(ActionId::SliceEraser, QStringLiteral("slice-eraser"), QStringLiteral("Eraser"), true, false),
        2, 0);
    sliceGrid->addWidget(
        makeToolActionButton(ActionId::AiAutoSlice, QStringLiteral("auto-slice"), QStringLiteral("Auto-Slice"), false, false),
        2, 1);

    QToolButton* applyBtn = makeToolActionButton(
        ActionId::ApplyCuts, QStringLiteral("apply-cuts"), QStringLiteral("Apply Cuts"), false, false);
    applyBtn->setObjectName(QStringLiteral("ApplyCutsBtn"));
    sliceGrid->addWidget(applyBtn, 3, 0, 1, 2);
    chunksOuter->addLayout(sliceGrid);

    chunksOuter->addWidget(makeHairline(QFrame::HLine, m_chunksCard));

    auto* chunkOpsSub = new QLabel(QStringLiteral("CHUNK OPS"), m_chunksCard);
    chunkOpsSub->setObjectName(QStringLiteral("SectionSubLabel"));
    chunksOuter->addWidget(chunkOpsSub);

    auto* chunkGrid = new QGridLayout();
    chunkGrid->setContentsMargins(0, 0, 0, 0);
    chunkGrid->setSpacing(3);
    chunkGrid->addWidget(
        makeToolActionButton(ActionId::ToggleGhost, QStringLiteral("ghost"), QStringLiteral("Ghost"), true, false),
        0, 0);
    chunkGrid->addWidget(
        makeToolActionButton(ActionId::TogglePin, QStringLiteral("pin"), QStringLiteral("Pin"), true, false),
        0, 1);
    chunkGrid->addWidget(
        makeToolActionButton(ActionId::StageChunk, QStringLiteral("stage-tray"), QStringLiteral("Stage"), false, false),
        1, 0);
    chunkGrid->addWidget(
        makeToolActionButton(ActionId::DuplicateChunk, QStringLiteral("duplicate"), QStringLiteral("Duplicate"), false, false),
        1, 1);
    chunkGrid->addWidget(
        makeToolActionButton(ActionId::DeleteChunk, QStringLiteral("delete-hole"), QStringLiteral("Delete"), false, false),
        2, 0);
    chunkGrid->addWidget(
        makeToolActionButton(ActionId::EdgeAlignCycle, QStringLiteral("edge-align"), QStringLiteral("Align"), false, false),
        2, 1);
    chunkGrid->addWidget(
        makeToolActionButton(ActionId::WeldChunks, QStringLiteral("weld"), QStringLiteral("Weld"), false, false),
        3, 0);
    chunkGrid->addWidget(
        makeToolActionButton(ActionId::RippleBand, QStringLiteral("ripple-h"), QStringLiteral("Ripple"), true, false),
        3, 1);
    chunkGrid->addWidget(
        makeToolActionButton(ActionId::ResetChunk, QStringLiteral("reset-pos"), QStringLiteral("Reset"), false, false),
        4, 0);
    chunkGrid->addWidget(
        makeToolActionButton(ActionId::ToggleDiffOutlines, QStringLiteral("diff-outline"), QStringLiteral("Outlines"), true, false),
        4, 1);
    chunkGrid->addWidget(
        makeToolActionButton(ActionId::AiFill, QStringLiteral("ai-sparkle"), QStringLiteral("AI Fill / Slot"), true, false),
        5, 0, 1, 2);
    chunksOuter->addLayout(chunkGrid);

    vLayout->addWidget(m_chunksCard);

    // Card 2: MARKUP
    m_markupCard = new QFrame(container);
    m_markupCard->setObjectName(QStringLiteral("MarkupToolbarCard"));
    m_markupCard->setProperty("card", true);
    auto* markupOuter = new QVBoxLayout(m_markupCard);
    markupOuter->setContentsMargins(7, 6, 7, 6);
    markupOuter->setSpacing(4);

    auto* markupHeader = new QLabel(QStringLiteral("MARKUP"), m_markupCard);
    markupHeader->setObjectName(QStringLiteral("MarkupCardHeader"));
    markupOuter->addWidget(markupHeader);

    auto* markupGrid = new QGridLayout();
    markupGrid->setContentsMargins(0, 0, 0, 0);
    markupGrid->setSpacing(3);
    markupGrid->addWidget(
        makeToolActionButton(ActionId::MarkupSelect, QStringLiteral("markup-select"), QStringLiteral("Select"), true, true),
        0, 0);
    markupGrid->addWidget(
        makeToolActionButton(ActionId::MarkupPencil, QStringLiteral("pencil"), QStringLiteral("Pencil"), true, true),
        0, 1);
    markupGrid->addWidget(
        makeToolActionButton(ActionId::MarkupArrow, QStringLiteral("arrow"), QStringLiteral("Arrow"), true, true),
        1, 0);
    markupGrid->addWidget(
        makeToolActionButton(ActionId::MarkupRect, QStringLiteral("rect"), QStringLiteral("Rect"), true, true),
        1, 1);
    markupGrid->addWidget(
        makeToolActionButton(ActionId::MarkupEllipse, QStringLiteral("ellipse"), QStringLiteral("Ellipse"), true, true),
        2, 0);
    markupGrid->addWidget(
        makeToolActionButton(ActionId::MarkupLine, QStringLiteral("line"), QStringLiteral("Line"), true, true),
        2, 1);
    markupGrid->addWidget(
        makeToolActionButton(ActionId::MarkupText, QStringLiteral("text"), QStringLiteral("Text"), true, true),
        3, 0);
    markupGrid->addWidget(
        makeToolActionButton(ActionId::MarkupBadge, QStringLiteral("callout-badge"), QStringLiteral("Badge"), true, true),
        3, 1);
    markupGrid->addWidget(
        makeToolActionButton(ActionId::MarkupEraser, QStringLiteral("markup-eraser"), QStringLiteral("Eraser"), true, true),
        4, 0, 1, 2);
    markupOuter->addLayout(markupGrid);

    markupOuter->addWidget(makeHairline(QFrame::HLine, m_markupCard));

    // Markup Color Swatches
    auto* swatchRow = new QHBoxLayout();
    swatchRow->setContentsMargins(0, 0, 0, 0);
    swatchRow->setSpacing(5);
    m_swatchColors = {
        QColor(0xf7, 0x76, 0x8e), // Rose/Danger
        QColor(0x7a, 0xa2, 0xf7), // Blue/Accent
        QColor(0xe0, 0xaf, 0x68), // Amber
        QColor(0x9e, 0xce, 0x6a), // Green
        QColor(0xbb, 0x9a, 0xf7), // Violet
        QColor(0x7d, 0xcf, 0xff), // Cyan
        QColor(0xf2, 0xf4, 0xf8), // Crisp White
    };
    for (int i = 0; i < m_swatchColors.size(); ++i) {
        const QColor col = m_swatchColors[i];
        auto* sw = new QPushButton(m_markupCard);
        sw->setObjectName(QStringLiteral("MarkupSwatchBtn_%1").arg(i));
        sw->setCheckable(true);
        sw->setChecked(i == 0);
        sw->setFixedSize(20, 20);
        sw->setFocusPolicy(Qt::NoFocus);
        sw->setCursor(Qt::PointingHandCursor);
        sw->setToolTip(QStringLiteral("Markup Color %1").arg(col.name()));
        connect(sw, &QPushButton::clicked, this, [this, i]() {
            m_canvas->setActiveLayer(ActiveLayer::Markup);
            m_canvas->setMarkupColor(m_swatchColors[i]);
            for (int j = 0; j < m_swatchButtons.size(); ++j) {
                m_swatchButtons[j]->setChecked(j == i);
            }
            applyThemeAndIcons();
            m_canvas->setFocus();
        });
        m_swatchButtons.push_back(sw);
        swatchRow->addWidget(sw);
    }
    swatchRow->addStretch(1);
    markupOuter->addLayout(swatchRow);

    // Stroke Width Slider + Fill Toggle
    auto* strokeRow = new QHBoxLayout();
    strokeRow->setContentsMargins(0, 0, 0, 0);
    strokeRow->setSpacing(6);
    auto* strokeLbl = new QLabel(QStringLiteral("Stroke"), m_markupCard);
    strokeLbl->setObjectName(QStringLiteral("FieldMiniLabel"));
    m_strokeSlider = new QSlider(Qt::Horizontal, m_markupCard);
    m_strokeSlider->setRange(1, 16);
    m_strokeSlider->setValue(3);
    m_strokeSlider->setFocusPolicy(Qt::NoFocus);
    m_strokeSlider->setToolTip(formatRichToolTip(
        QStringLiteral("Markup Stroke Width"),
        {},
        QStringLiteral("Adjust line thickness (1–16px) for new Pencil, Arrow, Rectangle, Ellipse, and Line annotations.")));
    m_strokeValueLabel = new QLabel(QStringLiteral("3px"), m_markupCard);
    m_strokeValueLabel->setFixedWidth(28);
    m_strokeValueLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    connect(m_strokeSlider, &QSlider::valueChanged, this, [this](int val) {
        m_strokeValueLabel->setText(QStringLiteral("%1px").arg(val));
        m_canvas->setActiveLayer(ActiveLayer::Markup);
        m_canvas->setMarkupStrokeWidth(static_cast<qreal>(val));
    });
    strokeRow->addWidget(strokeLbl);
    strokeRow->addWidget(m_strokeSlider, 1);
    strokeRow->addWidget(m_strokeValueLabel);
    markupOuter->addLayout(strokeRow);

    m_fillToggleBtn = new QToolButton(m_markupCard);
    m_fillToggleBtn->setObjectName(QStringLiteral("MarkupFillToggleBtn"));
    m_fillToggleBtn->setText(QStringLiteral("Fill Shapes"));
    m_fillToggleBtn->setCheckable(true);
    m_fillToggleBtn->setChecked(false);
    m_fillToggleBtn->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    m_fillToggleBtn->setFocusPolicy(Qt::NoFocus);
    m_fillToggleBtn->setCursor(Qt::PointingHandCursor);
    m_fillToggleBtn->setToolTip(formatRichToolTip(
        QStringLiteral("Fill Markup Shapes"),
        {},
        QStringLiteral("When enabled, new Rectangles and Ellipses are drawn with a soft translucent fill tint instead of outline only.")));
    connect(m_fillToggleBtn, &QToolButton::toggled, this, [this](bool on) {
        m_canvas->setActiveLayer(ActiveLayer::Markup);
        m_canvas->setMarkupFilled(on);
        m_canvas->setFocus();
    });
    markupOuter->addWidget(m_fillToggleBtn);

    vLayout->addWidget(m_markupCard);
    vLayout->addStretch(1);

    m_leftScroll->setWidget(container);
    return m_leftScroll;
}

QWidget* MainWindow::buildRightDock()
{
    m_rightDockFrame = new QFrame(this);
    m_rightDockFrame->setObjectName(QStringLiteral("RightDockFrame"));
    m_rightDockFrame->setProperty("card", true);
    m_rightDockFrame->setFixedWidth(244);

    auto* outerLayout = new QVBoxLayout(m_rightDockFrame);
    outerLayout->setContentsMargins(8, 8, 8, 8);
    outerLayout->setSpacing(6);

    // Collapsible dock title header
    auto* dockHeader = new QHBoxLayout();
    dockHeader->setContentsMargins(0, 0, 0, 0);
    dockHeader->setSpacing(4);

    m_stagingHeaderLabel = new QLabel(QStringLiteral("STAGING TRAY (0)"), m_rightDockFrame);
    m_stagingHeaderLabel->setObjectName(QStringLiteral("DockSectionHeader"));
    m_stagingHeaderLabel->setToolTip(formatRichToolTip(
        QStringLiteral("Staging Tray"),
        QStringLiteral("S"),
        QStringLiteral("Temporary parking lot for sliced chunks while you rearrange tight layouts. Click any card below to drop it back onto the canvas.")));
    dockHeader->addWidget(m_stagingHeaderLabel, 1);

    m_dockCollapseBtn = new QToolButton(m_rightDockFrame);
    m_dockCollapseBtn->setObjectName(QStringLiteral("DockCollapseBtn"));
    m_dockCollapseBtn->setText(QStringLiteral("▸"));
    m_dockCollapseBtn->setToolTip(QStringLiteral("Collapse / Expand Staging & Inspector Dock"));
    m_dockCollapseBtn->setFixedSize(24, 22);
    m_dockCollapseBtn->setFocusPolicy(Qt::NoFocus);
    m_dockCollapseBtn->setCursor(Qt::PointingHandCursor);
    connect(m_dockCollapseBtn, &QToolButton::clicked, this, [this]() {
        m_rightDockCollapsed = !m_rightDockCollapsed;
        m_rightDockContent->setVisible(!m_rightDockCollapsed);
        m_stagingHeaderLabel->setVisible(!m_rightDockCollapsed);
        m_rightDockFrame->setFixedWidth(m_rightDockCollapsed ? 38 : 244);
        m_dockCollapseBtn->setText(m_rightDockCollapsed ? QStringLiteral("◂") : QStringLiteral("▸"));
    });
    dockHeader->addWidget(m_dockCollapseBtn);
    outerLayout->addLayout(dockHeader);

    m_rightDockContent = new QWidget(m_rightDockFrame);
    auto* contentLayout = new QVBoxLayout(m_rightDockContent);
    contentLayout->setContentsMargins(0, 0, 0, 0);
    contentLayout->setSpacing(8);

    // Scrollable Staging Tray cards
    auto* trayScroll = new QScrollArea(m_rightDockContent);
    trayScroll->setObjectName(QStringLiteral("StagingTrayScroll"));
    trayScroll->setWidgetResizable(true);
    trayScroll->setFrameShape(QFrame::NoFrame);
    trayScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    trayScroll->setFocusPolicy(Qt::NoFocus);

    auto* trayInner = new QWidget(trayScroll);
    m_stagingCardsLayout = new QVBoxLayout(trayInner);
    m_stagingCardsLayout->setContentsMargins(0, 0, 0, 0);
    m_stagingCardsLayout->setSpacing(6);

    m_stagingEmptyLabel = new QLabel(
        QStringLiteral("No staged chunks.\nSelect a chunk and press S to park it here."),
        trayInner);
    m_stagingEmptyLabel->setObjectName(QStringLiteral("StagingEmptyLabel"));
    m_stagingEmptyLabel->setWordWrap(true);
    m_stagingEmptyLabel->setAlignment(Qt::AlignCenter);
    m_stagingEmptyLabel->setContentsMargins(6, 18, 6, 18);
    m_stagingCardsLayout->addWidget(m_stagingEmptyLabel);
    m_stagingCardsLayout->addStretch(1);

    trayScroll->setWidget(trayInner);
    contentLayout->addWidget(trayScroll, 1);

    contentLayout->addWidget(makeHairline(QFrame::HLine, m_rightDockContent));

    // Compact Chunk Inspector
    auto* inspHeader = new QLabel(QStringLiteral("CHUNK INSPECTOR"), m_rightDockContent);
    inspHeader->setObjectName(QStringLiteral("DockSectionHeader"));
    contentLayout->addWidget(inspHeader);

    m_inspectorTargetLabel = new QLabel(QStringLiteral("No chunk selected"), m_rightDockContent);
    m_inspectorTargetLabel->setObjectName(QStringLiteral("InspectorTargetLabel"));
    contentLayout->addWidget(m_inspectorTargetLabel);

    auto* opRow = new QHBoxLayout();
    opRow->setContentsMargins(0, 0, 0, 0);
    opRow->setSpacing(6);
    auto* opLbl = new QLabel(QStringLiteral("Opacity"), m_rightDockContent);
    opLbl->setObjectName(QStringLiteral("MutedMiniLabel"));
    m_opacitySlider = new QSlider(Qt::Horizontal, m_rightDockContent);
    m_opacitySlider->setObjectName(QStringLiteral("InspectorOpacitySlider"));
    m_opacitySlider->setRange(10, 100);
    m_opacitySlider->setValue(100);
    m_opacitySlider->setFocusPolicy(Qt::NoFocus);
    m_opacitySlider->setToolTip(formatRichToolTip(
        QStringLiteral("Chunk Opacity"),
        QStringLiteral("[ / ]"),
        QStringLiteral("Adjust transparency of the selected chunk(s) from 10% to 100%—useful for ghost overlays, watermarked reference pieces, or de-emphasizing sections.")));
    m_opacityValueLabel = new QLabel(QStringLiteral("100%"), m_rightDockContent);
    m_opacityValueLabel->setFixedWidth(36);
    m_opacityValueLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    opRow->addWidget(opLbl);
    opRow->addWidget(m_opacitySlider, 1);
    opRow->addWidget(m_opacityValueLabel);
    contentLayout->addLayout(opRow);

    connect(m_opacitySlider, &QSlider::sliderPressed, this, [this]() {
        m_inspectorOpacityBeforeDrag = m_opacitySlider->value();
    });
    connect(m_opacitySlider, &QSlider::valueChanged, this, [this](int val) {
        m_opacityValueLabel->setText(QStringLiteral("%1%").arg(val));
        if (m_updatingInspector) {
            return;
        }
        if (!m_opacitySlider->isSliderDown()) {
            commitInspectorOpacity(static_cast<qreal>(val) / 100.0);
        }
    });
    connect(m_opacitySlider, &QSlider::sliderReleased, this, [this]() {
        if (!m_updatingInspector && m_opacitySlider->value() != m_inspectorOpacityBeforeDrag) {
            commitInspectorOpacity(static_cast<qreal>(m_opacitySlider->value()) / 100.0);
        }
    });

    // AI Variant controls
    auto* varRow = new QHBoxLayout();
    varRow->setContentsMargins(0, 0, 0, 0);
    varRow->setSpacing(4);

    m_prevVariantBtn = new QToolButton(m_rightDockContent);
    m_prevVariantBtn->setText(QStringLiteral("◀"));
    m_prevVariantBtn->setToolTip(formatRichToolTip(
        QStringLiteral("Previous AI Variant"),
        QStringLiteral(","),
        QStringLiteral("Flip the selected chunk back to its previous AI generation or original screenshot pixels.")));
    m_prevVariantBtn->setFixedSize(26, 26);
    m_prevVariantBtn->setFocusPolicy(Qt::NoFocus);
    connect(m_prevVariantBtn, &QToolButton::clicked, this, [this]() {
        m_canvas->setActiveLayer(ActiveLayer::Chunks);
        triggerAction(ActionId::PrevVariant);
    });

    m_variantValueLabel = new QLabel(QStringLiteral("1 / 1"), m_rightDockContent);
    m_variantValueLabel->setAlignment(Qt::AlignCenter);

    m_nextVariantBtn = new QToolButton(m_rightDockContent);
    m_nextVariantBtn->setText(QStringLiteral("▶"));
    m_nextVariantBtn->setToolTip(formatRichToolTip(
        QStringLiteral("Next AI Variant"),
        QStringLiteral("."),
        QStringLiteral("Cycle forward through alternative AI-generated designs stored on this chunk.")));
    m_nextVariantBtn->setFixedSize(26, 26);
    m_nextVariantBtn->setFocusPolicy(Qt::NoFocus);
    connect(m_nextVariantBtn, &QToolButton::clicked, this, [this]() {
        m_canvas->setActiveLayer(ActiveLayer::Chunks);
        triggerAction(ActionId::NextVariant);
    });

    m_regenVariantBtn = new QToolButton(m_rightDockContent);
    m_regenVariantBtn->setText(QStringLiteral("+ Regen"));
    m_regenVariantBtn->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_regenVariantBtn->setIconSize(QSize(13, 13));
    m_regenVariantBtn->setToolTip(formatRichToolTip(
        QStringLiteral("Generate New AI Variant"),
        QStringLiteral("F"),
        QStringLiteral("Prompt AI to generate another non-destructive variant for the selected chunk (your original and previous variants are preserved so you can compare them with , and .).")));
    m_regenVariantBtn->setFocusPolicy(Qt::NoFocus);
    m_iconBindings.push_back({m_regenVariantBtn, QStringLiteral("ai-sparkle"), 13, false});
    connect(m_regenVariantBtn, &QToolButton::clicked, this, [this]() {
        m_canvas->setActiveLayer(ActiveLayer::Chunks);
        triggerAction(ActionId::AiFill);
    });

    varRow->addWidget(m_prevVariantBtn);
    varRow->addWidget(m_variantValueLabel, 1);
    varRow->addWidget(m_nextVariantBtn);
    varRow->addWidget(m_regenVariantBtn);
    contentLayout->addLayout(varRow);

    // Quick chunk flags & actions
    auto* flagGrid = new QGridLayout();
    flagGrid->setContentsMargins(0, 0, 0, 0);
    flagGrid->setSpacing(4);

    auto makeInspBtn = [&](const QString& icon, const QString& text, ActionId act, bool checkable) {
        auto* b = new QToolButton(m_rightDockContent);
        b->setText(text);
        b->setCheckable(checkable);
        b->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        b->setIconSize(QSize(14, 14));
        b->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        b->setFocusPolicy(Qt::NoFocus);
        m_iconBindings.push_back({b, icon, 14, true});
        connect(b, &QToolButton::clicked, this, [this, act]() {
            m_canvas->setActiveLayer(ActiveLayer::Chunks);
            triggerAction(act);
            m_canvas->setFocus();
        });
        return b;
    };

    m_inspectorPinBtn = makeInspBtn(QStringLiteral("pin"), QStringLiteral("Pin"), ActionId::TogglePin, true);
    m_inspectorPinBtn->setToolTip(formatRichToolTip(
        QStringLiteral("Pin Chunk"),
        QStringLiteral("P"),
        QStringLiteral("Lock the selected chunk in place so other chunks slide and flow around it.")));
    m_inspectorGhostBtn = makeInspBtn(QStringLiteral("ghost"), QStringLiteral("Ghost"), ActionId::ToggleGhost, true);
    m_inspectorGhostBtn->setToolTip(formatRichToolTip(
        QStringLiteral("Ghost Chunk"),
        QStringLiteral("G"),
        QStringLiteral("Allow the selected chunk to temporarily overlap others until you park it in a new spot.")));
    m_inspectorGroupBtn = makeInspBtn(QStringLiteral("group"), QStringLiteral("Group"), ActionId::GroupChunks, true);
    m_inspectorGroupBtn->setToolTip(formatRichToolTip(
        QStringLiteral("Group / Ungroup Chunks"),
        QStringLiteral("Ctrl+G"),
        QStringLiteral("Lock 2 or more selected chunks together so they slide, nudge, and snap as a single rigid unit.")));
    m_inspectorResetBtn = makeInspBtn(QStringLiteral("reset-pos"), QStringLiteral("Reset"), ActionId::ResetChunk, false);
    m_inspectorResetBtn->setToolTip(formatRichToolTip(
        QStringLiteral("Reset Chunk Position"),
        QStringLiteral("R"),
        QStringLiteral("Return the selected chunk to where it was originally sliced from.")));

    flagGrid->addWidget(m_inspectorPinBtn, 0, 0);
    flagGrid->addWidget(m_inspectorGhostBtn, 0, 1);
    flagGrid->addWidget(m_inspectorGroupBtn, 1, 0);
    flagGrid->addWidget(m_inspectorResetBtn, 1, 1);
    contentLayout->addLayout(flagGrid);

    outerLayout->addWidget(m_rightDockContent, 1);
    return m_rightDockFrame;
}

QWidget* MainWindow::buildRevisionsFooter()
{
    m_footerFrame = new QFrame(this);
    m_footerFrame->setObjectName(QStringLiteral("RevisionsFooter"));
    m_footerFrame->setProperty("toolbarSection", true);

    auto* outer = new QVBoxLayout(m_footerFrame);
    outer->setContentsMargins(10, 6, 10, 6);
    outer->setSpacing(5);

    // Row 1: Revisions strip
    auto* revRow = new QHBoxLayout();
    revRow->setContentsMargins(0, 0, 0, 0);
    revRow->setSpacing(6);

    m_revisionsIconLabel = new QLabel(m_footerFrame);
    m_revisionsIconLabel->setFixedSize(16, 16);
    revRow->addWidget(m_revisionsIconLabel);

    auto* revTitle = new QLabel(QStringLiteral("Revisions:"), m_footerFrame);
    revTitle->setObjectName(QStringLiteral("MutedMiniLabel"));
    revRow->addWidget(revTitle);

    auto* prevRevBtn = new QToolButton(m_footerFrame);
    prevRevBtn->setObjectName(QStringLiteral("PrevRevisionBtn"));
    prevRevBtn->setText(QStringLiteral("◀"));
    prevRevBtn->setFixedSize(24, 24);
    prevRevBtn->setFocusPolicy(Qt::NoFocus);
    connect(prevRevBtn, &QToolButton::clicked, this, [this]() { triggerAction(ActionId::PrevRevision); });
    m_actionButtons.insert(ActionId::PrevRevision, prevRevBtn);
    revRow->addWidget(prevRevBtn);

    m_workingDraftBtn = new QToolButton(m_footerFrame);
    m_workingDraftBtn->setObjectName(QStringLiteral("WorkingDraftBtn"));
    m_workingDraftBtn->setText(QStringLiteral("Working Draft"));
    m_workingDraftBtn->setCheckable(true);
    m_workingDraftBtn->setChecked(true);
    m_workingDraftBtn->setFocusPolicy(Qt::NoFocus);
    m_workingDraftBtn->setCursor(Qt::PointingHandCursor);
    m_workingDraftBtn->setToolTip(formatRichToolTip(
        QStringLiteral("Working Draft"),
        {},
        QStringLiteral("Your live, auto-saved workspace. Switch back here anytime after previewing a saved Layout Revision.")));
    connect(m_workingDraftBtn, &QToolButton::clicked, this, [this]() { switchToRevision(QString()); });
    revRow->addWidget(m_workingDraftBtn);

    m_revisionBtnGroup = new QButtonGroup(m_footerFrame);
    m_revisionBtnGroup->setExclusive(true);
    m_revisionBtnGroup->addButton(m_workingDraftBtn);

    m_revisionsContainer = new QWidget(m_footerFrame);
    m_revisionsLayout = new QHBoxLayout(m_revisionsContainer);
    m_revisionsLayout->setContentsMargins(0, 0, 0, 0);
    m_revisionsLayout->setSpacing(4);
    revRow->addWidget(m_revisionsContainer);

    auto* nextRevBtn = new QToolButton(m_footerFrame);
    nextRevBtn->setObjectName(QStringLiteral("NextRevisionBtn"));
    nextRevBtn->setText(QStringLiteral("▶"));
    nextRevBtn->setFixedSize(24, 24);
    nextRevBtn->setFocusPolicy(Qt::NoFocus);
    connect(nextRevBtn, &QToolButton::clicked, this, [this]() { triggerAction(ActionId::NextRevision); });
    m_actionButtons.insert(ActionId::NextRevision, nextRevBtn);
    revRow->addWidget(nextRevBtn);

    revRow->addStretch(1);

    m_saveRevisionBtn = new QPushButton(QStringLiteral("+ Save Revision"), m_footerFrame);
    m_saveRevisionBtn->setObjectName(QStringLiteral("SaveRevisionBtn"));
    m_saveRevisionBtn->setFocusPolicy(Qt::NoFocus);
    m_saveRevisionBtn->setCursor(Qt::PointingHandCursor);
    connect(m_saveRevisionBtn, &QPushButton::clicked, this,
            [this]() { triggerAction(ActionId::SaveRevision); });
    revRow->addWidget(m_saveRevisionBtn);

    outer->addLayout(revRow);
    outer->addWidget(makeHairline(QFrame::HLine, m_footerFrame));

    // Row 2: Status hint + Zoom controls
    auto* statusRow = new QHBoxLayout();
    statusRow->setContentsMargins(0, 0, 0, 0);
    statusRow->setSpacing(6);

    m_statusHintLabel = new QLabel(
        QStringLiteral("Ready · Tab toggles Chunks/Markup · Space+Drag pans · F1 opens Quick Guide"),
        m_footerFrame);
    m_statusHintLabel->setObjectName(QStringLiteral("StatusHintLabel"));
    m_statusHintLabel->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
    m_statusHintLabel->setCursor(Qt::IBeamCursor);
    m_statusHintLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    statusRow->addWidget(m_statusHintLabel, 1);

    m_copyErrorBtn = new QToolButton(m_footerFrame);
    m_copyErrorBtn->setObjectName(QStringLiteral("CopyErrorBtn"));
    m_copyErrorBtn->setText(QStringLiteral("Copy Error"));
    m_copyErrorBtn->setToolTip(QStringLiteral("Copy full error details to clipboard"));
    m_copyErrorBtn->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_copyErrorBtn->setIconSize(QSize(13, 13));
    m_copyErrorBtn->setFixedHeight(22);
    m_copyErrorBtn->setFocusPolicy(Qt::NoFocus);
    m_copyErrorBtn->setCursor(Qt::PointingHandCursor);
    m_copyErrorBtn->setVisible(false);
    connect(m_copyErrorBtn, &QToolButton::clicked, this, [this]() {
        const QString payload =
            m_lastErrorCopyText.isEmpty() ? m_statusHintLabel->text() : m_lastErrorCopyText;
        copyTextToClipboard(payload);
        flashButtonLabel(m_copyErrorBtn, QStringLiteral("Copied!"), QStringLiteral("Copy Error"), 1400);
    });
    m_iconBindings.push_back({m_copyErrorBtn, QStringLiteral("copy"), 13, false});
    statusRow->addWidget(m_copyErrorBtn);

    m_dismissErrorBtn = new QToolButton(m_footerFrame);
    m_dismissErrorBtn->setObjectName(QStringLiteral("DismissErrorBtn"));
    m_dismissErrorBtn->setText(QStringLiteral("×"));
    m_dismissErrorBtn->setToolTip(QStringLiteral("Dismiss error"));
    m_dismissErrorBtn->setFixedSize(22, 22);
    m_dismissErrorBtn->setFocusPolicy(Qt::NoFocus);
    m_dismissErrorBtn->setCursor(Qt::PointingHandCursor);
    m_dismissErrorBtn->setVisible(false);
    connect(m_dismissErrorBtn, &QToolButton::clicked, this, [this]() {
        showStatusHint(QStringLiteral("Ready · Tab toggles Chunks/Markup · Space+Drag pans · F1 opens Quick Guide"));
    });
    statusRow->addWidget(m_dismissErrorBtn);

    auto makeZoomBtn = [&](ActionId act, const QString& icon, const QString& text) {
        auto* b = new QToolButton(m_footerFrame);
        if (!text.isEmpty()) {
            b->setText(text);
            b->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        }
        b->setIconSize(QSize(14, 14));
        b->setFocusPolicy(Qt::NoFocus);
        b->setFixedHeight(22);
        connect(b, &QToolButton::clicked, this, [this, act]() {
            triggerAction(act);
            refreshZoomLabel();
            m_canvas->setFocus();
        });
        m_actionButtons.insert(act, b);
        m_iconBindings.push_back({b, icon, 14, false});
        return b;
    };

    statusRow->addWidget(makeZoomBtn(ActionId::ZoomOut, QStringLiteral("zoom-out"), {}));
    statusRow->addWidget(makeZoomBtn(ActionId::ZoomFit, QStringLiteral("zoom-fit"), QStringLiteral("Fit")));
    statusRow->addWidget(makeZoomBtn(ActionId::Zoom100, QStringLiteral("zoom-100"), QStringLiteral("100%")));
    statusRow->addWidget(makeZoomBtn(ActionId::ZoomIn, QStringLiteral("zoom-in"), {}));

    m_zoomLabel = new QLabel(QStringLiteral("100%"), m_footerFrame);
    m_zoomLabel->setObjectName(QStringLiteral("ZoomReadoutLabel"));
    m_zoomLabel->setFixedWidth(44);
    m_zoomLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    statusRow->addWidget(m_zoomLabel);

    outer->addLayout(statusRow);
    return m_footerFrame;
}

QFrame* MainWindow::buildWelcomeOverlay()
{
    auto* card = new QFrame(m_canvas);
    card->setObjectName(QStringLiteral("EmptyCanvasBanner"));
    card->setFixedWidth(480);

    auto* v = new QVBoxLayout(card);
    v->setContentsMargins(20, 18, 20, 18);
    v->setSpacing(12);

    auto* title = new QLabel(QStringLiteral("Start a New Capture"), card);
    title->setObjectName(QStringLiteral("WelcomeTitleLabel"));
    title->setAlignment(Qt::AlignCenter);
    v->addWidget(title);

    auto* sub = new QLabel(
        QStringLiteral("Grab the whole screen, a window, a full scrolling web page, or a region—or open an existing screenshot."),
        card);
    sub->setObjectName(QStringLiteral("MutedMiniLabel"));
    sub->setWordWrap(true);
    sub->setAlignment(Qt::AlignCenter);
    v->addWidget(sub);

    auto* grid = new QGridLayout();
    grid->setContentsMargins(0, 4, 0, 0);
    grid->setSpacing(8);

    auto addWelcomeBtn = [&](int row,
                             int col,
                             const QString& iconName,
                             const QString& label,
                             const QString& tip,
                             std::function<void()> onClick,
                             bool isCapture) {
        auto* btn = new QToolButton(card);
        btn->setObjectName(QStringLiteral("WelcomeActionBtn"));
        btn->setText(label);
        btn->setToolTip(tip);
        btn->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        btn->setIconSize(QSize(18, 18));
        btn->setMinimumHeight(38);
        btn->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        btn->setFocusPolicy(Qt::NoFocus);
        btn->setCursor(Qt::PointingHandCursor);
        connect(btn, &QToolButton::clicked, this, [fn = std::move(onClick)]() { fn(); });
        m_iconBindings.push_back({btn, iconName, 18, false});
        if (isCapture) {
            m_captureButtons.push_back(btn);
        }
        grid->addWidget(btn, row, col);
    };

    addWelcomeBtn(0, 0, QStringLiteral("capture-fullscreen"), QStringLiteral("Whole Screen"),
                  formatRichToolTip(
                      QStringLiteral("Capture Whole Screen"),
                      {},
                      QStringLiteral("Hides Decoupage briefly and captures your entire focused display right away.")),
                  [this]() { startInAppCapture(CaptureMode::Fullscreen); }, true);
    addWelcomeBtn(0, 1, QStringLiteral("capture-window"), QStringLiteral("Active / Pick Window"),
                  formatRichToolTip(
                      QStringLiteral("Capture Window"),
                      {},
                      QStringLiteral("Hides Decoupage briefly so you can click any visible window on your workspace."),
                      QStringLiteral("Press Esc to cancel.")),
                  [this]() { startInAppCapture(CaptureMode::Window); }, true);
    addWelcomeBtn(1, 0, QStringLiteral("capture-scroll"), QStringLiteral("Full Page (Scroll)"),
                  formatRichToolTip(
                      QStringLiteral("Capture Full Scrollable Page (Pill-Free)"),
                      {},
                      QStringLiteral("Built-in pill-free scroll stitcher: 1) Click a window or drag over the scrollable page area, 2) Keep your mouse still while Decoupage smoothly auto-scrolls & stitches to the bottom, 3) Move your mouse anytime to stop early."),
                      QStringLiteral("Works cleanly even on full-height tiled windows with zero overlays or duplicate sticky navbars.")),
                  [this]() { startInAppCapture(CaptureMode::Scroll); }, true);
    addWelcomeBtn(1, 1, QStringLiteral("capture-region"), QStringLiteral("Select Region"),
                  formatRichToolTip(
                      QStringLiteral("Capture Custom Region"),
                      {},
                      QStringLiteral("Drag a custom rectangle anywhere on screen to open straight in the slicer.")),
                  [this]() { startInAppCapture(CaptureMode::Region); }, true);
    addWelcomeBtn(2, 0, QStringLiteral("capture-clipboard"), QStringLiteral("From Clipboard"),
                  formatRichToolTip(
                      QStringLiteral("Open from Clipboard"),
                      {},
                      QStringLiteral("Load the PNG screenshot currently sitting on your Wayland clipboard.")),
                  [this]() { openFromClipboard(); }, false);
    addWelcomeBtn(2, 1, QStringLiteral("capture-open"), QStringLiteral("Open File / Session…"),
                  formatRichToolTip(
                      QStringLiteral("Open Image or Saved Session"),
                      {},
                      QStringLiteral("Choose an existing PNG/JPG/WebP screenshot or reopen a saved .decoupage session folder.")),
                  [this]() { openImageDialog(); }, false);

    auto* welcomeTipRow = new QHBoxLayout();
    welcomeTipRow->setContentsMargins(0, 2, 0, 0);
    welcomeTipRow->addStretch(1);
    auto* guideLinkBtn = new QToolButton(card);
    guideLinkBtn->setObjectName(QStringLiteral("WelcomeGuideBtn"));
    guideLinkBtn->setText(QStringLiteral("Quick Guide & Capture Tips (F1)"));
    guideLinkBtn->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    guideLinkBtn->setIconSize(QSize(14, 14));
    guideLinkBtn->setFocusPolicy(Qt::NoFocus);
    guideLinkBtn->setCursor(Qt::PointingHandCursor);
    connect(guideLinkBtn, &QToolButton::clicked, this, &MainWindow::openHelpGuideDialog);
    m_iconBindings.push_back({guideLinkBtn, QStringLiteral("help-guide"), 14, false});
    welcomeTipRow->addWidget(guideLinkBtn);
    welcomeTipRow->addStretch(1);

    v->addLayout(grid);
    v->addLayout(welcomeTipRow);
    return card;
}

void MainWindow::registerWindowShortcuts()
{
    qDeleteAll(m_windowShortcuts);
    m_windowShortcuts.clear();

    const QVector<ActionId> shortcutActions = {
        ActionId::SaveSession,
        ActionId::SaveRevision,
        ActionId::PrevRevision,
        ActionId::NextRevision,
        ActionId::QuickExport,
        ActionId::ExportAs,
        ActionId::OpenSettings,
        ActionId::AiAutoSlice,
    };

    for (ActionId act : shortcutActions) {
        const QKeySequence seq = m_keybinds.binding(act);
        if (seq.isEmpty()) {
            continue;
        }
        auto* sc = new QShortcut(seq, this);
        sc->setContext(Qt::WindowShortcut);
        connect(sc, &QShortcut::activated, this, [this, act]() { triggerAction(act); });
        m_windowShortcuts.push_back(sc);
    }

    auto* helpShortcut = new QShortcut(QKeySequence(Qt::Key_F1), this);
    helpShortcut->setContext(Qt::WindowShortcut);
    connect(helpShortcut, &QShortcut::activated, this, &MainWindow::openHelpGuideDialog);
    m_windowShortcuts.push_back(helpShortcut);

    auto* quitShortcutQ = new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_Q), this);
    quitShortcutQ->setContext(Qt::WindowShortcut);
    connect(quitShortcutQ, &QShortcut::activated, this, &QWidget::close);
    m_windowShortcuts.push_back(quitShortcutQ);

    auto* quitShortcutW = new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_W), this);
    quitShortcutW->setContext(Qt::WindowShortcut);
    connect(quitShortcutW, &QShortcut::activated, this, &QWidget::close);
    m_windowShortcuts.push_back(quitShortcutW);

    auto* copyCloseShortcut = new QShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_C), this);
    copyCloseShortcut->setContext(Qt::WindowShortcut);
    connect(copyCloseShortcut, &QShortcut::activated, this, &MainWindow::copyImageAndClose);
    m_windowShortcuts.push_back(copyCloseShortcut);
}

void MainWindow::refreshShortcutsAndTooltips()
{
    registerWindowShortcuts();

    const bool stopCutMode = m_canvas && (m_canvas->cutMode() == CutMode::StopAtPath);

    for (auto it = m_actionButtons.constBegin(); it != m_actionButtons.constEnd(); ++it) {
        QToolButton* btn = it.value();
        if (!btn) {
            continue;
        }
        const auto meta = KeybindManager::metaForAction(it.key());
        const QKeySequence seq = m_keybinds.binding(it.key());
        const QString baseLabel = meta.has_value() ? meta->label : btn->text();
        const QString shortcutText = seq.isEmpty() ? QString() : seq.toString(QKeySequence::NativeText);
        const ActionHelpText help = actionHelpSpec(it.key(), stopCutMode);
        if (!help.description.isEmpty()) {
            btn->setToolTip(formatRichToolTip(baseLabel, shortcutText, help.description, help.tip));
        } else if (!shortcutText.isEmpty()) {
            btn->setToolTip(QStringLiteral("%1 (%2)").arg(baseLabel, shortcutText));
        } else {
            btn->setToolTip(baseLabel);
        }
    }

    if (m_saveRevisionBtn) {
        const QKeySequence seq = m_keybinds.binding(ActionId::SaveRevision);
        const QString sc = seq.isEmpty() ? QString() : seq.toString(QKeySequence::NativeText);
        const ActionHelpText help = actionHelpSpec(ActionId::SaveRevision, stopCutMode);
        m_saveRevisionBtn->setToolTip(
            formatRichToolTip(QStringLiteral("Save Layout Revision"), sc, help.description, help.tip));
    }
}

void MainWindow::showContextualToolHint(EditorTool tool)
{
    if (m_statusIsError || !m_canvas) {
        return;
    }
    const bool stopCutMode = (m_canvas->cutMode() == CutMode::StopAtPath);
    showStatusHint(toolStatusHint(tool, m_docState.slicedPhase, stopCutMode));
}

void MainWindow::applyThemeAndIcons()
{
    const ThemePalette pal = effectivePalette();
    const QColor accentOverride = effectiveAccentOverride();

    QString qss;
    if (m_config.followOmarchyTheme) {
        qss = m_theme.buildStyleSheet(m_config.chromeOpacity, accentOverride);
    } else {
        OmarchyTheme fallbackTheme;
        qss = fallbackTheme.buildStyleSheet(m_config.chromeOpacity, accentOverride);
    }
    const QColor accent = pal.accent.isValid() ? pal.accent : QColor(0x7a, 0xa2, 0xf7);
    const QColor markupAccent =
        pal.ansi[5].isValid() ? pal.ansi[5] : QColor(0xbb, 0x9a, 0xf7);
    const QColor accentText =
        accent.lightnessF() > 0.62 ? QColor(QStringLiteral("#11131b"))
                                   : QColor(QStringLiteral("#ffffff"));

    qss += QStringLiteral(R"(
QFrame#ActiveLayerPill {
    background-color: %1;
    border: 1px solid %2;
    border-radius: 8px;
}
QToolButton#ChunksLayerBtn:checked {
    background-color: %3;
    color: %4;
    border: 1px solid %3;
    font-weight: 700;
}
QToolButton#MarkupLayerBtn:checked {
    background-color: %5;
    color: %4;
    border: 1px solid %5;
    font-weight: 700;
}
QLabel#SessionTitleLabel {
    font-weight: 600;
    font-size: 13px;
}
QLabel#DirtyDotLabel {
    color: %6;
    font-size: 12px;
}
QLabel#ChunksCardHeader {
    color: %3;
    font-weight: 700;
    font-size: 11px;
    letter-spacing: 0.8px;
}
QLabel#MarkupCardHeader {
    color: %5;
    font-weight: 700;
    font-size: 11px;
    letter-spacing: 0.8px;
}
QLabel#DockSectionHeader, QLabel#SectionSubLabel {
    color: %7;
    font-weight: 700;
    font-size: 10px;
    letter-spacing: 0.7px;
}
QLabel#MutedMiniLabel, QLabel#StatusHintLabel, QLabel#StagingEmptyLabel, QLabel#ZoomReadoutLabel {
    color: %7;
    font-size: 11px;
}
QLabel#FieldMiniLabel {
    font-size: 11px;
}
QLabel#StatusHintLabel[error="true"] {
    color: %9;
    font-weight: 600;
}
QToolButton#CopyErrorBtn {
    color: %9;
    border: 1px solid %9;
    border-radius: 5px;
    padding: 1px 7px;
    font-size: 11px;
    font-weight: 600;
}
QToolButton#DismissErrorBtn {
    color: %7;
    border: 1px solid %2;
    border-radius: 5px;
    padding: 0px;
    font-weight: 700;
}
QFrame#EmptyCanvasBanner {
    background-color: %8;
    border: 1px dashed %2;
    border-radius: 12px;
}
QLabel#WelcomeTitleLabel {
    font-size: 16px;
    font-weight: 700;
}
QFrame#CapturePillFrame {
    background-color: %1;
    border: 1px solid %2;
    border-radius: 8px;
}
QFrame#CapturePillFrame QToolButton {
    border: none;
    background-color: transparent;
    padding: 3px 5px;
    border-radius: 5px;
    font-size: 11px;
    font-weight: 600;
}
QFrame#CapturePillFrame QToolButton:hover {
    background-color: %8;
    color: %3;
}
QToolButton#WelcomeActionBtn {
    padding: 6px 10px;
    border-radius: 8px;
    font-weight: 600;
}
QToolButton#ApplyCutsBtn {
    background-color: %3;
    color: %4;
    border: 1px solid %3;
    font-weight: 600;
}
QToolButton#ApplyCutsBtn:disabled {
    background-color: %1;
    color: %7;
    border: 1px solid %2;
}
QToolButton#ExportSplitBtn {
    background-color: %3;
    color: %4;
    border: 1px solid %3;
    font-weight: 600;
    padding-right: 18px;
}
QToolButton#CopyImageBtn {
    padding-right: 18px;
}
QToolButton#CloseWindowBtn:hover {
    background-color: %9;
    border-color: %9;
}
QPushButton#StagingCardBtn {
    text-align: left;
    padding: 5px 6px;
    border-radius: 7px;
}
QScrollArea#LeftToolbarScroll QToolButton {
    padding: 2px 6px;
}
)")
               .arg(pal.background.name(QColor::HexRgb),
                    pal.border.name(QColor::HexRgb),
                    accent.name(QColor::HexRgb),
                    accentText.name(QColor::HexRgb),
                    markupAccent.name(QColor::HexRgb),
                    pal.warning.name(QColor::HexRgb),
                    pal.foregroundMuted.name(QColor::HexRgb),
                    pal.surface.name(QColor::HexRgb),
                    pal.danger.name(QColor::HexRgb));

    setStyleSheet(qss);

    // Update Markup swatch buttons
    for (int i = 0; i < m_swatchButtons.size(); ++i) {
        QPushButton* sw = m_swatchButtons[i];
        const QColor col = m_swatchColors[i];
        const QColor ring = sw->isChecked() ? pal.foreground : pal.border;
        sw->setStyleSheet(
            QStringLiteral("QPushButton { background-color: %1; border: 2px solid %2; "
                           "border-radius: 10px; padding: 0px; }"
                           "QPushButton:hover { border-color: %3; }")
                .arg(col.name(QColor::HexRgb),
                     ring.name(QColor::HexRgb),
                     accent.name(QColor::HexRgb)));
    }

    if (m_aiPopup) {
        m_aiPopup->setTheme(pal);
    }

    setWindowIcon(IconLoader::load(QStringLiteral("layers-chunks"), accent, 48));

    refreshLayerPanelStyles();
    refreshAllIcons();
}

void MainWindow::refreshLayerPanelStyles()
{
    const ThemePalette pal = effectivePalette();
    const QColor accent = pal.accent.isValid() ? pal.accent : QColor(0x7a, 0xa2, 0xf7);
    const QColor markupAccent =
        pal.ansi[5].isValid() ? pal.ansi[5] : QColor(0xbb, 0x9a, 0xf7);
    const bool chunksActive = !m_canvas || (m_canvas->activeLayer() == ActiveLayer::Chunks);

    if (m_chunksCard) {
        m_chunksCard->setStyleSheet(
            QStringLiteral("QFrame#ChunksToolbarCard { border: 1.5px solid %1; border-radius: 9px; }")
                .arg(chunksActive ? accent.name(QColor::HexRgb) : pal.border.name(QColor::HexRgb)));
    }
    if (m_markupCard) {
        m_markupCard->setStyleSheet(
            QStringLiteral("QFrame#MarkupToolbarCard { border: 1.5px solid %1; border-radius: 9px; }")
                .arg(!chunksActive ? markupAccent.name(QColor::HexRgb)
                                   : pal.border.name(QColor::HexRgb)));
    }
}

void MainWindow::refreshAllIcons()
{
    const ThemePalette pal = effectivePalette();
    const QColor accent = pal.accent.isValid() ? pal.accent : QColor(0x7a, 0xa2, 0xf7);
    const QColor fg = pal.foreground.isValid() ? pal.foreground : QColor(0xc0, 0xca, 0xf5);
    const QColor accentText =
        accent.lightnessF() > 0.62 ? QColor(QStringLiteral("#11131b"))
                                   : QColor(QStringLiteral("#ffffff"));

    for (const IconBinding& binding : m_iconBindings) {
        if (!binding.button) {
            continue;
        }
        QColor tint = fg;
        if (binding.button == m_copyErrorBtn) {
            tint = pal.danger.isValid() ? pal.danger : fg;
        } else if (binding.button == m_exportBtn
            || (binding.button == m_actionButtons.value(ActionId::ApplyCuts)
                && binding.button->isEnabled())
            || (binding.button == m_chunksLayerBtn && binding.button->isChecked())
            || (binding.button == m_markupLayerBtn && binding.button->isChecked())) {
            tint = accentText;
        } else if (binding.useAccentWhenChecked && binding.button->isChecked()) {
            tint = accent;
        }
        binding.button->setIcon(IconLoader::load(binding.iconName, tint, binding.px));
    }

    if (m_revisionsIconLabel) {
        m_revisionsIconLabel->setPixmap(
            IconLoader::renderPixmap(QStringLiteral("revisions"), pal.foregroundMuted, 16));
    }
}

void MainWindow::syncLayerAndToolButtons()
{
    if (!m_canvas) {
        return;
    }

    const ActiveLayer layer = m_canvas->activeLayer();
    const EditorTool tool = m_canvas->activeTool();

    if (layer == ActiveLayer::Chunks) {
        if (m_chunksLayerBtn) {
            m_chunksLayerBtn->setChecked(true);
        }
    } else if (m_markupLayerBtn) {
        m_markupLayerBtn->setChecked(true);
    }

    auto setToolChecked = [this](ActionId act, bool checked) {
        if (QToolButton* b = m_actionButtons.value(act, nullptr)) {
            b->setChecked(checked);
        }
    };

    setToolChecked(ActionId::SelectMove, tool == EditorTool::SelectMove);
    setToolChecked(ActionId::SliceH, tool == EditorTool::SliceH);
    setToolChecked(ActionId::SliceV, tool == EditorTool::SliceV);
    setToolChecked(ActionId::SliceEraser, tool == EditorTool::SliceEraser);
    setToolChecked(ActionId::RippleBand,
                   tool == EditorTool::RippleH || tool == EditorTool::RippleV);
    setToolChecked(ActionId::AiFill, tool == EditorTool::AiSlot);
    setToolChecked(ActionId::ToggleDiffOutlines, m_canvas->showDiffOutlines());

    setToolChecked(ActionId::MarkupSelect, tool == EditorTool::MarkupSelect);
    setToolChecked(ActionId::MarkupPencil, tool == EditorTool::MarkupPencil);
    setToolChecked(ActionId::MarkupArrow, tool == EditorTool::MarkupArrow);
    setToolChecked(ActionId::MarkupRect, tool == EditorTool::MarkupRect);
    setToolChecked(ActionId::MarkupEllipse, tool == EditorTool::MarkupEllipse);
    setToolChecked(ActionId::MarkupLine, tool == EditorTool::MarkupLine);
    setToolChecked(ActionId::MarkupText, tool == EditorTool::MarkupText);
    setToolChecked(ActionId::MarkupBadge, tool == EditorTool::MarkupBadge);
    setToolChecked(ActionId::MarkupEraser, tool == EditorTool::MarkupEraser);

    if (QToolButton* rippleBtn = m_actionButtons.value(ActionId::RippleBand, nullptr)) {
        const QString iconName =
            (tool == EditorTool::RippleV) ? QStringLiteral("ripple-v") : QStringLiteral("ripple-h");
        for (IconBinding& ib : m_iconBindings) {
            if (ib.button == rippleBtn) {
                ib.iconName = iconName;
                break;
            }
        }
        rippleBtn->setText(tool == EditorTool::RippleV ? QStringLiteral("Ripple V")
                                                         : QStringLiteral("Ripple H"));
    }

    refreshLayerPanelStyles();
    refreshAllIcons();
}

void MainWindow::syncCutModeButton()
{
    QToolButton* btn = m_actionButtons.value(ActionId::ToggleCutMode, nullptr);
    if (!btn || !m_canvas) {
        return;
    }

    const bool stopMode = (m_canvas->cutMode() == CutMode::StopAtPath);
    btn->setChecked(stopMode);
    btn->setText(stopMode ? QStringLiteral("Stop") : QStringLiteral("Cull"));
    const QString iconName = stopMode ? QStringLiteral("mode-stop") : QStringLiteral("mode-cull");
    for (IconBinding& ib : m_iconBindings) {
        if (ib.button == btn) {
            ib.iconName = iconName;
            break;
        }
    }
    const QKeySequence seq = m_keybinds.binding(ActionId::ToggleCutMode);
    const ActionHelpText help = actionHelpSpec(ActionId::ToggleCutMode, stopMode);
    btn->setToolTip(formatRichToolTip(
        stopMode ? QStringLiteral("Stop-at-Path Cut Mode") : QStringLiteral("Cull (Pass-Through) Cut Mode"),
        seq.isEmpty() ? QString() : seq.toString(QKeySequence::NativeText),
        help.description,
        help.tip));
    refreshAllIcons();
}

void MainWindow::syncActionEnablement()
{
    const bool hasSource = !m_session.sourceImage.isNull();
    const bool hasDoc = hasSource || m_docState.slicedPhase || !m_docState.chunks.chunks().isEmpty();
    const bool phase2 = m_docState.slicedPhase;
    const bool hasSel = m_canvas && !m_canvas->selectedChunkIds().isEmpty();

    auto setActEnabled = [this](ActionId act, bool en) {
        if (QToolButton* b = m_actionButtons.value(act, nullptr)) {
            b->setEnabled(en);
        }
    };

    setActEnabled(ActionId::ToggleCutMode, hasSource && !phase2);
    setActEnabled(ActionId::SliceEraser, hasSource && !phase2);
    setActEnabled(ActionId::AiAutoSlice, hasSource && !phase2);
    setActEnabled(ActionId::ApplyCuts, hasSource && !phase2);
    setActEnabled(ActionId::SliceH, hasSource);
    setActEnabled(ActionId::SliceV, hasSource);
    setActEnabled(ActionId::SelectMove, hasDoc);

    setActEnabled(ActionId::ToggleGhost, phase2 && hasSel);
    setActEnabled(ActionId::TogglePin, phase2 && hasSel);
    setActEnabled(ActionId::StageChunk, phase2 && hasSel);
    setActEnabled(ActionId::DuplicateChunk, phase2 && hasSel);
    setActEnabled(ActionId::DeleteChunk, phase2 && hasSel);
    setActEnabled(ActionId::EdgeAlignCycle,
                  phase2 && m_canvas && m_canvas->selectedChunkIds().size() == 1);
    setActEnabled(ActionId::WeldChunks,
                  phase2 && m_canvas && m_canvas->selectedChunkIds().size() >= 2);
    setActEnabled(ActionId::RippleBand, phase2);
    setActEnabled(ActionId::ResetChunk, phase2 && hasSel);
    setActEnabled(ActionId::ToggleDiffOutlines, phase2);
    setActEnabled(ActionId::AiFill, phase2);

    setActEnabled(ActionId::SaveSession, hasDoc);
    setActEnabled(ActionId::CopyImage, hasDoc);
    setActEnabled(ActionId::QuickExport, hasDoc);
    if (m_copyAndCloseAction) {
        m_copyAndCloseAction->setEnabled(hasDoc);
    }
    if (m_exportQuickAction) {
        m_exportQuickAction->setEnabled(hasDoc);
    }
    if (m_exportQuickAndCloseAction) {
        m_exportQuickAndCloseAction->setEnabled(hasDoc);
    }
    if (m_exportAsAction) {
        m_exportAsAction->setEnabled(hasDoc);
    }
    if (m_exportSlicesAction) {
        const bool canExportSlices = phase2 && !m_docState.chunks.chunks().isEmpty();
        m_exportSlicesAction->setEnabled(canExportSlices);
        m_exportSlicesAction->setToolTip(
            canExportSlices
                ? QStringLiteral("Export each chunk as slice_XX.png with manifest.json")
                : QStringLiteral("Apply cuts first to slice the image into individual pieces."));
    }
    if (m_copyNotesBtn) {
        m_copyNotesBtn->setEnabled(hasDoc);
    }
    if (m_saveRevisionBtn) {
        m_saveRevisionBtn->setEnabled(hasDoc);
    }
    setActEnabled(ActionId::PrevRevision, !m_session.revisions.isEmpty());
    setActEnabled(ActionId::NextRevision, !m_session.revisions.isEmpty());

    refreshAllIcons();
}

void MainWindow::refreshHeaderSessionInfo()
{
    const QString title = m_session.title.isEmpty() ? QStringLiteral("No Image Open") : m_session.title;
    if (m_sessionTitleLabel) {
        m_sessionTitleLabel->setText(title);
        m_sessionTitleLabel->setToolTip(m_session.sessionDir);
    }
    if (m_dirtyDotLabel) {
        m_dirtyDotLabel->setVisible(m_session.workingDraftDirty && m_session.viewedRevisionId.isEmpty());
    }
    if (m_session.title.isEmpty()) {
        setWindowTitle(QStringLiteral("Omarchy Image Decoupage"));
    } else {
        const QString dirtyStar = m_session.workingDraftDirty ? QStringLiteral(" *") : QString();
        setWindowTitle(QStringLiteral("%1%2 — Omarchy Image Decoupage").arg(title, dirtyStar));
    }
}

void MainWindow::refreshStagingTray()
{
    if (!m_stagingCardsLayout) {
        return;
    }

    for (QPushButton* btn : std::as_const(m_stagingCardButtons)) {
        if (btn) {
            m_stagingCardsLayout->removeWidget(btn);
            btn->deleteLater();
        }
    }
    m_stagingCardButtons.clear();

    const QVector<int> stagedIds = m_docState.chunks.stagedChunkIds();
    if (m_stagingHeaderLabel) {
        m_stagingHeaderLabel->setText(QStringLiteral("STAGING TRAY (%1)").arg(stagedIds.size()));
    }
    if (m_stagingEmptyLabel) {
        m_stagingEmptyLabel->setVisible(stagedIds.isEmpty());
    }

    const int insertBase = 1; // index 0 is m_stagingEmptyLabel; stretch stays at end
    int offset = 0;
    for (int id : stagedIds) {
        const Chunk* c = m_docState.chunks.find(id);
        if (!c) {
            continue;
        }
        auto* card = new QPushButton(m_rightDockContent);
        card->setObjectName(QStringLiteral("StagingCardBtn"));
        card->setFocusPolicy(Qt::NoFocus);
        card->setCursor(Qt::PointingHandCursor);
        card->setIconSize(QSize(56, 40));

        const QImage img = c->activeImage();
        if (!img.isNull()) {
            const QPixmap thumb = QPixmap::fromImage(
                img.scaled(56, 40, Qt::KeepAspectRatio, Qt::SmoothTransformation));
            card->setIcon(QIcon(thumb));
        }

        const QString aiTag = c->isAiCreated ? QStringLiteral(" · AI") : QString();
        card->setText(QStringLiteral("Chunk #%1\n%2×%3%4")
                          .arg(c->id)
                          .arg(c->size.width())
                          .arg(c->size.height())
                          .arg(aiTag));
        card->setToolTip(QStringLiteral("Click to restore Chunk #%1 to canvas").arg(c->id));

        connect(card, &QPushButton::clicked, this, [this, id]() { unstageChunkFromTray(id); });

        m_stagingCardsLayout->insertWidget(insertBase + offset++, card);
        m_stagingCardButtons.insert(id, card);
    }
}

void MainWindow::refreshChunkInspector()
{
    if (!m_canvas || !m_inspectorTargetLabel) {
        return;
    }

    m_updatingInspector = true;
    const QVector<int> selIds = m_canvas->selectedChunkIds();

    QVector<const Chunk*> selChunks;
    for (int id : selIds) {
        if (const Chunk* c = m_docState.chunks.find(id); c && !c->staged) {
            selChunks.push_back(c);
        }
    }

    const bool hasSel = !selChunks.isEmpty();
    const bool singleSel = (selChunks.size() == 1);

    if (!hasSel) {
        m_inspectorTargetLabel->setText(QStringLiteral("No chunk selected"));
        m_opacitySlider->setEnabled(false);
        m_opacitySlider->setValue(100);
        m_opacityValueLabel->setText(QStringLiteral("100%"));
        m_prevVariantBtn->setEnabled(false);
        m_nextVariantBtn->setEnabled(false);
        m_regenVariantBtn->setEnabled(false);
        m_variantValueLabel->setText(QStringLiteral("—"));
        m_inspectorPinBtn->setEnabled(false);
        m_inspectorPinBtn->setChecked(false);
        m_inspectorGhostBtn->setEnabled(false);
        m_inspectorGhostBtn->setChecked(false);
        m_inspectorGroupBtn->setEnabled(false);
        m_inspectorGroupBtn->setChecked(false);
        m_inspectorResetBtn->setEnabled(false);
        m_updatingInspector = false;
        return;
    }

    if (singleSel) {
        const Chunk* c = selChunks.first();
        m_inspectorTargetLabel->setText(QStringLiteral("Chunk #%1 · %2×%3")
                                            .arg(c->id)
                                            .arg(c->size.width())
                                            .arg(c->size.height()));
        const int opPct = std::clamp(qRound(c->opacity * 100.0), 10, 100);
        m_opacitySlider->setEnabled(true);
        m_opacitySlider->setValue(opPct);
        m_opacityValueLabel->setText(QStringLiteral("%1%").arg(opPct));

        const int varCount = static_cast<int>(c->variants.size());
        const int varIdx = varCount > 0 ? std::clamp(c->activeVariant, 0, varCount - 1) : 0;
        m_variantValueLabel->setText(
            varCount > 0 ? QStringLiteral("%1 / %2").arg(varIdx + 1).arg(varCount)
                         : QStringLiteral("1 / 1"));
        m_prevVariantBtn->setEnabled(varCount >= 2);
        m_nextVariantBtn->setEnabled(varCount >= 2);
        m_regenVariantBtn->setEnabled(true);
    } else {
        m_inspectorTargetLabel->setText(QStringLiteral("%1 chunks selected").arg(selChunks.size()));
        const int opPct = std::clamp(qRound(selChunks.first()->opacity * 100.0), 10, 100);
        m_opacitySlider->setEnabled(true);
        m_opacitySlider->setValue(opPct);
        m_opacityValueLabel->setText(QStringLiteral("%1%").arg(opPct));
        m_variantValueLabel->setText(QStringLiteral("—"));
        m_prevVariantBtn->setEnabled(false);
        m_nextVariantBtn->setEnabled(false);
        m_regenVariantBtn->setEnabled(false);
    }

    bool allPinned = true;
    bool allGhosted = true;
    int commonGroup = -1;
    bool sameGroup = true;
    for (const Chunk* c : selChunks) {
        allPinned = allPinned && c->pinned;
        allGhosted = allGhosted && c->ghosted;
        if (commonGroup < 0) {
            commonGroup = c->groupId;
        } else if (c->groupId != commonGroup) {
            sameGroup = false;
        }
    }

    m_inspectorPinBtn->setEnabled(true);
    m_inspectorPinBtn->setChecked(allPinned);
    m_inspectorGhostBtn->setEnabled(true);
    m_inspectorGhostBtn->setChecked(allGhosted);
    m_inspectorGroupBtn->setEnabled(selChunks.size() >= 2);
    m_inspectorGroupBtn->setChecked(sameGroup && commonGroup > 0);
    m_inspectorResetBtn->setEnabled(true);

    if (QToolButton* pinToolbar = m_actionButtons.value(ActionId::TogglePin, nullptr)) {
        pinToolbar->setChecked(allPinned);
    }
    if (QToolButton* ghostToolbar = m_actionButtons.value(ActionId::ToggleGhost, nullptr)) {
        ghostToolbar->setChecked(allGhosted);
    }

    m_updatingInspector = false;
    refreshAllIcons();
}

void MainWindow::refreshRevisionsStrip()
{
    if (!m_revisionsLayout || !m_workingDraftBtn) {
        return;
    }

    const QString dirtyMark = m_session.workingDraftDirty ? QStringLiteral(" ●") : QString();
    m_workingDraftBtn->setText(QStringLiteral("Working Draft%1").arg(dirtyMark));
    for (QToolButton* btn : std::as_const(m_revisionButtons)) {
        if (btn) {
            if (m_revisionBtnGroup) {
                m_revisionBtnGroup->removeButton(btn);
            }
            m_revisionsLayout->removeWidget(btn);
            btn->deleteLater();
        }
    }
    m_revisionButtons.clear();

    bool matchedViewed = m_session.viewedRevisionId.isEmpty();
    if (matchedViewed) {
        m_workingDraftBtn->setChecked(true);
    }

    for (const LayoutRevision& rev : m_session.revisions) {
        auto* btn = new QToolButton(m_revisionsContainer);
        btn->setObjectName(QStringLiteral("RevisionPillBtn_%1").arg(rev.id));
        btn->setText(rev.name);
        btn->setCheckable(true);
        btn->setFocusPolicy(Qt::NoFocus);
        btn->setCursor(Qt::PointingHandCursor);
        btn->setContextMenuPolicy(Qt::CustomContextMenu);
        btn->setToolTip(QStringLiteral("%1 — right-click to rename, update, or delete").arg(rev.name));
        if (m_revisionBtnGroup) {
            m_revisionBtnGroup->addButton(btn);
        }
        if (m_session.viewedRevisionId == rev.id) {
            btn->setChecked(true);
            matchedViewed = true;
        }

        const QString revId = rev.id;
        connect(btn, &QToolButton::clicked, this, [this, revId]() { switchToRevision(revId); });
        connect(btn, &QWidget::customContextMenuRequested, this, [this, btn, revId](const QPoint& pos) {
            QMenu menu(btn);
            QAction* actRename = menu.addAction(QStringLiteral("Rename Revision…"));
            QAction* actUpdate = menu.addAction(QStringLiteral("Update with Current View"));
            QAction* actDelete = menu.addAction(QStringLiteral("Delete Revision"));

            QAction* chosen = menu.exec(btn->mapToGlobal(pos));
            if (chosen == actRename) {
                QString currentName;
                for (const LayoutRevision& r : m_session.revisions) {
                    if (r.id == revId) {
                        currentName = r.name;
                        break;
                    }
                }
                bool ok = false;
                const QString nextName = QInputDialog::getText(
                    this, QStringLiteral("Rename Revision"), QStringLiteral("Revision name:"),
                    QLineEdit::Normal, currentName, &ok);
                if (ok && SessionStore::renameRevision(m_session, revId, nextName)) {
                    refreshRevisionsStrip();
                    m_autoSaveTimer.start();
                }
            } else if (chosen == actUpdate) {
                if (SessionStore::updateRevision(m_session, revId, m_docState)) {
                    refreshRevisionsStrip();
                    m_autoSaveTimer.start();
                    showStatusHint(QStringLiteral("Updated revision snapshot."));
                }
            } else if (chosen == actDelete) {
                deleteRevisionById(revId);
            }
        });

        m_revisionsLayout->addWidget(btn);
        m_revisionButtons.insert(revId, btn);
    }

    if (!matchedViewed) {
        m_workingDraftBtn->setChecked(true);
    }

    syncActionEnablement();
}

void MainWindow::refreshZoomLabel()
{
    if (!m_zoomLabel || !m_canvas) {
        return;
    }
    const int pct = std::max(1, qRound(m_canvas->zoomFactor() * 100.0));
    const QString txt = QStringLiteral("%1%").arg(pct);
    if (m_zoomLabel->text() != txt) {
        m_zoomLabel->setText(txt);
    }
}

void MainWindow::refreshWelcomeOverlay()
{
    if (!m_emptyCanvasBanner || !m_canvas) {
        return;
    }
    const bool showBanner =
        m_session.sourceImage.isNull() && !m_docState.slicedPhase && m_docState.chunks.chunks().isEmpty();
    m_emptyCanvasBanner->setVisible(showBanner);
    if (showBanner) {
        m_emptyCanvasBanner->adjustSize();
        const int x = std::max(12, (m_canvas->width() - m_emptyCanvasBanner->width()) / 2);
        const int y = std::max(12, (m_canvas->height() - m_emptyCanvasBanner->height()) / 2);
        m_emptyCanvasBanner->move(x, y);
        m_emptyCanvasBanner->raise();
    }
}

void MainWindow::populateRecentMenu()
{
    if (!m_recentMenu) {
        return;
    }
    m_recentMenu->clear();

    QAction* actOpenImg = m_recentMenu->addAction(QStringLiteral("Open Image…"));
    QAction* actOpenSession = m_recentMenu->addAction(QStringLiteral("Open Session (.decoupage)…"));
    QAction* actClip = m_recentMenu->addAction(QStringLiteral("Open from Clipboard"));
    QAction* actSaveAs = m_recentMenu->addAction(QStringLiteral("Save Session As…"));
    actSaveAs->setEnabled(!m_session.sourceImage.isNull() || m_docState.slicedPhase);

    connect(actOpenImg, &QAction::triggered, this, &MainWindow::openImageDialog);
    connect(actOpenSession, &QAction::triggered, this, &MainWindow::openSessionDialog);
    connect(actClip, &QAction::triggered, this, [this]() { openFromClipboard(); });
    connect(actSaveAs, &QAction::triggered, this, &MainWindow::saveSessionAsDialog);

    const QVector<RecentSessionEntry> recents = SessionStore::loadRecents(m_paths.recentPath);
    if (!recents.isEmpty()) {
        m_recentMenu->addSeparator();
        QAction* hdr = m_recentMenu->addAction(QStringLiteral("Recent Sessions"));
        hdr->setEnabled(false);

        for (const RecentSessionEntry& entry : recents) {
            const QString label = QStringLiteral("%1  (%2 chunks · %3 revs)")
                                      .arg(entry.title.isEmpty() ? QFileInfo(entry.sessionDir).baseName()
                                                                 : entry.title)
                                      .arg(entry.chunkCount)
                                      .arg(entry.revisionCount);
            QAction* act = m_recentMenu->addAction(label);
            const QString dir = entry.sessionDir;
            connect(act, &QAction::triggered, this, [this, dir]() { openSessionDir(dir); });
        }
    }
}

void MainWindow::openImageDialog()
{
    const QString path = QFileDialog::getOpenFileName(
        this,
        QStringLiteral("Open Image or Session"),
        QDir::homePath(),
        QStringLiteral("Images & Sessions (*.png *.jpg *.jpeg *.webp *.bmp session.json);;"
                       "Images (*.png *.jpg *.jpeg *.webp *.bmp);;"
                       "Decoupage Sessions (session.json);;All Files (*)"));
    if (!path.isEmpty()) {
        openImageFile(path);
    }
}

void MainWindow::openSessionDialog()
{
    const QString dir = QFileDialog::getExistingDirectory(
        this, QStringLiteral("Open .decoupage Session Bundle"), m_paths.sessionsDir);
    if (!dir.isEmpty()) {
        openSessionDir(dir);
    }
}

void MainWindow::saveSessionAsDialog()
{
    QString dir = QFileDialog::getSaveFileName(
        this,
        QStringLiteral("Save Session Bundle As"),
        QDir::home().filePath(sanitizeFilenameStem(m_session.title) + QStringLiteral(".decoupage")),
        QStringLiteral("Decoupage Session (*.decoupage)"));
    if (dir.isEmpty()) {
        return;
    }
    if (!dir.endsWith(QStringLiteral(".decoupage"), Qt::CaseInsensitive)) {
        dir += QStringLiteral(".decoupage");
    }
    saveSessionAs(dir);
}

void MainWindow::exportSingleImageDialog()
{
    const QString defaultDir = expandUserPath(m_config.defaultExportDir);
    QDir().mkpath(defaultDir);
    const QString initial = QDir(defaultDir).filePath(
        sanitizeFilenameStem(m_session.title) + QStringLiteral(".png"));
    const QString filePath = QFileDialog::getSaveFileName(
        this, QStringLiteral("Export Single PNG"), initial, QStringLiteral("PNG Image (*.png)"));
    if (!filePath.isEmpty()) {
        exportSingleImageTo(filePath);
    }
}

void MainWindow::exportSlicesDialog()
{
    const QString defaultDir = expandUserPath(m_config.defaultExportDir);
    QDir().mkpath(defaultDir);
    const QString dir =
        QFileDialog::getExistingDirectory(this, QStringLiteral("Export Individual Slices"), defaultDir);
    if (!dir.isEmpty()) {
        exportSlicesTo(dir);
    }
}

void MainWindow::cancelPendingSessionWork()
{
    m_autoSaveTimer.stop();
    if (m_autoSlicerWorker) {
        m_autoSlicerWorker->cancel();
    }
    if (m_chunkFillWorker) {
        m_chunkFillWorker->cancel();
    }
    if (m_canvas) {
        m_canvas->setAiBusyRect(std::nullopt);
    }
}

void MainWindow::closeActiveSessionAndReleaseLock(bool flushSave)
{
    cancelPendingSessionWork();
    if (!m_session.sessionDir.isEmpty()) {
        if (flushSave) {
            saveCurrentSession();
        }
        SessionStore::releaseLock(m_session.sessionDir);
    }
}

void MainWindow::bindLoadedSession(SessionData loaded)
{
    m_session = std::move(loaded);
    if (m_session.viewedRevisionId.isEmpty()) {
        m_docState = m_session.workingDraft;
    } else {
        m_docState = SessionStore::viewRevision(m_session, m_session.viewedRevisionId);
    }

    m_undoStack->clear();
    m_canvas->bindState(
        &m_docState, m_undoStack, &m_session.sourceImage, &m_theme, &m_config, &m_keybinds);
    m_canvas->setActiveLayer(ActiveLayer::Chunks);
    m_canvas->setActiveTool(
        m_docState.slicedPhase ? EditorTool::SelectMove : EditorTool::SliceH);

    syncLayerAndToolButtons();
    syncCutModeButton();
    syncActionEnablement();
    refreshHeaderSessionInfo();
    refreshStagingTray();
    refreshChunkInspector();
    refreshRevisionsStrip();
    refreshZoomLabel();
    refreshWelcomeOverlay();
    m_canvas->setFocus();
}

bool MainWindow::openImageFile(const QString& pngPath, const QString& titleOverride)
{
    const QFileInfo info(pngPath);
    if (info.isDir() || pngPath.endsWith(QStringLiteral(".decoupage"), Qt::CaseInsensitive)) {
        return openSessionDir(pngPath);
    }
    if (info.fileName().compare(QStringLiteral("session.json"), Qt::CaseInsensitive) == 0) {
        return openSessionDir(info.absolutePath());
    }

    const QImage img(pngPath);
    if (img.isNull()) {
        showStatusHint(QStringLiteral("Failed to open image: %1").arg(pngPath), true);
        return false;
    }

    closeActiveSessionAndReleaseLock(true);

    const QString sessionDir = SessionStore::createManagedSessionDir(m_paths.sessionsDir);
    if (sessionDir.isEmpty()) {
        showStatusHint(QStringLiteral("Failed to create session directory in %1").arg(m_paths.sessionsDir), true);
        return false;
    }
    SessionStore::acquireLock(sessionDir);

    SessionData next;
    next.sessionDir = sessionDir;
    const QString rawBase = info.completeBaseName();
    if (!titleOverride.trimmed().isEmpty()) {
        next.title = titleOverride.trimmed();
    } else if (rawBase.isEmpty() || rawBase.startsWith(QStringLiteral("omarchy-decoupage-capture-"))
               || rawBase.startsWith(QStringLiteral("omarchy-decoupage-scroll-"))) {
        next.title = QStringLiteral("Capture %1")
                         .arg(QDateTime::currentDateTime().toString(QStringLiteral("HH:mm")));
    } else {
        next.title = rawBase;
    }
    next.sourceImage = img;
    next.isManagedScratch = true;
    next.workingDraft = DocumentState{};
    next.workingDraft.slicedPhase = false;
    next.workingDraft.sliceGraph = SliceGraph(img.size());
    next.workingDraftDirty = false;
    next.viewedRevisionId.clear();

    bindLoadedSession(std::move(next));
    saveCurrentSession();
    showStatusHint(QStringLiteral("Opened %1 (%2×%3)")
                       .arg(m_session.title)
                       .arg(m_session.sourceImage.width())
                       .arg(m_session.sourceImage.height()));
    return true;
}

bool MainWindow::openSessionDir(const QString& decoupageDir)
{
    if (decoupageDir.isEmpty()) {
        return false;
    }

    qint64 holderPid = 0;
    if (!SessionStore::acquireLock(decoupageDir, &holderPid)) {
        const QString msg = holderPid > 0
            ? QStringLiteral("Session is locked by running process PID %1.").arg(holderPid)
            : QStringLiteral("Session directory is locked by another process.");
        showStatusHint(msg);
        if (!isHeadlessOffscreen()) {
            QMessageBox::warning(this, QStringLiteral("Session Locked"), msg);
        }
        return false;
    }

    const QString targetClean = QDir::cleanPath(decoupageDir);
    const bool sameDir =
        !m_session.sessionDir.isEmpty() && QDir::cleanPath(m_session.sessionDir) == targetClean;

    QString err;
    std::optional<SessionData> loaded = SessionStore::loadSession(decoupageDir, &err);
    if (!loaded.has_value()) {
        if (!sameDir) {
            SessionStore::releaseLock(decoupageDir);
        }
        showStatusHint(err.isEmpty() ? QStringLiteral("Failed to load session.") : err);
        return false;
    }

    // Close previous session (or clear pending autosave / AI jobs if reopening same session dir)
    if (!m_session.sessionDir.isEmpty() && !sameDir) {
        closeActiveSessionAndReleaseLock(true);
    } else {
        cancelPendingSessionWork();
    }

    bindLoadedSession(std::move(*loaded));
    showStatusHint(QStringLiteral("Opened session: %1").arg(m_session.title));
    return true;
}

bool MainWindow::openFromClipboard()
{
    QImage img;
    if (const QClipboard* cb = QGuiApplication::clipboard()) {
        img = cb->image();
    }

    if (img.isNull() && !isHeadlessOffscreen()) {
        const QString wlPaste = QStandardPaths::findExecutable(QStringLiteral("wl-paste"));
        if (!wlPaste.isEmpty()) {
            QProcess proc;
            proc.start(wlPaste, {QStringLiteral("--type"), QStringLiteral("image/png")});
            if (proc.waitForFinished(800) && proc.exitStatus() == QProcess::NormalExit
                && proc.exitCode() == 0) {
                img.loadFromData(proc.readAllStandardOutput(), "PNG");
            }
        }
    }

    if (img.isNull()) {
        showStatusHint(QStringLiteral("Clipboard does not contain an image."));
        return false;
    }

    closeActiveSessionAndReleaseLock(true);

    const QString sessionDir = SessionStore::createManagedSessionDir(m_paths.sessionsDir);
    if (sessionDir.isEmpty()) {
        return false;
    }
    SessionStore::acquireLock(sessionDir);

    SessionData next;
    next.sessionDir = sessionDir;
    next.title = QStringLiteral("Clipboard %1")
                     .arg(QDateTime::currentDateTime().toString(QStringLiteral("HH:mm:ss")));
    next.sourceImage = img;
    next.isManagedScratch = true;
    next.workingDraft = DocumentState{};
    next.workingDraft.slicedPhase = false;
    next.workingDraft.sliceGraph = SliceGraph(img.size());
    next.workingDraftDirty = false;
    next.viewedRevisionId.clear();

    bindLoadedSession(std::move(next));
    saveCurrentSession();
    showStatusHint(QStringLiteral("Loaded clipboard image (%1×%2)")
                       .arg(m_session.sourceImage.width())
                       .arg(m_session.sourceImage.height()));
    return true;
}

void MainWindow::setCaptureHelperOverrideForTest(const QString& helperPath)
{
    m_captureHelperOverride = helperPath;
}

QString MainWindow::resolveCaptureHelperPath() const
{
    if (!m_captureHelperOverride.trimmed().isEmpty()) {
        return m_captureHelperOverride.trimmed();
    }
    const QString inPath = QStandardPaths::findExecutable(QStringLiteral("omarchy-decoupage-capture"));
    if (!inPath.isEmpty()) {
        return inPath;
    }
    const QString localBin = QDir::home().filePath(QStringLiteral(".local/bin/omarchy-decoupage-capture"));
    if (QFileInfo::exists(localBin) && QFileInfo(localBin).isExecutable()) {
        return localBin;
    }
    const QString repoCandidate =
        QDir(QCoreApplication::applicationDirPath())
            .absoluteFilePath(QStringLiteral("../../bin/omarchy-decoupage-capture"));
    if (QFileInfo::exists(repoCandidate) && QFileInfo(repoCandidate).isExecutable()) {
        return repoCandidate;
    }
    return {};
}

void MainWindow::startInAppCapture(CaptureMode mode)
{
    if (mode == CaptureMode::Clipboard) {
        openFromClipboard();
        return;
    }
    if (m_captureProc && m_captureProc->state() != QProcess::NotRunning) {
        showStatusHint(QStringLiteral("A capture is already in progress…"));
        return;
    }

    const QString helper = resolveCaptureHelperPath();
    if (helper.isEmpty()) {
        showStatusHint(
            QStringLiteral("Capture helper 'omarchy-decoupage-capture' not found — run ./scripts/install.sh."),
            true);
        return;
    }

    QString modeArg;
    QString titlePrefix;
    switch (mode) {
    case CaptureMode::Fullscreen:
        modeArg = QStringLiteral("fullscreen");
        titlePrefix = QStringLiteral("Whole Screen");
        break;
    case CaptureMode::Window:
        modeArg = QStringLiteral("window");
        titlePrefix = QStringLiteral("Window Capture");
        break;
    case CaptureMode::Scroll:
        modeArg = QStringLiteral("scroll");
        titlePrefix = QStringLiteral("Full Page");
        break;
    case CaptureMode::Region:
    default:
        modeArg = QStringLiteral("region");
        titlePrefix = QStringLiteral("Region Capture");
        break;
    }

    // Preserve any active edits before leaving the window to capture.
    if (!m_session.sessionDir.isEmpty()) {
        saveCurrentSession();
    }

    if (mode == CaptureMode::Scroll && !confirmScrollCaptureGuide()) {
        showStatusHint(QStringLiteral("Full Page capture cancelled."));
        if (m_canvas) {
            m_canvas->setFocus();
        }
        return;
    }

    m_pendingCaptureTitlePrefix = titlePrefix;
    for (QToolButton* btn : std::as_const(m_captureButtons)) {
        if (btn) {
            btn->setEnabled(false);
        }
    }

    const bool shouldHide = !isHeadlessOffscreen() && isVisible();
    m_captureHidWindow = shouldHide;
    if (shouldHide) {
        hide();
    } else {
        showStatusHint(QStringLiteral("Starting %1…").arg(titlePrefix));
    }

    const int settleMs = shouldHide ? 260 : 0;
    QTimer::singleShot(settleMs, this, [this, helper, modeArg, titlePrefix]() {
        if (m_destroying) {
            return;
        }
        auto* proc = new QProcess(this);
        m_captureProc = proc;

        auto finishUi = [this]() {
            for (QToolButton* btn : std::as_const(m_captureButtons)) {
                if (btn) {
                    btn->setEnabled(true);
                }
            }
            if (m_captureHidWindow) {
                m_captureHidWindow = false;
                show();
                raise();
                activateWindow();
            }
        };

        connect(proc, &QProcess::finished, this,
                [this, proc, finishUi, titlePrefix](int exitCode, QProcess::ExitStatus exitStatus) {
                    if (m_captureProc == proc) {
                        m_captureProc = nullptr;
                    }
                    const QString stdoutText = QString::fromUtf8(proc->readAllStandardOutput());
                    const QString stderrText = QString::fromUtf8(proc->readAllStandardError()).trimmed();
                    proc->deleteLater();
                    if (m_destroying) {
                        return;
                    }

                    finishUi();

                    if (exitStatus != QProcess::NormalExit || exitCode != 0) {
                        const QString err = stderrText.isEmpty()
                            ? QStringLiteral("%1 failed (exit code %2).").arg(titlePrefix).arg(exitCode)
                            : QStringLiteral("%1 failed: %2").arg(titlePrefix, stderrText);
                        showStatusHint(err, true, err);
                        return;
                    }

                    QString capturedPath;
                    const QStringList lines = stdoutText.split(QLatin1Char('\n'), Qt::SkipEmptyParts);
                    for (const QString& line : lines) {
                        const QString trimmed = line.trimmed();
                        if (trimmed.startsWith(QLatin1String("CAPTURED:"))) {
                            capturedPath = trimmed.mid(9).trimmed();
                        }
                    }

                    if (capturedPath.isEmpty()) {
                        showStatusHint(QStringLiteral("Capture cancelled."));
                        if (m_canvas) {
                            m_canvas->setFocus();
                        }
                        return;
                    }

                    const QString stamp = QDateTime::currentDateTime().toString(QStringLiteral("HH:mm"));
                    const QString friendlyTitle = QStringLiteral("%1 %2").arg(titlePrefix, stamp);
                    const bool opened = openImageFile(capturedPath, friendlyTitle);

                    // Clean up direct /tmp temp captures created by omarchy-decoupage-capture.
                    const QFileInfo capInfo(capturedPath);
                    const QString fname = capInfo.fileName();
                    if (opened
                        && capInfo.absoluteDir() == QDir(QDir::tempPath())
                        && (fname.startsWith(QStringLiteral("omarchy-decoupage-capture-"))
                            || fname.startsWith(QStringLiteral("omarchy-decoupage-scroll-")))) {
                        QFile::remove(capturedPath);
                    }
                });

        connect(proc, &QProcess::errorOccurred, this,
                [this, proc, finishUi, titlePrefix](QProcess::ProcessError err) {
                    if (err != QProcess::FailedToStart) {
                        return;
                    }
                    if (m_captureProc == proc) {
                        m_captureProc = nullptr;
                    }
                    proc->deleteLater();
                    if (m_destroying) {
                        return;
                    }
                    finishUi();
                    const QString msg = QStringLiteral("Failed to launch capture helper for %1.").arg(titlePrefix);
                    showStatusHint(msg, true, msg);
                });

        proc->start(helper, {QStringLiteral("--print-path"), modeArg});
    });
}

QImage MainWindow::renderPreviewThumbnail() const
{
    const QImage rendered = Exporter::renderAssembled(
        m_docState.chunks,
        m_docState.markup,
        m_session.sourceImage,
        effectivePalette(),
        Exporter::optionsFromConfig(m_config),
        !m_docState.slicedPhase);
    const QImage& base = !rendered.isNull() ? rendered : m_session.sourceImage;
    if (base.isNull()) {
        return {};
    }
    return base.scaled(256, 256, Qt::KeepAspectRatio, Qt::SmoothTransformation);
}

bool MainWindow::saveCurrentSession()
{
    if (m_session.sessionDir.isEmpty()) {
        if (m_session.sourceImage.isNull() && !m_docState.slicedPhase) {
            return false;
        }
        m_session.sessionDir = SessionStore::createManagedSessionDir(m_paths.sessionsDir);
        if (m_session.sessionDir.isEmpty()) {
            return false;
        }
        SessionStore::acquireLock(m_session.sessionDir);
        m_session.isManagedScratch = true;
    }

    if (m_session.viewedRevisionId.isEmpty()) {
        m_session.workingDraft = m_docState;
        m_session.workingDraft.activeRevisionId.clear();
    }

    const QImage thumb = renderPreviewThumbnail();
    if (!SessionStore::saveSession(m_session, thumb)) {
        showStatusHint(QStringLiteral("Failed to save session to disk."));
        return false;
    }

    RecentSessionEntry entry;
    entry.sessionDir = m_session.sessionDir;
    entry.title = m_session.title;
    entry.thumbPath = QDir(m_session.sessionDir).filePath(QStringLiteral("thumb.png"));
    entry.updatedAt = QDateTime::currentDateTimeUtc();
    entry.chunkCount = static_cast<int>(m_session.workingDraft.chunks.chunks().size());
    entry.revisionCount = static_cast<int>(m_session.revisions.size());
    SessionStore::recordRecent(m_paths.recentPath, entry, 10);

    if (m_session.isManagedScratch) {
        SessionStore::pruneManagedSessions(m_paths.sessionsDir, m_config.maxAutoSavedSessions);
    }

    refreshHeaderSessionInfo();
    return true;
}

bool MainWindow::saveSessionAs(const QString& decoupageDir)
{
    if (decoupageDir.isEmpty()) {
        return false;
    }

    const QString oldDir = m_session.sessionDir;
    const QString oldTitle = m_session.title;
    const bool oldManaged = m_session.isManagedScratch;
    const bool sameTarget =
        !oldDir.isEmpty() && QDir::cleanPath(oldDir) == QDir::cleanPath(decoupageDir);

    qint64 holderPid = 0;
    if (!SessionStore::acquireLock(decoupageDir, &holderPid)) {
        const QString msg = holderPid > 0
            ? QStringLiteral("Cannot save here — session is locked by running process PID %1.")
                  .arg(holderPid)
            : QStringLiteral("Cannot save here — session directory is locked by another process.");
        showStatusHint(msg);
        if (!isHeadlessOffscreen()) {
            QMessageBox::warning(this, QStringLiteral("Session Locked"), msg);
        }
        return false;
    }

    m_session.sessionDir = decoupageDir;
    m_session.isManagedScratch = false;
    const QString base = QFileInfo(decoupageDir).completeBaseName();
    if (!base.isEmpty()) {
        m_session.title = base;
    }

    const bool ok = saveCurrentSession();
    if (!ok) {
        if (!sameTarget) {
            SessionStore::releaseLock(decoupageDir);
        }
        m_session.sessionDir = oldDir;
        m_session.title = oldTitle;
        m_session.isManagedScratch = oldManaged;
        refreshHeaderSessionInfo();
        return false;
    }

    if (!oldDir.isEmpty() && !sameTarget) {
        SessionStore::releaseLock(oldDir);
    }
    showStatusHint(QStringLiteral("Saved session bundle: %1").arg(m_session.sessionDir));
    return true;
}

QString MainWindow::expandUserPath(const QString& rawPath) const
{
    QString path = rawPath.trimmed();
    if (path == QStringLiteral("~")) {
        return QDir::homePath();
    }
    if (path.startsWith(QStringLiteral("~/"))) {
        return QDir::homePath() + path.mid(1);
    }
    return path;
}

QString MainWindow::quickExportToDefaultFolder()
{
    QString exportDir = expandUserPath(m_config.defaultExportDir);
    if (exportDir.isEmpty()) {
        exportDir = expandUserPath(AppConfig{}.defaultExportDir);
    }
    if (!QDir().mkpath(exportDir)) {
        showStatusHint(QStringLiteral("Cannot create export directory: %1").arg(exportDir));
        return {};
    }

    const QDateTime now = QDateTime::currentDateTime();
    QString stem = m_config.filenameTemplate.trimmed();
    if (stem.isEmpty()) {
        stem = QStringLiteral("decoupage_{date}_{time}");
    }
    stem.replace(QStringLiteral("{date}"), now.toString(QStringLiteral("yyyy-MM-dd")));
    stem.replace(QStringLiteral("{time}"), now.toString(QStringLiteral("HH-mm-ss")));
    stem.replace(QStringLiteral("{title}"), sanitizeFilenameStem(m_session.title));
    if (stem.endsWith(QStringLiteral(".png"), Qt::CaseInsensitive)) {
        stem.chop(4);
    }
    stem = sanitizeFilenameStem(stem);

    QString outPath = QDir(exportDir).filePath(stem + QStringLiteral(".png"));
    int suffix = 2;
    while (QFileInfo::exists(outPath)) {
        outPath = QDir(exportDir).filePath(QStringLiteral("%1-%2.png").arg(stem).arg(suffix++));
    }

    if (!exportSingleImageTo(outPath)) {
        return {};
    }
    return outPath;
}

bool MainWindow::exportSingleImageTo(const QString& pngPath)
{
    if (pngPath.isEmpty()) {
        return false;
    }
    const ExportOptions opts = Exporter::optionsFromConfig(m_config);
    const ThemePalette pal = effectivePalette();
    if (!Exporter::exportAssembledPng(pngPath,
                                      m_docState.chunks,
                                      m_docState.markup,
                                      m_session.sourceImage,
                                      pal,
                                      opts,
                                      !m_docState.slicedPhase)) {
        showStatusHint(QStringLiteral("Failed to export PNG to %1").arg(pngPath), true);
        return false;
    }
    if (m_config.autoCopyOnExport) {
        copyAssembledImageToClipboard();
    }
    flashButtonLabel(m_exportBtn, QStringLiteral("Saved!"), QStringLiteral("Export"));
    showStatusHint(QStringLiteral("Saved PNG → %1%2")
                       .arg(pngPath,
                            m_config.autoCopyOnExport ? QStringLiteral(" (also copied to clipboard)")
                                                      : QString()));
    return true;
}

bool MainWindow::exportSlicesTo(const QString& dirPath)
{
    if (dirPath.isEmpty()) {
        return false;
    }
    if (!m_docState.slicedPhase) {
        if (m_session.sourceImage.isNull()) {
            showStatusHint(QStringLiteral("Open an image before exporting slices."));
            return false;
        }
        if (!Exporter::exportSingleUnslicedFrame(dirPath, m_session.sourceImage, true)) {
            showStatusHint(QStringLiteral("Failed to export unsliced frame to %1").arg(dirPath));
            return false;
        }
        showStatusHint(QStringLiteral("Exported 1 unsliced frame to %1").arg(dirPath));
        return true;
    }
    if (!Exporter::exportIndividualSlices(dirPath, m_docState.chunks, true)) {
        showStatusHint(QStringLiteral("Failed to export individual slices to %1").arg(dirPath));
        return false;
    }
    showStatusHint(QStringLiteral("Exported %1 slices to %2")
                       .arg(m_docState.chunks.chunks().size())
                       .arg(dirPath));
    return true;
}

bool MainWindow::copyAssembledImageToClipboard()
{
    const QImage rendered = Exporter::renderAssembled(
        m_docState.chunks,
        m_docState.markup,
        m_session.sourceImage,
        effectivePalette(),
        Exporter::optionsFromConfig(m_config),
        !m_docState.slicedPhase);
    if (rendered.isNull()) {
        showStatusHint(QStringLiteral("Nothing to copy to clipboard."));
        return false;
    }

    if (QClipboard* cb = QGuiApplication::clipboard()) {
        cb->setImage(rendered);
    }

    const bool isWayland = !qEnvironmentVariable("WAYLAND_DISPLAY").isEmpty()
        || QGuiApplication::platformName().contains(QLatin1String("wayland"), Qt::CaseInsensitive);
    if (!isHeadlessOffscreen() && isWayland) {
        const QString wlCopyExe = QStandardPaths::findExecutable(QStringLiteral("wl-copy"));
        if (!wlCopyExe.isEmpty()) {
            QByteArray pngBytes;
            QBuffer buf(&pngBytes);
            if (buf.open(QIODevice::WriteOnly) && rendered.save(&buf, "PNG")) {
                // wl-copy reads stdin, forks a detached Wayland clipboard daemon, and exits.
                // Wait for the parent wl-copy process to finish so the clipboard persists even if
                // the user immediately closes Decoupage (e.g., via Copy & Close / Ctrl+Shift+C).
                QProcess proc;
                proc.setStandardOutputFile(QProcess::nullDevice());
                proc.setStandardErrorFile(QProcess::nullDevice());
                proc.start(wlCopyExe, {QStringLiteral("--type"), QStringLiteral("image/png")});
                if (proc.waitForStarted(300)) {
                    proc.write(pngBytes);
                    proc.closeWriteChannel();
                    proc.waitForFinished(1500);
                }
            }
        }
    }

    flashButtonLabel(m_copyImageBtn, QStringLiteral("Copied!"), QStringLiteral("Copy"));
    showStatusHint(QStringLiteral("Copied assembled PNG to clipboard — ready to paste (Ctrl+V)."));
    return true;
}

bool MainWindow::copyImageAndClose()
{
    if (!copyAssembledImageToClipboard()) {
        return false;
    }
    close();
    return true;
}

bool MainWindow::quickExportAndClose()
{
    if (quickExportToDefaultFolder().isEmpty()) {
        return false;
    }
    close();
    return true;
}

void MainWindow::copyTextToClipboard(const QString& text) const
{
    if (QClipboard* cb = QGuiApplication::clipboard()) {
        cb->setText(text);
    }

    const bool isWayland = !qEnvironmentVariable("WAYLAND_DISPLAY").isEmpty()
        || QGuiApplication::platformName().contains(QLatin1String("wayland"), Qt::CaseInsensitive);
    if (!isHeadlessOffscreen() && isWayland) {
        const QString wlCopyExe = QStandardPaths::findExecutable(QStringLiteral("wl-copy"));
        if (!wlCopyExe.isEmpty()) {
            QProcess proc;
            proc.setStandardOutputFile(QProcess::nullDevice());
            proc.setStandardErrorFile(QProcess::nullDevice());
            proc.start(wlCopyExe, {QStringLiteral("--type"), QStringLiteral("text/plain")});
            if (proc.waitForStarted(300)) {
                proc.write(text.toUtf8());
                proc.closeWriteChannel();
                proc.waitForFinished(1000);
            }
        }
    }
}

void MainWindow::copyNotesToClipboard()
{
    const QString notes = Exporter::generateLayoutSummary(m_docState.chunks, m_docState.markup);
    copyTextToClipboard(notes);
    flashButtonLabel(m_copyNotesBtn, QStringLiteral("Copied!"), QStringLiteral("Notes"));
    showStatusHint(QStringLiteral("Copied Layout Notes summary to clipboard."));
}

QString MainWindow::saveRevision(const QString& name)
{
    QString effectiveName = name.trimmed();
    if (effectiveName.isEmpty()) {
        static const QRegularExpression revNameRe(QStringLiteral("^Rev\\s+(\\d+)$"));
        int maxRevNum = 0;
        for (const LayoutRevision& rev : m_session.revisions) {
            const QRegularExpressionMatch m = revNameRe.match(rev.name.trimmed());
            if (m.hasMatch()) {
                bool ok = false;
                const int num = m.captured(1).toInt(&ok);
                if (ok && num > maxRevNum) {
                    maxRevNum = num;
                }
            }
        }
        effectiveName = QStringLiteral("Rev %1").arg(maxRevNum + 1);
    }

    if (m_session.viewedRevisionId.isEmpty()) {
        m_session.workingDraft = m_docState;
        m_session.workingDraft.activeRevisionId.clear();
    }

    const QString revId =
        SessionStore::bookmarkRevision(m_session, effectiveName, m_docState, false);
    refreshHeaderSessionInfo();
    refreshRevisionsStrip();
    m_autoSaveTimer.start();
    showStatusHint(QStringLiteral("Saved layout revision \"%1\"").arg(effectiveName));
    return revId;
}

bool MainWindow::switchToRevision(const QString& revisionId)
{
    if (revisionId == m_session.viewedRevisionId) {
        return true;
    }

    if (!revisionId.isEmpty()) {
        bool exists = false;
        for (const LayoutRevision& rev : m_session.revisions) {
            if (rev.id == revisionId) {
                exists = true;
                break;
            }
        }
        if (!exists) {
            return false;
        }
    }

    // Keep Working Draft up-to-date before leaving it
    if (m_session.viewedRevisionId.isEmpty()) {
        m_session.workingDraft = m_docState;
        m_session.workingDraft.activeRevisionId.clear();
    }

    DocumentState before = m_docState;
    before.activeRevisionId = m_session.viewedRevisionId;

    DocumentState after = SessionStore::viewRevision(m_session, revisionId);
    const QString label = revisionId.isEmpty()
        ? QStringLiteral("Switch to Working Draft")
        : QStringLiteral("Switch to Revision");

    m_undoStack->push(new SwitchRevisionCommand(
        m_docState,
        std::move(before),
        std::move(after),
        [this]() {
            if (!m_destroying) {
                if (m_docState.activeRevisionId.isEmpty()
                    || hasRevisionId(m_session, m_docState.activeRevisionId)) {
                    m_session.viewedRevisionId = m_docState.activeRevisionId;
                } else {
                    m_session.viewedRevisionId.clear();
                }
            }
        },
        label));

    syncAfterExternalStateChange();
    showStatusHint(revisionId.isEmpty()
                       ? QStringLiteral("Viewing Working Draft")
                       : QStringLiteral("Viewing saved revision (immutable until edited)"));
    return true;
}

bool MainWindow::deleteRevisionById(const QString& revisionId)
{
    if (revisionId.isEmpty()) {
        return false;
    }
    const bool wasViewing = (m_session.viewedRevisionId == revisionId);
    if (!SessionStore::deleteRevision(m_session, revisionId)) {
        return false;
    }

    if (wasViewing) {
        m_docState = SessionStore::viewRevision(m_session, QString());
        syncAfterExternalStateChange();
    } else {
        refreshRevisionsStrip();
        syncActionEnablement();
    }

    if (!m_session.sessionDir.isEmpty()) {
        m_autoSaveTimer.start();
    }
    showStatusHint(QStringLiteral("Deleted revision."));
    return true;
}

bool MainWindow::triggerAction(ActionId action)
{
    switch (action) {
    case ActionId::AiAutoSlice:
        onAiAutoSliceRequested();
        return true;

    case ActionId::SaveSession:
        if (saveCurrentSession()) {
            showStatusHint(QStringLiteral("Session saved."));
            return true;
        }
        return false;

    case ActionId::SaveRevision:
        return !saveRevision().isEmpty();

    case ActionId::PrevRevision: {
        if (m_session.revisions.isEmpty()) {
            return false;
        }
        if (m_session.viewedRevisionId.isEmpty()) {
            // If Working Draft cleanly matches the newest revision and there's an older one,
            // step straight back to the previous revision so Save Rev 2 -> Prev goes to Rev 1.
            int targetIdx = static_cast<int>(m_session.revisions.size()) - 1;
            if (!m_session.workingDraftDirty && m_session.revisions.size() >= 2) {
                const DocumentState latestState = deserializeRevisionState(m_session.revisions.last());
                if (statesMatchIgnoringRevisionId(m_docState, latestState)) {
                    targetIdx = static_cast<int>(m_session.revisions.size()) - 2;
                }
            }
            return switchToRevision(m_session.revisions[targetIdx].id);
        }
        for (int i = 0; i < m_session.revisions.size(); ++i) {
            if (m_session.revisions[i].id == m_session.viewedRevisionId) {
                if (i > 0) {
                    return switchToRevision(m_session.revisions[i - 1].id);
                }
                return false;
            }
        }
        return false;
    }

    case ActionId::NextRevision: {
        if (m_session.revisions.isEmpty() || m_session.viewedRevisionId.isEmpty()) {
            return false;
        }
        for (int i = 0; i < m_session.revisions.size(); ++i) {
            if (m_session.revisions[i].id == m_session.viewedRevisionId) {
                if (i + 1 < m_session.revisions.size()) {
                    return switchToRevision(m_session.revisions[i + 1].id);
                }
                return switchToRevision(QString());
            }
        }
        return false;
    }

    case ActionId::CopyImage:
        return copyAssembledImageToClipboard();

    case ActionId::QuickExport:
        return !quickExportToDefaultFolder().isEmpty();

    case ActionId::ExportAs:
        exportSingleImageDialog();
        return true;

    case ActionId::OpenSettings:
        openSettingsDialog();
        return true;

    default:
        break;
    }

    const bool handled = m_canvas ? m_canvas->executeAction(action) : false;
    refreshZoomLabel();
    syncLayerAndToolButtons();
    syncActionEnablement();
    return handled;
}

void MainWindow::openSettingsDialog()
{
    if (m_settingsDialogHook) {
        m_settingsDialogHook();
        return;
    }

    SettingsDialog dlg(m_config, m_keybinds, m_theme, *m_providerRegistry, this);
    connect(&dlg, &SettingsDialog::configApplied, this, &MainWindow::applyConfigChanges);
    dlg.exec();
}

void MainWindow::setSettingsDialogHook(std::function<void()> hook)
{
    m_settingsDialogHook = std::move(hook);
}

QDialog* MainWindow::createScrollCaptureGuideDialog(QCheckBox** outDontShowAgain, QWidget* parent)
{
    const ThemePalette pal = effectivePalette();
    const QColor accent = pal.accent.isValid() ? pal.accent : QColor(0x7a, 0xa2, 0xf7);

    auto* dlg = new QDialog(parent ? parent : this);
    dlg->setObjectName(QStringLiteral("ScrollCaptureGuideDialog"));
    dlg->setWindowTitle(QStringLiteral("Full Page (Scroll) Capture — 3 Quick Steps"));
    dlg->setModal(true);
    dlg->setMinimumWidth(520);
    dlg->setStyleSheet(styleSheet());

    auto* root = new QVBoxLayout(dlg);
    root->setContentsMargins(18, 16, 18, 16);
    root->setSpacing(12);

    auto* headerRow = new QHBoxLayout();
    headerRow->setSpacing(10);
    auto* iconLbl = new QLabel(dlg);
    iconLbl->setPixmap(IconLoader::renderPixmap(QStringLiteral("capture-scroll"), accent, 24));
    iconLbl->setFixedSize(26, 26);
    headerRow->addWidget(iconLbl, 0, Qt::AlignTop);

    auto* titleCol = new QVBoxLayout();
    titleCol->setSpacing(2);
    auto* titleLbl = new QLabel(QStringLiteral("Full Page (Scroll) Capture"), dlg);
    titleLbl->setObjectName(QStringLiteral("WelcomeTitleLabel"));
    titleCol->addWidget(titleLbl);
    auto* subLbl = new QLabel(
        QStringLiteral("Decoupage hides completely and stitches the page natively—no overlays, cursors, or status pills ever appear in your screenshot:"),
        dlg);
    subLbl->setObjectName(QStringLiteral("MutedMiniLabel"));
    subLbl->setWordWrap(true);
    titleCol->addWidget(subLbl);
    headerRow->addLayout(titleCol, 1);
    root->addLayout(headerRow);

    auto addStepCard = [&](const QString& num, const QString& heading, const QString& bodyHtml) {
        auto* card = new QFrame(dlg);
        card->setProperty("card", true);
        auto* row = new QHBoxLayout(card);
        row->setContentsMargins(12, 10, 12, 10);
        row->setSpacing(10);

        auto* badge = new QLabel(num, card);
        badge->setAlignment(Qt::AlignCenter);
        badge->setFixedSize(24, 24);
        badge->setStyleSheet(
            QStringLiteral("background-color: %1; color: %2; border-radius: 12px; font-weight: 700;")
                .arg(accent.name(QColor::HexRgb),
                     accent.lightnessF() > 0.62 ? QStringLiteral("#11131b")
                                                : QStringLiteral("#ffffff")));
        row->addWidget(badge, 0, Qt::AlignTop);

        auto* txt = new QLabel(
            QStringLiteral("<b>%1</b><br/><span style='color:%2;'>%3</span>")
                .arg(heading.toHtmlEscaped(),
                     pal.foreground.name(QColor::HexRgb),
                     bodyHtml),
            card);
        txt->setTextFormat(Qt::RichText);
        txt->setWordWrap(true);
        row->addWidget(txt, 1);
        root->addWidget(card);
    };

    addStepCard(
        QStringLiteral("1"),
        QStringLiteral("Make sure the page is scrolled to where you want to start"),
        QStringLiteral("Decoupage begins capturing from the page's current scroll position (usually the top) and "
                       "scrolls smoothly downward from there."));
    addStepCard(
        QStringLiteral("2"),
        QStringLiteral("Click a window — or drag a box over the scrollable pane"),
        QStringLiteral("The selection overlay disappears completely before Frame 1 is grabbed, so <b>full-height tiled "
                       "windows</b> and <b>dragged page regions</b> both capture 100% pill-free. Press <b>Esc</b> to cancel."));
    addStepCard(
        QStringLiteral("3"),
        QStringLiteral("Keep your mouse still while it auto-scrolls &amp; stitches"),
        QStringLiteral("Decoupage automatically scrolls to the bottom, deduplicates sticky headers/footers, and reopens "
                       "with your stitched full-page image. <b>Move your mouse anytime to stop early</b> (handy for infinite-scroll feeds)."));

    auto* dontShow = new QCheckBox(
        QStringLiteral("Don't show this guide before Full Page capture (you can re-enable it in Help · F1)"),
        dlg);
    dontShow->setObjectName(QStringLiteral("ScrollGuideDontShowCheck"));
    dontShow->setChecked(!m_config.showScrollCaptureGuide);
    root->addWidget(dontShow);
    if (outDontShowAgain) {
        *outDontShowAgain = dontShow;
    }

    auto* btnRow = new QHBoxLayout();
    btnRow->addStretch(1);
    auto* cancelBtn = new QPushButton(QStringLiteral("Cancel"), dlg);
    auto* startBtn = new QPushButton(QStringLiteral("Start Full Page Capture"), dlg);
    startBtn->setObjectName(QStringLiteral("StartScrollCaptureBtn"));
    startBtn->setProperty("primary", true);
    startBtn->setDefault(true);
    connect(cancelBtn, &QPushButton::clicked, dlg, &QDialog::reject);
    connect(startBtn, &QPushButton::clicked, dlg, &QDialog::accept);
    btnRow->addWidget(cancelBtn);
    btnRow->addWidget(startBtn);
    root->addLayout(btnRow);

    return dlg;
}

bool MainWindow::confirmScrollCaptureGuide()
{
    if (isHeadlessOffscreen() || !m_config.showScrollCaptureGuide) {
        return true;
    }

    QCheckBox* dontShow = nullptr;
    std::unique_ptr<QDialog> dlg(createScrollCaptureGuideDialog(&dontShow, this));
    const int rc = dlg->exec();
    if (dontShow) {
        const bool nextShow = !dontShow->isChecked();
        if (nextShow != m_config.showScrollCaptureGuide) {
            m_config.showScrollCaptureGuide = nextShow;
            m_config.saveConfig(m_paths.configPath, m_paths.secretsPath);
        }
    }
    return rc == QDialog::Accepted;
}

QDialog* MainWindow::createHelpGuideDialog(QWidget* parent)
{
    const ThemePalette pal = effectivePalette();
    const QColor accent = pal.accent.isValid() ? pal.accent : QColor(0x7a, 0xa2, 0xf7);
    const QString accentHex = accent.name(QColor::HexRgb);
    const QString mutedHex = pal.foregroundMuted.name(QColor::HexRgb);

    auto key = [this](ActionId id) -> QString {
        const QKeySequence seq = m_keybinds.binding(id);
        return seq.isEmpty() ? QStringLiteral("Unbound")
                             : seq.toString(QKeySequence::NativeText).toHtmlEscaped();
    };

    auto* dlg = new QDialog(parent ? parent : this);
    dlg->setObjectName(QStringLiteral("QuickGuideDialog"));
    dlg->setWindowTitle(QStringLiteral("Quick Guide — Omarchy Image Decoupage"));
    dlg->resize(680, 540);
    dlg->setStyleSheet(styleSheet());

    auto* root = new QVBoxLayout(dlg);
    root->setContentsMargins(16, 14, 16, 14);
    root->setSpacing(10);

    auto* hdr = new QHBoxLayout();
    hdr->setSpacing(10);
    auto* iconLbl = new QLabel(dlg);
    iconLbl->setPixmap(IconLoader::renderPixmap(QStringLiteral("help-guide"), accent, 24));
    iconLbl->setFixedSize(26, 26);
    hdr->addWidget(iconLbl);
    auto* titleLbl = new QLabel(QStringLiteral("Omarchy Image Decoupage — Quick Guide"), dlg);
    titleLbl->setObjectName(QStringLiteral("WelcomeTitleLabel"));
    hdr->addWidget(titleLbl, 1);
    root->addLayout(hdr);

    auto* tabs = new QTabWidget(dlg);
    tabs->setObjectName(QStringLiteral("HelpGuideTabs"));

    auto makeGuideTab = [&](const QString& html, QWidget* extraFooterWidget = nullptr) -> QWidget* {
        auto* page = new QWidget(tabs);
        auto* v = new QVBoxLayout(page);
        v->setContentsMargins(12, 10, 12, 10);
        v->setSpacing(8);

        auto* scroll = new QScrollArea(page);
        scroll->setWidgetResizable(true);
        scroll->setFrameShape(QFrame::NoFrame);

        auto* inner = new QWidget(scroll);
        auto* iv = new QVBoxLayout(inner);
        iv->setContentsMargins(2, 2, 6, 2);
        iv->setSpacing(8);

        auto* lbl = new QLabel(html, inner);
        lbl->setTextFormat(Qt::RichText);
        lbl->setWordWrap(true);
        lbl->setTextInteractionFlags(Qt::TextSelectableByMouse);
        lbl->setAlignment(Qt::AlignTop | Qt::AlignLeft);
        iv->addWidget(lbl);
        iv->addStretch(1);

        scroll->setWidget(inner);
        v->addWidget(scroll, 1);
        if (extraFooterWidget) {
            v->addWidget(extraFooterWidget);
        }
        return page;
    };

    const QString captureHtml = QStringLiteral(
        "<h3 style='color:%1;margin-top:0;'>Capturing Screens &amp; Long Pages</h3>"
        "<p>Use the <b>Screen</b>, <b>Window</b>, <b>Full Page</b>, and <b>Region</b> buttons in the top bar (or your Omarchy bar icon). "
        "Decoupage hides briefly during capture, then reopens automatically with your new screenshot.</p>"
        "<ul>"
        "<li><b>Whole Screen:</b> Instant snapshot of your focused monitor.</li>"
        "<li><b>Window:</b> Click any visible window on your workspace to capture it cleanly (<b>Esc</b> cancels).</li>"
        "<li><b>Region:</b> Drag any custom rectangle on screen.</li>"
        "<li><b>From Clipboard / Open:</b> Paste a PNG from your clipboard or open an existing image / <code>.decoupage</code> session.</li>"
        "</ul>"
        "<h3 style='color:%1;'>Full Page (Scroll) Capture — Native &amp; Pill-Free</h3>"
        "<p style='color:%2;'>Captures tall web pages or scrollable panes beyond your screen without any overlay or status pill ever appearing in your screenshot:</p>"
        "<ol>"
        "<li><b>Scroll your page to where you want to start</b> (usually the top).</li>"
        "<li><b>Click any window or drag over the scrollable area</b> — the selection box disappears completely before Frame 1 is captured (press <b>Esc</b> to cancel).</li>"
        "<li><b>Keep your mouse still while Decoupage auto-scrolls &amp; stitches</b> — sticky top navbars and footers are deduplicated automatically, and Decoupage reopens as soon as the bottom is reached. <b>Move your mouse anytime to stop early</b> on infinite-scroll feeds.</li>"
        "</ol>"
        "<h3 style='color:%1;'>Omarchy Bar Widget Shortcuts</h3>"
        "<ul>"
        "<li><b>Left-click bar icon:</b> Open the quick-capture &amp; recent sessions popout (works on top, bottom, left, or right bars).</li>"
        "<li><b>Middle-click bar icon:</b> Launch your default capture mode immediately.</li>"
        "<li><b>Right-click bar icon:</b> Open Decoupage Settings directly.</li>"
        "</ul>")
        .arg(accentHex, mutedHex);

    auto* showScrollCheck = new QCheckBox(
        QStringLiteral("Show 3-step guide dialog before starting Full Page (Scroll) capture"), dlg);
    showScrollCheck->setObjectName(QStringLiteral("HelpShowScrollGuideCheck"));
    showScrollCheck->setChecked(m_config.showScrollCaptureGuide);
    connect(showScrollCheck, &QCheckBox::toggled, this, [this](bool on) {
        m_config.showScrollCaptureGuide = on;
        m_config.saveConfig(m_paths.configPath, m_paths.secretsPath);
    });
    tabs->addTab(makeGuideTab(captureHtml, showScrollCheck), QStringLiteral("Capture"));

    const QString sliceHtml = QStringLiteral(
        "<h3 style='color:%1;margin-top:0;'>Phase 1: Slice Planning</h3>"
        "<ul>"
        "<li><b>H-Slice (<code>%2</code>) / V-Slice (<code>%3</code>):</b> Click on the canvas to drop horizontal or vertical cut lines. Drag any existing line to reposition it.</li>"
        "<li><b>Cull vs. Stop-at-Path (<code>%4</code>):</b> <i>Cull</i> cuts all the way through other lines; <i>Stop</i> stops cleanly at intersections to form T-junctions.</li>"
        "<li><b>Slice Eraser (<code>%5</code>):</b> Click a segment between two intersections to remove just that span, or <b>Shift+Click</b> to erase the entire line.</li>"
        "<li><b>AI Auto-Slice (<code>%6</code>):</b> Ask your AI vision provider to propose UI cut lines automatically.</li>"
        "<li><b>Apply Cuts (<code>%7</code>):</b> Slices the image into rigid, pixel-exact movable puzzle pieces. Press <b>%8</b> anytime to undo back into Slice Planning.</li>"
        "</ul>"
        "<h3 style='color:%1;'>Phase 2: Magnetic Puzzle-Piece Chunks</h3>"
        "<p style='color:%19;'>Chunks never resize and snap edge-to-edge without overlapping (unless Ghosted).</p>"
        "<ul>"
        "<li><b>Slide &amp; Leap (<code>Arrows</code>):</b> Slide the selected chunk cleanly to the next open slot.</li>"
        "<li><b>Swap (<code>Shift+Arrows</code>):</b> Swap positions directly with an adjacent chunk.</li>"
        "<li><b>Fine Nudge (<code>Ctrl+Arrows</code> / <code>Ctrl+Alt+Arrows</code>):</b> Nudge smoothly by step size or 1px.</li>"
        "<li><b>Ghost (<code>%9</code>):</b> Temporarily overlap other chunks while finding a new home; press again to snap solid.</li>"
        "<li><b>Pin (<code>%10</code>):</b> Lock a chunk as an immovable wall so slides and ripples flow around it.</li>"
        "<li><b>Stage (<code>%11</code>):</b> Park a chunk off-canvas in the right-side Staging Tray; click its card to restore it.</li>"
        "<li><b>Delete (<code>%12</code>) / Duplicate (<code>%13</code>):</b> Remove a chunk to leave a fillable hole, or clone it cleanly.</li>"
        "<li><b>Align (<code>%14</code>) / Weld (<code>%15</code>) / Ripple (<code>%16</code>):</b> Cycle flush alignment, merge touching rectangular chunks, or open/close full-row/column whitespace bands.</li>"
        "<li><b>Outlines (<code>%17</code>) / Opacity (<code>[</code> / <code>]</code>) / Group (<code>%18</code>):</b> Preview original positions, dim chunks, or move multi-selected chunks as one unit.</li>"
        "</ul>")
        .arg(accentHex,
             key(ActionId::SliceH),
             key(ActionId::SliceV),
             key(ActionId::ToggleCutMode),
             key(ActionId::SliceEraser),
             key(ActionId::AiAutoSlice),
             key(ActionId::ApplyCuts),
             key(ActionId::Undo),
             key(ActionId::ToggleGhost))
        .arg(key(ActionId::TogglePin),
             key(ActionId::StageChunk),
             key(ActionId::DeleteChunk),
             key(ActionId::DuplicateChunk),
             key(ActionId::EdgeAlignCycle),
             key(ActionId::WeldChunks),
             key(ActionId::RippleBand),
             key(ActionId::ToggleDiffOutlines),
             key(ActionId::GroupChunks))
        .arg(mutedHex);
    tabs->addTab(makeGuideTab(sliceHtml), QStringLiteral("Slice & Chunks"));

    const QString markupAiHtml = QStringLiteral(
        "<h3 style='color:%1;margin-top:0;'>Isolated Two-Layer Editing</h3>"
        "<p>Press <b><code>%2</code></b> or click the top-left <b>Chunks / Markup</b> pill to switch layers. "
        "Picking any Markup tool automatically switches to the Markup layer so you never accidentally bump your image chunks.</p>"
        "<ul>"
        "<li><b>Tools:</b> Select (<code>0</code>), Pencil (<code>1</code>), Arrow (<code>2</code>), Rectangle (<code>3</code>), Ellipse (<code>4</code>), Line (<code>5</code>), Text (<code>6</code>), Auto-Numbered Callout Badges (<code>7</code>), and Markup Eraser (<code>8</code>).</li>"
        "<li><b>Navigation:</b> Hold <b>Space + Drag</b> (or middle-drag) to pan; <b>Ctrl + Scroll</b> to zoom; <b>%3</b> fits the whole image.</li>"
        "</ul>"
        "<h3 style='color:%1;'>AI Fill, Slots &amp; Variants</h3>"
        "<ul>"
        "<li><b>Replace a Chunk or Fill a Hole (<code>%4</code>):</b> Select any chunk and press <b>%4</b>, or activate <b>AI Fill / Slot</b> and drag across an empty hole or blank canvas area.</li>"
        "<li><b>Custom Prompts:</b> Type what you want—e.g. <i>\"insert a settings cog button that matches this dark toolbar\"</i>—or leave blank for seamless background fill.</li>"
        "<li><b>Compare AI Variants (<code>%5</code> / <code>%6</code>):</b> Every generation is stored non-destructively on the chunk. Flip between original pixels and multiple AI options using <b>,</b> and <b>.</b> or the right-side Chunk Inspector.</li>"
        "<li><b>Providers:</b> Automatically discovers your configured Omarchy agents (<b>Antigravity / agy</b>, <b>Claude</b>, <b>Codex</b>) plus optional direct API keys (Gemini Nano Banana, OpenAI, OpenRouter) in <b>Settings (%7)</b>.</li>"
        "</ul>")
        .arg(accentHex,
             key(ActionId::ToggleLayer),
             key(ActionId::ZoomFit),
             key(ActionId::AiFill),
             key(ActionId::PrevVariant),
             key(ActionId::NextVariant),
             key(ActionId::OpenSettings));
    tabs->addTab(makeGuideTab(markupAiHtml), QStringLiteral("Markup & AI"));

    const QString exportHtml = QStringLiteral(
        "<h3 style='color:%1;margin-top:0;'>Auto-Saved Sessions &amp; Layout Revisions</h3>"
        "<ul>"
        "<li><b>Auto-Save:</b> Every capture and edit auto-saves into a <code>.decoupage</code> bundle so you never lose work when closing. Resume anytime from <b>Open</b> or the Omarchy bar popout.</li>"
        "<li><b>Immutable Revisions (<code>%2</code>):</b> Click <b>+ Save Revision</b> in the bottom strip to snapshot an option (for example, Layout A vs. Layout B). Flip with <b>%3</b> / <b>%4</b> or click pills directly; right-click any pill to rename, update, or delete.</li>"
        "</ul>"
        "<h3 style='color:%1;'>Sending Mockups to Coding Agents &amp; Closing</h3>"
        "<ul>"
        "<li><b>Copy (<code>%5</code>):</b> Copies the full assembled layout + markup as a crisp PNG to your clipboard—just <b>Ctrl+V</b> into your coding agent.</li>"
        "<li><b>Copy &amp; Close (<code>Ctrl+Shift+C</code>):</b> Available from the <b>Copy ▾</b> dropdown—copies the PNG to the persistent Wayland clipboard, auto-saves your session, and closes Decoupage in one click.</li>"
        "<li><b>Notes:</b> Copies a compact Markdown summary of every moved, deleted, staged, and AI-filled chunk so the agent sees exact intent alongside your image.</li>"
        "<li><b>Export (<code>%6</code>):</b> One-click save straight to your default export folder. Click the dropdown arrow beside <b>Export</b> for <i>Quick Save &amp; Close</i>, <i>Export Single PNG As…</i>, or <i>Export Individual Slices…</i>.</li>"
        "<li><b>Close Anytime (<code>×</code> / <code>Ctrl+Q</code> / <code>Ctrl+W</code>):</b> Auto-saves your active session and closes cleanly—click any card under <b>Recent Sessions</b> in the Omarchy bar popout to pick right back up.</li>"
        "</ul>")
        .arg(accentHex,
             key(ActionId::SaveRevision),
             key(ActionId::PrevRevision),
             key(ActionId::NextRevision),
             key(ActionId::CopyImage),
             key(ActionId::QuickExport));
    tabs->addTab(makeGuideTab(exportHtml), QStringLiteral("Revisions & Export"));

    root->addWidget(tabs, 1);

    auto* footer = new QHBoxLayout();
    auto* settingsBtn = new QPushButton(QStringLiteral("Settings & Keybinds…"), dlg);
    connect(settingsBtn, &QPushButton::clicked, this, [this, dlg]() {
        dlg->accept();
        openSettingsDialog();
    });
    auto* closeBtn = new QPushButton(QStringLiteral("Close"), dlg);
    closeBtn->setProperty("primary", true);
    closeBtn->setDefault(true);
    connect(closeBtn, &QPushButton::clicked, dlg, &QDialog::accept);
    footer->addWidget(settingsBtn);
    footer->addStretch(1);
    footer->addWidget(closeBtn);
    root->addLayout(footer);

    return dlg;
}

void MainWindow::openHelpGuideDialog()
{
    std::unique_ptr<QDialog> dlg(createHelpGuideDialog(this));
    dlg->exec();
}

void MainWindow::applyConfigChanges()
{
    if (!m_config.keybindings.isEmpty()) {
        m_keybinds.loadFromConfig(m_config);
    }

    if (m_config.followOmarchyTheme) {
        m_theme.watchCurrentTheme();
    }

    if (m_canvas && m_canvas->animator()) {
        m_canvas->animator()->setIntensity(m_config.motionIntensity);
    }

    applyThemeAndIcons();
    refreshShortcutsAndTooltips();
    if (m_canvas) {
        m_canvas->notifyExternalDocumentChange();
    }
    m_config.saveConfig(m_paths.configPath, m_paths.secretsPath);
    m_providerRegistry->refreshAsync(m_config);
}

DocumentState MainWindow::deserializeRevisionState(const LayoutRevision& rev) const
{
    auto loadAsset = [this](const QString& hash) {
        const auto it = m_session.assetCache.constFind(hash);
        if (it != m_session.assetCache.constEnd()) {
            return it.value();
        }
        if (!m_session.sessionDir.isEmpty()) {
            return QImage(
                QDir(m_session.sessionDir).filePath(QStringLiteral("assets/%1.png").arg(hash)));
        }
        return QImage{};
    };
    return SessionStore::deserializeDocumentState(rev.stateJson, loadAsset);
}

bool MainWindow::currentStateMatchesViewedRevision() const
{
    if (m_session.viewedRevisionId.isEmpty()) {
        return false;
    }
    for (const LayoutRevision& rev : m_session.revisions) {
        if (rev.id == m_session.viewedRevisionId) {
            return statesMatchIgnoringRevisionId(m_docState, deserializeRevisionState(rev));
        }
    }
    return false;
}

void MainWindow::onDocumentMutated()
{
    const bool replaying = m_canvas && m_canvas->isReplayingUndoRedo();
    if (!m_session.viewedRevisionId.isEmpty()) {
        if (!replaying && !currentStateMatchesViewedRevision()) {
            SessionStore::beginEditFromCurrentView(m_session, m_docState);
            m_docState.activeRevisionId.clear();
        }
    } else {
        m_session.workingDraft = m_docState;
        m_session.workingDraft.activeRevisionId.clear();
        m_session.workingDraftDirty = true;
    }

    refreshHeaderSessionInfo();
    refreshStagingTray();
    refreshChunkInspector();
    refreshRevisionsStrip();
    syncActionEnablement();

    if (!m_session.sessionDir.isEmpty()) {
        m_autoSaveTimer.start();
    }
}

void MainWindow::onUndoIndexChanged(int idx)
{
    if (m_destroying) {
        return;
    }

    const QUndoCommand* rawCmd = (idx > 0 && idx <= m_undoStack->count())
        ? m_undoStack->command(idx - 1)
        : nullptr;
    const auto* snapCmd = dynamic_cast<const StateSnapshotCommand*>(rawCmd);

    if (snapCmd && !snapCmd->isRevisionSwitch() && !snapCmd->lastWasReplay()
        && !m_session.viewedRevisionId.isEmpty() && m_docState.activeRevisionId.isEmpty()) {
        SessionStore::beginEditFromCurrentView(m_session, m_docState);
        m_docState.activeRevisionId.clear();
    } else {
        if (!m_docState.activeRevisionId.isEmpty()
            && !hasRevisionId(m_session, m_docState.activeRevisionId)) {
            m_session.viewedRevisionId.clear();
            m_docState = SessionStore::viewRevision(m_session, QString());
        } else {
            m_session.viewedRevisionId = m_docState.activeRevisionId;
        }
        if (m_docState.activeRevisionId.isEmpty()) {
            m_session.workingDraft = m_docState;
            m_session.workingDraft.activeRevisionId.clear();
        }
    }

    syncAfterExternalStateChange();
}

void MainWindow::syncAfterExternalStateChange()
{
    if (m_destroying) {
        return;
    }
    if (m_canvas) {
        m_canvas->notifyExternalDocumentChange();
    }
    syncLayerAndToolButtons();
    refreshHeaderSessionInfo();
    refreshStagingTray();
    refreshChunkInspector();
    refreshRevisionsStrip();
    syncActionEnablement();
    refreshZoomLabel();
    refreshWelcomeOverlay();
}

void MainWindow::unstageChunkFromTray(int chunkId)
{
    if (!m_docState.slicedPhase) {
        return;
    }
    m_canvas->setActiveLayer(ActiveLayer::Chunks);

    DocumentState before = m_docState;
    DocumentState after = m_docState;
    after.activeRevisionId.clear();
    if (!after.chunks.unstageChunk(
            chunkId, m_session.sourceImage.size(), m_canvas->viewportCenterCanvas())) {
        return;
    }

    m_undoStack->push(new MutateChunksCommand(
        m_docState, std::move(before), std::move(after), {}, QStringLiteral("Restore Staged Chunk")));

    m_canvas->notifyExternalDocumentChange();
    m_canvas->selectChunks({chunkId});
    m_canvas->animator()->triggerPopIn(chunkId);
    onDocumentMutated();

    if (const Chunk* restored = m_docState.chunks.find(chunkId)) {
        showStatusHint(restored->ghosted
                           ? QStringLiteral("Restored Chunk #%1 in Ghost mode (original slot occupied).")
                                 .arg(chunkId)
                           : QStringLiteral("Restored Chunk #%1 to canvas.").arg(chunkId));
    }
}

void MainWindow::commitInspectorOpacity(qreal opacity)
{
    if (!m_docState.slicedPhase || !m_canvas) {
        return;
    }
    const QVector<int> selIds = m_canvas->selectedChunkIds();
    if (selIds.isEmpty()) {
        return;
    }
    DocumentState before = m_docState;
    DocumentState after = m_docState;
    after.activeRevisionId.clear();
    after.chunks.setOpacity(selIds, opacity);
    if (after.chunks == before.chunks) {
        return;
    }

    m_undoStack->push(new MutateChunksCommand(
        m_docState, std::move(before), std::move(after), {}, QStringLiteral("Set Chunk Opacity")));
    m_canvas->notifyExternalDocumentChange();
    onDocumentMutated();
}

void MainWindow::onAiAutoSliceRequested()
{
    if (m_session.sourceImage.isNull() || m_docState.slicedPhase) {
        showStatusHint(QStringLiteral("AI Auto-Slice is available in Slice Planning phase."));
        return;
    }
    if (m_autoSlicerWorker->isRunning()) {
        showStatusHint(QStringLiteral("AI Auto-Slice already running…"));
        return;
    }

    const auto provider = m_providerRegistry->resolveAutoSlicer(m_config);
    if (!provider.has_value()) {
        showStatusHint(
            QStringLiteral("No AI Auto-Slice provider available — configure in Settings (Ctrl+,)."));
        return;
    }

    m_canvas->setAiBusyRect(QRect(QPoint(0, 0), m_session.sourceImage.size()));
    showStatusHint(QStringLiteral("AI Auto-Slice analyzing image via %1…").arg(provider->displayName));
    m_autoSlicerWorker->start(m_session.sourceImage, *provider, m_config);
}

void MainWindow::onAutoSlicerFinished(const AutoSliceProposal& proposal)
{
    m_canvas->setAiBusyRect(std::nullopt);
    if (m_docState.slicedPhase) {
        return;
    }

    DocumentState before = m_docState;
    DocumentState after = m_docState;
    after.activeRevisionId.clear();
    if (after.sliceGraph.imageSize() != m_session.sourceImage.size()) {
        after.sliceGraph = SliceGraph(m_session.sourceImage.size());
    }

    int addedCount = 0;
    for (const CutSegment& seg : proposal.segments) {
        if (after.sliceGraph.addRawSegment(seg.orientation, seg.coord, seg.start, seg.end)) {
            ++addedCount;
        }
    }

    if (!(after.sliceGraph == before.sliceGraph)) {
        m_undoStack->push(new EditSliceGraphCommand(
            m_docState, std::move(before), std::move(after), {}, QStringLiteral("AI Auto-Slice")));
        m_canvas->notifyExternalDocumentChange();
        onDocumentMutated();
    }

    const QString summary = proposal.summary.trimmed();
    showStatusHint(summary.isEmpty()
                       ? QStringLiteral("AI Auto-Slice proposed %1 cut segment(s).").arg(addedCount)
                       : summary);
}

void MainWindow::onAutoSlicerFailed(const QString& error)
{
    m_canvas->setAiBusyRect(std::nullopt);
    const QString full = QStringLiteral("AI Auto-Slice failed: %1").arg(error);
    showStatusHint(full, true, full);
}

void MainWindow::onAiPromptRequested(int targetChunkId,
                                     const QRect& canvasRect,
                                     const QRect& localSubRect)
{
    if (!m_aiPopup || !m_canvas) {
        return;
    }
    const auto resolved = m_providerRegistry->resolveChunkFill(m_config);
    m_aiPopup->setProviders(
        m_providerRegistry->providers(),
        resolved.has_value() ? resolved->id : m_config.chunkFillProviderId);

    const QPoint anchorWidget = m_canvas->canvasToWidget(QPointF(canvasRect.center())).toPoint();
    m_aiPopup->openForTarget(targetChunkId, canvasRect, localSubRect, anchorWidget, m_canvas->rect());
}

ChunkFillRequest MainWindow::buildChunkFillRequest(int targetChunkId,
                                                   const QRect& canvasRect,
                                                   const QRect& localSubRect,
                                                   const QString& prompt) const
{
    const ThemePalette pal = effectivePalette();
    const ExportOptions opts = Exporter::optionsFromConfig(m_config);
    const QRect exportBounds = Exporter::computeExportBounds(
        m_docState.chunks, m_docState.markup, m_session.sourceImage.size(), opts);
    const QImage rendered = Exporter::renderAssembled(
        m_docState.chunks, m_docState.markup, m_session.sourceImage, pal, opts);

    QImage baseImg;
    QRect baseRect;
    if (!rendered.isNull() && exportBounds.isValid() && !exportBounds.isEmpty()) {
        baseImg = rendered;
        baseRect = QRect(exportBounds.topLeft(), rendered.size());
    } else if (!m_session.sourceImage.isNull()) {
        baseImg = m_session.sourceImage;
        baseRect = QRect(QPoint(0, 0), m_session.sourceImage.size());
    }

    QRect contextBounds;
    if (baseRect.isValid() && !baseRect.isEmpty() && canvasRect.isValid() && !canvasRect.isEmpty()) {
        contextBounds = baseRect.united(canvasRect);
    } else if (baseRect.isValid() && !baseRect.isEmpty()) {
        contextBounds = baseRect;
    } else if (canvasRect.isValid() && !canvasRect.isEmpty()) {
        contextBounds = canvasRect;
    }

    QImage contextImg;
    if (contextBounds.isValid() && !contextBounds.isEmpty()) {
        if (!baseImg.isNull() && contextBounds == baseRect) {
            contextImg = baseImg;
        } else {
            QImage padded(contextBounds.size(), QImage::Format_ARGB32_Premultiplied);
            padded.fill(resolveContextBackdropColor(m_session.sourceImage, pal, opts));
            if (!baseImg.isNull()) {
                QPainter p(&padded);
                p.drawImage(baseRect.topLeft() - contextBounds.topLeft(), baseImg);
            }
            contextImg = std::move(padded);
        }
    }

    const QRect localMaskRect =
        contextBounds.isValid() ? canvasRect.translated(-contextBounds.topLeft()) : QRect();

    ChunkFillRequest req;
    req.targetChunkId = targetChunkId;
    req.canvasRect = canvasRect;
    req.localSubRect = localSubRect;
    req.userPrompt = prompt;
    req.contextImage = contextImg;
    req.binaryMask = buildMaskImage(contextImg.size(), localMaskRect);

    if (targetChunkId >= 0 && !localSubRect.isEmpty()) {
        if (const Chunk* target = m_docState.chunks.find(targetChunkId)) {
            req.baseChunkImage = target->activeImage();
        }
    }

    const QColor sampledBackdrop = Exporter::samplePageBackdrop(m_session.sourceImage, pal.surface);
    req.sampledHexPalette = {
        sampledBackdrop.name(QColor::HexRgb),
        pal.background.name(QColor::HexRgb),
        pal.surface.name(QColor::HexRgb),
        pal.foreground.name(QColor::HexRgb),
        pal.accent.name(QColor::HexRgb),
    };
    return req;
}

void MainWindow::onAiPromptSubmitted(const QString& prompt, const QString& providerId)
{
    if (!m_aiPopup || !m_canvas) {
        return;
    }
    const auto provider = m_providerRegistry->resolveChunkFill(m_config, providerId);
    if (!provider.has_value()) {
        showStatusHint(QStringLiteral("Selected AI provider is not available."));
        return;
    }

    const int targetChunkId = m_aiPopup->targetChunkId();
    const QRect canvasRect = m_aiPopup->targetCanvasRect();
    const QRect localSubRect = m_aiPopup->targetLocalSubRect();
    const ChunkFillRequest req =
        buildChunkFillRequest(targetChunkId, canvasRect, localSubRect, prompt);

    m_canvas->setAiBusyRect(canvasRect);
    showStatusHint(QStringLiteral("Generating AI Fill via %1…").arg(provider->displayName));
    m_chunkFillWorker->start(req, *provider, m_config);
}

void MainWindow::onChunkFillFinished(const ChunkFillResult& result)
{
    m_canvas->setAiBusyRect(std::nullopt);
    if (!m_docState.slicedPhase) {
        return;
    }

    ChunkVariant variant;
    variant.image = result.generatedImage;
    variant.prompt = result.promptUsed;
    variant.provider = result.providerName;
    variant.subRegion = result.localSubRect;

    DocumentState before = m_docState;
    DocumentState after = m_docState;
    after.activeRevisionId.clear();

    if (result.targetChunkId >= 0) {
        if (!after.chunks.appendChunkVariant(result.targetChunkId, variant)) {
            return;
        }
        m_undoStack->push(new MutateChunksCommand(
            m_docState, std::move(before), std::move(after), {}, QStringLiteral("AI Fill Variant")));
        m_canvas->triggerAiResultPopIn(result.targetChunkId, true);
    } else {
        const int newId = after.chunks.addStandaloneAiChunk(result.canvasRect, variant);
        if (newId < 0) {
            return;
        }
        m_undoStack->push(new MutateChunksCommand(
            m_docState, std::move(before), std::move(after), {}, QStringLiteral("AI Fill Slot")));
        m_canvas->triggerAiResultPopIn(newId, false);
    }

    onDocumentMutated();
    showStatusHint(QStringLiteral("Generated AI %1 via %2.")
                       .arg(result.usedSvgMode ? QStringLiteral("SVG") : QStringLiteral("image"),
                            result.providerName));
}

void MainWindow::onChunkFillFailed(const QString& error)
{
    m_canvas->setAiBusyRect(std::nullopt);
    const QString rawFull = QStringLiteral("AI Fill failed: %1").arg(error);
    QString display = rawFull;
    const bool isGeminiFreeQuota =
        error.contains(QLatin1String("429"))
        && (error.contains(QLatin1String("free_tier"), Qt::CaseInsensitive)
            || error.contains(QLatin1String("limit: 0"), Qt::CaseInsensitive)
            || error.contains(QLatin1String("quota"), Qt::CaseInsensitive));
    if (isGeminiFreeQuota) {
        display = QStringLiteral(
                      "Gemini free-tier quota is 0 for this model — switch provider to Antigravity (agy), "
                      "Claude, or Codex in the AI popup or Settings (Ctrl+,). (%1)")
                      .arg(error);
    }
    showStatusHint(display, true, rawFull);
}

void MainWindow::reportErrorStatusForTest(const QString& rawError)
{
    onChunkFillFailed(rawError);
}

void MainWindow::flashButtonLabel(QToolButton* btn,
                                  const QString& flashText,
                                  const QString& restoreText,
                                  int durationMs)
{
    if (!btn) {
        return;
    }
    btn->setText(flashText);
    const int seq = btn->property("flashSeq").toInt() + 1;
    btn->setProperty("flashSeq", seq);
    QTimer::singleShot(durationMs, btn, [btn, restoreText, seq]() {
        if (btn && btn->property("flashSeq").toInt() == seq) {
            btn->setText(restoreText);
        }
    });
}

void MainWindow::showStatusHint(const QString& text, bool isError, const QString& fullCopyText)
{
    m_statusIsError = isError;
    m_lastErrorCopyText = isError ? (fullCopyText.isEmpty() ? text : fullCopyText) : QString();

    if (m_statusHintLabel) {
        QString compact = text;
        compact.replace(QLatin1String("\r\n"), QLatin1String(" "));
        compact.replace(QLatin1Char('\n'), QLatin1String(" · "));
        compact.replace(QLatin1Char('\r'), QLatin1String(" "));
        compact = compact.simplified();
        m_statusHintLabel->setText(compact);
        m_statusHintLabel->setToolTip(isError ? m_lastErrorCopyText : compact);
        m_statusHintLabel->setProperty("error", isError);
        m_statusHintLabel->style()->unpolish(m_statusHintLabel);
        m_statusHintLabel->style()->polish(m_statusHintLabel);
    }
    if (m_copyErrorBtn) {
        m_copyErrorBtn->setVisible(isError);
    }
    if (m_dismissErrorBtn) {
        m_dismissErrorBtn->setVisible(isError);
    }
}

QToolButton* MainWindow::actionButton(ActionId action) const
{
    return m_actionButtons.value(action, nullptr);
}

QPushButton* MainWindow::stagingTrayCardButton(int chunkId) const
{
    return m_stagingCardButtons.value(chunkId, nullptr);
}

QToolButton* MainWindow::revisionButton(const QString& revisionId) const
{
    return m_revisionButtons.value(revisionId, nullptr);
}

void MainWindow::closeEvent(QCloseEvent* event)
{
    if (m_captureProc) {
        m_captureProc->disconnect(this);
        if (m_captureProc->state() != QProcess::NotRunning) {
            m_captureProc->terminate();
            m_captureProc->waitForFinished(300);
        }
        m_captureProc->deleteLater();
        m_captureProc = nullptr;
    }
    closeActiveSessionAndReleaseLock(true);
    event->accept();
}

void MainWindow::keyPressEvent(QKeyEvent* event)
{
    if (const auto action = m_keybinds.matchKeyEvent(event)) {
        if (triggerAction(*action)) {
            event->accept();
            return;
        }
    }
    QMainWindow::keyPressEvent(event);
}

bool MainWindow::eventFilter(QObject* watched, QEvent* event)
{
    if (watched == m_canvas) {
        if (event->type() == QEvent::Resize) {
            refreshWelcomeOverlay();
            refreshZoomLabel();
        } else if (event->type() == QEvent::Wheel || event->type() == QEvent::Paint) {
            refreshZoomLabel();
        }
    }
    return QMainWindow::eventFilter(watched, event);
}
