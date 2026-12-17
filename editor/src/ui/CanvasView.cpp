#include "ui/CanvasView.h"

#include "core/Exporter.h"
#include "core/LayoutPhysics.h"
#include "settings/AppConfig.h"
#include "theme/IconLoader.h"
#include "ui/SpringAnimator.h"

#include <QFont>
#include <QFontMetricsF>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <QResizeEvent>
#include <QSet>
#include <QStyleHints>
#include <QUndoStack>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>
#include <limits>

namespace {

constexpr qreal kMinZoom = 0.01;
constexpr qreal kMaxZoom = 8.0;
constexpr qreal kHitTolScreenPx = 9.0;
constexpr int kSliceSnapGridPx = 8;

QPoint snapPointToGrid(QPoint pt, int step)
{
    return QPoint(qRound(static_cast<qreal>(pt.x()) / step) * step,
                  qRound(static_cast<qreal>(pt.y()) / step) * step);
}

QPointF snapLineEndpoint45(QPointF origin, QPointF target)
{
    const QPointF delta = target - origin;
    const qreal len = std::hypot(delta.x(), delta.y());
    if (len < 1e-3) {
        return target;
    }
    const qreal angle = std::atan2(delta.y(), delta.x());
    constexpr qreal kQuarterPi = 3.14159265358979323846 / 4.0;
    const qreal snappedAngle = std::round(angle / kQuarterPi) * kQuarterPi;
    return origin + QPointF(std::cos(snappedAngle) * len, std::sin(snappedAngle) * len);
}

QRectF constrainSquareOrCircle(QPointF origin, QPointF target)
{
    const QPointF delta = target - origin;
    const qreal side = std::max(std::abs(delta.x()), std::abs(delta.y()));
    const qreal sx = (delta.x() >= 0.0) ? 1.0 : -1.0;
    const qreal sy = (delta.y() >= 0.0) ? 1.0 : -1.0;
    return QRectF(origin, origin + QPointF(sx * side, sy * side)).normalized();
}

} // namespace

CanvasView::CanvasView(QWidget* parent)
    : QWidget(parent)
    , m_animator(new SpringAnimator(this))
{
    setFocusPolicy(Qt::StrongFocus);
    setMouseTracking(true);
    setAutoFillBackground(false);

    connect(m_animator, &SpringAnimator::frameUpdated, this, [this]() { update(); });

    m_shimmerTimer.setInterval(33);
    connect(&m_shimmerTimer, &QTimer::timeout, this, [this]() {
        m_shimmerPhase += 0.045;
        if (m_shimmerPhase >= 1.0) {
            m_shimmerPhase -= 1.0;
        }
        update();
    });
}

CanvasView::~CanvasView() = default;

void CanvasView::bindState(DocumentState* state,
                           QUndoStack* undoStack,
                           const QImage* sourceImage,
                           OmarchyTheme* theme,
                           AppConfig* config,
                           KeybindManager* keybinds)
{
    if (m_themeConn) {
        disconnect(m_themeConn);
        m_themeConn = {};
    }

    cancelInlineTextEdit();
    cancelActiveInteractions();
    m_selectedChunkIds.clear();
    m_selectedMarkupId.reset();
    m_hoveredSliceSegment.reset();
    m_hoveredChunkId = -1;
    m_hoveredHoleIndex = -1;
    m_rippleAnchorCoord.reset();

    m_state = state;
    m_undoStack = undoStack;
    m_sourceImage = sourceImage;
    m_theme = theme;
    m_config = config;
    m_keybinds = keybinds;

    if (m_theme) {
        m_themeConn = connect(m_theme, &OmarchyTheme::themeChanged, this, [this](const ThemePalette&) {
            m_badgePixmapCache.clear();
            refreshBackdropCache();
            update();
        });
    }

    syncMotionIntensity();
    m_animator->clear();
    m_badgePixmapCache.clear();
    refreshBackdropCache();
    refreshHolesCache();
    m_hasUserCamera = false;
    applyInitialViewportFraming();
    updateCursorShape();
    update();
}

void CanvasView::notifyExternalDocumentChange()
{
    syncMotionIntensity();
    cancelInlineTextEdit();
    cancelActiveInteractions();

    if (m_state) {
        QVector<int> validSelection;
        validSelection.reserve(m_selectedChunkIds.size());
        for (int id : m_selectedChunkIds) {
            const Chunk* c = m_state->chunks.find(id);
            if (c && !c->staged && !validSelection.contains(id)) {
                validSelection.push_back(id);
            }
        }
        const QVector<int> expanded = m_state->chunks.expandSelectionWithGroups(validSelection);
        QVector<int> normalized;
        normalized.reserve(expanded.size());
        for (int id : expanded) {
            const Chunk* c = m_state->chunks.find(id);
            if (c && !c->staged && !normalized.contains(id)) {
                normalized.push_back(id);
            }
        }
        if (normalized != m_selectedChunkIds) {
            m_selectedChunkIds = std::move(normalized);
            emit selectionChanged(m_selectedChunkIds);
        }

        if (m_selectedMarkupId.has_value() && !m_state->markup.find(*m_selectedMarkupId)) {
            m_selectedMarkupId.reset();
        }
    } else {
        m_selectedChunkIds.clear();
        m_selectedMarkupId.reset();
    }

    refreshBackdropCache();
    refreshHolesCache();
    updateCursorShape();
    update();
}

void CanvasView::triggerAiResultPopIn(int chunkId, bool isVariantSwap)
{
    syncMotionIntensity();
    if (m_state && m_state->chunks.find(chunkId)) {
        selectChunks({chunkId});
    }
    if (isVariantSwap) {
        m_animator->triggerVariantSwap(chunkId);
    } else {
        m_animator->triggerPopIn(chunkId);
    }
    refreshHolesCache();
    update();
}

ActiveLayer CanvasView::layerForTool(EditorTool tool)
{
    switch (tool) {
    case EditorTool::SelectMove:
    case EditorTool::SliceH:
    case EditorTool::SliceV:
    case EditorTool::SliceEraser:
    case EditorTool::RippleH:
    case EditorTool::RippleV:
    case EditorTool::AiSlot:
        return ActiveLayer::Chunks;
    case EditorTool::MarkupSelect:
    case EditorTool::MarkupPencil:
    case EditorTool::MarkupArrow:
    case EditorTool::MarkupRect:
    case EditorTool::MarkupEllipse:
    case EditorTool::MarkupLine:
    case EditorTool::MarkupText:
    case EditorTool::MarkupBadge:
    case EditorTool::MarkupEraser:
        return ActiveLayer::Markup;
    }
    return ActiveLayer::Chunks;
}

bool CanvasView::isWindowLevelAction(ActionId action)
{
    switch (action) {
    case ActionId::AiAutoSlice:
    case ActionId::SaveSession:
    case ActionId::SaveRevision:
    case ActionId::PrevRevision:
    case ActionId::NextRevision:
    case ActionId::CopyImage:
    case ActionId::QuickExport:
    case ActionId::ExportAs:
    case ActionId::OpenSettings:
        return true;
    default:
        return false;
    }
}

void CanvasView::setActiveLayer(ActiveLayer layer)
{
    if (m_activeLayer == layer && layerForTool(m_activeTool) == layer) {
        return;
    }

    cancelInlineTextEdit();
    cancelActiveInteractions();
    const bool layerModified = (m_activeLayer != layer);
    m_activeLayer = layer;

    const EditorTool desiredTool =
        (layer == ActiveLayer::Chunks) ? m_lastChunksTool : m_lastMarkupTool;
    const bool toolModified = (m_activeTool != desiredTool);
    m_activeTool = desiredTool;

    if (layerModified) {
        emit layerChanged(m_activeLayer);
    }
    if (toolModified) {
        emit toolChanged(m_activeTool);
    }
    updateCursorShape();
    update();
}

void CanvasView::setActiveTool(EditorTool tool)
{
    cancelInlineTextEdit();
    cancelActiveInteractions();
    const ActiveLayer targetLayer = layerForTool(tool);
    const bool layerModified = (m_activeLayer != targetLayer);
    const bool toolModified = (m_activeTool != tool);

    m_activeLayer = targetLayer;
    m_activeTool = tool;

    if (targetLayer == ActiveLayer::Chunks) {
        m_lastChunksTool = tool;
    } else {
        m_lastMarkupTool = tool;
    }

    if (tool == EditorTool::AiSlot) {
        refreshHolesCache();
    }

    if (layerModified) {
        emit layerChanged(m_activeLayer);
    }
    if (toolModified) {
        emit toolChanged(m_activeTool);
    }
    updateCursorShape();
    update();
}

void CanvasView::setCutMode(CutMode mode)
{
    if (m_cutMode == mode) {
        return;
    }
    m_cutMode = mode;
    emit cutModeChanged(m_cutMode);
    emit statusHint(m_cutMode == CutMode::Cull ? QStringLiteral("Cut Mode: Cull (Pass-Through)")
                                              : QStringLiteral("Cut Mode: Stop-at-Path (T-Junction)"));
    update();
}

void CanvasView::selectChunks(const QVector<int>& ids)
{
    QVector<int> normalized;
    if (m_state) {
        const QVector<int> expanded = m_state->chunks.expandSelectionWithGroups(ids);
        for (int id : expanded) {
            const Chunk* c = m_state->chunks.find(id);
            if (c && !c->staged && !normalized.contains(id)) {
                normalized.push_back(id);
            }
        }
    } else {
        normalized = ids;
    }

    if (normalized == m_selectedChunkIds) {
        return;
    }
    m_selectedChunkIds = std::move(normalized);
    emit selectionChanged(m_selectedChunkIds);
    update();
}

void CanvasView::setShowDiffOutlines(bool show)
{
    if (m_showDiffOutlines == show) {
        return;
    }
    m_showDiffOutlines = show;
    update();
}

void CanvasView::setAiBusyRect(std::optional<QRect> rect)
{
    if (rect.has_value() && !rect->isEmpty()) {
        m_aiBusyRect = rect;
        m_shimmerPhase = 0.0;
        if (!m_shimmerTimer.isActive()) {
            m_shimmerTimer.start();
        }
    } else {
        m_aiBusyRect.reset();
        m_shimmerTimer.stop();
    }
    update();
}

void CanvasView::zoomIn()
{
    const QPointF center(std::max(1, width()) * 0.5, std::max(1, height()) * 0.5);
    zoomAroundWidgetPoint(m_zoom * 1.25, center);
}

void CanvasView::zoomOut()
{
    const QPointF center(std::max(1, width()) * 0.5, std::max(1, height()) * 0.5);
    zoomAroundWidgetPoint(m_zoom / 1.25, center);
}

void CanvasView::zoomFit()
{
    const QSize frame = sourceFrameSize();
    QRectF contentRect =
        frame.isValid() && !frame.isEmpty() ? QRectF(QPointF(0, 0), QSizeF(frame)) : QRectF();

    if (m_state && m_state->slicedPhase) {
        for (const Chunk& c : m_state->chunks.chunks()) {
            if (c.staged) {
                continue;
            }
            const QRectF r(c.rect());
            contentRect = contentRect.isValid() ? contentRect.united(r) : r;
        }
        const QRectF mBounds = m_state->markup.boundingRect();
        if (mBounds.isValid() && !mBounds.isEmpty()) {
            contentRect = contentRect.isValid() ? contentRect.united(mBounds) : mBounds;
        }
    }

    if (!contentRect.isValid() || contentRect.isEmpty()) {
        contentRect = QRectF(0.0, 0.0, 800.0, 600.0);
    }

    const qreal vw = width() > 0 ? static_cast<qreal>(width()) : 800.0;
    const qreal vh = height() > 0 ? static_cast<qreal>(height()) : 600.0;
    const qreal pad = 32.0;
    const qreal availW = std::max<qreal>(48.0, vw - pad * 2.0);
    const qreal availH = std::max<qreal>(48.0, vh - pad * 2.0);

    const qreal fitZoom = std::clamp(
        std::min(availW / contentRect.width(), availH / contentRect.height()), kMinZoom, 4.0);
    m_zoom = fitZoom;

    const QPointF contentCenter = contentRect.center();
    m_pan = QPointF(vw * 0.5, vh * 0.5) - contentCenter * m_zoom;
    m_hasUserCamera = true;
    clampPanBounds();
    update();
}

void CanvasView::zoom100()
{
    m_zoom = 1.0;
    const QSize frame = sourceFrameSize();
    const qreal vw = width() > 0 ? static_cast<qreal>(width()) : 800.0;
    const qreal vh = height() > 0 ? static_cast<qreal>(height()) : 600.0;
    const qreal imgW = frame.isValid() && !frame.isEmpty() ? frame.width() : 800.0;
    const qreal imgH = frame.isValid() && !frame.isEmpty() ? frame.height() : 600.0;

    const qreal panX = (imgW <= vw - 48.0) ? (vw - imgW) * 0.5 : 24.0;
    const qreal panY = (imgH <= vh - 48.0) ? (vh - imgH) * 0.5 : 24.0;
    m_pan = QPointF(panX, panY);
    m_hasUserCamera = true;
    clampPanBounds();
    update();
}

void CanvasView::setMarkupColor(QColor color)
{
    if (color.isValid()) {
        m_markupColor = color;
        update();
    }
}

void CanvasView::setMarkupStrokeWidth(qreal width)
{
    m_markupStrokeWidth = std::clamp(width, 1.0, 24.0);
    update();
}

void CanvasView::setMarkupFilled(bool filled)
{
    m_markupFilled = filled;
    update();
}

QPointF CanvasView::widgetToCanvas(QPointF widgetPos) const
{
    const qreal z = (std::isfinite(m_zoom) && m_zoom > 0.0) ? m_zoom : 1.0;
    return (widgetPos - m_pan) / z;
}

QPointF CanvasView::canvasToWidget(QPointF canvasPos) const
{
    const qreal z = (std::isfinite(m_zoom) && m_zoom > 0.0) ? m_zoom : 1.0;
    return canvasPos * z + m_pan;
}

QPoint CanvasView::viewportCenterCanvas() const
{
    const QPointF centerW(std::max(1, width()) * 0.5, std::max(1, height()) * 0.5);
    return widgetToCanvas(centerW).toPoint();
}

