#include <QtTest/QtTest>

#include <QJsonDocument>
#include <QJsonObject>
#include <QRect>
#include <QSize>
#include <QVector>

#include <algorithm>

#include "core/SliceGraph.h"

namespace {

void verifyPartitionInvariant(const QVector<QRect>& faces, QSize imageSize)
{
    if (!imageSize.isValid() || imageSize.width() <= 0 || imageSize.height() <= 0) {
        QVERIFY(faces.isEmpty());
        return;
    }

    const QRect bounds(QPoint(0, 0), imageSize);
    qint64 areaSum = 0;

    for (int i = 0; i < faces.size(); ++i) {
        const QRect& r = faces[i];
        QVERIFY2(r.width() > 0 && r.height() > 0, "Zero-area or negative face rect");
        QVERIFY2(bounds.contains(r), "Face rect exceeds image bounds");
        areaSum += static_cast<qint64>(r.width()) * static_cast<qint64>(r.height());

        for (int j = i + 1; j < faces.size(); ++j) {
            QVERIFY2(!r.intersects(faces[j]), "Extracted faces overlap");
        }
    }

    const qint64 expectedArea =
        static_cast<qint64>(imageSize.width()) * static_cast<qint64>(imageSize.height());
    QCOMPARE(areaSum, expectedArea);
}

std::optional<CutSegment> findSegment(const QVector<CutSegment>& segs,
                                      CutOrientation ori,
                                      int coord,
                                      int start,
                                      int end)
{
    for (const CutSegment& s : segs) {
        if (s.orientation == ori && s.coord == coord && s.start == start && s.end == end) {
            return s;
        }
    }
    return std::nullopt;
}

} // namespace

class TestSliceGraph : public QObject {
    Q_OBJECT

private slots:
    void testEmptyAndInvalidGraphs();
    void testCullGridExtraction();
    void testStopAtPathTJunction();
    void testAtomicSegmentRemovalMergesAdjacentFaces();
    void testFullLineRemoval();
    void testDanglingStubAndDuplicateCuts();
    void testMoveLineAndTJunctions();
    void testJsonRoundTrip();
};

void TestSliceGraph::testEmptyAndInvalidGraphs()
{
    SliceGraph emptyDefault;
    QVERIFY(emptyDefault.isEmpty());
    QVERIFY(!emptyDefault.imageSize().isValid());
    QVERIFY(emptyDefault.extractFaces().isEmpty());
    QVERIFY(emptyDefault.atomicSegments().isEmpty());
    QVERIFY(emptyDefault.danglingSegments().isEmpty());
    QVERIFY(!emptyDefault.addCut(CutOrientation::Horizontal, QPoint(10, 10), CutMode::Cull));

    SliceGraph validEmpty(QSize(400, 300));
    QVERIFY(validEmpty.isEmpty());
    QCOMPARE(validEmpty.imageSize(), QSize(400, 300));
    QVERIFY(validEmpty.atomicSegments().isEmpty());
    QVERIFY(validEmpty.danglingSegments().isEmpty());

    const QVector<QRect> singleFace = validEmpty.extractFaces();
    QCOMPARE(singleFace.size(), 1);
    QCOMPARE(singleFace.first(), QRect(0, 0, 400, 300));
    verifyPartitionInvariant(singleFace, QSize(400, 300));

    QVERIFY(validEmpty.addCut(CutOrientation::Horizontal, QPoint(100, 150), CutMode::Cull));
    QVERIFY(!validEmpty.isEmpty());
    validEmpty.clear();
    QVERIFY(validEmpty.isEmpty());
    QCOMPARE(validEmpty.imageSize(), QSize(400, 300));
    QCOMPARE(validEmpty.extractFaces(), singleFace);
}

void TestSliceGraph::testCullGridExtraction()
{
    SliceGraph graph(QSize(400, 300));

    QVERIFY(graph.addCut(CutOrientation::Horizontal, QPoint(200, 100), CutMode::Cull));
    QVERIFY(graph.addCut(CutOrientation::Vertical, QPoint(150, 200), CutMode::Cull));

    const QVector<CutSegment> segs = graph.atomicSegments();
    QCOMPARE(segs.size(), 4);
    QVERIFY(findSegment(segs, CutOrientation::Horizontal, 100, 0, 150).has_value());
    QVERIFY(findSegment(segs, CutOrientation::Horizontal, 100, 150, 400).has_value());
    QVERIFY(findSegment(segs, CutOrientation::Vertical, 150, 0, 100).has_value());
    QVERIFY(findSegment(segs, CutOrientation::Vertical, 150, 100, 300).has_value());
    QVERIFY(graph.danglingSegments().isEmpty());

    const QVector<QRect> faces = graph.extractFaces();
    QCOMPARE(faces.size(), 4);
    verifyPartitionInvariant(faces, QSize(400, 300));

    QVERIFY(faces.contains(QRect(0, 0, 150, 100)));
    QVERIFY(faces.contains(QRect(150, 0, 250, 100)));
    QVERIFY(faces.contains(QRect(0, 100, 150, 200)));
    QVERIFY(faces.contains(QRect(150, 100, 250, 200)));
}

