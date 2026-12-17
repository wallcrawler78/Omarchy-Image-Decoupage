#include <QtTest/QtTest>

#include <QImage>
#include <QPainter>
#include <QFont>

#include "core/NativeScrollCapture.h"
#include "core/ScrollStitcher.h"

namespace {

// Build a synthetic tall web page with distinct textured sections, dark negative space,
// and an optional simulated scrollbar thumb on the right edge.
QImage makeSyntheticTallPage(int width, int totalHeight)
{
    QImage page(width, totalHeight, QImage::Format_ARGB32);
    page.fill(QColor(0x11, 0x13, 0x1a));
    QPainter p(&page);
    p.setRenderHint(QPainter::Antialiasing, true);

    const QColor accents[] = {
        QColor(0x7a, 0xa2, 0xf7),
        QColor(0xf7, 0x76, 0x8e),
        QColor(0x9e, 0xce, 0x6a),
        QColor(0xe0, 0xaf, 0x68),
        QColor(0xbb, 0x9a, 0xf7),
        QColor(0x7d, 0xcf, 0xff),
    };

    QFont f = p.font();
    f.setPixelSize(22);
    f.setBold(true);
    p.setFont(f);

    int sectionIdx = 0;
    for (int y = 24; y < totalHeight - 40; y += 110) {
        const QColor col = accents[sectionIdx % 6];
        const int cardX = 28 + ((sectionIdx * 17) % 45);
        const int cardW = width - cardX - 48;
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(0x1f, 0x23, 0x35));
        p.drawRoundedRect(QRect(cardX, y, cardW, 84), 8, 8);

        p.setBrush(col);
        p.drawRoundedRect(QRect(cardX + 12, y + 14, 56, 56), 6, 6);

        p.setPen(QColor(0xe0, 0xe6, 0xf8));
        p.drawText(QRect(cardX + 82, y + 12, cardW - 96, 30),
                   Qt::AlignLeft | Qt::AlignVCenter,
                   QStringLiteral("Section #%1 — Unique Heading %2").arg(sectionIdx + 1).arg(y));

        p.setPen(col);
        for (int bar = 0; bar < 5; ++bar) {
            const int bw = 40 + ((sectionIdx * 37 + bar * 29) % 140);
            p.fillRect(cardX + 82 + bar * 26, y + 48 + (bar % 2) * 10, bw % 90 + 18, 6, col);
        }
        ++sectionIdx;
    }
    return page;
}

QImage sliceViewport(const QImage& tallPage,
                     int scrollY,
                     int viewHeight,
                     int stickyTop,
                     int stickyBottom,
                     bool drawMovingScrollbar)
{
    const int w = tallPage.width();
    QImage frame = tallPage.copy(0, scrollY, w, viewHeight);
    QPainter p(&frame);

    if (stickyTop > 0) {
        p.fillRect(0, 0, w, stickyTop, QColor(0x18, 0x1a, 0x26));
        p.setPen(QColor(0xc0, 0xca, 0xf5));
        p.drawText(QRect(16, 0, w - 32, stickyTop), Qt::AlignVCenter | Qt::AlignLeft,
                   QStringLiteral("FIXED TOP NAVBAR · HOME · DOCS · PRICING"));
        p.fillRect(0, stickyTop - 2, w, 2, QColor(0x7a, 0xa2, 0xf7));
    }

    if (stickyBottom > 0) {
        p.fillRect(0, viewHeight - stickyBottom, w, stickyBottom, QColor(0x18, 0x1a, 0x26));
        p.fillRect(0, viewHeight - stickyBottom, w, 2, QColor(0x41, 0x48, 0x68));
        p.setPen(QColor(0xa9, 0xb1, 0xd6));
        p.drawText(QRect(16, viewHeight - stickyBottom, w - 32, stickyBottom),
                   Qt::AlignVCenter | Qt::AlignLeft,
                   QStringLiteral("FIXED FOOTER STATUS BAR"));
    }

    if (drawMovingScrollbar) {
        p.fillRect(w - 14, stickyTop, 14, viewHeight - stickyTop - stickyBottom, QColor(0x12, 0x13, 0x1c));
        const int trackH = viewHeight - stickyTop - stickyBottom;
        const int thumbH = std::max(24, (trackH * viewHeight) / std::max(viewHeight, tallPage.height()));
        const int maxScroll = std::max(1, tallPage.height() - viewHeight);
        const int thumbY = stickyTop + (scrollY * (trackH - thumbH)) / maxScroll;
        p.fillRect(w - 11, thumbY, 8, thumbH, QColor(0x7a, 0xa2, 0xf7));
    }
    return frame;
}

double interiorImageMad(const QImage& a, const QImage& b, int rightMargin)
{
    if (a.size() != b.size()) {
        return 999.0;
    }
    const QImage ia = a.convertToFormat(QImage::Format_ARGB32);
    const QImage ib = b.convertToFormat(QImage::Format_ARGB32);
    const int w = std::max(1, ia.width() - rightMargin);
    double sum = 0.0;
    int count = 0;
    for (int y = 0; y < ia.height(); ++y) {
        const QRgb* la = reinterpret_cast<const QRgb*>(ia.constScanLine(y));
        const QRgb* lb = reinterpret_cast<const QRgb*>(ib.constScanLine(y));
        for (int x = 0; x < w; ++x) {
            sum += std::abs(qRed(la[x]) - qRed(lb[x]))
                + std::abs(qGreen(la[x]) - qGreen(lb[x]))
                + std::abs(qBlue(la[x]) - qBlue(lb[x]));
            ++count;
        }
    }
    return count > 0 ? sum / (3.0 * double(count)) : 0.0;
}

} // namespace

