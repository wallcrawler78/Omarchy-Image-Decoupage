#include "core/Exporter.h"

#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPainter>
#include <QPen>
#include <QSaveFile>
#include <QStringList>

#include <algorithm>
#include <cmath>
#include <vector>

namespace {

QJsonObject rectToJson(const QRect& r)
{
    return QJsonObject{
        {QStringLiteral("x"), r.x()},
        {QStringLiteral("y"), r.y()},
        {QStringLiteral("w"), r.width()},
        {QStringLiteral("h"), r.height()},
    };
}

QColor resolveSurfaceFallback(const ThemePalette& theme)
{
    if (theme.surface.isValid()) {
        QColor c = theme.surface;
        c.setAlpha(255);
        return c;
    }
    return QColor(0x24, 0x28, 0x3b);
}

QColor resolveAccentFallback(const ThemePalette& theme)
{
    return theme.accent.isValid() ? theme.accent : QColor(0x7a, 0xa2, 0xf7);
}

QColor resolveDangerFallback(const ThemePalette& theme)
{
    return theme.danger.isValid() ? theme.danger : QColor(0xf7, 0x76, 0x8e);
}

QString formatSignedInt(int v)
{
    return v >= 0 ? QStringLiteral("+%1").arg(v) : QString::number(v);
}

QString formatRectText(const QRect& r)
{
    return QStringLiteral("(%1, %2, %3x%4)")
        .arg(r.x())
        .arg(r.y())
        .arg(r.width())
        .arg(r.height());
}

void paintSubtleHatchedBackdrop(QImage& canvas, const ThemePalette& theme)
{
    const QColor base = resolveSurfaceFallback(theme);
    canvas.fill(base);

    QColor lineColor = theme.border;
    const auto channelDiff = [&]() {
        return std::abs(lineColor.red() - base.red())
            + std::abs(lineColor.green() - base.green())
            + std::abs(lineColor.blue() - base.blue());
    };
    if (!lineColor.isValid() || channelDiff() < 24) {
        const int delta = (base.lightness() > 128) ? -24 : 28;
        lineColor = QColor(std::clamp(base.red() + delta, 0, 255),
                           std::clamp(base.green() + delta, 0, 255),
                           std::clamp(base.blue() + delta, 0, 255),
                           255);
    } else {
        lineColor.setAlpha(255);
    }

    QPainter p(&canvas);
    p.setRenderHint(QPainter::Antialiasing, false);
    p.setPen(QPen(lineColor, 1.0));

    const int w = canvas.width();
    const int h = canvas.height();
    constexpr int step = 12;
    for (int d = -h; d < w; d += step) {
        p.drawLine(d, 0, d + h, h);
    }
}

bool chunkIncludedInExport(const Chunk& c, const ExportOptions& opts)
{
    if (c.staged) {
        return false;
    }
    return opts.includeGhosts || !c.ghosted;
}

bool isMovedOriginalChunk(const Chunk& c)
{
    return !c.isAiCreated && c.originalRect.isValid() && !c.originalRect.isEmpty()
        && c.pos != c.originalRect.topLeft();
}

void drawDashedRect(QPainter& p, const QRect& r, const QColor& color, qreal opacity)
{
    if (!r.isValid() || r.isEmpty()) {
        return;
    }
    p.save();
    p.setOpacity(std::clamp(opacity, qreal(0.05), qreal(1.0)));
    QPen pen(color, 1.5, Qt::DashLine);
    p.setPen(pen);
    p.setBrush(Qt::NoBrush);
    p.drawRect(QRectF(r).adjusted(0.5, 0.5, -0.5, -0.5));
    p.restore();
}

} // namespace

ExportOptions Exporter::optionsFromConfig(const AppConfig& cfg)
{
    ExportOptions opts;
    opts.backdrop = cfg.backdropMode;
    opts.bounds = cfg.boundsMode;
    opts.strictOriginalCrop = cfg.strictOriginalCrop;
    opts.marginPx = cfg.exportMarginPx;
    opts.includeMarkup = cfg.includeMarkupOnExport;
    opts.includeGhosts = cfg.includeGhostsOnExport;
    opts.includeDiffOutlines = cfg.includeDiffOutlinesOnExport;
    opts.diffOutlineOpacity = cfg.diffOutlineOpacity;
    return opts;
}