void TestSliceGraph::testStopAtPathTJunction()
{
    SliceGraph graph(QSize(400, 300));
    QVERIFY(graph.addCut(CutOrientation::Horizontal, QPoint(200, 100), CutMode::Cull));

    const CutSegment preview =
        graph.previewCut(CutOrientation::Vertical, QPoint(200, 200), CutMode::StopAtPath);
    QCOMPARE(preview.orientation, CutOrientation::Vertical);
    QCOMPARE(preview.coord, 200);
    QCOMPARE(preview.start, 100);
    QCOMPARE(preview.end, 300);

    QVERIFY(graph.addCut(CutOrientation::Vertical, QPoint(200, 200), CutMode::StopAtPath));

    const QVector<CutSegment> segs = graph.atomicSegments();
    QCOMPARE(segs.size(), 3);
    QVERIFY(findSegment(segs, CutOrientation::Horizontal, 100, 0, 200).has_value());
    QVERIFY(findSegment(segs, CutOrientation::Horizontal, 100, 200, 400).has_value());
    QVERIFY(findSegment(segs, CutOrientation::Vertical, 200, 100, 300).has_value());
    QVERIFY(graph.danglingSegments().isEmpty());

    const QVector<QRect> faces = graph.extractFaces();
    QCOMPARE(faces.size(), 3);
    verifyPartitionInvariant(faces, QSize(400, 300));

    QVERIFY(faces.contains(QRect(0, 0, 400, 100)));
    QVERIFY(faces.contains(QRect(0, 100, 200, 200)));
    QVERIFY(faces.contains(QRect(200, 100, 200, 200)));
}

void TestSliceGraph::testAtomicSegmentRemovalMergesAdjacentFaces()
{
    SliceGraph graph(QSize(400, 300));
    QVERIFY(graph.addCut(CutOrientation::Vertical, QPoint(200, 150), CutMode::Cull));
    QVERIFY(graph.addCut(CutOrientation::Horizontal, QPoint(200, 150), CutMode::Cull));

    const auto hit = graph.hitTestSegment(QPointF(200.0, 75.0), 4.0);
    QVERIFY(hit.has_value());
    QCOMPARE(hit->orientation, CutOrientation::Vertical);
    QCOMPARE(hit->coord, 200);
    QCOMPARE(hit->start, 0);
    QCOMPARE(hit->end, 150);

    QVERIFY(graph.removeAtomicSegment(hit->id));
    QVERIFY(graph.danglingSegments().isEmpty());

    const QVector<QRect> faces = graph.extractFaces();
    QCOMPARE(faces.size(), 3);
    verifyPartitionInvariant(faces, QSize(400, 300));

    QVERIFY(faces.contains(QRect(0, 0, 400, 150)));
    QVERIFY(faces.contains(QRect(0, 150, 200, 150)));
    QVERIFY(faces.contains(QRect(200, 150, 200, 150)));

    // Also remove left half of y=150 and bottom half of x=200? No, keep V(200,[150,300]) and
    // remove H(150,[0,200])? Wait: to create an L-shape, keep V(200,[150,300]) + H(150,[200,400]).
    // Here V(200,[0,150]) is already removed; now remove H(150,[0,200]) to form an L-junction
    // at (200, 150): V(200,[150,300]) + H(150,[200,400]).
    const auto hitLeftH = graph.hitTestSegment(QPointF(100.0, 150.0), 4.0);
    QVERIFY(hitLeftH.has_value());
    QVERIFY(graph.removeAtomicSegment(hitLeftH->id));
    QVERIFY(graph.danglingSegments().isEmpty());

    const QVector<QRect> lFaces = graph.extractFaces();
    QCOMPARE(lFaces.size(), 3);
    verifyPartitionInvariant(lFaces, QSize(400, 300));
    QVERIFY(lFaces.contains(QRect(200, 150, 200, 150)));
}

