#include "ai/ProviderRegistry.h"

#include "ai/AiHelpers.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QProcess>
#include <QStandardPaths>
#include <QTimer>
#include <QUrl>

namespace {

QString capitalizeFirst(const QString& value)
{
    if (value.isEmpty()) {
        return value;
    }
    return value.left(1).toUpper() + value.mid(1);
}

QVector<AiProviderInfo> buildApiKeyProviders(const AppConfig& cfg)
{
    const QString gemKey = cfg.effectiveGeminiKey();
    const QString oaiKey = cfg.effectiveOpenAiKey();
    const QString orKey = cfg.effectiveOpenRouterKey();

    QVector<AiProviderInfo> out;
    out.reserve(3);

    out.push_back(AiProviderInfo{
        QStringLiteral("gemini"),
        QStringLiteral("Google Gemini"),
        QStringLiteral("gemini"),
        gemKey.isEmpty() ? QStringLiteral("API key not configured")
                         : QStringLiteral("API key configured"),
        !gemKey.isEmpty(),
        true,
        true,
        true,
        QStringLiteral("https://generativelanguage.googleapis.com/v1beta"),
        cfg.geminiImageModel,
    });

    out.push_back(AiProviderInfo{
        QStringLiteral("openai"),
        QStringLiteral("OpenAI"),
        QStringLiteral("openai"),
        oaiKey.isEmpty() ? QStringLiteral("API key not configured")
                         : QStringLiteral("API key configured"),
        !oaiKey.isEmpty(),
        true,
        true,
        true,
        QStringLiteral("https://api.openai.com/v1"),
        cfg.openaiImageModel,
    });

    out.push_back(AiProviderInfo{
        QStringLiteral("openrouter"),
        QStringLiteral("OpenRouter"),
        QStringLiteral("openrouter"),
        orKey.isEmpty() ? QStringLiteral("API key not configured")
                        : QStringLiteral("API key configured"),
        !orKey.isEmpty(),
        true,
        false,
        true,
        QStringLiteral("https://openrouter.ai/api/v1"),
        QStringLiteral("google/gemini-2.5-flash"),
    });

    return out;
}

AiProviderInfo makeAgyProvider()
{
    return AiProviderInfo{
        QStringLiteral("agy"),
        QStringLiteral("Antigravity (agy)"),
        QStringLiteral("agy"),
        QStringLiteral("Installed via Omarchy"),
        true,
        true,
        true,
        true,
        QString(),
        QString(),
    };
}

bool isLocalRunningState(const QJsonObject& obj, const QString& endpointUrl, int port)
{
    if (obj.contains(QStringLiteral("running"))) {
        return obj.value(QStringLiteral("running")).toBool(false);
    }
    if (obj.contains(QStringLiteral("active"))) {
        return obj.value(QStringLiteral("active")).toBool(false);
    }

    QString state = obj.value(QStringLiteral("state")).toString().trimmed().toLower();
    if (state.isEmpty()) {
        state = obj.value(QStringLiteral("status")).toString().trimmed().toLower();
    }
    if (!state.isEmpty()) {
        return state == QLatin1String("running") || state == QLatin1String("active")
            || state == QLatin1String("ready") || state == QLatin1String("serving")
            || state == QLatin1String("loaded") || state == QLatin1String("online");
    }

    return !endpointUrl.isEmpty() || port > 0;
}

AiProviderInfo parseSingleLocalModel(const QString& recipeKey, const QJsonObject& obj)
{
    QString idName = obj.value(QStringLiteral("id")).toString().trimmed();
    if (idName.isEmpty()) {
        idName = obj.value(QStringLiteral("recipe")).toString().trimmed();
    }
    if (idName.isEmpty()) {
        idName = recipeKey.trimmed();
    }

    QString display = obj.value(QStringLiteral("name")).toString().trimmed();
    if (display.isEmpty()) {
        display = idName;
    }

    QString endpointUrl;
    for (const char* key : {"endpoint", "url", "base_url", "baseUrl", "api_url"}) {
        const QString val = obj.value(QLatin1String(key)).toString().trimmed();
        if (!val.isEmpty()) {
            endpointUrl = val;
            break;
        }
    }

    const int port = obj.value(QStringLiteral("port")).toInt(0);
    if (endpointUrl.isEmpty() && port > 0) {
        QString host = obj.value(QStringLiteral("host")).toString().trimmed();
        if (host.isEmpty()) {
            host = QStringLiteral("127.0.0.1");
        }
        endpointUrl = QStringLiteral("http://%1:%2").arg(host).arg(port);
    }
    while (endpointUrl.endsWith(QLatin1Char('/'))) {
        endpointUrl.chop(1);
    }

    const bool running = isLocalRunningState(obj, endpointUrl, port);

    QString modality = obj.value(QStringLiteral("modality")).toString().trimmed().toLower();
    if (modality.isEmpty()) {
        modality = obj.value(QStringLiteral("kind")).toString().trimmed().toLower();
    }
    if (modality.isEmpty()) {
        modality = obj.value(QStringLiteral("type")).toString().trimmed().toLower();
    }
    if (modality.isEmpty()) {
        modality = obj.value(QStringLiteral("task")).toString().trimmed().toLower();
    }

    bool supportsAutoSlice = obj.value(QStringLiteral("vision")).toBool(false);
    bool supportsRasterFill = obj.value(QStringLiteral("edit")).toBool(false);
    bool supportsSvgFill = false;

    const QJsonArray caps = obj.value(QStringLiteral("capabilities")).toArray();
    for (const QJsonValue& c : caps) {
        const QString cap = c.toString().trimmed().toLower();
        if (cap.contains(QLatin1String("vision")) || cap.contains(QLatin1String("vl"))) {
            supportsAutoSlice = true;
            supportsSvgFill = true;
        }
        if (cap.contains(QLatin1String("image")) || cap.contains(QLatin1String("edit"))) {
            supportsRasterFill = true;
        }
        if (cap.contains(QLatin1String("text")) || cap.contains(QLatin1String("svg"))
            || cap.contains(QLatin1String("chat"))) {
            supportsSvgFill = true;
        }
    }

    if (modality.contains(QLatin1String("image")) || modality.contains(QLatin1String("img"))
        || modality.contains(QLatin1String("diffusion"))) {
        supportsRasterFill = true;
    }
    if (modality.contains(QLatin1String("vision")) || modality.contains(QLatin1String("vl"))
        || modality.contains(QLatin1String("multimodal"))) {
        supportsAutoSlice = true;
        supportsSvgFill = true;
    }
    if (modality.contains(QLatin1String("text")) || modality.contains(QLatin1String("chat"))
        || modality.contains(QLatin1String("llm")) || modality.contains(QLatin1String("code"))) {
        supportsSvgFill = true;
    }

    if (!supportsAutoSlice && !supportsRasterFill && !supportsSvgFill) {
        const QString lowerId = idName.toLower();
        if (lowerId.contains(QLatin1String("vl")) || lowerId.contains(QLatin1String("vision"))
            || lowerId.contains(QLatin1String("llava"))) {
            supportsAutoSlice = true;
            supportsSvgFill = true;
        } else if (lowerId.contains(QLatin1String("flux")) || lowerId.contains(QLatin1String("sd"))
                   || lowerId.contains(QLatin1String("image"))) {
            supportsRasterFill = true;
        } else {
            supportsSvgFill = true;
        }
    }

    QString statusLabel;
    if (running) {
        statusLabel = endpointUrl.isEmpty()
            ? QStringLiteral("Running")
            : QStringLiteral("Running (%1)").arg(endpointUrl);
    } else {
        const QString rawState = obj.value(QStringLiteral("state")).toString().trimmed();
        statusLabel = rawState.isEmpty() ? QStringLiteral("Stopped") : capitalizeFirst(rawState);
    }

    AiProviderInfo info;
    info.id = QStringLiteral("omarchy-model:%1").arg(idName);
    info.displayName = QStringLiteral("Local (%1)").arg(display);
    info.kind = QStringLiteral("omarchy-model");
    info.statusLabel = statusLabel;
    info.available = running;
    info.supportsAutoSlice = supportsAutoSlice;
    info.supportsRasterFill = supportsRasterFill;
    info.supportsSvgFill = supportsSvgFill;
    info.endpointUrl = endpointUrl;
    info.modelName = idName;
    return info;
}

bool matchesProviderId(const AiProviderInfo& provider, const QString& idOrKind)
{
    return provider.id == idOrKind || provider.kind == idOrKind
        || (!provider.modelName.isEmpty() && provider.modelName == idOrKind);
}

} // namespace

