#include <QtTest/QtTest>

#include <QColor>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHostAddress>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMap>
#include <QPainter>
#include <QSignalSpy>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QtGlobal>

#include "ai/AutoSlicerWorker.h"
#include "ai/ChunkFillWorker.h"
#include "ai/ProviderRegistry.h"
#include "core/SliceGraph.h"
#include "settings/AppConfig.h"

namespace {

class ScopedEnvVar {
public:
    ScopedEnvVar(const char* name, const QByteArray& newValue)
        : m_name(name)
        , m_previous(qgetenv(name))
    {
        if (newValue.isNull()) {
            qunsetenv(m_name);
        } else {
            qputenv(m_name, newValue);
        }
    }

    ~ScopedEnvVar()
    {
        if (m_previous.isNull()) {
            qunsetenv(m_name);
        } else {
            qputenv(m_name, m_previous);
        }
    }

private:
    const char* m_name;
    QByteArray m_previous;
};

bool writeExecutableScript(const QString& path, const QString& scriptContent)
{
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        return false;
    }
    if (f.write(scriptContent.toUtf8()) < 0) {
        return false;
    }
    f.close();
    return f.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner
                            | QFileDevice::ReadGroup | QFileDevice::ExeGroup
                            | QFileDevice::ReadOther | QFileDevice::ExeOther);
}

QImage makeTestHeaderChunk(QSize size)
{
    QImage img(size, QImage::Format_ARGB32_Premultiplied);
    img.fill(QColor(26, 27, 38, 255));
    QPainter p(&img);
    for (int y = 0; y < size.height(); ++y) {
        for (int x = 0; x < size.width(); ++x) {
            // Subtle deterministic pattern so every pixel outside the sub-region is unique/verifiable.
            const int r = 24 + (x % 31);
            const int g = 28 + (y % 29);
            const int b = 42 + ((x + y) % 37);
            img.setPixelColor(x, y, QColor(r, g, b, 255));
        }
    }
    return img;
}

QImage makeCogPatch(QSize size, QColor bg, QColor fg)
{
    QImage patch(size, QImage::Format_ARGB32_Premultiplied);
    patch.fill(bg);
    QPainter p(&patch);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setPen(QPen(fg, 3));
    p.setBrush(Qt::NoBrush);
    const QPointF c(size.width() * 0.5, size.height() * 0.5);
    const qreal r = qMin(size.width(), size.height()) * 0.28;
    p.drawEllipse(c, r, r);
    p.drawLine(QPointF(c.x() - r * 1.3, c.y()), QPointF(c.x() + r * 1.3, c.y()));
    p.drawLine(QPointF(c.x(), c.y() - r * 1.3), QPointF(c.x(), c.y() + r * 1.3));
    return patch;
}

} // namespace

class TestAiProviders : public QObject {
    Q_OBJECT

private slots:
    void testParseOmarchyAccountsAndModels();
    void testProviderResolutionPriority();
    void testAutoSliceTallImageCoordinateMapping();
    void testSvgExtractionAndExactSizeRendering();
    void testSubRegionVariantCompositingPreservesOutsidePixels();
    void testSubprocessIsolationPermissionsAndTempDirCleanup();
    void testRefreshAsyncAndHttpLoopbackSecurity();
    void testGenerationTokensPreventStaleQueuedCallbacks();
    void testOpenAiChatCompletionsUsesGpt4oAndTestProbeTimeout();
};

void TestAiProviders::testParseOmarchyAccountsAndModels()
{
    // Real `omarchy agent account list --json` output structure.
    const QByteArray realAccountsJson = R"JSON([
        {
            "provider": "claude",
            "name": "Claude",
            "active": "main",
            "threshold": 95,
            "accounts": [
                {
                    "id": "main",
                    "label": "Main",
                    "email": "user@example.com",
                    "plan": "Max 20x",
                    "primary": true,
                    "active": true,
                    "signedIn": true
                }
            ]
        },
        {
            "provider": "codex",
            "name": "Codex",
            "active": "main",
            "threshold": 95,
            "accounts": [
                {
                    "id": "main",
                    "label": "Main",
                    "plan": "Prolite",
                    "primary": true,
                    "active": true,
                    "signedIn": true
                }
            ]
        },
        {
            "provider": "grok",
            "name": "Grok",
            "active": "main",
            "threshold": 95,
            "accounts": [
                {
                    "id": "main",
                    "label": "Main",
                    "plan": "",
                    "primary": true,
                    "active": true,
                    "signedIn": false
                }
            ]
        }
    ])JSON";

    const QMap<QString, QString> foundClis = {
        {QStringLiteral("claude"), QStringLiteral("/home/user/.local/state/omarchy/agent-accounts/bin/claude")},
        {QStringLiteral("codex"), QStringLiteral("/home/user/.local/state/omarchy/agent-accounts/bin/codex")},
        {QStringLiteral("grok"), QStringLiteral("/home/user/.local/state/omarchy/agent-accounts/bin/grok")},
        {QStringLiteral("agy"), QStringLiteral("/usr/bin/agy")},
    };

    const QVector<AiProviderInfo> parsed =
        ProviderRegistry::parseOmarchyAccountsJson(realAccountsJson, foundClis);

    auto findById = [&](const QString& id) -> std::optional<AiProviderInfo> {
        for (const AiProviderInfo& p : parsed) {
            if (p.id == id) {
                return p;
            }
        }
        return std::nullopt;
    };

    const auto claude = findById(QStringLiteral("claude"));
    QVERIFY(claude.has_value());
    QVERIFY(claude->available);
    QCOMPARE(claude->kind, QStringLiteral("claude"));
    QVERIFY(claude->supportsAutoSlice);
    QVERIFY(claude->supportsSvgFill);
    QVERIFY(!claude->supportsRasterFill);

    const auto codex = findById(QStringLiteral("codex"));
    QVERIFY(codex.has_value());
    QVERIFY(codex->available);
    QCOMPARE(codex->kind, QStringLiteral("codex"));
    QVERIFY(codex->supportsAutoSlice);
    QVERIFY(codex->supportsSvgFill);
    QVERIFY(!codex->supportsRasterFill);

    const auto grok = findById(QStringLiteral("grok"));
    QVERIFY(grok.has_value());
    QVERIFY(!grok->available);
    QVERIFY(!grok->supportsAutoSlice);
    QVERIFY(!grok->supportsSvgFill);
    QVERIFY(!grok->supportsRasterFill);

    // Even when grok is signed in and on PATH, unimplemented CLI capability flags stay gated off.
    const QByteArray signedInGrokJson = R"JSON([
        {"provider":"grok","name":"Grok","accounts":[{"id":"main","active":true,"signedIn":true}]}
    ])JSON";
    const QMap<QString, QString> grokOnlyCli = {
        {QStringLiteral("grok"), QStringLiteral("/home/user/.local/state/omarchy/agent-accounts/bin/grok")},
    };
    const QVector<AiProviderInfo> signedInGrokList =
        ProviderRegistry::parseOmarchyAccountsJson(signedInGrokJson, grokOnlyCli);
    QCOMPARE(signedInGrokList.size(), 1);
    QVERIFY(signedInGrokList.first().available);
    QVERIFY(!signedInGrokList.first().supportsAutoSlice);
    QVERIFY(!signedInGrokList.first().supportsSvgFill);
    QVERIFY(!signedInGrokList.first().supportsRasterFill);
    {
        ProviderRegistry grokReg;
        grokReg.setProvidersForTest(signedInGrokList);
        AppConfig emptyCfg;
        QVERIFY(!grokReg.resolveAutoSlicer(emptyCfg).has_value());
        QVERIFY(!grokReg.resolveChunkFill(emptyCfg).has_value());
    }

    const auto agy = findById(QStringLiteral("agy"));
    QVERIFY(agy.has_value());
    QVERIFY(agy->available);
    QCOMPARE(agy->kind, QStringLiteral("agy"));
    QVERIFY(agy->supportsAutoSlice);
    QVERIFY(agy->supportsRasterFill);
    QVERIFY(agy->supportsSvgFill);
    QCOMPARE(agy->statusLabel, QStringLiteral("Installed via Omarchy"));

    // Empty and malformed JSON must degrade gracefully without crashing.
    QVERIFY(ProviderRegistry::parseOmarchyAccountsJson(QByteArray(), foundClis).isEmpty());
    QVERIFY(ProviderRegistry::parseOmarchyAccountsJson(QByteArray("{not-valid-json"), foundClis).isEmpty());
    QVERIFY(ProviderRegistry::parseOmarchyAccountsJson(QByteArray("{}"), foundClis).isEmpty());

    // Real idle `omarchy models status --json` output with empty models map.
    const QByteArray idleModelsJson = R"JSON({
        "models": {},
        "share_error": "",
        "last": null,
        "ram_total_gib": 30.7,
        "best": null,
        "link": {"state": "none"}
    })JSON";
    QVERIFY(ProviderRegistry::parseOmarchyModelsJson(idleModelsJson).isEmpty());
    QVERIFY(ProviderRegistry::parseOmarchyModelsJson(QByteArray()).isEmpty());
    QVERIFY(ProviderRegistry::parseOmarchyModelsJson(QByteArray("[corrupt")).isEmpty());

    // Populated `omarchy models status --json` with vision, image, and stopped text models.
    const QByteArray populatedModelsJson = R"JSON({
        "models": {
            "qwen2.5-vl-7b": {
                "state": "running",
                "running": true,
                "port": 11434,
                "modality": "vision"
            },
            "flux-dev-local": {
                "running": true,
                "endpoint": "http://127.0.0.1:8090/",
                "kind": "image"
            },
            "llama-3.2-stopped": {
                "state": "stopped",
                "running": false,
                "kind": "text"
            }
        }
    })JSON";

    const QVector<AiProviderInfo> localModels =
        ProviderRegistry::parseOmarchyModelsJson(populatedModelsJson);
    QCOMPARE(localModels.size(), 3);

    auto findModel = [&](const QString& modelName) -> std::optional<AiProviderInfo> {
        for (const AiProviderInfo& m : localModels) {
            if (m.modelName == modelName) {
                return m;
            }
        }
        return std::nullopt;
    };

    const auto vlModel = findModel(QStringLiteral("qwen2.5-vl-7b"));
    QVERIFY(vlModel.has_value());
    QVERIFY(vlModel->available);
    QCOMPARE(vlModel->kind, QStringLiteral("omarchy-model"));
    QCOMPARE(vlModel->endpointUrl, QStringLiteral("http://127.0.0.1:11434"));
    QVERIFY(vlModel->supportsAutoSlice);
    QVERIFY(vlModel->supportsSvgFill);
    QVERIFY(!vlModel->supportsRasterFill);

    const auto imgModel = findModel(QStringLiteral("flux-dev-local"));
    QVERIFY(imgModel.has_value());
    QVERIFY(imgModel->available);
    QCOMPARE(imgModel->endpointUrl, QStringLiteral("http://127.0.0.1:8090"));
    QVERIFY(imgModel->supportsRasterFill);
    QVERIFY(!imgModel->supportsAutoSlice);

    const auto stoppedModel = findModel(QStringLiteral("llama-3.2-stopped"));
    QVERIFY(stoppedModel.has_value());
    QVERIFY(!stoppedModel->available);
}

