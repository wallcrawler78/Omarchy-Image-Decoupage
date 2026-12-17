#include <QtTest/QtTest>

#include <QImage>
#include <QMouseEvent>
#include <QPixmap>
#include <QPoint>
#include <QPointF>
#include <QRect>
#include <QSignalSpy>
#include <QUndoStack>
#include <QWheelEvent>

#include <cmath>
#include <optional>

#include "core/ChunkModel.h"
#include "core/SliceGraph.h"
#include "core/UndoCommands.h"
#include "settings/AppConfig.h"
#include "settings/KeybindManager.h"
#include "theme/OmarchyTheme.h"
#include "ui/CanvasView.h"
#include "ui/SpringAnimator.h"

namespace {

QImage makeTestImage(QSize size, QColor fill = QColor(0x24, 0x28, 0x3b))
{
    QImage img(size, QImage::Format_ARGB32);
    img.fill(fill);
    return img;
}

} // namespace

class TestSpringAndCanvas : public QObject {
    Q_OBJECT

private slots:
    void testSpringAnimatorSettlesAndRespectsZeroIntensity();
    void testSpringAnimatorPopInRecoilAndVariantSwap();
    void testToolSelectionAutoSwitchesLayer();
    void testMarkupLayerIsolationNeverMovesChunks();
    void testAiSlotClampAcrossChunkBoundary();
    void testTallCanvasZoomAndScrollBounds();
    void testTwoPhaseSliceApplyReSplitAndVariantPill();
    void testSliceLineDragEraserAiHoleClickAndMarkupTools();
    void testGroupedResetChunkPreservesNonOverlapAndUnghostsOnlyWhenAllFree();
    void testNotifyExternalDocumentChangeExpandsGroupSelection();
    void testSliceLineDragBackToOriginRestoresExactGraph();
    void testChunkDragAndRippleDragReleaseDoNotJumpBackwards();
    void testSliceEraserDoubleClickRemovesFullLineInSingleUndoStep();
    void testPhase1OutOfBoundsClickDoesNotDropEdgeSlice();
};

void TestSpringAndCanvas::testSpringAnimatorSettlesAndRespectsZeroIntensity()
{
    SpringAnimator anim;
    anim.setIntensity(70);
    anim.triggerMove(1, QPointF(0.0, 0.0), QPointF(120.0, 0.0));
    QVERIFY(anim.isActive());

    const ChunkVisualTransform t0 = anim.transformFor(1);
    QVERIFY(qAbs(t0.offset.x() + 120.0) < 1e-3);

    bool sawPositiveOvershoot = false;
    bool sawNonZeroTilt = false;
    bool settledWithin1_5s = false;

    constexpr qreal dt = 1.0 / 60.0;
    for (int frame = 1; frame <= 120; ++frame) {
        anim.step(dt);
        const ChunkVisualTransform tx = anim.transformFor(1);
        if (tx.offset.x() > 0.5) {
            sawPositiveOvershoot = true;
        }
        if (qAbs(tx.rotationDeg) > 0.05) {
            sawNonZeroTilt = true;
        }
        if (frame <= 90 && !anim.isActive()) {
            settledWithin1_5s = true;
            break;
        }
    }

    QVERIFY(sawPositiveOvershoot);
    QVERIFY(sawNonZeroTilt);
    QVERIFY(settledWithin1_5s);
    QVERIFY(!anim.isActive());

    const ChunkVisualTransform settled = anim.transformFor(1);
    QVERIFY(qAbs(settled.offset.x()) < 1e-3);
    QVERIFY(qAbs(settled.offset.y()) < 1e-3);
    QVERIFY(qAbs(settled.rotationDeg) < 1e-3);
    QVERIFY(qAbs(settled.scaleX - 1.0) < 1e-3);
    QVERIFY(qAbs(settled.scaleY - 1.0) < 1e-3);

    // Zero intensity settles immediately with isActive() == false.
    anim.setIntensity(0);
    anim.triggerMove(2, QPointF(0.0, 0.0), QPointF(120.0, 40.0));
    QVERIFY(!anim.isActive());
    const ChunkVisualTransform zeroTx = anim.transformFor(2);
    QCOMPARE(zeroTx.offset, QPointF(0.0, 0.0));
    QCOMPARE(zeroTx.rotationDeg, 0.0);
    QCOMPARE(zeroTx.scaleX, 1.0);
    QCOMPARE(zeroTx.scaleY, 1.0);
}