QRect CanvasView::clampAiSlotRect(const ChunkModel& chunks,
                                  QPoint dragStartImg,
                                  QPoint dragEndImg,
                                  int* outTargetChunkId)
{
    // Hit-test active non-staged chunks in top-to-bottom paint z-order (ghosted on top).
    const Chunk* hitChunk = nullptr;
    const auto& list = chunks.chunks();
    for (int i = list.size() - 1; i >= 0; --i) {
        const Chunk& c = list[i];
        if (!c.staged && c.ghosted && c.rect().contains(dragStartImg)) {
            hitChunk = &c;
            break;
        }
    }
    if (!hitChunk) {
        for (int i = list.size() - 1; i >= 0; --i) {
            const Chunk& c = list[i];
            if (!c.staged && !c.ghosted && c.rect().contains(dragStartImg)) {
                hitChunk = &c;
                break;
            }
        }
    }

    if (hitChunk) {
        if (outTargetChunkId) {
            *outTargetChunkId = hitChunk->id;
        }
        const QRect cr = hitChunk->rect();
        const int crRight = cr.x() + cr.width();
        const int crBottom = cr.y() + cr.height();
        const int sx = std::clamp(dragStartImg.x(), cr.x(), crRight);
        const int sy = std::clamp(dragStartImg.y(), cr.y(), crBottom);
        const int ex = std::clamp(dragEndImg.x(), cr.x(), crRight);
        const int ey = std::clamp(dragEndImg.y(), cr.y(), crBottom);

        int x0 = std::min(sx, ex);
        int x1 = std::max(sx, ex);
        int y0 = std::min(sy, ey);
        int y1 = std::max(sy, ey);

        if (x0 == x1) {
            if (x1 < crRight) {
                x1 = x0 + 1;
            } else {
                x0 = std::max(cr.x(), x1 - 1);
            }
        }
        if (y0 == y1) {
            if (y1 < crBottom) {
                y1 = y0 + 1;
            } else {
                y0 = std::max(cr.y(), y1 - 1);
            }
        }
        return QRect(x0, y0, x1 - x0, y1 - y0);
    }

    if (outTargetChunkId) {
        *outTargetChunkId = -1;
    }

    QVector<QRect> obstacles;
    for (const Chunk& c : list) {
        if (!c.staged && !c.ghosted && c.size.width() > 0 && c.size.height() > 0) {
            obstacles.push_back(c.rect());
        }
    }

    const int sx = dragStartImg.x();
    const int sy = dragStartImg.y();
    int targetEx = dragEndImg.x();
    int targetEy = dragEndImg.y();
    if (targetEx == sx) {
        targetEx = sx + 1;
    }
    if (targetEy == sy) {
        targetEy = sy + 1;
    }

    const bool dirRight = (targetEx >= sx);
    const bool dirDown = (targetEy >= sy);

    QVector<int> candXs;
    candXs.push_back(targetEx);
    for (const QRect& r : obstacles) {
        if (dirRight) {
            if (r.x() >= sx && r.x() < targetEx && !candXs.contains(r.x())) {
                candXs.push_back(r.x());
            }
        } else {
            const int rRight = r.x() + r.width();
            if (rRight <= sx && rRight > targetEx && !candXs.contains(rRight)) {
                candXs.push_back(rRight);
            }
        }
    }

    QRect bestRect;
    qint64 bestArea = -1;
    const bool preferX = std::abs(targetEx - sx) >= std::abs(targetEy - sy);
    qint64 bestTieExtent = -1;

    for (int cx : candXs) {
        const int ax0 = std::min(sx, cx);
        const int ax1 = std::max(sx, cx);
        if (ax0 >= ax1) {
            continue;
        }

        int cy = targetEy;
        for (const QRect& r : obstacles) {
            if (std::max(ax0, r.x()) >= std::min(ax1, r.x() + r.width())) {
                continue;
            }
            const int rTop = r.y();
            const int rBottom = r.y() + r.height();
            if (dirDown) {
                if (rTop >= sy) {
                    cy = std::min(cy, rTop);
                } else if (rBottom > sy) {
                    cy = sy;
                }
            } else {
                if (rBottom <= sy) {
                    cy = std::max(cy, rBottom);
                } else if (rTop < sy) {
                    cy = sy;
                }
            }
        }

        const int ay0 = std::min(sy, cy);
        const int ay1 = std::max(sy, cy);
        if (ay0 >= ay1) {
            continue;
        }

        const qint64 w = ax1 - ax0;
        const qint64 h = ay1 - ay0;
        const qint64 area = w * h;
        const qint64 tieExtent = preferX ? w : h;

        if (area > bestArea || (area == bestArea && tieExtent > bestTieExtent)) {
            bestArea = area;
            bestTieExtent = tieExtent;
            bestRect = QRect(ax0, ay0, static_cast<int>(w), static_cast<int>(h));
        }
    }

    return bestRect;
}

ThemePalette CanvasView::currentPalette() const
{
    const bool follow = !m_config || m_config->followOmarchyTheme;
    ThemePalette pal = (follow && m_theme) ? m_theme->palette() : OmarchyTheme::tokyoNightFallback();
    if (m_config && !m_config->customAccentHex.trimmed().isEmpty()) {
        const QColor overrideCol(m_config->customAccentHex.trimmed());
        if (overrideCol.isValid()) {
            pal.accent = overrideCol;
        }
    }
    return pal;
}

QSize CanvasView::sourceFrameSize() const
{
    if (m_sourceImage && !m_sourceImage->isNull()) {
        return m_sourceImage->size();
    }
    if (m_state && m_state->sliceGraph.imageSize().isValid()) {
        return m_state->sliceGraph.imageSize();
    }
    return {};
}

int CanvasView::snapThresholdPx() const
{
    return m_config ? std::max(0, m_config->snapThresholdPx) : 14;
}

int CanvasView::nudgeStepPx() const
{
    return m_config ? std::max(1, m_config->nudgeStepPx) : 8;
}

int CanvasView::openCanvasStridePx() const
{
    return m_config ? std::max(1, m_config->openCanvasStridePx) : 64;
}

qreal CanvasView::ghostOpacityValue() const
{
    return m_config ? std::clamp(m_config->ghostOpacity, 0.1, 1.0) : 0.55;
}

qreal CanvasView::diffOutlineOpacityValue() const
{
    return m_config ? std::clamp(m_config->diffOutlineOpacity, 0.05, 1.0) : 0.45;
}

void CanvasView::syncMotionIntensity()
{
    if (m_animator) {
        m_animator->setIntensity(m_config ? m_config->motionIntensity : 70);
    }
}

void CanvasView::refreshHolesCache()
{
    if (m_state && m_state->slicedPhase) {
        m_cachedHoles = m_state->chunks.detectEmptyHoles(sourceFrameSize());
    } else {
        m_cachedHoles.clear();
    }
}

void CanvasView::refreshBackdropCache()
{
    const ThemePalette pal = currentPalette();
    const QColor fallback = pal.surface;
    if (m_sourceImage && !m_sourceImage->isNull()) {
        const qint64 srcKey = m_sourceImage->cacheKey();
        const QRgb fbRgba = fallback.rgba();
        if (m_hasCachedBackdrop && m_cachedBackdropSourceKey == srcKey
            && m_cachedBackdropFallbackRgba == fbRgba) {
            return;
        }
        m_cachedBackdropColor = Exporter::samplePageBackdrop(*m_sourceImage, fallback);
        m_cachedBackdropSourceKey = srcKey;
        m_cachedBackdropFallbackRgba = fbRgba;
        m_hasCachedBackdrop = true;
    } else {
        m_cachedBackdropColor = fallback;
        m_cachedBackdropSourceKey = 0;
        m_cachedBackdropFallbackRgba = fallback.rgba();
        m_hasCachedBackdrop = false;
    }
}

void CanvasView::cancelActiveInteractions()
{
    m_dragMode = DragMode::None;
    m_dragPreviewPositions.clear();
    m_dragSnapped = false;
    m_activeSnapGuides.clear();
    m_hasSlicePreview = false;
    m_hasDraftMarkup = false;
    m_hasPreviewMarkup = false;
    m_markupEraseChanged = false;
    m_aiSlotPreviewRect = QRect();
    m_aiSlotPreviewTargetChunkId = -1;
    m_lastErasedSegment.reset();
}

QPixmap CanvasView::badgePixmap(const QString& iconName, const QColor& tint) const
{
    const QString key = iconName + QLatin1Char('#') + QString::number(tint.rgba(), 16);
    const auto it = m_badgePixmapCache.constFind(key);
    if (it != m_badgePixmapCache.constEnd()) {
        return it.value();
    }
    const QPixmap pm = IconLoader::renderPixmap(iconName, tint, 12, 2.0);
    m_badgePixmapCache.insert(key, pm);
    return pm;
}

void CanvasView::applyInitialViewportFraming()
{
    const QSize frame = sourceFrameSize();
    if (!frame.isValid() || frame.isEmpty()) {
        zoom100();
        m_hasUserCamera = false;
        return;
    }

    if (frame.height() > frame.width() * 2.5) {
        const qreal vw = width() > 0 ? static_cast<qreal>(width()) : 800.0;
        const qreal availW = std::max<qreal>(64.0, vw - 64.0);
        m_zoom = std::clamp(availW / static_cast<qreal>(frame.width()), 0.25, 1.0);
        m_pan = QPointF((vw - frame.width() * m_zoom) * 0.5, 24.0);
        clampPanBounds();
        m_hasUserCamera = false;
        return;
    }

    zoomFit();
    m_hasUserCamera = false;
}

void CanvasView::zoomAroundWidgetPoint(qreal targetZoom, QPointF anchorWidget)
{
    const qreal clamped = std::clamp(targetZoom, kMinZoom, kMaxZoom);
    const QPointF anchorCanvas = widgetToCanvas(anchorWidget);
    m_zoom = clamped;
    m_pan = anchorWidget - anchorCanvas * m_zoom;
    m_hasUserCamera = true;
    clampPanBounds();
    update();
}

void CanvasView::clampPanBounds()
{
    const QSize frame = sourceFrameSize();
    QRectF bounds = (frame.isValid() && !frame.isEmpty())
        ? QRectF(0.0, 0.0, frame.width(), frame.height())
        : QRectF(0.0, 0.0, 800.0, 600.0);

    if (m_state && m_state->slicedPhase) {
        for (const Chunk& c : m_state->chunks.chunks()) {
            if (!c.staged) {
                bounds = bounds.united(QRectF(c.rect()));
            }
        }
    }

    const qreal vw = width() > 0 ? static_cast<qreal>(width()) : 800.0;
    const qreal vh = height() > 0 ? static_cast<qreal>(height()) : 600.0;
    const qreal keepVisiblePx = 64.0;

    const qreal minPanX = keepVisiblePx - bounds.right() * m_zoom;
    const qreal maxPanX = vw - keepVisiblePx - bounds.left() * m_zoom;
    const qreal minPanY = keepVisiblePx - bounds.bottom() * m_zoom;
    const qreal maxPanY = vh - keepVisiblePx - bounds.top() * m_zoom;

    if (minPanX <= maxPanX) {
        m_pan.setX(std::clamp(m_pan.x(), minPanX, maxPanX));
    }
    if (minPanY <= maxPanY) {
        m_pan.setY(std::clamp(m_pan.y(), minPanY, maxPanY));
    }
}

const Chunk* CanvasView::hitTestChunk(QPointF canvasPt) const
{
    if (!m_state || !m_state->slicedPhase) {
        return nullptr;
    }

    const QPoint pt = QPoint(static_cast<int>(std::floor(canvasPt.x())),
                           static_cast<int>(std::floor(canvasPt.y())));
    const auto& list = m_state->chunks.chunks();

    // Ghosted chunks render on top of static chunks, so check them first.
    for (int i = list.size() - 1; i >= 0; --i) {
        const Chunk& c = list[i];
        if (!c.staged && c.ghosted && c.rect().contains(pt)) {
            return &c;
        }
    }
    for (int i = list.size() - 1; i >= 0; --i) {
        const Chunk& c = list[i];
        if (!c.staged && !c.ghosted && c.rect().contains(pt)) {
            return &c;
        }
    }
    return nullptr;
}

CanvasView::VariantPillLayout CanvasView::computeVariantPillLayout() const
{
    VariantPillLayout layout;
    if (m_dragMode != DragMode::None || !m_state || !m_state->slicedPhase
        || m_activeLayer != ActiveLayer::Chunks || m_selectedChunkIds.size() != 1) {
        return layout;
    }

    const Chunk* c = m_state->chunks.find(m_selectedChunkIds.first());
    if (!c || c->staged || c->variants.size() < 2) {
        return layout;
    }

    const qreal pillW = 164.0;
    const qreal pillH = 28.0;
    const QPointF chunkTopLeftW = canvasToWidget(QPointF(c->pos));
    const qreal chunkWidthW = static_cast<qreal>(c->size.width()) * m_zoom;
    const qreal centerX = chunkTopLeftW.x() + chunkWidthW * 0.5;

    const qreal maxLeft = std::max<qreal>(8.0, static_cast<qreal>(width()) - pillW - 8.0);
    const qreal maxTop = std::max<qreal>(8.0, static_cast<qreal>(height()) - pillH - 8.0);
    const qreal pillX = std::clamp(centerX - pillW * 0.5, 8.0, maxLeft);
    const qreal pillY = std::clamp(chunkTopLeftW.y() - pillH - 8.0, 8.0, maxTop);

    layout.visible = true;
    layout.chunkId = c->id;
    layout.pillRect = QRectF(pillX, pillY, pillW, pillH);
    layout.prevRect = QRectF(pillX + 2.0, pillY + 2.0, 28.0, pillH - 4.0);
    layout.labelRect = QRectF(pillX + 30.0, pillY + 2.0, 74.0, pillH - 4.0);
    layout.nextRect = QRectF(pillX + 104.0, pillY + 2.0, 28.0, pillH - 4.0);
    layout.regenRect = QRectF(pillX + 134.0, pillY + 2.0, 28.0, pillH - 4.0);
    layout.activeIdx = std::clamp(c->activeVariant, 0, static_cast<int>(c->variants.size()) - 1);
    layout.totalVariants = static_cast<int>(c->variants.size());
    layout.tooltipText = c->variants[layout.activeIdx].prompt;
    return layout;
}

void CanvasView::updateHoverState(QPointF canvasPt, QPointF widgetPt, Qt::KeyboardModifiers mods)
{
    Q_UNUSED(mods);
    m_hoveredSliceSegment.reset();
    m_hoveredChunkId = -1;
    m_hoveredHoleIndex = -1;

    if (!m_state) {
        updateCursorShape();
        return;
    }

    const qreal canvasTol = kHitTolScreenPx / std::max(0.05, m_zoom);

    if (m_activeLayer == ActiveLayer::Chunks) {
        if (!m_state->slicedPhase) {
            if (m_activeTool == EditorTool::SliceEraser || m_activeTool == EditorTool::SelectMove
                || m_activeTool == EditorTool::SliceH || m_activeTool == EditorTool::SliceV) {
                const auto hit = m_state->sliceGraph.hitTestSegment(canvasPt, canvasTol);
                if (hit.has_value()) {
                    if (m_activeTool == EditorTool::SliceEraser
                        || m_activeTool == EditorTool::SelectMove
                        || (m_activeTool == EditorTool::SliceH
                            && hit->orientation == CutOrientation::Horizontal)
                        || (m_activeTool == EditorTool::SliceV
                            && hit->orientation == CutOrientation::Vertical)) {
                        m_hoveredSliceSegment = hit;
                    }
                }
            }
        } else {
            const VariantPillLayout pill = computeVariantPillLayout();
            if (pill.visible && pill.pillRect.contains(widgetPt)) {
                if (!pill.tooltipText.isEmpty()) {
                    setToolTip(QStringLiteral("AI Variant %1/%2: %3")
                                   .arg(pill.activeIdx + 1)
                                   .arg(pill.totalVariants)
                                   .arg(pill.tooltipText));
                }
            } else {
                setToolTip(QString());
            }

            if (const Chunk* hit = hitTestChunk(canvasPt)) {
                m_hoveredChunkId = hit->id;
            } else if (m_activeTool == EditorTool::AiSlot) {
                const QPoint imgPt(static_cast<int>(std::floor(canvasPt.x())),
                                   static_cast<int>(std::floor(canvasPt.y())));
                for (int i = 0; i < m_cachedHoles.size(); ++i) {
                    if (m_cachedHoles[i].contains(imgPt)) {
                        m_hoveredHoleIndex = i;
                        break;
                    }
                }
            }
        }
    }

    updateCursorShape();
}

