#include "core/SliceGraph.h"

#include <QJsonArray>
#include <QQueue>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <map>
#include <tuple>
#include <vector>

namespace {

CutOrientation oppositeOrientation(CutOrientation orientation)
{
    return orientation == CutOrientation::Horizontal ? CutOrientation::Vertical
                                                      : CutOrientation::Horizontal;
}

QString orientationToString(CutOrientation orientation)
{
    return orientation == CutOrientation::Horizontal ? QStringLiteral("horizontal")
                                                      : QStringLiteral("vertical");
}

std::optional<CutOrientation> orientationFromString(const QString& value)
{
    const QString lowered = value.trimmed().toLower();
    if (lowered == QStringLiteral("horizontal") || lowered == QStringLiteral("h")) {
        return CutOrientation::Horizontal;
    }
    if (lowered == QStringLiteral("vertical") || lowered == QStringLiteral("v")) {
        return CutOrientation::Vertical;
    }
    return std::nullopt;
}

bool intervalsCoverPoint(const QVector<QPair<int, int>>& intervals, int pos)
{
    for (const auto& iv : intervals) {
        if (iv.first <= pos && pos <= iv.second) {
            return true;
        }
        if (iv.first > pos) {
            break;
        }
    }
    return false;
}

} // namespace

SliceGraph::SliceGraph(QSize imageSize)
    : m_imageSize(imageSize)
{
}

bool SliceGraph::isEmpty() const
{
    return m_hIntervals.isEmpty() && m_vIntervals.isEmpty();
}

void SliceGraph::clear()
{
    m_hIntervals.clear();
    m_vIntervals.clear();
    m_atomicEntries.clear();
    m_prunedH.clear();
    m_prunedV.clear();
    m_danglingSegments.clear();
}

bool SliceGraph::operator==(const SliceGraph& other) const
{
    return m_imageSize == other.m_imageSize && m_hIntervals == other.m_hIntervals
        && m_vIntervals == other.m_vIntervals;
}

bool SliceGraph::hasValidBounds() const
{
    return m_imageSize.isValid() && m_imageSize.width() > 0 && m_imageSize.height() > 0;
}

int SliceGraph::maxCoordFor(CutOrientation orientation) const
{
    return orientation == CutOrientation::Horizontal ? m_imageSize.height()
                                                     : m_imageSize.width();
}

int SliceGraph::maxLengthFor(CutOrientation orientation) const
{
    return orientation == CutOrientation::Horizontal ? m_imageSize.width()
                                                     : m_imageSize.height();
}

const SliceGraph::IntervalMap& SliceGraph::intervalsFor(CutOrientation orientation) const
{
    return orientation == CutOrientation::Horizontal ? m_hIntervals : m_vIntervals;
}

SliceGraph::IntervalMap& SliceGraph::intervalsFor(CutOrientation orientation)
{
    return orientation == CutOrientation::Horizontal ? m_hIntervals : m_vIntervals;
}

const SliceGraph::AtomicEntry* SliceGraph::findAtomicEntry(int atomicSegId) const
{
    for (const AtomicEntry& entry : m_atomicEntries) {
        if (entry.segment.id == atomicSegId) {
            return &entry;
        }
    }
    return nullptr;
}

bool SliceGraph::isCoveredBy(const IntervalMap& map, int coord, int start, int end)
{
    const auto it = map.constFind(coord);
    if (it == map.constEnd()) {
        return false;
    }
    for (const Interval& iv : *it) {
        if (iv.first <= start && end <= iv.second) {
            return true;
        }
        if (iv.first > start) {
            break;
        }
    }
    return false;
}

void SliceGraph::mergeAndNormalizeLine(IntervalMap& map, int coord)
{
    auto it = map.find(coord);
    if (it == map.end()) {
        return;
    }

    QVector<Interval>& list = *it;
    list.erase(std::remove_if(list.begin(), list.end(), [](const Interval& iv) {
                   return iv.first >= iv.second;
               }),
               list.end());

    if (list.isEmpty()) {
        map.erase(it);
        return;
    }

    std::sort(list.begin(), list.end(), [](const Interval& a, const Interval& b) {
        if (a.first != b.first) {
            return a.first < b.first;
        }
        return a.second < b.second;
    });

    QVector<Interval> merged;
    merged.reserve(list.size());
    merged.push_back(list.first());
    for (int i = 1; i < list.size(); ++i) {
        if (list[i].first <= merged.back().second) {
            merged.back().second = std::max(merged.back().second, list[i].second);
        } else {
            merged.push_back(list[i]);
        }
    }
    list = std::move(merged);
}