void TestSpringAndCanvas::testSpringAnimatorPopInRecoilAndVariantSwap()
{
    SpringAnimator anim;
    anim.setIntensity(70);

    // Pop-in starts shrunk (~0.94), overshoots slightly past 1.0, and settles cleanly.
    anim.triggerPopIn(10);
    QVERIFY(anim.isActive());
    const ChunkVisualTransform popStart = anim.transformFor(10);
    QVERIFY(popStart.scaleX < 0.97 && popStart.scaleY < 0.97);

    bool sawPopOvershoot = false;
    for (int f = 0; f < 90; ++f) {
        anim.step(1.0 / 60.0);
        const ChunkVisualTransform tx = anim.transformFor(10);
        if (tx.scaleX > 1.002) {
            sawPopOvershoot = true;
        }
        if (!anim.isActive()) {
            break;
        }
    }
    QVERIFY(sawPopOvershoot);
    QVERIFY(!anim.isActive());

    // Blocked recoil oscillates along blocked axis and settles cleanly.
    anim.triggerBlockedRecoil(11, Direction::Right);
    QVERIFY(anim.isActive());
    bool sawNegX = false;
    bool sawPosX = false;
    for (int f = 0; f < 90; ++f) {
        anim.step(1.0 / 60.0);
        const ChunkVisualTransform tx = anim.transformFor(11);
        if (tx.offset.x() < -0.5) {
            sawNegX = true;
        }
        if (tx.offset.x() > 0.5) {
            sawPosX = true;
        }
        if (!anim.isActive()) {
            break;
        }
    }
    QVERIFY(sawPosX && sawNegX);
    QVERIFY(!anim.isActive());

    // Variant swap produces brief opacity boost + scale and settles.
    anim.triggerVariantSwap(12);
    QVERIFY(anim.isActive());
    QVERIFY(anim.transformFor(12).opacityBoost > 0.05);
    for (int f = 0; f < 90 && anim.isActive(); ++f) {
        anim.step(1.0 / 60.0);
    }
    QVERIFY(!anim.isActive());
    QCOMPARE(anim.transformFor(12).opacityBoost, 0.0);
}

void TestSpringAndCanvas::testToolSelectionAutoSwitchesLayer()
{
    CanvasView canvas;
    QSignalSpy layerSpy(&canvas, &CanvasView::layerChanged);
    QSignalSpy toolSpy(&canvas, &CanvasView::toolChanged);

    QCOMPARE(canvas.activeLayer(), ActiveLayer::Chunks);

    canvas.setActiveTool(EditorTool::MarkupPencil);
    QCOMPARE(canvas.activeLayer(), ActiveLayer::Markup);
    QCOMPARE(canvas.activeTool(), EditorTool::MarkupPencil);
    QCOMPARE(layerSpy.count(), 1);
    QCOMPARE(toolSpy.count(), 1);

    canvas.setActiveTool(EditorTool::MarkupBadge);
    QCOMPARE(canvas.activeLayer(), ActiveLayer::Markup);
    QCOMPARE(layerSpy.count(), 1);

    canvas.setActiveTool(EditorTool::SliceH);
    QCOMPARE(canvas.activeLayer(), ActiveLayer::Chunks);
    QCOMPARE(canvas.activeTool(), EditorTool::SliceH);
    QCOMPARE(layerSpy.count(), 2);

    canvas.setActiveTool(EditorTool::MarkupEraser);
    QCOMPARE(canvas.activeLayer(), ActiveLayer::Markup);

    canvas.setActiveTool(EditorTool::AiSlot);
    QCOMPARE(canvas.activeLayer(), ActiveLayer::Chunks);
}

void TestSpringAndCanvas::testMarkupLayerIsolationNeverMovesChunks()
{
    const QSize imgSize(400, 300);
    const QImage src = makeTestImage(imgSize);
    DocumentState state;
    state.slicedPhase = true;
    state.sliceGraph = SliceGraph(imgSize);
    state.chunks.applyFromFaces(src, {QRect(0, 0, 200, 150), QRect(200, 0, 200, 150)});

    QUndoStack undoStack;
    OmarchyTheme theme;
    AppConfig cfg;
    KeybindManager keybinds;

    CanvasView canvas;
    canvas.resize(800, 600);
    canvas.bindState(&state, &undoStack, &src, &theme, &cfg, &keybinds);
    canvas.zoom100();

    const QVector<Chunk> chunksBefore = state.chunks.chunks();
    const int firstChunkId = chunksBefore.first().id;
    canvas.selectChunks({firstChunkId});

    canvas.setActiveTool(EditorTool::MarkupPencil);
    QCOMPARE(canvas.activeLayer(), ActiveLayer::Markup);

    const QPoint p1 = canvas.canvasToWidget(QPointF(40.0, 40.0)).toPoint();
    const QPoint p2 = canvas.canvasToWidget(QPointF(140.0, 90.0)).toPoint();

    QTest::mousePress(&canvas, Qt::LeftButton, Qt::NoModifier, p1);
    QTest::mouseMove(&canvas, p2);
    QTest::mouseRelease(&canvas, Qt::LeftButton, Qt::NoModifier, p2);

    QCOMPARE(state.markup.items().size(), 1);
    QCOMPARE(state.markup.items().first().kind, MarkupKind::Pencil);
    QCOMPARE(state.chunks.chunks(), chunksBefore);

    // Arrow key while in Markup layer must never mutate chunks.
    QVERIFY(!canvas.executeAction(ActionId::MoveRight));
    QCOMPARE(state.chunks.chunks(), chunksBefore);
}