void CanvasView::updateCursorShape()
{
    if (m_dragMode == DragMode::Pan) {
        setCursor(Qt::ClosedHandCursor);
        return;
    }
    if (m_spacePressed) {
        setCursor(Qt::OpenHandCursor);
        return;
    }
    if (m_dragMode == DragMode::SliceLine) {
        setCursor(m_draggingSliceOri == CutOrientation::Horizontal ? Qt::SplitVCursor
                                                                   : Qt::SplitHCursor);
        return;
    }

    if (m_activeLayer == ActiveLayer::Chunks) {
        if (m_state && !m_state->slicedPhase && m_hoveredSliceSegment.has_value()
            && (m_activeTool == EditorTool::SelectMove
                || (m_activeTool == EditorTool::SliceH
                    && m_hoveredSliceSegment->orientation == CutOrientation::Horizontal)
                || (m_activeTool == EditorTool::SliceV
                    && m_hoveredSliceSegment->orientation == CutOrientation::Vertical))) {
            setCursor(m_hoveredSliceSegment->orientation == CutOrientation::Horizontal
                          ? Qt::SplitVCursor
                          : Qt::SplitHCursor);
            return;
        }
        switch (m_activeTool) {
        case EditorTool::SelectMove:
            setCursor(m_hoveredChunkId > 0 ? Qt::OpenHandCursor : Qt::ArrowCursor);
            return;
        case EditorTool::SliceH:
            setCursor(Qt::SplitVCursor);
            return;
        case EditorTool::SliceV:
            setCursor(Qt::SplitHCursor);
            return;
        case EditorTool::RippleH:
            setCursor(Qt::SizeVerCursor);
            return;
        case EditorTool::RippleV:
            setCursor(Qt::SizeHorCursor);
            return;
        case EditorTool::SliceEraser:
        case EditorTool::AiSlot:
            setCursor(Qt::CrossCursor);
            return;
        default:
            break;
        }
    } else {
        switch (m_activeTool) {
        case EditorTool::MarkupSelect:
            setCursor(Qt::ArrowCursor);
            return;
        case EditorTool::MarkupText:
            setCursor(Qt::IBeamCursor);
            return;
        default:
            setCursor(Qt::CrossCursor);
            return;
        }
    }

    setCursor(Qt::ArrowCursor);
}

bool CanvasView::executeAction(ActionId action)
{
    syncMotionIntensity();

    switch (action) {
    case ActionId::ToggleLayer:
        setActiveLayer(m_activeLayer == ActiveLayer::Chunks ? ActiveLayer::Markup
                                                            : ActiveLayer::Chunks);
        emit statusHint(m_activeLayer == ActiveLayer::Chunks ? QStringLiteral("Layer: Chunks")
                                                             : QStringLiteral("Layer: Markup"));
        return true;

    case ActionId::SliceH:
    case ActionId::SliceV: {
        const EditorTool targetTool =
            (action == ActionId::SliceH) ? EditorTool::SliceH : EditorTool::SliceV;
        const CutOrientation ori =
            (action == ActionId::SliceH) ? CutOrientation::Horizontal : CutOrientation::Vertical;
        setActiveTool(targetTool);
        if (m_state && !m_state->slicedPhase && m_pointerInsideWidget) {
            const QSize frame = sourceFrameSize();
            const QPoint imgPt(qRound(m_hoverCanvasPos.x()), qRound(m_hoverCanvasPos.y()));
            if (frame.isValid() && QRect(QPoint(0, 0), frame).contains(imgPt)) {
                dropSliceAtPoint(ori, imgPt, false);
            }
        }
        return true;
    }

    case ActionId::ToggleCutMode:
        setCutMode(m_cutMode == CutMode::Cull ? CutMode::StopAtPath : CutMode::Cull);
        return true;

    case ActionId::SliceEraser:
        setActiveTool(EditorTool::SliceEraser);
        return true;

    case ActionId::ApplyCuts: {
        if (!m_state || m_state->slicedPhase || !m_sourceImage || m_sourceImage->isNull()) {
            return false;
        }
        setActiveTool(EditorTool::SelectMove);
        const QVector<QRect> faces = m_state->sliceGraph.extractFaces();
        if (faces.isEmpty()) {
            emit statusHint(QStringLiteral("No valid closed faces to apply."));
            return false;
        }
        DocumentState before = *m_state;
        DocumentState after = *m_state;
        after.activeRevisionId.clear();
        after.slicedPhase = true;
        after.chunks.applyFromFaces(*m_sourceImage, faces);
        if (m_undoStack) {
            m_undoStack->push(new ApplySlicesCommand(*m_state,
                                                     std::move(before),
                                                     std::move(after),
                                                     {},
                                                     QStringLiteral("Apply Slices")));
        } else {
            *m_state = std::move(after);
        }
        selectChunks({});
        for (const Chunk& c : m_state->chunks.chunks()) {
            m_animator->triggerPopIn(c.id);
        }
        refreshHolesCache();
        emit documentMutated();
        emit statusHint(QStringLiteral("Applied %1 chunks.").arg(m_state->chunks.chunks().size()));
        update();
        return true;
    }

    case ActionId::SelectMove:
        setActiveTool(EditorTool::SelectMove);
        return true;

    case ActionId::RippleBand:
        setActiveTool(m_activeTool == EditorTool::RippleH ? EditorTool::RippleV
                                                          : EditorTool::RippleH);
        return true;

    case ActionId::AiFill: {
        setActiveTool(EditorTool::AiSlot);
        if (m_state && m_state->slicedPhase && m_selectedChunkIds.size() == 1) {
            if (const Chunk* c = m_state->chunks.find(m_selectedChunkIds.first());
                c && !c->staged) {
                emit aiPromptRequested(c->id, c->rect(), QRect());
                return true;
            }
        }
        emit statusHint(QStringLiteral("Click an empty hole or drag an AI Slot on the canvas."));
        return true;
    }

    case ActionId::MoveUp:
        return executeSlideOrSwap(Direction::Up, false);
    case ActionId::MoveDown:
        return executeSlideOrSwap(Direction::Down, false);
    case ActionId::MoveLeft:
        return executeSlideOrSwap(Direction::Left, false);
    case ActionId::MoveRight:
        return executeSlideOrSwap(Direction::Right, false);

    case ActionId::SwapUp:
        return executeSlideOrSwap(Direction::Up, true);
    case ActionId::SwapDown:
        return executeSlideOrSwap(Direction::Down, true);
    case ActionId::SwapLeft:
        return executeSlideOrSwap(Direction::Left, true);
    case ActionId::SwapRight:
        return executeSlideOrSwap(Direction::Right, true);

    case ActionId::NudgeUp:
        return executeNudge(Direction::Up, nudgeStepPx());
    case ActionId::NudgeDown:
        return executeNudge(Direction::Down, nudgeStepPx());
    case ActionId::NudgeLeft:
        return executeNudge(Direction::Left, nudgeStepPx());
    case ActionId::NudgeRight:
        return executeNudge(Direction::Right, nudgeStepPx());

    case ActionId::FineNudgeUp:
        return executeNudge(Direction::Up, 1);
    case ActionId::FineNudgeDown:
        return executeNudge(Direction::Down, 1);
    case ActionId::FineNudgeLeft:
        return executeNudge(Direction::Left, 1);
    case ActionId::FineNudgeRight:
        return executeNudge(Direction::Right, 1);

    case ActionId::ToggleGhost: {
        if (!m_state || !m_state->slicedPhase || m_activeLayer != ActiveLayer::Chunks
            || m_selectedChunkIds.isEmpty()) {
            return false;
        }
        const QVector<int> expanded =
            m_state->chunks.expandSelectionWithGroups(m_selectedChunkIds);
        bool allGhosted = true;
        bool anyActive = false;
        for (int id : expanded) {
            if (const Chunk* c = m_state->chunks.find(id); c && !c->staged) {
                anyActive = true;
                if (!c->ghosted) {
                    allGhosted = false;
                }
            }
        }
        if (!anyActive) {
            return false;
        }

        DocumentState before = *m_state;
        DocumentState after = *m_state;

        if (!allGhosted) {
            after.chunks.setGhosted(m_selectedChunkIds, true);
            commitChunkMutation(std::move(before), std::move(after), QStringLiteral("Enable Ghost Mode"));
            for (int id : expanded) {
                m_animator->triggerVariantSwap(id);
            }
            emit statusHint(QStringLiteral("Ghost mode enabled — chunk can overlap freely."));
            return true;
        }

        const MoveResult res = LayoutPhysics::unghost(
            m_state->chunks, m_selectedChunkIds, sourceFrameSize(), snapThresholdPx());
        if (res.outcome != MoveOutcome::Moved && res.outcome != MoveOutcome::SnappedToBorder) {
            for (int id : expanded) {
                m_animator->triggerBlockedRecoil(id, Direction::Left);
            }
            emit statusHint(res.statusHint);
            return true;
        }

        QMap<int, QPoint> prevPos;
        for (auto it = res.newPositions.constBegin(); it != res.newPositions.constEnd(); ++it) {
            if (const Chunk* c = m_state->chunks.find(it.key())) {
                prevPos.insert(it.key(), c->pos);
            }
        }
        after.chunks.setGhosted(m_selectedChunkIds, false);
        if (!after.chunks.applyPositions(res.newPositions) || after.chunks.hasNonGhostOverlap()) {
            for (int id : expanded) {
                m_animator->triggerBlockedRecoil(id, Direction::Left);
            }
            emit statusHint(QStringLiteral("Cannot solidify ghost chunk here — slot overlaps."));
            return true;
        }
        commitChunkMutation(
            std::move(before), std::move(after), QStringLiteral("Solidify Ghost Chunk"));
        for (auto it = res.newPositions.constBegin(); it != res.newPositions.constEnd(); ++it) {
            const QPoint fromP = prevPos.value(it.key(), it.value());
            if (fromP != it.value()) {
                m_animator->triggerMove(it.key(), QPointF(fromP), QPointF(it.value()));
            } else {
                m_animator->triggerPopIn(it.key());
            }
        }
        emit statusHint(QStringLiteral("Ghost solidified cleanly."));
        return true;
    }

    case ActionId::TogglePin: {
        if (!m_state || !m_state->slicedPhase || m_activeLayer != ActiveLayer::Chunks
            || m_selectedChunkIds.isEmpty()) {
            return false;
        }
        const QVector<int> expanded =
            m_state->chunks.expandSelectionWithGroups(m_selectedChunkIds);
        bool anyUnpinned = false;
        for (int id : expanded) {
            if (const Chunk* c = m_state->chunks.find(id); c && !c->staged && !c->pinned) {
                anyUnpinned = true;
                break;
            }
        }
        DocumentState before = *m_state;
        DocumentState after = *m_state;
        after.chunks.setPinned(m_selectedChunkIds, anyUnpinned);
        commitChunkMutation(std::move(before),
                            std::move(after),
                            anyUnpinned ? QStringLiteral("Pin Chunks")
                                        : QStringLiteral("Unpin Chunks"));
        for (int id : expanded) {
            m_animator->triggerPopIn(id);
        }
        emit statusHint(anyUnpinned ? QStringLiteral("Pinned chunk(s) in place.")
                                    : QStringLiteral("Unpinned chunk(s)."));
        return true;
    }

    case ActionId::StageChunk: {
        if (!m_state || !m_state->slicedPhase || m_activeLayer != ActiveLayer::Chunks
            || m_selectedChunkIds.isEmpty()) {
            return false;
        }
        DocumentState before = *m_state;
        DocumentState after = *m_state;
        after.chunks.setStaged(m_selectedChunkIds, true);
        if (after.chunks == before.chunks) {
            return false;
        }
        commitChunkMutation(std::move(before), std::move(after), QStringLiteral("Stage Chunks"));
        selectChunks({});
        emit statusHint(QStringLiteral("Moved chunk(s) to Staging Tray."));
        return true;
    }

    case ActionId::DuplicateChunk: {
        if (!m_state || !m_state->slicedPhase || m_activeLayer != ActiveLayer::Chunks
            || m_selectedChunkIds.isEmpty()) {
            return false;
        }
        DocumentState before = *m_state;
        DocumentState after = *m_state;
        const QVector<int> created = after.chunks.duplicateChunks(m_selectedChunkIds);
        if (created.isEmpty()) {
            return false;
        }
        commitChunkMutation(std::move(before), std::move(after), QStringLiteral("Duplicate Chunks"));
        selectChunks(created);
        for (int id : created) {
            m_animator->triggerPopIn(id);
        }
        emit statusHint(QStringLiteral("Duplicated %1 chunk(s).").arg(created.size()));
        return true;
    }

    case ActionId::DeleteChunk: {
        if (!m_state) {
            return false;
        }
        if (m_activeLayer == ActiveLayer::Markup) {
            if (!m_selectedMarkupId.has_value()) {
                return false;
            }
            DocumentState before = *m_state;
            DocumentState after = *m_state;
            if (!after.markup.removeItem(*m_selectedMarkupId)) {
                return false;
            }
            m_selectedMarkupId.reset();
            commitMarkupMutation(std::move(before), std::move(after), QStringLiteral("Delete Markup"));
            return true;
        }

        if (!m_state->slicedPhase || m_selectedChunkIds.isEmpty()) {
            return false;
        }
        DocumentState before = *m_state;
        DocumentState after = *m_state;
        if (!after.chunks.deleteChunks(m_selectedChunkIds)) {
            for (int id : m_selectedChunkIds) {
                m_animator->triggerBlockedRecoil(id, Direction::Up);
            }
            emit statusHint(QStringLiteral("Pinned chunks cannot be deleted — press P to unpin."));
            return true;
        }
        commitChunkMutation(std::move(before), std::move(after), QStringLiteral("Delete Chunks"));
        notifyExternalDocumentChange();
        emit statusHint(QStringLiteral("Deleted chunk(s) to hole."));
        return true;
    }

    case ActionId::EdgeAlignCycle: {
        if (!m_state || !m_state->slicedPhase || m_activeLayer != ActiveLayer::Chunks
            || m_selectedChunkIds.size() != 1) {
            return false;
        }
        const int id = m_selectedChunkIds.first();
        const Chunk* c = m_state->chunks.find(id);
        const QPoint oldPos = c ? c->pos : QPoint();
        const MoveResult res = LayoutPhysics::cycleEdgeAlign(m_state->chunks, id);
        if (res.outcome != MoveOutcome::Moved) {
            if (res.outcome == MoveOutcome::BlockedByPin
                || res.outcome == MoveOutcome::BlockedByCollision) {
                m_animator->triggerBlockedRecoil(id, Direction::Down);
            }
            emit statusHint(res.statusHint);
            return true;
        }
        commitDragPositions(res.newPositions, {{id, oldPos}}, QStringLiteral("Align Chunk"));
        return true;
    }

    case ActionId::WeldChunks: {
        if (!m_state || !m_state->slicedPhase || m_activeLayer != ActiveLayer::Chunks
            || m_selectedChunkIds.size() < 2) {
            emit statusHint(QStringLiteral("Select at least 2 flush chunks to weld."));
            return false;
        }
        DocumentState before = *m_state;
        DocumentState after = *m_state;
        const ChunkModel::WeldResult res = after.chunks.weldChunks(m_selectedChunkIds);
        if (!res.ok) {
            for (int id : m_selectedChunkIds) {
                m_animator->triggerBlockedRecoil(id, Direction::Right);
            }
            emit statusHint(res.reason);
            return true;
        }
        commitChunkMutation(std::move(before), std::move(after), QStringLiteral("Weld Chunks"));
        selectChunks({res.mergedId});
        m_animator->triggerPopIn(res.mergedId);
        emit statusHint(QStringLiteral("Welded chunks into single seamless piece."));
        return true;
    }

    case ActionId::ResetChunk: {
        if (!m_state || !m_state->slicedPhase || m_activeLayer != ActiveLayer::Chunks
            || m_selectedChunkIds.isEmpty()) {
            return false;
        }

        const QVector<int> expanded =
            m_state->chunks.expandSelectionWithGroups(m_selectedChunkIds);

        struct ResetMember {
            int id = 0;
            QPoint oldPos;
            bool oldGhosted = false;
            QPoint targetPos;
            QRect targetRect;
        };
        struct ResetUnit {
            int key = 0;
            QVector<int> allIds;
            QVector<ResetMember> members;
            bool needsGhost = false;
        };

        QVector<ResetUnit> units;
        QHash<int, int> unitIndexByKey;
        QSet<int> movableMemberIds;
        QString lastError;

        for (int id : expanded) {
            const Chunk* c = m_state->chunks.find(id);
            if (!c || c->staged) {
                continue;
            }
            const int key = (c->groupId > 0) ? c->groupId : -c->id;
            int uIdx = unitIndexByKey.value(key, -1);
            if (uIdx < 0) {
                uIdx = units.size();
                unitIndexByKey.insert(key, uIdx);
                units.push_back(ResetUnit{key, {}, {}, false});
            }
            units[uIdx].allIds.push_back(id);
            if (c->originalRect.isValid() && !c->originalRect.isEmpty()) {
                units[uIdx].members.push_back(
                    ResetMember{id,
                                c->pos,
                                c->ghosted,
                                c->originalRect.topLeft(),
                                QRect(c->originalRect.topLeft(), c->size)});
            }
        }

        QVector<ResetUnit> movableUnits;
        for (const ResetUnit& u : units) {
            bool anyPinned = false;
            for (int id : u.allIds) {
                if (const Chunk* c = m_state->chunks.find(id); c && c->pinned) {
                    anyPinned = true;
                    break;
                }
            }
            if (anyPinned) {
                for (int id : u.allIds) {
                    m_animator->triggerBlockedRecoil(id, Direction::Left);
                }
                lastError = QStringLiteral("Chunk is pinned — press P to unpin.");
                continue;
            }
            if (u.members.isEmpty()) {
                continue;
            }
            movableUnits.push_back(u);
            for (const ResetMember& m : u.members) {
                movableMemberIds.insert(m.id);
            }
        }

        if (movableUnits.isEmpty()) {
            if (!lastError.isEmpty()) {
                emit statusHint(lastError);
            }
            return true;
        }

        QVector<QRect> externalNonGhosted;
        for (const Chunk& c : m_state->chunks.chunks()) {
            if (c.staged || c.ghosted || movableMemberIds.contains(c.id)) {
                continue;
            }
            externalNonGhosted.push_back(c.rect());
        }

        QVector<QRect> placedSolidRects;
        DocumentState before = *m_state;
        DocumentState after = *m_state;
        QMap<int, QPoint> fromPositions;
        QMap<int, QPoint> toPositions;
        QVector<int> ghostChangedOnlyIds;
        bool anyChanged = false;
        bool anyNeedsGhost = false;

        for (ResetUnit& u : movableUnits) {
            bool overlap = false;
            for (int i = 0; i < u.members.size() && !overlap; ++i) {
                const QRect& r = u.members[i].targetRect;
                for (const QRect& ext : externalNonGhosted) {
                    if (ChunkModel::rectsOverlap(r, ext)) {
                        overlap = true;
                        break;
                    }
                }
                for (int j = i + 1; j < u.members.size() && !overlap; ++j) {
                    if (ChunkModel::rectsOverlap(r, u.members[j].targetRect)) {
                        overlap = true;
                    }
                }
                for (const QRect& placed : placedSolidRects) {
                    if (ChunkModel::rectsOverlap(r, placed)) {
                        overlap = true;
                        break;
                    }
                }
            }
            u.needsGhost = overlap;
            if (!overlap) {
                for (const ResetMember& m : u.members) {
                    placedSolidRects.push_back(m.targetRect);
                }
            }

            anyNeedsGhost = anyNeedsGhost || u.needsGhost;
            after.chunks.setGhosted(u.allIds, u.needsGhost);

            for (const ResetMember& m : u.members) {
                if (m.oldPos != m.targetPos) {
                    fromPositions.insert(m.id, m.oldPos);
                    toPositions.insert(m.id, m.targetPos);
                    anyChanged = true;
                } else if (m.oldGhosted != u.needsGhost) {
                    ghostChangedOnlyIds.push_back(m.id);
                    anyChanged = true;
                }
            }
        }

        if (!anyChanged) {
            return true;
        }
        if (!toPositions.isEmpty() && !after.chunks.applyPositions(toPositions)) {
            return false;
        }
        if (after.chunks.hasNonGhostOverlap()) {
            return false;
        }

        commitChunkMutation(
            std::move(before), std::move(after), QStringLiteral("Reset Chunk Position"));
        for (auto it = toPositions.constBegin(); it != toPositions.constEnd(); ++it) {
            m_animator->triggerMove(
                it.key(), QPointF(fromPositions.value(it.key())), QPointF(it.value()));
        }
        for (int id : ghostChangedOnlyIds) {
            m_animator->triggerPopIn(id);
        }
        emit statusHint(anyNeedsGhost ? QStringLiteral("Reset to original slot (Ghost mode).")
                                      : QStringLiteral("Reset chunk(s) to original coordinates."));
        return true;
    }

    case ActionId::ToggleDiffOutlines:
        setShowDiffOutlines(!m_showDiffOutlines);
        emit statusHint(m_showDiffOutlines ? QStringLiteral("Original position outlines shown.")
                                           : QStringLiteral("Original position outlines hidden."));
        return true;

    case ActionId::OpacityDown:
    case ActionId::OpacityUp: {
        if (!m_state || !m_state->slicedPhase || m_activeLayer != ActiveLayer::Chunks
            || m_selectedChunkIds.isEmpty()) {
            return false;
        }
        const qreal delta = (action == ActionId::OpacityUp) ? 0.1 : -0.1;
        DocumentState before = *m_state;
        DocumentState after = *m_state;
        const QVector<int> expanded =
            after.chunks.expandSelectionWithGroups(m_selectedChunkIds);
        bool changed = false;
        for (int id : expanded) {
            if (const Chunk* c = after.chunks.find(id); c && !c->staged) {
                const qreal nextOp = std::clamp(c->opacity + delta, 0.1, 1.0);
                if (!qFuzzyCompare(nextOp, c->opacity)) {
                    after.chunks.setOpacity({id}, nextOp);
                    changed = true;
                }
            }
        }
        if (!changed) {
            return true;
        }
        commitChunkMutation(
            std::move(before), std::move(after), QStringLiteral("Adjust Chunk Opacity"));
        return true;
    }

    case ActionId::GroupChunks: {
        if (!m_state || !m_state->slicedPhase || m_activeLayer != ActiveLayer::Chunks
            || m_selectedChunkIds.isEmpty()) {
            return false;
        }
        const QVector<int> expanded =
            m_state->chunks.expandSelectionWithGroups(m_selectedChunkIds);
        int commonGroup = -1;
        bool sameGroup = true;
        int activeCount = 0;
        for (int id : expanded) {
            if (const Chunk* c = m_state->chunks.find(id); c && !c->staged) {
                ++activeCount;
                if (commonGroup < 0) {
                    commonGroup = c->groupId;
                } else if (c->groupId != commonGroup) {
                    sameGroup = false;
                }
            }
        }
        if (activeCount < 2) {
            emit statusHint(QStringLiteral("Select at least 2 chunks to group."));
            return true;
        }

        DocumentState before = *m_state;
        DocumentState after = *m_state;
        const bool ungrouping = (sameGroup && commonGroup > 0);
        if (ungrouping) {
            after.chunks.ungroupChunks(expanded);
        } else {
            after.chunks.groupChunks(expanded);
        }
        commitChunkMutation(std::move(before),
                            std::move(after),
                            ungrouping ? QStringLiteral("Ungroup Chunks")
                                       : QStringLiteral("Group Chunks"));
        emit statusHint(ungrouping ? QStringLiteral("Ungrouped chunks.")
                                   : QStringLiteral("Grouped chunks as rigid unit."));
        return true;
    }

    case ActionId::PrevVariant:
    case ActionId::NextVariant: {
        if (!m_state || !m_state->slicedPhase || m_activeLayer != ActiveLayer::Chunks
            || m_selectedChunkIds.size() != 1) {
            return false;
        }
        const int id = m_selectedChunkIds.first();
        const Chunk* c = m_state->chunks.find(id);
        if (!c || c->staged || c->variants.size() < 2) {
            return false;
        }
        const int delta = (action == ActionId::NextVariant) ? 1 : -1;
        DocumentState before = *m_state;
        DocumentState after = *m_state;
        if (!after.chunks.cycleChunkVariant(id, delta)) {
            return false;
        }
        commitChunkMutation(std::move(before), std::move(after), QStringLiteral("Switch AI Variant"));
        m_animator->triggerVariantSwap(id);
        if (const Chunk* updated = m_state->chunks.find(id)) {
            emit statusHint(QStringLiteral("AI Variant %1 / %2")
                                .arg(updated->activeVariant + 1)
                                .arg(updated->variants.size()));
        }
        return true;
    }

    case ActionId::MarkupSelect:
        setActiveTool(EditorTool::MarkupSelect);
        return true;
    case ActionId::MarkupPencil:
        setActiveTool(EditorTool::MarkupPencil);
        return true;
    case ActionId::MarkupArrow:
        setActiveTool(EditorTool::MarkupArrow);
        return true;
    case ActionId::MarkupRect:
        setActiveTool(EditorTool::MarkupRect);
        return true;
    case ActionId::MarkupEllipse:
        setActiveTool(EditorTool::MarkupEllipse);
        return true;
    case ActionId::MarkupLine:
        setActiveTool(EditorTool::MarkupLine);
        return true;
    case ActionId::MarkupText:
        setActiveTool(EditorTool::MarkupText);
        return true;
    case ActionId::MarkupBadge:
        setActiveTool(EditorTool::MarkupBadge);
        return true;
    case ActionId::MarkupEraser:
        setActiveTool(EditorTool::MarkupEraser);
        return true;

    case ActionId::Undo:
        if (m_undoStack && m_undoStack->canUndo()) {
            cancelInlineTextEdit();
            m_replayingUndoRedo = true;
            m_undoStack->undo();
            notifyExternalDocumentChange();
            emit documentMutated();
            m_replayingUndoRedo = false;
            return true;
        }
        return false;

    case ActionId::Redo:
        if (m_undoStack && m_undoStack->canRedo()) {
            cancelInlineTextEdit();
            m_replayingUndoRedo = true;
            m_undoStack->redo();
            notifyExternalDocumentChange();
            emit documentMutated();
            m_replayingUndoRedo = false;
            return true;
        }
        return false;

    case ActionId::ZoomIn:
        zoomIn();
        return true;
    case ActionId::ZoomOut:
        zoomOut();
        return true;
    case ActionId::ZoomFit:
        zoomFit();
        return true;
    case ActionId::Zoom100:
        zoom100();
        return true;

    case ActionId::AiAutoSlice:
    case ActionId::SaveSession:
    case ActionId::SaveRevision:
    case ActionId::PrevRevision:
    case ActionId::NextRevision:
    case ActionId::CopyImage:
    case ActionId::QuickExport:
    case ActionId::ExportAs:
    case ActionId::OpenSettings:
        return false;
    }

    return false;
}

