#include "core/LayoutPhysics.h"

#include <QSet>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <limits>
#include <vector>

namespace {

constexpr int kCollinearProximityPx = 256;

struct AxisSpan {
    int alongStart = 0;
    int alongEnd = 0;
    int perpStart = 0;
    int perpEnd = 0;
};

AxisSpan projectRect(const QRect& r, Direction dir)
{
    const int x1 = r.x();
    const int x2 = r.x() + r.width();
    const int y1 = r.y();
    const int y2 = r.y() + r.height();

    switch (dir) {
    case Direction::Right:
        return AxisSpan{x1, x2, y1, y2};
    case Direction::Left:
        return AxisSpan{-x2, -x1, y1, y2};
    case Direction::Down:
        return AxisSpan{y1, y2, x1, x2};
    case Direction::Up:
        return AxisSpan{-y2, -y1, x1, x2};
    }
    return AxisSpan{};
}

QPoint unitVec(Direction dir)
{
    switch (dir) {
    case Direction::Left:
        return QPoint(-1, 0);
    case Direction::Right:
        return QPoint(1, 0);
    case Direction::Up:
        return QPoint(0, -1);
    case Direction::Down:
        return QPoint(0, 1);
    }
    return QPoint(0, 0);
}

int perpOverlapLength(const AxisSpan& a, const AxisSpan& b)
{
    return std::min(a.perpEnd, b.perpEnd) - std::max(a.perpStart, b.perpStart);
}

bool perpOverlap(const AxisSpan& a, const AxisSpan& b)
{
    return perpOverlapLength(a, b) > 0;
}

int perpGap(const AxisSpan& a, const AxisSpan& b)
{
    return std::max({0, a.perpStart - b.perpEnd, b.perpStart - a.perpEnd});
}

struct MovingUnit {
    QVector<const Chunk*> moving;
    QVector<const Chunk*> staticNonGhosted;
    QVector<const Chunk*> staticAllActive;
    QVector<int> pinnedIds;
    bool allGhosted = false;
    QRect bounds;
};

MovingUnit collectMovingUnit(const ChunkModel& model, const QVector<int>& selectionIds)
{
    MovingUnit unit;
    const QVector<int> expanded = model.expandSelectionWithGroups(selectionIds);
    QSet<int> movingSet;

    int minX = std::numeric_limits<int>::max();
    int minY = std::numeric_limits<int>::max();
    int maxX = std::numeric_limits<int>::min();
    int maxY = std::numeric_limits<int>::min();

    for (int id : expanded) {
        const Chunk* c = model.find(id);
        if (!c || c->staged) {
            continue;
        }
        movingSet.insert(id);
        unit.moving.push_back(c);
        if (c->pinned) {
            unit.pinnedIds.push_back(id);
        }
        minX = std::min(minX, c->pos.x());
        minY = std::min(minY, c->pos.y());
        maxX = std::max(maxX, c->pos.x() + c->size.width());
        maxY = std::max(maxY, c->pos.y() + c->size.height());
    }

    if (!unit.moving.isEmpty()) {
        unit.bounds = QRect(minX, minY, maxX - minX, maxY - minY);
        unit.allGhosted = std::all_of(unit.moving.cbegin(),
                                      unit.moving.cend(),
                                      [](const Chunk* c) { return c->ghosted; });
    }

    for (const Chunk& c : model.chunks()) {
        if (c.staged || movingSet.contains(c.id)) {
            continue;
        }
        unit.staticAllActive.push_back(&c);
        if (!c.ghosted) {
            unit.staticNonGhosted.push_back(&c);
        }
    }

    return unit;
}

bool movedUnitOverlapsStatics(const QVector<const Chunk*>& moving,
                              QPoint delta,
                              const QVector<const Chunk*>& statics,
                              bool checkAllMoving = false)
{
    for (int i = 0; i < moving.size(); ++i) {
        if (!checkAllMoving && moving[i]->ghosted) {
            continue;
        }
        const QRect ri = moving[i]->rect().translated(delta);
        for (const Chunk* s : statics) {
            if (ChunkModel::rectsOverlap(ri, s->rect())) {
                return true;
            }
        }
        if (checkAllMoving) {
            for (int j = i + 1; j < moving.size(); ++j) {
                if (ChunkModel::rectsOverlap(ri, moving[j]->rect().translated(delta))) {
                    return true;
                }
            }
        }
    }
    return false;
}

QMap<int, QPoint> buildTranslatedPositions(const QVector<const Chunk*>& moving, QPoint delta)
{
    QMap<int, QPoint> positions;
    for (const Chunk* c : moving) {
        positions.insert(c->id, c->pos + delta);
    }
    return positions;
}

void collectTargetEdges(const QVector<const Chunk*>& statics,
                        QSize sourceFrame,
                        std::vector<int>& outXs,
                        std::vector<int>& outYs)
{
    if (sourceFrame.isValid() && !sourceFrame.isEmpty()) {
        outXs.push_back(0);
        outXs.push_back(sourceFrame.width());
        outYs.push_back(0);
        outYs.push_back(sourceFrame.height());
    }
    for (const Chunk* s : statics) {
        outXs.push_back(s->pos.x());
        outXs.push_back(s->pos.x() + s->size.width());
        outYs.push_back(s->pos.y());
        outYs.push_back(s->pos.y() + s->size.height());
    }
    std::sort(outXs.begin(), outXs.end());
    outXs.erase(std::unique(outXs.begin(), outXs.end()), outXs.end());
    std::sort(outYs.begin(), outYs.end());
    outYs.erase(std::unique(outYs.begin(), outYs.end()), outYs.end());
}

int findBestAxisSnap(const QVector<const Chunk*>& moving,
                     QPoint delta,
                     bool horizontalAxis,
                     const std::vector<int>& targets,
                     int thresholdPx)
{
    if (thresholdPx <= 0 || targets.empty()) {
        return 0;
    }

    int bestShift = 0;
    int bestAbs = thresholdPx + 1;

    for (const Chunk* c : moving) {
        const QRect r = c->rect().translated(delta);
        const int e1 = horizontalAxis ? r.x() : r.y();
        const int e2 = horizontalAxis ? (r.x() + r.width()) : (r.y() + r.height());
        for (int edge : {e1, e2}) {
            for (int target : targets) {
                const int shift = target - edge;
                const int dist = std::abs(shift);
                if (dist <= thresholdPx && dist < bestAbs) {
                    bestAbs = dist;
                    bestShift = shift;
                }
            }
        }
    }
    return (bestAbs <= thresholdPx) ? bestShift : 0;
}

void buildSnapGuides(const QVector<const Chunk*>& moving,
                     QPoint delta,
                     const QVector<const Chunk*>& statics,
                     QSize sourceFrame,
                     QVector<QLine>* outGuides)
{
    if (!outGuides) {
        return;
    }
    outGuides->clear();

    const bool hasFrame = sourceFrame.isValid() && !sourceFrame.isEmpty();

    auto addVGuide = [&](int x, int minY, int maxY) {
        const QLine line(x, minY, x, maxY);
        if (!outGuides->contains(line)) {
            outGuides->push_back(line);
        }
    };
    auto addHGuide = [&](int y, int minX, int maxX) {
        const QLine line(minX, y, maxX, y);
        if (!outGuides->contains(line)) {
            outGuides->push_back(line);
        }
    };

    for (const Chunk* m : moving) {
        const QRect mr = m->rect().translated(delta);
        const int mx1 = mr.x();
        const int mx2 = mr.x() + mr.width();
        const int my1 = mr.y();
        const int my2 = mr.y() + mr.height();

        if (hasFrame) {
            if (mx1 == 0 || mx2 == 0) {
                addVGuide(0, std::min(0, my1), std::max(sourceFrame.height(), my2));
            }
            if (mx1 == sourceFrame.width() || mx2 == sourceFrame.width()) {
                addVGuide(sourceFrame.width(), std::min(0, my1), std::max(sourceFrame.height(), my2));
            }
            if (my1 == 0 || my2 == 0) {
                addHGuide(0, std::min(0, mx1), std::max(sourceFrame.width(), mx2));
            }
            if (my1 == sourceFrame.height() || my2 == sourceFrame.height()) {
                addHGuide(sourceFrame.height(), std::min(0, mx1), std::max(sourceFrame.width(), mx2));
            }
        }

        for (const Chunk* s : statics) {
            const QRect sr = s->rect();
            const int sx1 = sr.x();
            const int sx2 = sr.x() + sr.width();
            const int sy1 = sr.y();
            const int sy2 = sr.y() + sr.height();

            if (mx1 == sx1 || mx2 == sx1) {
                addVGuide(sx1, std::min(my1, sy1), std::max(my2, sy2));
            }
            if (mx1 == sx2 || mx2 == sx2) {
                addVGuide(sx2, std::min(my1, sy1), std::max(my2, sy2));
            }
            if (my1 == sy1 || my2 == sy1) {
                addHGuide(sy1, std::min(mx1, sx1), std::max(mx2, sx2));
            }
            if (my1 == sy2 || my2 == sy2) {
                addHGuide(sy2, std::min(mx1, sx1), std::max(mx2, sx2));
            }
        }
    }
}

} // namespace

