#include <QtTest/QtTest>

#include <QColor>
#include <QCryptographicHash>
#include <QImage>
#include <QJsonObject>
#include <QLine>
#include <QMap>
#include <QRect>
#include <QSize>
#include <QVector>

#include "core/ChunkModel.h"
#include "core/LayoutPhysics.h"
#include "core/SliceGraph.h"

namespace {

QImage makeGradientImage(QSize size)
{
    QImage img(size, QImage::Format_ARGB32);
    for (int y = 0; y < size.height(); ++y) {
        for (int x = 0; x < size.width(); ++x) {
            const int r = (x * 7 + 13) & 0xff;
            const int g = (y * 11 + 29) & 0xff;
            const int b = ((x + y) * 5 + 71) & 0xff;
            img.setPixelColor(x, y, QColor(r, g, b, 255));
        }
    }
    return img;
}

QImage makeSolidImage(QSize size, QColor color)
{
    QImage img(size, QImage::Format_ARGB32);
    img.fill(color);
    return img;
}

bool applyMove(ChunkModel& model, const MoveResult& res)
{
    if (res.outcome != MoveOutcome::Moved && res.outcome != MoveOutcome::SnappedToBorder) {
        return false;
    }
    return model.applyPositions(res.newPositions);
}

int findChunkAtOriginal(const ChunkModel& model, QRect orig)
{
    for (const Chunk& c : model.chunks()) {
        if (c.originalRect == orig) {
            return c.id;
        }
    }
    return -1;
}

} // namespace

class TestChunkPhysics : public QObject {
    Q_OBJECT

private slots:
    void testSlideIntoOpenSpaceSnapsFlush();
    void testLeapOverBlockingChunkLeavesNeighborsUntouched();
    void testMismatchedSizesAndPinnedWalls();
    void testShiftSwapAndCollisionRejection();
    void testGhostOverlapAndUnghostSnap();
    void testRigidGroupLeap();
    void testEdgeAlignCycle();
    void testRippleBandOpenAndCollapseWithPin();
    void testReSplitAndWeld();
    void testVariantsPreserveV0AndCycle();
    void testStageDuplicateDeleteOpacityResetSnapAndJson();
};

void TestChunkPhysics::testSlideIntoOpenSpaceSnapsFlush()
{
    ChunkModel model;
    const QSize frame(400, 300);
    const QImage src = makeGradientImage(frame);
    model.applyFromFaces(src, {QRect(0, 0, 100, 100), QRect(240, 0, 100, 100)});

    const int idA = findChunkAtOriginal(model, QRect(0, 0, 100, 100));
    const int idB = findChunkAtOriginal(model, QRect(240, 0, 100, 100));
    QVERIFY(idA > 0 && idB > 0);
    QVERIFY(!model.hasNonGhostOverlap());

    const MoveResult slideRight =
        LayoutPhysics::slideOrLeap(model, {idA}, Direction::Right, frame);
    QCOMPARE(slideRight.outcome, MoveOutcome::Moved);
    QVERIFY(applyMove(model, slideRight));

    const Chunk* a = model.find(idA);
    const Chunk* b = model.find(idB);
    QVERIFY(a != nullptr && b != nullptr);
    QCOMPARE(a->pos, QPoint(140, 0));
    QCOMPARE(a->rect().right() + 1, b->rect().left());
    QCOMPARE(a->rect().x() + a->rect().width(), b->rect().x());
    QVERIFY(!model.hasNonGhostOverlap());

    // Slide B right into the frame border at x=400 -> SnappedToBorder at x=300
    const MoveResult snapBorder =
        LayoutPhysics::slideOrLeap(model, {idB}, Direction::Right, frame);
    QCOMPARE(snapBorder.outcome, MoveOutcome::SnappedToBorder);
    QVERIFY(applyMove(model, snapBorder));
    QCOMPARE(model.find(idB)->pos, QPoint(300, 0));

    // Slide B right past border -> openStridePx = 64
    const MoveResult strideRight =
        LayoutPhysics::slideOrLeap(model, {idB}, Direction::Right, frame, 64);
    QCOMPARE(strideRight.outcome, MoveOutcome::Moved);
    QVERIFY(applyMove(model, strideRight));
    QCOMPARE(model.find(idB)->pos, QPoint(364, 0));

    // Slide B back left -> snaps back inside frame right border at x=300
    const MoveResult backToBorder =
        LayoutPhysics::slideOrLeap(model, {idB}, Direction::Left, frame, 64);
    QCOMPARE(backToBorder.outcome, MoveOutcome::SnappedToBorder);
    QVERIFY(applyMove(model, backToBorder));
    QCOMPARE(model.find(idB)->pos, QPoint(300, 0));
    QVERIFY(!model.hasNonGhostOverlap());
}