bool CanvasView::executeSlideOrSwap(Direction dir, bool isSwap)
{
    if (!m_state || !m_state->slicedPhase || m_activeLayer != ActiveLayer::Chunks
        || m_selectedChunkIds.isEmpty()) {
        return false;
    }

    QMap<int, QPoint> prevVisual;
    for (const Chunk& c : m_state->chunks.chunks()) {
        prevVisual.insert(c.id,
                          c.pos + m_animator->transformFor(c.id).offset.toPoint());
    }

    if (isSwap) {
        if (m_selectedChunkIds.size() != 1) {
            emit statusHint(QStringLiteral("Select a single chunk to swap."));
            return true;
        }
        const int id = m_selectedChunkIds.first();
        const MoveResult res = LayoutPhysics::swapAdjacent(m_state->chunks, id, dir);
        if (res.outcome != MoveOutcome::Moved) {
            if (res.outcome == MoveOutcome::BlockedByPin
                || res.outcome == MoveOutcome::BlockedByCollision) {
                m_animator->triggerBlockedRecoil(id, dir);
            }
            emit statusHint(res.statusHint);
            return true;
        }
        commitDragPositions(res.newPositions, prevVisual, QStringLiteral("Swap Chunks"));
        return true;
    }

    const MoveResult res = LayoutPhysics::slideOrLeap(
        m_state->chunks, m_selectedChunkIds, dir, sourceFrameSize(), openCanvasStridePx());
    if (res.outcome != MoveOutcome::Moved && res.outcome != MoveOutcome::SnappedToBorder) {
        if (res.outcome == MoveOutcome::BlockedByPin
            || res.outcome == MoveOutcome::BlockedByCollision) {
            for (int id : m_selectedChunkIds) {
                m_animator->triggerBlockedRecoil(id, dir);
            }
        }
        emit statusHint(res.statusHint);
        return true;
    }

    commitDragPositions(res.newPositions, prevVisual, QStringLiteral("Move Chunks"));
    return true;
}

bool CanvasView::executeNudge(Direction dir, int stepPx)
{
    if (!m_state) {
        return false;
    }

    if (m_activeLayer == ActiveLayer::Markup) {
        if (!m_selectedMarkupId.has_value()) {
            return false;
        }
        QPointF delta;
        switch (dir) {
        case Direction::Left:
            delta = QPointF(-stepPx, 0);
            break;
        case Direction::Right:
            delta = QPointF(stepPx, 0);
            break;
        case Direction::Up:
            delta = QPointF(0, -stepPx);
            break;
        case Direction::Down:
            delta = QPointF(0, stepPx);
            break;
        }
        DocumentState before = *m_state;
        DocumentState after = *m_state;
        after.markup.translateItem(*m_selectedMarkupId, delta);
        commitMarkupMutation(std::move(before), std::move(after), QStringLiteral("Nudge Markup"));
        return true;
    }

    if (!m_state->slicedPhase || m_selectedChunkIds.isEmpty()) {
        return false;
    }

    QMap<int, QPoint> prevVisual;
    for (int id : m_state->chunks.expandSelectionWithGroups(m_selectedChunkIds)) {
        if (const Chunk* c = m_state->chunks.find(id)) {
            prevVisual.insert(id, c->pos);
        }
    }

    const MoveResult res =
        LayoutPhysics::fineNudge(m_state->chunks, m_selectedChunkIds, dir, stepPx);
    if (res.outcome != MoveOutcome::Moved) {
        if (res.outcome == MoveOutcome::BlockedByPin
            || res.outcome == MoveOutcome::BlockedByCollision) {
            for (int id : m_selectedChunkIds) {
                m_animator->triggerBlockedRecoil(id, dir);
            }
        }
        emit statusHint(res.statusHint);
        return true;
    }
    commitDragPositions(res.newPositions, prevVisual, QStringLiteral("Nudge Chunks"));
    return true;
}

bool CanvasView::dropSliceAtPoint(CutOrientation ori, QPoint imgPt, bool snapToGrid)
{
    if (!m_state || m_state->slicedPhase) {
        return false;
    }

    const QSize frame = sourceFrameSize();
    if (!frame.isValid() || frame.isEmpty() || !QRect(QPoint(0, 0), frame).contains(imgPt)) {
        return false;
    }

    QPoint pt = snapToGrid ? snapPointToGrid(imgPt, kSliceSnapGridPx) : imgPt;
    pt.setX(std::clamp(pt.x(), 1, std::max(1, frame.width() - 1)));
    pt.setY(std::clamp(pt.y(), 1, std::max(1, frame.height() - 1)));

    DocumentState before = *m_state;
    DocumentState after = *m_state;
    if (after.sliceGraph.imageSize() != frame) {
        after.sliceGraph = SliceGraph(frame);
    }
    if (!after.sliceGraph.addCut(ori, pt, m_cutMode)) {
        return false;
    }

    commitSliceMutation(std::move(before), std::move(after), QStringLiteral("Add Slice Cut"));
    const int danglingCount = m_state->sliceGraph.danglingSegments().size();
    if (danglingCount > 0) {
        emit statusHint(
            QStringLiteral("Cut added (%1 dangling stub%2 shown in amber — extend or erase before Apply).")
                .arg(danglingCount)
                .arg(danglingCount == 1 ? QString() : QStringLiteral("s")));
    }
    return true;
}

void CanvasView::commitSliceMutation(DocumentState before, DocumentState after, const QString& label)
{
    if (!m_state) {
        return;
    }
    after.activeRevisionId.clear();
    if (m_undoStack) {
        m_undoStack->push(new EditSliceGraphCommand(
            *m_state, std::move(before), std::move(after), {}, label));
    } else {
        *m_state = std::move(after);
    }
    emit documentMutated();
    update();
}