MoveResult LayoutPhysics::slideOrLeap(const ChunkModel& model,
                                      const QVector<int>& selectionIds,
                                      Direction dir,
                                      QSize sourceFrame,
                                      int openStridePx)
{
    const MovingUnit unit = collectMovingUnit(model, selectionIds);
    if (unit.moving.isEmpty()) {
        return MoveResult{MoveOutcome::NoTarget, {}, {}, QStringLiteral("No active chunk selected.")};
    }
    if (!unit.pinnedIds.isEmpty()) {
        return MoveResult{
            MoveOutcome::BlockedByPin,
            {},
            unit.pinnedIds,
            QStringLiteral("Chunk is pinned — press P to unpin."),
        };
    }

    const QVector<const Chunk*>& edgeSources =
        unit.allGhosted ? unit.staticAllActive : unit.staticNonGhosted;

    std::vector<int> chunkDeltas;
    std::vector<int> borderDeltas;

    auto addDelta = [](std::vector<int>& vec, int d) {
        if (d > 0) {
            vec.push_back(d);
        }
    };

    for (const Chunk* m : unit.moving) {
        const AxisSpan ms = projectRect(m->rect(), dir);

        for (const Chunk* s : edgeSources) {
            const AxisSpan ss = projectRect(s->rect(), dir);
            if (perpOverlap(ms, ss)) {
                addDelta(chunkDeltas, ss.alongStart - ms.alongEnd);
                addDelta(chunkDeltas, ss.alongEnd - ms.alongStart);
            } else if (perpGap(ms, ss) <= kCollinearProximityPx) {
                addDelta(chunkDeltas, ss.alongStart - ms.alongEnd);
                addDelta(chunkDeltas, ss.alongStart - ms.alongStart);
                addDelta(chunkDeltas, ss.alongEnd - ms.alongEnd);
            }
        }

        if (sourceFrame.isValid() && !sourceFrame.isEmpty()) {
            const AxisSpan fs = projectRect(QRect(QPoint(0, 0), sourceFrame), dir);
            addDelta(borderDeltas, fs.alongStart - ms.alongEnd);
            addDelta(borderDeltas, fs.alongEnd - ms.alongEnd);
            addDelta(borderDeltas, fs.alongStart - ms.alongStart);
        }
    }

    std::vector<int> allCandidates = chunkDeltas;
    allCandidates.insert(allCandidates.end(), borderDeltas.begin(), borderDeltas.end());
    std::sort(allCandidates.begin(), allCandidates.end());
    allCandidates.erase(std::unique(allCandidates.begin(), allCandidates.end()), allCandidates.end());

    const QPoint axisUnit = unitVec(dir);

    for (int d : allCandidates) {
        const QPoint delta = axisUnit * d;
        if (unit.allGhosted || !movedUnitOverlapsStatics(unit.moving, delta, unit.staticNonGhosted)) {
            const bool isChunkStop =
                std::find(chunkDeltas.begin(), chunkDeltas.end(), d) != chunkDeltas.end();
            const MoveOutcome outcome =
                isChunkStop ? MoveOutcome::Moved : MoveOutcome::SnappedToBorder;
            return MoveResult{outcome, buildTranslatedPositions(unit.moving, delta), {}, {}};
        }
    }

    const int stride = std::max(1, openStridePx);
    const QPoint delta = axisUnit * stride;
    return MoveResult{MoveOutcome::Moved, buildTranslatedPositions(unit.moving, delta), {}, {}};
}