QColor Exporter::samplePageBackdrop(const QImage& source, const QColor& fallback)
{
    if (source.isNull() || source.width() <= 0 || source.height() <= 0) {
        return fallback;
    }

    const int w = source.width();
    const int h = source.height();
    const int strip = std::clamp(std::min(w, h) / 64, 1, 4);
    const qint64 approxBorderPixels =
        static_cast<qint64>(2) * strip * w + static_cast<qint64>(2) * strip * std::max(0, h - 2 * strip);
    const int stride = approxBorderPixels > 16384
        ? static_cast<int>(std::max<qint64>(1, approxBorderPixels / 4096))
        : 1;

    std::vector<int> reds;
    std::vector<int> greens;
    std::vector<int> blues;
    reds.reserve(4096);
    greens.reserve(4096);
    blues.reserve(4096);

    const bool fastArgb32 =
        (source.format() == QImage::Format_ARGB32 || source.format() == QImage::Format_RGB32);
    auto samplePixel = [&](int x, int y) {
        if (fastArgb32) {
            const QRgb px = source.pixel(x, y);
            const int alpha = (source.format() == QImage::Format_RGB32) ? 255 : qAlpha(px);
            if (alpha < 128) {
                return;
            }
            reds.push_back(qRed(px));
            greens.push_back(qGreen(px));
            blues.push_back(qBlue(px));
            return;
        }
        const QColor px = source.pixelColor(x, y);
        if (px.alpha() < 128) {
            return;
        }
        reds.push_back(px.red());
        greens.push_back(px.green());
        blues.push_back(px.blue());
    };

    // Top and bottom strips (full width)
    for (int y = 0; y < std::min(strip, h); ++y) {
        for (int x = 0; x < w; x += stride) {
            samplePixel(x, y);
        }
    }
    for (int y = std::max(strip, h - strip); y < h; ++y) {
        for (int x = 0; x < w; x += stride) {
            samplePixel(x, y);
        }
    }

    // Left and right strips (excluding already sampled top/bottom rows)
    const int midYStart = std::min(strip, h);
    const int midYEnd = std::max(midYStart, h - strip);
    for (int y = midYStart; y < midYEnd; y += stride) {
        for (int x = 0; x < std::min(strip, w); ++x) {
            samplePixel(x, y);
        }
        for (int x = std::max(strip, w - strip); x < w; ++x) {
            samplePixel(x, y);
        }
    }

    if (reds.empty()) {
        return fallback;
    }

    const size_t mid = reds.size() / 2;
    std::nth_element(reds.begin(), reds.begin() + mid, reds.end());
    std::nth_element(greens.begin(), greens.begin() + mid, greens.end());
    std::nth_element(blues.begin(), blues.begin() + mid, blues.end());
    return QColor(reds[mid], greens[mid], blues[mid], 255);
}

QRect Exporter::computeExportBounds(const ChunkModel& chunks,
                                    const MarkupModel& markup,
                                    QSize sourceSize,
                                    const ExportOptions& opts,
                                    bool includeUnslicedSource)
{
    const bool hasSourceFrame = sourceSize.isValid() && sourceSize.width() > 0 && sourceSize.height() > 0;
    const QRect frameRect = hasSourceFrame ? QRect(QPoint(0, 0), sourceSize) : QRect();

    if (opts.bounds == ExportBoundsMode::OriginalFrame && opts.strictOriginalCrop && hasSourceFrame) {
        return frameRect;
    }

    QRect total = (opts.bounds == ExportBoundsMode::OriginalFrame && hasSourceFrame) ? frameRect : QRect();
    auto uniteValid = [&total](const QRect& r) {
        if (r.isValid() && !r.isEmpty()) {
            total = total.isValid() && !total.isEmpty() ? total.united(r) : r;
        }
    };

    if (includeUnslicedSource && hasSourceFrame) {
        uniteValid(frameRect);
    }

    for (const Chunk& c : chunks.chunks()) {
        if (!chunkIncludedInExport(c, opts)) {
            continue;
        }
        uniteValid(c.rect());
        if (opts.includeDiffOutlines && isMovedOriginalChunk(c)) {
            uniteValid(c.originalRect);
        }
    }

    if (opts.includeDiffOutlines) {
        for (const QRect& r : chunks.deletedOriginalRects()) {
            uniteValid(r);
        }
    }

    if (opts.includeMarkup && !markup.isEmpty()) {
        const QRectF mb = markup.boundingRect();
        if (mb.isValid() && !mb.isEmpty()) {
            uniteValid(mb.toAlignedRect());
        }
    }

    if (!total.isValid() || total.isEmpty()) {
        return frameRect;
    }

    if (opts.bounds == ExportBoundsMode::AutoTrim) {
        const int margin = std::max(0, opts.marginPx);
        total.adjust(-margin, -margin, margin, margin);
    }

    return total;
}

