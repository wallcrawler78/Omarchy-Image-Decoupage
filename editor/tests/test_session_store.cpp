#include <QtTest/QtTest>

#include <QColor>
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPainter>
#include <QRegularExpression>
#include <QTemporaryDir>

#include <sys/stat.h>

#include "core/ChunkModel.h"
#include "core/MarkupModel.h"
#include "core/SessionStore.h"
#include "core/SliceGraph.h"
#include "core/UndoCommands.h"

namespace {

QImage makeQuadrantSourceImage()
{
    QImage img(200, 200, QImage::Format_ARGB32);
    img.fill(Qt::transparent);
    QPainter p(&img);
    p.fillRect(QRect(0, 0, 100, 100), QColor(247, 118, 142, 230));
    p.fillRect(QRect(100, 0, 100, 100), QColor(122, 162, 247, 255));
    p.fillRect(QRect(0, 100, 100, 100), QColor(158, 206, 106, 255));
    p.fillRect(QRect(100, 100, 100, 100), QColor(224, 175, 104, 210));
    return img;
}

QImage makeSolidVariantImage(QSize sz, QColor color)
{
    QImage img(sz, QImage::Format_ARGB32);
    img.fill(color);
    return img;
}

bool imagesHaveIdenticalPixels(const QImage& a, const QImage& b)
{
    if (a.isNull() || b.isNull() || a.size() != b.size()) {
        return false;
    }
    return a.convertToFormat(QImage::Format_ARGB32) == b.convertToFormat(QImage::Format_ARGB32);
}

int findChunkByOriginalPos(const ChunkModel& chunks, QPoint topLeft)
{
    for (const Chunk& c : chunks.chunks()) {
        if (c.originalRect.topLeft() == topLeft) {
            return c.id;
        }
    }
    return -1;
}

} // namespace

class TestSessionStore : public QObject {
    Q_OBJECT

private slots:
    void testFullSessionRoundTripAndAssetDeduplication();
    void testRevisionSwitchNeverClobbersDirtyDraft();
    void testStaleLockRecoveryAndCorruptRecents();
    void testPruneKeepsNewestAndNeverTouchesPinned();
    void testSecondSaveSkipsRewritingImmutableSourcePng();
};