ProviderRegistry::ProviderRegistry(QObject* parent)
    : QObject(parent)
    , m_nam(new QNetworkAccessManager(this))
{
    qRegisterMetaType<AiProviderInfo>("AiProviderInfo");
    qRegisterMetaType<QVector<AiProviderInfo>>("QVector<AiProviderInfo>");
}

ProviderRegistry::~ProviderRegistry()
{
    cancelRefreshProbes();
    cancelTestProbe();
}

void ProviderRegistry::cancelRefreshProbes()
{
    ++m_refreshGeneration;
    if (m_refreshTimeout) {
        m_refreshTimeout->stop();
        m_refreshTimeout->deleteLater();
        m_refreshTimeout = nullptr;
    }
    ai_detail::stopProcessSafely(this, m_accountsProc);
    ai_detail::stopProcessSafely(this, m_modelsProc);
}

void ProviderRegistry::cancelTestProbe()
{
    ++m_testGeneration;
    if (m_testTimeout) {
        m_testTimeout->stop();
        m_testTimeout->deleteLater();
        m_testTimeout = nullptr;
    }
    ai_detail::stopProcessSafely(this, m_testProc);
    if (m_testReply) {
        QNetworkReply* r = m_testReply;
        m_testReply = nullptr;
        r->disconnect(this);
        r->abort();
        r->deleteLater();
    }
}