void TestAiProviders::testProviderResolutionPriority()
{
    ProviderRegistry registry;

    AiProviderInfo gemini{
        QStringLiteral("gemini"), QStringLiteral("Google Gemini"), QStringLiteral("gemini"),
        QStringLiteral("API key configured"), true, true, true, true,
        QStringLiteral("https://generativelanguage.googleapis.com/v1beta"),
        QStringLiteral("gemini-nano-banana-3"),
    };
    AiProviderInfo agy{
        QStringLiteral("agy"), QStringLiteral("Antigravity"), QStringLiteral("agy"),
        QStringLiteral("Installed via Omarchy"), true, true, true, true,
        QString(), QString(),
    };
    AiProviderInfo claude{
        QStringLiteral("claude"), QStringLiteral("Claude"), QStringLiteral("claude"),
        QStringLiteral("Signed in"), true, true, false, true,
        QString(), QString(),
    };
    AiProviderInfo codex{
        QStringLiteral("codex"), QStringLiteral("Codex"), QStringLiteral("codex"),
        QStringLiteral("Signed in"), true, true, false, true,
        QString(), QString(),
    };
    AiProviderInfo localImg{
        QStringLiteral("omarchy-model:flux"), QStringLiteral("Flux Local"), QStringLiteral("omarchy-model"),
        QStringLiteral("Running"), true, false, true, false,
        QStringLiteral("http://127.0.0.1:8090"), QStringLiteral("flux"),
    };
    AiProviderInfo localVl{
        QStringLiteral("omarchy-model:qwen-vl"), QStringLiteral("Qwen VL"), QStringLiteral("omarchy-model"),
        QStringLiteral("Running"), true, true, false, true,
        QStringLiteral("http://127.0.0.1:11434"), QStringLiteral("qwen-vl"),
    };
    AiProviderInfo openai{
        QStringLiteral("openai"), QStringLiteral("OpenAI"), QStringLiteral("openai"),
        QStringLiteral("API key configured"), true, true, true, true,
        QStringLiteral("https://api.openai.com/v1"), QStringLiteral("gpt-image-1"),
    };
    AiProviderInfo openrouter{
        QStringLiteral("openrouter"), QStringLiteral("OpenRouter"), QStringLiteral("openrouter"),
        QStringLiteral("API key configured"), true, true, false, true,
        QStringLiteral("https://openrouter.ai/api/v1"), QStringLiteral("google/gemini-2.5-flash"),
    };

    // Full priority: gemini first for both AutoSlicer and ChunkFill.
    registry.setProvidersForTest({openrouter, openai, localVl, localImg, codex, claude, agy, gemini});
    AppConfig cfg;
    QCOMPARE(registry.resolveAutoSlicer(cfg)->id, QStringLiteral("gemini"));
    QCOMPARE(registry.resolveChunkFill(cfg)->id, QStringLiteral("gemini"));

    // Without Gemini: agy wins over claude/codex/local/openai.
    gemini.available = false;
    registry.setProvidersForTest({openrouter, openai, localVl, localImg, codex, claude, agy, gemini});
    QCOMPARE(registry.resolveAutoSlicer(cfg)->id, QStringLiteral("agy"));
    QCOMPARE(registry.resolveChunkFill(cfg)->id, QStringLiteral("agy"));

    // Without Gemini or agy: AutoSlicer picks claude; ChunkFill prefers raster (localImg) before SVG!
    agy.available = false;
    registry.setProvidersForTest({openrouter, openai, localVl, localImg, codex, claude, agy, gemini});
    QCOMPARE(registry.resolveAutoSlicer(cfg)->id, QStringLiteral("claude"));
    QCOMPARE(registry.resolveChunkFill(cfg)->id, QStringLiteral("omarchy-model:flux"));

    // Without localImg: ChunkFill picks openai (raster) before claude (SVG).
    localImg.available = false;
    registry.setProvidersForTest({openrouter, openai, localVl, localImg, codex, claude, agy, gemini});
    QCOMPARE(registry.resolveChunkFill(cfg)->id, QStringLiteral("openai"));

    // Without any raster provider: ChunkFill falls back to SVG (claude -> codex).
    openai.available = false;
    registry.setProvidersForTest({openrouter, openai, localVl, localImg, codex, claude, agy, gemini});
    QCOMPARE(registry.resolveChunkFill(cfg)->id, QStringLiteral("claude"));

    // Explicit overrideId wins over auto.
    QCOMPARE(registry.resolveChunkFill(cfg, QStringLiteral("codex"))->id, QStringLiteral("codex"));
}