void CanvasView::commitChunkMutation(DocumentState before, DocumentState after, const QString& label)
{
    if (!m_state) {
        return;
    }
    after.activeRevisionId.clear();
    if (m_undoStack) {
        m_undoStack->push(new MutateChunksCommand(
            *m_state, std::move(before), std::move(after), {}, label));
    } else {
        *m_state = std::move(after);
    }
    refreshHolesCache();
    emit documentMutated();
    update();
}

void CanvasView::commitMarkupMutation(DocumentState before, DocumentState after, const QString& label)
{
    if (!m_state) {
        return;
    }
    after.activeRevisionId.clear();
    if (m_undoStack) {
        m_undoStack->push(new MutateMarkupCommand(
            *m_state, std::move(before), std::move(after), {}, label));
    } else {
        *m_state = std::move(after);
    }
    emit documentMutated();
    update();
}

void CanvasView::commitDragPositions(const QMap<int, QPoint>& newPositions,
                                     const QMap<int, QPoint>& animFromPositions,
                                     const QString& label)
{
    if (!m_state || newPositions.isEmpty()) {
        return;
    }

    DocumentState before = *m_state;
    DocumentState after = *m_state;
    after.activeRevisionId.clear();
    if (!after.chunks.applyPositions(newPositions)) {
        return;
    }

    if (m_undoStack) {
        m_undoStack->push(new MoveChunksCommand(
            *m_state, std::move(before), std::move(after), {}, label));
    } else {
        *m_state = std::move(after);
    }

    for (auto it = newPositions.constBegin(); it != newPositions.constEnd(); ++it) {
        const QPoint fromPos = animFromPositions.value(it.key(), it.value());
        m_animator->triggerMove(it.key(), QPointF(fromPos), QPointF(it.value()));
    }
    refreshHolesCache();
    emit documentMutated();
    update();
}

void CanvasView::beginInlineTextEdit(QPointF canvasPos, std::optional<int> existingItemId)
{
    cancelInlineTextEdit();

    QString initialText;
    QPointF anchorCanvas = canvasPos;
    if (existingItemId.has_value() && m_state) {
        if (const MarkupItem* item = m_state->markup.find(*existingItemId)) {
            initialText = item->text;
            if (!item->points.isEmpty()) {
                anchorCanvas = item->points.first();
            }
        }
    }

    m_textEditCanvasPos = anchorCanvas;
    m_editingMarkupId = existingItemId;
    m_closingTextEdit = false;

    m_textEdit = new QLineEdit(this);
    m_textEdit->setText(initialText);
    m_textEdit->setPlaceholderText(QStringLiteral("Annotation text…"));
    m_textEdit->installEventFilter(this);

    const ThemePalette pal = currentPalette();
    m_textEdit->setStyleSheet(
        QStringLiteral("QLineEdit {"
                       " background-color: %1;"
                       " color: %2;"
                       " border: 1.5px solid %3;"
                       " border-radius: 6px;"
                       " padding: 4px 8px;"
                       " font-size: 14px;"
                       "}")
            .arg(pal.surfaceElevated.name(),
                 m_markupColor.isValid() ? m_markupColor.name() : pal.foreground.name(),
                 pal.accent.name()));

    const QPointF wPos = canvasToWidget(anchorCanvas);
    const int boxW = 220;
    const int boxH = 32;
    const int x = std::clamp(qRound(wPos.x()), 8, std::max(8, width() - boxW - 8));
    const int y = std::clamp(qRound(wPos.y()), 8, std::max(8, height() - boxH - 8));
    m_textEdit->setGeometry(x, y, boxW, boxH);
    m_textEdit->show();
    m_textEdit->setFocus();
    m_textEdit->selectAll();

    connect(m_textEdit, &QLineEdit::editingFinished, this, &CanvasView::commitInlineTextEdit);
}

void CanvasView::commitInlineTextEdit()
{
    if (m_closingTextEdit || !m_textEdit) {
        return;
    }
    m_closingTextEdit = true;

    const QString text = m_textEdit->text().trimmed();
    QLineEdit* ed = m_textEdit.data();
    m_textEdit.clear();
    ed->disconnect(this);
    ed->hide();
    ed->deleteLater();

    if (m_state && !text.isEmpty()) {
        DocumentState before = *m_state;
        DocumentState after = *m_state;
        if (m_editingMarkupId.has_value()) {
            if (MarkupItem* existing = after.markup.find(*m_editingMarkupId)) {
                existing->text = text;
                existing->color = m_markupColor;
            }
        } else {
            MarkupItem item;
            item.kind = MarkupKind::Text;
            item.points = {m_textEditCanvasPos};
            item.color = m_markupColor;
            item.strokeWidth = m_markupStrokeWidth;
            item.text = text;
            item.textPillBackdrop = true;
            item.fontSize = 15.0;
            m_selectedMarkupId = after.markup.addItem(std::move(item));
        }

        commitMarkupMutation(
            std::move(before), std::move(after), QStringLiteral("Add Text Annotation"));
    }

    m_editingMarkupId.reset();
    m_closingTextEdit = false;
    setFocus();
    update();
}

void CanvasView::cancelInlineTextEdit()
{
    if (!m_textEdit) {
        return;
    }
    m_closingTextEdit = true;
    QLineEdit* ed = m_textEdit.data();
    m_textEdit.clear();
    ed->disconnect(this);
    ed->hide();
    ed->deleteLater();
    m_editingMarkupId.reset();
    m_closingTextEdit = false;
}

void CanvasView::mousePressEvent(QMouseEvent* event)
{
    setFocus();
    const QPointF widgetPt = event->position();
    const QPointF canvasPt = widgetToCanvas(widgetPt);
    m_pointerInsideWidget = true;
    m_hoverWidgetPos = widgetPt;
    m_hoverCanvasPos = canvasPt;

    if (m_textEdit) {
        commitInlineTextEdit();
    }

    if (event->button() == Qt::MiddleButton
        || (event->button() == Qt::LeftButton && m_spacePressed)) {
        m_dragMode = DragMode::Pan;
        m_dragStartWidget = widgetPt;
        m_dragLastWidget = widgetPt;
        updateCursorShape();
        event->accept();
        return;
    }

    if (event->button() != Qt::LeftButton || !m_state) {
        QWidget::mousePressEvent(event);
        return;
    }

    m_dragStartWidget = widgetPt;
    m_dragLastWidget = widgetPt;
    m_dragStartCanvas = canvasPt;
    m_dragCurrentCanvas = canvasPt;

    // Strictly isolate Markup layer edits from Chunks layer.
    if (m_activeLayer == ActiveLayer::Markup) {
        switch (m_activeTool) {
        case EditorTool::MarkupSelect: {
            const qreal tol = kHitTolScreenPx / std::max(0.05, m_zoom);
            const auto hit = m_state->markup.hitTest(canvasPt, tol);
            m_selectedMarkupId = hit;
            if (hit.has_value()) {
                m_dragMode = DragMode::MarkupMove;
                m_dragBeforeState = *m_state;
                m_previewMarkupModel = m_state->markup;
                m_hasPreviewMarkup = true;
            }
            update();
            return;
        }
        case EditorTool::MarkupPencil:
            m_dragMode = DragMode::MarkupDraw;
            m_draftMarkupItem = MarkupItem{};
            m_draftMarkupItem.kind = MarkupKind::Pencil;
            m_draftMarkupItem.points = {canvasPt};
            m_draftMarkupItem.color = m_markupColor;
            m_draftMarkupItem.strokeWidth = m_markupStrokeWidth;
            m_hasDraftMarkup = true;
            update();
            return;
        case EditorTool::MarkupArrow:
        case EditorTool::MarkupLine:
            m_dragMode = DragMode::MarkupDraw;
            m_draftMarkupItem = MarkupItem{};
            m_draftMarkupItem.kind =
                (m_activeTool == EditorTool::MarkupArrow) ? MarkupKind::Arrow : MarkupKind::Line;
            m_draftMarkupItem.points = {canvasPt, canvasPt};
            m_draftMarkupItem.color = m_markupColor;
            m_draftMarkupItem.strokeWidth = m_markupStrokeWidth;
            m_hasDraftMarkup = true;
            update();
            return;
        case EditorTool::MarkupRect:
        case EditorTool::MarkupEllipse:
            m_dragMode = DragMode::MarkupDraw;
            m_draftMarkupItem = MarkupItem{};
            m_draftMarkupItem.kind =
                (m_activeTool == EditorTool::MarkupRect) ? MarkupKind::Rect : MarkupKind::Ellipse;
            m_draftMarkupItem.rect = QRectF(canvasPt, canvasPt);
            m_draftMarkupItem.color = m_markupColor;
            m_draftMarkupItem.strokeWidth = m_markupStrokeWidth;
            m_draftMarkupItem.filled = m_markupFilled;
            m_hasDraftMarkup = true;
            update();
            return;
        case EditorTool::MarkupText: {
            const qreal tol = kHitTolScreenPx / std::max(0.05, m_zoom);
            const auto hit = m_state->markup.hitTest(canvasPt, tol);
            std::optional<int> textId;
            if (hit.has_value()) {
                if (const MarkupItem* m = m_state->markup.find(*hit);
                    m && m->kind == MarkupKind::Text) {
                    textId = *hit;
                }
            }
            beginInlineTextEdit(canvasPt, textId);
            return;
        }
        case EditorTool::MarkupBadge: {
            DocumentState before = *m_state;
            DocumentState after = *m_state;
            MarkupItem badge;
            badge.kind = MarkupKind::CalloutBadge;
            badge.points = {canvasPt};
            badge.color = m_markupColor;
            badge.strokeWidth = m_markupStrokeWidth;
            badge.fontSize = 15.0;
            m_selectedMarkupId = after.markup.addItem(std::move(badge));
            commitMarkupMutation(
                std::move(before), std::move(after), QStringLiteral("Add Callout Badge"));
            return;
        }
        case EditorTool::MarkupEraser: {
            m_dragMode = DragMode::MarkupErase;
            m_dragBeforeState = *m_state;
            m_previewMarkupModel = m_state->markup;
            m_hasPreviewMarkup = true;
            m_markupEraseChanged = false;
            const qreal tol = kHitTolScreenPx / std::max(0.05, m_zoom);
            if (const auto hit = m_previewMarkupModel.hitTest(canvasPt, tol)) {
                m_markupEraseChanged = m_previewMarkupModel.removeItem(*hit);
                if (m_selectedMarkupId == hit) {
                    m_selectedMarkupId.reset();
                }
            }
            update();
            return;
        }
        default:
            return;
        }
    }

    // Chunks Layer — Phase 1: Slice Planning
    if (!m_state->slicedPhase) {
        const qreal canvasTol = kHitTolScreenPx / std::max(0.05, m_zoom);
        const auto hitSeg = m_state->sliceGraph.hitTestSegment(canvasPt, canvasTol);

        if (m_activeTool == EditorTool::SliceEraser) {
            if (hitSeg.has_value()) {
                DocumentState before = *m_state;
                DocumentState after = *m_state;
                const bool fullLine = event->modifiers().testFlag(Qt::ShiftModifier);
                const bool ok = fullLine ? after.sliceGraph.removeFullLine(hitSeg->id)
                                         : after.sliceGraph.removeAtomicSegment(hitSeg->id);
                if (ok) {
                    if (!fullLine) {
                        m_lastErasedBeforeState = before;
                        m_lastErasedAfterGraph = after.sliceGraph;
                        m_lastErasedSegment = *hitSeg;
                        m_lastErasedWidgetPos = widgetPt;
                        m_lastErasedTimer.restart();
                        m_lastErasedPushedToUndo = (m_undoStack != nullptr);
                    } else {
                        m_lastErasedSegment.reset();
                    }
                    commitSliceMutation(std::move(before),
                                        std::move(after),
                                        fullLine ? QStringLiteral("Remove Cut Line")
                                                 : QStringLiteral("Remove Cut Segment"));
                }
            }
            return;
        }

        const bool canDragSegment = hitSeg.has_value()
            && (m_activeTool == EditorTool::SelectMove
                || (m_activeTool == EditorTool::SliceH
                    && hitSeg->orientation == CutOrientation::Horizontal)
                || (m_activeTool == EditorTool::SliceV
                    && hitSeg->orientation == CutOrientation::Vertical));
        if (canDragSegment) {
            m_dragMode = DragMode::SliceLine;
            m_draggingSliceSegId = hitSeg->id;
            m_draggingSliceOrigCoord = hitSeg->coord;
            m_draggingSliceOri = hitSeg->orientation;
            m_dragBeforeState = *m_state;
            m_previewSliceGraph = m_state->sliceGraph;
            m_hasSlicePreview = true;
            updateCursorShape();
            update();
            return;
        }

        if (m_activeTool == EditorTool::SliceH || m_activeTool == EditorTool::SliceV) {
            const CutOrientation ori = (m_activeTool == EditorTool::SliceH)
                ? CutOrientation::Horizontal
                : CutOrientation::Vertical;
            const QPoint imgPt(qRound(canvasPt.x()), qRound(canvasPt.y()));
            dropSliceAtPoint(ori, imgPt, event->modifiers().testFlag(Qt::ShiftModifier));
        }
        return;
    }

    // Chunks Layer — Phase 2: Check floating variant pill first!
    const VariantPillLayout pill = computeVariantPillLayout();
    if (pill.visible && pill.pillRect.contains(widgetPt)) {
        if (pill.prevRect.contains(widgetPt)) {
            executeAction(ActionId::PrevVariant);
            return;
        }
        if (pill.nextRect.contains(widgetPt)) {
            executeAction(ActionId::NextVariant);
            return;
        }
        if (pill.regenRect.contains(widgetPt)) {
            if (const Chunk* c = m_state->chunks.find(pill.chunkId)) {
                emit aiPromptRequested(c->id, c->rect(), QRect());
            }
            return;
        }
        return;
    }

    // Phase 2 Re-Split tool
    if (m_activeTool == EditorTool::SliceH || m_activeTool == EditorTool::SliceV) {
        if (const Chunk* hit = hitTestChunk(canvasPt)) {
            const CutOrientation ori = (m_activeTool == EditorTool::SliceH)
                ? CutOrientation::Horizontal
                : CutOrientation::Vertical;
            QPoint localPt(qRound(canvasPt.x()) - hit->pos.x(),
                           qRound(canvasPt.y()) - hit->pos.y());
            if (event->modifiers().testFlag(Qt::ShiftModifier)) {
                localPt = snapPointToGrid(localPt, kSliceSnapGridPx);
            }
            const int localCoord = (ori == CutOrientation::Horizontal) ? localPt.y() : localPt.x();

            DocumentState before = *m_state;
            DocumentState after = *m_state;
            if (const auto halves = after.chunks.reSplitChunk(hit->id, ori, localCoord)) {
                commitChunkMutation(
                    std::move(before), std::move(after), QStringLiteral("Re-Split Chunk"));
                selectChunks({halves->first, halves->second});
                m_animator->triggerPopIn(halves->first);
                m_animator->triggerPopIn(halves->second);
                emit statusHint(QStringLiteral("Re-split chunk cleanly into two flush halves."));
            }
        }
        return;
    }

    // Phase 2 Ripple Band tool
    if (m_activeTool == EditorTool::RippleH || m_activeTool == EditorTool::RippleV) {
        m_dragMode = DragMode::RippleDrag;
        m_dragBeforeState = *m_state;
        m_dragPreviewPositions.clear();
        m_rippleAnchorCoord = (m_activeTool == EditorTool::RippleH)
            ? qRound(canvasPt.y())
            : qRound(canvasPt.x());
        update();
        return;
    }

    // Phase 2 AI Slot tool
    if (m_activeTool == EditorTool::AiSlot) {
        m_dragMode = DragMode::AiSlotDrag;
        const QPoint startImg(static_cast<int>(std::floor(canvasPt.x())),
                              static_cast<int>(std::floor(canvasPt.y())));
        m_aiSlotPreviewRect =
            clampAiSlotRect(m_state->chunks, startImg, startImg, &m_aiSlotPreviewTargetChunkId);
        update();
        return;
    }

    // Phase 2 Select/Move tool
    if (m_activeTool == EditorTool::SelectMove) {
        if (const Chunk* hit = hitTestChunk(canvasPt)) {
            const bool shift = event->modifiers().testFlag(Qt::ShiftModifier);
            const QVector<int> hitUnit =
                m_state->chunks.expandSelectionWithGroups({hit->id});
            if (shift) {
                QVector<int> nextSel = m_selectedChunkIds;
                const bool allPresent = std::all_of(hitUnit.cbegin(),
                                                    hitUnit.cend(),
                                                    [&nextSel](int id) { return nextSel.contains(id); });
                if (allPresent) {
                    for (int id : hitUnit) {
                        nextSel.removeAll(id);
                    }
                } else {
                    for (int id : hitUnit) {
                        if (!nextSel.contains(id)) {
                            nextSel.push_back(id);
                        }
                    }
                }
                selectChunks(nextSel);
            } else if (!m_selectedChunkIds.contains(hit->id)) {
                selectChunks(hitUnit);
            }

            if (m_selectedChunkIds.isEmpty()) {
                return;
            }

            m_dragMode = DragMode::ChunkDrag;
            m_dragBeforeState = *m_state;
            m_dragPreviewPositions.clear();
            m_dragSnapped = false;
            m_activeSnapGuides.clear();
            m_pinnedDragRecoiled = false;

            int minX = std::numeric_limits<int>::max();
            int minY = std::numeric_limits<int>::max();
            for (int id : m_selectedChunkIds) {
                if (const Chunk* c = m_state->chunks.find(id); c && !c->staged) {
                    minX = std::min(minX, c->pos.x());
                    minY = std::min(minY, c->pos.y());
                    m_dragPreviewPositions.insert(id, c->pos);
                }
            }
            m_dragSelectionStartTopLeft =
                (minX != std::numeric_limits<int>::max()) ? QPoint(minX, minY) : QPoint();
            setCursor(Qt::ClosedHandCursor);
            update();
            return;
        }

        if (!event->modifiers().testFlag(Qt::ShiftModifier)) {
            selectChunks({});
        }
        m_dragMode = DragMode::MarqueeSelect;
        update();
    }
}