SliceGraph::IntervalMap SliceGraph::trimDanglingPass(const IntervalMap& primary,
                                                       const IntervalMap& perp,
                                                       int maxLen,
                                                       bool* changedOut)
{
    IntervalMap result;

    for (auto it = primary.constBegin(); it != primary.constEnd(); ++it) {
        const int coord = it.key();
        QVector<Interval> kept;

        for (const Interval& iv : it.value()) {
            const int s = iv.first;
            const int e = iv.second;

            bool hasAnchor = false;
            int minAnchor = std::numeric_limits<int>::max();
            int maxAnchor = std::numeric_limits<int>::min();

            auto recordAnchor = [&](int pos) {
                hasAnchor = true;
                minAnchor = std::min(minAnchor, pos);
                maxAnchor = std::max(maxAnchor, pos);
            };

            if (s == 0) {
                recordAnchor(0);
            }
            if (e == maxLen) {
                recordAnchor(maxLen);
            }

            for (auto pIt = perp.lowerBound(s); pIt != perp.constEnd(); ++pIt) {
                const int pCoord = pIt.key();
                if (pCoord > e) {
                    break;
                }
                if (intervalsCoverPoint(pIt.value(), coord)) {
                    recordAnchor(pCoord);
                }
            }

            if (!hasAnchor || minAnchor >= maxAnchor) {
                *changedOut = true;
                continue;
            }

            if (minAnchor != s || maxAnchor != e) {
                *changedOut = true;
            }
            kept.push_back(Interval{minAnchor, maxAnchor});
        }

        if (!kept.isEmpty()) {
            result.insert(coord, std::move(kept));
        }
    }

    return result;
}

void SliceGraph::rebuildDerivedState()
{
    std::map<std::tuple<int, int, int, int>, int> prevIds;
    for (const AtomicEntry& entry : m_atomicEntries) {
        prevIds[{static_cast<int>(entry.segment.orientation),
                 entry.segment.coord,
                 entry.segment.start,
                 entry.segment.end}] = entry.segment.id;
    }

    QVector<AtomicEntry> nextEntries;

    auto splitOrientation = [&](CutOrientation ori,
                                const IntervalMap& primary,
                                const IntervalMap& perp) {
        for (auto it = primary.constBegin(); it != primary.constEnd(); ++it) {
            const int coord = it.key();
            for (const Interval& iv : it.value()) {
                QVector<int> splits;
                splits.push_back(iv.first);

                for (auto pIt = perp.upperBound(iv.first); pIt != perp.constEnd(); ++pIt) {
                    const int pCoord = pIt.key();
                    if (pCoord >= iv.second) {
                        break;
                    }
                    if (intervalsCoverPoint(pIt.value(), coord)) {
                        splits.push_back(pCoord);
                    }
                }
                splits.push_back(iv.second);

                for (int i = 0; i + 1 < splits.size(); ++i) {
                    const int segStart = splits[i];
                    const int segEnd = splits[i + 1];
                    if (segStart >= segEnd) {
                        continue;
                    }

                    const auto key = std::make_tuple(
                        static_cast<int>(ori), coord, segStart, segEnd);
                    const auto idIt = prevIds.find(key);
                    const int segId = (idIt != prevIds.end()) ? idIt->second : m_nextSegmentId++;

                    AtomicEntry entry;
                    entry.segment = CutSegment{segId, ori, coord, segStart, segEnd};
                    entry.parentStart = iv.first;
                    entry.parentEnd = iv.second;
                    nextEntries.push_back(entry);
                }
            }
        }
    };

    splitOrientation(CutOrientation::Horizontal, m_hIntervals, m_vIntervals);
    splitOrientation(CutOrientation::Vertical, m_vIntervals, m_hIntervals);
    m_atomicEntries = std::move(nextEntries);

    // Iteratively prune dangling interval endpoints without mutating stored user segments.
    IntervalMap curH = m_hIntervals;
    IntervalMap curV = m_vIntervals;
    if (hasValidBounds()) {
        bool changed = true;
        while (changed) {
            changed = false;
            curH = trimDanglingPass(curH, curV, m_imageSize.width(), &changed);
            curV = trimDanglingPass(curV, curH, m_imageSize.height(), &changed);
        }
    } else {
        curH.clear();
        curV.clear();
    }
    m_prunedH = std::move(curH);
    m_prunedV = std::move(curV);

    m_danglingSegments.clear();
    for (const AtomicEntry& entry : m_atomicEntries) {
        const CutSegment& seg = entry.segment;
        const IntervalMap& pruned =
            (seg.orientation == CutOrientation::Horizontal) ? m_prunedH : m_prunedV;
        if (!isCoveredBy(pruned, seg.coord, seg.start, seg.end)) {
            m_danglingSegments.push_back(seg);
        }
    }
}