void TestAiProviders::testAutoSliceTallImageCoordinateMapping()
{
    QImage tall(1440, 12000, QImage::Format_RGB32);
    tall.fill(QColor(30, 32, 46));

    double scaleX = 0.0;
    double scaleY = 0.0;
    const QImage downscaled = AutoSlicerWorker::downscaleForVision(tall, 2048, &scaleX, &scaleY);

    QVERIFY(!downscaled.isNull());
    QVERIFY(downscaled.width() <= 2048);
    QVERIFY(downscaled.height() <= 2048);
    QCOMPARE(downscaled.height(), 2048);
    QVERIFY(scaleX > 0.0 && scaleX <= 1.0);
    QVERIFY(scaleY > 0.0 && scaleY <= 1.0);

    // Model JSON wrapped in markdown fences, including edge/boundary/oversized coordinates.
    const QString fencedResponse = QStringLiteral(
        "Here are the suggested UI cut lines:\n"
        "```json\n"
        "{\n"
        "  \"summary\": \"Header, hero, and footer cuts\",\n"
        "  \"segments\": [\n"
        "    {\"orientation\": \"horizontal\", \"coord\": 1024, \"start\": 0, \"end\": %1},\n"
        "    {\"orientation\": \"horizontal\", \"coord\": 2048, \"start\": 0, \"end\": %1},\n"
        "    {\"orientation\": \"horizontal\", \"coord\": 0, \"start\": -5, \"end\": 999999},\n"
        "    {\"orientation\": \"vertical\", \"coord\": 123, \"start\": 0, \"end\": 2048},\n"
        "    {\"orientation\": \"vertical\", \"coord\": 99999999999999, \"start\": 0, \"end\": 2048},\n"
        "    {\"orientation\": \"horizontal\", \"coord\": 500, \"start\": 50, \"end\": 40}\n"
        "  ]\n"
        "}\n"
        "```\n"
        "Let me know if you want finer splits.")
                                       .arg(downscaled.width());

    const auto proposal =
        AutoSlicerWorker::parseCutProposalJson(fencedResponse, tall.size(), scaleX, scaleY);
    QVERIFY(proposal.has_value());
    QCOMPARE(proposal->summary, QStringLiteral("Header, hero, and footer cuts"));
    // Reversed start>end (50..40) must be skipped -> 5 valid mapped segments remain.
    QCOMPARE(proposal->segments.size(), 5);

    SliceGraph graph(tall.size());
    for (const CutSegment& seg : proposal->segments) {
        if (seg.orientation == CutOrientation::Horizontal) {
            QVERIFY2(seg.coord >= 1 && seg.coord <= 11999,
                     qPrintable(QStringLiteral("H coord out of range: %1").arg(seg.coord)));
            QVERIFY(seg.start >= 0 && seg.end <= 1440 && seg.start < seg.end);
        } else {
            QVERIFY2(seg.coord >= 1 && seg.coord <= 1439,
                     qPrintable(QStringLiteral("V coord out of range: %1").arg(seg.coord)));
            QVERIFY(seg.start >= 0 && seg.end <= 12000 && seg.start < seg.end);
        }
        QVERIFY(graph.addRawSegment(seg.orientation, seg.coord, seg.start, seg.end));
    }

    // Center horizontal cut at vision y=1024 should map cleanly to ~6000.
    QCOMPARE(proposal->segments.first().coord, 6000);

    // Non-JSON / malformed text returns std::nullopt cleanly.
    QVERIFY(!AutoSlicerWorker::parseCutProposalJson(
                 QStringLiteral("No JSON here at all."), tall.size(), scaleX, scaleY)
                 .has_value());
    QVERIFY(!AutoSlicerWorker::parseCutProposalJson(
                 QStringLiteral("```json\n{corrupt\n```"), tall.size(), scaleX, scaleY)
                 .has_value());
}

void TestAiProviders::testSvgExtractionAndExactSizeRendering()
{
    const QString noisyOutput = QStringLiteral(
        "Sure! Here is a clean Tokyo Night pill button:\n\n"
        "```svg\n"
        "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 120 44\" width=\"120\" height=\"44\">\n"
        "  <rect x=\"1\" y=\"1\" width=\"118\" height=\"42\" rx=\"8\" fill=\"#7aa2f7\" stroke=\"#c0caf5\" stroke-width=\"2\"/>\n"
        "  <circle cx=\"22\" cy=\"22\" r=\"6\" fill=\"#1a1b26\"/>\n"
        "</svg>\n"
        "```\n"
        "Hope that matches your screenshot!");

    const std::optional<QString> svgOpt = ChunkFillWorker::extractSvgMarkup(noisyOutput);
    QVERIFY(svgOpt.has_value());
    QVERIFY(svgOpt->startsWith(QStringLiteral("<svg")));
    QVERIFY(svgOpt->endsWith(QStringLiteral("</svg>")));

    const QImage rendered = ChunkFillWorker::renderSvgToSize(*svgOpt, QSize(120, 44));
    QVERIFY(!rendered.isNull());
    QCOMPARE(rendered.size(), QSize(120, 44));

    bool hasNonTransparentPixel = false;
    for (int y = 0; y < rendered.height() && !hasNonTransparentPixel; ++y) {
        for (int x = 0; x < rendered.width(); ++x) {
            if (rendered.pixelColor(x, y).alpha() > 0) {
                hasNonTransparentPixel = true;
                break;
            }
        }
    }
    QVERIFY(hasNonTransparentPixel);

    // Malformed non-SVG and invalid XML outputs must return std::nullopt cleanly.
    QVERIFY(!ChunkFillWorker::extractSvgMarkup(QStringLiteral("Sorry, I cannot generate images.")).has_value());
    QVERIFY(!ChunkFillWorker::extractSvgMarkup(QStringLiteral("<svg><unclosed></svg>")).has_value());
    QVERIFY(ChunkFillWorker::renderSvgToSize(QStringLiteral("not svg"), QSize(120, 44)).isNull());
}

void TestAiProviders::testSubRegionVariantCompositingPreservesOutsidePixels()
{
    const QImage baseHeader = makeTestHeaderChunk(QSize(300, 60));
    const QRect subRect(100, 10, 40, 40);
    const QImage exactPatch = makeCogPatch(QSize(40, 40), QColor(122, 162, 247, 255), QColor(26, 27, 38, 255));

    const QImage composited = ChunkFillWorker::compositeSubRegion(baseHeader, subRect, exactPatch);
    QCOMPARE(composited.size(), baseHeader.size());

    // Inside (100, 10, 40, 40) must match the patch pixel-for-pixel.
    for (int y = 0; y < subRect.height(); ++y) {
        for (int x = 0; x < subRect.width(); ++x) {
            QCOMPARE(composited.pixel(subRect.x() + x, subRect.y() + y), exactPatch.pixel(x, y));
        }
    }

    // Every pixel outside (100, 10, 40, 40) must stay byte-identical to original v0.
    for (int y = 0; y < baseHeader.height(); ++y) {
        for (int x = 0; x < baseHeader.width(); ++x) {
            if (!subRect.contains(x, y)) {
                QCOMPARE(composited.pixel(x, y), baseHeader.pixel(x, y));
            }
        }
    }

    // Wrong-dimension 80x80 patch must scale safely to 40x40 and still preserve every outside pixel!
    const QImage oversizedPatch = makeCogPatch(QSize(80, 80), QColor(158, 206, 106, 255), QColor(26, 27, 38, 255));
    const QImage compositedScaled = ChunkFillWorker::compositeSubRegion(baseHeader, subRect, oversizedPatch);
    QCOMPARE(compositedScaled.size(), baseHeader.size());
    for (int y = 0; y < baseHeader.height(); ++y) {
        for (int x = 0; x < baseHeader.width(); ++x) {
            if (!subRect.contains(x, y)) {
                QCOMPARE(compositedScaled.pixel(x, y), baseHeader.pixel(x, y));
            }
        }
    }
    // Center pixel inside sub-region reflects the green oversized patch.
    QCOMPARE(compositedScaled.pixelColor(102, 12), QColor(158, 206, 106, 255));
}