void TestSessionStore::testFullSessionRoundTripAndAssetDeduplication()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());

    const QString sessionsRoot = tmp.filePath(QStringLiteral("sessions"));
    const QString sessionDir = SessionStore::createManagedSessionDir(sessionsRoot);
    QVERIFY(!sessionDir.isEmpty());
    QVERIFY(sessionDir.endsWith(QStringLiteral(".decoupage")));
    QVERIFY(QDir(sessionDir).exists());

    const QImage source = makeQuadrantSourceImage();

    SliceGraph graph(source.size());
    QVERIFY(graph.addCut(CutOrientation::Horizontal, QPoint(50, 100), CutMode::Cull));
    QVERIFY(graph.addCut(CutOrientation::Vertical, QPoint(100, 50), CutMode::Cull));
    const QVector<QRect> faces = graph.extractFaces();
    QCOMPARE(faces.size(), 4);

    ChunkModel chunks;
    chunks.applyFromFaces(source, faces);
    QCOMPARE(chunks.chunks().size(), 4);

    const int id1 = findChunkByOriginalPos(chunks, QPoint(0, 0));
    const int id2 = findChunkByOriginalPos(chunks, QPoint(100, 0));
    const int id3 = findChunkByOriginalPos(chunks, QPoint(0, 100));
    const int id4 = findChunkByOriginalPos(chunks, QPoint(100, 100));
    QVERIFY(id1 > 0 && id2 > 0 && id3 > 0 && id4 > 0);

    // Add 2 AI variants onto chunk #1
    const QImage aiV1 = makeSolidVariantImage(QSize(100, 100), QColor(187, 154, 247, 255));
    const QImage aiV2 = makeSolidVariantImage(QSize(100, 100), QColor(125, 207, 255, 200));
    QVERIFY(chunks.appendChunkVariant(
        id1,
        ChunkVariant{QStringLiteral("v1"),
                     aiV1,
                     QStringLiteral("Replace icon with cog"),
                     QStringLiteral("agy"),
                     QRect(10, 10, 32, 32),
                     {}}));
    QVERIFY(chunks.appendChunkVariant(
        id1,
        ChunkVariant{QStringLiteral("v2"),
                     aiV2,
                     QStringLiteral("Clean minimal cog"),
                     QStringLiteral("claude"),
                     QRect(12, 12, 28, 28),
                     {}}));
    QVERIFY(chunks.setActiveVariant(id1, 1));

    // Exercise pinned, ghosted, staged, opacity, groupId, and position
    chunks.setPinned({id2}, true);
    chunks.setOpacity({id2}, 0.65);
    chunks.setGhosted({id3}, true);
    QVERIFY(chunks.applyPositions({{id3, QPoint(40, 40)}}));
    chunks.setStaged({id4}, true);
    const int groupId = chunks.groupChunks({id1, id2});
    QVERIFY(groupId > 0);

    MarkupModel markup;
    MarkupItem arrow;
    arrow.kind = MarkupKind::Arrow;
    arrow.points = {QPointF(-20.0, 50.0), QPointF(40.0, 50.0)};
    arrow.color = QColor(0xf7, 0x76, 0x8e);
    markup.addItem(arrow);

    MarkupItem badge;
    badge.kind = MarkupKind::CalloutBadge;
    badge.points = {QPointF(150.0, 40.0)};
    badge.badgeNumber = 1;
    badge.text = QStringLiteral("Keep aligned");
    markup.addItem(badge);

    SessionData session;
    session.sessionDir = sessionDir;
    session.title = QStringLiteral("Dashboard Cut");
    session.sourceImage = source;
    session.isManagedScratch = true;

    DocumentState rev1State;
    rev1State.slicedPhase = true;
    rev1State.sliceGraph = graph;
    rev1State.chunks = chunks;
    rev1State.markup = markup;

    const QString rev1Id = SessionStore::bookmarkRevision(session, QStringLiteral("Rev 1"), rev1State);
    QVERIFY(!rev1Id.isEmpty());

    DocumentState rev2State = rev1State;
    QVERIFY(rev2State.chunks.applyPositions({{id1, QPoint(0, -16)}}));
    const QString rev2Id = SessionStore::bookmarkRevision(session, QStringLiteral("Rev 2"), rev2State);
    QVERIFY(!rev2Id.isEmpty());

    DocumentState rev3State = rev2State;
    MarkupItem note;
    note.kind = MarkupKind::Text;
    note.points = {QPointF(10.0, 220.0)};
    note.text = QStringLiteral("Tighten footer");
    rev3State.markup.addItem(note);
    rev3State.chunks.setOpacity({id3}, 0.8);
    const QString rev3Id = SessionStore::bookmarkRevision(session, QStringLiteral("Rev 3"), rev3State);
    QVERIFY(!rev3Id.isEmpty());

    session.workingDraft = rev3State;
    session.workingDraftDirty = false;

    QImage thumb(64, 64, QImage::Format_ARGB32);
    thumb.fill(QColor(0x1a, 0x1b, 0x26));
    QVERIFY(SessionStore::saveSession(session, thumb));

    // Verify bundle layout and zero-duplication SHA-256 PNG assets (4 v0s + 2 AI variants = 6 PNGs)
    QVERIFY(QFileInfo::exists(QDir(sessionDir).filePath(QStringLiteral("session.json"))));
    QVERIFY(QFileInfo::exists(QDir(sessionDir).filePath(QStringLiteral("source.png"))));
    QVERIFY(QFileInfo::exists(QDir(sessionDir).filePath(QStringLiteral("thumb.png"))));

    const QDir assetsDir(QDir(sessionDir).filePath(QStringLiteral("assets")));
    QVERIFY(assetsDir.exists());
    const QStringList assetFiles = assetsDir.entryList(QDir::Files);
    QCOMPARE(assetFiles.size(), 6);
    const QRegularExpression shaRe(QStringLiteral("^[0-9a-f]{64}\\.png$"));
    for (const QString& fname : assetFiles) {
        QVERIFY2(shaRe.match(fname).hasMatch(), qPrintable(fname));
    }

    // Saving a second time must not create duplicate asset files
    QVERIFY(SessionStore::saveSession(session, thumb));
    QCOMPARE(assetsDir.entryList(QDir::Files).size(), 6);

    // Reload from disk and verify full fidelity
    QString loadErr;
    std::optional<SessionData> reloadedOpt = SessionStore::loadSession(sessionDir, &loadErr);
    QVERIFY2(reloadedOpt.has_value(), qPrintable(loadErr));
    SessionData reloaded = *reloadedOpt;

    QCOMPARE(reloaded.title, session.title);
    QCOMPARE(reloaded.isManagedScratch, true);
    QVERIFY(imagesHaveIdenticalPixels(reloaded.sourceImage, source));
    QCOMPARE(reloaded.workingDraft.slicedPhase, true);
    QCOMPARE(reloaded.workingDraft.sliceGraph, session.workingDraft.sliceGraph);
    QCOMPARE(reloaded.workingDraft.markup, session.workingDraft.markup);
    QCOMPARE(reloaded.workingDraft.chunks.chunks().size(), 4);
    QCOMPARE(reloaded.workingDraft.chunks.nextChunkId(), session.workingDraft.chunks.nextChunkId());

    const Chunk* r1 = reloaded.workingDraft.chunks.find(id1);
    const Chunk* r2 = reloaded.workingDraft.chunks.find(id2);
    const Chunk* r3 = reloaded.workingDraft.chunks.find(id3);
    const Chunk* r4 = reloaded.workingDraft.chunks.find(id4);
    QVERIFY(r1 && r2 && r3 && r4);

    QCOMPARE(r1->pos, QPoint(0, -16));
    QCOMPARE(r1->opacity, 1.0);
    QCOMPARE(r1->groupId, groupId);
    QCOMPARE(r1->variants.size(), 3);
    QCOMPARE(r1->activeVariant, 1);
    QVERIFY(!r1->variants[0].assetHash.isEmpty());
    QCOMPARE(r1->variants[1].id, QStringLiteral("v1"));
    QCOMPARE(r1->variants[1].prompt, QStringLiteral("Replace icon with cog"));
    QCOMPARE(r1->variants[1].provider, QStringLiteral("agy"));
    QCOMPARE(r1->variants[1].subRegion, QRect(10, 10, 32, 32));
    QVERIFY(imagesHaveIdenticalPixels(r1->variants[1].image, aiV1));
    QCOMPARE(r1->variants[2].id, QStringLiteral("v2"));
    QVERIFY(imagesHaveIdenticalPixels(r1->variants[2].image, aiV2));

    QVERIFY(r2->pinned);
    QCOMPARE(r2->opacity, 0.65);
    QCOMPARE(r2->groupId, groupId);

    QVERIFY(r3->ghosted);
    QCOMPARE(r3->pos, QPoint(40, 40));
    QCOMPARE(r3->opacity, 0.8);

    QVERIFY(r4->staged);
    QCOMPARE(r4->groupId, 0);

    // Verify all 3 revisions reload cleanly and restore exact states via viewRevision()
    QCOMPARE(reloaded.revisions.size(), 3);
    QCOMPARE(reloaded.revisions[0].id, rev1Id);
    QCOMPARE(reloaded.revisions[0].name, QStringLiteral("Rev 1"));
    QCOMPARE(reloaded.revisions[1].id, rev2Id);
    QCOMPARE(reloaded.revisions[2].id, rev3Id);

    const DocumentState loadedRev1 = SessionStore::viewRevision(reloaded, rev1Id);
    QCOMPARE(loadedRev1.activeRevisionId, rev1Id);
    QCOMPARE(loadedRev1.sliceGraph, rev1State.sliceGraph);
    QCOMPARE(loadedRev1.markup, rev1State.markup);
    QCOMPARE(loadedRev1.chunks.find(id1)->pos, QPoint(0, 0));
    QCOMPARE(loadedRev1.chunks.find(id3)->opacity, 1.0);
    QVERIFY(imagesHaveIdenticalPixels(loadedRev1.chunks.find(id1)->variants[1].image, aiV1));

    const DocumentState loadedRev2 = SessionStore::viewRevision(reloaded, rev2Id);
    QCOMPARE(loadedRev2.chunks.find(id1)->pos, QPoint(0, -16));
    QCOMPARE(loadedRev2.markup, rev2State.markup);

    const DocumentState loadedRev3 = SessionStore::viewRevision(reloaded, rev3Id);
    QCOMPARE(loadedRev3.markup, rev3State.markup);
    QCOMPARE(loadedRev3.chunks.find(id3)->opacity, 0.8);

    // Verify "Save Session As" to a brand-new .decoupage dir copies all deduplicated assets
    const QString saveAsDir = tmp.filePath(QStringLiteral("pinned_project.decoupage"));
    reloaded.sessionDir = saveAsDir;
    reloaded.isManagedScratch = false;
    QVERIFY(SessionStore::saveSession(reloaded, thumb));
    QCOMPARE(QDir(QDir(saveAsDir).filePath(QStringLiteral("assets"))).entryList(QDir::Files).size(), 6);
    const std::optional<SessionData> saveAsReloaded = SessionStore::loadSession(saveAsDir);
    QVERIFY(saveAsReloaded.has_value());
    QCOMPARE(saveAsReloaded->isManagedScratch, false);
    QCOMPARE(saveAsReloaded->revisions.size(), 3);
}