void TestChunkPhysics::testLeapOverBlockingChunkLeavesNeighborsUntouched()
{
    ChunkModel model;
    const QSize frame(220, 100);
    const QImage src = makeGradientImage(frame);
    model.applyFromFaces(src, {QRect(0, 0, 100, 100), QRect(100, 0, 120, 100)});

    const int idA = findChunkAtOriginal(model, QRect(0, 0, 100, 100));
    const int idB = findChunkAtOriginal(model, QRect(100, 0, 120, 100));
    QVERIFY(idA > 0 && idB > 0);

    const MoveResult leap =
        LayoutPhysics::slideOrLeap(model, {idA}, Direction::Right, frame);
    QCOMPARE(leap.outcome, MoveOutcome::Moved);
    QVERIFY(applyMove(model, leap));

    QCOMPARE(model.find(idA)->pos, QPoint(220, 0));
    QCOMPARE(model.find(idB)->pos, QPoint(100, 0));
    QVERIFY(!model.hasNonGhostOverlap());

    const QVector<QRect> holes = model.detectEmptyHoles(frame);
    QCOMPARE(holes, QVector<QRect>{QRect(0, 0, 100, 100)});

    // Leap back Left over B -> returns to (0, 0) flush with B
    const MoveResult leapBack =
        LayoutPhysics::slideOrLeap(model, {idA}, Direction::Left, frame);
    QCOMPARE(leapBack.outcome, MoveOutcome::Moved);
    QVERIFY(applyMove(model, leapBack));
    QCOMPARE(model.find(idA)->pos, QPoint(0, 0));
    QVERIFY(model.detectEmptyHoles(frame).isEmpty());
}

void TestChunkPhysics::testMismatchedSizesAndPinnedWalls()
{
    ChunkModel model;
    const QSize frame(400, 280);
    const QImage src = makeGradientImage(frame);
    const QRect rHeader(0, 0, 400, 80);
    const QRect rSidebar(0, 80, 150, 200);
    const QRect rPanel(150, 80, 250, 200);
    model.applyFromFaces(src, {rHeader, rSidebar, rPanel});

    const int idHeader = findChunkAtOriginal(model, rHeader);
    const int idSidebar = findChunkAtOriginal(model, rSidebar);
    const int idPanel = findChunkAtOriginal(model, rPanel);
    QVERIFY(idHeader > 0 && idSidebar > 0 && idPanel > 0);

    model.setPinned({idSidebar}, true);
    QVERIFY(model.find(idSidebar)->pinned);

    // Pinned sidebar refuses slideOrLeap in all 4 directions.
    for (Direction dir : {Direction::Left, Direction::Right, Direction::Up, Direction::Down}) {
        const MoveResult pinnedRes =
            LayoutPhysics::slideOrLeap(model, {idSidebar}, dir, frame);
        QCOMPARE(pinnedRes.outcome, MoveOutcome::BlockedByPin);
        QVERIFY(pinnedRes.blockerIds.contains(idSidebar));
        QCOMPARE(model.find(idSidebar)->pos, QPoint(0, 80));
        QVERIFY(!model.hasNonGhostOverlap());
    }

    // swapAdjacent from panel toward pinned sidebar returns BlockedByPin.
    const MoveResult swapPinned =
        LayoutPhysics::swapAdjacent(model, idPanel, Direction::Left);
    QCOMPARE(swapPinned.outcome, MoveOutcome::BlockedByPin);
    QVERIFY(swapPinned.blockerIds.contains(idSidebar));
    QCOMPARE(model.find(idSidebar)->pos, QPoint(0, 80));
    QCOMPARE(model.find(idPanel)->pos, QPoint(150, 80));

    // Wide header leaps Down over BOTH pinned sidebar and unpinned panel without disturbing either.
    const MoveResult headerDown =
        LayoutPhysics::slideOrLeap(model, {idHeader}, Direction::Down, frame);
    QCOMPARE(headerDown.outcome, MoveOutcome::Moved);
    QVERIFY(applyMove(model, headerDown));
    QCOMPARE(model.find(idHeader)->pos, QPoint(0, 280));
    QCOMPARE(model.find(idSidebar)->pos, QPoint(0, 80));
    QCOMPARE(model.find(idPanel)->pos, QPoint(150, 80));
    QVERIFY(!model.hasNonGhostOverlap());

    // Header leaps back Up over both to y=0.
    const MoveResult headerUp =
        LayoutPhysics::slideOrLeap(model, {idHeader}, Direction::Up, frame);
    QVERIFY(applyMove(model, headerUp));
    QCOMPARE(model.find(idHeader)->pos, QPoint(0, 0));
    QVERIFY(!model.hasNonGhostOverlap());

    // Panel leaps Left over pinned sidebar -> lands flush at x=-250, sidebar stays at (0, 80).
    const MoveResult panelLeft =
        LayoutPhysics::slideOrLeap(model, {idPanel}, Direction::Left, frame);
    QCOMPARE(panelLeft.outcome, MoveOutcome::Moved);
    QVERIFY(applyMove(model, panelLeft));
    QCOMPARE(model.find(idPanel)->pos, QPoint(-250, 80));
    QCOMPARE(model.find(idSidebar)->pos, QPoint(0, 80));
    QVERIFY(!model.hasNonGhostOverlap());

    // Panel leaps Right over pinned sidebar back to (150, 80).
    const MoveResult panelRight =
        LayoutPhysics::slideOrLeap(model, {idPanel}, Direction::Right, frame);
    QCOMPARE(panelRight.outcome, MoveOutcome::Moved);
    QVERIFY(applyMove(model, panelRight));
    QCOMPARE(model.find(idPanel)->pos, QPoint(150, 80));
    QCOMPARE(model.find(idSidebar)->pos, QPoint(0, 80));
    QVERIFY(!model.hasNonGhostOverlap());

    // Add a narrow piece below sidebar and test leaping around pinned wall in all 4 directions.
    const int idChip = model.addStandaloneAiChunk(
        QRect(0, 280, 90, 60),
        ChunkVariant{QStringLiteral("v0"), makeSolidImage(QSize(90, 60), Qt::cyan), {}, {}, {}, {}});
    QVERIFY(idChip > 0);
    QVERIFY(!model.hasNonGhostOverlap());

    // Chip leaps Up over pinned sidebar (0,80,150x200) + header (0,0,400x80) to y=-60.
    const MoveResult chipUp =
        LayoutPhysics::slideOrLeap(model, {idChip}, Direction::Up, frame);
    QCOMPARE(chipUp.outcome, MoveOutcome::Moved);
    QVERIFY(applyMove(model, chipUp));
    QCOMPARE(model.find(idChip)->pos, QPoint(0, -60));
    QCOMPARE(model.find(idSidebar)->pos, QPoint(0, 80));
    QVERIFY(!model.hasNonGhostOverlap());

    // Chip leaps Down back past header+sidebar+panel to y=280.
    const MoveResult chipDown =
        LayoutPhysics::slideOrLeap(model, {idChip}, Direction::Down, frame);
    QCOMPARE(chipDown.outcome, MoveOutcome::Moved);
    QVERIFY(applyMove(model, chipDown));
    QCOMPARE(model.find(idChip)->pos, QPoint(0, 280));
    QCOMPARE(model.find(idSidebar)->pos, QPoint(0, 80));
    QVERIFY(!model.hasNonGhostOverlap());
}