void TestSpringAndCanvas::testAiSlotClampAcrossChunkBoundary()
{
    const QSize imgSize(800, 400);
    const QImage src = makeTestImage(imgSize);

    ChunkModel model;
    model.applyFromFaces(src, {QRect(0, 0, 300, 60), QRect(400, 0, 200, 200)});
    const int chunkAId = model.chunks().first().id;

    // Drag starting inside chunk (0,0,300x60) and ending outside at (350,120).
    int targetId = -999;
    const QRect clampedInChunk =
        CanvasView::clampAiSlotRect(model, QPoint(100, 15), QPoint(350, 120), &targetId);
    QCOMPARE(targetId, chunkAId);
    QVERIFY(QRect(0, 0, 300, 60).contains(clampedInChunk));
    QCOMPARE(clampedInChunk, QRect(100, 15, 200, 45));

    // Drag starting in empty space (320, 20) toward chunk at (400, 0, 200x200) clamps outside chunks.
    int emptyTargetId = 999;
    const QRect clampedEmpty =
        CanvasView::clampAiSlotRect(model, QPoint(320, 20), QPoint(480, 140), &emptyTargetId);
    QCOMPARE(emptyTargetId, -1);
    QVERIFY(!clampedEmpty.isEmpty());
    for (const Chunk& c : model.chunks()) {
        if (!c.staged && !c.ghosted) {
            QVERIFY(!ChunkModel::rectsOverlap(clampedEmpty, c.rect()));
        }
    }
    QCOMPARE(clampedEmpty, QRect(320, 20, 80, 120));

    // Dragging via CanvasView AiSlot across chunk edge emits clamped localSubRect.
    DocumentState state;
    state.slicedPhase = true;
    state.chunks = model;
    QUndoStack undoStack;
    OmarchyTheme theme;
    AppConfig cfg;
    KeybindManager keybinds;

    CanvasView canvas;
    canvas.resize(900, 500);
    canvas.bindState(&state, &undoStack, &src, &theme, &cfg, &keybinds);
    canvas.zoom100();
    canvas.setActiveTool(EditorTool::AiSlot);

    QSignalSpy aiSpy(&canvas, &CanvasView::aiPromptRequested);
    const QPoint startW = canvas.canvasToWidget(QPointF(100.0, 15.0)).toPoint();
    const QPoint endW = canvas.canvasToWidget(QPointF(350.0, 120.0)).toPoint();
    QTest::mousePress(&canvas, Qt::LeftButton, Qt::NoModifier, startW);
    QTest::mouseMove(&canvas, endW);
    QTest::mouseRelease(&canvas, Qt::LeftButton, Qt::NoModifier, endW);

    QCOMPARE(aiSpy.count(), 1);
    const QList<QVariant> args = aiSpy.takeFirst();
    QCOMPARE(args.at(0).toInt(), chunkAId);
    const QRect emittedCanvasRect = args.at(1).toRect();
    const QRect emittedSubRect = args.at(2).toRect();
    QVERIFY(QRect(0, 0, 300, 60).contains(emittedCanvasRect));
    QCOMPARE(emittedSubRect, emittedCanvasRect);
}

void TestSpringAndCanvas::testTallCanvasZoomAndScrollBounds()
{
    const QSize tallSize(1440, 12000);
    const QImage tallImg = makeTestImage(tallSize);
    DocumentState state;
    state.sliceGraph = SliceGraph(tallSize);

    QUndoStack undoStack;
    OmarchyTheme theme;
    AppConfig cfg;
    KeybindManager keybinds;

    CanvasView canvas;
    canvas.resize(1000, 700);
    canvas.bindState(&state, &undoStack, &tallImg, &theme, &cfg, &keybinds);

    canvas.zoomFit();
    const qreal fitZoom = canvas.zoomFactor();
    QVERIFY(std::isfinite(fitZoom));
    QVERIFY(fitZoom > 0.0);
    QVERIFY(fitZoom < 1.0);

    // Coordinate transform round-trips cleanly at extreme tall zoom.
    const QPointF sampleCanvas(720.0, 9500.0);
    const QPointF widgetPt = canvas.canvasToWidget(sampleCanvas);
    const QPointF roundTrip = canvas.widgetToCanvas(widgetPt);
    QVERIFY(qAbs(roundTrip.x() - sampleCanvas.x()) < 1e-4);
    QVERIFY(qAbs(roundTrip.y() - sampleCanvas.y()) < 1e-4);

    canvas.zoom100();
    QCOMPARE(canvas.zoomFactor(), 1.0);

    // Plain wheel scrolls vertically on tall image without changing zoomFactor().
    const QPointF beforeScrollWidget = canvas.canvasToWidget(QPointF(0.0, 0.0));
    QWheelEvent scrollEvent(QPointF(500.0, 350.0),
                            QPointF(500.0, 350.0),
                            QPoint(0, 0),
                            QPoint(0, -120),
                            Qt::NoButton,
                            Qt::NoModifier,
                            Qt::NoScrollPhase,
                            false);
    QCoreApplication::sendEvent(&canvas, &scrollEvent);
    QCOMPARE(canvas.zoomFactor(), 1.0);
    const QPointF afterScrollWidget = canvas.canvasToWidget(QPointF(0.0, 0.0));
    QVERIFY(afterScrollWidget.y() < beforeScrollWidget.y());

    // Ctrl+Wheel zooms smoothly toward cursor.
    QWheelEvent zoomEvent(QPointF(500.0, 350.0),
                          QPointF(500.0, 350.0),
                          QPoint(0, 0),
                          QPoint(0, 120),
                          Qt::NoButton,
                          Qt::ControlModifier,
                          Qt::NoScrollPhase,
                          false);
    QCoreApplication::sendEvent(&canvas, &zoomEvent);
    QVERIFY(canvas.zoomFactor() > 1.0);
    QVERIFY(std::isfinite(canvas.zoomFactor()));

    // Offscreen paint succeeds cleanly on 1440x12000 image.
    const QPixmap rendered = canvas.grab();
    QVERIFY(!rendered.isNull());
}

