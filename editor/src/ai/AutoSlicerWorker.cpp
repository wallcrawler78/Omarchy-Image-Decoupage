#include "ai/AutoSlicerWorker.h"

#include "ai/AiHelpers.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QProcess>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTimer>
#include <QUrl>

#include <algorithm>
#include <cmath>

namespace {

QString extractJsonPayload(const QString& rawText)
{
    static const QRegularExpression jsonFenceRe(
        QStringLiteral("```json(?:\\s|\\n)*([\\s\\S]*?)```"),
        QRegularExpression::CaseInsensitiveOption);
    const QRegularExpressionMatch jm = jsonFenceRe.match(rawText);
    if (jm.hasMatch()) {
        return jm.captured(1).trimmed();
    }

    static const QRegularExpression anyFenceRe(
        QStringLiteral("```(?:[a-zA-Z0-9_-]*)?(?:\\s|\\n)*([\\s\\S]*?)```"),
        QRegularExpression::CaseInsensitiveOption);
    const QRegularExpressionMatch am = anyFenceRe.match(rawText);
    if (am.hasMatch()) {
        return am.captured(1).trimmed();
    }

    const int firstObj = rawText.indexOf(QLatin1Char('{'));
    const int lastObj = rawText.lastIndexOf(QLatin1Char('}'));
    if (firstObj >= 0 && lastObj > firstObj) {
        return rawText.mid(firstObj, lastObj - firstObj + 1).trimmed();
    }

    const int firstArr = rawText.indexOf(QLatin1Char('['));
    const int lastArr = rawText.lastIndexOf(QLatin1Char(']'));
    if (firstArr >= 0 && lastArr > firstArr) {
        return rawText.mid(firstArr, lastArr - firstArr + 1).trimmed();
    }

    return rawText.trimmed();
}

std::optional<CutOrientation> parseOrientation(const QJsonObject& obj)
{
    QString raw;
    for (const char* key : {"orientation", "axis", "dir", "direction"}) {
        raw = obj.value(QLatin1String(key)).toString().trimmed().toLower();
        if (!raw.isEmpty()) {
            break;
        }
    }
    if (raw == QLatin1String("horizontal") || raw == QLatin1String("h")) {
        return CutOrientation::Horizontal;
    }
    if (raw == QLatin1String("vertical") || raw == QLatin1String("v")) {
        return CutOrientation::Vertical;
    }
    return std::nullopt;
}

std::optional<double> readFiniteNumber(const QJsonObject& obj, std::initializer_list<const char*> keys)
{
    for (const char* k : keys) {
        const QJsonValue v = obj.value(QLatin1String(k));
        if (v.isDouble()) {
            const double d = v.toDouble();
            if (std::isfinite(d)) {
                return d;
            }
        }
    }
    return std::nullopt;
}

int mapAndClampCoord(double rawVal, double scale, int minVal, int maxVal)
{
    if (minVal > maxVal) {
        return minVal;
    }
    const double unscaled = rawVal / scale;
    const double bounded =
        std::clamp(unscaled, static_cast<double>(minVal), static_cast<double>(maxVal));
    const long long rounded = std::llround(bounded);
    return static_cast<int>(
        std::clamp(rounded, static_cast<long long>(minVal), static_cast<long long>(maxVal)));
}

QString buildAutoSlicePrompt(QSize visionSize, const QString& imagePathNote)
{
    return QStringLiteral(
        "Analyze the UI screenshot%1 (dimensions %2x%3 pixels) and propose orthogonal slice cuts "
        "that cleanly separate distinct UI components (headers, sidebars, toolbars, cards, buttons, "
        "panels, footers) without over-splitting tiny sub-elements.\n"
        "Respond with ONLY a JSON object matching:\n"
        "{\n"
        "  \"summary\": \"short description of layout cuts\",\n"
        "  \"segments\": [\n"
        "    {\"orientation\": \"horizontal\"|\"vertical\", \"coord\": <int>, \"start\": <int>, \"end\": <int>}\n"
        "  ]\n"
        "}\n"
        "For horizontal cuts: coord is Y in [1..%4], start/end are X in [0..%2].\n"
        "For vertical cuts: coord is X in [1..%5], start/end are Y in [0..%3].")
        .arg(imagePathNote)
        .arg(visionSize.width())
        .arg(visionSize.height())
        .arg(qMax(1, visionSize.height() - 1))
        .arg(qMax(1, visionSize.width() - 1));
}

} // namespace

AutoSlicerWorker::AutoSlicerWorker(QObject* parent)
    : QObject(parent)
    , m_nam(new QNetworkAccessManager(this))
{
    qRegisterMetaType<AutoSliceProposal>("AutoSliceProposal");
}