void ProviderRegistry::setTestTimeoutMsForTest(int ms)
{
    m_testTimeoutMs = std::max(10, ms);
}

void ProviderRegistry::refreshAsync(const AppConfig& cfg)
{
    cancelRefreshProbes();
    const std::uint64_t refreshGen = m_refreshGeneration;

    m_refreshCfg = cfg;
    m_accountsDone = false;
    m_modelsDone = false;
    m_accountsJson.clear();
    m_modelsJson.clear();

    m_foundClis.clear();
    for (const QString& cliName : {QStringLiteral("agy"),
                                   QStringLiteral("claude"),
                                   QStringLiteral("codex"),
                                   QStringLiteral("grok")}) {
        const QString found = QStandardPaths::findExecutable(cliName);
        if (!found.isEmpty()) {
            m_foundClis.insert(cliName, found);
        }
    }

    const QString omarchyExe = QStandardPaths::findExecutable(QStringLiteral("omarchy"));
    if (omarchyExe.isEmpty()) {
        m_accountsDone = true;
        m_modelsDone = true;
        QTimer::singleShot(0, this, [this, refreshGen]() {
            if (refreshGen != m_refreshGeneration) {
                return;
            }
            maybeFinalizeRefresh();
        });
        return;
    }

    m_refreshTimeout = new QTimer(this);
    m_refreshTimeout->setSingleShot(true);
    connect(m_refreshTimeout, &QTimer::timeout, this, [this, refreshGen]() {
        if (refreshGen != m_refreshGeneration) {
            return;
        }
        if (!m_accountsDone) {
            ai_detail::stopProcessSafely(this, m_accountsProc);
            m_accountsDone = true;
        }
        if (!m_modelsDone) {
            ai_detail::stopProcessSafely(this, m_modelsProc);
            m_modelsDone = true;
        }
        maybeFinalizeRefresh();
    });
    m_refreshTimeout->start(5000);

    m_accountsProc = new QProcess(this);
    connect(m_accountsProc, &QProcess::finished, this,
            [this, refreshGen](int exitCode, QProcess::ExitStatus exitStatus) {
                if (refreshGen != m_refreshGeneration) {
                    return;
                }
                QProcess* proc = m_accountsProc;
                m_accountsProc = nullptr;
                if (proc) {
                    if (exitStatus == QProcess::NormalExit && exitCode == 0) {
                        m_accountsJson = proc->readAllStandardOutput();
                    }
                    proc->deleteLater();
                }
                m_accountsDone = true;
                maybeFinalizeRefresh();
            });
    connect(m_accountsProc, &QProcess::errorOccurred, this,
            [this, refreshGen](QProcess::ProcessError err) {
                if (refreshGen != m_refreshGeneration || err != QProcess::FailedToStart) {
                    return;
                }
                QProcess* proc = m_accountsProc;
                m_accountsProc = nullptr;
                if (proc) {
                    proc->deleteLater();
                }
                m_accountsDone = true;
                maybeFinalizeRefresh();
            });
    m_accountsProc->start(omarchyExe,
                          {QStringLiteral("agent"),
                           QStringLiteral("account"),
                           QStringLiteral("list"),
                           QStringLiteral("--json")});

    m_modelsProc = new QProcess(this);
    connect(m_modelsProc, &QProcess::finished, this,
            [this, refreshGen](int exitCode, QProcess::ExitStatus exitStatus) {
                if (refreshGen != m_refreshGeneration) {
                    return;
                }
                QProcess* proc = m_modelsProc;
                m_modelsProc = nullptr;
                if (proc) {
                    if (exitStatus == QProcess::NormalExit && exitCode == 0) {
                        m_modelsJson = proc->readAllStandardOutput();
                    }
                    proc->deleteLater();
                }
                m_modelsDone = true;
                maybeFinalizeRefresh();
            });
    connect(m_modelsProc, &QProcess::errorOccurred, this,
            [this, refreshGen](QProcess::ProcessError err) {
                if (refreshGen != m_refreshGeneration || err != QProcess::FailedToStart) {
                    return;
                }
                QProcess* proc = m_modelsProc;
                m_modelsProc = nullptr;
                if (proc) {
                    proc->deleteLater();
                }
                m_modelsDone = true;
                maybeFinalizeRefresh();
            });
    m_modelsProc->start(omarchyExe,
                        {QStringLiteral("models"),
                         QStringLiteral("status"),
                         QStringLiteral("--json")});
}