void TestChunkPhysics::testShiftSwapAndCollisionRejection()
{
    ChunkModel model;
    const QSize frame(300, 200);
    const QImage src = makeGradientImage(frame);
    const QRect rA(0, 0, 100, 80);
    const QRect rB(100, 0, 140, 80);
    model.applyFromFaces(src, {rA, rB});

    const int idA = findChunkAtOriginal(model, rA);
    const int idB = findChunkAtOriginal(model, rB);

    const MoveResult swapRight = LayoutPhysics::swapAdjacent(model, idA, Direction::Right);
    QCOMPARE(swapRight.outcome, MoveOutcome::Moved);
    QVERIFY(applyMove(model, swapRight));
    QCOMPARE(model.find(idB)->pos, QPoint(0, 0));
    QCOMPARE(model.find(idA)->pos, QPoint(140, 0));
    QVERIFY(!model.hasNonGhostOverlap());

    // Swap back Left.
    const MoveResult swapLeft = LayoutPhysics::swapAdjacent(model, idA, Direction::Left);
    QCOMPARE(swapLeft.outcome, MoveOutcome::Moved);
    QVERIFY(applyMove(model, swapLeft));
    QCOMPARE(model.find(idA)->pos, QPoint(0, 0));
    QCOMPARE(model.find(idB)->pos, QPoint(100, 0));

    // Now test taller chunk swapping into tight slot blocked by a third chunk.
    ChunkModel blockedModel;
    const QRect rTall(0, 0, 100, 120);
    const QRect rShort(100, 0, 100, 80);
    const QRect rBlocker(100, 80, 100, 80);
    blockedModel.applyFromFaces(makeGradientImage(QSize(200, 160)), {rTall, rShort, rBlocker});

    const int idTall = findChunkAtOriginal(blockedModel, rTall);
    const int idShort = findChunkAtOriginal(blockedModel, rShort);
    const int idBlocker = findChunkAtOriginal(blockedModel, rBlocker);

    const MoveResult blockedSwap =
        LayoutPhysics::swapAdjacent(blockedModel, idTall, Direction::Right);
    QCOMPARE(blockedSwap.outcome, MoveOutcome::BlockedByCollision);
    QVERIFY(blockedSwap.blockerIds.contains(idBlocker));
    QCOMPARE(blockedModel.find(idTall)->pos, QPoint(0, 0));
    QCOMPARE(blockedModel.find(idShort)->pos, QPoint(100, 0));
    QCOMPARE(blockedModel.find(idBlocker)->pos, QPoint(100, 80));
    QVERIFY(!blockedModel.hasNonGhostOverlap());
}