void TestAiProviders::testSubprocessIsolationPermissionsAndTempDirCleanup()
{
    QTemporaryDir binDir;
    QVERIFY(binDir.isValid());

    const QString traceDir = binDir.filePath(QStringLiteral("traces"));
    QVERIFY(QDir().mkpath(traceDir));

    // Mock `agy` script:
    // - For `--version`: prints version.
    // - For `--sandbox` (AutoSlicer / SVG): returns slice JSON and verifies read-only sandbox flag.
    // - For raster mode (`--mode auto`): verifies cwd starts with /tmp/omarchy-decoupage-job-,
    //   verifies context.png exists, writes a wrong-dimension 96x96 output.png, exits 0.
    // - If AGY_MOCK_SLEEP=1: records pwd and sleeps so cancel() cleanup can be tested.
    const QString agyScript = QStringLiteral(R"SH(#!/bin/sh
if [ "$1" = "--version" ]; then
  echo "1.5.31-mock"
  exit 0
fi
TRACE_DIR="%1"
echo "$PWD" > "$TRACE_DIR/agy_pwd.txt"
printf '%s\n' "$@" > "$TRACE_DIR/agy_args.txt"
if [ -n "$AGY_MOCK_SLEEP" ]; then
  sleep 10
  exit 0
fi
for arg in "$@"; do
  if [ "$arg" = "--sandbox" ]; then
    echo '{"summary":"Mock agy slice","segments":[{"orientation":"vertical","coord":40,"start":0,"end":100}]}'
    exit 0
  fi
done
if [ -f "./context.png" ]; then
  echo "yes" > "$TRACE_DIR/agy_saw_context.txt"
fi
python3 -c '
import struct, zlib
w, h = 96, 96
row = b"\x00" + (b"\x7a\xa2\xf7\xff" * w)
raw = row * h
def chunk(tag, data):
    return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data) & 0xffffffff)
png = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0)) + chunk(b"IDAT", zlib.compress(raw)) + chunk(b"IEND", b"")
with open("output.png", "wb") as f:
    f.write(png)