void ProviderRegistry::maybeFinalizeRefresh()
{
    if (!m_accountsDone || !m_modelsDone) {
        return;
    }

    if (m_refreshTimeout) {
        m_refreshTimeout->stop();
        m_refreshTimeout->deleteLater();
        m_refreshTimeout = nullptr;
    }

    QVector<AiProviderInfo> combined = parseOmarchyAccountsJson(m_accountsJson, m_foundClis);

    // `agy` is installed directly by Omarchy and is not listed in `omarchy agent account list`.
    const bool hasAgy = std::any_of(combined.cbegin(), combined.cend(), [](const AiProviderInfo& p) {
        return p.id == QLatin1String("agy") || p.kind == QLatin1String("agy");
    });
    if (!hasAgy && !m_foundClis.value(QStringLiteral("agy")).isEmpty()) {
        combined.push_back(makeAgyProvider());
    }

    const QVector<AiProviderInfo> localModels = parseOmarchyModelsJson(m_modelsJson);
    for (const AiProviderInfo& m : localModels) {
        combined.push_back(m);
    }

    const QVector<AiProviderInfo> apiProviders = buildApiKeyProviders(m_refreshCfg);
    for (const AiProviderInfo& api : apiProviders) {
        combined.push_back(api);
    }

    m_usedTestProviders = false;
    m_providers = combined;
    emit providersUpdated(m_providers);
}