void TestChunkPhysics::testGhostOverlapAndUnghostSnap()
{
    ChunkModel model;
    const QSize frame(300, 200);
    model.applyFromFaces(makeGradientImage(frame),
                         {QRect(0, 0, 100, 100), QRect(100, 0, 100, 100)});

    const int idA = findChunkAtOriginal(model, QRect(0, 0, 100, 100));
    const int idB = findChunkAtOriginal(model, QRect(100, 0, 100, 100));

    // Ghost A and overlap B cleanly.
    model.setGhosted({idA}, true);
    QVERIFY(model.find(idA)->ghosted);
    QVERIFY(model.applyPositions({{idA, QPoint(80, 10)}}));
    QVERIFY(!model.hasNonGhostOverlap()); // A is ghosted so invariant holds!

    // Confirm hasNonGhostOverlap detects overlap if A wasn't ghosted.
    model.setGhosted({idA}, false);
    QVERIFY(model.hasNonGhostOverlap());
    model.setGhosted({idA}, true);

    const MoveResult unghostRes = LayoutPhysics::unghost(model, {idA}, frame, 14);
    QCOMPARE(unghostRes.outcome, MoveOutcome::Moved);
    QVERIFY(applyMove(model, unghostRes));
    model.setGhosted({idA}, false);
    QVERIFY(!model.hasNonGhostOverlap());

    // Nearest flush position from (80, 10) against B (100,0,100x100) is flush on B's left at x=0.
    const Chunk* a = model.find(idA);
    const Chunk* b = model.find(idB);
    QVERIFY(a != nullptr && b != nullptr);
    QVERIFY(a->rect().x() + a->rect().width() == b->rect().x()
            || a->rect().x() == b->rect().x() + b->rect().width()
            || a->rect().y() + a->rect().height() == b->rect().y()
            || a->rect().y() == b->rect().y() + b->rect().height());

    // Unghosting near another ghosted chunk must ignore the ghosted chunk (never snap to it)
    // and snap only to solid chunks / preserve !hasNonGhostOverlap().
    ChunkModel ghostSnapModel;
    const QSize snapFrame(400, 300);
    ghostSnapModel.applyFromFaces(
        makeGradientImage(snapFrame),
        {QRect(0, 0, 100, 100), QRect(100, 0, 100, 100), QRect(200, 0, 100, 100)});
    const int sId1 = findChunkAtOriginal(ghostSnapModel, QRect(0, 0, 100, 100));
    const int sId2 = findChunkAtOriginal(ghostSnapModel, QRect(100, 0, 100, 100));
    const int sId3 = findChunkAtOriginal(ghostSnapModel, QRect(200, 0, 100, 100));
    QVERIFY(sId1 > 0 && sId2 > 0 && sId3 > 0);
    // Ghost sId2 at (50, 150) and sId1 at (154, 150) (4px from sId2, far from solid sId3 at (200,0)).
    ghostSnapModel.setGhosted({sId1, sId2}, true);
    QVERIFY(ghostSnapModel.applyPositions({{sId2, QPoint(50, 150)}, {sId1, QPoint(154, 150)}}));
    const MoveResult ignoreGhostSnap =
        LayoutPhysics::unghost(ghostSnapModel, {sId1}, snapFrame, 14);
    QCOMPARE(ignoreGhostSnap.outcome, MoveOutcome::Moved);
    QVERIFY(applyMove(ghostSnapModel, ignoreGhostSnap));
    ghostSnapModel.setGhosted({sId1}, false);
    QCOMPARE(ghostSnapModel.find(sId1)->pos, QPoint(154, 150));
    QVERIFY(!ghostSnapModel.hasNonGhostOverlap());
}

void TestChunkPhysics::testRigidGroupLeap()
{
    ChunkModel model;
    const QSize frame(400, 100);
    model.applyFromFaces(makeGradientImage(frame),
                         {QRect(0, 0, 80, 100), QRect(80, 0, 80, 100), QRect(160, 0, 120, 100)});

    const int idA = findChunkAtOriginal(model, QRect(0, 0, 80, 100));
    const int idB = findChunkAtOriginal(model, QRect(80, 0, 80, 100));
    const int idC = findChunkAtOriginal(model, QRect(160, 0, 120, 100));

    const int gid = model.groupChunks({idA, idB});
    QVERIFY(gid > 0);
    QCOMPARE(model.expandSelectionWithGroups({idA}), (QVector<int>{idA, idB}));

    const QPoint relBefore = model.find(idB)->pos - model.find(idA)->pos;
    QCOMPARE(relBefore, QPoint(80, 0));

    // Passing only idA should move the whole rigid group (A, B) over C.
    const MoveResult leap = LayoutPhysics::slideOrLeap(model, {idA}, Direction::Right, frame);
    QCOMPARE(leap.outcome, MoveOutcome::Moved);
    QVERIFY(applyMove(model, leap));

    QCOMPARE(model.find(idA)->pos, QPoint(280, 0));
    QCOMPARE(model.find(idB)->pos, QPoint(360, 0));
    QCOMPARE(model.find(idB)->pos - model.find(idA)->pos, relBefore);
    QCOMPARE(model.find(idC)->pos, QPoint(160, 0));
    QVERIFY(!model.hasNonGhostOverlap());

    model.ungroupChunks({idA});
    QCOMPARE(model.find(idA)->groupId, 0);
    QCOMPARE(model.find(idB)->groupId, 0);
}