'
echo "Generated ./output.png"
)SH")
                                  .arg(traceDir);
    QVERIFY(writeExecutableScript(binDir.filePath(QStringLiteral("agy")), agyScript));

    // Mock `claude` script: asserts read-only `--tools Read --permission-mode dontAsk --strict-mcp-config --output-format text`, returns either SVG/JSON or malformed output.
    const QString claudeScript = QStringLiteral(R"SH(#!/bin/sh
if [ "$1" = "--version" ]; then
  echo "2.1.348-mock"
  exit 0
fi
TRACE_DIR="%1"
printf '%s\n' "$@" > "$TRACE_DIR/claude_args.txt"
if [ "$CLAUDE_MOCK_MODE" = "malformed" ]; then
  echo "This is plain text without any SVG markup."
  exit 0
fi
if [ "$CLAUDE_MOCK_MODE" = "svg" ]; then
  echo 'Here is your SVG:'
  echo '<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 120 44" width="120" height="44"><rect width="120" height="44" rx="8" fill="#7aa2f7"/></svg>'
  exit 0
fi
echo '```json'
echo '{"summary":"Mock Claude slice","segments":[{"orientation":"horizontal","coord":20,"start":0,"end":100}]}'
echo '```'
)SH")
                                     .arg(traceDir);
    QVERIFY(writeExecutableScript(binDir.filePath(QStringLiteral("claude")), claudeScript));

    // Mock `codex` script: asserts `exec --sandbox read-only` and `-i <context.png>`.
    const QString codexScript = QStringLiteral(R"SH(#!/bin/sh
if [ "$1" = "--version" ]; then
  echo "codex-cli 0.178.0-mock"
  exit 0
fi
TRACE_DIR="%1"
printf '%s\n' "$@" > "$TRACE_DIR/codex_args.txt"
echo '{"summary":"Mock Codex slice","segments":[{"orientation":"vertical","coord":50,"start":0,"end":100}]}'
)SH")
                                    .arg(traceDir);
    QVERIFY(writeExecutableScript(binDir.filePath(QStringLiteral("codex")), codexScript));

    const QByteArray newPath = binDir.path().toUtf8() + ":" + qgetenv("PATH");
    ScopedEnvVar pathGuard("PATH", newPath);

    AppConfig cfg;
    cfg.secrets.geminiApiKey = QStringLiteral("super-secret-gemini-key-should-never-appear");

    // 1. Test `agy` Raster Fill isolation + scaling + unconditional temp dir cleanup.
    AiProviderInfo agyProvider{
        QStringLiteral("agy"), QStringLiteral("Antigravity"), QStringLiteral("agy"),
        QStringLiteral("Installed via Omarchy"), true, true, true, true,
        QString(), QString(),
    };

    ChunkFillRequest fillReq;
    fillReq.targetChunkId = -1;
    fillReq.canvasRect = QRect(0, 0, 120, 44);
    fillReq.userPrompt = QStringLiteral("Generate primary CTA button");
    fillReq.contextImage = QImage(200, 100, QImage::Format_ARGB32_Premultiplied);
    fillReq.contextImage.fill(QColor(26, 27, 38));
    fillReq.binaryMask = QImage(120, 44, QImage::Format_Grayscale8);
    fillReq.binaryMask.fill(255);
    fillReq.sampledHexPalette = {QStringLiteral("#1a1b26"), QStringLiteral("#7aa2f7")};

    {
        ChunkFillWorker worker;
        QSignalSpy finishedSpy(&worker, &ChunkFillWorker::finished);
        QSignalSpy failedSpy(&worker, &ChunkFillWorker::failed);
        worker.start(fillReq, agyProvider, cfg);
        QVERIFY(worker.isRunning());
        QVERIFY(finishedSpy.wait(5000));
        QCOMPARE(failedSpy.count(), 0);
        QCOMPARE(finishedSpy.count(), 1);
        QVERIFY(!worker.isRunning());

        const ChunkFillResult res = finishedSpy.takeFirst().at(0).value<ChunkFillResult>();
        QCOMPARE(res.generatedImage.size(), QSize(120, 44));
        QVERIFY(!res.usedSvgMode);
    }

    QFile pwdFile(traceDir + QStringLiteral("/agy_pwd.txt"));
    QVERIFY(pwdFile.open(QIODevice::ReadOnly));
    const QString jobDir = QString::fromUtf8(pwdFile.readAll()).trimmed();
    QVERIFY2(jobDir.startsWith(QStringLiteral("/tmp/omarchy-decoupage-job-")), qPrintable(jobDir));
    QVERIFY2(!QFileInfo::exists(jobDir), "Temp job directory must be deleted after completion");

    QFile argsFile(traceDir + QStringLiteral("/agy_args.txt"));
    QVERIFY(argsFile.open(QIODevice::ReadOnly));
    const QString agyArgs = QString::fromUtf8(argsFile.readAll());
    QVERIFY(agyArgs.contains(QStringLiteral("--mode\nauto")));
    QVERIFY(QFileInfo::exists(traceDir + QStringLiteral("/agy_saw_context.txt")));

    // 2. Test agy Raster Fill sub-region compositing with baseChunkImage preserves outside pixels.
    {
        QFile::remove(traceDir + QStringLiteral("/agy_pwd.txt"));
        ChunkFillRequest subReq = fillReq;
        subReq.targetChunkId = 42;
        subReq.baseChunkImage = makeTestHeaderChunk(QSize(300, 60));
        subReq.localSubRect = QRect(100, 10, 40, 40);
        subReq.canvasRect = QRect(100, 10, 40, 40);

        ChunkFillWorker worker;
        QSignalSpy finishedSpy(&worker, &ChunkFillWorker::finished);
        QSignalSpy failedSpy(&worker, &ChunkFillWorker::failed);
        worker.start(subReq, agyProvider, cfg);
        QVERIFY(finishedSpy.wait(5000));
        QCOMPARE(failedSpy.count(), 0);
        const ChunkFillResult subRes = finishedSpy.takeFirst().at(0).value<ChunkFillResult>();
        QCOMPARE(subRes.targetChunkId, 42);
        QCOMPARE(subRes.generatedImage.size(), QSize(300, 60));
        for (int y = 0; y < subReq.baseChunkImage.height(); ++y) {
            for (int x = 0; x < subReq.baseChunkImage.width(); ++x) {
                if (!subReq.localSubRect.contains(x, y)) {
                    QCOMPARE(subRes.generatedImage.pixel(x, y), subReq.baseChunkImage.pixel(x, y));
                }
            }
        }
    }

    // 3. Test cancel() on `agy` Raster Fill deletes temp dir unconditionally and suppresses spurious signals.
    {
        QFile::remove(traceDir + QStringLiteral("/agy_pwd.txt"));
        ScopedEnvVar sleepGuard("AGY_MOCK_SLEEP", QByteArray("1"));
        ChunkFillWorker worker;
        QSignalSpy finishedSpy(&worker, &ChunkFillWorker::finished);
        QSignalSpy failedSpy(&worker, &ChunkFillWorker::failed);
        worker.start(fillReq, agyProvider, cfg);
        QVERIFY(worker.isRunning());

        // Wait for child process to write fresh agy_pwd.txt before cancelling.
        QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(traceDir + QStringLiteral("/agy_pwd.txt")), 3000);
        QTest::qWait(50);

        worker.cancel();
        QVERIFY(!worker.isRunning());
        QTest::qWait(50);
        QCOMPARE(finishedSpy.count(), 0);
        QCOMPARE(failedSpy.count(), 0);

        QFile cancelPwdFile(traceDir + QStringLiteral("/agy_pwd.txt"));
        QVERIFY(cancelPwdFile.open(QIODevice::ReadOnly));
        const QString cancelledJobDir = QString::fromUtf8(cancelPwdFile.readAll()).trimmed();
        QVERIFY(!QFileInfo::exists(cancelledJobDir));
    }

    // 3. Test `claude` AutoSlicer strictly read-only (`--tools Read --permission-mode dontAsk --strict-mcp-config`) + `./context.png` prompt.
    AiProviderInfo claudeProvider{
        QStringLiteral("claude"), QStringLiteral("Claude"), QStringLiteral("claude"),
        QStringLiteral("Signed in"), true, true, false, true,
        QString(), QString(),
    };
    {
        AutoSlicerWorker slicer;
        QSignalSpy finishedSpy(&slicer, &AutoSlicerWorker::finished);
        QSignalSpy failedSpy(&slicer, &AutoSlicerWorker::failed);
        QImage src(100, 100, QImage::Format_ARGB32);
        src.fill(Qt::black);
        slicer.start(src, claudeProvider, cfg);
        QVERIFY(finishedSpy.wait(5000));
        QCOMPARE(failedSpy.count(), 0);
        const AutoSliceProposal prop = finishedSpy.takeFirst().at(0).value<AutoSliceProposal>();
        QCOMPARE(prop.segments.size(), 1);
        QCOMPARE(prop.segments.first().coord, 20);
    }

    QFile claudeArgsFile(traceDir + QStringLiteral("/claude_args.txt"));
    QVERIFY(claudeArgsFile.open(QIODevice::ReadOnly));
    const QStringList claudeArgs =
        QString::fromUtf8(claudeArgsFile.readAll()).split(QLatin1Char('\n'));
    QVERIFY(claudeArgs.contains(QStringLiteral("-p")));
    QVERIFY(claudeArgs.contains(QStringLiteral("--tools")));
    const int toolsIdx = claudeArgs.indexOf(QStringLiteral("--tools"));
    QVERIFY(toolsIdx >= 0 && toolsIdx + 1 < claudeArgs.size());
    QCOMPARE(claudeArgs.at(toolsIdx + 1), QStringLiteral("Read"));
    const int permIdx = claudeArgs.indexOf(QStringLiteral("--permission-mode"));
    QVERIFY(permIdx >= 0 && permIdx + 1 < claudeArgs.size());
    QCOMPARE(claudeArgs.at(permIdx + 1), QStringLiteral("dontAsk"));
    QVERIFY(claudeArgs.contains(QStringLiteral("--strict-mcp-config")));
    QVERIFY(!claudeArgs.contains(QStringLiteral("--dangerously-skip-permissions")));
    QVERIFY(claudeArgs.join(QLatin1Char(' ')).contains(QStringLiteral("./context.png")));

    // 4. Test malformed SVG response emits failed() cleanly (Review Focus #5).
    {
        ScopedEnvVar malformedGuard("CLAUDE_MOCK_MODE", QByteArray("malformed"));
        ChunkFillWorker worker;
        QSignalSpy finishedSpy(&worker, &ChunkFillWorker::finished);
        QSignalSpy failedSpy(&worker, &ChunkFillWorker::failed);
        worker.start(fillReq, claudeProvider, cfg);
        QVERIFY(failedSpy.wait(5000));
        QCOMPARE(finishedSpy.count(), 0);
    }

    // 5. Test `codex` AutoSlicer strictly read-only (`exec --sandbox read-only -i ...`).
    AiProviderInfo codexProvider{
        QStringLiteral("codex"), QStringLiteral("Codex"), QStringLiteral("codex"),
        QStringLiteral("Signed in"), true, true, false, true,
        QString(), QString(),
    };
    {
        AutoSlicerWorker slicer;
        QSignalSpy finishedSpy(&slicer, &AutoSlicerWorker::finished);
        QSignalSpy failedSpy(&slicer, &AutoSlicerWorker::failed);
        QImage src(100, 100, QImage::Format_ARGB32);
        src.fill(Qt::black);
        slicer.start(src, codexProvider, cfg);
        QVERIFY(finishedSpy.wait(5000));
        QCOMPARE(failedSpy.count(), 0);
    }

    QFile codexArgsFile(traceDir + QStringLiteral("/codex_args.txt"));
    QVERIFY(codexArgsFile.open(QIODevice::ReadOnly));
    const QStringList codexArgs =
        QString::fromUtf8(codexArgsFile.readAll()).split(QLatin1Char('\n'));
    QVERIFY(codexArgs.contains(QStringLiteral("exec")));
    QVERIFY(codexArgs.contains(QStringLiteral("--sandbox")));
    const int sandboxIdx = codexArgs.indexOf(QStringLiteral("--sandbox"));
    QVERIFY(sandboxIdx >= 0 && sandboxIdx + 1 < codexArgs.size());
    QCOMPARE(codexArgs.at(sandboxIdx + 1), QStringLiteral("read-only"));
    QVERIFY(codexArgs.contains(QStringLiteral("-i")));

    // 6. Test ProviderRegistry::testProviderAsync emits providerTested without exposing API keys.
    {
        ProviderRegistry reg;
        QSignalSpy testedSpy(&reg, &ProviderRegistry::providerTested);
        reg.testProviderAsync(agyProvider, cfg);
        QVERIFY(testedSpy.wait(5000));
        const QList<QVariant> args = testedSpy.takeFirst();
        QCOMPARE(args.at(0).toString(), QStringLiteral("agy"));
        QCOMPARE(args.at(1).toBool(), true);
        QVERIFY(!args.at(2).toString().contains(cfg.secrets.geminiApiKey));

        AppConfig noKeyCfg;
        AiProviderInfo gemProvider{
            QStringLiteral("gemini"), QStringLiteral("Google Gemini"), QStringLiteral("gemini"),
            QStringLiteral("API key not configured"), false, true, true, true,
            QStringLiteral("https://generativelanguage.googleapis.com/v1beta"),
            QStringLiteral("gemini-4-hydrogen"),
        };
        reg.testProviderAsync(gemProvider, noKeyCfg);
        QVERIFY(testedSpy.wait(5000));
        const QList<QVariant> gemArgs = testedSpy.takeFirst();
        QCOMPARE(gemArgs.at(0).toString(), QStringLiteral("gemini"));
        QCOMPARE(gemArgs.at(1).toBool(), false);
    }

    // 7. Test `agy` AutoSlicer strictly read-only (`--sandbox`, NOT `--mode auto`) and temp dir cleanup.
    {
        QFile::remove(traceDir + QStringLiteral("/agy_pwd.txt"));
        AutoSlicerWorker slicer;
        QSignalSpy finishedSpy(&slicer, &AutoSlicerWorker::finished);
        QSignalSpy failedSpy(&slicer, &AutoSlicerWorker::failed);
        QImage src(100, 100, QImage::Format_ARGB32);
        src.fill(Qt::black);
        slicer.start(src, agyProvider, cfg);
        QVERIFY(finishedSpy.wait(5000));
        QCOMPARE(failedSpy.count(), 0);
        const AutoSliceProposal prop = finishedSpy.takeFirst().at(0).value<AutoSliceProposal>();
        QCOMPARE(prop.segments.size(), 1);
        QCOMPARE(prop.segments.first().coord, 40);

        QFile agySliceArgs(traceDir + QStringLiteral("/agy_args.txt"));
        QVERIFY(agySliceArgs.open(QIODevice::ReadOnly));
        const QStringList argsList =
            QString::fromUtf8(agySliceArgs.readAll()).split(QLatin1Char('\n'));
        QVERIFY(argsList.contains(QStringLiteral("--sandbox")));
        QVERIFY(!argsList.contains(QStringLiteral("--mode")));

        QFile slicePwdFile(traceDir + QStringLiteral("/agy_pwd.txt"));
        QVERIFY(slicePwdFile.open(QIODevice::ReadOnly));
        const QString sliceDir = QString::fromUtf8(slicePwdFile.readAll()).trimmed();
        QVERIFY(!QFileInfo::exists(sliceDir));
    }

    // 8. Test `claude` valid SVG Fill renders to exact 120x44 with usedSvgMode=true and references ./context.png & ./mask.png.
    {
        QFile::remove(traceDir + QStringLiteral("/claude_args.txt"));
        ScopedEnvVar svgGuard("CLAUDE_MOCK_MODE", QByteArray("svg"));
        ChunkFillWorker worker;
        QSignalSpy finishedSpy(&worker, &ChunkFillWorker::finished);
        QSignalSpy failedSpy(&worker, &ChunkFillWorker::failed);
        worker.start(fillReq, claudeProvider, cfg);
        QVERIFY(finishedSpy.wait(5000));
        QCOMPARE(failedSpy.count(), 0);
        const ChunkFillResult res = finishedSpy.takeFirst().at(0).value<ChunkFillResult>();
        QVERIFY(res.usedSvgMode);
        QCOMPARE(res.generatedImage.size(), QSize(120, 44));

        QFile svgArgsFile(traceDir + QStringLiteral("/claude_args.txt"));
        QVERIFY(svgArgsFile.open(QIODevice::ReadOnly));
        const QString svgArgsStr = QString::fromUtf8(svgArgsFile.readAll());
        QVERIFY(svgArgsStr.contains(QStringLiteral("--tools\nRead\n")));
        QVERIFY(svgArgsStr.contains(QStringLiteral("--permission-mode\ndontAsk\n")));
        QVERIFY(svgArgsStr.contains(QStringLiteral("--strict-mcp-config\n")));
        QVERIFY(svgArgsStr.contains(QStringLiteral("./context.png")));
        QVERIFY(svgArgsStr.contains(QStringLiteral("./mask.png")));
    }
}