void TestSpringAndCanvas::testTwoPhaseSliceApplyReSplitAndVariantPill()
{
    const QSize imgSize(400, 300);
    const QImage src = makeTestImage(imgSize);
    DocumentState state;
    state.sliceGraph = SliceGraph(imgSize);

    QUndoStack undoStack;
    OmarchyTheme theme;
    AppConfig cfg;
    KeybindManager keybinds;

    CanvasView canvas;
    canvas.resize(800, 600);
    canvas.show();
    QVERIFY(QTest::qWaitForWindowActive(&canvas, 1000) || canvas.isVisible());
    canvas.bindState(&state, &undoStack, &src, &theme, &cfg, &keybinds);
    canvas.zoom100();

    // Hover inside image and press H & V via executeAction -> drops cuts in Phase 1 immediately!
    const QPoint hoverW = canvas.canvasToWidget(QPointF(180.0, 140.0)).toPoint();
    QMouseEvent hoverEv(QEvent::MouseMove,
                        QPointF(hoverW),
                        canvas.mapToGlobal(QPointF(hoverW)),
                        Qt::NoButton,
                        Qt::NoButton,
                        Qt::NoModifier);
    QCoreApplication::sendEvent(&canvas, &hoverEv);
    QVERIFY(canvas.executeAction(ActionId::SliceH));
    QVERIFY(canvas.executeAction(ActionId::SliceV));
    QCOMPARE(state.sliceGraph.atomicSegments().size(), 4);
    QCOMPARE(state.slicedPhase, false);

    // ApplyCuts transitions to Phase 2 with 4 chunks.
    QVERIFY(canvas.executeAction(ActionId::ApplyCuts));
    QCOMPARE(state.slicedPhase, true);
    QCOMPARE(state.chunks.chunks().size(), 4);
    QCOMPARE(canvas.activeTool(), EditorTool::SelectMove);

    // In Phase 2, SliceH switches to Re-Split preview WITHOUT immediately splitting on keypress.
    QVERIFY(canvas.executeAction(ActionId::SliceH));
    QCOMPARE(state.chunks.chunks().size(), 4);
    QCOMPARE(canvas.activeTool(), EditorTool::SliceH);

    // Add second variant to chunk 1 and verify variant cycling via executeAction.
    const int c1 = state.chunks.chunks().first().id;
    ChunkVariant v1;
    v1.id = QStringLiteral("v1");
    v1.image = makeTestImage(state.chunks.find(c1)->size, QColor(0x7a, 0xa2, 0xf7));
    QVERIFY(state.chunks.appendChunkVariant(c1, v1));
    canvas.notifyExternalDocumentChange();
    canvas.selectChunks({c1});
    QCOMPARE(state.chunks.find(c1)->activeVariant, 1);

    QVERIFY(canvas.executeAction(ActionId::PrevVariant));
    QCOMPARE(state.chunks.find(c1)->activeVariant, 0);
    QVERIFY(canvas.executeAction(ActionId::NextVariant));
    QCOMPARE(state.chunks.find(c1)->activeVariant, 1);

    // Phase 2 Re-Split click splits chunk c1 cleanly into 2 chunks (4 -> 5).
    canvas.setActiveTool(EditorTool::SliceV);
    const QRect c1Rect = state.chunks.find(c1)->rect();
    const QPoint splitClickW =
        canvas.canvasToWidget(QPointF(c1Rect.center().x(), c1Rect.center().y())).toPoint();
    QTest::mouseClick(&canvas, Qt::LeftButton, Qt::NoModifier, splitClickW);
    QCOMPARE(state.chunks.chunks().size(), 5);

    // Undo back to 4 chunks, select c1 again so floating variant pill is visible, and click '+' & '◀'.
    QVERIFY(canvas.executeAction(ActionId::Undo));
    QCOMPARE(state.chunks.chunks().size(), 4);
    canvas.selectChunks({c1});
    const QPointF c1TopW = canvas.canvasToWidget(QPointF(state.chunks.find(c1)->pos));
    const qreal c1WidthW = state.chunks.find(c1)->size.width() * canvas.zoomFactor();
    const qreal pillX = std::clamp(c1TopW.x() + c1WidthW * 0.5 - 82.0, 8.0, canvas.width() - 172.0);
    const qreal pillY = std::clamp(c1TopW.y() - 36.0, 8.0, canvas.height() - 36.0);

    // Click '◀' in pill -> activeVariant becomes 0
    QTest::mouseClick(&canvas, Qt::LeftButton, Qt::NoModifier, QPoint(qRound(pillX + 14), qRound(pillY + 14)));
    QCOMPARE(state.chunks.find(c1)->activeVariant, 0);

    // Click '+' in pill -> emits aiPromptRequested(c1, c1.rect(), QRect())
    QSignalSpy regenSpy(&canvas, &CanvasView::aiPromptRequested);
    QTest::mouseClick(&canvas, Qt::LeftButton, Qt::NoModifier, QPoint(qRound(pillX + 148), qRound(pillY + 14)));
    QCOMPARE(regenSpy.count(), 1);
    QCOMPARE(regenSpy.first().at(0).toInt(), c1);
    QCOMPARE(regenSpy.first().at(1).toRect(), state.chunks.find(c1)->rect());
    QCOMPARE(regenSpy.first().at(2).toRect(), QRect());
}

