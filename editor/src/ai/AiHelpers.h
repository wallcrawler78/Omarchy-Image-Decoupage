#pragma once

#include "settings/AppConfig.h"

#include <QBuffer>
#include <QFile>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QProcess>
#include <QRegularExpression>
#include <QString>

namespace ai_detail {

inline QString sanitizeErrorMessage(const QString& raw, const AppConfig& cfg)
{
    QString sanitized = raw;

    const QStringList candidates = {
        cfg.secrets.geminiApiKey,
        cfg.secrets.openaiApiKey,
        cfg.secrets.openrouterApiKey,
        cfg.effectiveGeminiKey(),
        cfg.effectiveOpenAiKey(),
        cfg.effectiveOpenRouterKey(),
        qEnvironmentVariable("GEMINI_API_KEY"),
        qEnvironmentVariable("OPENAI_API_KEY"),
        qEnvironmentVariable("OPENROUTER_API_KEY"),
    };

    for (const QString& secret : candidates) {
        if (!secret.isEmpty()) {
            sanitized.replace(secret, QStringLiteral("[REDACTED]"));
        }
    }

    static const QRegularExpression keyQueryRe(QStringLiteral("([?&]key=)[^&\\s]+"),
                                               QRegularExpression::CaseInsensitiveOption);
    sanitized.replace(keyQueryRe, QStringLiteral("\\1[REDACTED]"));

    static const QRegularExpression bearerRe(QStringLiteral("(Bearer\\s+)[A-Za-z0-9._-]+"),
                                             QRegularExpression::CaseInsensitiveOption);
    sanitized.replace(bearerRe, QStringLiteral("\\1[REDACTED]"));

    return sanitized;
}

inline QByteArray encodeImageToPngBytes(const QImage& img)
{
    if (img.isNull()) {
        return {};
    }
    QByteArray bytes;
    QBuffer buffer(&bytes);
    if (!buffer.open(QIODevice::WriteOnly)) {
        return {};
    }
    if (!img.save(&buffer, "PNG")) {
        return {};
    }
    return bytes;
}

inline bool writePngFile(const QString& path, const QImage& img, bool readOnly)
{
    if (img.isNull()) {
        return false;
    }
    if (!img.save(path, "PNG")) {
        return false;
    }
    if (readOnly) {
        QFile::setPermissions(path,
                              QFileDevice::ReadOwner | QFileDevice::ReadGroup
                                  | QFileDevice::ReadOther);
    }
    return true;
}

inline QString buildGeminiUrl(const QString& endpointBase,
                              const QString& model,
                              const QString& action = QStringLiteral("generateContent"))
{
    QString base = endpointBase.trimmed();
    if (base.isEmpty()) {
        base = QStringLiteral("https://generativelanguage.googleapis.com/v1beta");
    }
    while (base.endsWith(QLatin1Char('/'))) {
        base.chop(1);
    }
    return QStringLiteral("%1/models/%2:%3").arg(base, model, action);
}

inline QString buildOpenAiCompatibleUrl(const QString& endpointBase,
                                        const QString& defaultBase,
                                        const QString& pathSuffix)
{
    QString base = endpointBase.trimmed();
    if (base.isEmpty()) {
        base = defaultBase;
    }
    while (base.endsWith(QLatin1Char('/'))) {
        base.chop(1);
    }
    if (base.endsWith(pathSuffix)) {
        return base;
    }
    if (pathSuffix.startsWith(QLatin1String("/v1/")) && base.endsWith(QLatin1String("/v1"))) {
        return base + pathSuffix.mid(3);
    }
    return base + pathSuffix;
}

inline QString extractOpenAiMessageText(const QJsonObject& root)
{
    const QJsonArray choices = root.value(QStringLiteral("choices")).toArray();
    if (choices.isEmpty()) {
        return {};
    }
    const QJsonObject msg = choices.first().toObject().value(QStringLiteral("message")).toObject();
    const QJsonValue content = msg.value(QStringLiteral("content"));
    if (content.isString()) {
        return content.toString();
    }
    if (content.isArray()) {
        QString combined;
        for (const QJsonValue& part : content.toArray()) {
            const QJsonObject partObj = part.toObject();
            if (partObj.contains(QStringLiteral("text"))) {
                if (!combined.isEmpty()) {
                    combined.append(QLatin1Char('\n'));
                }
                combined.append(partObj.value(QStringLiteral("text")).toString());
            }
        }
        return combined;
    }
    return {};
}

inline QString extractGeminiResponseText(const QJsonObject& root)
{
    const QJsonArray candidates = root.value(QStringLiteral("candidates")).toArray();
    if (candidates.isEmpty()) {
        return {};
    }
    const QJsonObject content =
        candidates.first().toObject().value(QStringLiteral("content")).toObject();
    const QJsonArray parts = content.value(QStringLiteral("parts")).toArray();
    QString combined;
    for (const QJsonValue& partVal : parts) {
        const QJsonObject partObj = partVal.toObject();
        if (partObj.contains(QStringLiteral("text"))) {
            if (!combined.isEmpty()) {
                combined.append(QLatin1Char('\n'));
            }
            combined.append(partObj.value(QStringLiteral("text")).toString());
        }
    }
    return combined;
}

inline QImage extractGeminiResponseImage(const QJsonObject& root)
{
    const QJsonArray candidates = root.value(QStringLiteral("candidates")).toArray();
    for (const QJsonValue& candVal : candidates) {
        const QJsonArray parts =
            candVal.toObject().value(QStringLiteral("content")).toObject().value(QStringLiteral("parts")).toArray();
        for (const QJsonValue& partVal : parts) {
            const QJsonObject partObj = partVal.toObject();
            QJsonObject inlineObj = partObj.value(QStringLiteral("inlineData")).toObject();
            if (inlineObj.isEmpty()) {
                inlineObj = partObj.value(QStringLiteral("inline_data")).toObject();
            }
            const QString b64 = inlineObj.value(QStringLiteral("data")).toString();
            if (!b64.isEmpty()) {
                const QByteArray raw = QByteArray::fromBase64(b64.toLatin1());
                const QImage img = QImage::fromData(raw);
                if (!img.isNull()) {
                    return img;
                }
            }
        }
    }
    return {};
}

inline QImage extractOpenAiResponseImage(const QJsonObject& root)
{
    const QJsonArray data = root.value(QStringLiteral("data")).toArray();
    if (data.isEmpty()) {
        return {};
    }
    const QString b64 = data.first().toObject().value(QStringLiteral("b64_json")).toString();
    if (b64.isEmpty()) {
        return {};
    }
    return QImage::fromData(QByteArray::fromBase64(b64.toLatin1()));
}

inline QString formatHttpFailure(QNetworkReply* reply, const QByteArray& body, const AppConfig& cfg)
{
    const int status =
        reply ? reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() : 0;

    QString detail;
    if (!body.trimmed().isEmpty()) {
        QJsonParseError err{};
        const QJsonDocument doc = QJsonDocument::fromJson(body, &err);
        if (err.error == QJsonParseError::NoError && doc.isObject()) {
            const QJsonValue errVal = doc.object().value(QStringLiteral("error"));
            if (errVal.isObject()) {
                detail = errVal.toObject().value(QStringLiteral("message")).toString();
            } else if (errVal.isString()) {
                detail = errVal.toString();
            }
        }
    }

    if (detail.isEmpty() && reply) {
        detail = reply->errorString();
    }

    QString msg = status > 0 ? QStringLiteral("HTTP %1: %2").arg(status).arg(detail) : detail;
    return sanitizeErrorMessage(msg, cfg);
}

inline void stopProcessSafely(QObject* receiver, QProcess*& proc)
{
    if (!proc) {
        return;
    }
    QProcess* p = proc;
    proc = nullptr;
    if (receiver) {
        p->disconnect(receiver);
    } else {
        p->disconnect();
    }
    if (p->state() != QProcess::NotRunning) {
        p->terminate();
        if (!p->waitForFinished(300)) {
            p->kill();
            p->waitForFinished(500);
        }
    }
    p->deleteLater();
}

} // namespace ai_detail
