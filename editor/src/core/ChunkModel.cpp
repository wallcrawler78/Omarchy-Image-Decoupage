#include "core/ChunkModel.h"

#include <QJsonArray>
#include <QPainter>
#include <QQueue>
#include <QSet>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <limits>
#include <vector>

namespace {

std::optional<QRect> exactRectangularPartition(const QVector<QRect>& rects)
{
    if (rects.isEmpty()) {
        return std::nullopt;
    }

    int minX = std::numeric_limits<int>::max();
    int minY = std::numeric_limits<int>::max();
    int maxX = std::numeric_limits<int>::min();
    int maxY = std::numeric_limits<int>::min();
    qint64 areaSum = 0;

    for (int i = 0; i < rects.size(); ++i) {
        const QRect& r = rects[i];
        if (!r.isValid() || r.width() <= 0 || r.height() <= 0) {
            return std::nullopt;
        }
        minX = std::min(minX, r.x());
        minY = std::min(minY, r.y());
        maxX = std::max(maxX, r.x() + r.width());
        maxY = std::max(maxY, r.y() + r.height());
        areaSum += static_cast<qint64>(r.width()) * static_cast<qint64>(r.height());

        for (int j = i + 1; j < rects.size(); ++j) {
            if (ChunkModel::rectsOverlap(r, rects[j])) {
                return std::nullopt;
            }
        }
    }

    const QRect unionRect(minX, minY, maxX - minX, maxY - minY);
    const qint64 unionArea =
        static_cast<qint64>(unionRect.width()) * static_cast<qint64>(unionRect.height());
    if (areaSum != unionArea) {
        return std::nullopt;
    }
    return unionRect;
}

void dissolveSingletonGroups(QVector<Chunk>& chunks, const QSet<int>& affectedGroups)
{
    for (int gid : affectedGroups) {
        int remainingCount = 0;
        Chunk* soleMember = nullptr;
        for (Chunk& c : chunks) {
            if (c.groupId == gid) {
                ++remainingCount;
                soleMember = &c;
            }
        }
        if (remainingCount == 1 && soleMember) {
            soleMember->groupId = 0;
        }
    }
}

QImage makeBlankImage(QSize size)
{
    QImage img(size, QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::transparent);
    return img;
}

QImage ensureVariantImageSize(const QImage& src, QSize targetSize)
{
    if (src.isNull()) {
        return makeBlankImage(targetSize);
    }
    if (src.size() == targetSize) {
        return src;
    }
    return src.scaled(targetSize, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
}

QJsonObject rectToJson(const QRect& r)
{
    QJsonObject obj;
    obj.insert(QStringLiteral("x"), r.x());
    obj.insert(QStringLiteral("y"), r.y());
    obj.insert(QStringLiteral("w"), r.width());
    obj.insert(QStringLiteral("h"), r.height());
    return obj;
}

QRect rectFromJson(const QJsonObject& obj)
{
    return QRect(obj.value(QStringLiteral("x")).toInt(),
                 obj.value(QStringLiteral("y")).toInt(),
                 obj.value(QStringLiteral("w")).toInt(),
                 obj.value(QStringLiteral("h")).toInt());
}

QImage compositeMergedChunks(const QVector<const Chunk*>& selected, QRect unionRect)
{
    bool canCopyScanlines = !selected.isEmpty();
    QImage::Format commonFormat = QImage::Format_Invalid;
    for (const Chunk* c : selected) {
        const QImage& img = c->activeImage();
        if (img.isNull() || img.size() != c->size || img.depth() != 32) {
            canCopyScanlines = false;
            break;
        }
        if (commonFormat == QImage::Format_Invalid) {
            commonFormat = img.format();
        } else if (img.format() != commonFormat) {
            canCopyScanlines = false;
            break;
        }
    }

    if (canCopyScanlines && commonFormat != QImage::Format_Invalid) {
        QImage merged(unionRect.size(), commonFormat);
        merged.fill(0);
        constexpr int bytesPerPixel = 4;
        for (const Chunk* c : selected) {
            const QImage& src = c->activeImage();
            const int destX = c->pos.x() - unionRect.x();
            const int destY = c->pos.y() - unionRect.y();
            const int rowBytes = c->size.width() * bytesPerPixel;
            for (int row = 0; row < c->size.height(); ++row) {
                std::memcpy(merged.scanLine(destY + row) + destX * bytesPerPixel,
                            src.constScanLine(row),
                            static_cast<size_t>(rowBytes));
            }
        }
        return merged;
    }

    QImage merged = makeBlankImage(unionRect.size());
    QPainter painter(&merged);
    painter.setCompositionMode(QPainter::CompositionMode_Source);
    for (const Chunk* c : selected) {
        const QImage img = ensureVariantImageSize(c->activeImage(), c->size);
        painter.drawImage(c->pos - unionRect.topLeft(), img);
    }
    return merged;
}

} // namespace

const QImage& Chunk::activeImage() const
{
    static const QImage emptyImage;
    if (activeVariant >= 0 && activeVariant < variants.size()) {
        return variants[activeVariant].image;
    }
    return emptyImage;
}

bool ChunkModel::rectsOverlap(const QRect& a, const QRect& b)
{
    if (a.width() <= 0 || a.height() <= 0 || b.width() <= 0 || b.height() <= 0) {
        return false;
    }
    const int ax1 = a.x();
    const int ax2 = a.x() + a.width();
    const int ay1 = a.y();
    const int ay2 = a.y() + a.height();

    const int bx1 = b.x();
    const int bx2 = b.x() + b.width();
    const int by1 = b.y();
    const int by2 = b.y() + b.height();

    return ax1 < bx2 && bx1 < ax2 && ay1 < by2 && by1 < ay2;
}

void ChunkModel::applyFromFaces(const QImage& source, const QVector<QRect>& faces)
{
    clear();

    for (const QRect& face : faces) {
        if (face.width() <= 0 || face.height() <= 0) {
            continue;
        }

        Chunk c;
        c.id = m_nextChunkId++;
        c.originalRect = face;
        c.pos = face.topLeft();
        c.size = face.size();

        ChunkVariant v0;
        v0.id = QStringLiteral("v0");
        v0.image = source.isNull() ? makeBlankImage(face.size()) : source.copy(face);
        c.variants.push_back(std::move(v0));
        c.activeVariant = 0;

        m_chunks.push_back(std::move(c));
    }
}

Chunk* ChunkModel::find(int id)
{
    for (Chunk& c : m_chunks) {
        if (c.id == id) {
            return &c;
        }
    }
    return nullptr;
}

const Chunk* ChunkModel::find(int id) const
{
    for (const Chunk& c : m_chunks) {
        if (c.id == id) {
            return &c;
        }
    }
    return nullptr;
}

QVector<int> ChunkModel::activeChunkIds() const
{
    QVector<int> ids;
    ids.reserve(m_chunks.size());
    for (const Chunk& c : m_chunks) {
        if (!c.staged) {
            ids.push_back(c.id);
        }
    }
    return ids;
}

QVector<int> ChunkModel::stagedChunkIds() const
{
    QVector<int> ids;
    for (const Chunk& c : m_chunks) {
        if (c.staged) {
            ids.push_back(c.id);
        }
    }
    return ids;
}

QVector<int> ChunkModel::expandSelectionWithGroups(const QVector<int>& ids) const
{
    QVector<int> result;
    QSet<int> seenIds;
    QMap<int, bool> groupStagedFilter;

    for (int id : ids) {
        const Chunk* c = find(id);
        if (!c || seenIds.contains(id)) {
            continue;
        }
        seenIds.insert(id);
        result.push_back(id);
        if (c->groupId > 0 && !groupStagedFilter.contains(c->groupId)) {
            groupStagedFilter.insert(c->groupId, c->staged);
        }
    }

    if (!groupStagedFilter.isEmpty()) {
        for (const Chunk& c : m_chunks) {
            if (c.groupId > 0 && groupStagedFilter.contains(c.groupId)
                && c.staged == groupStagedFilter.value(c.groupId) && !seenIds.contains(c.id)) {
                seenIds.insert(c.id);
                result.push_back(c.id);
            }
        }
    }

    return result;
}

std::optional<QPair<int, int>> ChunkModel::reSplitChunk(int chunkId,
                                                        CutOrientation ori,
                                                        int localCoord)
{
    int idx = -1;
    for (int i = 0; i < m_chunks.size(); ++i) {
        if (m_chunks[i].id == chunkId) {
            idx = i;
            break;
        }
    }
    if (idx < 0) {
        return std::nullopt;
    }

    const Chunk orig = m_chunks[idx];
    const int span =
        (ori == CutOrientation::Vertical) ? orig.size.width() : orig.size.height();
    if (localCoord <= 0 || localCoord >= span) {
        return std::nullopt;
    }

    QPoint pos1 = orig.pos;
    QSize size1;
    QPoint pos2;
    QSize size2;

    if (ori == CutOrientation::Vertical) {
        size1 = QSize(localCoord, orig.size.height());
        pos2 = QPoint(orig.pos.x() + localCoord, orig.pos.y());
        size2 = QSize(orig.size.width() - localCoord, orig.size.height());
    } else {
        size1 = QSize(orig.size.width(), localCoord);
        pos2 = QPoint(orig.pos.x(), orig.pos.y() + localCoord);
        size2 = QSize(orig.size.width(), orig.size.height() - localCoord);
    }

    const QRect localCrop1(QPoint(0, 0), size1);
    const QRect localCrop2(pos2 - pos1, size2);

    QRect origRect1(pos1, size1);
    QRect origRect2(pos2, size2);
    if (orig.originalRect.isValid() && orig.originalRect.size() == orig.size) {
        origRect1 = QRect(orig.originalRect.topLeft(), size1);
        origRect2 = QRect(orig.originalRect.topLeft() + (pos2 - pos1), size2);
    }

    auto buildHalf = [&](int id, const QPoint& p, const QSize& sz, const QRect& origRect,
                         const QRect& localCrop) {
        Chunk half;
        half.id = id;
        half.originalRect = origRect;
        half.pos = p;
        half.size = sz;
        half.opacity = orig.opacity;
        half.pinned = orig.pinned;
        half.ghosted = orig.ghosted;
        half.staged = orig.staged;
        half.groupId = orig.groupId;
        half.isAiCreated = orig.isAiCreated;

        for (const ChunkVariant& v : orig.variants) {
            ChunkVariant cropped = v;
            cropped.assetHash.clear();
            const QImage base = ensureVariantImageSize(v.image, orig.size);
            cropped.image = base.copy(localCrop);
            if (!v.subRegion.isEmpty()) {
                const QRect inter = v.subRegion.intersected(localCrop);
                cropped.subRegion =
                    inter.isEmpty() ? QRect() : inter.translated(-localCrop.topLeft());
            }
            half.variants.push_back(std::move(cropped));
        }
        if (half.variants.isEmpty()) {
            half.variants.push_back(ChunkVariant{QStringLiteral("v0"),
                                                 makeBlankImage(sz),
                                                 {},
                                                 {},
                                                 {},
                                                 {}});
        }
        half.activeVariant =
            std::clamp(orig.activeVariant, 0, static_cast<int>(half.variants.size()) - 1);
        return half;
    };

    const int id1 = m_nextChunkId++;
    const int id2 = m_nextChunkId++;
    Chunk c1 = buildHalf(id1, pos1, size1, origRect1, localCrop1);
    Chunk c2 = buildHalf(id2, pos2, size2, origRect2, localCrop2);

    m_chunks[idx] = std::move(c1);
    m_chunks.insert(idx + 1, std::move(c2));
    return QPair<int, int>{id1, id2};
}

ChunkModel::WeldResult ChunkModel::weldChunks(const QVector<int>& ids)
{
    QVector<int> uniqueIds;
    QSet<int> selectedSet;
    for (int id : ids) {
        if (find(id) && !selectedSet.contains(id)) {
            selectedSet.insert(id);
            uniqueIds.push_back(id);
        }
    }

    if (uniqueIds.size() < 2) {
        return WeldResult{false, -1, QStringLiteral("Select at least 2 flush chunks to weld.")};
    }

    QVector<const Chunk*> selected;
    selected.reserve(uniqueIds.size());
    int firstIndex = -1;
    for (int i = 0; i < m_chunks.size(); ++i) {
        if (selectedSet.contains(m_chunks[i].id)) {
            if (firstIndex < 0) {
                firstIndex = i;
            }
            selected.push_back(&m_chunks[i]);
        }
    }

    for (const Chunk* c : selected) {
        if (c->staged) {
            return WeldResult{false, -1, QStringLiteral("Unstage chunks before welding.")};
        }
        if (c->ghosted) {
            return WeldResult{false, -1, QStringLiteral("Unghost chunks before welding.")};
        }
        if (c->pinned) {
            return WeldResult{false, -1, QStringLiteral("Unpin chunks before welding.")};
        }
    }

    QVector<QRect> selectedRects;
    QVector<QRect> origRects;
    selectedRects.reserve(selected.size());
    origRects.reserve(selected.size());
    bool allOrigSameSize = true;

    for (const Chunk* c : selected) {
        selectedRects.push_back(c->rect());
        if (!c->originalRect.isValid() || c->originalRect.size() != c->size) {
            allOrigSameSize = false;
        } else {
            origRects.push_back(c->originalRect);
        }
    }

    const std::optional<QRect> unionOpt = exactRectangularPartition(selectedRects);
    if (!unionOpt.has_value()) {
        return WeldResult{
            false,
            -1,
            QStringLiteral("Selected chunks do not form a solid rectangle — use Group instead."),
        };
    }

    const QRect unionRect = *unionOpt;
    QRect mergedOriginalRect = unionRect;
    if (allOrigSameSize) {
        if (const auto origUnion = exactRectangularPartition(origRects);
            origUnion.has_value() && origUnion->size() == unionRect.size()) {
            mergedOriginalRect = *origUnion;
        }
    }

    bool anyAi = false;
    qreal commonOpacity = selected.first()->opacity;
    bool allSameOpacity = true;
    const int firstGroup = selected.first()->groupId;
    bool allSameGroup = (firstGroup > 0);
    QSet<int> affectedGroups;

    for (const Chunk* c : selected) {
        anyAi = anyAi || c->isAiCreated;
        if (!qFuzzyCompare(c->opacity, commonOpacity)) {
            allSameOpacity = false;
        }
        if (c->groupId != firstGroup) {
            allSameGroup = false;
        }
        if (c->groupId > 0) {
            affectedGroups.insert(c->groupId);
        }
    }

    int mergedGroupId = 0;
    if (allSameGroup) {
        for (const Chunk& c : m_chunks) {
            if (!selectedSet.contains(c.id) && c.groupId == firstGroup) {
                mergedGroupId = firstGroup;
                break;
            }
        }
    }

    Chunk merged;
    merged.id = m_nextChunkId++;
    merged.originalRect = mergedOriginalRect;
    merged.pos = unionRect.topLeft();
    merged.size = unionRect.size();
    merged.opacity = allSameOpacity ? commonOpacity : 1.0;
    merged.groupId = mergedGroupId;
    merged.isAiCreated = anyAi;
    merged.variants.push_back(ChunkVariant{
        QStringLiteral("v0"),
        compositeMergedChunks(selected, unionRect),
        {},
        {},
        {},
        {},
    });
    merged.activeVariant = 0;

    QVector<Chunk> nextChunks;
    nextChunks.reserve(m_chunks.size() - selected.size() + 1);
    bool inserted = false;
    for (int i = 0; i < m_chunks.size(); ++i) {
        if (i == firstIndex && !inserted) {
            nextChunks.push_back(std::move(merged));
            inserted = true;
        }
        if (!selectedSet.contains(m_chunks[i].id)) {
            nextChunks.push_back(std::move(m_chunks[i]));
        }
    }
    const int mergedId = nextChunks[firstIndex].id;
    m_chunks = std::move(nextChunks);
    if (mergedGroupId == 0 && !affectedGroups.isEmpty()) {
        dissolveSingletonGroups(m_chunks, affectedGroups);
    }

    return WeldResult{true, mergedId, QString()};
}

QVector<int> ChunkModel::duplicateChunks(const QVector<int>& ids)
{
    const QVector<int> expanded = expandSelectionWithGroups(ids);
    QVector<const Chunk*> sources;
    for (int id : expanded) {
        const Chunk* c = find(id);
        if (c && !c->staged) {
            sources.push_back(c);
        }
    }
    if (sources.isEmpty()) {
        return {};
    }

    int minX = std::numeric_limits<int>::max();
    int minY = std::numeric_limits<int>::max();
    int maxX = std::numeric_limits<int>::min();
    int maxY = std::numeric_limits<int>::min();
    for (const Chunk* c : sources) {
        const QRect r = c->rect();
        minX = std::min(minX, r.x());
        minY = std::min(minY, r.y());
        maxX = std::max(maxX, r.x() + r.width());
        maxY = std::max(maxY, r.y() + r.height());
    }
    const QSize boundsSize(maxX - minX, maxY - minY);

    const QVector<QPoint> candidates = {
        QPoint(boundsSize.width(), 0),
        QPoint(0, boundsSize.height()),
        QPoint(-boundsSize.width(), 0),
        QPoint(0, -boundsSize.height()),
    };

    QPoint chosenOffset(24, 24);
    bool spawnGhosted = true;

    for (const QPoint& offset : candidates) {
        bool valid = true;
        for (int i = 0; i < sources.size() && valid; ++i) {
            const QRect moved = sources[i]->rect().translated(offset);
            if (overlapsActiveNonGhosted(moved)) {
                valid = false;
                break;
            }
            for (int j = i + 1; j < sources.size(); ++j) {
                if (rectsOverlap(moved, sources[j]->rect().translated(offset))) {
                    valid = false;
                    break;
                }
            }
        }
        if (valid) {
            chosenOffset = offset;
            spawnGhosted = false;
            break;
        }
    }

    const int newGroupId = (sources.size() >= 2) ? m_nextGroupId++ : 0;
    QVector<int> createdIds;
    createdIds.reserve(sources.size());

    // Snapshot source copies before pushing to m_chunks so pointers cannot invalidate.
    QVector<Chunk> clones;
    clones.reserve(sources.size());
    for (const Chunk* src : sources) {
        Chunk clone;
        clone.id = m_nextChunkId++;
        clone.pos = src->pos + chosenOffset;
        clone.size = src->size;
        clone.originalRect = QRect(clone.pos, clone.size);
        clone.opacity = src->opacity;
        clone.pinned = false;
        clone.ghosted = spawnGhosted;
        clone.staged = false;
        clone.groupId = newGroupId;
        clone.isAiCreated = src->isAiCreated;

        ChunkVariant v0;
        v0.id = QStringLiteral("v0");
        v0.image = ensureVariantImageSize(src->activeImage(), src->size);
        if (src->activeVariant >= 0 && src->activeVariant < src->variants.size()) {
            const ChunkVariant& active = src->variants[src->activeVariant];
            v0.prompt = active.prompt;
            v0.provider = active.provider;
            v0.subRegion = active.subRegion;
            v0.assetHash = active.assetHash;
        }
        clone.variants.push_back(std::move(v0));
        clone.activeVariant = 0;

        createdIds.push_back(clone.id);
        clones.push_back(std::move(clone));
    }

    for (Chunk& clone : clones) {
        m_chunks.push_back(std::move(clone));
    }
    return createdIds;
}

int ChunkModel::addStandaloneAiChunk(QRect rect, const ChunkVariant& variant)
{
    if (rect.width() <= 0 || rect.height() <= 0) {
        return -1;
    }

    Chunk c;
    c.id = m_nextChunkId++;
    c.originalRect = rect;
    c.pos = rect.topLeft();
    c.size = rect.size();
    c.isAiCreated = true;
    c.ghosted = overlapsActiveNonGhosted(rect);

    ChunkVariant v = variant;
    if (v.id.isEmpty()) {
        v.id = QStringLiteral("v0");
    }
    v.image = ensureVariantImageSize(v.image, rect.size());
    c.variants.push_back(std::move(v));
    c.activeVariant = 0;

    m_chunks.push_back(std::move(c));
    return m_chunks.last().id;
}

bool ChunkModel::appendChunkVariant(int chunkId, const ChunkVariant& variant)
{
    Chunk* c = find(chunkId);
    if (!c) {
        return false;
    }

    ChunkVariant v = variant;
    if (v.id.isEmpty()) {
        v.id = QStringLiteral("v%1").arg(c->variants.size());
    }
    v.image = ensureVariantImageSize(v.image, c->size);
    c->variants.push_back(std::move(v));
    c->activeVariant = static_cast<int>(c->variants.size()) - 1;
    return true;
}

bool ChunkModel::cycleChunkVariant(int chunkId, int delta)
{
    Chunk* c = find(chunkId);
    if (!c || c->variants.isEmpty()) {
        return false;
    }
    const int n = static_cast<int>(c->variants.size());
    c->activeVariant = ((c->activeVariant + delta) % n + n) % n;
    return true;
}

bool ChunkModel::setActiveVariant(int chunkId, int index)
{
    Chunk* c = find(chunkId);
    if (!c || index < 0 || index >= c->variants.size()) {
        return false;
    }
    c->activeVariant = index;
    return true;
}

bool ChunkModel::deleteChunks(const QVector<int>& ids)
{
    const QVector<int> expanded = expandSelectionWithGroups(ids);
    const QSet<int> targetIds(expanded.cbegin(), expanded.cend());

    bool deletedAny = false;
    QSet<int> affectedGroups;
    QVector<Chunk> remaining;
    remaining.reserve(m_chunks.size());

    for (Chunk& c : m_chunks) {
        if (targetIds.contains(c.id) && !c.pinned) {
            if (!c.isAiCreated && c.originalRect.isValid() && !c.originalRect.isEmpty()) {
                m_deletedOriginalRects.push_back(c.originalRect);
            }
            if (c.groupId > 0) {
                affectedGroups.insert(c.groupId);
            }
            deletedAny = true;
            continue;
        }
        remaining.push_back(std::move(c));
    }

    m_chunks = std::move(remaining);
    dissolveSingletonGroups(m_chunks, affectedGroups);
    return deletedAny;
}

void ChunkModel::setPinned(const QVector<int>& ids, bool pinned)
{
    const QVector<int> expanded = expandSelectionWithGroups(ids);
    for (int id : expanded) {
        if (Chunk* c = find(id)) {
            c->pinned = pinned;
        }
    }
}

void ChunkModel::setGhosted(const QVector<int>& ids, bool ghosted)
{
    const QVector<int> expanded = expandSelectionWithGroups(ids);
    for (int id : expanded) {
        if (Chunk* c = find(id)) {
            c->ghosted = ghosted;
        }
    }
}

void ChunkModel::setStaged(const QVector<int>& ids, bool staged)
{
    const QVector<int> expanded = expandSelectionWithGroups(ids);
    for (int id : expanded) {
        Chunk* c = find(id);
        if (!c) {
            continue;
        }
        if (staged) {
            c->staged = true;
            c->ghosted = false;
        } else if (c->staged) {
            c->staged = false;
            c->ghosted = overlapsActiveNonGhosted(c->rect(), c->id);
        }
    }
}

bool ChunkModel::unstageChunk(int id, QSize sourceFrame, QPoint viewportCenter)
{
    Q_UNUSED(sourceFrame);
    Chunk* c = find(id);
    if (!c || !c->staged) {
        return false;
    }

    if (c->originalRect.isValid() && !c->originalRect.isEmpty()) {
        const QRect origSlot(c->originalRect.topLeft(), c->size);
        if (!overlapsActiveNonGhosted(origSlot, c->id)) {
            c->pos = origSlot.topLeft();
            c->staged = false;
            c->ghosted = false;
            return true;
        }
    }

    c->pos = QPoint(viewportCenter.x() - c->size.width() / 2,
                    viewportCenter.y() - c->size.height() / 2);
    c->staged = false;
    c->ghosted = true;
    return true;
}

void ChunkModel::setOpacity(const QVector<int>& ids, qreal opacity)
{
    const qreal clamped = std::clamp(opacity, qreal(0.1), qreal(1.0));
    const QVector<int> expanded = expandSelectionWithGroups(ids);
    for (int id : expanded) {
        if (Chunk* c = find(id)) {
            c->opacity = clamped;
        }
    }
}

int ChunkModel::groupChunks(const QVector<int>& ids)
{
    const QVector<int> expanded = expandSelectionWithGroups(ids);
    QVector<int> activeIds;
    for (int id : expanded) {
        const Chunk* c = find(id);
        if (c && !c->staged) {
            activeIds.push_back(id);
        }
    }
    if (activeIds.size() < 2) {
        return 0;
    }

    const int gid = m_nextGroupId++;
    for (int id : activeIds) {
        if (Chunk* c = find(id)) {
            c->groupId = gid;
        }
    }
    return gid;
}

void ChunkModel::ungroupChunks(const QVector<int>& ids)
{
    QSet<int> affectedGroups;
    for (int id : ids) {
        if (Chunk* c = find(id)) {
            if (c->groupId > 0) {
                affectedGroups.insert(c->groupId);
                c->groupId = 0;
            }
        }
    }

    dissolveSingletonGroups(m_chunks, affectedGroups);
}

bool ChunkModel::applyPositions(const QMap<int, QPoint>& positions)
{
    if (positions.isEmpty()) {
        return false;
    }

    for (auto it = positions.constBegin(); it != positions.constEnd(); ++it) {
        if (!find(it.key())) {
            return false;
        }
    }

    // Validate Non-Overlap Invariant atomically before mutating.
    QVector<QRect> activeRects;
    activeRects.reserve(m_chunks.size());
    for (const Chunk& c : m_chunks) {
        if (c.staged || c.ghosted) {
            continue;
        }
        const QPoint nextPos = positions.contains(c.id) ? positions.value(c.id) : c.pos;
        activeRects.push_back(QRect(nextPos, c.size));
    }

    for (int i = 0; i < activeRects.size(); ++i) {
        for (int j = i + 1; j < activeRects.size(); ++j) {
            if (rectsOverlap(activeRects[i], activeRects[j])) {
                return false;
            }
        }
    }

    for (auto it = positions.constBegin(); it != positions.constEnd(); ++it) {
        if (Chunk* c = find(it.key())) {
            c->pos = it.value();
        }
    }
    return true;
}

void ChunkModel::clear()
{
    m_chunks.clear();
    m_deletedOriginalRects.clear();
    m_nextChunkId = 1;
    m_nextGroupId = 1;
}

QVector<QRect> ChunkModel::detectEmptyHoles(QSize sourceFrame) const
{
    if (m_chunks.isEmpty() && m_deletedOriginalRects.isEmpty()) {
        return {};
    }

    const bool hasValidFrame =
        sourceFrame.isValid() && sourceFrame.width() > 0 && sourceFrame.height() > 0;
    const QRect frameRect = hasValidFrame ? QRect(QPoint(0, 0), sourceFrame) : QRect();

    QVector<const Chunk*> activeNonGhosted;
    for (const Chunk& c : m_chunks) {
        if (!c.staged && !c.ghosted && c.size.width() > 0 && c.size.height() > 0) {
            activeNonGhosted.push_back(&c);
        }
    }

    int minX = std::numeric_limits<int>::max();
    int minY = std::numeric_limits<int>::max();
    int maxX = std::numeric_limits<int>::min();
    int maxY = std::numeric_limits<int>::min();
    bool hasBounds = false;

    auto expandBounds = [&](const QRect& r) {
        if (r.width() <= 0 || r.height() <= 0) {
            return;
        }
        hasBounds = true;
        minX = std::min(minX, r.x());
        minY = std::min(minY, r.y());
        maxX = std::max(maxX, r.x() + r.width());
        maxY = std::max(maxY, r.y() + r.height());
    };

    if (hasValidFrame) {
        expandBounds(frameRect);
    }
    for (const Chunk* c : activeNonGhosted) {
        expandBounds(c->rect());
    }
    if (!hasBounds) {
        return {};
    }

    std::vector<int> xs;
    std::vector<int> ys;
    xs.reserve(activeNonGhosted.size() * 2 + 4);
    ys.reserve(activeNonGhosted.size() * 2 + 4);

    xs.push_back(minX);
    xs.push_back(maxX);
    ys.push_back(minY);
    ys.push_back(maxY);

    if (hasValidFrame) {
        xs.push_back(frameRect.x());
        xs.push_back(frameRect.x() + frameRect.width());
        ys.push_back(frameRect.y());
        ys.push_back(frameRect.y() + frameRect.height());
    }
    for (const Chunk* c : activeNonGhosted) {
        xs.push_back(c->pos.x());
        xs.push_back(c->pos.x() + c->size.width());
        ys.push_back(c->pos.y());
        ys.push_back(c->pos.y() + c->size.height());
    }

    std::sort(xs.begin(), xs.end());
    xs.erase(std::unique(xs.begin(), xs.end()), xs.end());
    std::sort(ys.begin(), ys.end());
    ys.erase(std::unique(ys.begin(), ys.end()), ys.end());

    const int nx = static_cast<int>(xs.size()) - 1;
    const int ny = static_cast<int>(ys.size()) - 1;
    if (nx <= 0 || ny <= 0) {
        return {};
    }

    std::vector<uint8_t> occupied(static_cast<size_t>(nx) * ny, 0);
    std::vector<uint8_t> inFrame(static_cast<size_t>(nx) * ny, 0);

    auto indexOf = [](const std::vector<int>& coords, int val) -> int {
        const auto it = std::lower_bound(coords.begin(), coords.end(), val);
        return static_cast<int>(it - coords.begin());
    };

    if (hasValidFrame) {
        const int fx0 = indexOf(xs, frameRect.x());
        const int fx1 = indexOf(xs, frameRect.x() + frameRect.width());
        const int fy0 = indexOf(ys, frameRect.y());
        const int fy1 = indexOf(ys, frameRect.y() + frameRect.height());
        for (int j = fy0; j < fy1; ++j) {
            for (int i = fx0; i < fx1; ++i) {
                inFrame[static_cast<size_t>(j) * nx + i] = 1;
            }
        }
    }

    for (const Chunk* c : activeNonGhosted) {
        const int x0 = indexOf(xs, c->pos.x());
        const int x1 = indexOf(xs, c->pos.x() + c->size.width());
        const int y0 = indexOf(ys, c->pos.y());
        const int y1 = indexOf(ys, c->pos.y() + c->size.height());
        for (int j = y0; j < y1; ++j) {
            for (int i = x0; i < x1; ++i) {
                occupied[static_cast<size_t>(j) * nx + i] = 1;
            }
        }
    }

    std::vector<uint8_t> isHole(static_cast<size_t>(nx) * ny, 0);
    for (size_t idx = 0; idx < occupied.size(); ++idx) {
        isHole[idx] = occupied[idx] ? 0 : 1;
    }

    // Flood-fill open outer margins outside sourceFrame so they are not reported as holes.
    QQueue<QPair<int, int>> queue;
    auto tryEnqueueOutside = [&](int i, int j) {
        const size_t idx = static_cast<size_t>(j) * nx + i;
        if (isHole[idx] && !inFrame[idx]) {
            isHole[idx] = 0;
            queue.enqueue({i, j});
        }
    };

    for (int i = 0; i < nx; ++i) {
        tryEnqueueOutside(i, 0);
        tryEnqueueOutside(i, ny - 1);
    }
    for (int j = 0; j < ny; ++j) {
        tryEnqueueOutside(0, j);
        tryEnqueueOutside(nx - 1, j);
    }

    while (!queue.isEmpty()) {
        const auto [ci, cj] = queue.dequeue();
        if (ci > 0) {
            tryEnqueueOutside(ci - 1, cj);
        }
        if (ci + 1 < nx) {
            tryEnqueueOutside(ci + 1, cj);
        }
        if (cj > 0) {
            tryEnqueueOutside(ci, cj - 1);
        }
        if (cj + 1 < ny) {
            tryEnqueueOutside(ci, cj + 1);
        }
    }

    // Merge contiguous hole cells via horizontal-first greedy maximal rectangle sweep.
    QVector<QRect> holes;
    for (int j = 0; j < ny; ++j) {
        for (int i = 0; i < nx; ++i) {
            if (!isHole[static_cast<size_t>(j) * nx + i]) {
                continue;
            }

            int w = 1;
            while (i + w < nx && isHole[static_cast<size_t>(j) * nx + (i + w)]) {
                ++w;
            }

            int h = 1;
            while (j + h < ny) {
                bool rowOk = true;
                for (int k = 0; k < w; ++k) {
                    if (!isHole[static_cast<size_t>(j + h) * nx + (i + k)]) {
                        rowOk = false;
                        break;
                    }
                }
                if (!rowOk) {
                    break;
                }
                ++h;
            }

            for (int r = 0; r < h; ++r) {
                for (int k = 0; k < w; ++k) {
                    isHole[static_cast<size_t>(j + r) * nx + (i + k)] = 0;
                }
            }

            holes.push_back(QRect(xs[i], ys[j], xs[i + w] - xs[i], ys[j + h] - ys[j]));
        }
    }

    return holes;
}

bool ChunkModel::hasNonGhostOverlap() const
{
    for (int i = 0; i < m_chunks.size(); ++i) {
        if (m_chunks[i].staged || m_chunks[i].ghosted) {
            continue;
        }
        const QRect ri = m_chunks[i].rect();
        for (int j = i + 1; j < m_chunks.size(); ++j) {
            if (m_chunks[j].staged || m_chunks[j].ghosted) {
                continue;
            }
            if (rectsOverlap(ri, m_chunks[j].rect())) {
                return true;
            }
        }
    }
    return false;
}

bool ChunkModel::overlapsActiveNonGhosted(const QRect& candidateRect, int ignoreChunkId) const
{
    for (const Chunk& c : m_chunks) {
        if (c.id == ignoreChunkId || c.staged || c.ghosted) {
            continue;
        }
        if (rectsOverlap(candidateRect, c.rect())) {
            return true;
        }
    }
    return false;
}

QJsonObject ChunkModel::toJson(std::function<QString(const QImage&)> saveImageAsset) const
{
    QJsonObject obj;
    obj.insert(QStringLiteral("nextChunkId"), m_nextChunkId);
    obj.insert(QStringLiteral("nextGroupId"), m_nextGroupId);

    QJsonArray deletedArr;
    for (const QRect& r : m_deletedOriginalRects) {
        deletedArr.append(rectToJson(r));
    }
    obj.insert(QStringLiteral("deletedOriginalRects"), deletedArr);

    QJsonArray chunksArr;
    for (const Chunk& c : m_chunks) {
        QJsonObject cObj;
        cObj.insert(QStringLiteral("id"), c.id);
        cObj.insert(QStringLiteral("originalRect"), rectToJson(c.originalRect));
        cObj.insert(QStringLiteral("pos"), QJsonObject{
                                              {QStringLiteral("x"), c.pos.x()},
                                              {QStringLiteral("y"), c.pos.y()},
                                          });
        cObj.insert(QStringLiteral("size"), QJsonObject{
                                                {QStringLiteral("w"), c.size.width()},
                                                {QStringLiteral("h"), c.size.height()},
                                            });
        cObj.insert(QStringLiteral("opacity"), c.opacity);
        cObj.insert(QStringLiteral("pinned"), c.pinned);
        cObj.insert(QStringLiteral("ghosted"), c.ghosted);
        cObj.insert(QStringLiteral("staged"), c.staged);
        cObj.insert(QStringLiteral("groupId"), c.groupId);
        cObj.insert(QStringLiteral("isAiCreated"), c.isAiCreated);
        cObj.insert(QStringLiteral("activeVariant"), c.activeVariant);

        QJsonArray variantsArr;
        for (const ChunkVariant& v : c.variants) {
            QJsonObject vObj;
            vObj.insert(QStringLiteral("id"), v.id);
            vObj.insert(QStringLiteral("prompt"), v.prompt);
            vObj.insert(QStringLiteral("provider"), v.provider);
            if (!v.subRegion.isEmpty()) {
                vObj.insert(QStringLiteral("subRegion"), rectToJson(v.subRegion));
            }
            QString hash = v.assetHash;
            if (saveImageAsset && !v.image.isNull()) {
                const QString saved = saveImageAsset(v.image);
                if (!saved.isEmpty()) {
                    hash = saved;
                }
            }
            vObj.insert(QStringLiteral("assetHash"), hash);
            variantsArr.append(vObj);
        }
        cObj.insert(QStringLiteral("variants"), variantsArr);
        chunksArr.append(cObj);
    }

    obj.insert(QStringLiteral("chunks"), chunksArr);
    return obj;
}

ChunkModel ChunkModel::fromJson(const QJsonObject& obj,
                                std::function<QImage(const QString&)> loadImageAsset)
{
    ChunkModel model;
    if (obj.isEmpty()) {
        return model;
    }

    int maxChunkId = 0;
    int maxGroupId = 0;

    const QJsonArray deletedArr = obj.value(QStringLiteral("deletedOriginalRects")).toArray();
    for (const QJsonValue& val : deletedArr) {
        if (!val.isObject()) {
            continue;
        }
        const QRect r = rectFromJson(val.toObject());
        if (r.isValid() && !r.isEmpty()) {
            model.m_deletedOriginalRects.push_back(r);
        }
    }

    const QJsonArray chunksArr = obj.value(QStringLiteral("chunks")).toArray();
    for (const QJsonValue& val : chunksArr) {
        if (!val.isObject()) {
            continue;
        }
        const QJsonObject cObj = val.toObject();
        const QJsonObject sizeObj = cObj.value(QStringLiteral("size")).toObject();
        const QSize sz(sizeObj.value(QStringLiteral("w")).toInt(),
                       sizeObj.value(QStringLiteral("h")).toInt());
        if (sz.width() <= 0 || sz.height() <= 0) {
            continue;
        }

        Chunk c;
        c.id = cObj.value(QStringLiteral("id")).toInt();
        if (c.id <= 0) {
            c.id = maxChunkId + 1;
        }
        maxChunkId = std::max(maxChunkId, c.id);

        c.originalRect = rectFromJson(cObj.value(QStringLiteral("originalRect")).toObject());
        const QJsonObject posObj = cObj.value(QStringLiteral("pos")).toObject();
        c.pos = QPoint(posObj.value(QStringLiteral("x")).toInt(),
                       posObj.value(QStringLiteral("y")).toInt());
        c.size = sz;
        c.opacity = std::clamp(cObj.value(QStringLiteral("opacity")).toDouble(1.0), 0.1, 1.0);
        c.pinned = cObj.value(QStringLiteral("pinned")).toBool(false);
        c.ghosted = cObj.value(QStringLiteral("ghosted")).toBool(false);
        c.staged = cObj.value(QStringLiteral("staged")).toBool(false);
        c.groupId = std::max(0, cObj.value(QStringLiteral("groupId")).toInt(0));
        maxGroupId = std::max(maxGroupId, c.groupId);
        c.isAiCreated = cObj.value(QStringLiteral("isAiCreated")).toBool(false);

        const QJsonArray variantsArr = cObj.value(QStringLiteral("variants")).toArray();
        for (const QJsonValue& vVal : variantsArr) {
            if (!vVal.isObject()) {
                continue;
            }
            const QJsonObject vObj = vVal.toObject();
            ChunkVariant v;
            v.id = vObj.value(QStringLiteral("id")).toString();
            v.prompt = vObj.value(QStringLiteral("prompt")).toString();
            v.provider = vObj.value(QStringLiteral("provider")).toString();
            if (vObj.contains(QStringLiteral("subRegion"))) {
                v.subRegion = rectFromJson(vObj.value(QStringLiteral("subRegion")).toObject());
            }
            v.assetHash = vObj.value(QStringLiteral("assetHash")).toString();
            if (loadImageAsset && !v.assetHash.isEmpty()) {
                v.image = loadImageAsset(v.assetHash);
            }
            c.variants.push_back(std::move(v));
        }

        if (!c.variants.isEmpty()) {
            c.activeVariant = std::clamp(cObj.value(QStringLiteral("activeVariant")).toInt(0),
                                         0,
                                         static_cast<int>(c.variants.size()) - 1);
        } else {
            c.activeVariant = 0;
        }

        model.m_chunks.push_back(std::move(c));
    }

    model.m_nextChunkId = std::max(obj.value(QStringLiteral("nextChunkId")).toInt(1), maxChunkId + 1);
    model.m_nextGroupId = std::max(obj.value(QStringLiteral("nextGroupId")).toInt(1), maxGroupId + 1);
    return model;
}