MoveResult LayoutPhysics::swapAdjacent(const ChunkModel& model, int chunkId, Direction dir)
{
    const Chunk* a = model.find(chunkId);
    if (!a || a->staged) {
        return MoveResult{MoveOutcome::NoTarget, {}, {}, QStringLiteral("No active chunk selected.")};
    }
    if (a->pinned) {
        return MoveResult{
            MoveOutcome::BlockedByPin,
            {},
            {a->id},
            QStringLiteral("Selected chunk is pinned — press P to unpin."),
        };
    }
    if (a->ghosted) {
        return MoveResult{
            MoveOutcome::NoTarget,
            {},
            {},
            QStringLiteral("Unghost chunk before swapping."),
        };
    }

    const AxisSpan as = projectRect(a->rect(), dir);
    const Chunk* bestNeighbor = nullptr;
    int bestGap = std::numeric_limits<int>::max();
    int bestPerpOverlap = -1;

    for (const Chunk& cand : model.chunks()) {
        if (cand.id == a->id || cand.staged || cand.ghosted) {
            continue;
        }
        const AxisSpan cs = projectRect(cand.rect(), dir);
        const int overlap = perpOverlapLength(as, cs);
        if (overlap <= 0 || cs.alongStart < as.alongEnd) {
            continue;
        }
        const int gap = cs.alongStart - as.alongEnd;
        if (gap < bestGap || (gap == bestGap && overlap > bestPerpOverlap)
            || (gap == bestGap && overlap == bestPerpOverlap && bestNeighbor
                && cand.id < bestNeighbor->id)) {
            bestGap = gap;
            bestPerpOverlap = overlap;
            bestNeighbor = &cand;
        }
    }

    if (!bestNeighbor) {
        return MoveResult{
            MoveOutcome::NoTarget,
            {},
            {},
            QStringLiteral("No adjacent chunk in that direction."),
        };
    }

    if (bestNeighbor->pinned) {
        return MoveResult{
            MoveOutcome::BlockedByPin,
            {},
            {bestNeighbor->id},
            QStringLiteral("Blocked by pinned chunk."),
        };
    }

    const bool horizontal = (dir == Direction::Left || dir == Direction::Right);
    const int bNewPerp = horizontal ? a->pos.y() : a->pos.x();
    const int aNewPerp = horizontal ? bestNeighbor->pos.y() : bestNeighbor->pos.x();

    QPoint aNewPos;
    QPoint bNewPos;
    if (dir == Direction::Right) {
        bNewPos = QPoint(a->pos.x(), bNewPerp);
        aNewPos = QPoint(a->pos.x() + bestNeighbor->size.width() + bestGap, aNewPerp);
    } else if (dir == Direction::Left) {
        const int rightEdge = a->pos.x() + a->size.width();
        bNewPos = QPoint(rightEdge - bestNeighbor->size.width(), bNewPerp);
        aNewPos = QPoint(rightEdge - bestNeighbor->size.width() - bestGap - a->size.width(),
                         aNewPerp);
    } else if (dir == Direction::Down) {
        bNewPos = QPoint(bNewPerp, a->pos.y());
        aNewPos = QPoint(aNewPerp, a->pos.y() + bestNeighbor->size.height() + bestGap);
    } else {
        const int bottomEdge = a->pos.y() + a->size.height();
        bNewPos = QPoint(bNewPerp, bottomEdge - bestNeighbor->size.height());
        aNewPos = QPoint(aNewPerp,
                         bottomEdge - bestNeighbor->size.height() - bestGap - a->size.height());
    }

    const QRect aNewRect(aNewPos, a->size);
    const QRect bNewRect(bNewPos, bestNeighbor->size);

    QVector<int> blockers;
    if (ChunkModel::rectsOverlap(aNewRect, bNewRect)) {
        blockers.push_back(bestNeighbor->id);
    }

    for (const Chunk& s : model.chunks()) {
        if (s.id == a->id || s.id == bestNeighbor->id || s.staged || s.ghosted) {
            continue;
        }
        const QRect sr = s.rect();
        if (ChunkModel::rectsOverlap(aNewRect, sr) || ChunkModel::rectsOverlap(bNewRect, sr)) {
            blockers.push_back(s.id);
        }
    }

    if (!blockers.isEmpty()) {
        return MoveResult{
            MoveOutcome::BlockedByCollision,
            {},
            blockers,
            QStringLiteral("Sizes collide — press G to Ghost."),
        };
    }

    QMap<int, QPoint> positions;
    positions.insert(a->id, aNewPos);
    positions.insert(bestNeighbor->id, bNewPos);
    return MoveResult{MoveOutcome::Moved, positions, {}, {}};
}