class TestScrollStitcher : public QObject {
    Q_OBJECT

private slots:
    void testPlainScrollExactPixelStitchAndEndDetection();
    void testStickyHeaderFooterAndMovingScrollbarDeduplication();
    void testMaxOutputHeightSafetyCap();
    void testGeometryParsingAndAdaptiveNotches();
};

void TestScrollStitcher::testPlainScrollExactPixelStitchAndEndDetection()
{
    const QImage page = makeSyntheticTallPage(640, 1950);
    const int viewH = 500;
    const QVector<int> offsets = {0, 310, 620, 960, 1270, 1450};

    ScrollStitcher stitcher;
    for (int i = 0; i < offsets.size(); ++i) {
        const QImage frame = sliceViewport(page, offsets[i], viewH, 0, 0, true);
        const ScrollStitchStepResult res = stitcher.addFrame(frame);
        QVERIFY(res.accepted);
        QVERIFY(!res.reachedEnd);
        QVERIFY(!res.lowConfidence);
        if (i > 0) {
            QCOMPARE(res.deltaY, offsets[i] - offsets[i - 1]);
        }
    }

    // Duplicate final frame signals bottom of page cleanly.
    const ScrollStitchStepResult endRes =
        stitcher.addFrame(sliceViewport(page, offsets.last(), viewH, 0, 0, true));
    QVERIFY(!endRes.accepted);
    QVERIFY(endRes.reachedEnd);

    const QImage stitched = stitcher.finalize();
    QCOMPARE(stitched.width(), 640);
    QCOMPARE(stitched.height(), 1950);
    // Exclude moving scrollbar gutter when verifying pixel-exact interior reconstruction.
    QVERIFY2(interiorImageMad(stitched, page, 24) < 0.01,
             qPrintable(QStringLiteral("Unexpected interior MAD: %1")
                            .arg(interiorImageMad(stitched, page, 24))));
}

void TestScrollStitcher::testStickyHeaderFooterAndMovingScrollbarDeduplication()
{
    const QImage page = makeSyntheticTallPage(720, 1760);
    const int viewH = 520;
    const int stickyTop = 54;
    const int stickyBot = 40;
    const QVector<int> offsets = {0, 260, 520, 820, 1100, 1240};

    ScrollStitcher stitcher;
    for (int i = 0; i < offsets.size(); ++i) {
        const QImage frame = sliceViewport(page, offsets[i], viewH, stickyTop, stickyBot, true);
        const ScrollStitchStepResult res = stitcher.addFrame(frame);
        QVERIFY(res.accepted);
        QVERIFY(!res.reachedEnd);
        QVERIFY(!res.lowConfidence);
        if (i > 0) {
            QCOMPARE(res.deltaY, offsets[i] - offsets[i - 1]);
            QCOMPARE(res.stickyTop, stickyTop);
            QCOMPARE(res.stickyBottom, stickyBot);
        }
    }

    const QImage stitched = stitcher.finalize();
    // Height equals full page (stickyTop once at top + scrolled interior + stickyBot once at bottom).
    QCOMPARE(stitched.width(), 720);
    QCOMPARE(stitched.height(), 1760);

    // Interior between stickyTop and totalHeight - stickyBot matches the original tall page pixel-for-pixel!
    const QImage stitchedBody = stitched.copy(0, stickyTop, 720, 1760 - stickyTop - stickyBot);
    const QImage pageBody = page.copy(0, stickyTop, 720, 1760 - stickyTop - stickyBot);
    QVERIFY2(interiorImageMad(stitchedBody, pageBody, 24) < 0.01,
             qPrintable(QStringLiteral("Sticky-dedup body MAD: %1")
                            .arg(interiorImageMad(stitchedBody, pageBody, 24))));
}

void TestScrollStitcher::testMaxOutputHeightSafetyCap()
{
    ScrollStitcher::Options opts;
    opts.maxOutputHeightPx = 900;
    ScrollStitcher stitcher(opts);

    const QImage page = makeSyntheticTallPage(500, 2200);
    const QVector<int> offsets = {0, 250, 500, 750, 1000};
    for (int off : offsets) {
        stitcher.addFrame(sliceViewport(page, off, 400, 0, 0, false));
    }

    const QImage out = stitcher.finalize();
    QVERIFY(out.height() <= 900);
    QVERIFY(stitcher.reachedMaxHeight());
}

void TestScrollStitcher::testGeometryParsingAndAdaptiveNotches()
{
    QRect r;
    QVERIFY(NativeScrollCapture::parseGeometry(QStringLiteral("120,48 1184x920"), &r));
    QCOMPARE(r, QRect(120, 48, 1184, 920));

    QVERIFY(NativeScrollCapture::parseGeometry(QStringLiteral(" -10,0 800X600 "), &r));
    QCOMPARE(r, QRect(-10, 0, 800, 600));

    QVERIFY(!NativeScrollCapture::parseGeometry(QStringLiteral("10,10 12x12"), &r));
    QVERIFY(!NativeScrollCapture::parseGeometry(QStringLiteral("not-a-geometry"), &r));

    // Adaptive notches calibrate to ~58% of scrollable band height per step.
    // Suppose 4 notches scrolled 400px (100 px/notch) on a 1000px band -> target 580px -> 6 notches.
    QCOMPARE(NativeScrollCapture::computeAdaptiveNotches(4, 400, 1000, false), 6);
    // Low-confidence oversized jump halves notch count cleanly.
    QCOMPARE(NativeScrollCapture::computeAdaptiveNotches(8, 900, 1000, true), 4);
    QCOMPARE(NativeScrollCapture::computeAdaptiveNotches(1, 900, 1000, true), 1);
}

QTEST_MAIN(TestScrollStitcher)
#include "test_scroll_stitcher.moc"
