#pragma once

#include "core/UndoCommands.h"

#include <QDateTime>
#include <QHash>
#include <QImage>
#include <QJsonObject>
#include <QString>
#include <QVector>

#include <functional>
#include <optional>

struct LayoutRevision {
    QString id;
    QString name;
    QDateTime createdAt;
    bool isAutoDraft = false;
    QJsonObject stateJson;

    bool operator==(const LayoutRevision& other) const = default;
};

struct RecentSessionEntry {
    QString sessionDir;
    QString title;
    QString thumbPath;
    QDateTime updatedAt;
    int chunkCount = 0;
    int revisionCount = 0;

    bool operator==(const RecentSessionEntry& other) const = default;
};

struct SessionData {
    QString sessionDir;
    QString title;
    QImage sourceImage;
    DocumentState workingDraft;
    bool workingDraftDirty = false;
    QString viewedRevisionId; /* empty = workingDraft */
    QVector<LayoutRevision> revisions;
    bool isManagedScratch = true;
    QHash<QString, QImage> assetCache;

    bool operator==(const SessionData& other) const = default;
};

class SessionStore {
public:
    static QString createManagedSessionDir(const QString& sessionsRoot);

    static bool saveSession(SessionData& session, const QImage& previewThumb);
    static std::optional<SessionData> loadSession(const QString& sessionDir,
                                                  QString* outError = nullptr);

    static bool acquireLock(const QString& sessionDir, qint64* outHolderPid = nullptr);
    static void releaseLock(const QString& sessionDir);

    static QString bookmarkRevision(SessionData& session,
                                    const QString& name,
                                    const DocumentState& state,
                                    bool isAutoDraft = false);
    static DocumentState viewRevision(SessionData& session, const QString& revisionId);
    static void beginEditFromCurrentView(SessionData& session, const DocumentState& currentState);

    static bool renameRevision(SessionData& session,
                               const QString& revisionId,
                               const QString& newName);
    static bool deleteRevision(SessionData& session, const QString& revisionId);
    static bool updateRevision(SessionData& session,
                               const QString& revisionId,
                               const DocumentState& state);

    static QJsonObject serializeDocumentState(const DocumentState& state,
                                              std::function<QString(const QImage&)> saveAsset);
    static DocumentState deserializeDocumentState(const QJsonObject& obj,
                                                std::function<QImage(const QString&)> loadAsset);

    static QVector<RecentSessionEntry> loadRecents(const QString& recentJsonPath);
    static bool recordRecent(const QString& recentJsonPath,
                             const RecentSessionEntry& entry,
                             int maxEntries = 10);

    static int pruneManagedSessions(const QString& sessionsRoot, int maxManagedCount);
};
