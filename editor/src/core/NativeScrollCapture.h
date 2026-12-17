#pragma once

#include <QRect>
#include <QSize>
#include <QString>

struct NativeScrollCaptureOptions {
    QString geometry;           // Slurp logical geometry string: "X,Y WxH"
    QString outputPngPath;      // Destination path for stitched PNG
    int initialSettleMs = 220;  // Wait after slurp exits before Frame 0
    int scrollSettleMs = 340;   // Wait after sending scroll notches before grabbing next frame
    int maxSteps = 48;          // Safety cap on scroll iterations
    int maxOutputHeightPx = 24000;
    int abortPointerMovePx = 45; // User moves mouse >= this many logical px to stop early
};

struct NativeScrollCaptureResult {
    bool ok = false;
    bool stoppedByUser = false;
    bool usedVirtualPointer = false;
    int frameCount = 0;
    QSize outputSize;
    QString error;
};

class NativeScrollCapture {
public:
    static bool parseGeometry(const QString& geomText, QRect* outRect);
    static int computeAdaptiveNotches(int currentNotches,
                                      int measuredDeltaY,
                                      int scrollableBandHeightPx,
                                      bool lowConfidence);
    static NativeScrollCaptureResult run(const NativeScrollCaptureOptions& opts);
};
