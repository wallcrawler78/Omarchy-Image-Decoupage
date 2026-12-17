#include "core/NativeScrollCapture.h"

#include "core/ScrollStitcher.h"

#include <QElapsedTimer>
#include <QImage>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPoint>
#include <QProcess>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QThread>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <optional>

#ifdef OMARCHY_HAS_WLR_VIRTUAL_POINTER
#include <wayland-client.h>
#include "wlr-virtual-pointer-unstable-v1-client-protocol.h"
#endif

namespace {

#ifdef OMARCHY_HAS_WLR_VIRTUAL_POINTER
class WlrVirtualScroller {
public:
    WlrVirtualScroller() = default;
    ~WlrVirtualScroller() { disconnect(); }

    WlrVirtualScroller(const WlrVirtualScroller&) = delete;
    WlrVirtualScroller& operator=(const WlrVirtualScroller&) = delete;

    bool connectToCompositor()
    {
        disconnect();
        m_display = wl_display_connect(nullptr);
        if (!m_display) {
            return false;
        }
        m_registry = wl_display_get_registry(m_display);
        if (!m_registry) {
            disconnect();
            return false;
        }
        static const wl_registry_listener kRegListener = {
            &WlrVirtualScroller::onGlobal,
            &WlrVirtualScroller::onGlobalRemove,
        };
        wl_registry_add_listener(m_registry, &kRegListener, this);
        wl_display_roundtrip(m_display);

        if (!m_manager) {
            disconnect();
            return false;
        }
        m_pointer = zwlr_virtual_pointer_manager_v1_create_virtual_pointer(m_manager, m_seat);
        if (!m_pointer) {
            disconnect();
            return false;
        }
        wl_display_roundtrip(m_display);
        m_clock.start();
        return true;
    }

    bool scrollDownNotches(int notches, int delayPerNotchMs = 24)
    {
        if (!m_display || !m_pointer || notches <= 0) {
            return false;
        }
        for (int i = 0; i < notches; ++i) {
            const uint32_t t = static_cast<uint32_t>(m_clock.elapsed());
            zwlr_virtual_pointer_v1_axis_source(m_pointer, WL_POINTER_AXIS_SOURCE_WHEEL);
            zwlr_virtual_pointer_v1_axis_discrete(
                m_pointer,
                t,
                WL_POINTER_AXIS_VERTICAL_SCROLL,
                wl_fixed_from_double(15.0),
                1);
            zwlr_virtual_pointer_v1_frame(m_pointer);
            if (wl_display_flush(m_display) < 0) {
                return false;
            }
            if (i + 1 < notches && delayPerNotchMs > 0) {
                QThread::msleep(static_cast<unsigned long>(delayPerNotchMs));
            }
        }
        wl_display_roundtrip(m_display);
        return true;
    }

    void disconnect()
    {
        if (m_pointer) {
            zwlr_virtual_pointer_v1_destroy(m_pointer);
            m_pointer = nullptr;
        }
        if (m_manager) {
            zwlr_virtual_pointer_manager_v1_destroy(m_manager);
            m_manager = nullptr;
        }
        if (m_seat) {
            wl_seat_destroy(m_seat);
            m_seat = nullptr;
        }
        if (m_registry) {
            wl_registry_destroy(m_registry);
            m_registry = nullptr;
        }
        if (m_display) {
            wl_display_disconnect(m_display);
            m_display = nullptr;
        }
    }

private:
    static void onGlobal(void* data,
                         wl_registry* registry,
                         uint32_t name,
                         const char* interface,
                         uint32_t version)
    {
        auto* self = static_cast<WlrVirtualScroller*>(data);
        if (std::strcmp(interface, zwlr_virtual_pointer_manager_v1_interface.name) == 0) {
            const uint32_t bindVer = std::min<uint32_t>(version, 2u);
            self->m_manager = static_cast<zwlr_virtual_pointer_manager_v1*>(
                wl_registry_bind(registry, name, &zwlr_virtual_pointer_manager_v1_interface, bindVer));
        } else if (std::strcmp(interface, wl_seat_interface.name) == 0 && !self->m_seat) {
            const uint32_t bindVer = std::min<uint32_t>(version, 5u);
            self->m_seat = static_cast<wl_seat*>(
                wl_registry_bind(registry, name, &wl_seat_interface, bindVer));
        }
    }