CutSegment SliceGraph::previewCut(CutOrientation orientation, QPoint cursorPt, CutMode mode) const
{
    if (!hasValidBounds()) {
        return CutSegment{-1, orientation, 0, 0, 0};
    }

    const int coord =
        (orientation == CutOrientation::Horizontal) ? cursorPt.y() : cursorPt.x();
    const int along =
        (orientation == CutOrientation::Horizontal) ? cursorPt.x() : cursorPt.y();

    const int maxCoord = maxCoordFor(orientation);
    const int maxLen = maxLengthFor(orientation);

    if (coord <= 0 || coord >= maxCoord || along < 0 || along > maxLen) {
        return CutSegment{-1, orientation, coord, 0, 0};
    }

    if (mode == CutMode::Cull) {
        return CutSegment{-1, orientation, coord, 0, maxLen};
    }

    // StopAtPath: find nearest perpendicular boundaries at or around `along`.
    int start = 0;
    int end = maxLen;
    const IntervalMap& perp = intervalsFor(oppositeOrientation(orientation));

    for (auto it = perp.constBegin(); it != perp.constEnd(); ++it) {
        const int pCoord = it.key();
        if (!intervalsCoverPoint(it.value(), coord)) {
            continue;
        }
        if (pCoord <= along) {
            start = std::max(start, pCoord);
        }
        if (pCoord >= along) {
            end = std::min(end, pCoord);
            break;
        }
    }

    if (start >= end) {
        return CutSegment{-1, orientation, coord, 0, 0};
    }
    return CutSegment{-1, orientation, coord, start, end};
}

bool SliceGraph::addCut(CutOrientation orientation, QPoint cursorPt, CutMode mode)
{
    const CutSegment seg = previewCut(orientation, cursorPt, mode);
    if (seg.start >= seg.end) {
        return false;
    }
    return addRawSegment(seg.orientation, seg.coord, seg.start, seg.end);
}

bool SliceGraph::addRawSegment(CutOrientation orientation, int coord, int start, int end)
{
    if (!hasValidBounds()) {
        return false;
    }

    const int maxCoord = maxCoordFor(orientation);
    const int maxLen = maxLengthFor(orientation);
    if (coord <= 0 || coord >= maxCoord || start < 0 || end > maxLen || start >= end) {
        return false;
    }

    IntervalMap& map = intervalsFor(orientation);
    if (isCoveredBy(map, coord, start, end)) {
        return false;
    }

    map[coord].push_back(Interval{start, end});
    mergeAndNormalizeLine(map, coord);
    rebuildDerivedState();
    return true;
}

QVector<CutSegment> SliceGraph::atomicSegments() const
{
    QVector<CutSegment> result;
    result.reserve(m_atomicEntries.size());
    for (const AtomicEntry& entry : m_atomicEntries) {
        result.push_back(entry.segment);
    }
    return result;
}

