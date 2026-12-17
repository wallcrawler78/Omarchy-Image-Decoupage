#pragma once

#include "core/ChunkModel.h"
#include "core/SliceGraph.h"
#include "core/UndoCommands.h"
#include "settings/KeybindManager.h"
#include "theme/OmarchyTheme.h"

#include <QColor>
#include <QElapsedTimer>
#include <QHash>
#include <QImage>
#include <QLine>
#include <QMap>
#include <QPixmap>
#include <QPoint>
#include <QPointF>
#include <QPointer>
#include <QRect>
#include <QRectF>
#include <QSize>
#include <QTimer>
#include <QVector>
#include <QWidget>

#include <optional>

class QKeyEvent;
class QLineEdit;
class QMouseEvent;
class QPaintEvent;
class QResizeEvent;
class QWheelEvent;
class QUndoStack;
class SpringAnimator;
struct AppConfig;

enum class ActiveLayer {
    Chunks,
    Markup,
};

enum class EditorTool {
    SelectMove,
    SliceH,
    SliceV,
    SliceEraser,
    RippleH,
    RippleV,
    AiSlot,
    MarkupSelect,
    MarkupPencil,
    MarkupArrow,
    MarkupRect,
    MarkupEllipse,
    MarkupLine,
    MarkupText,
    MarkupBadge,
    MarkupEraser,
};

class CanvasView : public QWidget {
    Q_OBJECT

public:
    explicit CanvasView(QWidget* parent = nullptr);
    ~CanvasView() override;

    void bindState(DocumentState* state,
                   QUndoStack* undoStack,
                   const QImage* sourceImage,
                   OmarchyTheme* theme,
                   AppConfig* config,
                   KeybindManager* keybinds);

    SpringAnimator* animator() const { return m_animator; }
    bool executeAction(ActionId action);
    void notifyExternalDocumentChange();
    void triggerAiResultPopIn(int chunkId, bool isVariantSwap);
    bool isReplayingUndoRedo() const { return m_replayingUndoRedo; }

    ActiveLayer activeLayer() const { return m_activeLayer; }
    void setActiveLayer(ActiveLayer layer);

    EditorTool activeTool() const { return m_activeTool; }
    void setActiveTool(EditorTool tool);

    CutMode cutMode() const { return m_cutMode; }
    void setCutMode(CutMode mode);

    QVector<int> selectedChunkIds() const { return m_selectedChunkIds; }
    void selectChunks(const QVector<int>& ids);

    bool showDiffOutlines() const { return m_showDiffOutlines; }
    void setShowDiffOutlines(bool show);

    std::optional<QRect> aiBusyRect() const { return m_aiBusyRect; }
    void setAiBusyRect(std::optional<QRect> rect);

    void zoomIn();
    void zoomOut();
    void zoomFit();
    void zoom100();
    qreal zoomFactor() const { return m_zoom; }

    void setMarkupColor(QColor color);
    QColor markupColor() const { return m_markupColor; }
    void setMarkupStrokeWidth(qreal width);
    qreal markupStrokeWidth() const { return m_markupStrokeWidth; }
    void setMarkupFilled(bool filled);
    bool markupFilled() const { return m_markupFilled; }

    QPointF widgetToCanvas(QPointF widgetPos) const;
    QPointF canvasToWidget(QPointF canvasPos) const;
    QPoint viewportCenterCanvas() const;