AutoSlicerWorker::~AutoSlicerWorker()
{
    cancel();
}

bool AutoSlicerWorker::isRunning() const
{
    return m_running;
}

void AutoSlicerWorker::cleanupResources()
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

void AutoSlicerWorker::cancel()
{
    ++m_generation;
    m_cancelled = true;
    cleanupResources();
}

void AutoSlicerWorker::emitFailureAsync(const QString& message)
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

QImage AutoSlicerWorker::downscaleForVision(const QImage& src,
                                            int maxEdge,
                                            double* outScaleX,
                                            double* outScaleY)
{
    if (outScaleX) {
        *outScaleX = 1.0;
    }
    if (outScaleY) {
        *outScaleY = 1.0;
    }
    if (src.isNull() || src.width() <= 0 || src.height() <= 0 || maxEdge <= 0) {
        return {};
    }

    if (qMax(src.width(), src.height()) <= maxEdge) {
        return src;
    }

    const QImage scaled =
        src.scaled(maxEdge, maxEdge, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    if (scaled.isNull() || scaled.width() <= 0 || scaled.height() <= 0) {
        return {};
    }

    if (outScaleX) {
        *outScaleX = static_cast<double>(scaled.width()) / static_cast<double>(src.width());
    }
    if (outScaleY) {
        *outScaleY = static_cast<double>(scaled.height()) / static_cast<double>(src.height());
    }
    return scaled;
}

std::optional<AutoSliceProposal> AutoSlicerWorker::parseCutProposalJson(const QString& rawText,
                                                                        QSize fullSize,
                                                                        double scaleX,
                                                                        double scaleY)
{
    if (!fullSize.isValid() || fullSize.width() < 2 || fullSize.height() < 2) {
        return std::nullopt;
    }
    if (!std::isfinite(scaleX) || scaleX <= 0.0 || !std::isfinite(scaleY) || scaleY <= 0.0) {
        return std::nullopt;
    }

    const QString payload = extractJsonPayload(rawText);
    if (payload.isEmpty()) {
        return std::nullopt;
    }

    QJsonParseError err{};
    const QJsonDocument doc = QJsonDocument::fromJson(payload.toUtf8(), &err);
    if (err.error != QJsonParseError::NoError) {
        return std::nullopt;
    }

    QJsonArray segArray;
    QString summary;
    if (doc.isObject()) {
        const QJsonObject root = doc.object();
        summary = root.value(QStringLiteral("summary")).toString().trimmed();
        if (root.value(QStringLiteral("segments")).isArray()) {
            segArray = root.value(QStringLiteral("segments")).toArray();
        } else if (root.value(QStringLiteral("cuts")).isArray()) {
            segArray = root.value(QStringLiteral("cuts")).toArray();
        } else if (root.value(QStringLiteral("lines")).isArray()) {
            segArray = root.value(QStringLiteral("lines")).toArray();
        } else {
            return std::nullopt;
        }
    } else if (doc.isArray()) {
        segArray = doc.array();
    } else {
        return std::nullopt;
    }

    AutoSliceProposal proposal;
    proposal.summary = summary;
    int nextId = 1;

    for (const QJsonValue& val : segArray) {
        if (!val.isObject()) {
            continue;
        }
        const QJsonObject obj = val.toObject();
        const std::optional<CutOrientation> ori = parseOrientation(obj);
        if (!ori.has_value()) {
            continue;
        }

        const bool isHoriz = (*ori == CutOrientation::Horizontal);
        const int maxCoord = isHoriz ? fullSize.height() : fullSize.width();
        const int maxLen = isHoriz ? fullSize.width() : fullSize.height();
        if (maxCoord < 2 || maxLen < 1) {
            continue;
        }

        const double coordScale = isHoriz ? scaleY : scaleX;
        const double lenScale = isHoriz ? scaleX : scaleY;

        const std::optional<double> rawCoord = isHoriz
            ? readFiniteNumber(obj, {"coord", "pos", "position", "y"})
            : readFiniteNumber(obj, {"coord", "pos", "position", "x"});
        if (!rawCoord.has_value()) {
            continue;
        }

        const std::optional<double> rawStart = isHoriz
            ? readFiniteNumber(obj, {"start", "from", "x1"})
            : readFiniteNumber(obj, {"start", "from", "y1"});
        const std::optional<double> rawEnd = isHoriz
            ? readFiniteNumber(obj, {"end", "to", "x2"})
            : readFiniteNumber(obj, {"end", "to", "y2"});

        const int mappedCoord = mapAndClampCoord(*rawCoord, coordScale, 1, maxCoord - 1);
        const int mappedStart =
            rawStart.has_value() ? mapAndClampCoord(*rawStart, lenScale, 0, maxLen) : 0;
        const int mappedEnd =
            rawEnd.has_value() ? mapAndClampCoord(*rawEnd, lenScale, 0, maxLen) : maxLen;

        if (mappedStart >= mappedEnd) {
            continue;
        }

        CutSegment seg;
        seg.id = nextId++;
        seg.orientation = *ori;
        seg.coord = mappedCoord;
        seg.start = mappedStart;
        seg.end = mappedEnd;
        proposal.segments.push_back(seg);
    }

    return proposal;
}

void AutoSlicerWorker::handleRawModelText(const QString& rawText)
{
    if (m_cancelled) {
        cleanupResources();
        return;
    }

    const std::optional<AutoSliceProposal> proposal =
        parseCutProposalJson(rawText, m_fullSize, m_scaleX, m_scaleY);
    cleanupResources();

    if (!proposal.has_value()) {
        emit failed(QStringLiteral("AI auto-slicer did not return valid slice proposal JSON."));
        return;
    }
    emit finished(*proposal);
}

void AutoSlicerWorker::start(const QImage& sourceImage,
                             const AiProviderInfo& provider,
                             const AppConfig& cfg)
{
    cancel();
    const std::uint64_t gen = m_generation;
    m_cancelled = false;
    m_activeCfg = cfg;
    m_running = true;

    if (sourceImage.isNull() || sourceImage.width() < 2 || sourceImage.height() < 2) {
        emitFailureAsync(QStringLiteral("Source image is too small or invalid for auto-slicing."));
        return;
    }
    if (!provider.available || !provider.supportsAutoSlice) {
        emitFailureAsync(
            QStringLiteral("Selected provider '%1' is unavailable for auto-slicing.")
                .arg(provider.displayName.isEmpty() ? provider.id : provider.displayName));
        return;
    }

    m_fullSize = sourceImage.size();
    const QImage visionImage = downscaleForVision(sourceImage, 2048, &m_scaleX, &m_scaleY);
    if (visionImage.isNull()) {
        emitFailureAsync(QStringLiteral("Failed to prepare vision preview image."));
        return;
    }

    const QString kind = provider.kind.trimmed().toLower();
    if (kind == QLatin1String("claude") || kind == QLatin1String("codex")
        || kind == QLatin1String("agy")) {
        const QString exePath = QStandardPaths::findExecutable(kind);
        if (exePath.isEmpty()) {
            emitFailureAsync(QStringLiteral("CLI executable '%1' not found on PATH.").arg(kind));
            return;
        }

        m_tempDir = std::make_unique<QTemporaryDir>(
            QDir::tempPath() + QStringLiteral("/omarchy-decoupage-slice-XXXXXX"));
        if (!m_tempDir->isValid()) {
            emitFailureAsync(QStringLiteral("Failed to create isolated temporary directory."));
            return;
        }

        const QString contextPath = m_tempDir->filePath(QStringLiteral("context.png"));
        if (!ai_detail::writePngFile(contextPath, visionImage, true)) {
            emitFailureAsync(QStringLiteral("Failed to write read-only context image."));
            return;
        }

        const QString prompt = buildAutoSlicePrompt(
            visionImage.size(), QStringLiteral(" at ./context.png"));

        QStringList args;
        QString codexOutPath;
        if (kind == QLatin1String("claude")) {
            // Strictly read-only: only Read tool enabled, non-interactive permission deny, no MCP servers.
            args << QStringLiteral("-p")
                 << QStringLiteral("--tools") << QStringLiteral("Read")
                 << QStringLiteral("--permission-mode") << QStringLiteral("dontAsk")
                 << QStringLiteral("--strict-mcp-config")
                 << QStringLiteral("--output-format") << QStringLiteral("text")
                 << prompt;
        } else if (kind == QLatin1String("codex")) {
            codexOutPath = m_tempDir->filePath(QStringLiteral("codex_last_message.txt"));
            args << QStringLiteral("exec") << QStringLiteral("--sandbox")
                 << QStringLiteral("read-only") << QStringLiteral("--skip-git-repo-check")
                 << QStringLiteral("--ephemeral") << QStringLiteral("--color")
                 << QStringLiteral("never") << QStringLiteral("-i") << contextPath
                 << QStringLiteral("-o") << codexOutPath << prompt;
        } else {
            // `agy` Auto-Slicer mode: strictly read-only sandbox.
            args << QStringLiteral("-p") << QStringLiteral("--output-format")
                 << QStringLiteral("text") << QStringLiteral("--sandbox") << prompt;
        }

        m_process = new QProcess(this);
        m_process->setWorkingDirectory(m_tempDir->path());
        connect(m_process, &QProcess::finished, this,
                [this, gen, kind, codexOutPath](int exitCode, QProcess::ExitStatus exitStatus) {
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
                    if (!codexOutPath.isEmpty()) {
                        QFile f(codexOutPath);
                        if (f.open(QIODevice::ReadOnly)) {
                            const QString fromFile = QString::fromUtf8(f.readAll()).trimmed();
                            if (!fromFile.isEmpty()) {
                                modelText = fromFile;
                            }
                        }
                    }

                    handleRawModelText(modelText);
                });
        connect(m_process, &QProcess::errorOccurred, this, [this, gen, kind](QProcess::ProcessError err) {
            if (err == QProcess::FailedToStart && !m_cancelled && gen == m_generation) {
                emitFailureAsync(QStringLiteral("Failed to launch %1 CLI.").arg(kind));
            }
        });
        m_process->start(exePath, args);
        return;
    }

    const QByteArray pngBytes = ai_detail::encodeImageToPngBytes(visionImage);
    if (pngBytes.isEmpty()) {
        emitFailureAsync(QStringLiteral("Failed to encode vision image as PNG."));
        return;
    }
    const QString b64Png = QString::fromLatin1(pngBytes.toBase64());
    const QString prompt = buildAutoSlicePrompt(visionImage.size(), QString());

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

        QJsonObject inlineData;
        inlineData.insert(QStringLiteral("mimeType"), QStringLiteral("image/png"));
        inlineData.insert(QStringLiteral("data"), b64Png);

        QJsonObject textPart;
        textPart.insert(QStringLiteral("text"), prompt);
        QJsonObject imgPart;
        imgPart.insert(QStringLiteral("inlineData"), inlineData);

        QJsonObject content;
        content.insert(QStringLiteral("parts"), QJsonArray{textPart, imgPart});
        QJsonObject payload;
        payload.insert(QStringLiteral("contents"), QJsonArray{content});

        QNetworkRequest req(url);
        req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
        req.setRawHeader("x-goog-api-key", apiKey.toUtf8());
        req.setTransferTimeout(60000);

        m_reply = m_nam->post(req, QJsonDocument(payload).toJson(QJsonDocument::Compact));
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
            const QString text = ai_detail::extractGeminiResponseText(doc.object());
            handleRawModelText(text);
        });
        return;
    }

    if (kind == QLatin1String("openai") || kind == QLatin1String("openrouter")
        || kind == QLatin1String("omarchy-model")) {
        QString defaultBase = QStringLiteral("https://api.openai.com/v1");
        QString defaultModel = QStringLiteral("gpt-4o");
        QString apiKey;

        if (kind == QLatin1String("openai")) {
            apiKey = cfg.effectiveOpenAiKey();
            if (apiKey.isEmpty()) {
                emitFailureAsync(QStringLiteral("OpenAI API key is not configured."));
                return;
            }
        } else if (kind == QLatin1String("openrouter")) {
            defaultBase = QStringLiteral("https://openrouter.ai/api/v1");
            defaultModel = QStringLiteral("google/gemini-2.5-flash");
            apiKey = cfg.effectiveOpenRouterKey();
            if (apiKey.isEmpty()) {
                emitFailureAsync(QStringLiteral("OpenRouter API key is not configured."));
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

        QJsonObject textContent;
        textContent.insert(QStringLiteral("type"), QStringLiteral("text"));
        textContent.insert(QStringLiteral("text"), prompt);

        QJsonObject imageUrlObj;
        imageUrlObj.insert(QStringLiteral("url"),
                           QStringLiteral("data:image/png;base64,") + b64Png);
        QJsonObject imgContent;
        imgContent.insert(QStringLiteral("type"), QStringLiteral("image_url"));
        imgContent.insert(QStringLiteral("image_url"), imageUrlObj);

        QJsonObject userMsg;
        userMsg.insert(QStringLiteral("role"), QStringLiteral("user"));
        userMsg.insert(QStringLiteral("content"), QJsonArray{textContent, imgContent});

        QJsonObject payload;
        payload.insert(QStringLiteral("model"), model);
        payload.insert(QStringLiteral("messages"), QJsonArray{userMsg});

        QNetworkRequest req{QUrl(urlStr)};
        req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
        if (!apiKey.isEmpty()) {
            req.setRawHeader("Authorization", QByteArray("Bearer ") + apiKey.toUtf8());
        }
        req.setTransferTimeout(60000);

        m_reply = m_nam->post(req, QJsonDocument(payload).toJson(QJsonDocument::Compact));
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
            const QString text = ai_detail::extractOpenAiMessageText(doc.object());
            handleRawModelText(text);
        });
        return;
    }

    emitFailureAsync(QStringLiteral("Unsupported auto-slicer provider kind: %1").arg(provider.kind));
}
