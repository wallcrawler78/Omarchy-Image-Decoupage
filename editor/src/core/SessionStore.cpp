#include "core/SessionStore.h"

#include <QBuffer>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QSaveFile>
#include <QSet>
#include <QUuid>

#include <algorithm>
#include <unistd.h>

namespace {

bool ensureDirExists(const QString& dirPath)
{
    if (dirPath.isEmpty()) {
        return false;
    }
    const QDir dir(dirPath);
    return dir.exists() || QDir().mkpath(dir.absolutePath());
}

bool writeBytesAtomically(const QString& filePath, const QByteArray& data)
{
    if (!ensureDirExists(QFileInfo(filePath).dir().absolutePath())) {
        return false;
    }
    QSaveFile file(filePath);
    if (!file.open(QIODevice::WriteOnly)) {
        return false;
    }
    if (file.write(data) != data.size()) {
        file.cancelWriting();
        return false;
    }
    return file.commit();
}

QString encodePngAndHash(const QImage& img, QByteArray* outPngBytes = nullptr)
{
    if (img.isNull()) {
        return {};
    }
    QByteArray pngBytes;
    QBuffer buffer(&pngBytes);
    if (!buffer.open(QIODevice::WriteOnly) || !img.save(&buffer, "PNG")) {
        return {};
    }
    const QString hash = QString::fromLatin1(
        QCryptographicHash::hash(pngBytes, QCryptographicHash::Sha256).toHex());
    if (outPngBytes) {
        *outPngBytes = std::move(pngBytes);
    }
    return hash;
}

bool writePngAtomically(const QString& filePath, const QImage& img)
{
    QByteArray pngBytes;
    if (encodePngAndHash(img, &pngBytes).isEmpty()) {
        return false;
    }
    return writeBytesAtomically(filePath, pngBytes);
}

bool isValidAssetHash(const QString& hash)
{
    if (hash.size() != 64) {
        return false;
    }
    for (QChar ch : hash) {
        const ushort u = ch.unicode();
        const bool isDigit = (u >= '0' && u <= '9');
        const bool isLowerHex = (u >= 'a' && u <= 'f');
        if (!isDigit && !isLowerHex) {
            return false;
        }
    }
    return true;
}

QString cacheImageAsset(SessionData& session,
                        const QImage& img,
                        QHash<QString, QByteArray>* outPngBytes = nullptr)
{
    QByteArray pngBytes;
    const QString hash = encodePngAndHash(img, &pngBytes);
    if (hash.isEmpty()) {
        return {};
    }
    if (!session.assetCache.contains(hash)) {
        session.assetCache.insert(hash, img);
    }
    if (outPngBytes && !outPngBytes->contains(hash)) {
        outPngBytes->insert(hash, std::move(pngBytes));
    }
    return hash;
}

QImage loadImageAssetFromSession(SessionData& session, const QString& hash)
{
    if (!isValidAssetHash(hash)) {
        return {};
    }
    const auto it = session.assetCache.constFind(hash);
    if (it != session.assetCache.constEnd() && !it.value().isNull()) {
        return it.value();
    }
    if (session.sessionDir.isEmpty()) {
        return {};
    }
    const QString assetPath =
        QDir(session.sessionDir).filePath(QStringLiteral("assets/%1.png").arg(hash));
    if (!QFileInfo::exists(assetPath)) {
        return {};
    }
    const QImage loaded(assetPath);
    if (!loaded.isNull()) {
        session.assetCache.insert(hash, loaded);
    }
    return loaded;
}

QSet<QString> collectAssetHashesFromStateJson(const QJsonObject& stateObj)
{
    QSet<QString> hashes;
    const QJsonObject chunksObj = stateObj.value(QStringLiteral("chunks")).toObject();
    const QJsonArray chunksArr = chunksObj.value(QStringLiteral("chunks")).toArray();
    for (const QJsonValue& chunkVal : chunksArr) {
        if (!chunkVal.isObject()) {
            continue;
        }
        const QJsonArray variantsArr =
            chunkVal.toObject().value(QStringLiteral("variants")).toArray();
        for (const QJsonValue& varVal : variantsArr) {
            if (!varVal.isObject()) {
                continue;
            }
            const QString hash = varVal.toObject().value(QStringLiteral("assetHash")).toString();
            if (isValidAssetHash(hash)) {
                hashes.insert(hash);
            }
        }
    }
    return hashes;
}

QDateTime parseIsoTimestamp(const QString& text)
{
    if (text.isEmpty()) {
        return {};
    }
    QDateTime dt = QDateTime::fromString(text, Qt::ISODateWithMs);
    if (!dt.isValid()) {
        dt = QDateTime::fromString(text, Qt::ISODate);
    }
    return dt;
}

QString formatIsoUtc(const QDateTime& dt)
{
    const QDateTime utc = dt.isValid() ? dt.toUTC() : QDateTime::currentDateTimeUtc();
    return utc.toString(Qt::ISODateWithMs);
}

QString generateRevisionId(const SessionData& session)
{
    int maxNum = 0;
    QSet<QString> existingIds;
    existingIds.reserve(session.revisions.size());

    for (const LayoutRevision& rev : session.revisions) {
        existingIds.insert(rev.id);
        if (rev.id.startsWith(QLatin1String("rev_"))) {
            bool ok = false;
            const int n = rev.id.mid(4).toInt(&ok);
            if (ok && n > maxNum) {
                maxNum = n;
            }
        }
    }

    int candidate = maxNum + 1;
    QString id = QStringLiteral("rev_%1").arg(candidate);
    while (existingIds.contains(id)) {
        ++candidate;
        id = QStringLiteral("rev_%1").arg(candidate);
    }
    return id;
}

qint64 currentProcessPid()
{
    const qint64 qtPid = QCoreApplication::applicationPid();
    return qtPid > 0 ? qtPid : static_cast<qint64>(::getpid());
}

std::optional<qint64> readLockPid(const QString& lockPath)
{
    QFile file(lockPath);
    if (!file.open(QIODevice::ReadOnly)) {
        return std::nullopt;
    }
    const QByteArray raw = file.read(64).trimmed();
    if (raw.isEmpty()) {
        return std::nullopt;
    }
    bool ok = false;
    const qint64 pid = raw.toLongLong(&ok);
    if (!ok || pid <= 0) {
        return std::nullopt;
    }
    return pid;
}

bool isPidAlive(qint64 pid)
{
    if (pid <= 0) {
        return false;
    }
    return QFileInfo::exists(QStringLiteral("/proc/%1").arg(pid));
}

bool statesMatchExcludingRevisionId(const DocumentState& a, const DocumentState& b)
{
    return a.slicedPhase == b.slicedPhase
        && a.sliceGraph == b.sliceGraph
        && a.chunks == b.chunks
        && a.markup == b.markup;
}

} // namespace

