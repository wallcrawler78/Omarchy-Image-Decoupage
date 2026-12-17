#pragma once

#include "core/ChunkModel.h"
#include "core/MarkupModel.h"
#include "settings/AppConfig.h"
#include "theme/OmarchyTheme.h"

#include <QColor>
#include <QImage>
#include <QRect>
#include <QSize>
#include <QString>

struct ExportOptions {
    ExportBackdropMode backdrop = ExportBackdropMode::SampledPage;
    ExportBoundsMode bounds = ExportBoundsMode::AutoTrim;
    bool strictOriginalCrop = false;
    int marginPx = 16;
    bool includeMarkup = true;
    bool includeGhosts = false;
    bool includeDiffOutlines = false;
    qreal diffOutlineOpacity = 0.45;

    bool operator==(const ExportOptions& other) const = default;
};

class Exporter {
public:
    static ExportOptions optionsFromConfig(const AppConfig& cfg);

    static QColor samplePageBackdrop(const QImage& source, const QColor& fallback);

    static QRect computeExportBounds(const ChunkModel& chunks,
                                     const MarkupModel& markup,
                                     QSize sourceSize,
                                     const ExportOptions& opts,
                                     bool includeUnslicedSource = false);

    static QImage renderAssembled(const ChunkModel& chunks,
                                  const MarkupModel& markup,
                                  const QImage& source,
                                  const ThemePalette& theme,
                                  const ExportOptions& opts,
                                  bool includeUnslicedSource = false);

    static bool exportAssembledPng(const QString& filePath,
                                   const ChunkModel& chunks,
                                   const MarkupModel& markup,
                                   const QImage& source,
                                   const ThemePalette& theme,
                                   const ExportOptions& opts,
                                   bool includeUnslicedSource = false);

    static bool exportIndividualSlices(const QString& folderDir,
                                       const ChunkModel& chunks,
                                       bool writeManifest = true);

    static bool exportSingleUnslicedFrame(const QString& folderDir,
                                          const QImage& source,
                                          bool writeManifest = true);

    static QString generateLayoutSummary(const ChunkModel& chunks, const MarkupModel& markup);
};