void CanvasView::mouseMoveEvent(QMouseEvent* event)
{
    const QPointF widgetPt = event->position();
    const QPointF canvasPt = widgetToCanvas(widgetPt);
    m_pointerInsideWidget = true;
    m_hoverWidgetPos = widgetPt;
    m_hoverCanvasPos = canvasPt;

    if (m_dragMode == DragMode::Pan) {
        m_pan += (widgetPt - m_dragLastWidget);
        m_dragLastWidget = widgetPt;
        m_hasUserCamera = true;
        clampPanBounds();
        update();
        return;
    }

    if (m_dragMode == DragMode::None) {
        updateHoverState(canvasPt, widgetPt, event->modifiers());
        update();
        return;
    }

    m_dragLastWidget = widgetPt;
    m_dragCurrentCanvas = canvasPt;

    if (m_dragMode == DragMode::SliceLine) {
        int newCoord = (m_draggingSliceOri == CutOrientation::Horizontal)
            ? qRound(canvasPt.y())
            : qRound(canvasPt.x());
        if (event->modifiers().testFlag(Qt::ShiftModifier)) {
            newCoord = qRound(static_cast<qreal>(newCoord) / kSliceSnapGridPx) * kSliceSnapGridPx;
        }
        const QSize frame = m_dragBeforeState.sliceGraph.imageSize();
        const int maxCoord = (m_draggingSliceOri == CutOrientation::Horizontal) ? frame.height()
                                                                                : frame.width();
        const int clampedCoord =
            (maxCoord >= 2) ? std::clamp(newCoord, 1, maxCoord - 1) : newCoord;
        if (clampedCoord == m_draggingSliceOrigCoord) {
            m_previewSliceGraph = m_dragBeforeState.sliceGraph;
        } else {
            SliceGraph trial = m_dragBeforeState.sliceGraph;
            if (trial.moveLine(m_draggingSliceSegId, clampedCoord)) {
                m_previewSliceGraph = std::move(trial);
            }
        }
        update();
        return;
    }

    if (m_dragMode == DragMode::ChunkDrag) {
        bool anyPinned = false;
        for (int id : m_selectedChunkIds) {
            if (const Chunk* c = m_dragBeforeState.chunks.find(id); c && c->pinned) {
                anyPinned = true;
                break;
            }
        }
        const QPointF deltaF = canvasPt - m_dragStartCanvas;
        if (anyPinned) {
            if (!m_pinnedDragRecoiled && std::hypot(deltaF.x(), deltaF.y()) > 4.0) {
                m_pinnedDragRecoiled = true;
                const Direction dir = (std::abs(deltaF.x()) >= std::abs(deltaF.y()))
                    ? (deltaF.x() >= 0.0 ? Direction::Right : Direction::Left)
                    : (deltaF.y() >= 0.0 ? Direction::Down : Direction::Up);
                for (int id : m_selectedChunkIds) {
                    m_animator->triggerBlockedRecoil(id, dir);
                }
                emit statusHint(QStringLiteral("Chunk is pinned — press P to unpin."));
            }
            return;
        }

        const QPoint rawDelta(qRound(deltaF.x()), qRound(deltaF.y()));
        const QPoint proposedTopLeft = m_dragSelectionStartTopLeft + rawDelta;
        const QPoint snappedTopLeft = LayoutPhysics::snapDragPosition(
            m_dragBeforeState.chunks,
            m_selectedChunkIds,
            proposedTopLeft,
            sourceFrameSize(),
            snapThresholdPx(),
            &m_activeSnapGuides);
        const QPoint snappedDelta = snappedTopLeft - m_dragSelectionStartTopLeft;
        m_dragSnapped = (snappedTopLeft != proposedTopLeft);

        m_dragPreviewPositions.clear();
        for (int id : m_selectedChunkIds) {
            if (const Chunk* c = m_dragBeforeState.chunks.find(id); c && !c->staged) {
                m_dragPreviewPositions.insert(id, c->pos + snappedDelta);
            }
        }
        update();
        return;
    }

    if (m_dragMode == DragMode::MarqueeSelect) {
        update();
        return;
    }

    if (m_dragMode == DragMode::RippleDrag) {
        const CutOrientation ori =
            (m_activeTool == EditorTool::RippleH) ? CutOrientation::Horizontal
                                                  : CutOrientation::Vertical;
        const int lineCoord = m_rippleAnchorCoord.value_or(0);
        const int curCoord =
            (ori == CutOrientation::Horizontal) ? qRound(canvasPt.y()) : qRound(canvasPt.x());
        const int deltaPx = curCoord - lineCoord;
        m_dragPreviewPositions.clear();
        if (deltaPx != 0) {
            const MoveResult res =
                LayoutPhysics::applyRippleBand(m_dragBeforeState.chunks, ori, lineCoord, deltaPx);
            if (res.outcome == MoveOutcome::Moved) {
                m_dragPreviewPositions = res.newPositions;
            } else if (!res.statusHint.isEmpty()) {
                emit statusHint(res.statusHint);
            }
        }
        update();
        return;
    }

    if (m_dragMode == DragMode::AiSlotDrag) {
        const QPoint startImg(static_cast<int>(std::floor(m_dragStartCanvas.x())),
                              static_cast<int>(std::floor(m_dragStartCanvas.y())));
        const QPoint endImg(static_cast<int>(std::floor(canvasPt.x())),
                            static_cast<int>(std::floor(canvasPt.y())));
        m_aiSlotPreviewRect =
            clampAiSlotRect(m_state->chunks, startImg, endImg, &m_aiSlotPreviewTargetChunkId);
        update();
        return;
    }

    if (m_dragMode == DragMode::MarkupDraw && m_hasDraftMarkup) {
        const bool shift = event->modifiers().testFlag(Qt::ShiftModifier);
        switch (m_draftMarkupItem.kind) {
        case MarkupKind::Pencil:
            if (m_draftMarkupItem.points.isEmpty()
                || std::hypot(canvasPt.x() - m_draftMarkupItem.points.last().x(),
                              canvasPt.y() - m_draftMarkupItem.points.last().y())
                    >= 1.5) {
                m_draftMarkupItem.points.push_back(canvasPt);
            }
            break;
        case MarkupKind::Arrow:
        case MarkupKind::Line: {
            const QPointF endPt =
                shift ? snapLineEndpoint45(m_dragStartCanvas, canvasPt) : canvasPt;
            m_draftMarkupItem.points = {m_dragStartCanvas, endPt};
            break;
        }
        case MarkupKind::Rect:
        case MarkupKind::Ellipse:
            m_draftMarkupItem.rect = shift
                ? constrainSquareOrCircle(m_dragStartCanvas, canvasPt)
                : QRectF(m_dragStartCanvas, canvasPt).normalized();
            break;
        default:
            break;
        }
        update();
        return;
    }

    if (m_dragMode == DragMode::MarkupMove && m_hasPreviewMarkup && m_selectedMarkupId.has_value()) {
        m_previewMarkupModel = m_dragBeforeState.markup;
        m_previewMarkupModel.translateItem(*m_selectedMarkupId, canvasPt - m_dragStartCanvas);
        update();
        return;
    }

    if (m_dragMode == DragMode::MarkupErase && m_hasPreviewMarkup) {
        const qreal tol = kHitTolScreenPx / std::max(0.05, m_zoom);
        if (const auto hit = m_previewMarkupModel.hitTest(canvasPt, tol)) {
            if (m_previewMarkupModel.removeItem(*hit)) {
                m_markupEraseChanged = true;
                if (m_selectedMarkupId == hit) {
                    m_selectedMarkupId.reset();
                }
            }
        }
        update();
    }
}

void CanvasView::mouseReleaseEvent(QMouseEvent* event)
{
    if (m_dragMode == DragMode::None) {
        QWidget::mouseReleaseEvent(event);
        return;
    }

    const QPointF widgetPt = event->position();
    const QPointF canvasPt = widgetToCanvas(widgetPt);
    m_hoverWidgetPos = widgetPt;
    m_hoverCanvasPos = canvasPt;

    const DragMode finishedMode = m_dragMode;
    m_dragMode = DragMode::None;

    if (finishedMode == DragMode::Pan) {
        updateCursorShape();
        update();
        return;
    }

    if (!m_state) {
        updateCursorShape();
        update();
        return;
    }

    if (finishedMode == DragMode::SliceLine) {
        const bool changed = !(m_previewSliceGraph == m_dragBeforeState.sliceGraph);
        m_hasSlicePreview = false;
        if (changed) {
            DocumentState after = m_dragBeforeState;
            after.sliceGraph = std::move(m_previewSliceGraph);
            commitSliceMutation(
                m_dragBeforeState, std::move(after), QStringLiteral("Move Cut Line"));
        }
        updateCursorShape();
        update();
        return;
    }

    if (finishedMode == DragMode::ChunkDrag) {
        bool anyChanged = false;
        for (auto it = m_dragPreviewPositions.constBegin(); it != m_dragPreviewPositions.constEnd();
             ++it) {
            if (const Chunk* c = m_dragBeforeState.chunks.find(it.key());
                c && c->pos != it.value()) {
                anyChanged = true;
                break;
            }
        }
        const QMap<int, QPoint> nextPositions = m_dragPreviewPositions;
        const bool snappedOnRelease = m_dragSnapped;
        m_dragPreviewPositions.clear();
        m_dragSnapped = false;
        m_activeSnapGuides.clear();

        if (anyChanged) {
            commitDragPositions(nextPositions, nextPositions, QStringLiteral("Drag Chunks"));
            if (snappedOnRelease) {
                for (auto it = nextPositions.constBegin(); it != nextPositions.constEnd(); ++it) {
                    m_animator->triggerPopIn(it.key());
                }
            }
        }
        updateCursorShape();
        update();
        return;
    }

    if (finishedMode == DragMode::MarqueeSelect) {
        const QRectF marquee = QRectF(m_dragStartCanvas, canvasPt).normalized();
        if (marquee.width() >= 3.0 || marquee.height() >= 3.0) {
            QVector<int> nextSel =
                event->modifiers().testFlag(Qt::ShiftModifier) ? m_selectedChunkIds
                                                               : QVector<int>{};
            for (const Chunk& c : m_state->chunks.chunks()) {
                if (!c.staged && marquee.intersects(QRectF(c.rect())) && !nextSel.contains(c.id)) {
                    nextSel.push_back(c.id);
                }
            }
            selectChunks(nextSel);
        }
        updateCursorShape();
        update();
        return;
    }

    if (finishedMode == DragMode::RippleDrag) {
        const QMap<int, QPoint> nextPositions = m_dragPreviewPositions;
        m_dragPreviewPositions.clear();
        if (!nextPositions.isEmpty()) {
            commitDragPositions(nextPositions, nextPositions, QStringLiteral("Ripple Band"));
        }
        updateCursorShape();
        update();
        return;
    }

    if (finishedMode == DragMode::AiSlotDrag) {
        const qreal dragDist = std::hypot(widgetPt.x() - m_dragStartWidget.x(),
                                          widgetPt.y() - m_dragStartWidget.y());
        const QRect slotRect = m_aiSlotPreviewRect;
        const int targetChunkId = m_aiSlotPreviewTargetChunkId;
        m_aiSlotPreviewRect = QRect();
        m_aiSlotPreviewTargetChunkId = -1;
        update();

        if (dragDist < 4.0) {
            const QPoint imgPt(static_cast<int>(std::floor(canvasPt.x())),
                               static_cast<int>(std::floor(canvasPt.y())));
            for (const QRect& hole : m_cachedHoles) {
                if (hole.contains(imgPt)) {
                    emit aiPromptRequested(-1, hole, QRect());
                    return;
                }
            }
            if (const Chunk* hit = hitTestChunk(canvasPt)) {
                selectChunks({hit->id});
                emit aiPromptRequested(hit->id, hit->rect(), QRect());
            }
            return;
        }

        if (slotRect.width() >= 4 && slotRect.height() >= 4) {
            if (targetChunkId >= 0) {
                if (const Chunk* target = m_state->chunks.find(targetChunkId)) {
                    const QRect localSubRect = slotRect.translated(-target->pos);
                    emit aiPromptRequested(targetChunkId, slotRect, localSubRect);
                }
            } else {
                emit aiPromptRequested(-1, slotRect, QRect());
            }
        }
        return;
    }

    if (finishedMode == DragMode::MarkupDraw) {
        MarkupItem item = m_draftMarkupItem;
        m_hasDraftMarkup = false;
        bool valid = false;
        switch (item.kind) {
        case MarkupKind::Pencil:
            if (item.points.isEmpty()) {
                item.points.push_back(canvasPt);
            }
            valid = !item.points.isEmpty();
            break;
        case MarkupKind::Arrow:
        case MarkupKind::Line:
            valid = item.points.size() >= 2
                && std::hypot(item.points.last().x() - item.points.first().x(),
                              item.points.last().y() - item.points.first().y())
                    >= 2.0;
            break;
        case MarkupKind::Rect:
        case MarkupKind::Ellipse:
            valid = item.rect.width() >= 2.0 && item.rect.height() >= 2.0;
            break;
        default:
            break;
        }

        if (valid) {
            DocumentState before = *m_state;
            DocumentState after = *m_state;
            m_selectedMarkupId = after.markup.addItem(std::move(item));
            commitMarkupMutation(
                std::move(before), std::move(after), QStringLiteral("Draw Markup"));
            return;
        }
        update();
        return;
    }

    if (finishedMode == DragMode::MarkupMove) {
        const bool changed = !(m_previewMarkupModel == m_dragBeforeState.markup);
        m_hasPreviewMarkup = false;
        if (changed) {
            DocumentState after = m_dragBeforeState;
            after.markup = std::move(m_previewMarkupModel);
            commitMarkupMutation(
                m_dragBeforeState, std::move(after), QStringLiteral("Move Markup"));
            return;
        }
        update();
        return;
    }

    if (finishedMode == DragMode::MarkupErase) {
        const bool changed = m_markupEraseChanged;
        m_hasPreviewMarkup = false;
        m_markupEraseChanged = false;
        if (changed) {
            DocumentState after = m_dragBeforeState;
            after.markup = std::move(m_previewMarkupModel);
            commitMarkupMutation(
                m_dragBeforeState, std::move(after), QStringLiteral("Erase Markup"));
            return;
        }
        update();
    }
}