std::optional<CutSegment> SliceGraph::hitTestSegment(QPointF pt, qreal tolerancePx) const
{
    if (tolerancePx < 0.0 || m_atomicEntries.isEmpty()) {
        return std::nullopt;
    }

    std::optional<CutSegment> best;
    qreal bestDist = tolerancePx;

    for (const AtomicEntry& entry : m_atomicEntries) {
        const CutSegment& seg = entry.segment;
        qreal dist = 0.0;
        if (seg.orientation == CutOrientation::Horizontal) {
            const qreal cx =
                std::clamp(pt.x(), static_cast<qreal>(seg.start), static_cast<qreal>(seg.end));
            dist = std::hypot(pt.x() - cx, pt.y() - static_cast<qreal>(seg.coord));
        } else {
            const qreal cy =
                std::clamp(pt.y(), static_cast<qreal>(seg.start), static_cast<qreal>(seg.end));
            dist = std::hypot(pt.x() - static_cast<qreal>(seg.coord), pt.y() - cy);
        }

        if (dist <= bestDist && (!best.has_value() || dist < bestDist)) {
            bestDist = dist;
            best = seg;
        }
    }

    return best;
}

bool SliceGraph::removeAtomicSegment(int atomicSegId)
{
    const AtomicEntry* found = findAtomicEntry(atomicSegId);
    if (!found) {
        return false;
    }

    const CutSegment seg = found->segment;
    IntervalMap& map = intervalsFor(seg.orientation);
    auto it = map.find(seg.coord);
    if (it == map.end()) {
        return false;
    }

    QVector<Interval> updated;
    bool removed = false;
    for (const Interval& iv : *it) {
        if (iv.first <= seg.start && seg.end <= iv.second) {
            if (iv.first < seg.start) {
                updated.push_back(Interval{iv.first, seg.start});
            }
            if (seg.end < iv.second) {
                updated.push_back(Interval{seg.end, iv.second});
            }
            removed = true;
        } else {
            updated.push_back(iv);
        }
    }

    if (!removed) {
        return false;
    }

    if (updated.isEmpty()) {
        map.erase(it);
    } else {
        *it = std::move(updated);
        mergeAndNormalizeLine(map, seg.coord);
    }

    rebuildDerivedState();
    return true;
}

bool SliceGraph::removeFullLine(int atomicSegId)
{
    const AtomicEntry* found = findAtomicEntry(atomicSegId);
    if (!found) {
        return false;
    }

    const CutOrientation ori = found->segment.orientation;
    const int coord = found->segment.coord;
    const int targetStart = found->parentStart;
    const int targetEnd = found->parentEnd;

    IntervalMap& map = intervalsFor(ori);
    auto it = map.find(coord);
    if (it == map.end()) {
        return false;
    }

    QVector<Interval>& list = *it;
    const int beforeSize = list.size();
    list.erase(std::remove_if(list.begin(),
                              list.end(),
                              [targetStart, targetEnd](const Interval& iv) {
                                  return iv.first == targetStart && iv.second == targetEnd;
                              }),
               list.end());

    if (list.size() == beforeSize) {
        return false;
    }

    if (list.isEmpty()) {
        map.erase(it);
    }

    rebuildDerivedState();
    return true;
}