void ProviderRegistry::testProviderAsync(const AiProviderInfo& provider, const AppConfig& cfg)
{
    cancelTestProbe();
    const std::uint64_t testGen = m_testGeneration;

    const QString providerId = provider.id;
    const QString kind = provider.kind;

    auto failAsync = [this, testGen, providerId](const QString& msg) {
        QTimer::singleShot(0, this, [this, testGen, providerId, msg]() {
            if (testGen != m_testGeneration) {
                return;
            }
            emit providerTested(providerId, false, msg);
        });
    };

    if (kind == QLatin1String("gemini") || kind == QLatin1String("openai")
        || kind == QLatin1String("openrouter") || kind == QLatin1String("omarchy-model")) {
        QNetworkRequest req;
        req.setTransferTimeout(8000);

        if (kind == QLatin1String("gemini")) {
            const QString key = cfg.effectiveGeminiKey();
            if (key.isEmpty()) {
                failAsync(QStringLiteral("Gemini API key is not configured."));
                return;
            }
            QString base = provider.endpointUrl.trimmed();
            if (base.isEmpty()) {
                base = QStringLiteral("https://generativelanguage.googleapis.com/v1beta");
            }
            while (base.endsWith(QLatin1Char('/'))) {
                base.chop(1);
            }
            req.setUrl(QUrl(base + QStringLiteral("/models")));
            req.setRawHeader("x-goog-api-key", key.toUtf8());
        } else if (kind == QLatin1String("openai")) {
            const QString key = cfg.effectiveOpenAiKey();
            if (key.isEmpty()) {
                failAsync(QStringLiteral("OpenAI API key is not configured."));
                return;
            }
            const QString url = ai_detail::buildOpenAiCompatibleUrl(
                provider.endpointUrl, QStringLiteral("https://api.openai.com/v1"),
                QStringLiteral("/v1/models"));
            req.setUrl(QUrl(url));
            req.setRawHeader("Authorization", QByteArray("Bearer ") + key.toUtf8());
        } else if (kind == QLatin1String("openrouter")) {
            const QString key = cfg.effectiveOpenRouterKey();
            if (key.isEmpty()) {
                failAsync(QStringLiteral("OpenRouter API key is not configured."));
                return;
            }
            const QString url = ai_detail::buildOpenAiCompatibleUrl(
                provider.endpointUrl, QStringLiteral("https://openrouter.ai/api/v1"),
                QStringLiteral("/v1/models"));
            req.setUrl(QUrl(url));
            req.setRawHeader("Authorization", QByteArray("Bearer ") + key.toUtf8());
        } else {
            if (provider.endpointUrl.trimmed().isEmpty()) {
                failAsync(QStringLiteral("Local Omarchy model is not running or has no endpoint URL."));
                return;
            }
            const QString url = ai_detail::buildOpenAiCompatibleUrl(
                provider.endpointUrl, provider.endpointUrl, QStringLiteral("/v1/models"));
            req.setUrl(QUrl(url));
        }

        m_testReply = m_nam->get(req);
        connect(m_testReply, &QNetworkReply::finished, this, [this, testGen, providerId, cfg]() {
            if (testGen != m_testGeneration) {
                return;
            }
            QNetworkReply* reply = m_testReply;
            m_testReply = nullptr;
            if (!reply) {
                return;
            }
            const QByteArray body = reply->readAll();
            const int status =
                reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            const bool ok =
                (reply->error() == QNetworkReply::NoError) && (status >= 200 && status < 300);
            const QString msg = ok
                ? QStringLiteral("Connected (%1)").arg(providerId)
                : ai_detail::formatHttpFailure(reply, body, cfg);
            reply->deleteLater();
            emit providerTested(providerId, ok, msg);
        });
        return;
    }

    const QString exeName = kind.isEmpty() ? providerId : kind;
    const QString exePath = QStandardPaths::findExecutable(exeName);
    if (exePath.isEmpty()) {
        failAsync(QStringLiteral("CLI executable '%1' not found on PATH.").arg(exeName));
        return;
    }

    if (exeName != QLatin1String("agy") && !provider.available
        && provider.statusLabel.contains(QLatin1String("Signed out"), Qt::CaseInsensitive)) {
        failAsync(QStringLiteral("Omarchy agent account is signed out."));
        return;
    }

    m_testProc = new QProcess(this);
    m_testTimeout = new QTimer(this);
    m_testTimeout->setSingleShot(true);
    connect(m_testTimeout, &QTimer::timeout, this, [this, testGen, providerId, exeName]() {
        if (testGen != m_testGeneration) {
            return;
        }
        QTimer* t = m_testTimeout;
        m_testTimeout = nullptr;
        if (t) {
            t->deleteLater();
        }
        ai_detail::stopProcessSafely(this, m_testProc);
        emit providerTested(
            providerId, false, QStringLiteral("Timed out checking '%1' CLI.").arg(exeName));
    });
    connect(m_testProc, &QProcess::finished, this,
            [this, testGen, providerId, cfg](int exitCode, QProcess::ExitStatus exitStatus) {
                if (testGen != m_testGeneration) {
                    return;
                }
                if (m_testTimeout) {
                    m_testTimeout->stop();
                    m_testTimeout->deleteLater();
                    m_testTimeout = nullptr;
                }
                QProcess* proc = m_testProc;
                m_testProc = nullptr;
                QString out;
                QString err;
                if (proc) {
                    out = QString::fromUtf8(proc->readAllStandardOutput()).trimmed();
                    err = QString::fromUtf8(proc->readAllStandardError()).trimmed();
                    proc->deleteLater();
                }
                const bool ok = (exitStatus == QProcess::NormalExit && exitCode == 0);
                QString msg = ok
                    ? (out.isEmpty() ? QStringLiteral("CLI ready") : QStringLiteral("Connected: %1").arg(out.section(QLatin1Char('\n'), 0, 0)))
                    : (err.isEmpty() ? QStringLiteral("CLI check failed (exit %1)").arg(exitCode) : err);
                emit providerTested(providerId, ok, ai_detail::sanitizeErrorMessage(msg, cfg));
            });
    connect(m_testProc, &QProcess::errorOccurred, this,
            [this, testGen, providerId](QProcess::ProcessError err) {
                if (testGen != m_testGeneration || err != QProcess::FailedToStart) {
                    return;
                }
                if (m_testTimeout) {
                    m_testTimeout->stop();
                    m_testTimeout->deleteLater();
                    m_testTimeout = nullptr;
                }
                QProcess* proc = m_testProc;
                m_testProc = nullptr;
                if (proc) {
                    proc->deleteLater();
                }
                emit providerTested(providerId, false,
                                    QStringLiteral("Failed to launch CLI executable."));
            });
    m_testTimeout->start(m_testTimeoutMs);
    m_testProc->start(exePath, {QStringLiteral("--version")});
}