void TestSliceGraph::testFullLineRemoval()
{
    SliceGraph graph(QSize(400, 300));
    QVERIFY(graph.addCut(CutOrientation::Vertical, QPoint(200, 150), CutMode::Cull));
    QVERIFY(graph.addCut(CutOrientation::Horizontal, QPoint(200, 150), CutMode::Cull));

    const auto hit = graph.hitTestSegment(QPointF(50.0, 150.0), 3.0);
    QVERIFY(hit.has_value());
    QVERIFY(graph.removeFullLine(hit->id));

    const QVector<CutSegment> segs = graph.atomicSegments();
    QCOMPARE(segs.size(), 1);
    QCOMPARE(segs.first().orientation, CutOrientation::Vertical);
    QCOMPARE(segs.first().coord, 200);
    QCOMPARE(segs.first().start, 0);
    QCOMPARE(segs.first().end, 300);

    const QVector<QRect> faces = graph.extractFaces();
    QCOMPARE(faces.size(), 2);
    verifyPartitionInvariant(faces, QSize(400, 300));

    // Verify removeFullLine only removes the contiguous collinear line, not across a gap
    SliceGraph gapped(QSize(400, 300));
    QVERIFY(gapped.addCut(CutOrientation::Vertical, QPoint(100, 150), CutMode::Cull));
    QVERIFY(gapped.addCut(CutOrientation::Vertical, QPoint(300, 150), CutMode::Cull));
    QVERIFY(gapped.addCut(CutOrientation::Horizontal, QPoint(200, 150), CutMode::Cull));
    const auto midH = findSegment(gapped.atomicSegments(), CutOrientation::Horizontal, 150, 100, 300);
    QVERIFY(midH.has_value());
    QVERIFY(gapped.removeAtomicSegment(midH->id));
    const auto leftH = findSegment(gapped.atomicSegments(), CutOrientation::Horizontal, 150, 0, 100);
    QVERIFY(leftH.has_value());
    QVERIFY(gapped.removeFullLine(leftH->id));
    QVERIFY(!findSegment(gapped.atomicSegments(), CutOrientation::Horizontal, 150, 0, 100).has_value());
    QVERIFY(findSegment(gapped.atomicSegments(), CutOrientation::Horizontal, 150, 300, 400).has_value());
    verifyPartitionInvariant(gapped.extractFaces(), QSize(400, 300));
}

void TestSliceGraph::testDanglingStubAndDuplicateCuts()
{
    // 2x3 grid (2 rows x 3 cols) on 400x300
    SliceGraph graph(QSize(400, 300));
    QVERIFY(graph.addCut(CutOrientation::Vertical, QPoint(133, 150), CutMode::Cull));
    QVERIFY(graph.addCut(CutOrientation::Vertical, QPoint(266, 150), CutMode::Cull));
    QVERIFY(graph.addCut(CutOrientation::Horizontal, QPoint(200, 150), CutMode::Cull));

    // Delete middle horizontal segment [133..266] at y=150
    const auto midH = findSegment(graph.atomicSegments(), CutOrientation::Horizontal, 150, 133, 266);
    QVERIFY(midH.has_value());
    QVERIFY(graph.removeAtomicSegment(midH->id));
    QCOMPARE(graph.extractFaces().size(), 5);
    verifyPartitionInvariant(graph.extractFaces(), QSize(400, 300));

    // Remove vertical line x=133, leaving H(150, [0, 133]) as an interior dangling stub
    const auto v133 = findSegment(graph.atomicSegments(), CutOrientation::Vertical, 133, 0, 150);
    QVERIFY(v133.has_value());
    QVERIFY(graph.removeFullLine(v133->id));

    // Duplicate cut at existing coordinate & overlapping raw segment -> rejected
    QVERIFY(!graph.addCut(CutOrientation::Vertical, QPoint(266, 50), CutMode::Cull));
    QVERIFY(!graph.addCut(CutOrientation::Horizontal, QPoint(350, 150), CutMode::StopAtPath));
    QVERIFY(!graph.addRawSegment(CutOrientation::Vertical, 266, 50, 250));

    // Out-of-bounds cuts -> rejected
    QVERIFY(!graph.addCut(CutOrientation::Vertical, QPoint(0, 150), CutMode::Cull));
    QVERIFY(!graph.addCut(CutOrientation::Vertical, QPoint(400, 150), CutMode::Cull));
    QVERIFY(!graph.addCut(CutOrientation::Horizontal, QPoint(200, 0), CutMode::Cull));
    QVERIFY(!graph.addCut(CutOrientation::Horizontal, QPoint(200, 300), CutMode::Cull));
    QVERIFY(!graph.addRawSegment(CutOrientation::Vertical, 0, 0, 300));

    // Also add an interior chain of dangling stubs to verify iterative pruning
    QVERIFY(graph.addRawSegment(CutOrientation::Horizontal, 75, 100, 266));
    QVERIFY(graph.addRawSegment(CutOrientation::Vertical, 100, 75, 120));

    const QVector<CutSegment> dangling = graph.danglingSegments();
    QVERIFY(!dangling.isEmpty());
    QVERIFY(findSegment(dangling, CutOrientation::Horizontal, 150, 0, 133).has_value());
    QVERIFY(findSegment(dangling, CutOrientation::Horizontal, 75, 100, 266).has_value());
    QVERIFY(findSegment(dangling, CutOrientation::Vertical, 100, 75, 120).has_value());

    // extractFaces() ignores all dangling stubs, keeping V(266) and H(150, [266, 400]) -> 3 faces
    const QVector<QRect> faces = graph.extractFaces();
    QCOMPARE(faces.size(), 3);
    verifyPartitionInvariant(faces, QSize(400, 300));
    QVERIFY(faces.contains(QRect(0, 0, 266, 300)));
    QVERIFY(faces.contains(QRect(266, 0, 134, 150)));
    QVERIFY(faces.contains(QRect(266, 150, 134, 150)));

    // Also test a segment that crosses V(266) with a dangling overhang [266..350] at y=225
    QVERIFY(graph.addRawSegment(CutOrientation::Horizontal, 225, 0, 350));
    QVERIFY(findSegment(graph.danglingSegments(), CutOrientation::Horizontal, 225, 266, 350).has_value());
    QVERIFY(!findSegment(graph.danglingSegments(), CutOrientation::Horizontal, 225, 0, 266).has_value());
    const QVector<QRect> overhangFaces = graph.extractFaces();
    QCOMPARE(overhangFaces.size(), 4);
    verifyPartitionInvariant(overhangFaces, QSize(400, 300));
    QVERIFY(overhangFaces.contains(QRect(0, 0, 266, 225)));
    QVERIFY(overhangFaces.contains(QRect(0, 225, 266, 75)));
}