QImage Exporter::renderAssembled(const ChunkModel& chunks,
                                 const MarkupModel& markup,
                                 const QImage& source,
                                 const ThemePalette& theme,
                                 const ExportOptions& opts,
                                 bool includeUnslicedSource)
{
    const QRect bounds =
        computeExportBounds(chunks, markup, source.size(), opts, includeUnslicedSource);
    if (!bounds.isValid() || bounds.isEmpty()) {
        return {};
    }

    QImage canvas(bounds.size(), QImage::Format_ARGB32_Premultiplied);
    const QColor surfaceFallback = resolveSurfaceFallback(theme);

    switch (opts.backdrop) {
    case ExportBackdropMode::Transparent:
        canvas.fill(Qt::transparent);
        break;
    case ExportBackdropMode::SampledPage:
        canvas.fill(samplePageBackdrop(source, surfaceFallback));
        break;
    case ExportBackdropMode::ThemeSurface:
        canvas.fill(surfaceFallback);
        break;
    case ExportBackdropMode::SubtleHatched:
        paintSubtleHatchedBackdrop(canvas, theme);
        break;
    }

    QPainter p(&canvas);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);
    p.translate(-bounds.topLeft());

    if (opts.includeDiffOutlines) {
        const QColor accent = resolveAccentFallback(theme);
        const QColor danger = resolveDangerFallback(theme);
        for (const Chunk& c : chunks.chunks()) {
            if (chunkIncludedInExport(c, opts) && isMovedOriginalChunk(c)) {
                drawDashedRect(p, c.originalRect, accent, opts.diffOutlineOpacity);
            }
        }
        for (const QRect& r : chunks.deletedOriginalRects()) {
            drawDashedRect(p, r, danger, opts.diffOutlineOpacity);
        }
    }

    auto paintChunk = [&](const Chunk& c, bool asGhost) {
        const QImage& img = c.activeImage();
        p.save();
        const qreal baseOpacity = std::clamp(c.opacity, qreal(0.0), qreal(1.0));
        p.setOpacity(asGhost ? std::clamp(baseOpacity * 0.55, qreal(0.05), qreal(1.0)) : baseOpacity);

        if (!img.isNull()) {
            if (img.size() == c.size) {
                p.drawImage(c.pos, img);
            } else {
                p.drawImage(c.rect(), img);
            }
        }

        if (asGhost) {
            QPen ghostPen(resolveAccentFallback(theme), 1.5, Qt::DashLine);
            p.setPen(ghostPen);
            p.setBrush(Qt::NoBrush);
            p.drawRect(QRectF(c.rect()).adjusted(0.5, 0.5, -0.5, -0.5));
        }
        p.restore();
    };

    if (includeUnslicedSource && !source.isNull()) {
        p.drawImage(QPoint(0, 0), source);
    }

    for (const Chunk& c : chunks.chunks()) {
        if (!c.staged && !c.ghosted) {
            paintChunk(c, false);
        }
    }

    if (opts.includeGhosts) {
        for (const Chunk& c : chunks.chunks()) {
            if (!c.staged && c.ghosted) {
                paintChunk(c, true);
            }
        }
    }

    if (opts.includeMarkup && !markup.isEmpty()) {
        markup.paint(p);
    }

    p.end();
    return canvas;
}

