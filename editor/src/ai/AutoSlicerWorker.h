#pragma once

#include "ai/ProviderRegistry.h"
#include "core/SliceGraph.h"
#include "settings/AppConfig.h"

#include <QImage>
#include <QMetaType>
#include <QObject>
#include <QSize>
#include <QString>
#include <QVector>

#include <cstdint>
#include <memory>
#include <optional>

class QNetworkAccessManager;
class QNetworkReply;
class QProcess;
class QTemporaryDir;

struct AutoSliceProposal {
    QVector<CutSegment> segments;
    QString summary;

    bool operator==(const AutoSliceProposal& other) const = default;
};

Q_DECLARE_METATYPE(AutoSliceProposal)

class AutoSlicerWorker : public QObject {
    Q_OBJECT
public:
    explicit AutoSlicerWorker(QObject* parent = nullptr);
    ~AutoSlicerWorker() override;

    void start(const QImage& sourceImage, const AiProviderInfo& provider, const AppConfig& cfg);
    void cancel();
    bool isRunning() const;

    /// Downscales src so max(width, height) <= maxEdge while keeping aspect ratio.
    /// Outputs downscale factors outScaleX = scaled.width() / src.width(), outScaleY = scaled.height() / src.height().
    static QImage downscaleForVision(const QImage& src, int maxEdge, double* outScaleX, double* outScaleY);

    /// Parses JSON (raw or markdown-fenced) from vision model and maps coordinates back to fullSize,
    /// clamping strictly into valid SliceGraph bounds ([1..W-1]/[1..H-1] and [0..maxLen]).
    static std::optional<AutoSliceProposal> parseCutProposalJson(const QString& rawText,
                                                                 QSize fullSize,
                                                                 double scaleX,
                                                                 double scaleY);

signals:
    void finished(const AutoSliceProposal& proposal);
    void failed(const QString& error);

private:
    void cleanupResources();
    void emitFailureAsync(const QString& message);
    void handleRawModelText(const QString& rawText);

    QNetworkAccessManager* m_nam = nullptr;
    QNetworkReply* m_reply = nullptr;
    QProcess* m_process = nullptr;
    std::unique_ptr<QTemporaryDir> m_tempDir;
    bool m_running = false;
    bool m_cancelled = false;
    std::uint64_t m_generation = 0;
    QSize m_fullSize;
    double m_scaleX = 1.0;
    double m_scaleY = 1.0;
    AppConfig m_activeCfg;
};