void TestSliceGraph::testMoveLineAndTJunctions()
{
    SliceGraph graph(QSize(400, 300));
    QVERIFY(graph.addCut(CutOrientation::Horizontal, QPoint(200, 100), CutMode::Cull));
    QVERIFY(graph.addCut(CutOrientation::Vertical, QPoint(200, 200), CutMode::StopAtPath));

    const auto hSeg = findSegment(graph.atomicSegments(), CutOrientation::Horizontal, 100, 0, 200);
    QVERIFY(hSeg.has_value());

    // Move H(100) down to y=140 -> attached V(200,[100,300]) must update cleanly to [140,300]
    QVERIFY(graph.moveLine(hSeg->id, 140));
    QVERIFY(graph.danglingSegments().isEmpty());
    QVERIFY(findSegment(graph.atomicSegments(), CutOrientation::Vertical, 200, 140, 300).has_value());
    verifyPartitionInvariant(graph.extractFaces(), QSize(400, 300));
    QCOMPARE(graph.extractFaces().size(), 3);
    QVERIFY(graph.extractFaces().contains(QRect(0, 0, 400, 140)));

    // Move H(140) with out-of-range coordinate -> clamped to [1..H-1]
    const auto movedHSeg = findSegment(graph.atomicSegments(), CutOrientation::Horizontal, 140, 0, 200);
    QVERIFY(movedHSeg.has_value());
    QVERIFY(graph.moveLine(movedHSeg->id, -25));
    QVERIFY(graph.danglingSegments().isEmpty());
    QVERIFY(findSegment(graph.atomicSegments(), CutOrientation::Horizontal, 1, 0, 200).has_value());
    QVERIFY(findSegment(graph.atomicSegments(), CutOrientation::Vertical, 200, 1, 300).has_value());
    verifyPartitionInvariant(graph.extractFaces(), QSize(400, 300));

    // T-junction collapse & occupied line rejection
    SliceGraph bounded(QSize(400, 300));
    QVERIFY(bounded.addCut(CutOrientation::Horizontal, QPoint(200, 100), CutMode::Cull));
    QVERIFY(bounded.addCut(CutOrientation::Horizontal, QPoint(200, 200), CutMode::Cull));
    QVERIFY(bounded.addCut(CutOrientation::Vertical, QPoint(200, 150), CutMode::StopAtPath));

    const auto topH = findSegment(bounded.atomicSegments(), CutOrientation::Horizontal, 100, 0, 200);
    QVERIFY(topH.has_value());
    // Moving onto y=200 or past y=200 would collapse the T-junction V(200,[100,200]) -> reject
    QVERIFY(!bounded.moveLine(topH->id, 200));
    QVERIFY(!bounded.moveLine(topH->id, 250));
    QVERIFY(findSegment(bounded.atomicSegments(), CutOrientation::Vertical, 200, 100, 200).has_value());
    verifyPartitionInvariant(bounded.extractFaces(), QSize(400, 300));

    // Moving an unattached line onto an already-occupied line also rejects without destroying it
    SliceGraph parallel(QSize(400, 300));
    QVERIFY(parallel.addCut(CutOrientation::Horizontal, QPoint(200, 100), CutMode::Cull));
    QVERIFY(parallel.addCut(CutOrientation::Horizontal, QPoint(200, 200), CutMode::Cull));
    const auto line100 = findSegment(parallel.atomicSegments(), CutOrientation::Horizontal, 100, 0, 400);
    QVERIFY(line100.has_value());
    QVERIFY(!parallel.moveLine(line100->id, 200));
    QCOMPARE(parallel.extractFaces().size(), 3);
}