void CanvasView::mouseDoubleClickEvent(QMouseEvent* event)
{
    if (event->button() != Qt::LeftButton || !m_state) {
        QWidget::mouseDoubleClickEvent(event);
        return;
    }

    const QPointF canvasPt = widgetToCanvas(event->position());
    const qreal tol = kHitTolScreenPx / std::max(0.05, m_zoom);

    if (m_activeLayer == ActiveLayer::Chunks && !m_state->slicedPhase
        && m_activeTool == EditorTool::SliceEraser) {
        const int dblIntervalMs = std::max(
            500, QGuiApplication::styleHints() ? QGuiApplication::styleHints()->mouseDoubleClickInterval() : 400);
        const bool canPromoteFirstClick = m_lastErasedSegment.has_value()
            && std::hypot(event->position().x() - m_lastErasedWidgetPos.x(),
                          event->position().y() - m_lastErasedWidgetPos.y())
                <= 8.0
            && m_lastErasedTimer.isValid() && m_lastErasedTimer.elapsed() <= dblIntervalMs
            && m_state->sliceGraph == m_lastErasedAfterGraph;

        if (canPromoteFirstClick) {
            const int segId = m_lastErasedSegment->id;
            DocumentState before = m_lastErasedBeforeState;
            DocumentState after = m_lastErasedBeforeState;
            const bool hadUndo = m_lastErasedPushedToUndo;
            m_lastErasedSegment.reset();

            if (hadUndo && m_undoStack && m_undoStack->canUndo()
                && m_undoStack->text(m_undoStack->index() - 1)
                    == QStringLiteral("Remove Cut Segment")) {
                m_undoStack->undo();
            }
            if (after.sliceGraph.removeFullLine(segId)) {
                commitSliceMutation(
                    std::move(before), std::move(after), QStringLiteral("Remove Cut Line"));
                return;
            }
        }

        m_lastErasedSegment.reset();
        if (const auto hitSeg = m_state->sliceGraph.hitTestSegment(canvasPt, tol)) {
            DocumentState before = *m_state;
            DocumentState after = *m_state;
            if (after.sliceGraph.removeFullLine(hitSeg->id)) {
                commitSliceMutation(
                    std::move(before), std::move(after), QStringLiteral("Remove Cut Line"));
                return;
            }
        }
    }

    if (m_activeLayer == ActiveLayer::Markup) {
        if (const auto hit = m_state->markup.hitTest(canvasPt, tol)) {
            if (const MarkupItem* m = m_state->markup.find(*hit);
                m && m->kind == MarkupKind::Text) {
                beginInlineTextEdit(canvasPt, *hit);
                return;
            }
        }
    }

    QWidget::mouseDoubleClickEvent(event);
}

void CanvasView::wheelEvent(QWheelEvent* event)
{
    const QPoint angle = event->angleDelta();
    const QPoint pixel = event->pixelDelta();

    if (event->modifiers().testFlag(Qt::ControlModifier)) {
        const qreal steps =
            !angle.isNull() ? static_cast<qreal>(angle.y()) : static_cast<qreal>(pixel.y());
        if (std::abs(steps) > 0.0) {
            const qreal scale = std::pow(1.0015, steps);
            zoomAroundWidgetPoint(m_zoom * scale, event->position());
        }
        event->accept();
        return;
    }

    QPointF scrollDelta;
    if (!pixel.isNull()) {
        scrollDelta = QPointF(pixel);
    } else if (!angle.isNull()) {
        constexpr qreal kPixelsPerNotch = 64.0;
        const qreal dx = (static_cast<qreal>(angle.x()) / 120.0) * kPixelsPerNotch;
        const qreal dy = (static_cast<qreal>(angle.y()) / 120.0) * kPixelsPerNotch;
        if (event->modifiers().testFlag(Qt::ShiftModifier) && dx == 0.0) {
            scrollDelta = QPointF(dy, 0.0);
        } else {
            scrollDelta = QPointF(dx, dy);
        }
    }

    if (!scrollDelta.isNull()) {
        m_pan += scrollDelta;
        m_hasUserCamera = true;
        clampPanBounds();
        update();
    }
    event->accept();
}

void CanvasView::keyPressEvent(QKeyEvent* event)
{
    if (event->key() == Qt::Key_Space && !event->isAutoRepeat()) {
        m_spacePressed = true;
        updateCursorShape();
        event->accept();
        return;
    }

    if (event->key() == Qt::Key_Escape) {
        if (m_textEdit) {
            cancelInlineTextEdit();
            event->accept();
            return;
        }
        if (m_dragMode != DragMode::None) {
            cancelActiveInteractions();
            updateCursorShape();
            update();
            event->accept();
            return;
        }
        if (m_activeLayer == ActiveLayer::Chunks) {
            if (m_activeTool != EditorTool::SelectMove) {
                setActiveTool(EditorTool::SelectMove);
            } else {
                selectChunks({});
            }
        } else {
            if (m_activeTool != EditorTool::MarkupSelect) {
                setActiveTool(EditorTool::MarkupSelect);
            } else {
                m_selectedMarkupId.reset();
                update();
            }
        }
        event->accept();
        return;
    }

    if (m_keybinds) {
        if (const auto action = m_keybinds->matchKeyEvent(event)) {
            if (executeAction(*action)) {
                event->accept();
                return;
            }
            if (isWindowLevelAction(*action)) {
                emit unhandledActionRequested(*action);
                event->accept();
                return;
            }
        }
    }

    if (event->key() == Qt::Key_Shift) {
        update();
    }

    QWidget::keyPressEvent(event);
}

void CanvasView::keyReleaseEvent(QKeyEvent* event)
{
    if (event->key() == Qt::Key_Space && !event->isAutoRepeat()) {
        m_spacePressed = false;
        updateCursorShape();
        event->accept();
        return;
    }
    if (event->key() == Qt::Key_Shift) {
        update();
    }
    QWidget::keyReleaseEvent(event);
}

bool CanvasView::focusNextPrevChild(bool next)
{
    if (m_textEdit && m_textEdit->isVisible()) {
        return QWidget::focusNextPrevChild(next);
    }
    return false;
}

void CanvasView::resizeEvent(QResizeEvent* event)
{
    QWidget::resizeEvent(event);
    if (!m_hasUserCamera) {
        applyInitialViewportFraming();
    } else {
        clampPanBounds();
    }
    update();
}

void CanvasView::enterEvent(QEnterEvent* event)
{
    m_pointerInsideWidget = true;
    m_hoverWidgetPos = event->position();
    m_hoverCanvasPos = widgetToCanvas(m_hoverWidgetPos);
    update();
    QWidget::enterEvent(event);
}

void CanvasView::leaveEvent(QEvent* event)
{
    m_pointerInsideWidget = false;
    m_hoveredSliceSegment.reset();
    m_hoveredChunkId = -1;
    m_hoveredHoleIndex = -1;
    update();
    QWidget::leaveEvent(event);
}

bool CanvasView::eventFilter(QObject* watched, QEvent* event)
{
    if (watched == m_textEdit && event->type() == QEvent::KeyPress) {
        auto* keyEv = static_cast<QKeyEvent*>(event);
        if (keyEv->key() == Qt::Key_Escape) {
            cancelInlineTextEdit();
            setFocus();
            update();
            return true;
        }
    }
    return QWidget::eventFilter(watched, event);
}

void CanvasView::paintEvent(QPaintEvent* event)
{
    Q_UNUSED(event);

    const ThemePalette pal = currentPalette();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::SmoothPixmapTransform, m_zoom < 1.5);

    paintWorkspaceAndBackdrop(p, pal);

    const QPointF topLeftC = widgetToCanvas(QPointF(0.0, 0.0));
    const QPointF botRightC = widgetToCanvas(QPointF(width(), height()));
    const QRectF visibleCanvas(topLeftC, botRightC);

    p.save();
    p.translate(m_pan);
    p.scale(m_zoom, m_zoom);

    if (m_state && !m_state->slicedPhase) {
        paintPhase1Slices(p, pal, visibleCanvas);
    } else if (m_state) {
        paintPhase2Chunks(p, pal, visibleCanvas);
    }

    paintMarkupLayer(p, pal);

    // Marquee selection box in canvas space
    if (m_dragMode == DragMode::MarqueeSelect) {
        const QRectF marquee = QRectF(m_dragStartCanvas, m_dragCurrentCanvas).normalized();
        QColor fill = pal.accent;
        fill.setAlpha(45);
        p.setPen(QPen(pal.accent, 1.25 / m_zoom, Qt::DashLine));
        p.setBrush(fill);
        p.drawRect(marquee);
    }

    p.restore();

    paintVariantPill(p, pal);
    paintActiveLayerFrame(p, pal);
}

void CanvasView::paintWorkspaceAndBackdrop(QPainter& p, const ThemePalette& pal) const
{
    p.fillRect(rect(), pal.background);

    // Subtle workspace dot grid
    const qreal rawStep = 24.0 * m_zoom;
    qreal gridStepW = rawStep;
    while (gridStepW < 14.0) {
        gridStepW *= 2.0;
    }
    while (gridStepW > 56.0) {
        gridStepW *= 0.5;
    }

    QColor dotColor = pal.foregroundMuted;
    dotColor.setAlpha(42);
    p.setPen(Qt::NoPen);
    p.setBrush(dotColor);

    const qreal startX = std::fmod(m_pan.x(), gridStepW);
    const qreal startY = std::fmod(m_pan.y(), gridStepW);
    for (qreal y = startY < 0 ? startY + gridStepW : startY; y < height(); y += gridStepW) {
        for (qreal x = startX < 0 ? startX + gridStepW : startX; x < width(); x += gridStepW) {
            p.drawEllipse(QPointF(x, y), 1.0, 1.0);
        }
    }

    // Original screenshot frame outline & Phase 2 backdrop fill
    const QSize frame = sourceFrameSize();
    if (frame.isValid() && !frame.isEmpty()) {
        const QRectF frameW(canvasToWidget(QPointF(0.0, 0.0)), QSizeF(frame) * m_zoom);
        const QRectF visibleW = frameW.intersected(QRectF(rect()).adjusted(-4, -4, 4, 4));
        if (!visibleW.isEmpty()) {
            if (m_state && m_state->slicedPhase) {
                QColor frameBg = m_cachedBackdropColor.isValid() ? m_cachedBackdropColor : pal.surface;
                frameBg.setAlpha(155);
                p.fillRect(visibleW, frameBg);
            }
            QColor borderCol = pal.border;
            borderCol.setAlpha(190);
            p.setPen(QPen(borderCol, 1.0));
            p.setBrush(Qt::NoBrush);
            p.drawRect(frameW.adjusted(0.5, 0.5, -0.5, -0.5));
        }
    }
}

