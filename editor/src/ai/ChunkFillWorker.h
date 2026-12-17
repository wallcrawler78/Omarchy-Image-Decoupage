#pragma once

#include "ai/ProviderRegistry.h"
#include "settings/AppConfig.h"

#include <QImage>
#include <QMetaType>
#include <QObject>
#include <QRect>
#include <QSize>
#include <QString>
#include <QStringList>

#include <cstdint>
#include <memory>
#include <optional>

class QNetworkAccessManager;
class QNetworkReply;
class QProcess;
class QTemporaryDir;

struct ChunkFillRequest {
    int targetChunkId = -1; // -1 = new standalone chunk
    QRect canvasRect;
    QRect localSubRect; // non-empty when drawn over an existing chunk
    QString userPrompt; // empty = Auto-Fill Context
    QImage contextImage;
    QImage binaryMask;
    QImage baseChunkImage; // optional, non-null when targetChunkId >= 0 && !localSubRect.isEmpty()
    QStringList sampledHexPalette;
};

struct ChunkFillResult {
    int targetChunkId = -1;
    QRect canvasRect;
    QRect localSubRect;
    QImage generatedImage; // exact target WxH, composited onto existing chunk if sub-region
    QString promptUsed;
    QString providerName;
    bool usedSvgMode = false;

    bool operator==(const ChunkFillResult& other) const = default;
};

Q_DECLARE_METATYPE(ChunkFillResult)

class ChunkFillWorker : public QObject {
    Q_OBJECT
public:
    explicit ChunkFillWorker(QObject* parent = nullptr);
    ~ChunkFillWorker() override;

    void start(const ChunkFillRequest& req, const AiProviderInfo& provider, const AppConfig& cfg);
    void cancel();
    bool isRunning() const;

    static std::optional<QString> extractSvgMarkup(const QString& rawText);
    static QImage renderSvgToSize(const QString& svgMarkup, QSize exactSize);
    static QImage compositeSubRegion(const QImage& baseChunk,
                                       const QRect& localSubRect,
                                       const QImage& fillPatch);

signals:
    void finished(const ChunkFillResult& result);
    void failed(const QString& error);

private:
    void cleanupResources();
    void emitFailureAsync(const QString& message);
    void completeWithPatch(const QImage& rawPatch, bool usedSvgMode);
    void completeWithSvgText(const QString& rawText);

    QNetworkAccessManager* m_nam = nullptr;
    QNetworkReply* m_reply = nullptr;
    QProcess* m_process = nullptr;
    std::unique_ptr<QTemporaryDir> m_tempDir;
    bool m_running = false;
    bool m_cancelled = false;
    std::uint64_t m_generation = 0;
    ChunkFillRequest m_request;
    QSize m_targetSize;
    QString m_promptUsed;
    QString m_providerName;
    QString m_codexOutputPath;
    AppConfig m_activeCfg;
};