    static void onGlobalRemove(void*, wl_registry*, uint32_t) {}

    wl_display* m_display = nullptr;
    wl_registry* m_registry = nullptr;
    wl_seat* m_seat = nullptr;
    zwlr_virtual_pointer_manager_v1* m_manager = nullptr;
    zwlr_virtual_pointer_v1* m_pointer = nullptr;
    QElapsedTimer m_clock;
};
#endif

QImage captureRegionWithGrim(const QString& grimBin, const QString& geom, QString* outErr)
{
    QProcess proc;
    proc.start(grimBin, {QStringLiteral("-g"), geom, QStringLiteral("-")});
    if (!proc.waitForStarted(3000) || !proc.waitForFinished(8000)) {
        if (outErr) {
            *outErr = QStringLiteral("grim timed out capturing geometry '%1'.").arg(geom);
        }
        return {};
    }
    if (proc.exitStatus() != QProcess::NormalExit || proc.exitCode() != 0) {
        if (outErr) {
            const QString errTxt = QString::fromUtf8(proc.readAllStandardError()).trimmed();
            *outErr = errTxt.isEmpty()
                ? QStringLiteral("grim exited with code %1.").arg(proc.exitCode())
                : QStringLiteral("grim failed: %1").arg(errTxt);
        }
        return {};
    }

    const QByteArray pngData = proc.readAllStandardOutput();
    QImage img;
    if (!img.loadFromData(pngData, "PNG") || img.isNull()) {
        if (outErr) {
            *outErr = QStringLiteral("Failed to decode PNG frame from grim.");
        }
        return {};
    }
    return img;
}

std::optional<QPoint> queryHyprCursorPos(const QString& hyprctlBin)
{
    if (hyprctlBin.isEmpty()) {
        return std::nullopt;
    }
    QProcess proc;
    proc.start(hyprctlBin, {QStringLiteral("-j"), QStringLiteral("cursorpos")});
    if (!proc.waitForFinished(1000) || proc.exitStatus() != QProcess::NormalExit || proc.exitCode() != 0) {
        return std::nullopt;
    }
    const QJsonDocument doc = QJsonDocument::fromJson(proc.readAllStandardOutput());
    if (!doc.isObject()) {
        return std::nullopt;
    }
    const QJsonObject obj = doc.object();
    if (!obj.contains(QStringLiteral("x")) || !obj.contains(QStringLiteral("y"))) {
        return std::nullopt;
    }
    return QPoint(obj.value(QStringLiteral("x")).toInt(), obj.value(QStringLiteral("y")).toInt());
}

void moveHyprCursor(const QString& hyprctlBin, const QPoint& pt)
{
    if (hyprctlBin.isEmpty()) {
        return;
    }
    QProcess proc;
    proc.start(hyprctlBin,
               {QStringLiteral("dispatch"),
                QStringLiteral("movecursor"),
                QString::number(pt.x()),
                QString::number(pt.y())});
    proc.waitForFinished(1000);
}

bool userMovedCursor(const QString& hyprctlBin, const std::optional<QPoint>& anchor, int thresholdPx)
{
    if (!anchor.has_value() || thresholdPx <= 0) {
        return false;
    }
    const auto cur = queryHyprCursorPos(hyprctlBin);
    if (!cur.has_value()) {
        return false;
    }
    const int dx = cur->x() - anchor->x();
    const int dy = cur->y() - anchor->y();
    return (dx * dx + dy * dy) >= (thresholdPx * thresholdPx);
}

bool scrollFallbackWithWtype(const QString& wtypeBin, int notches)
{
    if (wtypeBin.isEmpty()) {
        return false;
    }
    // Use Down arrows for small steps and Page_Down for larger steps.
    QStringList args;
    if (notches >= 4) {
        args << QStringLiteral("-k") << QStringLiteral("Page_Down");
    } else {
        const int downCount = std::clamp(notches * 3, 2, 12);
        for (int i = 0; i < downCount; ++i) {
            args << QStringLiteral("-k") << QStringLiteral("Down");
        }
    }
    QProcess proc;
    proc.start(wtypeBin, args);
    return proc.waitForFinished(3000) && proc.exitStatus() == QProcess::NormalExit && proc.exitCode() == 0;
}

} // namespace