void TestSessionStore::testRevisionSwitchNeverClobbersDirtyDraft()
{
    const QImage source = makeQuadrantSourceImage();
    SliceGraph graph(source.size());
    QVERIFY(graph.addCut(CutOrientation::Vertical, QPoint(100, 50), CutMode::Cull));

    ChunkModel baseChunks;
    baseChunks.applyFromFaces(source, graph.extractFaces());
    QCOMPARE(baseChunks.chunks().size(), 2);
    const int leftId = findChunkByOriginalPos(baseChunks, QPoint(0, 0));
    QVERIFY(leftId > 0);

    DocumentState rev1State;
    rev1State.slicedPhase = true;
    rev1State.sliceGraph = graph;
    rev1State.chunks = baseChunks;

    SessionData session;
    session.title = QStringLiteral("Revision Safety");
    session.sourceImage = source;

    const QString rev1Id = SessionStore::bookmarkRevision(session, QStringLiteral("Rev 1"), rev1State);
    QVERIFY(!rev1Id.isEmpty());

    // Edit Working Draft and mark it dirty
    session.workingDraft = rev1State;
    QVERIFY(session.workingDraft.chunks.applyPositions({{leftId, QPoint(-48, 0)}}));
    MarkupItem dirtyBadge;
    dirtyBadge.kind = MarkupKind::CalloutBadge;
    dirtyBadge.points = {QPointF(20.0, 20.0)};
    dirtyBadge.badgeNumber = 1;
    session.workingDraft.markup.addItem(dirtyBadge);
    session.workingDraftDirty = true;
    QVERIFY(session.viewedRevisionId.isEmpty());

    // Switch view to Rev 1 -> Working Draft stays intact and dirty
    const DocumentState viewedRev1 = SessionStore::viewRevision(session, rev1Id);
    QCOMPARE(session.viewedRevisionId, rev1Id);
    QCOMPARE(viewedRev1.activeRevisionId, rev1Id);
    QCOMPARE(viewedRev1.chunks.find(leftId)->pos, QPoint(0, 0));
    QVERIFY(viewedRev1.markup.isEmpty());
    QCOMPARE(session.workingDraft.chunks.find(leftId)->pos, QPoint(-48, 0));
    QCOMPARE(session.workingDraft.markup.items().size(), 1);
    QVERIFY(session.workingDraftDirty);

    // Toggling back to Working Draft without editing returns untouched dirty draft
    const DocumentState backToDraft = SessionStore::viewRevision(session, QString());
    QVERIFY(session.viewedRevisionId.isEmpty());
    QCOMPARE(backToDraft.chunks.find(leftId)->pos, QPoint(-48, 0));
    QCOMPARE(backToDraft.markup.items().size(), 1);

    // Switch back to Rev 1, then begin editing Rev 1
    const DocumentState rev1Again = SessionStore::viewRevision(session, rev1Id);
    QCOMPARE(session.viewedRevisionId, rev1Id);
    SessionStore::beginEditFromCurrentView(session, rev1Again);

    // Previous dirty draft must be auto-bookmarked as "Draft (...)"
    QCOMPARE(session.revisions.size(), 2);
    const LayoutRevision& autoDraft = session.revisions.last();
    QVERIFY(autoDraft.isAutoDraft);
    QVERIFY2(autoDraft.name.startsWith(QStringLiteral("Draft (")), qPrintable(autoDraft.name));

    // Active view is now the newly forked Working Draft containing Rev 1's geometry
    QVERIFY(session.viewedRevisionId.isEmpty());
    QVERIFY(session.workingDraft.activeRevisionId.isEmpty());
    QCOMPARE(session.workingDraft.chunks.find(leftId)->pos, QPoint(0, 0));
    QVERIFY(session.workingDraft.markup.isEmpty());
    QVERIFY(session.workingDraftDirty);

    // Modify forked Working Draft and verify Rev 1 and auto-draft remain immutable
    QVERIFY(session.workingDraft.chunks.applyPositions({{leftId, QPoint(-16, 24)}}));

    const DocumentState checkRev1 = SessionStore::viewRevision(session, rev1Id);
    QCOMPARE(checkRev1.chunks.find(leftId)->pos, QPoint(0, 0));
    QVERIFY(checkRev1.markup.isEmpty());

    const DocumentState checkAutoDraft = SessionStore::viewRevision(session, autoDraft.id);
    QCOMPARE(checkAutoDraft.chunks.find(leftId)->pos, QPoint(-48, 0));
    QCOMPARE(checkAutoDraft.markup.items().size(), 1);

    // Test renameRevision, updateRevision, and deleteRevision helpers
    QVERIFY(SessionStore::renameRevision(session, autoDraft.id, QStringLiteral("Saved Old Draft")));
    QCOMPARE(session.revisions[1].name, QStringLiteral("Saved Old Draft"));

    DocumentState updatedRev1 = checkRev1;
    QVERIFY(updatedRev1.chunks.applyPositions({{leftId, QPoint(-10, 0)}}));
    QVERIFY(SessionStore::updateRevision(session, rev1Id, updatedRev1));
    QCOMPARE(SessionStore::viewRevision(session, rev1Id).chunks.find(leftId)->pos, QPoint(-10, 0));

    QVERIFY(SessionStore::deleteRevision(session, rev1Id));
    QCOMPARE(session.revisions.size(), 1);
    QVERIFY(session.viewedRevisionId.isEmpty());
    QVERIFY(!SessionStore::deleteRevision(session, QStringLiteral("nonexistent")));
}