MoveResult LayoutPhysics::fineNudge(const ChunkModel& model,
                                    const QVector<int>& selectionIds,
                                    Direction dir,
                                    int stepPx)
{
    if (stepPx <= 0) {
        return MoveResult{MoveOutcome::NoTarget, {}, {}, {}};
    }

    const MovingUnit unit = collectMovingUnit(model, selectionIds);
    if (unit.moving.isEmpty()) {
        return MoveResult{MoveOutcome::NoTarget, {}, {}, QStringLiteral("No active chunk selected.")};
    }
    if (!unit.pinnedIds.isEmpty()) {
        return MoveResult{
            MoveOutcome::BlockedByPin,
            {},
            unit.pinnedIds,
            QStringLiteral("Chunk is pinned — press P to unpin."),
        };
    }

    if (unit.allGhosted) {
        const QPoint delta = unitVec(dir) * stepPx;
        return MoveResult{MoveOutcome::Moved, buildTranslatedPositions(unit.moving, delta), {}, {}};
    }

    int maxAllowed = stepPx;
    QVector<int> blockers;

    for (const Chunk* m : unit.moving) {
        if (m->ghosted) {
            continue;
        }
        const AxisSpan ms = projectRect(m->rect(), dir);
        for (const Chunk* s : unit.staticNonGhosted) {
            const AxisSpan ss = projectRect(s->rect(), dir);
            if (!perpOverlap(ms, ss) || ss.alongStart < ms.alongEnd) {
                continue;
            }
            const int clearance = ss.alongStart - ms.alongEnd;
            if (clearance < maxAllowed) {
                maxAllowed = clearance;
                blockers.clear();
                blockers.push_back(s->id);
            } else if (clearance == maxAllowed && !blockers.contains(s->id)) {
                blockers.push_back(s->id);
            }
        }
    }

    if (maxAllowed <= 0) {
        return MoveResult{
            MoveOutcome::BlockedByCollision,
            {},
            blockers,
            QStringLiteral("Blocked by neighbor — use Arrows to Leap or G to Ghost."),
        };
    }

    const QPoint delta = unitVec(dir) * maxAllowed;
    return MoveResult{MoveOutcome::Moved, buildTranslatedPositions(unit.moving, delta), {}, {}};
}