bool SliceGraph::moveLine(int atomicSegId, int newCoord)
{
    if (!hasValidBounds()) {
        return false;
    }

    const AtomicEntry* found = findAtomicEntry(atomicSegId);
    if (!found) {
        return false;
    }

    const CutOrientation ori = found->segment.orientation;
    const int maxCoord = maxCoordFor(ori);
    if (maxCoord < 2) {
        return false;
    }

    const int oldCoord = found->segment.coord;
    const int lineStart = found->parentStart;
    const int lineEnd = found->parentEnd;
    const int targetCoord = std::clamp(newCoord, 1, maxCoord - 1);

    if (targetCoord == oldCoord) {
        return false;
    }

    // Reject moving onto an already-occupied overlapping collinear interval.
    IntervalMap& sameMap = intervalsFor(ori);
    const auto targetIt = sameMap.constFind(targetCoord);
    if (targetIt != sameMap.constEnd()) {
        for (const Interval& iv : *targetIt) {
            if (std::max(iv.first, lineStart) < std::min(iv.second, lineEnd)) {
                return false;
            }
        }
    }

    // Validate all attached perpendicular T-junction endpoints before mutating anything.
    struct PerpUpdate {
        int coord = 0;
        int index = -1;
        Interval updated;
    };
    QVector<PerpUpdate> perpUpdates;

    IntervalMap& perpMap = intervalsFor(oppositeOrientation(ori));
    for (auto pIt = perpMap.lowerBound(lineStart); pIt != perpMap.end(); ++pIt) {
        const int pCoord = pIt.key();
        if (pCoord > lineEnd) {
            break;
        }
        const QVector<Interval>& list = pIt.value();
        for (int idx = 0; idx < list.size(); ++idx) {
            const Interval& iv = list[idx];
            if (iv.first != oldCoord && iv.second != oldCoord) {
                continue;
            }

            Interval nextIv = iv;
            if (iv.first == oldCoord) {
                nextIv.first = targetCoord;
            }
            if (iv.second == oldCoord) {
                nextIv.second = targetCoord;
            }

            // Reject if T-junction would collapse to zero length or invert.
            if (nextIv.first >= nextIv.second) {
                return false;
            }

            // Reject if moving this attached endpoint would overlap another collinear segment
            // on the same perpendicular coordinate.
            for (int otherIdx = 0; otherIdx < list.size(); ++otherIdx) {
                if (otherIdx == idx) {
                    continue;
                }
                const Interval& other = list[otherIdx];
                if (std::max(nextIv.first, other.first) < std::min(nextIv.second, other.second)) {
                    return false;
                }
            }

            perpUpdates.push_back(PerpUpdate{pCoord, idx, nextIv});
        }
    }

    // Commit changes atomically.
    auto oldIt = sameMap.find(oldCoord);
    if (oldIt == sameMap.end()) {
        return false;
    }
    QVector<Interval>& oldList = *oldIt;
    oldList.erase(std::remove_if(oldList.begin(),
                                 oldList.end(),
                                 [lineStart, lineEnd](const Interval& iv) {
                                     return iv.first == lineStart && iv.second == lineEnd;
                                 }),
                  oldList.end());
    if (oldList.isEmpty()) {
        sameMap.erase(oldIt);
    }

    sameMap[targetCoord].push_back(Interval{lineStart, lineEnd});
    mergeAndNormalizeLine(sameMap, targetCoord);

    for (const PerpUpdate& upd : perpUpdates) {
        perpMap[upd.coord][upd.index] = upd.updated;
    }
    for (const PerpUpdate& upd : perpUpdates) {
        mergeAndNormalizeLine(perpMap, upd.coord);
    }

    rebuildDerivedState();
    return true;
}

QVector<CutSegment> SliceGraph::danglingSegments() const
{
    return m_danglingSegments;
}

