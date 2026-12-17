#pragma once

#include "core/ChunkModel.h"

#include <QLine>
#include <QMap>
#include <QPoint>
#include <QSize>
#include <QString>
#include <QVector>

enum class MoveOutcome {
    Moved,
    SnappedToBorder,
    BlockedByPin,
    BlockedByCollision,
    NoTarget,
};

struct MoveResult {
    MoveOutcome outcome = MoveOutcome::NoTarget;
    QMap<int, QPoint> newPositions;
    QVector<int> blockerIds;
    QString statusHint;
};

class LayoutPhysics {
public:
    static MoveResult slideOrLeap(const ChunkModel& model,
                                  const QVector<int>& selectionIds,
                                  Direction dir,
                                  QSize sourceFrame,
                                  int openStridePx = 64);

    static MoveResult swapAdjacent(const ChunkModel& model, int chunkId, Direction dir);

    static MoveResult fineNudge(const ChunkModel& model,
                                const QVector<int>& selectionIds,
                                Direction dir,
                                int stepPx);

    static QPoint snapDragPosition(const ChunkModel& model,
                                  const QVector<int>& selectionIds,
                                  QPoint proposedTopLeft,
                                  QSize sourceFrame,
                                  int snapThresholdPx,
                                  QVector<QLine>* outGuides = nullptr);

    static MoveResult unghost(const ChunkModel& model,
                              const QVector<int>& selectionIds,
                              QSize sourceFrame,
                              int snapThresholdPx);

    static MoveResult cycleEdgeAlign(const ChunkModel& model, int chunkId);

    static MoveResult applyRippleBand(const ChunkModel& model,
                                      CutOrientation ori,
                                      int lineCoord,
                                      int deltaPx);

    static MoveResult resetToOriginal(const ChunkModel& model,
                                      int chunkId,
                                      bool* outNeedsGhost = nullptr);
};