void TestSpringAndCanvas::testSliceLineDragEraserAiHoleClickAndMarkupTools()
{
    const QSize imgSize(400, 300);
    const QImage src = makeTestImage(imgSize);
    DocumentState state;
    state.sliceGraph = SliceGraph(imgSize);

    QUndoStack undoStack;
    OmarchyTheme theme;
    AppConfig cfg;
    KeybindManager keybinds;

    CanvasView canvas;
    canvas.resize(800, 600);
    canvas.show();
    canvas.bindState(&state, &undoStack, &src, &theme, &cfg, &keybinds);
    canvas.zoom100();

    // Add H cut at y=100 and V cut at x=200 (4 atomic segments).
    QVERIFY(state.sliceGraph.addCut(CutOrientation::Horizontal, QPoint(100, 100), CutMode::Cull));
    QVERIFY(state.sliceGraph.addCut(CutOrientation::Vertical, QPoint(200, 100), CutMode::Cull));
    QCOMPARE(state.sliceGraph.atomicSegments().size(), 4);

    // Drag the horizontal cut line from y=100 to y=140 using SelectMove.
    canvas.setActiveTool(EditorTool::SelectMove);
    const QPoint hLineStartW = canvas.canvasToWidget(QPointF(80.0, 100.0)).toPoint();
    const QPoint hLineEndW = canvas.canvasToWidget(QPointF(80.0, 140.0)).toPoint();
    QTest::mousePress(&canvas, Qt::LeftButton, Qt::NoModifier, hLineStartW);
    QTest::mouseMove(&canvas, hLineEndW);
    QTest::mouseRelease(&canvas, Qt::LeftButton, Qt::NoModifier, hLineEndW);

    bool foundMovedH = false;
    for (const CutSegment& seg : state.sliceGraph.atomicSegments()) {
        if (seg.orientation == CutOrientation::Horizontal && seg.coord == 140) {
            foundMovedH = true;
        }
    }
    QVERIFY(foundMovedH);

    // SliceEraser: click left atomic segment at (100, 140) -> removes only 1 segment (3 left).
    canvas.setActiveTool(EditorTool::SliceEraser);
    QTest::mouseClick(&canvas, Qt::LeftButton, Qt::NoModifier, hLineEndW);
    QCOMPARE(state.sliceGraph.atomicSegments().size(), 3);

    // Apply slices (left half 1 face + right half split into 2 faces = 3 chunks).
    // Delete chunk #1 (0,0,200x300) -> leaves 2 chunks and creates hole (0,0,200x300).
    QVERIFY(canvas.executeAction(ActionId::ApplyCuts));
    QCOMPARE(state.chunks.chunks().size(), 3);
    const int leftChunkId = state.chunks.chunks().first().id;
    QCOMPARE(state.chunks.find(leftChunkId)->rect(), QRect(0, 0, 200, 300));
    canvas.selectChunks({leftChunkId});
    QVERIFY(canvas.executeAction(ActionId::DeleteChunk));
    QCOMPARE(state.chunks.chunks().size(), 2);

    // AiSlot: click inside detected empty hole -> emits aiPromptRequested(-1, holeRect, QRect()).
    canvas.setActiveTool(EditorTool::AiSlot);
    QSignalSpy holeAiSpy(&canvas, &CanvasView::aiPromptRequested);
    const QPoint holeW = canvas.canvasToWidget(QPointF(80.0, 120.0)).toPoint();
    QTest::mouseClick(&canvas, Qt::LeftButton, Qt::NoModifier, holeW);
    QCOMPARE(holeAiSpy.count(), 1);
    QCOMPARE(holeAiSpy.first().at(0).toInt(), -1);
    QCOMPARE(holeAiSpy.first().at(1).toRect(), QRect(0, 0, 200, 300));
    QCOMPARE(holeAiSpy.first().at(2).toRect(), QRect());

    // MarkupBadge & MarkupSelect + DeleteChunk in Markup layer never touches remaining chunk.
    const QVector<Chunk> chunksSnapshot = state.chunks.chunks();
    canvas.setActiveTool(EditorTool::MarkupBadge);
    const QPoint badgeW = canvas.canvasToWidget(QPointF(260.0, 90.0)).toPoint();
    QTest::mouseClick(&canvas, Qt::LeftButton, Qt::NoModifier, badgeW);
    QCOMPARE(state.markup.items().size(), 1);
    QCOMPARE(state.markup.items().first().kind, MarkupKind::CalloutBadge);
    QCOMPARE(state.markup.items().first().badgeNumber, 1);

    canvas.setActiveTool(EditorTool::MarkupSelect);
    QTest::mouseClick(&canvas, Qt::LeftButton, Qt::NoModifier, badgeW);
    QVERIFY(canvas.executeAction(ActionId::DeleteChunk));
    QCOMPARE(state.markup.items().size(), 0);
    QCOMPARE(state.chunks.chunks(), chunksSnapshot);

    // Diff outlines + AI busy shimmer paint cleanly offscreen and stop when cleared.
    canvas.setShowDiffOutlines(true);
    canvas.setAiBusyRect(QRect(0, 0, 200, 300));
    QVERIFY(!canvas.grab().isNull());
    canvas.setAiBusyRect(std::nullopt);
}