void TestAiProviders::testRefreshAsyncAndHttpLoopbackSecurity()
{
    QTemporaryDir binDir;
    QVERIFY(binDir.isValid());

    const QString omarchyScript = QStringLiteral(R"SH(#!/bin/sh
if [ "$1" = "agent" ] && [ "$2" = "account" ] && [ "$3" = "list" ]; then
  echo '[{"provider":"claude","name":"Claude","accounts":[{"id":"main","active":true,"signedIn":true,"plan":"Max 20x"}]},{"provider":"grok","name":"Grok","accounts":[{"id":"main","active":true,"signedIn":false}]}]'
  exit 0
fi
if [ "$1" = "models" ] && [ "$2" = "status" ]; then
  echo '{"models":{"qwen-vl-local":{"running":true,"port":11434,"modality":"vision"}}}'
  exit 0
fi
exit 1
)SH");
    QVERIFY(writeExecutableScript(binDir.filePath(QStringLiteral("omarchy")), omarchyScript));
    QVERIFY(writeExecutableScript(binDir.filePath(QStringLiteral("claude")), QStringLiteral("#!/bin/sh\necho 2.1.0\n")));
    QVERIFY(writeExecutableScript(binDir.filePath(QStringLiteral("agy")), QStringLiteral("#!/bin/sh\necho 1.5.0\n")));

    {
        ScopedEnvVar pathGuard("PATH", binDir.path().toUtf8());
        ProviderRegistry reg;
        AppConfig cfg;
        cfg.secrets.geminiApiKey = QStringLiteral("secret-gem-key-xyz-987");

        QSignalSpy spy(&reg, &ProviderRegistry::providersUpdated);
        reg.refreshAsync(cfg);
        QVERIFY(spy.wait(5000));
        QCOMPARE(spy.count(), 1);

        const QVector<AiProviderInfo> list = reg.providers();
        auto findId = [&](const QString& id) -> std::optional<AiProviderInfo> {
            for (const AiProviderInfo& p : list) {
                if (p.id == id) {
                    return p;
                }
            }
            return std::nullopt;
        };

        QVERIFY(findId(QStringLiteral("claude"))->available);
        QVERIFY(!findId(QStringLiteral("grok"))->available);
        QVERIFY(findId(QStringLiteral("agy"))->available);
        QCOMPARE(findId(QStringLiteral("agy"))->statusLabel, QStringLiteral("Installed via Omarchy"));
        QVERIFY(findId(QStringLiteral("omarchy-model:qwen-vl-local"))->available);
        QVERIFY(findId(QStringLiteral("gemini"))->available);
        // API key must never appear in statusLabel.
        QVERIFY(!findId(QStringLiteral("gemini"))->statusLabel.contains(cfg.secrets.geminiApiKey));
    }

    // Missing `omarchy` binary still emits providersUpdated cleanly with agy & API key providers.
    {
        QTemporaryDir emptyBin;
        QVERIFY(emptyBin.isValid());
        QVERIFY(writeExecutableScript(emptyBin.filePath(QStringLiteral("agy")), QStringLiteral("#!/bin/sh\necho 1.5.0\n")));
        ScopedEnvVar pathGuard("PATH", emptyBin.path().toUtf8());

        ProviderRegistry reg;
        AppConfig cfg;
        QSignalSpy spy(&reg, &ProviderRegistry::providersUpdated);
        reg.refreshAsync(cfg);
        QVERIFY(spy.wait(5000));
        QCOMPARE(spy.count(), 1);
        QVERIFY(reg.resolveAutoSlicer(cfg).has_value());
        QCOMPARE(reg.resolveAutoSlicer(cfg)->id, QStringLiteral("agy"));
    }

    // Local loopback QTcpServer verifying Gemini Nano Banana headers (x-goog-api-key, no ?key=),
    // responseModalities: ["IMAGE"], exact resizing, and secret redaction on HTTP 401 errors.
    QTcpServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost, 0));

    QByteArray lastHttpRequest;
    bool returnError = false;
    const QString secretKey = QStringLiteral("gem-loopback-secret-42");

    QObject::connect(&server, &QTcpServer::newConnection, &server, [&]() {
        QTcpSocket* sock = server.nextPendingConnection();
        auto buffer = std::make_shared<QByteArray>();
        QObject::connect(sock, &QTcpSocket::readyRead, sock, [&, sock, buffer]() {
            buffer->append(sock->readAll());
            const int headerEnd = buffer->indexOf("\r\n\r\n");
            if (headerEnd < 0) {
                return;
            }
            const QByteArray headers = buffer->left(headerEnd);
            int contentLength = 0;
            for (const QByteArray& line : headers.split('\n')) {
                if (line.toLower().startsWith("content-length:")) {
                    contentLength = line.mid(15).trimmed().toInt();
                }
            }
            if (buffer->size() < headerEnd + 4 + contentLength) {
                return;
            }

            lastHttpRequest = *buffer;
            QByteArray respBody;
            QByteArray statusLine;
            if (returnError) {
                statusLine = "HTTP/1.1 401 Unauthorized\r\n";
                respBody = QStringLiteral("{\"error\":{\"message\":\"Invalid key %1\"}}")
                               .arg(secretKey)
                               .toUtf8();
            } else {
                QImage patch(64, 64, QImage::Format_ARGB32);
                patch.fill(QColor(122, 162, 247));
                QByteArray pngBytes;
                QBuffer buf(&pngBytes);
                buf.open(QIODevice::WriteOnly);
                patch.save(&buf, "PNG");

                QJsonObject inlineObj{
                    {QStringLiteral("mimeType"), QStringLiteral("image/png")},
                    {QStringLiteral("data"), QString::fromLatin1(pngBytes.toBase64())},
                };
                QJsonObject respJson{
                    {QStringLiteral("candidates"),
                     QJsonArray{QJsonObject{
                         {QStringLiteral("content"),
                          QJsonObject{{QStringLiteral("parts"),
                                       QJsonArray{QJsonObject{{QStringLiteral("inlineData"), inlineObj}}}}}},
                     }}},
                };
                statusLine = "HTTP/1.1 200 OK\r\n";
                respBody = QJsonDocument(respJson).toJson(QJsonDocument::Compact);
            }

            const QByteArray httpResp = statusLine
                + "Content-Type: application/json\r\n"
                + "Connection: close\r\n"
                + "Content-Length: " + QByteArray::number(respBody.size()) + "\r\n\r\n"
                + respBody;
            sock->write(httpResp);
            sock->disconnectFromHost();
        });
    });

    AppConfig httpCfg;
    httpCfg.secrets.geminiApiKey = secretKey;
    const QString endpoint = QStringLiteral("http://127.0.0.1:%1/v1beta").arg(server.serverPort());
    AiProviderInfo gemLocal{
        QStringLiteral("gemini"), QStringLiteral("Google Gemini"), QStringLiteral("gemini"),
        QStringLiteral("API key configured"), true, true, true, true,
        endpoint, httpCfg.geminiImageModel,
    };

    ChunkFillRequest req;
    req.canvasRect = QRect(0, 0, 120, 44);
    req.userPrompt = QStringLiteral("Nano banana button");
    req.contextImage = QImage(100, 100, QImage::Format_ARGB32);
    req.contextImage.fill(QColor(26, 27, 38));

    {
        ChunkFillWorker worker;
        QSignalSpy finishedSpy(&worker, &ChunkFillWorker::finished);
        QSignalSpy failedSpy(&worker, &ChunkFillWorker::failed);
        worker.start(req, gemLocal, httpCfg);
        QVERIFY(finishedSpy.wait(5000));
        QCOMPARE(failedSpy.count(), 0);

        const ChunkFillResult res = finishedSpy.takeFirst().at(0).value<ChunkFillResult>();
        QCOMPARE(res.generatedImage.size(), QSize(120, 44));
        QVERIFY(!res.usedSvgMode);

        // Verify x-goog-api-key header was used and key is NOT in URL query string.
        const QString reqStr = QString::fromUtf8(lastHttpRequest);
        QVERIFY(!reqStr.contains(QStringLiteral("?key=")));
        QVERIFY(reqStr.toLower().contains(QStringLiteral("x-goog-api-key: ") + secretKey));
        QVERIFY(reqStr.contains(QStringLiteral("\"responseModalities\":[\"IMAGE\"]")));
    }

    // Verify 401 error redacts API key from failed() and providerTested() signals.
    returnError = true;
    {
        ChunkFillWorker worker;
        QSignalSpy failedSpy(&worker, &ChunkFillWorker::failed);
        worker.start(req, gemLocal, httpCfg);
        QVERIFY(failedSpy.wait(5000));
        const QString errMsg = failedSpy.takeFirst().at(0).toString();
        QVERIFY(!errMsg.contains(secretKey));
        QVERIFY(errMsg.contains(QStringLiteral("[REDACTED]")));

        ProviderRegistry reg;
        QSignalSpy testedSpy(&reg, &ProviderRegistry::providerTested);
        reg.testProviderAsync(gemLocal, httpCfg);
        QVERIFY(testedSpy.wait(5000));
        const QList<QVariant> args = testedSpy.takeFirst();
        QCOMPARE(args.at(1).toBool(), false);
        QVERIFY(!args.at(2).toString().contains(secretKey));
    }
}