void TestSessionStore::testStaleLockRecoveryAndCorruptRecents()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());

    const QString sessionDir = SessionStore::createManagedSessionDir(tmp.filePath(QStringLiteral("sessions")));
    QVERIFY(!sessionDir.isEmpty());
    const QString lockPath = QDir(sessionDir).filePath(QStringLiteral(".lock"));

    // 1. Stale lock from dead PID 9999999 recovers cleanly
    {
        QFile lockFile(lockPath);
        QVERIFY(lockFile.open(QIODevice::WriteOnly | QIODevice::Truncate));
        lockFile.write("9999999\n");
    }

    qint64 holderPid = -1;
    QVERIFY(SessionStore::acquireLock(sessionDir, &holderPid));
    QCOMPARE(holderPid, qint64(0));

    // Re-entrant acquire from current process succeeds
    QVERIFY(SessionStore::acquireLock(sessionDir, &holderPid));

    // Release removes lock owned by current process
    SessionStore::releaseLock(sessionDir);
    QVERIFY(!QFileInfo::exists(lockPath));

    // 2. Live lock held by another PID (/proc/1 exists on Linux) is respected
    const qint64 otherLivePid = 1;
    QVERIFY(QCoreApplication::applicationPid() != otherLivePid);
    QVERIFY(QFileInfo::exists(QStringLiteral("/proc/1")));
    {
        QFile lockFile(lockPath);
        QVERIFY(lockFile.open(QIODevice::WriteOnly | QIODevice::Truncate));
        lockFile.write("1\n");
    }
    QVERIFY(!SessionStore::acquireLock(sessionDir, &holderPid));
    QCOMPARE(holderPid, otherLivePid);
    // releaseLock must not delete another live process's lock
    SessionStore::releaseLock(sessionDir);
    QVERIFY(QFileInfo::exists(lockPath));

    // Corrupt lock recovers cleanly
    {
        QFile lockFile(lockPath);
        QVERIFY(lockFile.open(QIODevice::WriteOnly | QIODevice::Truncate));
        lockFile.write("corrupt-garbage");
    }
    QVERIFY(SessionStore::acquireLock(sessionDir, &holderPid));
    SessionStore::releaseLock(sessionDir);
    QVERIFY(!QFileInfo::exists(lockPath));

    // 3. Corrupt recent.json recovers gracefully and repairs atomically
    const QString recentPath = tmp.filePath(QStringLiteral("recent.json"));
    {
        QFile rf(recentPath);
        QVERIFY(rf.open(QIODevice::WriteOnly | QIODevice::Truncate));
        rf.write("{not valid json[[[");
    }
    QVERIFY(SessionStore::loadRecents(recentPath).isEmpty());

    {
        QFile rf(recentPath);
        QVERIFY(rf.open(QIODevice::WriteOnly | QIODevice::Truncate));
        rf.write("{\"wrong\":\"object\"}");
    }
    QVERIFY(SessionStore::loadRecents(recentPath).isEmpty());

    RecentSessionEntry entry1;
    entry1.sessionDir = sessionDir;
    entry1.title = QStringLiteral("Recovered Session");
    entry1.thumbPath = QDir(sessionDir).filePath(QStringLiteral("thumb.png"));
    entry1.updatedAt = QDateTime::currentDateTimeUtc();
    entry1.chunkCount = 4;
    entry1.revisionCount = 2;
    QVERIFY(SessionStore::recordRecent(recentPath, entry1, 10));

    // Verify exact pinned JSON keys in recent.json
    {
        QFile rf(recentPath);
        QVERIFY(rf.open(QIODevice::ReadOnly));
        const QJsonDocument doc = QJsonDocument::fromJson(rf.readAll());
        QVERIFY(doc.isArray());
        QCOMPARE(doc.array().size(), 1);
        const QJsonObject obj = doc.array().at(0).toObject();
        QCOMPARE(obj.value(QStringLiteral("sessionDir")).toString(), sessionDir);
        QCOMPARE(obj.value(QStringLiteral("title")).toString(), QStringLiteral("Recovered Session"));
        QCOMPARE(obj.value(QStringLiteral("thumbPath")).toString(), entry1.thumbPath);
        QVERIFY(!obj.value(QStringLiteral("updatedAt")).toString().isEmpty());
        QCOMPARE(obj.value(QStringLiteral("chunkCount")).toInt(), 4);
        QCOMPARE(obj.value(QStringLiteral("revisionCount")).toInt(), 2);
    }

    const QVector<RecentSessionEntry> recents = SessionStore::loadRecents(recentPath);
    QCOMPARE(recents.size(), 1);
    QCOMPARE(recents.first().sessionDir, entry1.sessionDir);
    QCOMPARE(recents.first().title, entry1.title);
    QCOMPARE(recents.first().chunkCount, 4);
    QCOMPARE(recents.first().revisionCount, 2);

    // Verify deduplication on same sessionDir and maxEntries cap
    RecentSessionEntry entry1Updated = entry1;
    entry1Updated.title = QStringLiteral("Updated Title");
    entry1Updated.updatedAt = entry1.updatedAt.addSecs(10);
    QVERIFY(SessionStore::recordRecent(recentPath, entry1Updated, 2));
    QCOMPARE(SessionStore::loadRecents(recentPath).size(), 1);
    QCOMPARE(SessionStore::loadRecents(recentPath).first().title, QStringLiteral("Updated Title"));

    RecentSessionEntry entry2 = entry1;
    entry2.sessionDir = tmp.filePath(QStringLiteral("sessions/b.decoupage"));
    entry2.title = QStringLiteral("Second");
    entry2.updatedAt = entry1.updatedAt.addSecs(20);
    QVERIFY(SessionStore::recordRecent(recentPath, entry2, 2));

    RecentSessionEntry entry3 = entry1;
    entry3.sessionDir = tmp.filePath(QStringLiteral("sessions/c.decoupage"));
    entry3.title = QStringLiteral("Third");
    entry3.updatedAt = entry1.updatedAt.addSecs(30);
    QVERIFY(SessionStore::recordRecent(recentPath, entry3, 2));

    const QVector<RecentSessionEntry> capped = SessionStore::loadRecents(recentPath);
    QCOMPARE(capped.size(), 2);
    QCOMPARE(capped.at(0).title, QStringLiteral("Third"));
    QCOMPARE(capped.at(1).title, QStringLiteral("Second"));
}