void TestSpringAndCanvas::testGroupedResetChunkPreservesNonOverlapAndUnghostsOnlyWhenAllFree()
{
    const QSize imgSize(400, 300);
    const QImage src = makeTestImage(imgSize);
    DocumentState state;
    state.slicedPhase = true;
    state.sliceGraph = SliceGraph(imgSize);
    state.chunks.applyFromFaces(src,
                                {QRect(0, 0, 100, 100),
                                 QRect(100, 0, 100, 100),
                                 QRect(200, 0, 100, 100)});

    const int idA = state.chunks.chunks()[0].id;
    const int idB = state.chunks.chunks()[1].id;
    const int idC = state.chunks.chunks()[2].id;

    // Move A and B down and group them; move C onto A's original slot (0,0), leaving B's slot (100,0) free.
    QVERIFY(state.chunks.applyPositions({{idA, QPoint(0, 120)},
                                       {idB, QPoint(100, 120)},
                                       {idC, QPoint(0, 0)}}));
    QVERIFY(state.chunks.groupChunks({idA, idB}) > 0);
    QVERIFY(!state.chunks.hasNonGhostOverlap());

    QUndoStack undoStack;
    OmarchyTheme theme;
    AppConfig cfg;
    KeybindManager keybinds;

    CanvasView canvas;
    canvas.resize(800, 600);
    canvas.bindState(&state, &undoStack, &src, &theme, &cfg, &keybinds);
    canvas.selectChunks({idA, idB});

    // ResetChunk: A's original slot is occupied by C while B's is free -> entire group must stay ghosted!
    QVERIFY(canvas.executeAction(ActionId::ResetChunk));
    QCOMPARE(state.chunks.find(idA)->pos, QPoint(0, 0));
    QCOMPARE(state.chunks.find(idB)->pos, QPoint(100, 0));
    QVERIFY(state.chunks.find(idA)->ghosted);
    QVERIFY(state.chunks.find(idB)->ghosted);
    QVERIFY(!state.chunks.hasNonGhostOverlap());

    // Delete C to free (0,0) and reset again -> entire group clears non-overlap and unghosts cleanly.
    QVERIFY(state.chunks.deleteChunks({idC}));
    canvas.notifyExternalDocumentChange();
    QVERIFY(canvas.executeAction(ActionId::ResetChunk));
    QVERIFY(!state.chunks.find(idA)->ghosted);
    QVERIFY(!state.chunks.find(idB)->ghosted);
    QVERIFY(!state.chunks.hasNonGhostOverlap());
}

