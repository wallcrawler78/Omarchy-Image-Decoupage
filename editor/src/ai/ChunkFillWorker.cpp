#include "ai/ChunkFillWorker.h"

#include "ai/AiHelpers.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHttpMultiPart>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPainter>
#include <QProcess>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QSvgRenderer>
#include <QTemporaryDir>
#include <QTimer>
#include <QUrl>

#include <algorithm>
#include <cstring>

namespace {

QImage normalizeRasterToTargetSize(const QImage& patch, QSize targetSize)
{
    if (patch.isNull() || !targetSize.isValid() || targetSize.width() <= 0
        || targetSize.height() <= 0) {
        return {};
    }
    if (patch.size() == targetSize) {
        return patch;
    }

    const double srcAspect = static_cast<double>(patch.width()) / static_cast<double>(patch.height());
    const double dstAspect =
        static_cast<double>(targetSize.width()) / static_cast<double>(targetSize.height());
    const double ratio = std::max(srcAspect / dstAspect, dstAspect / srcAspect);

    if (ratio <= 1.8) {
        const QImage expanded =
            patch.scaled(targetSize, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
        const int cropX = qMax(0, (expanded.width() - targetSize.width()) / 2);
        const int cropY = qMax(0, (expanded.height() - targetSize.height()) / 2);
        const QImage cropped =
            expanded.copy(cropX, cropY, targetSize.width(), targetSize.height());
        if (cropped.size() == targetSize) {
            return cropped;
        }
    }

    return patch.scaled(targetSize, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
}

QString openAiImageSizeString(QSize targetSize)
{
    const double aspect =
        static_cast<double>(targetSize.width()) / static_cast<double>(qMax(1, targetSize.height()));
    if (aspect > 1.25) {
        return QStringLiteral("1536x1024");
    }
    if (aspect < 0.8) {
        return QStringLiteral("1024x1536");
    }
    return QStringLiteral("1024x1024");
}

QString buildPaletteNote(const QStringList& palette)
{
    if (palette.isEmpty()) {
        return {};
    }
    return QStringLiteral(" Match this color palette: %1.").arg(palette.join(QStringLiteral(", ")));
}

QString buildRasterPrompt(const ChunkFillRequest& req,
                          QSize targetSize,
                          const QString& promptUsed,
                          bool isAgyTempJob)
{
    const bool isSubRegion = (req.targetChunkId >= 0 && !req.localSubRect.isEmpty());
    QString base = req.userPrompt.trimmed().isEmpty()
        ? QStringLiteral(
              "Auto-Fill Context: seamlessly synthesize the UI element/backdrop for the masked "
              "region so it matches the surrounding UI context, typography, lighting, and styling.")
        : QStringLiteral("Generate the requested UI element/edit: %1.").arg(promptUsed);

    if (isSubRegion) {
        base += QStringLiteral(
            " This replaces a %1x%2 sub-region inside an existing UI chunk; match its edges and "
            "surface seamlessly.")
                    .arg(targetSize.width())
                    .arg(targetSize.height());
    } else {
        base += QStringLiteral(" Target dimensions: %1x%2 pixels.")
                    .arg(targetSize.width())
                    .arg(targetSize.height());
    }

    base += buildPaletteNote(req.sampledHexPalette);

    if (isAgyTempJob) {
        base += QStringLiteral(
            " Inspect ./context.png (and ./mask.png if present) in the current directory, use your "
            "Nano Banana image generation tool to create the exact replacement asset, and save the "
            "resulting PNG file strictly to ./output.png in the current working directory.");
    }
    return base;
}

QString buildSvgPrompt(const ChunkFillRequest& req,
                       QSize targetSize,
                       const QString& promptUsed,
                       bool hasContextFile = false,
                       bool hasMaskFile = false)
{
    const bool isSubRegion = (req.targetChunkId >= 0 && !req.localSubRect.isEmpty());
    const QString intention = req.userPrompt.trimmed().isEmpty()
        ? QStringLiteral("Auto-Fill Context: synthesize a clean matching UI surface/element.")
        : promptUsed;

    QString p = QStringLiteral(
        "Produce ONLY valid standalone SVG markup (<svg xmlns=\"http://www.w3.org/2000/svg\" "
        "viewBox=\"0 0 %1 %2\" width=\"%1\" height=\"%2\">...</svg>) with no commentary or prose.\n"
        "Goal: %3\n"
        "Fill the full %1x%2 canvas cleanly (use a full-size background rect matching the backdrop "
        "if replacing a region).")
                    .arg(targetSize.width())
                    .arg(targetSize.height())
                    .arg(intention);

    if (isSubRegion) {
        p += QStringLiteral(
                 "\nNote: this SVG will replace a %1x%2 sub-region of an existing UI chunk.")
                 .arg(targetSize.width())
                 .arg(targetSize.height());
    }
    if (hasContextFile) {
        if (hasMaskFile) {
            p += QStringLiteral(
                "\nInspect ./context.png and ./mask.png (white marks the target region) in the "
                "current directory to match surrounding UI style, colors, and alignment.");
        } else {
            p += QStringLiteral(
                "\nInspect ./context.png in the current directory to match surrounding UI style, "
                "colors, and alignment.");
        }
    }
    p += buildPaletteNote(req.sampledHexPalette);
    return p;
}

} // namespace

ChunkFillWorker::ChunkFillWorker(QObject* parent)
    : QObject(parent)
    , m_nam(new QNetworkAccessManager(this))
{
    qRegisterMetaType<ChunkFillResult>("ChunkFillResult");
}

ChunkFillWorker::~ChunkFillWorker()
{
    cancel();
}

bool ChunkFillWorker::isRunning() const
{
    return m_running;
}

void ChunkFillWorker::cleanupResources()
{
    ai_detail::stopProcessSafely(this, m_process);
    if (m_reply) {
        QNetworkReply* r = m_reply;
        m_reply = nullptr;
        r->disconnect(this);
        r->abort();
        r->deleteLater();
    }
    m_tempDir.reset();
    m_running = false;
}

void ChunkFillWorker::cancel()
{
    ++m_generation;
    m_cancelled = true;
    cleanupResources();
}

void ChunkFillWorker::emitFailureAsync(const QString& message)
{
    const std::uint64_t gen = m_generation;
    cleanupResources();
    const QString sanitized = ai_detail::sanitizeErrorMessage(message, m_activeCfg);
    QTimer::singleShot(0, this, [this, gen, sanitized]() {
        if (!m_cancelled && gen == m_generation) {
            emit failed(sanitized);
        }
    });
}

std::optional<QString> ChunkFillWorker::extractSvgMarkup(const QString& rawText)
{
    static const QRegularExpression openSvgRe(
        QStringLiteral("<svg(?=\\s|>)"),
        QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression closeSvgRe(
        QStringLiteral("</svg\\s*>"),
        QRegularExpression::CaseInsensitiveOption);

    QRegularExpressionMatchIterator openIt = openSvgRe.globalMatch(rawText);
    while (openIt.hasNext()) {
        const int startIdx = openIt.next().capturedStart();
        QRegularExpressionMatchIterator closeIt = closeSvgRe.globalMatch(rawText, startIdx);
        while (closeIt.hasNext()) {
            const int endIdx = closeIt.next().capturedEnd();
            const QString candidate = rawText.mid(startIdx, endIdx - startIdx).trimmed();
            QSvgRenderer renderer(candidate.toUtf8());
            if (renderer.isValid()) {
                return candidate;
            }
        }
    }
    return std::nullopt;
}

QImage ChunkFillWorker::renderSvgToSize(const QString& svgMarkup, QSize exactSize)
{
    if (!exactSize.isValid() || exactSize.width() <= 0 || exactSize.height() <= 0) {
        return {};
    }
    const QString trimmed = svgMarkup.trimmed();
    if (trimmed.isEmpty()) {
        return {};
    }

    QSvgRenderer renderer(trimmed.toUtf8());
    if (!renderer.isValid()) {
        return {};
    }

    QImage img(exactSize, QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::transparent);

    QPainter painter(&img);
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
    renderer.render(&painter, QRectF(0.0, 0.0, exactSize.width(), exactSize.height()));
    painter.end();
    return img;
}

QImage ChunkFillWorker::compositeSubRegion(const QImage& baseChunk,
                                             const QRect& localSubRect,
                                             const QImage& fillPatch)
{
    if (baseChunk.isNull() || fillPatch.isNull() || localSubRect.isEmpty()) {
        return baseChunk;
    }

    const QRect targetRect = localSubRect.intersected(baseChunk.rect());
    if (targetRect.isEmpty()) {
        return baseChunk;
    }

    QImage sizedPatch = fillPatch;
    if (sizedPatch.size() != localSubRect.size()) {
        sizedPatch = normalizeRasterToTargetSize(fillPatch, localSubRect.size());
    }
    if (sizedPatch.isNull()) {
        return baseChunk;
    }

    if (targetRect != localSubRect) {
        sizedPatch = sizedPatch.copy(targetRect.translated(-localSubRect.topLeft()));
    }

    QImage result = baseChunk.copy();
    if (result.depth() != 32) {
        result = result.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    }
    const QImage convertedPatch = sizedPatch.convertToFormat(result.format());

    const int bytesPerRow = targetRect.width() * 4;
    const int xByteOffset = targetRect.x() * 4;
    for (int row = 0; row < targetRect.height(); ++row) {
        uchar* dst = result.scanLine(targetRect.y() + row) + xByteOffset;
        const uchar* src = convertedPatch.constScanLine(row);
        std::memcpy(dst, src, static_cast<size_t>(bytesPerRow));
    }

    return result;
}

void ChunkFillWorker::completeWithPatch(const QImage& rawPatch, bool usedSvgMode)
{
    if (m_cancelled) {
        cleanupResources();
        return;
    }

    const QImage exactPatch = normalizeRasterToTargetSize(rawPatch, m_targetSize);
    cleanupResources();

    if (exactPatch.isNull() || exactPatch.size() != m_targetSize) {
        emit failed(QStringLiteral("AI provider produced an empty or invalid image patch."));
        return;
    }

    ChunkFillResult result;
    result.targetChunkId = m_request.targetChunkId;
    result.canvasRect = m_request.canvasRect;
    result.localSubRect = m_request.localSubRect;
    result.promptUsed = m_promptUsed;
    result.providerName = m_providerName;
    result.usedSvgMode = usedSvgMode;

    if (m_request.targetChunkId >= 0 && !m_request.localSubRect.isEmpty()
        && !m_request.baseChunkImage.isNull()) {
        result.generatedImage =
            compositeSubRegion(m_request.baseChunkImage, m_request.localSubRect, exactPatch);
    } else {
        result.generatedImage = exactPatch;
    }

    emit finished(result);
}

void ChunkFillWorker::completeWithSvgText(const QString& rawText)
{
    if (m_cancelled) {
        cleanupResources();
        return;
    }

    const std::optional<QString> svgOpt = extractSvgMarkup(rawText);
    if (!svgOpt.has_value()) {
        cleanupResources();
        emit failed(QStringLiteral("AI provider did not return valid SVG markup."));
        return;
    }

    const QImage rendered = renderSvgToSize(*svgOpt, m_targetSize);
    if (rendered.isNull()) {
        cleanupResources();
        emit failed(QStringLiteral("Failed to render SVG output to target dimensions."));
        return;
    }

    completeWithPatch(rendered, true);
}

void ChunkFillWorker::start(const ChunkFillRequest& req,
                            const AiProviderInfo& provider,
                            const AppConfig& cfg)
{
    cancel();
    const std::uint64_t gen = m_generation;
    m_cancelled = false;
    m_activeCfg = cfg;
    m_request = req;
    m_codexOutputPath.clear();
    m_running = true;

    m_targetSize = (req.targetChunkId >= 0 && !req.localSubRect.isEmpty())
        ? req.localSubRect.size()
        : req.canvasRect.size();

    if (!m_targetSize.isValid() || m_targetSize.width() <= 0 || m_targetSize.height() <= 0) {
        emitFailureAsync(QStringLiteral("Invalid target dimensions for chunk fill."));
        return;
    }

    m_providerName = provider.displayName.isEmpty() ? provider.id : provider.displayName;
    m_promptUsed = req.userPrompt.trimmed().isEmpty()
        ? QStringLiteral("Auto-Fill Context")
        : req.userPrompt.trimmed();

    if (!provider.available || (!provider.supportsRasterFill && !provider.supportsSvgFill)) {
        emitFailureAsync(
            QStringLiteral("Selected provider '%1' is unavailable for chunk fill.")
                .arg(m_providerName));
        return;
    }

    const QString kind = provider.kind.trimmed().toLower();
    const bool useRaster = provider.supportsRasterFill;

    if (useRaster && kind == QLatin1String("agy")) {
        const QString agyExe = QStandardPaths::findExecutable(QStringLiteral("agy"));
        if (agyExe.isEmpty()) {
            emitFailureAsync(QStringLiteral("CLI executable 'agy' not found on PATH."));
            return;
        }

        m_tempDir = std::make_unique<QTemporaryDir>(
            QStringLiteral("/tmp/omarchy-decoupage-job-XXXXXX"));
        if (!m_tempDir->isValid()) {
            emitFailureAsync(QStringLiteral("Failed to create isolated temporary job directory."));
            return;
        }

        if (!req.contextImage.isNull()) {
            if (!ai_detail::writePngFile(m_tempDir->filePath(QStringLiteral("context.png")),
                                         req.contextImage, false)) {
                emitFailureAsync(QStringLiteral("Failed to stage context.png in temp job dir."));
                return;
            }
        }
        if (!req.binaryMask.isNull()) {
            if (!ai_detail::writePngFile(m_tempDir->filePath(QStringLiteral("mask.png")),
                                         req.binaryMask, false)) {
                emitFailureAsync(QStringLiteral("Failed to stage mask.png in temp job dir."));
                return;
            }
        }

        const QString prompt = buildRasterPrompt(req, m_targetSize, m_promptUsed, true);

        m_process = new QProcess(this);
        m_process->setWorkingDirectory(m_tempDir->path());
        connect(m_process, &QProcess::finished, this,
                [this, gen](int exitCode, QProcess::ExitStatus exitStatus) {
                    if (m_cancelled || gen != m_generation) {
                        return;
                    }
                    QProcess* proc = m_process;
                    const QString stderrText =
                        proc ? QString::fromUtf8(proc->readAllStandardError()).trimmed() : QString();

                    if (exitStatus != QProcess::NormalExit || exitCode != 0) {
                        cleanupResources();
                        const QString errMsg = stderrText.isEmpty()
                            ? QStringLiteral("agy exited with code %1.").arg(exitCode)
                            : stderrText;
                        emit failed(ai_detail::sanitizeErrorMessage(errMsg, m_activeCfg));
                        return;
                    }

                    QImage outputImg;
                    if (m_tempDir) {
                        for (const char* candidate : {"output.png", "output.webp", "output.jpg"}) {
                            const QString p = m_tempDir->filePath(QLatin1String(candidate));
                            if (QFileInfo::exists(p)) {
                                outputImg = QImage(p);
                                if (!outputImg.isNull()) {
                                    break;
                                }
                            }
                        }
                    }

                    if (outputImg.isNull()) {
                        cleanupResources();
                        emit failed(QStringLiteral("agy did not produce a valid ./output.png image."));
                        return;
                    }

                    completeWithPatch(outputImg, false);
                });
        connect(m_process, &QProcess::errorOccurred, this, [this, gen](QProcess::ProcessError err) {
            if (err == QProcess::FailedToStart && !m_cancelled && gen == m_generation) {
                emitFailureAsync(QStringLiteral("Failed to launch agy CLI."));
            }
        });
        m_process->start(agyExe,
                         {QStringLiteral("-p"),
                          QStringLiteral("--mode"),
                          QStringLiteral("auto"),
                          QStringLiteral("--output-format"),
                          QStringLiteral("text"),
                          prompt});
        return;
    }

    if (useRaster && kind == QLatin1String("gemini")) {
        const QString apiKey = cfg.effectiveGeminiKey();
        if (apiKey.isEmpty()) {
            emitFailureAsync(QStringLiteral("Gemini API key is not configured."));
            return;
        }

        const QString model = cfg.geminiImageModel.trimmed().isEmpty()
            ? QStringLiteral("gemini-nano-banana-3")
            : cfg.geminiImageModel.trimmed();
        const QUrl url(ai_detail::buildGeminiUrl(provider.endpointUrl, model));

        QJsonArray parts;
        parts.append(QJsonObject{
            {QStringLiteral("text"), buildRasterPrompt(req, m_targetSize, m_promptUsed, false)},
        });

        auto appendImagePart = [&](const QImage& img) {
            const QByteArray bytes = ai_detail::encodeImageToPngBytes(img);
            if (!bytes.isEmpty()) {
                QJsonObject inlineObj;
                inlineObj.insert(QStringLiteral("mimeType"), QStringLiteral("image/png"));
                inlineObj.insert(QStringLiteral("data"), QString::fromLatin1(bytes.toBase64()));
                parts.append(QJsonObject{{QStringLiteral("inlineData"), inlineObj}});
            }
        };
        appendImagePart(req.contextImage);
        appendImagePart(req.binaryMask);

        QJsonObject genConfig;
        genConfig.insert(QStringLiteral("responseModalities"), QJsonArray{QStringLiteral("IMAGE")});

        QJsonObject payload;
        payload.insert(QStringLiteral("contents"),
                       QJsonArray{QJsonObject{{QStringLiteral("parts"), parts}}});
        payload.insert(QStringLiteral("generationConfig"), genConfig);

        QNetworkRequest netReq(url);
        netReq.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
        netReq.setRawHeader("x-goog-api-key", apiKey.toUtf8());
        netReq.setTransferTimeout(60000);

        m_reply = m_nam->post(netReq, QJsonDocument(payload).toJson(QJsonDocument::Compact));
        connect(m_reply, &QNetworkReply::finished, this, [this, gen]() {
            if (m_cancelled || gen != m_generation) {
                return;
            }
            QNetworkReply* reply = m_reply;
            m_reply = nullptr;
            if (!reply) {
                cleanupResources();
                return;
            }
            const QByteArray body = reply->readAll();
            const int status =
                reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            const bool ok =
                (reply->error() == QNetworkReply::NoError) && (status >= 200 && status < 300);
            if (!ok) {
                const QString msg = ai_detail::formatHttpFailure(reply, body, m_activeCfg);
                reply->deleteLater();
                cleanupResources();
                emit failed(msg);
                return;
            }
            reply->deleteLater();

            const QJsonDocument doc = QJsonDocument::fromJson(body);
            const QImage img = ai_detail::extractGeminiResponseImage(doc.object());
            completeWithPatch(img, false);
        });
        return;
    }

    if (useRaster && (kind == QLatin1String("openai") || kind == QLatin1String("omarchy-model"))) {
        QString apiKey;
        QString defaultBase = QStringLiteral("https://api.openai.com/v1");
        QString model = cfg.openaiImageModel.trimmed().isEmpty()
            ? QStringLiteral("gpt-image-1")
            : cfg.openaiImageModel.trimmed();

        if (kind == QLatin1String("openai")) {
            apiKey = cfg.effectiveOpenAiKey();
            if (apiKey.isEmpty()) {
                emitFailureAsync(QStringLiteral("OpenAI API key is not configured."));
                return;
            }
        } else {
            defaultBase = provider.endpointUrl;
            model = provider.modelName;
            if (defaultBase.trimmed().isEmpty()) {
                emitFailureAsync(QStringLiteral("Local Omarchy image model has no endpoint URL."));
                return;
            }
        }

        const QString prompt = buildRasterPrompt(req, m_targetSize, m_promptUsed, false);
        const QByteArray contextPng = ai_detail::encodeImageToPngBytes(req.contextImage);

        if (!contextPng.isEmpty()) {
            const QString urlStr = ai_detail::buildOpenAiCompatibleUrl(
                provider.endpointUrl, defaultBase, QStringLiteral("/v1/images/edits"));
            auto* multiPart = new QHttpMultiPart(QHttpMultiPart::FormDataType);

            auto addTextField = [&](const QString& name, const QString& val) {
                QHttpPart part;
                part.setHeader(QNetworkRequest::ContentDispositionHeader,
                               QStringLiteral("form-data; name=\"%1\"").arg(name));
                part.setBody(val.toUtf8());
                multiPart->append(part);
            };
            addTextField(QStringLiteral("model"), model);
            addTextField(QStringLiteral("prompt"), prompt);
            addTextField(QStringLiteral("size"), openAiImageSizeString(m_targetSize));

            QHttpPart imgPart;
            imgPart.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("image/png"));
            imgPart.setHeader(QNetworkRequest::ContentDispositionHeader,
                              QStringLiteral("form-data; name=\"image\"; filename=\"context.png\""));
            imgPart.setBody(contextPng);
            multiPart->append(imgPart);

            const QByteArray maskPng = ai_detail::encodeImageToPngBytes(req.binaryMask);
            if (!maskPng.isEmpty()) {
                QHttpPart maskPart;
                maskPart.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("image/png"));
                maskPart.setHeader(QNetworkRequest::ContentDispositionHeader,
                                   QStringLiteral("form-data; name=\"mask\"; filename=\"mask.png\""));
                maskPart.setBody(maskPng);
                multiPart->append(maskPart);
            }

            QNetworkRequest netReq{QUrl(urlStr)};
            if (!apiKey.isEmpty()) {
                netReq.setRawHeader("Authorization", QByteArray("Bearer ") + apiKey.toUtf8());
            }
            netReq.setTransferTimeout(60000);

            m_reply = m_nam->post(netReq, multiPart);
            multiPart->setParent(m_reply);
        } else {
            const QString urlStr = ai_detail::buildOpenAiCompatibleUrl(
                provider.endpointUrl, defaultBase, QStringLiteral("/v1/images/generations"));
            QJsonObject payload;
            payload.insert(QStringLiteral("model"), model);
            payload.insert(QStringLiteral("prompt"), prompt);
            payload.insert(QStringLiteral("size"), openAiImageSizeString(m_targetSize));

            QNetworkRequest netReq{QUrl(urlStr)};
            netReq.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
            if (!apiKey.isEmpty()) {
                netReq.setRawHeader("Authorization", QByteArray("Bearer ") + apiKey.toUtf8());
            }
            netReq.setTransferTimeout(60000);

            m_reply = m_nam->post(netReq, QJsonDocument(payload).toJson(QJsonDocument::Compact));
        }

        connect(m_reply, &QNetworkReply::finished, this, [this, gen]() {
            if (m_cancelled || gen != m_generation) {
                return;
            }
            QNetworkReply* reply = m_reply;
            m_reply = nullptr;
            if (!reply) {
                cleanupResources();
                return;
            }
            const QByteArray body = reply->readAll();
            const int status =
                reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            const bool ok =
                (reply->error() == QNetworkReply::NoError) && (status >= 200 && status < 300);
            if (!ok) {
                const QString msg = ai_detail::formatHttpFailure(reply, body, m_activeCfg);
                reply->deleteLater();
                cleanupResources();
                emit failed(msg);
                return;
            }
            reply->deleteLater();

            const QJsonDocument doc = QJsonDocument::fromJson(body);
            const QImage img = ai_detail::extractOpenAiResponseImage(doc.object());
            completeWithPatch(img, false);
        });
        return;
    }

    // SVG Fill Mode (Claude, Codex, agy read-only SVG fallback, OpenRouter, text/vision models)
    if (!provider.supportsSvgFill) {
        emitFailureAsync(QStringLiteral("Provider '%1' does not support SVG or Raster fill.")
                             .arg(m_providerName));
        return;
    }

    if (kind == QLatin1String("claude") || kind == QLatin1String("codex")
        || kind == QLatin1String("agy")) {
        const QString exePath = QStandardPaths::findExecutable(kind);
        if (exePath.isEmpty()) {
            emitFailureAsync(QStringLiteral("CLI executable '%1' not found on PATH.").arg(kind));
            return;
        }

        m_tempDir = std::make_unique<QTemporaryDir>(
            QDir::tempPath() + QStringLiteral("/omarchy-decoupage-svg-XXXXXX"));
        if (!m_tempDir->isValid()) {
            emitFailureAsync(QStringLiteral("Failed to create isolated temporary directory."));
            return;
        }

        QString contextPath;
        if (!req.contextImage.isNull()) {
            contextPath = m_tempDir->filePath(QStringLiteral("context.png"));
            if (!ai_detail::writePngFile(contextPath, req.contextImage, true)) {
                emitFailureAsync(QStringLiteral("Failed to write read-only context.png."));
                return;
            }
        }
        QString maskPath;
        if (!req.binaryMask.isNull()) {
            maskPath = m_tempDir->filePath(QStringLiteral("mask.png"));
            if (!ai_detail::writePngFile(maskPath, req.binaryMask, true)) {
                emitFailureAsync(QStringLiteral("Failed to write read-only mask.png."));
                return;
            }
        }

        const QString svgPrompt = buildSvgPrompt(
            req, m_targetSize, m_promptUsed, !contextPath.isEmpty(), !maskPath.isEmpty());

        QStringList args;
        if (kind == QLatin1String("claude")) {
            // Strictly read-only: only Read tool enabled, non-interactive permission deny, no MCP servers.
            args << QStringLiteral("-p")
                 << QStringLiteral("--tools") << QStringLiteral("Read")
                 << QStringLiteral("--permission-mode") << QStringLiteral("dontAsk")
                 << QStringLiteral("--strict-mcp-config")
                 << QStringLiteral("--output-format") << QStringLiteral("text")
                 << svgPrompt;
        } else if (kind == QLatin1String("codex")) {
            m_codexOutputPath = m_tempDir->filePath(QStringLiteral("codex_last_message.txt"));
            args << QStringLiteral("exec") << QStringLiteral("--sandbox")
                 << QStringLiteral("read-only") << QStringLiteral("--skip-git-repo-check")
                 << QStringLiteral("--ephemeral") << QStringLiteral("--color")
                 << QStringLiteral("never");
            if (!contextPath.isEmpty()) {
                args << QStringLiteral("-i") << contextPath;
            }
            if (!maskPath.isEmpty()) {
                args << QStringLiteral("-i") << maskPath;
            }
            args << QStringLiteral("-o") << m_codexOutputPath << svgPrompt;
        } else {
            // `agy` SVG mode: strictly read-only sandbox.
            args << QStringLiteral("-p") << QStringLiteral("--output-format")
                 << QStringLiteral("text") << QStringLiteral("--sandbox") << svgPrompt;
        }

        m_process = new QProcess(this);
        m_process->setWorkingDirectory(m_tempDir->path());
        connect(m_process, &QProcess::finished, this,
                [this, gen, kind](int exitCode, QProcess::ExitStatus exitStatus) {
                    if (m_cancelled || gen != m_generation) {
                        return;
                    }
                    QProcess* proc = m_process;
                    const QString stdoutText =
                        proc ? QString::fromUtf8(proc->readAllStandardOutput()) : QString();
                    const QString stderrText =
                        proc ? QString::fromUtf8(proc->readAllStandardError()) : QString();

                    if (exitStatus != QProcess::NormalExit || exitCode != 0) {
                        cleanupResources();
                        const QString errMsg = stderrText.trimmed().isEmpty()
                            ? QStringLiteral("%1 exited with code %2.").arg(kind).arg(exitCode)
                            : stderrText.trimmed();
                        emit failed(ai_detail::sanitizeErrorMessage(errMsg, m_activeCfg));
                        return;
                    }

                    QString modelText = stdoutText;
                    if (!m_codexOutputPath.isEmpty()) {
                        QFile f(m_codexOutputPath);
                        if (f.open(QIODevice::ReadOnly)) {
                            const QString fromFile = QString::fromUtf8(f.readAll()).trimmed();
                            if (!fromFile.isEmpty()) {
                                modelText = fromFile;
                            }
                        }
                    }

                    completeWithSvgText(modelText);
                });
        connect(m_process, &QProcess::errorOccurred, this, [this, gen, kind](QProcess::ProcessError err) {
            if (err == QProcess::FailedToStart && !m_cancelled && gen == m_generation) {
                emitFailureAsync(QStringLiteral("Failed to launch %1 CLI.").arg(kind));
            }
        });
        m_process->start(exePath, args);
        return;
    }

    if (kind == QLatin1String("openrouter") || kind == QLatin1String("omarchy-model")
        || kind == QLatin1String("openai")) {
        const QString svgPrompt = buildSvgPrompt(req, m_targetSize, m_promptUsed, false, false);
        QString defaultBase = QStringLiteral("https://openrouter.ai/api/v1");
        QString defaultModel = QStringLiteral("google/gemini-2.5-flash");
        QString apiKey;

        if (kind == QLatin1String("openrouter")) {
            apiKey = cfg.effectiveOpenRouterKey();
            if (apiKey.isEmpty()) {
                emitFailureAsync(QStringLiteral("OpenRouter API key is not configured."));
                return;
            }
        } else if (kind == QLatin1String("openai")) {
            defaultBase = QStringLiteral("https://api.openai.com/v1");
            defaultModel = QStringLiteral("gpt-4o");
            apiKey = cfg.effectiveOpenAiKey();
            if (apiKey.isEmpty()) {
                emitFailureAsync(QStringLiteral("OpenAI API key is not configured."));
                return;
            }
        } else {
            defaultBase = provider.endpointUrl;
            defaultModel = provider.modelName;
            if (defaultBase.trimmed().isEmpty()) {
                emitFailureAsync(QStringLiteral("Local Omarchy model has no endpoint URL."));
                return;
            }
        }

        const QString model = (kind == QLatin1String("openai"))
            ? QStringLiteral("gpt-4o")
            : (provider.modelName.trimmed().isEmpty() ? defaultModel : provider.modelName.trimmed());
        const QString urlStr = ai_detail::buildOpenAiCompatibleUrl(
            provider.endpointUrl, defaultBase, QStringLiteral("/v1/chat/completions"));

        QJsonArray contentParts;
        contentParts.append(QJsonObject{
            {QStringLiteral("type"), QStringLiteral("text")},
            {QStringLiteral("text"), svgPrompt},
        });
        const QByteArray ctxPng = ai_detail::encodeImageToPngBytes(req.contextImage);
        if (!ctxPng.isEmpty()) {
            contentParts.append(QJsonObject{
                {QStringLiteral("type"), QStringLiteral("image_url")},
                {QStringLiteral("image_url"),
                 QJsonObject{{QStringLiteral("url"),
                              QStringLiteral("data:image/png;base64,")
                                  + QString::fromLatin1(ctxPng.toBase64())}}},
            });
        }

        QJsonObject payload;
        payload.insert(QStringLiteral("model"), model);
        payload.insert(QStringLiteral("messages"),
                       QJsonArray{QJsonObject{
                           {QStringLiteral("role"), QStringLiteral("user")},
                           {QStringLiteral("content"), contentParts},
                       }});

        QNetworkRequest netReq{QUrl(urlStr)};
        netReq.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
        if (!apiKey.isEmpty()) {
            netReq.setRawHeader("Authorization", QByteArray("Bearer ") + apiKey.toUtf8());
        }
        netReq.setTransferTimeout(60000);

        m_reply = m_nam->post(netReq, QJsonDocument(payload).toJson(QJsonDocument::Compact));
        connect(m_reply, &QNetworkReply::finished, this, [this, gen]() {
            if (m_cancelled || gen != m_generation) {
                return;
            }
            QNetworkReply* reply = m_reply;
            m_reply = nullptr;
            if (!reply) {
                cleanupResources();
                return;
            }
            const QByteArray body = reply->readAll();
            const int status =
                reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            const bool ok =
                (reply->error() == QNetworkReply::NoError) && (status >= 200 && status < 300);
            if (!ok) {
                const QString msg = ai_detail::formatHttpFailure(reply, body, m_activeCfg);
                reply->deleteLater();
                cleanupResources();
                emit failed(msg);
                return;
            }
            reply->deleteLater();

            const QJsonDocument doc = QJsonDocument::fromJson(body);
            completeWithSvgText(ai_detail::extractOpenAiMessageText(doc.object()));
        });
        return;
    }

    if (kind == QLatin1String("gemini")) {
        const QString apiKey = cfg.effectiveGeminiKey();
        if (apiKey.isEmpty()) {
            emitFailureAsync(QStringLiteral("Gemini API key is not configured."));
            return;
        }
        const QString model = cfg.geminiVisionModel.trimmed().isEmpty()
            ? QStringLiteral("gemini-4-hydrogen")
            : cfg.geminiVisionModel.trimmed();
        const QUrl url(ai_detail::buildGeminiUrl(provider.endpointUrl, model));
        const QString svgPrompt = buildSvgPrompt(req, m_targetSize, m_promptUsed, false, false);

        QJsonArray parts;
        parts.append(QJsonObject{{QStringLiteral("text"), svgPrompt}});
        const QByteArray ctxPng = ai_detail::encodeImageToPngBytes(req.contextImage);
        if (!ctxPng.isEmpty()) {
            QJsonObject inlineObj;
            inlineObj.insert(QStringLiteral("mimeType"), QStringLiteral("image/png"));
            inlineObj.insert(QStringLiteral("data"), QString::fromLatin1(ctxPng.toBase64()));
            parts.append(QJsonObject{{QStringLiteral("inlineData"), inlineObj}});
        }

        QJsonObject payload;
        payload.insert(QStringLiteral("contents"),
                       QJsonArray{QJsonObject{{QStringLiteral("parts"), parts}}});

        QNetworkRequest netReq(url);
        netReq.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
        netReq.setRawHeader("x-goog-api-key", apiKey.toUtf8());
        netReq.setTransferTimeout(60000);

        m_reply = m_nam->post(netReq, QJsonDocument(payload).toJson(QJsonDocument::Compact));
        connect(m_reply, &QNetworkReply::finished, this, [this, gen]() {
            if (m_cancelled || gen != m_generation) {
                return;
            }
            QNetworkReply* reply = m_reply;
            m_reply = nullptr;
            if (!reply) {
                cleanupResources();
                return;
            }
            const QByteArray body = reply->readAll();
            const int status =
                reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            const bool ok =
                (reply->error() == QNetworkReply::NoError) && (status >= 200 && status < 300);
            if (!ok) {
                const QString msg = ai_detail::formatHttpFailure(reply, body, m_activeCfg);
                reply->deleteLater();
                cleanupResources();
                emit failed(msg);
                return;
            }
            reply->deleteLater();

            const QJsonDocument doc = QJsonDocument::fromJson(body);
            completeWithSvgText(ai_detail::extractGeminiResponseText(doc.object()));
        });
        return;
    }

    emitFailureAsync(QStringLiteral("Unsupported chunk fill provider kind: %1").arg(provider.kind));
}