void ProviderRegistry::setProvidersForTest(const QVector<AiProviderInfo>& providers)
{
    cancelRefreshProbes();
    m_usedTestProviders = true;
    m_providers = providers;
    emit providersUpdated(m_providers);
}

QVector<AiProviderInfo> ProviderRegistry::parseOmarchyAccountsJson(const QByteArray& json,
                                                                   const QMap<QString, QString>& foundClis)
{
    if (json.trimmed().isEmpty()) {
        return {};
    }

    QJsonParseError err{};
    const QJsonDocument doc = QJsonDocument::fromJson(json, &err);
    if (err.error != QJsonParseError::NoError || !doc.isArray()) {
        return {};
    }

    QVector<AiProviderInfo> out;
    bool hasAgy = false;

    const QJsonArray arr = doc.array();
    for (const QJsonValue& val : arr) {
        if (!val.isObject()) {
            continue;
        }
        const QJsonObject obj = val.toObject();
        const QString providerId = obj.value(QStringLiteral("provider")).toString().trimmed().toLower();
        if (providerId.isEmpty()) {
            continue;
        }

        QString displayName = obj.value(QStringLiteral("name")).toString().trimmed();
        if (displayName.isEmpty()) {
            displayName = capitalizeFirst(providerId);
        }

        bool anySignedIn = false;
        QString activePlan;
        const QJsonArray accounts = obj.value(QStringLiteral("accounts")).toArray();
        for (const QJsonValue& accVal : accounts) {
            if (!accVal.isObject()) {
                continue;
            }
            const QJsonObject acc = accVal.toObject();
            const bool signedIn = acc.value(QStringLiteral("signedIn")).toBool(
                acc.value(QStringLiteral("signed_in")).toBool(false));
            if (!signedIn) {
                continue;
            }
            anySignedIn = true;
            const bool isActive = acc.value(QStringLiteral("active")).toBool(false);
            const QString plan = acc.value(QStringLiteral("plan")).toString().trimmed();
            if (isActive || activePlan.isEmpty()) {
                activePlan = plan;
            }
        }

        const bool hasCli = !foundClis.value(providerId).trimmed().isEmpty();
        const bool available = anySignedIn && hasCli;

        QString statusLabel;
        if (available) {
            statusLabel = activePlan.isEmpty()
                ? QStringLiteral("Signed in")
                : QStringLiteral("Signed in (%1)").arg(activePlan);
        } else if (!anySignedIn) {
            statusLabel = QStringLiteral("Signed out");
        } else {
            statusLabel = QStringLiteral("CLI executable not found");
        }

        const bool isImplementedCli =
            (providerId == QLatin1String("claude") || providerId == QLatin1String("codex")
             || providerId == QLatin1String("agy"));

        AiProviderInfo info;
        info.id = providerId;
        info.displayName = displayName;
        info.kind = providerId;
        info.statusLabel = statusLabel;
        info.available = available;
        info.supportsAutoSlice = isImplementedCli;
        info.supportsSvgFill = isImplementedCli;
        info.supportsRasterFill = (providerId == QLatin1String("agy"));

        if (providerId == QLatin1String("agy")) {
            hasAgy = true;
        }
        out.push_back(info);
    }

    if (!hasAgy && !foundClis.value(QStringLiteral("agy")).trimmed().isEmpty()) {
        out.push_back(makeAgyProvider());
    }

    return out;
}