void TestSpringAndCanvas::testNotifyExternalDocumentChangeExpandsGroupSelection()
{
    const QSize imgSize(300, 200);
    const QImage src = makeTestImage(imgSize);
    DocumentState state;
    state.slicedPhase = true;
    state.chunks.applyFromFaces(src, {QRect(0, 0, 100, 100), QRect(100, 0, 100, 100)});
    const int idA = state.chunks.chunks()[0].id;
    const int idB = state.chunks.chunks()[1].id;

    QUndoStack undoStack;
    OmarchyTheme theme;
    AppConfig cfg;
    KeybindManager keybinds;

    CanvasView canvas;
    canvas.resize(600, 400);
    canvas.bindState(&state, &undoStack, &src, &theme, &cfg, &keybinds);

    canvas.selectChunks({idA, idB});
    QVERIFY(canvas.executeAction(ActionId::GroupChunks));
    QCOMPARE(state.chunks.find(idA)->groupId, state.chunks.find(idB)->groupId);
    QVERIFY(state.chunks.find(idA)->groupId > 0);

    // Undo grouping -> select only A -> Redo grouping externally -> notifyExternalDocumentChange must expand selection to {A, B}.
    undoStack.undo();
    QCOMPARE(state.chunks.find(idA)->groupId, 0);
    canvas.notifyExternalDocumentChange();
    canvas.selectChunks({idA});
    QCOMPARE(canvas.selectedChunkIds(), QVector<int>{idA});

    QSignalSpy selSpy(&canvas, &CanvasView::selectionChanged);
    undoStack.redo();
    canvas.notifyExternalDocumentChange();
    QCOMPARE(canvas.selectedChunkIds().size(), 2);
    QVERIFY(canvas.selectedChunkIds().contains(idA));
    QVERIFY(canvas.selectedChunkIds().contains(idB));
    QCOMPARE(selSpy.count(), 1);
}

void TestSpringAndCanvas::testSliceLineDragBackToOriginRestoresExactGraph()
{
    const QSize imgSize(400, 300);
    const QImage src = makeTestImage(imgSize);
    DocumentState state;
    state.sliceGraph = SliceGraph(imgSize);
    QVERIFY(state.sliceGraph.addCut(CutOrientation::Horizontal, QPoint(100, 100), CutMode::Cull));

    QUndoStack undoStack;
    OmarchyTheme theme;
    AppConfig cfg;
    KeybindManager keybinds;

    CanvasView canvas;
    canvas.resize(800, 600);
    canvas.show();
    canvas.bindState(&state, &undoStack, &src, &theme, &cfg, &keybinds);
    canvas.zoom100();
    canvas.setActiveTool(EditorTool::SelectMove);

    const QPoint pStartW = canvas.canvasToWidget(QPointF(80.0, 100.0)).toPoint();
    const QPoint pAwayW = canvas.canvasToWidget(QPointF(80.0, 132.0)).toPoint();
    QTest::mousePress(&canvas, Qt::LeftButton, Qt::NoModifier, pStartW);
    QTest::mouseMove(&canvas, pAwayW);
    QTest::mouseMove(&canvas, pStartW);
    QTest::mouseRelease(&canvas, Qt::LeftButton, Qt::NoModifier, pStartW);

    QCOMPARE(state.sliceGraph.atomicSegments().size(), 1);
    QCOMPARE(state.sliceGraph.atomicSegments().first().coord, 100);
    QCOMPARE(undoStack.count(), 0);
}

void TestSpringAndCanvas::testChunkDragAndRippleDragReleaseDoNotJumpBackwards()
{
    const QSize imgSize(500, 400);
    const QImage src = makeTestImage(imgSize);
    DocumentState state;
    state.slicedPhase = true;
    state.chunks.applyFromFaces(src,
                                {QRect(0, 0, 100, 100),
                                 QRect(150, 0, 100, 100)});
    const int idA = state.chunks.chunks()[0].id;
    const int idB = state.chunks.chunks()[1].id;

    QUndoStack undoStack;
    OmarchyTheme theme;
    AppConfig cfg;
    KeybindManager keybinds;

    CanvasView canvas;
    canvas.resize(800, 600);
    canvas.show();
    canvas.bindState(&state, &undoStack, &src, &theme, &cfg, &keybinds);
    canvas.zoom100();

    // Drag A past B's left edge so raw cursor overlaps B while snap/collision clamps A flush at x=50.
    // Release must NOT jump A into B (offset must stay zero).
    canvas.setActiveTool(EditorTool::SelectMove);
    const QPoint dragStartW = canvas.canvasToWidget(QPointF(50.0, 50.0)).toPoint();
    const QPoint dragOverlapW = canvas.canvasToWidget(QPointF(170.0, 50.0)).toPoint();
    QTest::mousePress(&canvas, Qt::LeftButton, Qt::NoModifier, dragStartW);
    QTest::mouseMove(&canvas, dragOverlapW);
    QTest::mouseRelease(&canvas, Qt::LeftButton, Qt::NoModifier, dragOverlapW);

    QCOMPARE(state.chunks.find(idA)->pos, QPoint(50, 0));
    QVERIFY(!state.chunks.hasNonGhostOverlap());
    QCOMPARE(canvas.animator()->transformFor(idA).offset, QPointF(0.0, 0.0));

    // RippleDrag down by 80px and release -> chunks already rendered at +80px must NOT jump back to y=0.
    canvas.setActiveTool(EditorTool::RippleH);
    const QPoint ripStartW = canvas.canvasToWidget(QPointF(50.0, 0.0)).toPoint();
    const QPoint ripEndW = canvas.canvasToWidget(QPointF(50.0, 80.0)).toPoint();
    QTest::mousePress(&canvas, Qt::LeftButton, Qt::NoModifier, ripStartW);
    QTest::mouseMove(&canvas, ripEndW);
    QTest::mouseRelease(&canvas, Qt::LeftButton, Qt::NoModifier, ripEndW);

    QCOMPARE(state.chunks.find(idA)->pos, QPoint(50, 80));
    QCOMPARE(state.chunks.find(idB)->pos, QPoint(150, 80));
    QCOMPARE(canvas.animator()->transformFor(idA).offset, QPointF(0.0, 0.0));
    QCOMPARE(canvas.animator()->transformFor(idB).offset, QPointF(0.0, 0.0));
}