QVector<QRect> SliceGraph::extractFaces() const
{
    if (!hasValidBounds()) {
        return {};
    }

    const int width = m_imageSize.width();
    const int height = m_imageSize.height();

    if (m_prunedH.isEmpty() && m_prunedV.isEmpty()) {
        return {QRect(0, 0, width, height)};
    }

    std::vector<int> xs;
    xs.reserve(m_prunedV.size() + 2);
    xs.push_back(0);
    for (auto it = m_prunedV.constBegin(); it != m_prunedV.constEnd(); ++it) {
        xs.push_back(it.key());
    }
    xs.push_back(width);
    std::sort(xs.begin(), xs.end());
    xs.erase(std::unique(xs.begin(), xs.end()), xs.end());

    std::vector<int> ys;
    ys.reserve(m_prunedH.size() + 2);
    ys.push_back(0);
    for (auto it = m_prunedH.constBegin(); it != m_prunedH.constEnd(); ++it) {
        ys.push_back(it.key());
    }
    ys.push_back(height);
    std::sort(ys.begin(), ys.end());
    ys.erase(std::unique(ys.begin(), ys.end()), ys.end());

    const int nx = static_cast<int>(xs.size()) - 1;
    const int ny = static_cast<int>(ys.size()) - 1;
    if (nx <= 0 || ny <= 0) {
        return {};
    }

    // Build vertical walls between (i, j) and (i+1, j) at x = xs[i+1].
    std::vector<uint8_t> vWall(static_cast<size_t>(std::max(0, nx - 1)) * ny, 0);
    for (int i = 0; i + 1 < nx; ++i) {
        const auto it = m_prunedV.constFind(xs[i + 1]);
        if (it == m_prunedV.constEnd()) {
            continue;
        }
        const QVector<Interval>& ivs = *it;
        int ivIdx = 0;
        for (int j = 0; j < ny; ++j) {
            const int y0 = ys[j];
            const int y1 = ys[j + 1];
            while (ivIdx < ivs.size() && ivs[ivIdx].second <= y0) {
                ++ivIdx;
            }
            if (ivIdx < ivs.size() && ivs[ivIdx].first <= y0 && y1 <= ivs[ivIdx].second) {
                vWall[static_cast<size_t>(j) * (nx - 1) + i] = 1;
            }
        }
    }

    // Build horizontal walls between (i, j) and (i, j+1) at y = ys[j+1].
    std::vector<uint8_t> hWall(static_cast<size_t>(nx) * std::max(0, ny - 1), 0);
    for (int j = 0; j + 1 < ny; ++j) {
        const auto it = m_prunedH.constFind(ys[j + 1]);
        if (it == m_prunedH.constEnd()) {
            continue;
        }
        const QVector<Interval>& ivs = *it;
        int ivIdx = 0;
        for (int i = 0; i < nx; ++i) {
            const int x0 = xs[i];
            const int x1 = xs[i + 1];
            while (ivIdx < ivs.size() && ivs[ivIdx].second <= x0) {
                ++ivIdx;
            }
            if (ivIdx < ivs.size() && ivs[ivIdx].first <= x0 && x1 <= ivs[ivIdx].second) {
                hWall[static_cast<size_t>(j) * nx + i] = 1;
            }
        }
    }

    auto hasVWallBetween = [&](int i, int j) -> bool {
        return vWall[static_cast<size_t>(j) * (nx - 1) + i] != 0;
    };
    auto hasHWallBetween = [&](int i, int j) -> bool {
        return hWall[static_cast<size_t>(j) * nx + i] != 0;
    };

    std::vector<uint8_t> visited(static_cast<size_t>(nx) * ny, 0);
    QVector<QRect> faces;
    QQueue<QPair<int, int>> queue;
    std::vector<QPair<int, int>> compCells;

    for (int startJ = 0; startJ < ny; ++startJ) {
        for (int startI = 0; startI < nx; ++startI) {
            if (visited[static_cast<size_t>(startJ) * nx + startI]) {
                continue;
            }

            visited[static_cast<size_t>(startJ) * nx + startI] = 1;
            queue.enqueue({startI, startJ});
            compCells.clear();

            int minI = startI;
            int maxI = startI;
            int minJ = startJ;
            int maxJ = startJ;

            while (!queue.isEmpty()) {
                const auto [ci, cj] = queue.dequeue();
                compCells.emplace_back(ci, cj);
                minI = std::min(minI, ci);
                maxI = std::max(maxI, ci);
                minJ = std::min(minJ, cj);
                maxJ = std::max(maxJ, cj);

                if (ci > 0 && !hasVWallBetween(ci - 1, cj)
                    && !visited[static_cast<size_t>(cj) * nx + (ci - 1)]) {
                    visited[static_cast<size_t>(cj) * nx + (ci - 1)] = 1;
                    queue.enqueue({ci - 1, cj});
                }
                if (ci + 1 < nx && !hasVWallBetween(ci, cj)
                    && !visited[static_cast<size_t>(cj) * nx + (ci + 1)]) {
                    visited[static_cast<size_t>(cj) * nx + (ci + 1)] = 1;
                    queue.enqueue({ci + 1, cj});
                }
                if (cj > 0 && !hasHWallBetween(ci, cj - 1)
                    && !visited[static_cast<size_t>(cj - 1) * nx + ci]) {
                    visited[static_cast<size_t>(cj - 1) * nx + ci] = 1;
                    queue.enqueue({ci, cj - 1});
                }
                if (cj + 1 < ny && !hasHWallBetween(ci, cj)
                    && !visited[static_cast<size_t>(cj + 1) * nx + ci]) {
                    visited[static_cast<size_t>(cj + 1) * nx + ci] = 1;
                    queue.enqueue({ci, cj + 1});
                }
            }

            const int boxW = maxI - minI + 1;
            const int boxH = maxJ - minJ + 1;
            if (static_cast<int>(compCells.size()) == boxW * boxH) {
                faces.push_back(QRect(xs[minI],
                                      ys[minJ],
                                      xs[maxI + 1] - xs[minI],
                                      ys[maxJ + 1] - ys[minJ]));
                continue;
            }

            // Non-rectangular rectilinear component (e.g. L-shape or hollow frame):
            // horizontal-first greedy maximal rectangle sweep.
            std::vector<uint8_t> mask(static_cast<size_t>(boxW) * boxH, 0);
            for (const auto& [ci, cj] : compCells) {
                mask[static_cast<size_t>(cj - minJ) * boxW + (ci - minI)] = 1;
            }

            for (int rj = 0; rj < boxH; ++rj) {
                for (int ri = 0; ri < boxW; ++ri) {
                    if (!mask[static_cast<size_t>(rj) * boxW + ri]) {
                        continue;
                    }

                    int endRi = ri;
                    while (endRi + 1 < boxW && mask[static_cast<size_t>(rj) * boxW + (endRi + 1)]) {
                        ++endRi;
                    }

                    int endRj = rj;
                    while (endRj + 1 < boxH) {
                        bool rowClear = true;
                        for (int k = ri; k <= endRi; ++k) {
                            if (!mask[static_cast<size_t>(endRj + 1) * boxW + k]) {
                                rowClear = false;
                                break;
                            }
                        }
                        if (!rowClear) {
                            break;
                        }
                        ++endRj;
                    }

                    for (int y = rj; y <= endRj; ++y) {
                        for (int x = ri; x <= endRi; ++x) {
                            mask[static_cast<size_t>(y) * boxW + x] = 0;
                        }
                    }

                    const int gx0 = xs[minI + ri];
                    const int gy0 = ys[minJ + rj];
                    const int gx1 = xs[minI + endRi + 1];
                    const int gy1 = ys[minJ + endRj + 1];
                    faces.push_back(QRect(gx0, gy0, gx1 - gx0, gy1 - gy0));
                }
            }
        }
    }

    return faces;
}