QVector<AiProviderInfo> ProviderRegistry::parseOmarchyModelsJson(const QByteArray& json)
{
    if (json.trimmed().isEmpty()) {
        return {};
    }

    QJsonParseError err{};
    const QJsonDocument doc = QJsonDocument::fromJson(json, &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject()) {
        return {};
    }

    const QJsonValue modelsVal = doc.object().value(QStringLiteral("models"));
    QVector<AiProviderInfo> out;

    if (modelsVal.isObject()) {
        const QJsonObject modelsObj = modelsVal.toObject();
        for (auto it = modelsObj.constBegin(); it != modelsObj.constEnd(); ++it) {
            if (!it.value().isObject()) {
                continue;
            }
            out.push_back(parseSingleLocalModel(it.key(), it.value().toObject()));
        }
    } else if (modelsVal.isArray()) {
        const QJsonArray modelsArr = modelsVal.toArray();
        for (const QJsonValue& item : modelsArr) {
            if (!item.isObject()) {
                continue;
            }
            const QJsonObject obj = item.toObject();
            const QString key = obj.value(QStringLiteral("id"))
                                    .toString(obj.value(QStringLiteral("recipe")).toString());
            if (key.isEmpty()) {
                continue;
            }
            out.push_back(parseSingleLocalModel(key, obj));
        }
    }

    return out;
}

QVector<AiProviderInfo> ProviderRegistry::providers() const
{
    return m_providers;
}

QVector<AiProviderInfo> ProviderRegistry::effectiveProvidersForConfig(const AppConfig& cfg) const
{
    if (m_usedTestProviders) {
        return m_providers;
    }

    QVector<AiProviderInfo> list = m_providers;
    const QVector<AiProviderInfo> apiDefaults = buildApiKeyProviders(cfg);
    for (const AiProviderInfo& api : apiDefaults) {
        bool replaced = false;
        for (AiProviderInfo& existing : list) {
            if (existing.id == api.id) {
                existing = api;
                replaced = true;
                break;
            }
        }
        if (!replaced) {
            list.push_back(api);
        }
    }
    return list;
}