void TestSpringAndCanvas::testSliceEraserDoubleClickRemovesFullLineInSingleUndoStep()
{
    const QSize imgSize(400, 300);
    const QImage src = makeTestImage(imgSize);
    DocumentState state;
    state.sliceGraph = SliceGraph(imgSize);
    QVERIFY(state.sliceGraph.addCut(CutOrientation::Horizontal, QPoint(100, 100), CutMode::Cull));
    QVERIFY(state.sliceGraph.addCut(CutOrientation::Vertical, QPoint(200, 100), CutMode::Cull));
    QCOMPARE(state.sliceGraph.atomicSegments().size(), 4);

    QUndoStack undoStack;
    OmarchyTheme theme;
    AppConfig cfg;
    KeybindManager keybinds;

    CanvasView canvas;
    canvas.resize(800, 600);
    canvas.show();
    canvas.bindState(&state, &undoStack, &src, &theme, &cfg, &keybinds);
    canvas.zoom100();
    canvas.setActiveTool(EditorTool::SliceEraser);

    // Real double-click (press+release+dclick+release) on left horizontal segment removes entire H line.
    const QPoint leftHPosW = canvas.canvasToWidget(QPointF(100.0, 100.0)).toPoint();
    QTest::mouseDClick(&canvas, Qt::LeftButton, Qt::NoModifier, leftHPosW);

    QCOMPARE(state.sliceGraph.atomicSegments().size(), 1);
    QCOMPARE(state.sliceGraph.atomicSegments().first().orientation, CutOrientation::Vertical);
    QCOMPARE(state.sliceGraph.atomicSegments().first().coord, 200);
    QCOMPARE(undoStack.count(), 1);

    // One undo restores the entire H line (all 4 segments).
    undoStack.undo();
    QCOMPARE(state.sliceGraph.atomicSegments().size(), 4);
}

void TestSpringAndCanvas::testPhase1OutOfBoundsClickDoesNotDropEdgeSlice()
{
    const QSize imgSize(400, 300);
    const QImage src = makeTestImage(imgSize);
    DocumentState state;
    state.sliceGraph = SliceGraph(imgSize);

    QUndoStack undoStack;
    OmarchyTheme theme;
    AppConfig cfg;
    KeybindManager keybinds;

    CanvasView canvas;
    canvas.resize(800, 600);
    canvas.show();
    canvas.bindState(&state, &undoStack, &src, &theme, &cfg, &keybinds);
    canvas.zoom100();

    canvas.setActiveTool(EditorTool::SliceH);
    QTest::mouseClick(&canvas,
                      Qt::LeftButton,
                      Qt::NoModifier,
                      canvas.canvasToWidget(QPointF(-20.0, 50.0)).toPoint());
    QTest::mouseClick(&canvas,
                      Qt::LeftButton,
                      Qt::NoModifier,
                      canvas.canvasToWidget(QPointF(440.0, 50.0)).toPoint());
    QCOMPARE(state.sliceGraph.atomicSegments().size(), 0);

    canvas.setActiveTool(EditorTool::SliceV);
    QTest::mouseClick(&canvas,
                      Qt::LeftButton,
                      Qt::NoModifier,
                      canvas.canvasToWidget(QPointF(150.0, -15.0)).toPoint());
    QTest::mouseClick(&canvas,
                      Qt::LeftButton,
                      Qt::NoModifier,
                      canvas.canvasToWidget(QPointF(150.0, 340.0)).toPoint());
    QCOMPARE(state.sliceGraph.atomicSegments().size(), 0);
}

QTEST_MAIN(TestSpringAndCanvas)
#include "test_spring_and_canvas.moc"