bool NativeScrollCapture::parseGeometry(const QString& geomText, QRect* outRect)
{
    static const QRegularExpression re(
        QStringLiteral("^\\s*(-?\\d+)\\s*,\\s*(-?\\d+)\\s+(\\d+)\\s*[xX]\\s*(\\d+)\\s*$"));
    const QRegularExpressionMatch m = re.match(geomText);
    if (!m.hasMatch()) {
        return false;
    }
    const int x = m.captured(1).toInt();
    const int y = m.captured(2).toInt();
    const int w = m.captured(3).toInt();
    const int h = m.captured(4).toInt();
    if (w < 32 || h < 32) {
        return false;
    }
    if (outRect) {
        *outRect = QRect(x, y, w, h);
    }
    return true;
}

int NativeScrollCapture::computeAdaptiveNotches(int currentNotches,
                                                int measuredDeltaY,
                                                int scrollableBandHeightPx,
                                                bool lowConfidence)
{
    const int safeCurrent = std::clamp(currentNotches, 1, 14);
    if (lowConfidence) {
        return std::max(1, safeCurrent / 2);
    }
    if (measuredDeltaY <= 8 || scrollableBandHeightPx <= 64) {
        return safeCurrent;
    }
    const double pxPerNotch = double(measuredDeltaY) / double(safeCurrent);
    if (pxPerNotch <= 1.0) {
        return safeCurrent;
    }
    // Aim to scroll ~58% of the scrollable interior height per step (leaving ~42% overlap).
    const double targetDelta = double(scrollableBandHeightPx) * 0.58;
    const int targetNotches = static_cast<int>(std::lround(targetDelta / pxPerNotch));
    return std::clamp(targetNotches, 1, 14);
}