std::optional<AiProviderInfo> ProviderRegistry::resolveAutoSlicer(const AppConfig& cfg) const
{
    const QVector<AiProviderInfo> list = effectiveProvidersForConfig(cfg);
    const QString requested = cfg.autoSlicerProviderId.trimmed();

    if (!requested.isEmpty() && requested != QLatin1String("auto")) {
        for (const AiProviderInfo& p : list) {
            if (matchesProviderId(p, requested) && p.available && p.supportsAutoSlice) {
                return p;
            }
        }
        return std::nullopt;
    }

    auto findFirst = [&](auto pred) -> std::optional<AiProviderInfo> {
        for (const AiProviderInfo& p : list) {
            if (p.available && p.supportsAutoSlice && pred(p)) {
                return p;
            }
        }
        return std::nullopt;
    };

    const QStringList order = {
        QStringLiteral("gemini"),
        QStringLiteral("agy"),
        QStringLiteral("claude"),
        QStringLiteral("codex"),
        QStringLiteral("omarchy-model"),
        QStringLiteral("openai"),
        QStringLiteral("openrouter"),
    };

    for (const QString& kind : order) {
        if (auto match = findFirst([&](const AiProviderInfo& p) { return p.kind == kind; })) {
            return match;
        }
    }

    return findFirst([](const AiProviderInfo&) { return true; });
}

std::optional<AiProviderInfo> ProviderRegistry::resolveChunkFill(const AppConfig& cfg,
                                                                 const QString& overrideId) const
{
    const QVector<AiProviderInfo> list = effectiveProvidersForConfig(cfg);
    QString requested = overrideId.trimmed();
    if (requested.isEmpty()) {
        requested = cfg.chunkFillProviderId.trimmed();
    }

    if (!requested.isEmpty() && requested != QLatin1String("auto")) {
        for (const AiProviderInfo& p : list) {
            if (matchesProviderId(p, requested) && p.available
                && (p.supportsRasterFill || p.supportsSvgFill)) {
                return p;
            }
        }
        return std::nullopt;
    }

    auto findFirst = [&](auto pred) -> std::optional<AiProviderInfo> {
        for (const AiProviderInfo& p : list) {
            if (p.available && pred(p)) {
                return p;
            }
        }
        return std::nullopt;
    };

    // 1. Prefer Raster Fill providers first: Gemini Nano Banana -> agy -> local image -> OpenAI.
    const QStringList rasterOrder = {
        QStringLiteral("gemini"),
        QStringLiteral("agy"),
        QStringLiteral("omarchy-model"),
        QStringLiteral("openai"),
    };
    for (const QString& kind : rasterOrder) {
        if (auto match = findFirst(
                [&](const AiProviderInfo& p) { return p.supportsRasterFill && p.kind == kind; })) {
            return match;
        }
    }
    if (auto anyRaster = findFirst([](const AiProviderInfo& p) { return p.supportsRasterFill; })) {
        return anyRaster;
    }

    // 2. Fallback to UI-SVG providers: Claude -> Codex -> OpenRouter -> local text/vision -> any SVG.
    const QStringList svgOrder = {
        QStringLiteral("claude"),
        QStringLiteral("codex"),
        QStringLiteral("agy"),
        QStringLiteral("gemini"),
        QStringLiteral("openai"),
        QStringLiteral("openrouter"),
        QStringLiteral("omarchy-model"),
    };
    for (const QString& kind : svgOrder) {
        if (auto match = findFirst(
                [&](const AiProviderInfo& p) { return p.supportsSvgFill && p.kind == kind; })) {
            return match;
        }
    }
    return findFirst([](const AiProviderInfo& p) { return p.supportsSvgFill; });
}
