#pragma once

#include <QImage>
#include <QVector>

struct ScrollStitchStepResult {
    bool accepted = false;
    bool reachedEnd = false;
    bool lowConfidence = false;
    int deltaY = 0;
    int stickyTop = 0;
    int stickyBottom = 0;
    double matchMad = 0.0;
};

class ScrollStitcher {
public:
    struct Options {
        int rightGutterExcludePx = 22;
        double stickyRowMaxMad = 2.5;
        double matchMaxMad = 16.0;
        int maxOutputHeightPx = 24000;
    };

    ScrollStitcher();
    explicit ScrollStitcher(Options opts);

    void reset();
    ScrollStitchStepResult addFrame(const QImage& frame);
    QImage finalize() const;

    int frameCount() const { return m_frameCount; }
    int currentHeight() const { return m_committedHeight + (m_pendingFooter.isNull() ? 0 : m_pendingFooter.height()); }
    int detectedStickyTop() const { return m_stickyTop; }
    int detectedStickyBottom() const { return m_stickyBottom; }
    bool reachedMaxHeight() const { return currentHeight() >= m_opts.maxOutputHeightPx; }

private:
    Options m_opts;
    QImage m_prevFrame;
    QVector<QImage> m_strips;
    QImage m_pendingFooter;
    int m_width = 0;
    int m_frameHeight = 0;
    int m_frameCount = 0;
    int m_committedHeight = 0;
    int m_prevCommittedBottomY = 0;
    int m_stickyTop = 0;
    int m_stickyBottom = 0;
    bool m_hasCommittedFirstSplit = false;
};
