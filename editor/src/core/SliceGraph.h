#pragma once

#include <QJsonObject>
#include <QMap>
#include <QPair>
#include <QPoint>
#include <QPointF>
#include <QRect>
#include <QSize>
#include <QVector>

#include <optional>

enum class CutOrientation {
    Horizontal,
    Vertical,
};

enum class CutMode {
    Cull,
    StopAtPath,
};

struct CutSegment {
    int id = 0;
    CutOrientation orientation = CutOrientation::Horizontal;
    int coord = 0;
    int start = 0;
    int end = 0;

    bool operator==(const CutSegment& other) const = default;
};

class SliceGraph {
public:
    SliceGraph() = default;
    explicit SliceGraph(QSize imageSize);

    QSize imageSize() const { return m_imageSize; }
    bool isEmpty() const;
    void clear();

    bool operator==(const SliceGraph& other) const;

    CutSegment previewCut(CutOrientation orientation, QPoint cursorPt, CutMode mode) const;
    bool addCut(CutOrientation orientation, QPoint cursorPt, CutMode mode);
    bool addRawSegment(CutOrientation orientation, int coord, int start, int end);

    QVector<CutSegment> atomicSegments() const;
    std::optional<CutSegment> hitTestSegment(QPointF pt, qreal tolerancePx) const;

    bool removeAtomicSegment(int atomicSegId);
    bool removeFullLine(int atomicSegId);
    bool moveLine(int atomicSegId, int newCoord);

    QVector<CutSegment> danglingSegments() const;
    QVector<QRect> extractFaces() const;

    QJsonObject toJson() const;
    static SliceGraph fromJson(const QJsonObject& obj);

private:
    using Interval = QPair<int, int>;
    using IntervalMap = QMap<int, QVector<Interval>>;

    struct AtomicEntry {
        CutSegment segment;
        int parentStart = 0;
        int parentEnd = 0;
    };

    bool hasValidBounds() const;
    int maxCoordFor(CutOrientation orientation) const;
    int maxLengthFor(CutOrientation orientation) const;
    const IntervalMap& intervalsFor(CutOrientation orientation) const;
    IntervalMap& intervalsFor(CutOrientation orientation);

    const AtomicEntry* findAtomicEntry(int atomicSegId) const;
    static bool isCoveredBy(const IntervalMap& map, int coord, int start, int end);
    static void mergeAndNormalizeLine(IntervalMap& map, int coord);
    static IntervalMap trimDanglingPass(const IntervalMap& primary,
                                        const IntervalMap& perp,
                                        int maxLen,
                                        bool* changedOut);

    void rebuildDerivedState();

    QSize m_imageSize;
    IntervalMap m_hIntervals;
    IntervalMap m_vIntervals;
    int m_nextSegmentId = 1;
    QVector<AtomicEntry> m_atomicEntries;
    IntervalMap m_prunedH;
    IntervalMap m_prunedV;
    QVector<CutSegment> m_danglingSegments;
};