void TestAiProviders::testGenerationTokensPreventStaleQueuedCallbacks()
{
    QTemporaryDir binDir;
    QVERIFY(binDir.isValid());

    // Note: intentionally no `omarchy` executable in binDir so refreshAsync() queues singleShot(0).
    QVERIFY(writeExecutableScript(
        binDir.filePath(QStringLiteral("claude")),
        QStringLiteral(
            "#!/bin/sh\n"
            "if [ \"$1\" = \"--version\" ]; then echo \"2.1.0-mock\"; exit 0; fi\n"
            "if [ \"$CLAUDE_GEN_MODE\" = \"svg\" ]; then\n"
            "  echo '<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 60 30\" width=\"60\" height=\"30\"><rect width=\"60\" height=\"30\" fill=\"#7aa2f7\"/></svg>'\n"
            "  exit 0\n"
            "fi\n"
            "echo '{\"summary\":\"Gen2 slice\",\"segments\":[{\"orientation\":\"horizontal\",\"coord\":25,\"start\":0,\"end\":100}]}'\n")));
    QVERIFY(writeExecutableScript(
        binDir.filePath(QStringLiteral("agy")),
        QStringLiteral("#!/bin/sh\necho \"1.5.31-mock\"\n")));

    ScopedEnvVar pathGuard("PATH", binDir.path().toUtf8());
    AppConfig cfg;

    AiProviderInfo claudeProvider{
        QStringLiteral("claude"), QStringLiteral("Claude"), QStringLiteral("claude"),
        QStringLiteral("Signed in"), true, true, false, true,
        QString(), QString(),
    };
    AiProviderInfo agyProvider{
        QStringLiteral("agy"), QStringLiteral("Antigravity"), QStringLiteral("agy"),
        QStringLiteral("Installed via Omarchy"), true, true, true, true,
        QString(), QString(),
    };
    AiProviderInfo gemNoKeyProvider{
        QStringLiteral("gemini"), QStringLiteral("Google Gemini"), QStringLiteral("gemini"),
        QStringLiteral("API key not configured"), false, true, true, true,
        QStringLiteral("https://generativelanguage.googleapis.com/v1beta"),
        QStringLiteral("gemini-4-hydrogen"),
    };

    // 1. AutoSlicerWorker: failing start() followed synchronously by valid start() never fires stale failed().
    {
        AutoSlicerWorker slicer;
        QSignalSpy finishedSpy(&slicer, &AutoSlicerWorker::finished);
        QSignalSpy failedSpy(&slicer, &AutoSlicerWorker::failed);

        slicer.start(QImage(), claudeProvider, cfg); // queues emitFailureAsync singleShot(0)
        QImage validImg(100, 100, QImage::Format_ARGB32);
        validImg.fill(Qt::black);
        slicer.start(validImg, claudeProvider, cfg); // cancels job 1 -> increments generation

        QVERIFY(finishedSpy.wait(5000));
        QTest::qWait(50);
        QCOMPARE(failedSpy.count(), 0);
        QCOMPARE(finishedSpy.count(), 1);
    }

    // 2. ChunkFillWorker: failing start() followed synchronously by valid start() never fires stale failed().
    {
        ScopedEnvVar svgMode("CLAUDE_GEN_MODE", QByteArray("svg"));
        ChunkFillWorker worker;
        QSignalSpy finishedSpy(&worker, &ChunkFillWorker::finished);
        QSignalSpy failedSpy(&worker, &ChunkFillWorker::failed);

        ChunkFillRequest invalidReq;
        invalidReq.canvasRect = QRect(); // invalid target size -> queues emitFailureAsync singleShot(0)
        worker.start(invalidReq, claudeProvider, cfg);

        ChunkFillRequest validReq;
        validReq.canvasRect = QRect(0, 0, 60, 30);
        validReq.userPrompt = QStringLiteral("Blue badge");
        worker.start(validReq, claudeProvider, cfg); // cancels job 1 -> increments generation

        QVERIFY(finishedSpy.wait(5000));
        QTest::qWait(50);
        QCOMPARE(failedSpy.count(), 0);
        QCOMPARE(finishedSpy.count(), 1);
        const ChunkFillResult res = finishedSpy.takeFirst().at(0).value<ChunkFillResult>();
        QCOMPARE(res.generatedImage.size(), QSize(60, 30));
    }

    // 3. ProviderRegistry: refreshAsync() (missing omarchy -> singleShot(0)) followed synchronously
    //    by setProvidersForTest() never overwrites mock providers or fires stale providersUpdated().
    {
        ProviderRegistry reg;
        QSignalSpy updatedSpy(&reg, &ProviderRegistry::providersUpdated);

        reg.refreshAsync(cfg); // queues singleShot(0)
        const QVector<AiProviderInfo> mockProviders = {claudeProvider};
        reg.setProvidersForTest(mockProviders); // cancels refresh probes -> increments refreshGeneration

        QTest::qWait(50);
        QCOMPARE(updatedSpy.count(), 1);
        QCOMPARE(reg.providers(), mockProviders);
    }

    // 4. ProviderRegistry: failing testProviderAsync() followed synchronously by second testProviderAsync()
    //    never emits stale providerTested() from the first call.
    {
        ProviderRegistry reg;
        QSignalSpy testedSpy(&reg, &ProviderRegistry::providerTested);

        reg.testProviderAsync(gemNoKeyProvider, cfg); // queues failAsync singleShot(0)
        reg.testProviderAsync(agyProvider, cfg);      // cancels test 1 -> increments testGeneration

        QVERIFY(testedSpy.wait(5000));
        QTest::qWait(50);
        QCOMPARE(testedSpy.count(), 1);
        const QList<QVariant> args = testedSpy.takeFirst();
        QCOMPARE(args.at(0).toString(), QStringLiteral("agy"));
        QCOMPARE(args.at(1).toBool(), true);
    }
}