    static QRect clampAiSlotRect(const ChunkModel& chunks,
                                 QPoint dragStartImg,
                                 QPoint dragEndImg,
                                 int* outTargetChunkId);

signals:
    void layerChanged(ActiveLayer layer);
    void toolChanged(EditorTool tool);
    void selectionChanged(const QVector<int>& ids);
    void cutModeChanged(CutMode mode);
    void documentMutated();
    void aiPromptRequested(int targetChunkId, QRect canvasRect, QRect localSubRect);
    void statusHint(const QString& hint);
    void unhandledActionRequested(ActionId action);

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void keyReleaseEvent(QKeyEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void enterEvent(QEnterEvent* event) override;
    void leaveEvent(QEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;
    bool focusNextPrevChild(bool next) override;

private:
    enum class DragMode {
        None,
        Pan,
        SliceLine,
        ChunkDrag,
        MarqueeSelect,
        RippleDrag,
        AiSlotDrag,
        MarkupDraw,
        MarkupMove,
        MarkupErase,
    };

    struct VariantPillLayout {
        bool visible = false;
        int chunkId = -1;
        QRectF pillRect;
        QRectF prevRect;
        QRectF labelRect;
        QRectF nextRect;
        QRectF regenRect;
        int activeIdx = 0;
        int totalVariants = 0;
        QString tooltipText;
    };

    static ActiveLayer layerForTool(EditorTool tool);
    static bool isWindowLevelAction(ActionId action);

    ThemePalette currentPalette() const;
    QSize sourceFrameSize() const;
    int snapThresholdPx() const;
    int nudgeStepPx() const;
    int openCanvasStridePx() const;
    qreal ghostOpacityValue() const;
    qreal diffOutlineOpacityValue() const;
    void syncMotionIntensity();

    void refreshHolesCache();
    void refreshBackdropCache();
    void cancelActiveInteractions();
    QPixmap badgePixmap(const QString& iconName, const QColor& tint) const;
    void applyInitialViewportFraming();
    void zoomAroundWidgetPoint(qreal targetZoom, QPointF anchorWidget);
    void clampPanBounds();

    const Chunk* hitTestChunk(QPointF canvasPt) const;
    VariantPillLayout computeVariantPillLayout() const;
    void updateHoverState(QPointF canvasPt, QPointF widgetPt, Qt::KeyboardModifiers mods);
    void updateCursorShape();

    bool executeSlideOrSwap(Direction dir, bool isSwap);
    bool executeNudge(Direction dir, int stepPx);
    bool dropSliceAtPoint(CutOrientation ori, QPoint imgPt, bool snapToGrid);
    void commitSliceMutation(DocumentState before, DocumentState after, const QString& label);
    void commitChunkMutation(DocumentState before, DocumentState after, const QString& label);
    void commitMarkupMutation(DocumentState before, DocumentState after, const QString& label);
    void commitDragPositions(const QMap<int, QPoint>& newPositions,
                             const QMap<int, QPoint>& animFromPositions,
                             const QString& label);

    void beginInlineTextEdit(QPointF canvasPos, std::optional<int> existingItemId);
    void commitInlineTextEdit();
    void cancelInlineTextEdit();

    void paintWorkspaceAndBackdrop(QPainter& p, const ThemePalette& pal) const;
    void paintPhase1Slices(QPainter& p, const ThemePalette& pal, const QRectF& visibleCanvas) const;
    void paintPhase2Chunks(QPainter& p, const ThemePalette& pal, const QRectF& visibleCanvas) const;
    void paintChunkVisual(QPainter& p,
                          const Chunk& c,
                          QPoint drawPos,
                          bool selected,
                          const ThemePalette& pal) const;
    void paintVariantPill(QPainter& p, const ThemePalette& pal) const;
    void paintMarkupLayer(QPainter& p, const ThemePalette& pal) const;
    void paintActiveLayerFrame(QPainter& p, const ThemePalette& pal) const;

    DocumentState* m_state = nullptr;
    QUndoStack* m_undoStack = nullptr;
    const QImage* m_sourceImage = nullptr;
    OmarchyTheme* m_theme = nullptr;
    AppConfig* m_config = nullptr;
    KeybindManager* m_keybinds = nullptr;
    QMetaObject::Connection m_themeConn;

    SpringAnimator* m_animator = nullptr;
    QTimer m_shimmerTimer;
    qreal m_shimmerPhase = 0.0;

    ActiveLayer m_activeLayer = ActiveLayer::Chunks;
    EditorTool m_activeTool = EditorTool::SelectMove;
    EditorTool m_lastChunksTool = EditorTool::SelectMove;
    EditorTool m_lastMarkupTool = EditorTool::MarkupPencil;
    CutMode m_cutMode = CutMode::Cull;

    QVector<int> m_selectedChunkIds;
    std::optional<int> m_selectedMarkupId;
    bool m_showDiffOutlines = false;
    std::optional<QRect> m_aiBusyRect;

    qreal m_zoom = 1.0;
    QPointF m_pan = QPointF(24.0, 24.0);
    bool m_hasUserCamera = false;

    QColor m_markupColor = QColor(0xf7, 0x76, 0x8e);
    qreal m_markupStrokeWidth = 3.0;
    bool m_markupFilled = false;

    bool m_spacePressed = false;
    bool m_pointerInsideWidget = false;
    QPointF m_hoverWidgetPos;
    QPointF m_hoverCanvasPos;

    QVector<QRect> m_cachedHoles;
    QColor m_cachedBackdropColor;
    qint64 m_cachedBackdropSourceKey = 0;
    QRgb m_cachedBackdropFallbackRgba = 0;
    bool m_hasCachedBackdrop = false;
    mutable QHash<QString, QPixmap> m_badgePixmapCache;
    std::optional<CutSegment> m_hoveredSliceSegment;
    int m_hoveredChunkId = -1;
    int m_hoveredHoleIndex = -1;

    DragMode m_dragMode = DragMode::None;
    QPointF m_dragStartWidget;
    QPointF m_dragLastWidget;
    QPointF m_dragStartCanvas;
    QPointF m_dragCurrentCanvas;

    DocumentState m_dragBeforeState;
    int m_draggingSliceSegId = -1;
    int m_draggingSliceOrigCoord = -1;
    CutOrientation m_draggingSliceOri = CutOrientation::Horizontal;
    SliceGraph m_previewSliceGraph;
    bool m_hasSlicePreview = false;

    std::optional<CutSegment> m_lastErasedSegment;
    DocumentState m_lastErasedBeforeState;
    SliceGraph m_lastErasedAfterGraph;
    QPointF m_lastErasedWidgetPos;
    QElapsedTimer m_lastErasedTimer;
    bool m_lastErasedPushedToUndo = false;

    QPoint m_dragSelectionStartTopLeft;
    QMap<int, QPoint> m_dragPreviewPositions;
    bool m_dragSnapped = false;
    QVector<QLine> m_activeSnapGuides;
    bool m_pinnedDragRecoiled = false;

    QRect m_aiSlotPreviewRect;
    int m_aiSlotPreviewTargetChunkId = -1;

    std::optional<int> m_rippleAnchorCoord;

    MarkupItem m_draftMarkupItem;
    bool m_hasDraftMarkup = false;
    MarkupModel m_previewMarkupModel;
    bool m_hasPreviewMarkup = false;
    bool m_markupEraseChanged = false;

    QPointer<QLineEdit> m_textEdit;
    QPointF m_textEditCanvasPos;
    std::optional<int> m_editingMarkupId;
    bool m_closingTextEdit = false;
    bool m_replayingUndoRedo = false;
};