bool Exporter::exportAssembledPng(const QString& filePath,
                                  const ChunkModel& chunks,
                                  const MarkupModel& markup,
                                  const QImage& source,
                                  const ThemePalette& theme,
                                  const ExportOptions& opts,
                                  bool includeUnslicedSource)
{
    if (filePath.isEmpty()) {
        return false;
    }

    const QImage rendered =
        renderAssembled(chunks, markup, source, theme, opts, includeUnslicedSource);
    if (rendered.isNull()) {
        return false;
    }

    const QDir parentDir = QFileInfo(filePath).dir();
    if (!parentDir.exists() && !QDir().mkpath(parentDir.absolutePath())) {
        return false;
    }

    QSaveFile out(filePath);
    if (!out.open(QIODevice::WriteOnly)) {
        return false;
    }
    if (!rendered.save(&out, "PNG")) {
        out.cancelWriting();
        return false;
    }
    return out.commit();
}

bool Exporter::exportIndividualSlices(const QString& folderDir,
                                      const ChunkModel& chunks,
                                      bool writeManifest)
{
    if (folderDir.isEmpty()) {
        return false;
    }

    QDir dir(folderDir);
    if (!dir.exists() && !QDir().mkpath(dir.absolutePath())) {
        return false;
    }

    const QVector<Chunk>& allChunks = chunks.chunks();
    const int padWidth = std::max(2, static_cast<int>(QString::number(allChunks.size()).size()));

    QJsonArray slicesArray;
    for (int i = 0; i < allChunks.size(); ++i) {
        const Chunk& c = allChunks[i];
        const QString fileName =
            QStringLiteral("slice_%1.png").arg(i + 1, padWidth, 10, QLatin1Char('0'));
        const QString outPath = dir.filePath(fileName);

        QImage img = c.activeImage();
        if (img.isNull()) {
            img = QImage(c.size, QImage::Format_ARGB32_Premultiplied);
            img.fill(Qt::transparent);
        } else if (img.size() != c.size) {
            img = img.scaled(c.size, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
        }

        QSaveFile out(outPath);
        if (!out.open(QIODevice::WriteOnly)) {
            return false;
        }
        if (!img.save(&out, "PNG")) {
            out.cancelWriting();
            return false;
        }
        if (!out.commit()) {
            return false;
        }

        if (writeManifest) {
            QString aiPrompt;
            QString provider;
            if (c.activeVariant >= 0 && c.activeVariant < c.variants.size()) {
                const ChunkVariant& v = c.variants[c.activeVariant];
                aiPrompt = v.prompt;
                provider = v.provider;
            }

            QJsonObject entry;
            entry.insert(QStringLiteral("id"), c.id);
            entry.insert(QStringLiteral("file"), fileName);
            entry.insert(QStringLiteral("originalRect"), rectToJson(c.originalRect));
            entry.insert(QStringLiteral("pos"), QJsonObject{
                                                    {QStringLiteral("x"), c.pos.x()},
                                                    {QStringLiteral("y"), c.pos.y()},
                                                });
            entry.insert(QStringLiteral("size"), QJsonObject{
                                                     {QStringLiteral("w"), c.size.width()},
                                                     {QStringLiteral("h"), c.size.height()},
                                                 });
            entry.insert(QStringLiteral("opacity"), c.opacity);
            entry.insert(QStringLiteral("pinned"), c.pinned);
            entry.insert(QStringLiteral("ghosted"), c.ghosted);
            entry.insert(QStringLiteral("staged"), c.staged);
            entry.insert(QStringLiteral("groupId"), c.groupId);
            entry.insert(QStringLiteral("isAiCreated"), c.isAiCreated);
            entry.insert(QStringLiteral("activeVariant"), c.activeVariant);
            entry.insert(QStringLiteral("aiPrompt"), aiPrompt);
            entry.insert(QStringLiteral("provider"), provider);
            slicesArray.append(entry);
        }
    }

    if (writeManifest) {
        QJsonArray deletedArr;
        for (const QRect& r : chunks.deletedOriginalRects()) {
            deletedArr.append(rectToJson(r));
        }

        QJsonObject root;
        root.insert(QStringLiteral("version"), 1);
        root.insert(QStringLiteral("sliceCount"), allChunks.size());
        root.insert(QStringLiteral("slices"), slicesArray);
        root.insert(QStringLiteral("deletedOriginalRects"), deletedArr);

        QSaveFile manifest(dir.filePath(QStringLiteral("manifest.json")));
        if (!manifest.open(QIODevice::WriteOnly)) {
            return false;
        }
        manifest.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
        if (!manifest.commit()) {
            return false;
        }
    }

    return true;
}

bool Exporter::exportSingleUnslicedFrame(const QString& folderDir,
                                         const QImage& source,
                                         bool writeManifest)
{
    if (folderDir.isEmpty() || source.isNull()) {
        return false;
    }

    QDir dir(folderDir);
    if (!dir.exists() && !QDir().mkpath(dir.absolutePath())) {
        return false;
    }

    const QString fileName = QStringLiteral("slice_01.png");
    const QString outPath = dir.filePath(fileName);
    QSaveFile out(outPath);
    if (!out.open(QIODevice::WriteOnly)) {
        return false;
    }
    if (!source.save(&out, "PNG")) {
        out.cancelWriting();
        return false;
    }
    if (!out.commit()) {
        return false;
    }

    if (writeManifest) {
        const QRect fullRect(QPoint(0, 0), source.size());
        QJsonObject entry;
        entry.insert(QStringLiteral("id"), 1);
        entry.insert(QStringLiteral("file"), fileName);
        entry.insert(QStringLiteral("originalRect"), rectToJson(fullRect));
        entry.insert(QStringLiteral("pos"),
                     QJsonObject{{QStringLiteral("x"), 0}, {QStringLiteral("y"), 0}});
        entry.insert(QStringLiteral("size"),
                     QJsonObject{{QStringLiteral("w"), source.width()},
                                 {QStringLiteral("h"), source.height()}});
        entry.insert(QStringLiteral("opacity"), 1.0);
        entry.insert(QStringLiteral("pinned"), false);
        entry.insert(QStringLiteral("ghosted"), false);
        entry.insert(QStringLiteral("staged"), false);
        entry.insert(QStringLiteral("groupId"), 0);
        entry.insert(QStringLiteral("isAiCreated"), false);
        entry.insert(QStringLiteral("activeVariant"), 0);
        entry.insert(QStringLiteral("aiPrompt"), QString());
        entry.insert(QStringLiteral("provider"), QString());

        QJsonObject root;
        root.insert(QStringLiteral("version"), 1);
        root.insert(QStringLiteral("sliceCount"), 1);
        root.insert(QStringLiteral("slices"), QJsonArray{entry});
        root.insert(QStringLiteral("deletedOriginalRects"), QJsonArray{});

        QSaveFile manifest(dir.filePath(QStringLiteral("manifest.json")));
        if (!manifest.open(QIODevice::WriteOnly)) {
            return false;
        }
        manifest.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
        if (!manifest.commit()) {
            return false;
        }
    }

    return true;
}

QString Exporter::generateLayoutSummary(const ChunkModel& chunks, const MarkupModel& markup)
{
    QStringList lines;
    lines << QStringLiteral("## Layout Changes Summary");

    QStringList movedLines;
    QStringList stagedLines;
    QStringList aiLines;

    for (const Chunk& c : chunks.chunks()) {
        if (c.staged) {
            stagedLines << QStringLiteral("- Staged off-canvas: Chunk #%1 (original %2)")
                               .arg(c.id)
                               .arg(formatRectText(c.originalRect));
        } else if (isMovedOriginalChunk(c)) {
            const QPoint delta = c.pos - c.originalRect.topLeft();
            QStringList flags;
            if (c.pinned) {
                flags << QStringLiteral("pinned");
            }
            if (c.ghosted) {
                flags << QStringLiteral("ghosted");
            }
            if (c.opacity < 0.99) {
                flags << QStringLiteral("opacity %1%").arg(qRound(c.opacity * 100.0));
            }
            const QString flagSuffix =
                flags.isEmpty() ? QString() : QStringLiteral(" [%1]").arg(flags.join(QStringLiteral(", ")));
            movedLines << QStringLiteral("- Chunk #%1: moved delta (%2, %3) from %4 -> %5%6")
                              .arg(c.id)
                              .arg(formatSignedInt(delta.x()),
                                   formatSignedInt(delta.y()),
                                   formatRectText(c.originalRect),
                                   formatRectText(c.rect()),
                                   flagSuffix);
        }

        QString prompt;
        QString provider;
        if (c.activeVariant >= 0 && c.activeVariant < c.variants.size()) {
            prompt = c.variants[c.activeVariant].prompt;
            provider = c.variants[c.activeVariant].provider;
        }
        if (c.isAiCreated || !prompt.isEmpty() || !provider.isEmpty() || c.activeVariant > 0) {
            const QString kindLabel =
                c.isAiCreated ? QStringLiteral("AI chunk") : QStringLiteral("AI variant");
            const QString promptLabel = prompt.isEmpty()
                ? QStringLiteral("Auto-Fill Context")
                : QStringLiteral("\"%1\"").arg(prompt);
            const QString providerSuffix =
                provider.isEmpty() ? QString() : QStringLiteral(" via %1").arg(provider);
            aiLines << QStringLiteral("- %1 #%2 at %3: %4%5")
                           .arg(kindLabel)
                           .arg(c.id)
                           .arg(formatRectText(c.rect()), promptLabel, providerSuffix);
        }
    }

    QStringList deletedLines;
    for (const QRect& r : chunks.deletedOriginalRects()) {
        deletedLines << QStringLiteral("- Deleted region: %1").arg(formatRectText(r));
    }

    QVector<MarkupItem> badges;
    QStringList noteLines;
    int shapeCount = 0;
    for (const MarkupItem& item : markup.items()) {
        if (item.kind == MarkupKind::CalloutBadge) {
            badges.push_back(item);
        } else if (item.kind == MarkupKind::Text && !item.text.trimmed().isEmpty()) {
            const QRectF b = markup.itemBoundingRect(item);
            noteLines << QStringLiteral("- Note at (%1, %2): \"%3\"")
                             .arg(qRound(b.x()))
                             .arg(qRound(b.y()))
                             .arg(item.text.trimmed());
        } else {
            ++shapeCount;
        }
    }
    std::sort(badges.begin(), badges.end(), [](const MarkupItem& a, const MarkupItem& b) {
        return a.badgeNumber < b.badgeNumber;
    });

    QStringList calloutLines;
    for (const MarkupItem& b : badges) {
        const QPointF pt = !b.points.isEmpty() ? b.points.first() : b.rect.center();
        const QString textSuffix = b.text.trimmed().isEmpty()
            ? QString()
            : QStringLiteral(": \"%1\"").arg(b.text.trimmed());
        calloutLines << QStringLiteral("- Callout #%1 at (%2, %3)%4")
                            .arg(std::max(1, b.badgeNumber))
                            .arg(qRound(pt.x()))
                            .arg(qRound(pt.y()))
                            .arg(textSuffix);
    }

    auto appendSection = [&lines](const QString& heading, const QStringList& sectionLines) {
        if (sectionLines.isEmpty()) {
            return;
        }
        lines << QString() << heading;
        lines << sectionLines;
    };

    appendSection(QStringLiteral("### Moved Chunks"), movedLines);
    appendSection(QStringLiteral("### Deleted Regions"), deletedLines);
    appendSection(QStringLiteral("### Staged Chunks"), stagedLines);
    appendSection(QStringLiteral("### AI-Generated Fills & Variants"), aiLines);

    QStringList markupLines;
    markupLines << calloutLines << noteLines;
    if (shapeCount > 0) {
        markupLines << QStringLiteral("- Graphic annotations: %1 stroke/shape items").arg(shapeCount);
    }
    appendSection(QStringLiteral("### Markup & Callouts"), markupLines);

    if (movedLines.isEmpty() && deletedLines.isEmpty() && stagedLines.isEmpty()
        && aiLines.isEmpty() && markupLines.isEmpty()) {
        lines << QString() << QStringLiteral("- No layout modifications or annotations.");
    }

    return lines.join(QLatin1Char('\n'));
}
