#pragma once

#include "settings/AppConfig.h"

#include <QMap>
#include <QMetaType>
#include <QObject>
#include <QString>
#include <QVector>

#include <cstdint>
#include <optional>

class QNetworkAccessManager;
class QNetworkReply;
class QProcess;
class QTimer;

enum class AiCapability {
    AutoSlice,
    RasterFill,
    SvgFill,
};

struct AiProviderInfo {
    QString id;
    QString displayName;
    QString kind; // "agy"|"claude"|"codex"|"gemini"|"openai"|"openrouter"|"omarchy-model"
    QString statusLabel;
    bool available = false;
    bool supportsAutoSlice = false;
    bool supportsRasterFill = false;
    bool supportsSvgFill = false;
    QString endpointUrl;
    QString modelName;

    bool operator==(const AiProviderInfo& other) const = default;
};

Q_DECLARE_METATYPE(AiProviderInfo)

class ProviderRegistry : public QObject {
    Q_OBJECT
public:
    explicit ProviderRegistry(QObject* parent = nullptr);
    ~ProviderRegistry() override;

    void refreshAsync(const AppConfig& cfg);
    void testProviderAsync(const AiProviderInfo& provider, const AppConfig& cfg);
    void setProvidersForTest(const QVector<AiProviderInfo>& providers);
    void setTestTimeoutMsForTest(int ms);

    static QVector<AiProviderInfo> parseOmarchyAccountsJson(const QByteArray& json,
                                                            const QMap<QString, QString>& foundClis);
    static QVector<AiProviderInfo> parseOmarchyModelsJson(const QByteArray& json);

    QVector<AiProviderInfo> providers() const;
    std::optional<AiProviderInfo> resolveAutoSlicer(const AppConfig& cfg) const;
    std::optional<AiProviderInfo> resolveChunkFill(const AppConfig& cfg,
                                                   const QString& overrideId = {}) const;

signals:
    void providersUpdated(const QVector<AiProviderInfo>& providers);
    void providerTested(const QString& providerId, bool ok, const QString& message);

private:
    void cancelRefreshProbes();
    void cancelTestProbe();
    void maybeFinalizeRefresh();
    QVector<AiProviderInfo> effectiveProvidersForConfig(const AppConfig& cfg) const;

    QNetworkAccessManager* m_nam = nullptr;
    QVector<AiProviderInfo> m_providers;
    bool m_usedTestProviders = false;

    AppConfig m_refreshCfg;
    QMap<QString, QString> m_foundClis;
    QProcess* m_accountsProc = nullptr;
    QProcess* m_modelsProc = nullptr;
    QTimer* m_refreshTimeout = nullptr;
    bool m_accountsDone = false;
    bool m_modelsDone = false;
    QByteArray m_accountsJson;
    QByteArray m_modelsJson;

    QProcess* m_testProc = nullptr;
    QNetworkReply* m_testReply = nullptr;
    QTimer* m_testTimeout = nullptr;
    int m_testTimeoutMs = 5000;
    std::uint64_t m_refreshGeneration = 0;
    std::uint64_t m_testGeneration = 0;
};