void TestSliceGraph::testJsonRoundTrip()
{
    SliceGraph graph(QSize(400, 300));
    QVERIFY(graph.addCut(CutOrientation::Horizontal, QPoint(200, 80), CutMode::Cull));
    QVERIFY(graph.addCut(CutOrientation::Vertical, QPoint(120, 180), CutMode::StopAtPath));
    QVERIFY(graph.addCut(CutOrientation::Horizontal, QPoint(260, 200), CutMode::StopAtPath));
    QVERIFY(graph.addCut(CutOrientation::Vertical, QPoint(300, 250), CutMode::StopAtPath));
    // Include an interior closed box too
    QVERIFY(graph.addRawSegment(CutOrientation::Horizontal, 20, 40, 160));
    QVERIFY(graph.addRawSegment(CutOrientation::Horizontal, 60, 40, 160));
    QVERIFY(graph.addRawSegment(CutOrientation::Vertical, 40, 20, 60));
    QVERIFY(graph.addRawSegment(CutOrientation::Vertical, 160, 20, 60));

    const QJsonObject json = graph.toJson();
    const SliceGraph reloaded = SliceGraph::fromJson(json);

    QCOMPARE(reloaded, graph);
    QCOMPARE(reloaded.imageSize(), graph.imageSize());
    QCOMPARE(reloaded.atomicSegments().size(), graph.atomicSegments().size());
    QCOMPARE(reloaded.danglingSegments().size(), graph.danglingSegments().size());
    QCOMPARE(reloaded.extractFaces(), graph.extractFaces());
    verifyPartitionInvariant(reloaded.extractFaces(), QSize(400, 300));

    const SliceGraph invalid = SliceGraph::fromJson(QJsonObject{});
    QVERIFY(invalid.isEmpty());
    QVERIFY(!invalid.imageSize().isValid());

    // Floating closed island (donut decomposition) + hitTest bounds checks
    SliceGraph donut(QSize(400, 300));
    QVERIFY(donut.addRawSegment(CutOrientation::Horizontal, 50, 100, 300));
    QVERIFY(donut.addRawSegment(CutOrientation::Horizontal, 250, 100, 300));
    QVERIFY(donut.addRawSegment(CutOrientation::Vertical, 100, 50, 250));
    QVERIFY(donut.addRawSegment(CutOrientation::Vertical, 300, 50, 250));
    QVERIFY(donut.danglingSegments().isEmpty());
    const QVector<QRect> donutFaces = donut.extractFaces();
    QCOMPARE(donutFaces.size(), 5);
    QVERIFY(donutFaces.contains(QRect(100, 50, 200, 200)));
    verifyPartitionInvariant(donutFaces, QSize(400, 300));

    // Off-segment endpoint distance check on H(50, [100, 300])
    QVERIFY(!donut.hitTestSegment(QPointF(50.0, 50.0), 10.0).has_value());
    QVERIFY(donut.hitTestSegment(QPointF(96.0, 50.0), 5.0).has_value());
    QVERIFY(!donut.hitTestSegment(QPointF(200.0, 50.0), -1.0).has_value());

    // 1x1 tiny image
    SliceGraph tiny(QSize(1, 1));
    QVERIFY(!tiny.addCut(CutOrientation::Horizontal, QPoint(0, 0), CutMode::Cull));
    QCOMPARE(tiny.extractFaces(), QVector<QRect>{QRect(0, 0, 1, 1)});
}

QTEST_MAIN(TestSliceGraph)
#include "test_slice_graph.moc"