QPoint LayoutPhysics::snapDragPosition(const ChunkModel& model,
                                       const QVector<int>& selectionIds,
                                       QPoint proposedTopLeft,
                                       QSize sourceFrame,
                                       int snapThresholdPx,
                                       QVector<QLine>* outGuides)
{
    if (outGuides) {
        outGuides->clear();
    }

    const MovingUnit unit = collectMovingUnit(model, selectionIds);
    if (unit.moving.isEmpty()) {
        return proposedTopLeft;
    }
    if (!unit.pinnedIds.isEmpty()) {
        return unit.bounds.topLeft();
    }

    const QPoint origTopLeft = unit.bounds.topLeft();
    QPoint delta = proposedTopLeft - origTopLeft;

    const QVector<const Chunk*>& snapSources =
        unit.allGhosted ? unit.staticAllActive : unit.staticNonGhosted;

    std::vector<int> targetXs;
    std::vector<int> targetYs;
    collectTargetEdges(snapSources, sourceFrame, targetXs, targetYs);

    const int snapDx = findBestAxisSnap(unit.moving, delta, true, targetXs, snapThresholdPx);
    const int snapDy = findBestAxisSnap(unit.moving, delta, false, targetYs, snapThresholdPx);
    QPoint snappedDelta = delta + QPoint(snapDx, snapDy);

    if (unit.allGhosted || !movedUnitOverlapsStatics(unit.moving, snappedDelta, unit.staticNonGhosted)) {
        buildSnapGuides(unit.moving, snappedDelta, snapSources, sourceFrame, outGuides);
        return origTopLeft + snappedDelta;
    }

    // Snap alone created an overlap: test un-snapped axes first.
    for (const QPoint& trialDelta : {QPoint(delta.x() + snapDx, delta.y()),
                                     QPoint(delta.x(), delta.y() + snapDy),
                                     delta}) {
        if (!movedUnitOverlapsStatics(unit.moving, trialDelta, unit.staticNonGhosted)) {
            buildSnapGuides(unit.moving, trialDelta, snapSources, sourceFrame, outGuides);
            return origTopLeft + trialDelta;
        }
    }

    // Push out flush from overlapping static chunks along closest valid candidate.
    std::vector<int> candDx{delta.x(), 0};
    std::vector<int> candDy{delta.y(), 0};

    for (const Chunk* m : unit.moving) {
        const QRect mr = m->rect().translated(delta);
        for (const Chunk* s : unit.staticNonGhosted) {
            const QRect sr = s->rect();
            if (!ChunkModel::rectsOverlap(mr, sr)) {
                continue;
            }
            candDx.push_back(sr.x() - (m->pos.x() + m->size.width()));
            candDx.push_back((sr.x() + sr.width()) - m->pos.x());
            candDy.push_back(sr.y() - (m->pos.y() + m->size.height()));
            candDy.push_back((sr.y() + sr.height()) - m->pos.y());
        }
    }

    std::sort(candDx.begin(), candDx.end());
    candDx.erase(std::unique(candDx.begin(), candDx.end()), candDx.end());
    std::sort(candDy.begin(), candDy.end());
    candDy.erase(std::unique(candDy.begin(), candDy.end()), candDy.end());

    QPoint bestDelta(0, 0);
    qint64 bestDistSq = std::numeric_limits<qint64>::max();
    bool found = false;

    for (int dx : candDx) {
        for (int dy : candDy) {
            const QPoint trial(dx, dy);
            const qint64 rx = dx - delta.x();
            const qint64 ry = dy - delta.y();
            const qint64 distSq = rx * rx + ry * ry;
            if (distSq >= bestDistSq) {
                continue;
            }
            if (!movedUnitOverlapsStatics(unit.moving, trial, unit.staticNonGhosted)) {
                bestDistSq = distSq;
                bestDelta = trial;
                found = true;
            }
        }
    }

    if (!found) {
        bestDelta = QPoint(0, 0);
    }

    buildSnapGuides(unit.moving, bestDelta, snapSources, sourceFrame, outGuides);
    return origTopLeft + bestDelta;
}