void TestSessionStore::testPruneKeepsNewestAndNeverTouchesPinned()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());

    const QString sessionsRoot = tmp.filePath(QStringLiteral("sessions"));
    const QImage thumb = makeSolidVariantImage(QSize(16, 16), Qt::darkBlue);

    QStringList managedDirs;
    for (int i = 0; i < 6; ++i) {
        const QString dir = SessionStore::createManagedSessionDir(sessionsRoot);
        QVERIFY(!dir.isEmpty());
        SessionData s;
        s.sessionDir = dir;
        s.title = QStringLiteral("Managed %1").arg(i);
        s.isManagedScratch = true;
        QVERIFY(SessionStore::saveSession(s, thumb));
        managedDirs.push_back(dir);
        QTest::qWait(15);
    }

    // Create 2 user-pinned / saved-as sessions inside sessionsRoot (should NEVER be pruned)
    QStringList pinnedDirs;
    for (int i = 0; i < 2; ++i) {
        const QString dir = SessionStore::createManagedSessionDir(sessionsRoot);
        QVERIFY(!dir.isEmpty());
        SessionData s;
        s.sessionDir = dir;
        s.title = QStringLiteral("Pinned %1").arg(i);
        s.isManagedScratch = false;
        QVERIFY(SessionStore::saveSession(s, thumb));
        pinnedDirs.push_back(dir);
    }

    // Also create a locked managed session (should NEVER be pruned while locked)
    const QString lockedDir = SessionStore::createManagedSessionDir(sessionsRoot);
    QVERIFY(!lockedDir.isEmpty());
    {
        SessionData s;
        s.sessionDir = lockedDir;
        s.title = QStringLiteral("Locked Active");
        s.isManagedScratch = true;
        QVERIFY(SessionStore::saveSession(s, thumb));
        QVERIFY(SessionStore::acquireLock(lockedDir));
    }

    const int prunedCount = SessionStore::pruneManagedSessions(sessionsRoot, 3);
    QCOMPARE(prunedCount, 3);

    // Oldest 3 managed unlocked sessions deleted; newest 3 survive
    for (int i = 0; i < 3; ++i) {
        QVERIFY(!QDir(managedDirs[i]).exists());
    }
    for (int i = 3; i < 6; ++i) {
        QVERIFY(QDir(managedDirs[i]).exists());
    }

    // Pinned and locked sessions remain untouched
    for (const QString& pinned : pinnedDirs) {
        QVERIFY(QDir(pinned).exists());
    }
    QVERIFY(QDir(lockedDir).exists());
    SessionStore::releaseLock(lockedDir);
}