void TestChunkPhysics::testEdgeAlignCycle()
{
    ChunkModel model;
    const QSize frame(260, 240);
    model.applyFromFaces(makeGradientImage(frame),
                         {QRect(0, 0, 200, 240), QRect(200, 0, 60, 60)});

    const int idSmall = findChunkAtOriginal(model, QRect(200, 0, 60, 60));
    QVERIFY(idSmall > 0);
    QCOMPARE(model.find(idSmall)->pos, QPoint(200, 0));

    // 0 -> 90 -> 180 -> 0
    const MoveResult step1 = LayoutPhysics::cycleEdgeAlign(model, idSmall);
    QCOMPARE(step1.outcome, MoveOutcome::Moved);
    QVERIFY(applyMove(model, step1));
    QCOMPARE(model.find(idSmall)->pos, QPoint(200, 90));

    const MoveResult step2 = LayoutPhysics::cycleEdgeAlign(model, idSmall);
    QCOMPARE(step2.outcome, MoveOutcome::Moved);
    QVERIFY(applyMove(model, step2));
    QCOMPARE(model.find(idSmall)->pos, QPoint(200, 180));

    const MoveResult step3 = LayoutPhysics::cycleEdgeAlign(model, idSmall);
    QCOMPARE(step3.outcome, MoveOutcome::Moved);
    QVERIFY(applyMove(model, step3));
    QCOMPARE(model.find(idSmall)->pos, QPoint(200, 0));
    QVERIFY(!model.hasNonGhostOverlap());

    // Blocked Center stop (90) skips cleanly to Bottom (180)
    const int idBlocker = model.addStandaloneAiChunk(
        QRect(200, 90, 60, 60),
        ChunkVariant{QStringLiteral("v0"), makeSolidImage(QSize(60, 60), Qt::yellow), {}, {}, {}, {}});
    QVERIFY(idBlocker > 0);
    const MoveResult skipBlocked = LayoutPhysics::cycleEdgeAlign(model, idSmall);
    QCOMPARE(skipBlocked.outcome, MoveOutcome::Moved);
    QVERIFY(applyMove(model, skipBlocked));
    QCOMPARE(model.find(idSmall)->pos, QPoint(200, 180));
    QVERIFY(!model.hasNonGhostOverlap());

    // Top/Bottom flush contact cycles X: Left (0) -> Center (70) -> Right (140) -> Left (0)
    ChunkModel horizModel;
    horizModel.applyFromFaces(makeGradientImage(QSize(200, 160)),
                              {QRect(0, 0, 200, 100), QRect(0, 100, 60, 60)});
    const int idBottom = findChunkAtOriginal(horizModel, QRect(0, 100, 60, 60));
    QVERIFY(applyMove(horizModel, LayoutPhysics::cycleEdgeAlign(horizModel, idBottom)));
    QCOMPARE(horizModel.find(idBottom)->pos, QPoint(70, 100));
    QVERIFY(applyMove(horizModel, LayoutPhysics::cycleEdgeAlign(horizModel, idBottom)));
    QCOMPARE(horizModel.find(idBottom)->pos, QPoint(140, 100));
    QVERIFY(applyMove(horizModel, LayoutPhysics::cycleEdgeAlign(horizModel, idBottom)));
    QCOMPARE(horizModel.find(idBottom)->pos, QPoint(0, 100));
}

void TestChunkPhysics::testRippleBandOpenAndCollapseWithPin()
{
    ChunkModel model;
    const QSize frame(400, 280);
    const QRect rTop(0, 0, 400, 100);
    const QRect rPinned(0, 100, 150, 100);
    const QRect rPanel(150, 100, 250, 100);
    const QRect rFooter(0, 200, 400, 80);
    model.applyFromFaces(makeGradientImage(frame), {rTop, rPinned, rPanel, rFooter});

    const int idTop = findChunkAtOriginal(model, rTop);
    const int idPinned = findChunkAtOriginal(model, rPinned);
    const int idPanel = findChunkAtOriginal(model, rPanel);
    const int idFooter = findChunkAtOriginal(model, rFooter);
    model.setPinned({idPinned}, true);

    // Open +80px gap at y=100: panel & footer shift +80, top & pinned stay fixed.
    const MoveResult openRes =
        LayoutPhysics::applyRippleBand(model, CutOrientation::Horizontal, 100, 80);
    QCOMPARE(openRes.outcome, MoveOutcome::Moved);
    QVERIFY(applyMove(model, openRes));

    QCOMPARE(model.find(idTop)->pos, QPoint(0, 0));
    QCOMPARE(model.find(idPinned)->pos, QPoint(0, 100));
    QCOMPARE(model.find(idPanel)->pos, QPoint(150, 180));
    QCOMPARE(model.find(idFooter)->pos, QPoint(0, 280));
    QVERIFY(!model.hasNonGhostOverlap());

    // Collapse with -120 (exceeds 80px empty band): safely clamps to -80 with zero overlap.
    const MoveResult collapseRes =
        LayoutPhysics::applyRippleBand(model, CutOrientation::Horizontal, 100, -120);
    QCOMPARE(collapseRes.outcome, MoveOutcome::Moved);
    QVERIFY(applyMove(model, collapseRes));

    QCOMPARE(model.find(idTop)->pos, QPoint(0, 0));
    QCOMPARE(model.find(idPinned)->pos, QPoint(0, 100));
    QCOMPARE(model.find(idPanel)->pos, QPoint(150, 100));
    QCOMPARE(model.find(idFooter)->pos, QPoint(0, 200));
    QVERIFY(!model.hasNonGhostOverlap());

    // Trying to collapse further when already flush returns BlockedByPin/BlockedByCollision without overlap.
    const MoveResult overCollapse =
        LayoutPhysics::applyRippleBand(model, CutOrientation::Horizontal, 100, -40);
    QVERIFY(overCollapse.outcome == MoveOutcome::BlockedByPin
            || overCollapse.outcome == MoveOutcome::BlockedByCollision);
    QVERIFY(!model.hasNonGhostOverlap());

    // Vertical Ripple Band at x=150 pushes panel (+50) while pinned sidebar at x=0 stays fixed,
    // and pinned chunk ahead in x blocks downstream movement cleanly.
    const MoveResult vertOpen =
        LayoutPhysics::applyRippleBand(model, CutOrientation::Vertical, 150, 50);
    QCOMPARE(vertOpen.outcome, MoveOutcome::Moved);
    QVERIFY(applyMove(model, vertOpen));
    QCOMPARE(model.find(idPanel)->pos, QPoint(200, 100));
    QCOMPARE(model.find(idPinned)->pos, QPoint(0, 100));
    QCOMPARE(model.find(idFooter)->pos, QPoint(0, 200));

    const MoveResult vertCollapse =
        LayoutPhysics::applyRippleBand(model, CutOrientation::Vertical, 150, -80);
    QCOMPARE(vertCollapse.outcome, MoveOutcome::Moved);
    QVERIFY(applyMove(model, vertCollapse));
    QCOMPARE(model.find(idPanel)->pos, QPoint(150, 100));
    QVERIFY(!model.hasNonGhostOverlap());
}