NativeScrollCaptureResult NativeScrollCapture::run(const NativeScrollCaptureOptions& opts)
{
    NativeScrollCaptureResult result;

    QRect logicalRect;
    if (!parseGeometry(opts.geometry, &logicalRect)) {
        result.error = QStringLiteral("Invalid capture geometry '%1' (expected 'X,Y WxH').").arg(opts.geometry);
        return result;
    }
    if (opts.outputPngPath.trimmed().isEmpty()) {
        result.error = QStringLiteral("Output PNG path is empty.");
        return result;
    }

    const QString grimBin = QStandardPaths::findExecutable(QStringLiteral("grim"));
    if (grimBin.isEmpty()) {
        result.error = QStringLiteral("Required binary 'grim' not found in PATH.");
        return result;
    }
    const QString hyprctlBin = QStandardPaths::findExecutable(QStringLiteral("hyprctl"));
    const QString wtypeBin = QStandardPaths::findExecutable(QStringLiteral("wtype"));

    const QString normalizedGeom = QStringLiteral("%1,%2 %3x%4")
                                       .arg(logicalRect.x())
                                       .arg(logicalRect.y())
                                       .arg(logicalRect.width())
                                       .arg(logicalRect.height());

    // Position the cursor inside the scrollable interior (slightly left of center to stay clear
    // of right-hand scrollbars/sidebars). grim without -c never renders the cursor in screenshots.
    const QPoint targetCursor(
        logicalRect.x() + (logicalRect.width() * 45) / 100,
        logicalRect.y() + (logicalRect.height() * 55) / 100);
    moveHyprCursor(hyprctlBin, targetCursor);

    if (opts.initialSettleMs > 0) {
        QThread::msleep(static_cast<unsigned long>(opts.initialSettleMs));
    }

    const std::optional<QPoint> cursorAnchor = queryHyprCursorPos(hyprctlBin);

#ifdef OMARCHY_HAS_WLR_VIRTUAL_POINTER
    WlrVirtualScroller virtualScroller;
    const bool hasVirtualPointer = virtualScroller.connectToCompositor();
#else
    const bool hasVirtualPointer = false;
#endif
    result.usedVirtualPointer = hasVirtualPointer;

    if (!hasVirtualPointer && wtypeBin.isEmpty()) {
        result.error = QStringLiteral(
            "Neither zwlr_virtual_pointer_manager_v1 nor 'wtype' is available to scroll the page.");
        return result;
    }

    ScrollStitcher::Options stitchOpts;
    stitchOpts.maxOutputHeightPx = std::max(1024, opts.maxOutputHeightPx);
    ScrollStitcher stitcher(stitchOpts);

    QString grabErr;
    const QImage firstFrame = captureRegionWithGrim(grimBin, normalizedGeom, &grabErr);
    if (firstFrame.isNull()) {
        result.error = grabErr;
        return result;
    }

    const ScrollStitchStepResult firstStep = stitcher.addFrame(firstFrame);
    if (!firstStep.accepted) {
        result.error = QStringLiteral("Failed to initialize scroll stitcher with initial frame.");
        return result;
    }

    bool preferWtypeFallback = !hasVirtualPointer;
    auto sendScroll = [&](int notches) -> bool {
#ifdef OMARCHY_HAS_WLR_VIRTUAL_POINTER
        if (!preferWtypeFallback && hasVirtualPointer && virtualScroller.scrollDownNotches(notches)) {
            return true;
        }
#endif
        return scrollFallbackWithWtype(wtypeBin, notches);
    };

    int notches = std::clamp(logicalRect.height() / 180, 2, 6);
    int consecutiveEndHits = 0;

    for (int step = 0; step < opts.maxSteps; ++step) {
        if (stitcher.reachedMaxHeight()) {
            break;
        }
        if (userMovedCursor(hyprctlBin, cursorAnchor, opts.abortPointerMovePx)) {
            result.stoppedByUser = true;
            break;
        }

        if (!sendScroll(notches)) {
            break;
        }

        if (opts.scrollSettleMs > 0) {
            QThread::msleep(static_cast<unsigned long>(opts.scrollSettleMs));
        }

        if (userMovedCursor(hyprctlBin, cursorAnchor, opts.abortPointerMovePx)) {
            result.stoppedByUser = true;
            break;
        }

        const QImage nextFrame = captureRegionWithGrim(grimBin, normalizedGeom, &grabErr);
        if (nextFrame.isNull()) {
            break;
        }

        const ScrollStitchStepResult sr = stitcher.addFrame(nextFrame);
        if (sr.reachedEnd) {
            ++consecutiveEndHits;
            // If virtual wheel scrolling had no effect on the very first step (e.g. a non-wheel TUI/app),
            // retry once via wtype Page_Down before concluding the page isn't scrollable.
            if (step == 0 && !preferWtypeFallback && !wtypeBin.isEmpty()) {
                preferWtypeFallback = true;
                consecutiveEndHits = 0;
                continue;
            }
            if (consecutiveEndHits >= 2) {
                break;
            }
            // Retry once with a brief settle & gentle scroll in case the page paused while lazy-loading.
            QThread::msleep(220);
            notches = std::max(2, std::min(notches, 4));
            continue;
        }

        consecutiveEndHits = 0;
        if (sr.accepted) {
            const int bandH = std::max(
                64, firstFrame.height() - stitcher.detectedStickyTop() - stitcher.detectedStickyBottom());
            notches = computeAdaptiveNotches(notches, sr.deltaY, bandH, sr.lowConfidence);
        }
    }

    const QImage stitched = stitcher.finalize();
    if (stitched.isNull()) {
        result.error = QStringLiteral("Scroll stitcher produced an empty image.");
        return result;
    }

    if (!stitched.save(opts.outputPngPath, "PNG")) {
        result.error = QStringLiteral("Failed to write stitched PNG to '%1'.").arg(opts.outputPngPath);
        return result;
    }

    result.ok = true;
    result.frameCount = stitcher.frameCount();
    result.outputSize = stitched.size();
    return result;
}
