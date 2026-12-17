#include "core/ScrollStitcher.h"

#include <QPainter>
#include <QtGlobal>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <vector>

namespace {

constexpr int kSigBuckets = 48;

struct RowSignature {
    std::array<uint8_t, kSigBuckets * 3> rgb{};
    double spread = 0.0;
};

struct FrameSummary {
    int colStart = 0;
    int colEnd = 0;
    std::vector<RowSignature> rows;
};

FrameSummary summarizeFrame(const QImage& img, int rightGutterExcludePx)
{
    FrameSummary out;
    const int w = img.width();
    const int h = img.height();
    out.colStart = (w > 80) ? 4 : 0;
    out.colEnd = (w > rightGutterExcludePx + 40) ? (w - rightGutterExcludePx) : w;
    const int span = std::max(1, out.colEnd - out.colStart);

    out.rows.resize(static_cast<size_t>(h));
    for (int y = 0; y < h; ++y) {
        const QRgb* line = reinterpret_cast<const QRgb*>(img.constScanLine(y));
        RowSignature& sig = out.rows[static_cast<size_t>(y)];
        for (int b = 0; b < kSigBuckets; ++b) {
            const int x0 = out.colStart + (b * span) / kSigBuckets;
            const int x1 = std::max(x0 + 1, out.colStart + ((b + 1) * span) / kSigBuckets);
            const int step = std::max(1, (x1 - x0) / 4);
            int sumR = 0;
            int sumG = 0;
            int sumB = 0;
            int count = 0;
            for (int x = x0; x < x1; x += step) {
                const QRgb px = line[x];
                sumR += qRed(px);
                sumG += qGreen(px);
                sumB += qBlue(px);
                ++count;
            }
            const int idx = b * 3;
            sig.rgb[static_cast<size_t>(idx)] = static_cast<uint8_t>(sumR / count);
            sig.rgb[static_cast<size_t>(idx + 1)] = static_cast<uint8_t>(sumG / count);
            sig.rgb[static_cast<size_t>(idx + 2)] = static_cast<uint8_t>(sumB / count);
        }

        double spreadAccum = 0.0;
        for (int b = 1; b < kSigBuckets; ++b) {
            const size_t cur = static_cast<size_t>(b * 3);
            const size_t prev = static_cast<size_t>((b - 1) * 3);
            const int dr = std::abs(int(sig.rgb[cur]) - int(sig.rgb[prev]));
            const int dg = std::abs(int(sig.rgb[cur + 1]) - int(sig.rgb[prev + 1]));
            const int db = std::abs(int(sig.rgb[cur + 2]) - int(sig.rgb[prev + 2]));
            spreadAccum += (dr + dg + db) / 3.0;
        }
        sig.spread = spreadAccum / double(kSigBuckets - 1);
    }
    return out;
}

double exactRowMad(const QImage& a, const QImage& b, int yA, int yB, int colStart, int colEnd, int xStep)
{
    const QRgb* lineA = reinterpret_cast<const QRgb*>(a.constScanLine(yA));
    const QRgb* lineB = reinterpret_cast<const QRgb*>(b.constScanLine(yB));
    double accum = 0.0;
    int count = 0;
    for (int x = colStart; x < colEnd; x += xStep) {
        const QRgb pa = lineA[x];
        const QRgb pb = lineB[x];
        accum += std::abs(qRed(pa) - qRed(pb))
            + std::abs(qGreen(pa) - qGreen(pb))
            + std::abs(qBlue(pa) - qBlue(pb));
        ++count;
    }
    return count > 0 ? accum / (3.0 * double(count)) : 0.0;
}

double sigRowMad(const RowSignature& a, const RowSignature& b)
{
    int accum = 0;
    for (size_t i = 0; i < a.rgb.size(); ++i) {
        accum += std::abs(int(a.rgb[i]) - int(b.rgb[i]));
    }
    return double(accum) / double(a.rgb.size());
}

struct FineMatchScore {
    double weightedMad = std::numeric_limits<double>::infinity();
    double rawMad = std::numeric_limits<double>::infinity();
    double texturedFraction = 0.0;
};

FineMatchScore evaluateFineDelta(const QImage& prev,
                                 const QImage& next,
                                 const FrameSummary& prevSum,
                                 const FrameSummary& nextSum,
                                 int bandTop,
                                 int bandBot,
                                 int deltaY)
{
    FineMatchScore score;
    const int overlap = (bandBot - bandTop) - deltaY;
    if (overlap <= 0) {
        return score;
    }

    const int xStep = std::max(1, (prevSum.colEnd - prevSum.colStart) / 220);
    const int yStep = (overlap > 360) ? 2 : 1;

    double wSum = 0.0;
    double wDiff = 0.0;
    double rawDiff = 0.0;
    int sampledRows = 0;
    int texturedRows = 0;

    for (int i = 0; i < overlap; i += yStep) {
        const int yPrev = bandTop + deltaY + i;
        const int yNext = bandTop + i;
        const double mad = exactRowMad(prev, next, yPrev, yNext, prevSum.colStart, prevSum.colEnd, xStep);
        const double spread =
            0.5 * (prevSum.rows[static_cast<size_t>(yPrev)].spread
                   + nextSum.rows[static_cast<size_t>(yNext)].spread);
        const double w = 1.0 + std::min(12.0, 0.3 * spread);
        wSum += w;
        wDiff += w * mad;
        rawDiff += mad;
        ++sampledRows;
        if (spread >= 4.0) {
            ++texturedRows;
        }
    }

    if (sampledRows > 0 && wSum > 0.0) {
        score.weightedMad = wDiff / wSum;
        score.rawMad = rawDiff / double(sampledRows);
        score.texturedFraction = double(texturedRows) / double(sampledRows);
    }
    return score;
}

} // namespace