void TestChunkPhysics::testReSplitAndWeld()
{
    ChunkModel model;
    const QSize sz(200, 100);
    const QImage src = makeGradientImage(sz);
    model.applyFromFaces(src, {QRect(0, 0, 200, 100)});
    const int origId = model.chunks().first().id;

    const auto splitPair = model.reSplitChunk(origId, CutOrientation::Vertical, 100);
    QVERIFY(splitPair.has_value());
    QCOMPARE(model.chunks().size(), 2);

    const Chunk* left = model.find(splitPair->first);
    const Chunk* right = model.find(splitPair->second);
    QVERIFY(left != nullptr && right != nullptr);
    QCOMPARE(left->rect(), QRect(0, 0, 100, 100));
    QCOMPARE(right->rect(), QRect(100, 0, 100, 100));
    QCOMPARE(left->activeImage(), src.copy(QRect(0, 0, 100, 100)));
    QCOMPARE(right->activeImage(), src.copy(QRect(100, 0, 100, 100)));
    QVERIFY(!model.hasNonGhostOverlap());

    // Weld back together.
    const ChunkModel::WeldResult weldOk = model.weldChunks({left->id, right->id});
    QVERIFY(weldOk.ok);
    QVERIFY(weldOk.mergedId > 0);
    QCOMPARE(model.chunks().size(), 1);
    const Chunk* merged = model.find(weldOk.mergedId);
    QVERIFY(merged != nullptr);
    QCOMPARE(merged->rect(), QRect(0, 0, 200, 100));
    QCOMPARE(merged->originalRect, QRect(0, 0, 200, 100));
    QCOMPARE(merged->activeImage(), src);

    // Reject L-shaped non-rectangular selection with helpful Group hint.
    ChunkModel lModel;
    lModel.applyFromFaces(makeGradientImage(QSize(200, 200)),
                          {QRect(0, 0, 100, 100), QRect(100, 0, 100, 100), QRect(0, 100, 100, 100)});
    const QVector<int> lIds = lModel.activeChunkIds();
    QCOMPARE(lIds.size(), 3);
    const ChunkModel::WeldResult weldFail = lModel.weldChunks(lIds);
    QVERIFY(!weldFail.ok);
    QVERIFY(weldFail.reason.contains(QStringLiteral("Group"), Qt::CaseInsensitive));
    QCOMPARE(lModel.chunks().size(), 3);

    // Welding a member of a 2-chunk group with an ungrouped chunk dissolves the leftover singleton group.
    const int lId0 = findChunkAtOriginal(lModel, QRect(0, 0, 100, 100));
    const int lId1 = findChunkAtOriginal(lModel, QRect(100, 0, 100, 100));
    const int lId2 = findChunkAtOriginal(lModel, QRect(0, 100, 100, 100));
    QVERIFY(lModel.groupChunks({lId0, lId2}) > 0);
    const ChunkModel::WeldResult weldTop = lModel.weldChunks({lId0, lId1});
    QVERIFY(weldTop.ok);
    QCOMPARE(lModel.find(weldTop.mergedId)->groupId, 0);
    QCOMPARE(lModel.find(lId2)->groupId, 0);
}

