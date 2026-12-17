#pragma once

#include "core/SliceGraph.h"

#include <QImage>
#include <QJsonObject>
#include <QMap>
#include <QPair>
#include <QPoint>
#include <QRect>
#include <QSize>
#include <QString>
#include <QVector>

#include <functional>
#include <optional>

enum class Direction {
    Left,
    Right,
    Up,
    Down,
};

struct ChunkVariant {
    QString id;
    QImage image;
    QString prompt;
    QString provider;
    QRect subRegion;
    QString assetHash;

    bool operator==(const ChunkVariant& other) const = default;
};

struct Chunk {
    int id = 0;
    QRect originalRect;
    QPoint pos;
    QSize size;
    qreal opacity = 1.0;
    bool pinned = false;
    bool ghosted = false;
    bool staged = false;
    int groupId = 0;
    bool isAiCreated = false;
    QVector<ChunkVariant> variants;
    int activeVariant = 0;

    QRect rect() const { return QRect(pos, size); }
    const QImage& activeImage() const;

    bool operator==(const Chunk& other) const = default;
};

class ChunkModel {
public:
    struct WeldResult {
        bool ok = false;
        int mergedId = -1;
        QString reason;
    };

    static bool rectsOverlap(const QRect& a, const QRect& b);

    void applyFromFaces(const QImage& source, const QVector<QRect>& faces);

    Chunk* find(int id);
    const Chunk* find(int id) const;
    const QVector<Chunk>& chunks() const { return m_chunks; }
    QVector<int> activeChunkIds() const;
    QVector<int> stagedChunkIds() const;

    QVector<int> expandSelectionWithGroups(const QVector<int>& ids) const;

    std::optional<QPair<int, int>> reSplitChunk(int chunkId, CutOrientation ori, int localCoord);
    WeldResult weldChunks(const QVector<int>& ids);
    QVector<int> duplicateChunks(const QVector<int>& ids);

    int addStandaloneAiChunk(QRect rect, const ChunkVariant& variant);
    bool appendChunkVariant(int chunkId, const ChunkVariant& variant);
    bool cycleChunkVariant(int chunkId, int delta);
    bool setActiveVariant(int chunkId, int index);

    bool deleteChunks(const QVector<int>& ids);
    const QVector<QRect>& deletedOriginalRects() const { return m_deletedOriginalRects; }
    void setPinned(const QVector<int>& ids, bool pinned);
    void setGhosted(const QVector<int>& ids, bool ghosted);
    void setStaged(const QVector<int>& ids, bool staged);
    bool unstageChunk(int id, QSize sourceFrame, QPoint viewportCenter);
    void setOpacity(const QVector<int>& ids, qreal opacity);
    int groupChunks(const QVector<int>& ids);
    void ungroupChunks(const QVector<int>& ids);
    bool applyPositions(const QMap<int, QPoint>& positions);

    void clear();
    int nextChunkId() const { return m_nextChunkId; }

    QVector<QRect> detectEmptyHoles(QSize sourceFrame) const;
    bool hasNonGhostOverlap() const;

    bool operator==(const ChunkModel& other) const = default;

    QJsonObject toJson(std::function<QString(const QImage&)> saveImageAsset) const;
    static ChunkModel fromJson(const QJsonObject& obj,
                               std::function<QImage(const QString&)> loadImageAsset);

private:
    bool overlapsActiveNonGhosted(const QRect& candidateRect, int ignoreChunkId = -1) const;

    QVector<Chunk> m_chunks;
    QVector<QRect> m_deletedOriginalRects;
    int m_nextChunkId = 1;
    int m_nextGroupId = 1;
};