MoveResult LayoutPhysics::unghost(const ChunkModel& model,
                                  const QVector<int>& selectionIds,
                                  QSize sourceFrame,
                                  int snapThresholdPx)
{
    const MovingUnit unit = collectMovingUnit(model, selectionIds);
    if (unit.moving.isEmpty()) {
        return MoveResult{MoveOutcome::NoTarget, {}, {}, QStringLiteral("No active chunk selected.")};
    }
    if (!unit.pinnedIds.isEmpty()) {
        return MoveResult{
            MoveOutcome::BlockedByPin,
            {},
            unit.pinnedIds,
            QStringLiteral("Chunk is pinned — press P to unpin."),
        };
    }

    if (!movedUnitOverlapsStatics(unit.moving, QPoint(0, 0), unit.staticNonGhosted, true)) {
        QPoint bestDelta(0, 0);
        if (snapThresholdPx > 0) {
            std::vector<int> targetXs;
            std::vector<int> targetYs;
            collectTargetEdges(unit.staticNonGhosted, sourceFrame, targetXs, targetYs);
            const int sx =
                findBestAxisSnap(unit.moving, bestDelta, true, targetXs, snapThresholdPx);
            if (sx != 0
                && !movedUnitOverlapsStatics(unit.moving,
                                             bestDelta + QPoint(sx, 0),
                                             unit.staticNonGhosted,
                                             true)) {
                bestDelta.rx() += sx;
            }
            const int sy =
                findBestAxisSnap(unit.moving, bestDelta, false, targetYs, snapThresholdPx);
            if (sy != 0
                && !movedUnitOverlapsStatics(unit.moving,
                                             bestDelta + QPoint(0, sy),
                                             unit.staticNonGhosted,
                                             true)) {
                bestDelta.ry() += sy;
            }
        }
        return MoveResult{MoveOutcome::Moved, buildTranslatedPositions(unit.moving, bestDelta), {}, {}};
    }

    std::vector<int> candDx{0};
    std::vector<int> candDy{0};

    const bool hasFrame = sourceFrame.isValid() && !sourceFrame.isEmpty();
    if (hasFrame) {
        candDx.push_back(0 - unit.bounds.x());
        candDx.push_back(sourceFrame.width() - (unit.bounds.x() + unit.bounds.width()));
        candDy.push_back(0 - unit.bounds.y());
        candDy.push_back(sourceFrame.height() - (unit.bounds.y() + unit.bounds.height()));
    }

    for (const Chunk* m : unit.moving) {
        const int mx1 = m->pos.x();
        const int mx2 = m->pos.x() + m->size.width();
        const int my1 = m->pos.y();
        const int my2 = m->pos.y() + m->size.height();

        for (const Chunk* s : unit.staticNonGhosted) {
            const int sx1 = s->pos.x();
            const int sx2 = s->pos.x() + s->size.width();
            const int sy1 = s->pos.y();
            const int sy2 = s->pos.y() + s->size.height();

            candDx.push_back(sx1 - mx2);
            candDx.push_back(sx2 - mx1);
            candDx.push_back(sx1 - mx1);
            candDx.push_back(sx2 - mx2);

            candDy.push_back(sy1 - my2);
            candDy.push_back(sy2 - my1);
            candDy.push_back(sy1 - my1);
            candDy.push_back(sy2 - my2);
        }
    }

    auto sortByMag = [](std::vector<int>& vec) {
        std::sort(vec.begin(), vec.end());
        vec.erase(std::unique(vec.begin(), vec.end()), vec.end());
        std::sort(vec.begin(), vec.end(), [](int a, int b) {
            const int aa = std::abs(a);
            const int bb = std::abs(b);
            if (aa != bb) {
                return aa < bb;
            }
            return a < b;
        });
    };
    sortByMag(candDx);
    sortByMag(candDy);

    QPoint bestDelta(0, 0);
    qint64 bestDistSq = std::numeric_limits<qint64>::max();
    bool found = false;

    for (int dx : candDx) {
        const qint64 dxSq = static_cast<qint64>(dx) * dx;
        if (dxSq >= bestDistSq) {
            break;
        }
        for (int dy : candDy) {
            const qint64 distSq = dxSq + static_cast<qint64>(dy) * dy;
            if (distSq >= bestDistSq) {
                break;
            }
            const QPoint trial(dx, dy);
            if (!movedUnitOverlapsStatics(unit.moving, trial, unit.staticNonGhosted, true)) {
                bestDistSq = distSq;
                bestDelta = trial;
                found = true;
            }
        }
    }

    if (!found) {
        return MoveResult{
            MoveOutcome::BlockedByCollision,
            {},
            {},
            QStringLiteral("Cannot find non-overlapping slot to unghost."),
        };
    }

    // Refine perpendicular magnetic snap if one axis stayed near an alignment edge.
    if (snapThresholdPx > 0) {
        std::vector<int> targetXs;
        std::vector<int> targetYs;
        collectTargetEdges(unit.staticNonGhosted, sourceFrame, targetXs, targetYs);
        if (bestDelta.x() == 0) {
            const int sx =
                findBestAxisSnap(unit.moving, bestDelta, true, targetXs, snapThresholdPx);
            if (sx != 0
                && !movedUnitOverlapsStatics(unit.moving,
                                             bestDelta + QPoint(sx, 0),
                                             unit.staticNonGhosted,
                                             true)) {
                bestDelta.rx() += sx;
            }
        }
        if (bestDelta.y() == 0) {
            const int sy =
                findBestAxisSnap(unit.moving, bestDelta, false, targetYs, snapThresholdPx);
            if (sy != 0
                && !movedUnitOverlapsStatics(unit.moving,
                                             bestDelta + QPoint(0, sy),
                                             unit.staticNonGhosted,
                                             true)) {
                bestDelta.ry() += sy;
            }
        }
    }

    return MoveResult{MoveOutcome::Moved, buildTranslatedPositions(unit.moving, bestDelta), {}, {}};
}