void CanvasView::paintPhase1Slices(QPainter& p,
                                   const ThemePalette& pal,
                                   const QRectF& visibleCanvas) const
{
    if (m_sourceImage && !m_sourceImage->isNull()) {
        const QRect srcRect =
            visibleCanvas.toAlignedRect().intersected(m_sourceImage->rect());
        if (!srcRect.isEmpty()) {
            p.drawImage(srcRect, *m_sourceImage, srcRect);
        }
    }

    const SliceGraph& graph = m_hasSlicePreview ? m_previewSliceGraph : m_state->sliceGraph;
    const QVector<CutSegment> segs = graph.atomicSegments();
    const QVector<CutSegment> dangling = graph.danglingSegments();

    auto isDangling = [&dangling](int id) {
        for (const CutSegment& d : dangling) {
            if (d.id == id) {
                return true;
            }
        }
        return false;
    };

    const qreal invZ = 1.0 / std::max(0.05, m_zoom);

    for (const CutSegment& seg : segs) {
        const QPointF p0 = (seg.orientation == CutOrientation::Horizontal)
            ? QPointF(seg.start, seg.coord)
            : QPointF(seg.coord, seg.start);
        const QPointF p1 = (seg.orientation == CutOrientation::Horizontal)
            ? QPointF(seg.end, seg.coord)
            : QPointF(seg.coord, seg.end);

        const bool hovered = m_hoveredSliceSegment.has_value() && m_hoveredSliceSegment->id == seg.id;
        const bool isEraserHover = hovered && m_activeTool == EditorTool::SliceEraser;

        if (isEraserHover) {
            QColor glow = pal.danger;
            glow.setAlpha(110);
            p.setPen(QPen(glow, 6.0 * invZ, Qt::SolidLine, Qt::RoundCap));
            p.drawLine(p0, p1);
            p.setPen(QPen(pal.danger, 2.5 * invZ, Qt::SolidLine, Qt::RoundCap));
            p.drawLine(p0, p1);
            continue;
        }

        if (isDangling(seg.id)) {
            QColor warnGlow = pal.warning;
            warnGlow.setAlpha(85);
            p.setPen(QPen(warnGlow, 4.0 * invZ, Qt::SolidLine, Qt::RoundCap));
            p.drawLine(p0, p1);
            p.setPen(QPen(pal.warning, 1.75 * invZ, Qt::DashLine, Qt::RoundCap));
            p.drawLine(p0, p1);
            continue;
        }

        QColor glow = pal.accent;
        glow.setAlpha(hovered ? 130 : 80);
        p.setPen(QPen(glow, (hovered ? 6.0 : 4.0) * invZ, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(p0, p1);
        p.setPen(QPen(pal.accent, (hovered ? 2.2 : 1.5) * invZ, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(p0, p1);
    }

    // Live Cull / Stop-at-Path laser preview when hovering in SliceH / SliceV
    if (m_activeLayer == ActiveLayer::Chunks
        && m_pointerInsideWidget
        && m_dragMode == DragMode::None
        && !m_hoveredSliceSegment.has_value()
        && (m_activeTool == EditorTool::SliceH || m_activeTool == EditorTool::SliceV)) {
        const CutOrientation ori = (m_activeTool == EditorTool::SliceH)
            ? CutOrientation::Horizontal
            : CutOrientation::Vertical;
        QPoint imgPt(qRound(m_hoverCanvasPos.x()), qRound(m_hoverCanvasPos.y()));
        if (QGuiApplication::keyboardModifiers().testFlag(Qt::ShiftModifier)) {
            imgPt = snapPointToGrid(imgPt, kSliceSnapGridPx);
        }
        const CutSegment preview = graph.previewCut(ori, imgPt, m_cutMode);
        if (preview.start < preview.end) {
            const QPointF p0 = (ori == CutOrientation::Horizontal)
                ? QPointF(preview.start, preview.coord)
                : QPointF(preview.coord, preview.start);
            const QPointF p1 = (ori == CutOrientation::Horizontal)
                ? QPointF(preview.end, preview.coord)
                : QPointF(preview.coord, preview.end);

            QColor laser = (m_cutMode == CutMode::Cull) ? pal.accent : pal.success;
            laser.setAlpha(210);
            p.setPen(QPen(laser, 1.75 * invZ, Qt::DashLine));
            p.drawLine(p0, p1);

            p.setBrush(laser);
            p.setPen(Qt::NoPen);
            p.drawEllipse(p0, 3.0 * invZ, 3.0 * invZ);
            p.drawEllipse(p1, 3.0 * invZ, 3.0 * invZ);
        }
    }
}

void CanvasView::paintPhase2Chunks(QPainter& p,
                                   const ThemePalette& pal,
                                   const QRectF& visibleCanvas) const
{
    const qreal invZ = 1.0 / std::max(0.05, m_zoom);

    // 1. Optional Original-Position diff outlines
    if (m_showDiffOutlines) {
        const qreal op = diffOutlineOpacityValue();
        auto drawDiff = [&](const QRect& r, const QColor& col) {
            if (!r.isValid() || r.isEmpty() || !visibleCanvas.intersects(QRectF(r))) {
                return;
            }
            p.save();
            p.setOpacity(op);
            p.setPen(QPen(col, 1.5 * invZ, Qt::DashLine));
            p.setBrush(Qt::NoBrush);
            p.drawRect(QRectF(r));
            p.restore();
        };
        for (const Chunk& c : m_state->chunks.chunks()) {
            if (!c.isAiCreated && c.originalRect.isValid()
                && (c.staged || c.pos != c.originalRect.topLeft())) {
                drawDiff(c.originalRect, pal.accent);
            }
        }
        for (const QRect& delR : m_state->chunks.deletedOriginalRects()) {
            drawDiff(delR, pal.danger);
        }
    }

    // 2. Clickable empty hole highlights when AiSlot tool is active
    if (m_activeLayer == ActiveLayer::Chunks && m_activeTool == EditorTool::AiSlot) {
        for (int i = 0; i < m_cachedHoles.size(); ++i) {
            const QRect& hole = m_cachedHoles[i];
            if (!visibleCanvas.intersects(QRectF(hole))) {
                continue;
            }
            const bool hovered = (i == m_hoveredHoleIndex);
            QColor fill = pal.accent;
            fill.setAlpha(hovered ? 65 : 28);
            p.setPen(QPen(pal.accent, (hovered ? 2.0 : 1.25) * invZ, Qt::DashLine));
            p.setBrush(fill);
            p.drawRect(QRectF(hole));
        }
    }

    // 3. Static (non-ghosted) chunks first, then ghosted chunks on top
    const auto resolveDrawPos = [this](const Chunk& c) -> QPoint {
        if ((m_dragMode == DragMode::ChunkDrag || m_dragMode == DragMode::RippleDrag)
            && m_dragPreviewPositions.contains(c.id)) {
            return m_dragPreviewPositions.value(c.id);
        }
        return c.pos;
    };

    const QRectF inflatedVis = visibleCanvas.adjusted(-160.0, -160.0, 160.0, 160.0);

    for (const Chunk& c : m_state->chunks.chunks()) {
        if (c.staged || c.ghosted) {
            continue;
        }
        const QPoint drawPos = resolveDrawPos(c);
        if (!inflatedVis.intersects(QRectF(drawPos, c.size))) {
            continue;
        }
        paintChunkVisual(p, c, drawPos, m_selectedChunkIds.contains(c.id), pal);
    }

    for (const Chunk& c : m_state->chunks.chunks()) {
        if (c.staged || !c.ghosted) {
            continue;
        }
        const QPoint drawPos = resolveDrawPos(c);
        if (!inflatedVis.intersects(QRectF(drawPos, c.size))) {
            continue;
        }
        paintChunkVisual(p, c, drawPos, m_selectedChunkIds.contains(c.id), pal);
    }

    // 4. Phase 2 Re-Split laser preview strictly inside hovered chunk
    if (m_activeLayer == ActiveLayer::Chunks
        && m_pointerInsideWidget
        && m_dragMode == DragMode::None
        && (m_activeTool == EditorTool::SliceH || m_activeTool == EditorTool::SliceV)) {
        if (const Chunk* hit = hitTestChunk(m_hoverCanvasPos)) {
            QPoint pt(qRound(m_hoverCanvasPos.x()), qRound(m_hoverCanvasPos.y()));
            const QRect cr = hit->rect();
            if (QGuiApplication::keyboardModifiers().testFlag(Qt::ShiftModifier)) {
                const QPoint localSnapped =
                    snapPointToGrid(pt - cr.topLeft(), kSliceSnapGridPx);
                pt = cr.topLeft() + localSnapped;
            }
            p.setPen(QPen(pal.accent, 2.0 * invZ, Qt::DashLine));
            if (m_activeTool == EditorTool::SliceH && pt.y() > cr.top()
                && pt.y() < cr.top() + cr.height()) {
                p.drawLine(QPointF(cr.left(), pt.y()), QPointF(cr.left() + cr.width(), pt.y()));
            } else if (m_activeTool == EditorTool::SliceV && pt.x() > cr.left()
                       && pt.x() < cr.left() + cr.width()) {
                p.drawLine(QPointF(pt.x(), cr.top()), QPointF(pt.x(), cr.top() + cr.height()));
            }
        }
    }

    // 5. Ripple Band guide line
    if (m_activeLayer == ActiveLayer::Chunks
        && (m_activeTool == EditorTool::RippleH || m_activeTool == EditorTool::RippleV)
        && (m_pointerInsideWidget || m_dragMode == DragMode::RippleDrag)) {
        const QSize frame = sourceFrameSize();
        const int spanW = std::max(frame.width(), 1200);
        const int spanH = std::max(frame.height(), 1200);
        const int anchorCoord = (m_dragMode == DragMode::RippleDrag && m_rippleAnchorCoord.has_value())
            ? *m_rippleAnchorCoord
            : (m_activeTool == EditorTool::RippleH ? qRound(m_hoverCanvasPos.y())
                                                   : qRound(m_hoverCanvasPos.x()));
        p.setPen(QPen(pal.warning, 2.0 * invZ, Qt::DashDotLine));
        if (m_activeTool == EditorTool::RippleH) {
            p.drawLine(QPointF(-200, anchorCoord), QPointF(spanW + 200, anchorCoord));
        } else {
            p.drawLine(QPointF(anchorCoord, -200), QPointF(anchorCoord, spanH + 200));
        }
        if (m_dragMode == DragMode::RippleDrag) {
            const int curCoord = (m_activeTool == EditorTool::RippleH)
                ? qRound(m_dragCurrentCanvas.y())
                : qRound(m_dragCurrentCanvas.x());
            if (curCoord != anchorCoord) {
                QColor bandFill = pal.warning;
                bandFill.setAlpha(38);
                const QRectF bandRect = (m_activeTool == EditorTool::RippleH)
                    ? QRectF(-200,
                             std::min(anchorCoord, curCoord),
                             spanW + 400,
                             std::abs(curCoord - anchorCoord))
                    : QRectF(std::min(anchorCoord, curCoord),
                             -200,
                             std::abs(curCoord - anchorCoord),
                             spanH + 400);
                p.fillRect(bandRect, bandFill);
                p.setPen(QPen(pal.warning, 2.0 * invZ, Qt::SolidLine));
                if (m_activeTool == EditorTool::RippleH) {
                    p.drawLine(QPointF(-200, curCoord), QPointF(spanW + 200, curCoord));
                } else {
                    p.drawLine(QPointF(curCoord, -200), QPointF(curCoord, spanH + 200));
                }
            }
        }
    }

    // 6. Magnetic snap guide lines during chunk drag
    if (m_dragMode == DragMode::ChunkDrag && !m_activeSnapGuides.isEmpty()) {
        p.setPen(QPen(pal.accent, 1.25 * invZ, Qt::DashLine));
        for (const QLine& guide : m_activeSnapGuides) {
            p.drawLine(guide);
        }
    }

    // 7. AI Slot drag preview
    if (m_dragMode == DragMode::AiSlotDrag && !m_aiSlotPreviewRect.isEmpty()) {
        QColor fill = pal.accent;
        fill.setAlpha(45);
        p.setPen(QPen(pal.accent, 2.0 * invZ, Qt::DashLine));
        p.setBrush(fill);
        p.drawRect(QRectF(m_aiSlotPreviewRect));
    }

    // 8. Animated AI busy shimmer overlay
    if (m_aiBusyRect.has_value() && !m_aiBusyRect->isEmpty()) {
        const QRectF r(*m_aiBusyRect);
        QLinearGradient grad(r.topLeft(), r.bottomRight());
        QColor c0 = pal.accent;
        c0.setAlpha(35);
        QColor c1 = pal.accent;
        c1.setAlpha(125);
        grad.setColorAt(0.0, c0);
        grad.setColorAt(std::clamp(m_shimmerPhase, 0.05, 0.95), c1);
        grad.setColorAt(1.0, c0);
        p.setPen(QPen(pal.accent, 2.0 * invZ));
        p.setBrush(grad);
        p.drawRect(r);
    }
}

void CanvasView::paintChunkVisual(QPainter& p,
                                  const Chunk& c,
                                  QPoint drawPos,
                                  bool selected,
                                  const ThemePalette& pal) const
{
    const ChunkVisualTransform tx = m_animator->transformFor(c.id);
    const qreal invZ = 1.0 / std::max(0.05, m_zoom);
    const qreal baseOpacity =
        c.ghosted ? std::clamp(c.opacity * ghostOpacityValue(), 0.1, 1.0)
                  : std::clamp(c.opacity, 0.1, 1.0);

    const QPointF halfSize(c.size.width() * 0.5, c.size.height() * 0.5);
    const QPointF center = QPointF(drawPos) + halfSize + tx.offset;

    p.save();
    p.translate(center);
    if (std::abs(tx.rotationDeg) > 1e-4) {
        p.rotate(tx.rotationDeg);
    }
    if (std::abs(tx.scaleX - 1.0) > 1e-4 || std::abs(tx.scaleY - 1.0) > 1e-4) {
        p.scale(tx.scaleX, tx.scaleY);
    }
    p.translate(-halfSize);

    const QRectF localRect(0.0, 0.0, c.size.width(), c.size.height());

    // Soft elevation shadow for selected / animating / ghosted chunks
    if (selected || c.ghosted || !tx.offset.isNull()) {
        QColor shadow(0, 0, 0, c.ghosted ? 55 : 70);
        p.fillRect(localRect.translated(3.0 * invZ, 4.0 * invZ), shadow);
    }

    p.setOpacity(baseOpacity);
    const QImage& img = c.activeImage();
    if (!img.isNull()) {
        p.drawImage(localRect, img);
    } else {
        p.fillRect(localRect, pal.surface);
    }

    if (tx.opacityBoost > 0.005) {
        QColor flash = pal.accent;
        flash.setAlphaF(std::clamp(tx.opacityBoost * 0.35, 0.0, 0.45));
        p.fillRect(localRect, flash);
    }

    p.setOpacity(1.0);
    if (c.ghosted) {
        QColor ghostStroke = pal.warning;
        ghostStroke.setAlpha(220);
        p.setPen(QPen(ghostStroke, 1.75 * invZ, Qt::DashLine));
        p.setBrush(Qt::NoBrush);
        p.drawRect(localRect);
    }

    if (selected) {
        p.setPen(QPen(pal.accent, 2.25 * invZ, Qt::SolidLine));
        p.setBrush(Qt::NoBrush);
        p.drawRect(localRect);
    } else if (c.id == m_hoveredChunkId && m_activeLayer == ActiveLayer::Chunks) {
        QColor hoverCol = pal.accent;
        hoverCol.setAlpha(140);
        p.setPen(QPen(hoverCol, 1.25 * invZ, Qt::SolidLine));
        p.setBrush(Qt::NoBrush);
        p.drawRect(localRect);
    }

    // Crisp corner badges (Pin / Ghost / Group)
    if (c.pinned || c.ghosted || c.groupId > 0) {
        const qreal badgeSz = 16.0 * invZ;
        qreal badgeX = c.size.width() - badgeSz - 4.0 * invZ;
        const qreal badgeY = 4.0 * invZ;

        auto drawBadgeIcon = [&](const QString& iconName, const QColor& bg, const QColor& fg) {
            if (badgeX < 2.0 * invZ) {
                return;
            }
            const QRectF bRect(badgeX, badgeY, badgeSz, badgeSz);
            p.setPen(Qt::NoPen);
            p.setBrush(bg);
            p.drawRoundedRect(bRect, 4.0 * invZ, 4.0 * invZ);
            const QPixmap pm = badgePixmap(iconName, fg);
            if (!pm.isNull()) {
                p.drawPixmap(bRect.adjusted(2.0 * invZ, 2.0 * invZ, -2.0 * invZ, -2.0 * invZ),
                             pm,
                             QRectF(pm.rect()));
            }
            badgeX -= (badgeSz + 3.0 * invZ);
        };

        if (c.pinned) {
            drawBadgeIcon(QStringLiteral("pin"), pal.accent, pal.background);
        }
        if (c.ghosted) {
            drawBadgeIcon(QStringLiteral("ghost"), pal.warning, pal.background);
        }
        if (c.groupId > 0) {
            drawBadgeIcon(QStringLiteral("group"), pal.surfaceElevated, pal.accent);
        }
    }

    p.restore();
}

void CanvasView::paintVariantPill(QPainter& p, const ThemePalette& pal) const
{
    const VariantPillLayout pill = computeVariantPillLayout();
    if (!pill.visible) {
        return;
    }

    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);

    QColor bg = pal.surfaceElevated;
    bg.setAlpha(240);
    p.setPen(QPen(pal.accent, 1.25));
    p.setBrush(bg);
    p.drawRoundedRect(pill.pillRect, 8.0, 8.0);

    QFont f = font();
    f.setPixelSize(12);
    f.setBold(true);
    p.setFont(f);

    p.setPen(pal.foreground);
    p.drawText(pill.prevRect, Qt::AlignCenter, QStringLiteral("◀"));
    p.drawText(pill.labelRect,
               Qt::AlignCenter,
               QStringLiteral("%1 / %2").arg(pill.activeIdx + 1).arg(pill.totalVariants));
    p.drawText(pill.nextRect, Qt::AlignCenter, QStringLiteral("▶"));

    p.setPen(pal.accent);
    p.drawText(pill.regenRect, Qt::AlignCenter, QStringLiteral("+"));

    p.restore();
}

void CanvasView::paintMarkupLayer(QPainter& p, const ThemePalette& pal) const
{
    if (!m_state) {
        return;
    }

    const MarkupModel& activeMarkup =
        m_hasPreviewMarkup ? m_previewMarkupModel : m_state->markup;
    activeMarkup.paint(p);

    if (m_hasDraftMarkup) {
        MarkupModel draft;
        draft.addItem(m_draftMarkupItem);
        draft.paint(p);
    }

    if (m_activeLayer == ActiveLayer::Markup && m_selectedMarkupId.has_value()) {
        if (const MarkupItem* sel = activeMarkup.find(*m_selectedMarkupId)) {
            const QRectF b = activeMarkup.itemBoundingRect(*sel);
            if (!b.isEmpty()) {
                const qreal invZ = 1.0 / std::max(0.05, m_zoom);
                p.save();
                p.setPen(QPen(pal.accent, 1.25 * invZ, Qt::DashLine));
                p.setBrush(Qt::NoBrush);
                p.drawRect(b.adjusted(-3.0 * invZ, -3.0 * invZ, 3.0 * invZ, 3.0 * invZ));
                p.restore();
            }
        }
    }
}

void CanvasView::paintActiveLayerFrame(QPainter& p, const ThemePalette& pal) const
{
    const QColor layerColor = (m_activeLayer == ActiveLayer::Chunks)
        ? pal.accent
        : (pal.ansi[5].isValid() ? pal.ansi[5] : pal.warning);

    QColor frameColor = layerColor;
    frameColor.setAlpha(155);
    p.save();
    p.setPen(QPen(frameColor, 2.0));
    p.setBrush(Qt::NoBrush);
    p.drawRect(QRectF(rect()).adjusted(1.0, 1.0, -1.0, -1.0));
    p.restore();
}