ScrollStitcher::ScrollStitcher()
    : m_opts{}
{
}

ScrollStitcher::ScrollStitcher(Options opts)
    : m_opts(opts)
{
}

void ScrollStitcher::reset()
{
    m_prevFrame = {};
    m_strips.clear();
    m_pendingFooter = {};
    m_width = 0;
    m_frameHeight = 0;
    m_frameCount = 0;
    m_committedHeight = 0;
    m_prevCommittedBottomY = 0;
    m_stickyTop = 0;
    m_stickyBottom = 0;
    m_hasCommittedFirstSplit = false;
}

ScrollStitchStepResult ScrollStitcher::addFrame(const QImage& rawFrame)
{
    ScrollStitchStepResult res;
    if (rawFrame.isNull() || rawFrame.width() <= 0 || rawFrame.height() <= 0) {
        return res;
    }

    const QImage frame = (rawFrame.format() == QImage::Format_ARGB32)
        ? rawFrame
        : rawFrame.convertToFormat(QImage::Format_ARGB32);

    if (m_frameCount == 0) {
        m_prevFrame = frame;
        m_width = frame.width();
        m_frameHeight = frame.height();
        m_frameCount = 1;
        m_strips.clear();
        m_strips.push_back(frame);
        m_committedHeight = frame.height();
        m_prevCommittedBottomY = frame.height();
        res.accepted = true;
        return res;
    }

    if (frame.width() != m_width || frame.height() != m_frameHeight) {
        return res;
    }

    if (reachedMaxHeight()) {
        res.reachedEnd = true;
        return res;
    }

    const int h = m_frameHeight;
    const FrameSummary prevSum = summarizeFrame(m_prevFrame, m_opts.rightGutterExcludePx);
    const FrameSummary nextSum = summarizeFrame(frame, m_opts.rightGutterExcludePx);

    const int quickXStep = std::max(1, (prevSum.colEnd - prevSum.colStart) / 160);
    std::vector<double> pairRowMad(static_cast<size_t>(h), 0.0);
    double overallMad = 0.0;
    int changedRows = 0;
    for (int y = 0; y < h; ++y) {
        const double mad = exactRowMad(
            m_prevFrame, frame, y, y, prevSum.colStart, prevSum.colEnd, quickXStep);
        pairRowMad[static_cast<size_t>(y)] = mad;
        overallMad += mad;
        if (mad > 3.5) {
            ++changedRows;
        }
    }
    overallMad /= double(h);

    if (overallMad <= 1.8 || (changedRows * 100 < h * 2 && overallMad <= 4.0)) {
        res.reachedEnd = true;
        res.matchMad = overallMad;
        return res;
    }

    // Detect static leading / trailing sticky bands between this consecutive frame pair.
    const int maxStickyTop = std::min((h * 35) / 100, std::max(0, h - 64));
    int rawTop = 0;
    while (rawTop < maxStickyTop && pairRowMad[static_cast<size_t>(rawTop)] <= m_opts.stickyRowMaxMad) {
        ++rawTop;
    }

    const int maxStickyBot = std::min((h * 25) / 100, std::max(0, h - rawTop - 64));
    int rawBot = 0;
    while (rawBot < maxStickyBot
           && pairRowMad[static_cast<size_t>(h - 1 - rawBot)] <= m_opts.stickyRowMaxMad) {
        ++rawBot;
    }

    const int bandTop = rawTop;
    const int bandBot = h - rawBot;
    const int bandHeight = bandBot - bandTop;
    if (bandHeight < 48) {
        res.reachedEnd = true;
        return res;
    }

    // Coarse search across all candidate vertical shifts using compact row signatures.
    const int minDelta = 8;
    const int minOverlap = std::min(bandHeight / 2, std::max(32, bandHeight / 6));
    const int maxDelta = std::max(minDelta, bandHeight - minOverlap);

    struct CoarseCand {
        int deltaY = 0;
        double score = std::numeric_limits<double>::infinity();
    };
    std::vector<CoarseCand> coarse;
    coarse.reserve(static_cast<size_t>(maxDelta - minDelta + 1));

    for (int dy = minDelta; dy <= maxDelta; ++dy) {
        const int overlap = bandHeight - dy;
        const int yStep = (overlap > 240) ? 2 : 1;
        double wSum = 0.0;
        double wDiff = 0.0;
        for (int i = 0; i < overlap; i += yStep) {
            const auto& rPrev = prevSum.rows[static_cast<size_t>(bandTop + dy + i)];
            const auto& rNext = nextSum.rows[static_cast<size_t>(bandTop + i)];
            const double w = 1.0 + std::min(12.0, 0.3 * 0.5 * (rPrev.spread + rNext.spread));
            wSum += w;
            wDiff += w * sigRowMad(rPrev, rNext);
        }
        coarse.push_back({dy, wSum > 0.0 ? (wDiff / wSum) : std::numeric_limits<double>::infinity()});
    }

    std::sort(coarse.begin(), coarse.end(), [](const CoarseCand& a, const CoarseCand& b) {
        return a.score < b.score;
    });

    // Pick top distinct coarse peaks and refine with exact interior pixel verification.
    QVector<int> refineDeltas;
    for (const CoarseCand& c : coarse) {
        bool nearExisting = false;
        for (int existing : refineDeltas) {
            if (std::abs(existing - c.deltaY) <= 3) {
                nearExisting = true;
                break;
            }
        }
        if (!nearExisting) {
            refineDeltas.push_back(c.deltaY);
            if (refineDeltas.size() >= 6) {
                break;
            }
        }
    }
    if (!refineDeltas.isEmpty()) {
        const int bestCoarse = refineDeltas.first();
        for (int offset = -2; offset <= 2; ++offset) {
            const int d = bestCoarse + offset;
            if (d >= minDelta && d <= maxDelta && !refineDeltas.contains(d)) {
                refineDeltas.push_back(d);
            }
        }
    }

    int bestDelta = 0;
    FineMatchScore bestFine;
    for (int dy : refineDeltas) {
        const FineMatchScore sc =
            evaluateFineDelta(m_prevFrame, frame, prevSum, nextSum, bandTop, bandBot, dy);
        if (sc.weightedMad < bestFine.weightedMad - 0.15
            || (std::abs(sc.weightedMad - bestFine.weightedMad) <= 0.15
                && sc.texturedFraction > bestFine.texturedFraction + 0.05)) {
            bestFine = sc;
            bestDelta = dy;
        }
    }

    const bool confident = (bestDelta >= minDelta && bestFine.rawMad <= m_opts.matchMaxMad);

    // Update persistent sticky header / footer tracking.
    if (!m_hasCommittedFirstSplit) {
        m_stickyTop = rawTop;
        m_stickyBottom = rawBot;
        m_hasCommittedFirstSplit = true;

        // Trim Frame 0's tentative sticky bottom out of the committed body so intermediate
        // frames don't duplicate a fixed footer bar; finalize() appends the final footer once.
        if (m_stickyBottom > 0 && !m_strips.isEmpty() && m_strips.first().height() > m_stickyBottom) {
            const int keepH = h - m_stickyBottom;
            m_strips[0] = m_strips[0].copy(0, 0, m_width, keepH);
            m_committedHeight = keepH;
            m_prevCommittedBottomY = keepH;
        }
    } else {
        m_stickyTop = std::min(m_stickyTop, rawTop);
        m_stickyBottom = std::min(m_stickyBottom, rawBot);
    }

    const int effectiveTop = m_stickyTop;
    const int effectiveBot = m_stickyBottom;
    const int appendEnd = h - effectiveBot;

    int appendStart = effectiveTop;
    int effectiveDelta = 0;
    if (confident) {
        appendStart = std::max(effectiveTop, m_prevCommittedBottomY - bestDelta);
        effectiveDelta = bestDelta;
    } else {
        // Zero-overlap jump fallback: append the interior scrolling band safely without repeating sticky top.
        res.lowConfidence = true;
        appendStart = effectiveTop;
        effectiveDelta = std::max(0, appendEnd - appendStart);
    }

    if (appendEnd > appendStart) {
        int stripH = appendEnd - appendStart;
        const int budget = std::max(0, m_opts.maxOutputHeightPx - m_committedHeight - effectiveBot);
        if (stripH > budget) {
            stripH = budget;
        }
        if (stripH > 0) {
            m_strips.push_back(frame.copy(0, appendStart, m_width, stripH));
            m_committedHeight += stripH;
        }
    }

    m_pendingFooter = (effectiveBot > 0) ? frame.copy(0, h - effectiveBot, m_width, effectiveBot) : QImage();
    m_prevCommittedBottomY = appendEnd;
    m_prevFrame = frame;
    ++m_frameCount;

    res.accepted = true;
    res.deltaY = effectiveDelta;
    res.stickyTop = effectiveTop;
    res.stickyBottom = effectiveBot;
    res.matchMad = bestFine.rawMad;
    return res;
}

QImage ScrollStitcher::finalize() const
{
    if (m_strips.isEmpty() || m_width <= 0) {
        return {};
    }

    const int footerH = m_pendingFooter.isNull() ? 0 : m_pendingFooter.height();
    const int totalH = m_committedHeight + footerH;
    if (totalH <= 0) {
        return {};
    }

    QImage out(m_width, totalH, QImage::Format_ARGB32);
    out.fill(Qt::transparent);

    QPainter p(&out);
    int y = 0;
    for (const QImage& strip : m_strips) {
        p.drawImage(0, y, strip);
        y += strip.height();
    }
    if (footerH > 0) {
        p.drawImage(0, y, m_pendingFooter);
    }
    p.end();
    return out;
}