QString SessionStore::createManagedSessionDir(const QString& sessionsRoot)
{
    if (!ensureDirExists(sessionsRoot)) {
        return {};
    }

    const QDir root(sessionsRoot);
    for (int attempt = 0; attempt < 8; ++attempt) {
        const QString stamp =
            QDateTime::currentDateTimeUtc().toString(QStringLiteral("yyyyMMdd-HHmmss-zzz"));
        const QString suffix =
            QUuid::createUuid().toString(QUuid::WithoutBraces).remove(QLatin1Char('-')).left(8);
        const QString dirName = QStringLiteral("%1-%2.decoupage").arg(stamp, suffix);
        if (!root.exists(dirName) && root.mkdir(dirName)) {
            return root.absoluteFilePath(dirName);
        }
    }
    return {};
}

bool SessionStore::saveSession(SessionData& session, const QImage& previewThumb)
{
    if (!ensureDirExists(session.sessionDir)) {
        return false;
    }

    const QDir bundleDir(session.sessionDir);
    const QDir assetsDir(bundleDir.filePath(QStringLiteral("assets")));
    if (!ensureDirExists(assetsDir.absolutePath())) {
        return false;
    }

    // Save source image if present and not yet persisted in this bundle.
    if (!session.sourceImage.isNull()) {
        const QString sourcePath = bundleDir.filePath(QStringLiteral("source.png"));
        const QFileInfo sourceInfo(sourcePath);
        if ((!sourceInfo.exists() || sourceInfo.size() == 0)
            && !writePngAtomically(sourcePath, session.sourceImage)) {
            return false;
        }
    }

    // Refresh thumbnail (or generate a fallback thumbnail on first save if none provided).
    const QString thumbPath = bundleDir.filePath(QStringLiteral("thumb.png"));
    if (!previewThumb.isNull()) {
        if (!writePngAtomically(thumbPath, previewThumb)) {
            return false;
        }
    } else if (!QFileInfo::exists(thumbPath) && !session.sourceImage.isNull()) {
        const QImage fallbackThumb =
            session.sourceImage.scaled(256, 256, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        if (!writePngAtomically(thumbPath, fallbackThumb)) {
            return false;
        }
    }

    // Collect PNG bytes for workingDraft and all revisions, deduplicated by SHA-256 hash.
    QHash<QString, QByteArray> pngByHash;
    auto saveAsset = [&](const QImage& img) -> QString {
        return cacheImageAsset(session, img, &pngByHash);
    };

    const QJsonObject workingDraftJson = serializeDocumentState(session.workingDraft, saveAsset);

    QSet<QString> allReferencedHashes = collectAssetHashesFromStateJson(workingDraftJson);
    QJsonArray revisionsArr;
    for (const LayoutRevision& rev : session.revisions) {
        QJsonObject rObj;
        rObj.insert(QStringLiteral("id"), rev.id);
        rObj.insert(QStringLiteral("name"), rev.name);
        rObj.insert(QStringLiteral("createdAt"), formatIsoUtc(rev.createdAt));
        rObj.insert(QStringLiteral("isAutoDraft"), rev.isAutoDraft);
        rObj.insert(QStringLiteral("state"), rev.stateJson);
        revisionsArr.append(rObj);

        allReferencedHashes.unite(collectAssetHashesFromStateJson(rev.stateJson));
    }

    // Write each unique PNG that is not yet persisted on disk.
    for (const QString& hash : allReferencedHashes) {
        const QString assetPath = assetsDir.filePath(hash + QStringLiteral(".png"));
        if (QFileInfo::exists(assetPath)) {
            continue;
        }
        QByteArray bytes;
        const auto pngIt = pngByHash.constFind(hash);
        if (pngIt != pngByHash.constEnd()) {
            bytes = pngIt.value();
        } else {
            const auto cacheIt = session.assetCache.constFind(hash);
            if (cacheIt != session.assetCache.constEnd() && !cacheIt.value().isNull()) {
                encodePngAndHash(cacheIt.value(), &bytes);
            }
        }
        if (bytes.isEmpty()) {
            return false;
        }
        if (!writeBytesAtomically(assetPath, bytes)) {
            return false;
        }
    }

    QJsonObject root;
    root.insert(QStringLiteral("version"), 1);
    root.insert(QStringLiteral("title"), session.title);
    root.insert(QStringLiteral("isManagedScratch"), session.isManagedScratch);
    root.insert(QStringLiteral("workingDraftDirty"), session.workingDraftDirty);
    root.insert(QStringLiteral("viewedRevisionId"), session.viewedRevisionId);
    root.insert(QStringLiteral("updatedAt"), formatIsoUtc(QDateTime::currentDateTimeUtc()));
    root.insert(QStringLiteral("workingDraft"), workingDraftJson);
    root.insert(QStringLiteral("revisions"), revisionsArr);

    const QByteArray sessionJson = QJsonDocument(root).toJson(QJsonDocument::Indented);
    return writeBytesAtomically(bundleDir.filePath(QStringLiteral("session.json")), sessionJson);
}

std::optional<SessionData> SessionStore::loadSession(const QString& sessionDir, QString* outError)
{
    auto fail = [outError](const QString& msg) -> std::optional<SessionData> {
        if (outError) {
            *outError = msg;
        }
        return std::nullopt;
    };

    if (sessionDir.isEmpty()) {
        return fail(QStringLiteral("Session directory path is empty."));
    }

    const QDir bundleDir(sessionDir);
    if (!bundleDir.exists()) {
        return fail(QStringLiteral("Session directory does not exist: %1").arg(sessionDir));
    }

    const QString jsonPath = bundleDir.filePath(QStringLiteral("session.json"));
    QFile file(jsonPath);
    if (!file.exists()) {
        return fail(QStringLiteral("Missing session.json in %1").arg(sessionDir));
    }
    if (!file.open(QIODevice::ReadOnly)) {
        return fail(QStringLiteral("Cannot open %1: %2").arg(jsonPath, file.errorString()));
    }

    QJsonParseError parseErr{};
    const QJsonDocument doc = QJsonDocument::fromJson(file.readAll(), &parseErr);
    if (parseErr.error != QJsonParseError::NoError || !doc.isObject()) {
        return fail(QStringLiteral("Corrupt session.json in %1: %2")
                        .arg(sessionDir, parseErr.errorString()));
    }

    const QJsonObject root = doc.object();

    SessionData session;
    session.sessionDir = bundleDir.absolutePath();
    session.title = root.value(QStringLiteral("title")).toString();
    session.isManagedScratch = root.value(QStringLiteral("isManagedScratch")).toBool(true);
    session.workingDraftDirty = root.value(QStringLiteral("workingDraftDirty")).toBool(false);
    session.viewedRevisionId = root.value(QStringLiteral("viewedRevisionId")).toString();

    const QString sourcePath = bundleDir.filePath(QStringLiteral("source.png"));
    if (QFileInfo::exists(sourcePath)) {
        session.sourceImage = QImage(sourcePath);
    }

    auto loadAsset = [&session](const QString& hash) -> QImage {
        return loadImageAssetFromSession(session, hash);
    };

    session.workingDraft =
        deserializeDocumentState(root.value(QStringLiteral("workingDraft")).toObject(), loadAsset);

    const QJsonArray revisionsArr = root.value(QStringLiteral("revisions")).toArray();
    session.revisions.reserve(revisionsArr.size());
    bool viewedFound = false;
    for (const QJsonValue& val : revisionsArr) {
        if (!val.isObject()) {
            continue;
        }
        const QJsonObject rObj = val.toObject();
        LayoutRevision rev;
        rev.id = rObj.value(QStringLiteral("id")).toString();
        if (rev.id.isEmpty()) {
            continue;
        }
        rev.name = rObj.value(QStringLiteral("name")).toString();
        rev.createdAt = parseIsoTimestamp(rObj.value(QStringLiteral("createdAt")).toString());
        rev.isAutoDraft = rObj.value(QStringLiteral("isAutoDraft")).toBool(false);
        rev.stateJson = rObj.value(QStringLiteral("state")).toObject();

        // Pre-warm assetCache so instant revision switching works offline from disk too.
        const QSet<QString> revHashes = collectAssetHashesFromStateJson(rev.stateJson);
        for (const QString& hash : revHashes) {
            loadAsset(hash);
        }

        if (rev.id == session.viewedRevisionId) {
            viewedFound = true;
        }
        session.revisions.push_back(std::move(rev));
    }

    if (!viewedFound) {
        session.viewedRevisionId.clear();
    }

    if (outError) {
        outError->clear();
    }
    return session;
}

bool SessionStore::acquireLock(const QString& sessionDir, qint64* outHolderPid)
{
    if (outHolderPid) {
        *outHolderPid = 0;
    }
    if (!ensureDirExists(sessionDir)) {
        return false;
    }

    const qint64 selfPid = currentProcessPid();
    const QString lockPath = QDir(sessionDir).filePath(QStringLiteral(".lock"));
    const QByteArray payload = QByteArray::number(selfPid) + '\n';

    for (int attempt = 0; attempt < 2; ++attempt) {
        QFile lockFile(lockPath);
        if (lockFile.open(QIODevice::WriteOnly | QIODevice::NewOnly)) {
            const bool wroteAll = (lockFile.write(payload) == payload.size()) && lockFile.flush();
            lockFile.close();
            if (!wroteAll) {
                QFile::remove(lockPath);
                return false;
            }
            return true;
        }

        const std::optional<qint64> existingPid = readLockPid(lockPath);
        if (existingPid.has_value()) {
            if (*existingPid == selfPid) {
                return true;
            }
            if (isPidAlive(*existingPid)) {
                if (outHolderPid) {
                    *outHolderPid = *existingPid;
                }
                return false;
            }
        }

        // Stale or malformed lock file: remove and retry atomic creation.
        QFile::remove(lockPath);
    }

    return false;
}

void SessionStore::releaseLock(const QString& sessionDir)
{
    if (sessionDir.isEmpty()) {
        return;
    }
    const QString lockPath = QDir(sessionDir).filePath(QStringLiteral(".lock"));
    if (!QFileInfo::exists(lockPath)) {
        return;
    }

    const qint64 selfPid = currentProcessPid();
    const std::optional<qint64> existingPid = readLockPid(lockPath);
    if (!existingPid.has_value() || *existingPid == selfPid || !isPidAlive(*existingPid)) {
        QFile::remove(lockPath);
    }
}

QString SessionStore::bookmarkRevision(SessionData& session,
                                       const QString& name,
                                       const DocumentState& state,
                                       bool isAutoDraft)
{
    LayoutRevision rev;
    rev.id = generateRevisionId(session);
    const QString trimmedName = name.trimmed();
    if (!trimmedName.isEmpty()) {
        rev.name = trimmedName;
    } else if (isAutoDraft) {
        rev.name = QStringLiteral("Draft (%1)")
                       .arg(QDateTime::currentDateTime().toString(QStringLiteral("HH:mm")));
    } else {
        rev.name = QStringLiteral("Rev %1").arg(session.revisions.size() + 1);
    }
    rev.createdAt = QDateTime::currentDateTimeUtc();
    rev.isAutoDraft = isAutoDraft;

    auto saveAsset = [&session](const QImage& img) -> QString {
        return cacheImageAsset(session, img);
    };
    rev.stateJson = serializeDocumentState(state, saveAsset);

    session.revisions.push_back(std::move(rev));

    if (!isAutoDraft && session.viewedRevisionId.isEmpty()
        && statesMatchExcludingRevisionId(state, session.workingDraft)) {
        session.workingDraftDirty = false;
    }

    return session.revisions.last().id;
}

DocumentState SessionStore::viewRevision(SessionData& session, const QString& revisionId)
{
    if (revisionId.isEmpty()) {
        session.viewedRevisionId.clear();
        return session.workingDraft;
    }

    for (const LayoutRevision& rev : session.revisions) {
        if (rev.id == revisionId) {
            session.viewedRevisionId = rev.id;
            auto loadAsset = [&session](const QString& hash) -> QImage {
                return loadImageAssetFromSession(session, hash);
            };
            DocumentState state = deserializeDocumentState(rev.stateJson, loadAsset);
            state.activeRevisionId = rev.id;
            return state;
        }
    }

    session.viewedRevisionId.clear();
    return session.workingDraft;
}

void SessionStore::beginEditFromCurrentView(SessionData& session, const DocumentState& currentState)
{
    if (!session.viewedRevisionId.isEmpty()) {
        if (session.workingDraftDirty) {
            const QString draftName =
                QStringLiteral("Draft (%1)")
                    .arg(QDateTime::currentDateTime().toString(QStringLiteral("HH:mm")));
            bookmarkRevision(session, draftName, session.workingDraft, true);
        }
        session.viewedRevisionId.clear();
    }

    session.workingDraft = currentState;
    session.workingDraft.activeRevisionId.clear();
    session.workingDraftDirty = true;
}

bool SessionStore::renameRevision(SessionData& session,
                                  const QString& revisionId,
                                  const QString& newName)
{
    const QString trimmed = newName.trimmed();
    if (revisionId.isEmpty() || trimmed.isEmpty()) {
        return false;
    }
    for (LayoutRevision& rev : session.revisions) {
        if (rev.id == revisionId) {
            rev.name = trimmed;
            return true;
        }
    }
    return false;
}

bool SessionStore::deleteRevision(SessionData& session, const QString& revisionId)
{
    if (revisionId.isEmpty()) {
        return false;
    }
    for (int i = 0; i < session.revisions.size(); ++i) {
        if (session.revisions[i].id == revisionId) {
            session.revisions.removeAt(i);
            if (session.viewedRevisionId == revisionId) {
                session.viewedRevisionId.clear();
            }
            return true;
        }
    }
    return false;
}

bool SessionStore::updateRevision(SessionData& session,
                                  const QString& revisionId,
                                  const DocumentState& state)
{
    if (revisionId.isEmpty()) {
        return false;
    }
    for (LayoutRevision& rev : session.revisions) {
        if (rev.id == revisionId) {
            auto saveAsset = [&session](const QImage& img) -> QString {
                return cacheImageAsset(session, img);
            };
            rev.stateJson = serializeDocumentState(state, saveAsset);
            rev.createdAt = QDateTime::currentDateTimeUtc();
            return true;
        }
    }
    return false;
}

QJsonObject SessionStore::serializeDocumentState(const DocumentState& state,
                                                 std::function<QString(const QImage&)> saveAsset)
{
    QJsonObject obj;
    obj.insert(QStringLiteral("slicedPhase"), state.slicedPhase);
    obj.insert(QStringLiteral("activeRevisionId"), state.activeRevisionId);
    obj.insert(QStringLiteral("sliceGraph"), state.sliceGraph.toJson());
    obj.insert(QStringLiteral("chunks"), state.chunks.toJson(std::move(saveAsset)));
    obj.insert(QStringLiteral("markup"), state.markup.toJson());
    return obj;
}

DocumentState SessionStore::deserializeDocumentState(const QJsonObject& obj,
                                                   std::function<QImage(const QString&)> loadAsset)
{
    DocumentState state;
    if (obj.isEmpty()) {
        return state;
    }
    state.slicedPhase = obj.value(QStringLiteral("slicedPhase")).toBool(false);
    state.activeRevisionId = obj.value(QStringLiteral("activeRevisionId")).toString();
    state.sliceGraph = SliceGraph::fromJson(obj.value(QStringLiteral("sliceGraph")).toObject());
    state.chunks =
        ChunkModel::fromJson(obj.value(QStringLiteral("chunks")).toObject(), std::move(loadAsset));
    state.markup = MarkupModel::fromJson(obj.value(QStringLiteral("markup")).toArray());
    return state;
}

QVector<RecentSessionEntry> SessionStore::loadRecents(const QString& recentJsonPath)
{
    if (recentJsonPath.isEmpty()) {
        return {};
    }

    QFile file(recentJsonPath);
    if (!file.exists() || !file.open(QIODevice::ReadOnly)) {
        return {};
    }

    const QByteArray raw = file.readAll();
    if (raw.trimmed().isEmpty()) {
        return {};
    }

    QJsonParseError err{};
    const QJsonDocument doc = QJsonDocument::fromJson(raw, &err);
    if (err.error != QJsonParseError::NoError || !doc.isArray()) {
        return {};
    }

    const QJsonArray arr = doc.array();
    QVector<RecentSessionEntry> entries;
    entries.reserve(arr.size());

    for (const QJsonValue& val : arr) {
        if (!val.isObject()) {
            continue;
        }
        const QJsonObject obj = val.toObject();
        RecentSessionEntry entry;
        entry.sessionDir = obj.value(QStringLiteral("sessionDir")).toString();
        if (entry.sessionDir.isEmpty()) {
            continue;
        }
        entry.title = obj.value(QStringLiteral("title")).toString();
        entry.thumbPath = obj.value(QStringLiteral("thumbPath")).toString();
        entry.updatedAt = parseIsoTimestamp(obj.value(QStringLiteral("updatedAt")).toString());
        entry.chunkCount = std::max(0, obj.value(QStringLiteral("chunkCount")).toInt(0));
        entry.revisionCount = std::max(0, obj.value(QStringLiteral("revisionCount")).toInt(0));
        entries.push_back(std::move(entry));
    }

    return entries;
}

bool SessionStore::recordRecent(const QString& recentJsonPath,
                                const RecentSessionEntry& entry,
                                int maxEntries)
{
    if (recentJsonPath.isEmpty() || entry.sessionDir.isEmpty()) {
        return false;
    }

    QVector<RecentSessionEntry> entries = loadRecents(recentJsonPath);
    const QString targetClean = QDir::cleanPath(entry.sessionDir);

    entries.erase(std::remove_if(entries.begin(),
                                 entries.end(),
                                 [&](const RecentSessionEntry& existing) {
                                     return QDir::cleanPath(existing.sessionDir) == targetClean;
                                 }),
                  entries.end());

    RecentSessionEntry normalized = entry;
    if (!normalized.updatedAt.isValid()) {
        normalized.updatedAt = QDateTime::currentDateTimeUtc();
    }
    entries.prepend(std::move(normalized));

    std::stable_sort(entries.begin(),
                     entries.end(),
                     [](const RecentSessionEntry& a, const RecentSessionEntry& b) {
                         const qint64 aMs = a.updatedAt.isValid() ? a.updatedAt.toMSecsSinceEpoch() : 0;
                         const qint64 bMs = b.updatedAt.isValid() ? b.updatedAt.toMSecsSinceEpoch() : 0;
                         return aMs > bMs;
                     });

    if (maxEntries >= 0 && entries.size() > maxEntries) {
        entries.resize(maxEntries);
    }

    QJsonArray arr;
    for (const RecentSessionEntry& e : entries) {
        QJsonObject obj;
        obj.insert(QStringLiteral("sessionDir"), e.sessionDir);
        obj.insert(QStringLiteral("title"), e.title);
        obj.insert(QStringLiteral("thumbPath"), e.thumbPath);
        obj.insert(QStringLiteral("updatedAt"), formatIsoUtc(e.updatedAt));
        obj.insert(QStringLiteral("chunkCount"), e.chunkCount);
        obj.insert(QStringLiteral("revisionCount"), e.revisionCount);
        arr.append(obj);
    }

    return writeBytesAtomically(recentJsonPath, QJsonDocument(arr).toJson(QJsonDocument::Indented));
}

int SessionStore::pruneManagedSessions(const QString& sessionsRoot, int maxManagedCount)
{
    if (sessionsRoot.isEmpty() || maxManagedCount < 0) {
        return 0;
    }

    const QDir root(sessionsRoot);
    if (!root.exists()) {
        return 0;
    }

    struct Candidate {
        QString dirPath;
        QString dirName;
        QDateTime timestamp;
        QDateTime fileMtime;
    };

    QVector<Candidate> candidates;
    const QFileInfoList dirs = root.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot);

    for (const QFileInfo& info : dirs) {
        if (!info.fileName().endsWith(QLatin1String(".decoupage"))) {
            continue;
        }

        const QString dirPath = info.absoluteFilePath();

        // Never prune a session currently locked by a live process (including self).
        const QString lockPath = QDir(dirPath).filePath(QStringLiteral(".lock"));
        if (QFileInfo::exists(lockPath)) {
            const std::optional<qint64> holder = readLockPid(lockPath);
            if (holder.has_value() && isPidAlive(*holder)) {
                continue;
            }
        }

        QDateTime updatedAt;
        const QString jsonPath = QDir(dirPath).filePath(QStringLiteral("session.json"));
        if (QFileInfo::exists(jsonPath)) {
            QFile file(jsonPath);
            if (!file.open(QIODevice::ReadOnly)) {
                continue; // Unreadable metadata: skip defensively.
            }
            QJsonParseError err{};
            const QJsonDocument doc = QJsonDocument::fromJson(file.readAll(), &err);
            if (err.error != QJsonParseError::NoError || !doc.isObject()) {
                continue; // Corrupt metadata: skip defensively rather than deleting user data.
            }
            const QJsonObject obj = doc.object();
            if (!obj.value(QStringLiteral("isManagedScratch")).toBool(true)) {
                continue; // User-pinned / saved-as project: never prune.
            }
            updatedAt = parseIsoTimestamp(obj.value(QStringLiteral("updatedAt")).toString());
        }

        const QDateTime mtime = info.lastModified();
        if (!updatedAt.isValid()) {
            updatedAt = mtime;
        }

        candidates.push_back(Candidate{dirPath, info.fileName(), updatedAt, mtime});
    }

    if (candidates.size() <= maxManagedCount) {
        return 0;
    }

    std::sort(candidates.begin(),
              candidates.end(),
              [](const Candidate& a, const Candidate& b) {
                  const qint64 aMs = a.timestamp.isValid() ? a.timestamp.toMSecsSinceEpoch() : 0;
                  const qint64 bMs = b.timestamp.isValid() ? b.timestamp.toMSecsSinceEpoch() : 0;
                  if (aMs != bMs) {
                      return aMs > bMs;
                  }
                  if (a.fileMtime != b.fileMtime) {
                      return a.fileMtime > b.fileMtime;
                  }
                  return a.dirName > b.dirName;
              });

    int deleted = 0;
    for (int i = maxManagedCount; i < candidates.size(); ++i) {
        if (QDir(candidates[i].dirPath).removeRecursively()) {
            ++deleted;
        }
    }
    return deleted;
}