void TestChunkPhysics::testVariantsPreserveV0AndCycle()
{
    ChunkModel model;
    const QImage src = makeGradientImage(QSize(120, 44));
    model.applyFromFaces(src, {QRect(0, 0, 120, 44)});
    const int id = model.chunks().first().id;

    const QImage imgV1 = makeSolidImage(QSize(120, 44), QColor(200, 50, 50));
    const QImage imgV2 = makeSolidImage(QSize(120, 44), QColor(50, 200, 50));

    QVERIFY(model.appendChunkVariant(
        id, ChunkVariant{QStringLiteral("v1"), imgV1, QStringLiteral("red cog"), QStringLiteral("agy"), QRect(0, 0, 44, 44), {}}));
    QVERIFY(model.appendChunkVariant(
        id, ChunkVariant{QStringLiteral("v2"), imgV2, QStringLiteral("green cog"), QStringLiteral("claude"), QRect(0, 0, 44, 44), {}}));

    const Chunk* c = model.find(id);
    QVERIFY(c != nullptr);
    QCOMPARE(c->variants.size(), 3);
    QCOMPARE(c->variants[0].image, src);
    QCOMPARE(c->activeVariant, 2);

    QVERIFY(model.setActiveVariant(id, 0));
    QCOMPARE(c->activeVariant, 0);
    QCOMPARE(c->activeImage(), src);

    // Cycle 0 -> 1 -> 2 -> 0
    QVERIFY(model.cycleChunkVariant(id, 1));
    QCOMPARE(c->activeVariant, 1);
    QCOMPARE(c->activeImage(), imgV1);

    QVERIFY(model.cycleChunkVariant(id, 1));
    QCOMPARE(c->activeVariant, 2);
    QCOMPARE(c->activeImage(), imgV2);

    QVERIFY(model.cycleChunkVariant(id, 1));
    QCOMPARE(c->activeVariant, 0);
    QCOMPARE(c->activeImage(), src);

    // Backward wrap 0 -> 2
    QVERIFY(model.cycleChunkVariant(id, -1));
    QCOMPARE(c->activeVariant, 2);
}