void TestSessionStore::testSecondSaveSkipsRewritingImmutableSourcePng()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());

    const QString sessionDir = SessionStore::createManagedSessionDir(tmp.filePath(QStringLiteral("sessions")));
    QVERIFY(!sessionDir.isEmpty());

    SessionData session;
    session.sessionDir = sessionDir;
    session.title = QStringLiteral("Tall Capture Perf");
    session.sourceImage = makeQuadrantSourceImage();
    session.workingDraft.slicedPhase = false;
    session.workingDraft.sliceGraph = SliceGraph(session.sourceImage.size());

    const QImage thumb = makeSolidVariantImage(QSize(64, 64), Qt::black);
    QVERIFY(SessionStore::saveSession(session, thumb));

    const QByteArray sourcePathUtf8 = QDir(sessionDir).filePath(QStringLiteral("source.png")).toUtf8();
    struct stat stBefore{};
    QCOMPARE(::stat(sourcePathUtf8.constData(), &stBefore), 0);

    QTest::qWait(25);
    MarkupItem stroke;
    stroke.kind = MarkupKind::Rect;
    stroke.rect = QRectF(10, 10, 30, 20);
    session.workingDraft.markup.addItem(stroke);
    QVERIFY(SessionStore::saveSession(session, thumb));

    struct stat stAfter{};
    QCOMPARE(::stat(sourcePathUtf8.constData(), &stAfter), 0);
    QCOMPARE(stAfter.st_ino, stBefore.st_ino);
    QCOMPARE(stAfter.st_mtim.tv_sec, stBefore.st_mtim.tv_sec);
    QCOMPARE(stAfter.st_mtim.tv_nsec, stBefore.st_mtim.tv_nsec);
}

QTEST_MAIN(TestSessionStore)
#include "test_session_store.moc"