MoveResult LayoutPhysics::cycleEdgeAlign(const ChunkModel& model, int chunkId)
{
    const Chunk* a = model.find(chunkId);
    if (!a || a->staged) {
        return MoveResult{MoveOutcome::NoTarget, {}, {}, QStringLiteral("No active chunk selected.")};
    }
    if (a->pinned) {
        return MoveResult{
            MoveOutcome::BlockedByPin,
            {},
            {a->id},
            QStringLiteral("Chunk is pinned — press P to unpin."),
        };
    }

    const int ax1 = a->pos.x();
    const int ax2 = a->pos.x() + a->size.width();
    const int ay1 = a->pos.y();
    const int ay2 = a->pos.y() + a->size.height();

    struct FlushNeighbor {
        const Chunk* chunk = nullptr;
        bool horizontalContact = false; // Left/Right contact -> cycle Y
        int sharedEdgeLen = 0;
        int spanDiff = 0;
    };

    std::optional<FlushNeighbor> best;

    for (const Chunk& s : model.chunks()) {
        if (s.id == a->id || s.staged || s.ghosted) {
            continue;
        }
        const int sx1 = s.pos.x();
        const int sx2 = s.pos.x() + s.size.width();
        const int sy1 = s.pos.y();
        const int sy2 = s.pos.y() + s.size.height();

        auto consider = [&](bool hContact, int sharedLen, int spanDiff) {
            if (sharedLen <= 0) {
                return;
            }
            if (!best.has_value()
                || (spanDiff > 0) > (best->spanDiff > 0)
                || ((spanDiff > 0) == (best->spanDiff > 0) && sharedLen > best->sharedEdgeLen)) {
                best = FlushNeighbor{&s, hContact, sharedLen, spanDiff};
            }
        };

        if (sx2 == ax1 || sx1 == ax2) {
            const int sharedY = std::min(ay2, sy2) - std::max(ay1, sy1);
            consider(true, sharedY, std::abs(s.size.height() - a->size.height()));
        }
        if (sy2 == ay1 || sy1 == ay2) {
            const int sharedX = std::min(ax2, sx2) - std::max(ax1, sx1);
            consider(false, sharedX, std::abs(s.size.width() - a->size.width()));
        }
    }

    if (!best.has_value()) {
        return MoveResult{
            MoveOutcome::NoTarget,
            {},
            {},
            QStringLiteral("Chunk must be flush against a neighbor to cycle alignment."),
        };
    }

    const Chunk* n = best->chunk;
    QVector<QPoint> targets;
    if (best->horizontalContact) {
        const int yTop = n->pos.y();
        const int yCenter = n->pos.y() + (n->size.height() - a->size.height()) / 2;
        const int yBottom = n->pos.y() + n->size.height() - a->size.height();
        for (int y : {yTop, yCenter, yBottom}) {
            const QPoint pt(a->pos.x(), y);
            if (!targets.contains(pt)) {
                targets.push_back(pt);
            }
        }
    } else {
        const int xLeft = n->pos.x();
        const int xCenter = n->pos.x() + (n->size.width() - a->size.width()) / 2;
        const int xRight = n->pos.x() + n->size.width() - a->size.width();
        for (int x : {xLeft, xCenter, xRight}) {
            const QPoint pt(x, a->pos.y());
            if (!targets.contains(pt)) {
                targets.push_back(pt);
            }
        }
    }

    if (targets.size() <= 1 && targets.contains(a->pos)) {
        return MoveResult{
            MoveOutcome::NoTarget,
            {},
            {},
            QStringLiteral("Chunk already matches neighbor span."),
        };
    }

    int curIdx = -1;
    for (int i = 0; i < targets.size(); ++i) {
        if (targets[i] == a->pos) {
            curIdx = i;
            break;
        }
    }

    QVector<int> blockers;
    for (int step = 1; step <= targets.size(); ++step) {
        const QPoint candidate = targets[(curIdx + step) % targets.size()];
        if (candidate == a->pos) {
            continue;
        }
        const QRect candRect(candidate, a->size);
        bool collides = false;
        if (!a->ghosted) {
            for (const Chunk& s : model.chunks()) {
                if (s.id == a->id || s.staged || s.ghosted) {
                    continue;
                }
                if (ChunkModel::rectsOverlap(candRect, s.rect())) {
                    collides = true;
                    if (!blockers.contains(s.id)) {
                        blockers.push_back(s.id);
                    }
                }
            }
        }
        if (!collides) {
            return MoveResult{MoveOutcome::Moved, {{a->id, candidate}}, {}, {}};
        }
    }

    return MoveResult{
        MoveOutcome::BlockedByCollision,
        {},
        blockers,
        QStringLiteral("Edge alignment target blocked by neighbor."),
    };
}