void TestAiProviders::testOpenAiChatCompletionsUsesGpt4oAndTestProbeTimeout()
{
    QTcpServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost, 0));

    QList<QByteArray> capturedBodies;
    bool svgMode = false;

    QObject::connect(&server, &QTcpServer::newConnection, &server, [&]() {
        QTcpSocket* sock = server.nextPendingConnection();
        auto buffer = std::make_shared<QByteArray>();
        QObject::connect(sock, &QTcpSocket::readyRead, sock, [&, sock, buffer]() {
            buffer->append(sock->readAll());
            const int headerEnd = buffer->indexOf("\r\n\r\n");
            if (headerEnd < 0) {
                return;
            }
            const QByteArray headers = buffer->left(headerEnd);
            int contentLength = 0;
            for (const QByteArray& line : headers.split('\n')) {
                if (line.toLower().startsWith("content-length:")) {
                    contentLength = line.mid(15).trimmed().toInt();
                }
            }
            if (buffer->size() < headerEnd + 4 + contentLength) {
                return;
            }
            const QByteArray body = buffer->mid(headerEnd + 4, contentLength);
            capturedBodies.push_back(body);

            const QString contentText = svgMode
                ? QStringLiteral("<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 80 40\" width=\"80\" height=\"40\"><rect width=\"80\" height=\"40\" fill=\"#7aa2f7\"/></svg>")
                : QStringLiteral("{\"summary\":\"OAI slice\",\"segments\":[{\"orientation\":\"horizontal\",\"coord\":30,\"start\":0,\"end\":100}]}");

            const QJsonObject respJson{
                {QStringLiteral("choices"),
                 QJsonArray{QJsonObject{{QStringLiteral("message"),
                                         QJsonObject{{QStringLiteral("content"), contentText}}}}}},
            };
            const QByteArray respBody = QJsonDocument(respJson).toJson(QJsonDocument::Compact);
            const QByteArray httpResp = "HTTP/1.1 200 OK\r\n"
                                        "Content-Type: application/json\r\n"
                                        "Connection: close\r\n"
                                        "Content-Length: "
                + QByteArray::number(respBody.size()) + "\r\n\r\n" + respBody;
            sock->write(httpResp);
            sock->disconnectFromHost();
        });
    });

    AppConfig cfg;
    cfg.secrets.openaiApiKey = QStringLiteral("sk-test-openai-loopback");
    cfg.openaiImageModel = QStringLiteral("gpt-image-1");

    const QString endpoint = QStringLiteral("http://127.0.0.1:%1/v1").arg(server.serverPort());
    AiProviderInfo openAiProvider{
        QStringLiteral("openai"), QStringLiteral("OpenAI"), QStringLiteral("openai"),
        QStringLiteral("API key configured"), true, true, true, true,
        endpoint, cfg.openaiImageModel,
    };

    // 1. AutoSlicerWorker with OpenAI must send "model":"gpt-4o" (never "gpt-image-1").
    {
        AutoSlicerWorker slicer;
        QSignalSpy finishedSpy(&slicer, &AutoSlicerWorker::finished);
        QSignalSpy failedSpy(&slicer, &AutoSlicerWorker::failed);
        QImage src(100, 100, QImage::Format_ARGB32);
        src.fill(Qt::black);
        slicer.start(src, openAiProvider, cfg);
        QVERIFY(finishedSpy.wait(5000));
        QCOMPARE(failedSpy.count(), 0);
        QCOMPARE(capturedBodies.size(), 1);
        const QJsonObject reqObj = QJsonDocument::fromJson(capturedBodies.last()).object();
        QCOMPARE(reqObj.value(QStringLiteral("model")).toString(), QStringLiteral("gpt-4o"));
    }

    // 2. ChunkFillWorker SVG chat-completions path with OpenAI must also send "model":"gpt-4o".
    {
        svgMode = true;
        AiProviderInfo openAiSvgOnly = openAiProvider;
        openAiSvgOnly.supportsRasterFill = false;

        ChunkFillRequest req;
        req.canvasRect = QRect(0, 0, 80, 40);
        req.userPrompt = QStringLiteral("Blue pill");
        req.contextImage = QImage(100, 100, QImage::Format_ARGB32);
        req.contextImage.fill(Qt::black);

        ChunkFillWorker worker;
        QSignalSpy finishedSpy(&worker, &ChunkFillWorker::finished);
        QSignalSpy failedSpy(&worker, &ChunkFillWorker::failed);
        worker.start(req, openAiSvgOnly, cfg);
        QVERIFY(finishedSpy.wait(5000));
        QCOMPARE(failedSpy.count(), 0);
        QCOMPARE(capturedBodies.size(), 2);
        const QJsonObject reqObj = QJsonDocument::fromJson(capturedBodies.last()).object();
        QCOMPARE(reqObj.value(QStringLiteral("model")).toString(), QStringLiteral("gpt-4o"));
    }

    // 3. Hanging CLI probe triggers testProviderAsync timeout cleanly.
    QTemporaryDir binDir;
    QVERIFY(binDir.isValid());
    QVERIFY(writeExecutableScript(binDir.filePath(QStringLiteral("claude")),
                                  QStringLiteral("#!/bin/sh\nexec sleep 10\n")));
    ScopedEnvVar pathGuard("PATH", binDir.path().toUtf8() + ":" + qgetenv("PATH"));

    ProviderRegistry reg;
    reg.setTestTimeoutMsForTest(120);
    AiProviderInfo hangingClaude{
        QStringLiteral("claude"), QStringLiteral("Claude"), QStringLiteral("claude"),
        QStringLiteral("Signed in"), true, true, false, true,
        QString(), QString(),
    };
    QSignalSpy testedSpy(&reg, &ProviderRegistry::providerTested);
    reg.testProviderAsync(hangingClaude, cfg);
    QVERIFY(testedSpy.wait(3000));
    QCOMPARE(testedSpy.count(), 1);
    const QList<QVariant> res = testedSpy.takeFirst();
    QCOMPARE(res.at(0).toString(), QStringLiteral("claude"));
    QCOMPARE(res.at(1).toBool(), false);
    QVERIFY(res.at(2).toString().contains(QStringLiteral("Timed out")));
}

QTEST_MAIN(TestAiProviders)
#include "test_ai_providers.moc"