QJsonObject SliceGraph::toJson() const
{
    QJsonArray segmentsArray;

    auto appendMap = [&segmentsArray](CutOrientation ori, const IntervalMap& map) {
        const QString oriStr = orientationToString(ori);
        for (auto it = map.constBegin(); it != map.constEnd(); ++it) {
            for (const Interval& iv : it.value()) {
                QJsonObject segObj;
                segObj.insert(QStringLiteral("orientation"), oriStr);
                segObj.insert(QStringLiteral("coord"), it.key());
                segObj.insert(QStringLiteral("start"), iv.first);
                segObj.insert(QStringLiteral("end"), iv.second);
                segmentsArray.append(segObj);
            }
        }
    };

    appendMap(CutOrientation::Horizontal, m_hIntervals);
    appendMap(CutOrientation::Vertical, m_vIntervals);

    QJsonObject obj;
    obj.insert(QStringLiteral("version"), 1);
    obj.insert(QStringLiteral("width"), m_imageSize.width());
    obj.insert(QStringLiteral("height"), m_imageSize.height());
    obj.insert(QStringLiteral("segments"), segmentsArray);
    return obj;
}

SliceGraph SliceGraph::fromJson(const QJsonObject& obj)
{
    const int width = obj.value(QStringLiteral("width")).toInt(0);
    const int height = obj.value(QStringLiteral("height")).toInt(0);
    if (width <= 0 || height <= 0) {
        return SliceGraph();
    }

    SliceGraph graph(QSize(width, height));
    const QJsonArray segmentsArray = obj.value(QStringLiteral("segments")).toArray();
    for (const QJsonValue& val : segmentsArray) {
        if (!val.isObject()) {
            continue;
        }
        const QJsonObject segObj = val.toObject();
        const auto ori = orientationFromString(segObj.value(QStringLiteral("orientation")).toString());
        if (!ori.has_value()) {
            continue;
        }
        const int coord = segObj.value(QStringLiteral("coord")).toInt(-1);
        const int start = segObj.value(QStringLiteral("start")).toInt(-1);
        const int end = segObj.value(QStringLiteral("end")).toInt(-1);
        graph.addRawSegment(*ori, coord, start, end);
    }
    return graph;
}