MoveResult LayoutPhysics::applyRippleBand(const ChunkModel& model,
                                          CutOrientation ori,
                                          int lineCoord,
                                          int deltaPx)
{
    if (deltaPx == 0) {
        return MoveResult{MoveOutcome::NoTarget, {}, {}, {}};
    }

    const Direction travelDir = (ori == CutOrientation::Horizontal)
        ? (deltaPx > 0 ? Direction::Down : Direction::Up)
        : (deltaPx > 0 ? Direction::Right : Direction::Left);

    auto axisStart = [ori](const Chunk& c) {
        return (ori == CutOrientation::Horizontal) ? c.pos.y() : c.pos.x();
    };

    QVector<const Chunk*> moving;
    QVector<const Chunk*> fixed;
    QVector<int> downstreamPinnedIds;

    for (const Chunk& c : model.chunks()) {
        if (c.staged) {
            continue;
        }
        if (axisStart(c) >= lineCoord) {
            if (c.pinned) {
                fixed.push_back(&c);
                downstreamPinnedIds.push_back(c.id);
            } else {
                moving.push_back(&c);
            }
        } else {
            fixed.push_back(&c);
        }
    }

    if (moving.isEmpty()) {
        if (!downstreamPinnedIds.isEmpty()) {
            return MoveResult{
                MoveOutcome::BlockedByPin,
                {},
                downstreamPinnedIds,
                QStringLiteral("Pinned chunks block ripple band."),
            };
        }
        return MoveResult{
            MoveOutcome::NoTarget,
            {},
            {},
            QStringLiteral("No chunks on downstream side of ripple band."),
        };
    }

    int maxMove = std::abs(deltaPx);
    QVector<int> blockers;
    bool blockedByPin = false;

    for (const Chunk* m : moving) {
        if (m->ghosted) {
            continue;
        }
        const AxisSpan ms = projectRect(m->rect(), travelDir);
        for (const Chunk* f : fixed) {
            if (f->ghosted) {
                continue;
            }
            const AxisSpan fs = projectRect(f->rect(), travelDir);
            if (!perpOverlap(ms, fs) || fs.alongStart < ms.alongEnd) {
                continue;
            }
            const int clearance = fs.alongStart - ms.alongEnd;
            if (clearance < maxMove) {
                maxMove = clearance;
                blockers.clear();
                blockers.push_back(f->id);
                blockedByPin = f->pinned;
            } else if (clearance == maxMove) {
                if (!blockers.contains(f->id)) {
                    blockers.push_back(f->id);
                }
                blockedByPin = blockedByPin || f->pinned;
            }
        }
    }

    if (maxMove <= 0) {
        return MoveResult{
            blockedByPin ? MoveOutcome::BlockedByPin : MoveOutcome::BlockedByCollision,
            {},
            blockers,
            blockedByPin ? QStringLiteral("Blocked by pinned chunk.")
                         : QStringLiteral("Ripple band cannot collapse past touching chunks."),
        };
    }

    const int signedDelta = (deltaPx > 0) ? maxMove : -maxMove;
    const QPoint shift = (ori == CutOrientation::Horizontal) ? QPoint(0, signedDelta)
                                                             : QPoint(signedDelta, 0);

    return MoveResult{MoveOutcome::Moved, buildTranslatedPositions(moving, shift), {}, {}};
}

MoveResult LayoutPhysics::resetToOriginal(const ChunkModel& model, int chunkId, bool* outNeedsGhost)
{
    if (outNeedsGhost) {
        *outNeedsGhost = false;
    }

    const Chunk* a = model.find(chunkId);
    if (!a || a->staged) {
        return MoveResult{MoveOutcome::NoTarget, {}, {}, QStringLiteral("No active chunk selected.")};
    }
    if (a->pinned) {
        return MoveResult{
            MoveOutcome::BlockedByPin,
            {},
            {a->id},
            QStringLiteral("Chunk is pinned — press P to unpin."),
        };
    }
    if (!a->originalRect.isValid() || a->originalRect.isEmpty()) {
        return MoveResult{MoveOutcome::NoTarget, {}, {}, QStringLiteral("No original rect recorded.")};
    }

    const QPoint origPos = a->originalRect.topLeft();
    const QRect origRect(origPos, a->size);

    QVector<int> blockers;
    for (const Chunk& s : model.chunks()) {
        if (s.id == a->id || s.staged || s.ghosted) {
            continue;
        }
        if (ChunkModel::rectsOverlap(origRect, s.rect())) {
            blockers.push_back(s.id);
        }
    }

    const bool needsGhost = !blockers.isEmpty();
    if (outNeedsGhost) {
        *outNeedsGhost = needsGhost;
    }

    if (a->pos == origPos && a->ghosted == needsGhost) {
        return MoveResult{MoveOutcome::NoTarget, {}, {}, {}};
    }

    return MoveResult{
        MoveOutcome::Moved,
        {{a->id, origPos}},
        blockers,
        needsGhost ? QStringLiteral("Original slot occupied — entered Ghost mode.") : QString(),
    };
}