void TestChunkPhysics::testStageDuplicateDeleteOpacityResetSnapAndJson()
{
    ChunkModel model;
    const QSize frame(200, 200);
    const QImage src = makeGradientImage(frame);
    model.applyFromFaces(src,
                         {QRect(0, 0, 100, 100),
                          QRect(100, 0, 100, 100),
                          QRect(0, 100, 100, 100),
                          QRect(100, 100, 100, 100)});

    const int id1 = findChunkAtOriginal(model, QRect(0, 0, 100, 100));
    const int id2 = findChunkAtOriginal(model, QRect(100, 0, 100, 100));
    const int id3 = findChunkAtOriginal(model, QRect(0, 100, 100, 100));
    const int id4 = findChunkAtOriginal(model, QRect(100, 100, 100, 100));

    // Opacity clamp [0.1, 1.0]
    model.setOpacity({id1}, 0.01);
    QCOMPARE(model.find(id1)->opacity, 0.1);
    model.setOpacity({id1}, 2.5);
    QCOMPARE(model.find(id1)->opacity, 1.0);

    // Stage ghosted chunk -> clears ghosted cleanly; unstage when slot free vs occupied
    model.setGhosted({id1}, true);
    model.setStaged({id1}, true);
    QVERIFY(model.find(id1)->staged);
    QVERIFY(!model.find(id1)->ghosted);
    QCOMPARE(model.stagedChunkIds(), QVector<int>{id1});
    QCOMPARE(model.activeChunkIds().size(), 3);

    // Move id2 into id1's original slot (0,0) and test unstageChunk conflict -> viewportCenter + ghosted
    const MoveResult moveLeft = LayoutPhysics::slideOrLeap(model, {id2}, Direction::Left, frame);
    QVERIFY(applyMove(model, moveLeft));
    QCOMPARE(model.find(id2)->pos, QPoint(0, 0));

    QVERIFY(model.unstageChunk(id1, frame, QPoint(150, 150)));
    QVERIFY(!model.find(id1)->staged);
    QVERIFY(model.find(id1)->ghosted);
    QCOMPARE(model.find(id1)->pos, QPoint(100, 100));
    QVERIFY(!model.hasNonGhostOverlap());

    // resetToOriginal on id2 when (100,0) is free
    bool needsGhost = true;
    const MoveResult resetId2 = LayoutPhysics::resetToOriginal(model, id2, &needsGhost);
    QCOMPARE(resetId2.outcome, MoveOutcome::Moved);
    QVERIFY(!needsGhost);
    QVERIFY(applyMove(model, resetId2));
    QCOMPARE(model.find(id2)->pos, QPoint(100, 0));

    // resetToOriginal when original slot (0,0) is occupied by id2 -> needsGhost = true
    QVERIFY(applyMove(model, LayoutPhysics::slideOrLeap(model, {id2}, Direction::Left, frame)));
    QCOMPARE(model.find(id2)->pos, QPoint(0, 0));
    bool id1NeedsGhost = false;
    const MoveResult resetId1 = LayoutPhysics::resetToOriginal(model, id1, &id1NeedsGhost);
    QCOMPARE(resetId1.outcome, MoveOutcome::Moved);
    QVERIFY(id1NeedsGhost);
    model.setGhosted({id1}, true);
    QVERIFY(applyMove(model, resetId1));
    QCOMPARE(model.find(id1)->pos, QPoint(0, 0));
    QVERIFY(!model.hasNonGhostOverlap());

    // Restore id2 to (100,0) and unghost id1 by staging & unstaging at free (0,0)
    QVERIFY(applyMove(model, LayoutPhysics::resetToOriginal(model, id2)));
    QCOMPARE(model.find(id2)->pos, QPoint(100, 0));

    // Stage id1 again, unstage when (0,0) is now free -> restores cleanly unghosted!
    model.setStaged({id1}, true);
    QVERIFY(model.unstageChunk(id1, frame, QPoint(150, 150)));
    QVERIFY(!model.find(id1)->staged);
    QVERIFY(!model.find(id1)->ghosted);
    QCOMPARE(model.find(id1)->pos, QPoint(0, 0));

    // Duplicate id2 (100,0,100x100): Right (200,0) is free!
    const QVector<int> dups = model.duplicateChunks({id2});
    QCOMPARE(dups.size(), 1);
    const Chunk* dup = model.find(dups.first());
    QVERIFY(dup != nullptr);
    QCOMPARE(dup->size, QSize(100, 100));
    QCOMPARE(dup->pos, QPoint(200, 0));
    QVERIFY(!dup->ghosted);
    QCOMPARE(dup->activeImage(), model.find(id2)->activeImage());
    QVERIFY(!model.hasNonGhostOverlap());

    // Duplicate id4 when surrounded on all 4 sides -> spawns +24,+24 ghosted!
    const int blockRight = model.addStandaloneAiChunk(
        QRect(200, 100, 100, 100),
        ChunkVariant{QStringLiteral("v0"), makeSolidImage(QSize(100, 100), Qt::blue), {}, {}, {}, {}});
    const int blockDown = model.addStandaloneAiChunk(
        QRect(100, 200, 100, 100),
        ChunkVariant{QStringLiteral("v0"), makeSolidImage(QSize(100, 100), Qt::red), {}, {}, {}, {}});
    QVERIFY(blockRight > 0 && blockDown > 0);
    const QVector<int> surroundedDup = model.duplicateChunks({id4});
    QCOMPARE(surroundedDup.size(), 1);
    const Chunk* sDup = model.find(surroundedDup.first());
    QVERIFY(sDup != nullptr);
    QVERIFY(sDup->ghosted);
    QCOMPARE(sDup->pos, QPoint(124, 124));
    QVERIFY(!model.hasNonGhostOverlap());

    // Fine nudge blocked vs clamped to gap
    const MoveResult nudgeBlocked =
        LayoutPhysics::fineNudge(model, {id1}, Direction::Right, 8);
    QCOMPARE(nudgeBlocked.outcome, MoveOutcome::BlockedByCollision);
    const MoveResult nudgeDupRight =
        LayoutPhysics::fineNudge(model, {dups.first()}, Direction::Right, 5);
    QCOMPARE(nudgeDupRight.outcome, MoveOutcome::Moved);
    QVERIFY(applyMove(model, nudgeDupRight));
    QCOMPARE(model.find(dups.first())->pos, QPoint(205, 0));
    // Clamp nudge Left back flush against id2 (x=200) even when stepPx=8 > gap(5)
    const MoveResult nudgeClampLeft =
        LayoutPhysics::fineNudge(model, {dups.first()}, Direction::Left, 8);
    QCOMPARE(nudgeClampLeft.outcome, MoveOutcome::Moved);
    QVERIFY(applyMove(model, nudgeClampLeft));
    QCOMPARE(model.find(dups.first())->pos, QPoint(200, 0));

    QVector<QLine> guides;
    const QPoint snapped =
        LayoutPhysics::snapDragPosition(model, {dups.first()}, QPoint(205, 6), frame, 14, &guides);
    QCOMPARE(snapped, QPoint(200, 0));
    QVERIFY(!guides.isEmpty());

    // Vertical Ripple Band test + Horizontal re-split/weld check
    const auto hSplit = model.reSplitChunk(dups.first(), CutOrientation::Horizontal, 40);
    QVERIFY(hSplit.has_value());
    QCOMPARE(model.find(hSplit->first)->rect(), QRect(200, 0, 100, 40));
    QCOMPARE(model.find(hSplit->second)->rect(), QRect(200, 40, 100, 60));
    QVERIFY(model.weldChunks({hSplit->first, hSplit->second}).ok);

    // Delete respects pinned & records deletedOriginalRects
    model.setPinned({id3}, true);
    QVERIFY(model.deleteChunks({id3, id4}));
    QVERIFY(model.find(id3) != nullptr);
    QVERIFY(model.find(id4) == nullptr);
    QCOMPARE(model.deletedOriginalRects(), QVector<QRect>{QRect(100, 100, 100, 100)});

    // applyPositions atomically rejects overlap without mutating
    QVERIFY(!model.applyPositions({{id2, QPoint(50, 50)}}));
    QCOMPARE(model.find(id2)->pos, QPoint(100, 0));
    QVERIFY(!model.hasNonGhostOverlap());

    // JSON round-trip with content-addressed asset callbacks
    QMap<QString, QImage> assetStore;
    const QJsonObject json = model.toJson([&](const QImage& img) -> QString {
        QByteArray bytes(reinterpret_cast<const char*>(img.constBits()), img.sizeInBytes());
        const QString hash =
            QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex());
        assetStore.insert(hash, img);
        return hash;
    });
    const ChunkModel reloaded = ChunkModel::fromJson(json, [&](const QString& hash) -> QImage {
        return assetStore.value(hash);
    });
    QCOMPARE(reloaded.chunks().size(), model.chunks().size());
    QCOMPARE(reloaded.deletedOriginalRects(), model.deletedOriginalRects());
    QCOMPARE(reloaded.nextChunkId(), model.nextChunkId());
    QCOMPARE(reloaded.find(id1)->activeImage(), model.find(id1)->activeImage());
    QVERIFY(reloaded.find(id3)->pinned);
}

QTEST_MAIN(TestChunkPhysics)
#include "test_chunk_physics.moc"
