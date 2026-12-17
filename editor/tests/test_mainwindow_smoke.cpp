#include <QtTest/QtTest>

#include <QButtonGroup>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QDialog>
#include <QDir>
#include <QFileInfo>
#include <QGuiApplication>
#include <QImage>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QSet>
#include <QSignalSpy>
#include <QSlider>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QToolButton>

#include <unistd.h>

#include "core/Exporter.h"
#include "core/SessionStore.h"
#include "settings/AppConfig.h"
#include "settings/KeybindManager.h"
#include "ui/AiPromptPopup.h"
#include "ui/CanvasView.h"
#include "ui/MainWindow.h"
#include "ui/SpringAnimator.h"

namespace {

QImage makeTestQuadrantImage(QSize size = QSize(240, 180))
{
    QImage img(size, QImage::Format_ARGB32);
    img.fill(QColor(0x1a, 0x1b, 0x26));
    QPainter p(&img);
    const int hw = size.width() / 2;
    const int hh = size.height() / 2;
    p.fillRect(0, 0, hw, hh, QColor(0xf7, 0x76, 0x8e));
    p.fillRect(hw, 0, size.width() - hw, hh, QColor(0x7a, 0xa2, 0xf7));
    p.fillRect(0, hh, hw, size.height() - hh, QColor(0x9e, 0xce, 0x6a));
    p.fillRect(hw, hh, size.width() - hw, size.height() - hh, QColor(0xe0, 0xaf, 0x68));
    return img;
}

StoragePaths makeIsolatedPaths(const QTemporaryDir& tmp)
{
    StoragePaths p;
    p.configPath = tmp.filePath(QStringLiteral("cfg/config.json"));
    p.secretsPath = tmp.filePath(QStringLiteral("cfg/secrets.json"));
    p.sessionsDir = tmp.filePath(QStringLiteral("data/sessions"));
    p.recentPath = tmp.filePath(QStringLiteral("data/recent.json"));
    return p;
}

int findChunkIdByOriginalPos(const ChunkModel& chunks, QPoint origTopLeft)
{
    for (const Chunk& c : chunks.chunks()) {
        if (c.originalRect.topLeft() == origTopLeft) {
            return c.id;
        }
    }
    return -1;
}

} // namespace

class TestMainWindowSmoke : public QObject {
    Q_OBJECT

private slots:
    void testOpenImageSliceApplyStageAndRevisionFlow();
    void testSplitToolbarAutoLayerSwitch();
    void testAutoSaveAndExportToTempFolder();
    void testAiPromptPopupAndImmutableRevisionFork();
    void testDeleteViewedRevisionPreservesWorkingDraftAndGuardsUndo();
    void testUndoRedoAfterImmutableRevisionEditDoesNotDuplicateDraft();
    void testClickingActiveLayerAndRevisionPillsKeepsThemChecked();
    void testAiFillContextAndMaskAlignmentOutsideExportBounds();
    void testPhase1ExportClipboardThumbnailAndSingleUnslicedSlices();
    void testTabLayerToggleFocusAndLeftDockLayout();
    void testSaveSessionAsLockSafetySameDirReopenRevisionNamingAndSessionJsonOpen();
    void testErrorStatusSelectableCopyButtonExportFlashAndFriendlyTitle();
    void testInAppCaptureButtonsAndHelperRoundTrip();
    void testRichTooltipsQuickGuideAndScrollCaptureGuide();
    void testCloseButtonCopyAndCloseAndSessionFlush();
};

void TestMainWindowSmoke::testOpenImageSliceApplyStageAndRevisionFlow()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());

    const QString pngPath = tmp.filePath(QStringLiteral("sample_ui.png"));
    QVERIFY(makeTestQuadrantImage(QSize(240, 180)).save(pngPath, "PNG"));

    MainWindow win(makeIsolatedPaths(tmp));
    win.config().defaultExportDir = tmp.filePath(QStringLiteral("exports"));
    win.resize(1280, 800);
    win.show();
    QVERIFY(QTest::qWaitForWindowExposed(&win));

    QVERIFY(win.openImageFile(pngPath));
    QVERIFY(!win.session().sessionDir.isEmpty());
    QVERIFY(win.session().sourceImage.size() == QSize(240, 180));

    // Slice H + Slice V via real toolbar buttons + canvas clicks, then Apply Cuts
    QToolButton* sliceHBtn = win.actionButton(ActionId::SliceH);
    QToolButton* sliceVBtn = win.actionButton(ActionId::SliceV);
    QToolButton* applyBtn = win.actionButton(ActionId::ApplyCuts);
    QVERIFY(sliceHBtn && sliceVBtn && applyBtn);

    QTest::mouseClick(sliceHBtn, Qt::LeftButton);
    QCOMPARE(win.canvas()->activeTool(), EditorTool::SliceH);
    const QPoint midWidget = win.canvas()->canvasToWidget(QPointF(120.0, 90.0)).toPoint();
    QTest::mouseClick(win.canvas(), Qt::LeftButton, Qt::NoModifier, midWidget);

    QTest::mouseClick(sliceVBtn, Qt::LeftButton);
    QCOMPARE(win.canvas()->activeTool(), EditorTool::SliceV);
    QTest::mouseClick(win.canvas(), Qt::LeftButton, Qt::NoModifier, midWidget);

    QTest::mouseClick(applyBtn, Qt::LeftButton);
    QVERIFY(win.session().workingDraft.slicedPhase);
    QCOMPARE(win.session().workingDraft.chunks.chunks().size(), 4);
    QCOMPARE(win.session().workingDraft.chunks.activeChunkIds().size(), 4);

    const int chunk1Id = findChunkIdByOriginalPos(win.session().workingDraft.chunks, QPoint(0, 0));
    const int chunk2Id = findChunkIdByOriginalPos(win.session().workingDraft.chunks, QPoint(120, 0));
    QVERIFY(chunk1Id > 0 && chunk2Id > 0);

    // Stage chunk #1 to Staging Tray -> 3 active + 1 staged
    win.canvas()->selectChunks({chunk1Id});
    QToolButton* stageBtn = win.actionButton(ActionId::StageChunk);
    QVERIFY(stageBtn && stageBtn->isEnabled());
    QTest::mouseClick(stageBtn, Qt::LeftButton);

    QCOMPARE(win.session().workingDraft.chunks.activeChunkIds().size(), 3);
    QCOMPARE(win.session().workingDraft.chunks.stagedChunkIds().size(), 1);
    QCOMPARE(win.session().workingDraft.chunks.stagedChunkIds().first(), chunk1Id);

    // Click Staging Tray card -> restores chunk #1 cleanly -> 4 active
    QPushButton* trayCard = win.stagingTrayCardButton(chunk1Id);
    QVERIFY(trayCard);
    QTest::mouseClick(trayCard, Qt::LeftButton);
    QCOMPARE(win.session().workingDraft.chunks.activeChunkIds().size(), 4);
    QCOMPARE(win.session().workingDraft.chunks.stagedChunkIds().size(), 0);
    QVERIFY(win.stagingTrayCardButton(chunk1Id) == nullptr);

    // Save Rev 1
    QPushButton* saveRevBtn = win.saveRevisionButton();
    QVERIFY(saveRevBtn);
    QTest::mouseClick(saveRevBtn, Qt::LeftButton);
    QCOMPARE(win.session().revisions.size(), 1);
    const QString rev1Id = win.session().revisions.first().id;
    QVERIFY(win.revisionButton(rev1Id) != nullptr);

    // Move chunk #2 -> Rev 1 remains unchanged, Working Draft gets moved pos
    const QPoint chunk2Rev1Pos = win.session().workingDraft.chunks.find(chunk2Id)->pos;
    win.canvas()->selectChunks({chunk2Id});
    QVERIFY(win.triggerAction(ActionId::MoveRight));
    const QPoint chunk2Rev2Pos = win.session().workingDraft.chunks.find(chunk2Id)->pos;
    QVERIFY(chunk2Rev2Pos.x() > chunk2Rev1Pos.x());

    // Save Rev 2
    QTest::mouseClick(saveRevBtn, Qt::LeftButton);
    QCOMPARE(win.session().revisions.size(), 2);
    const QString rev2Id = win.session().revisions.at(1).id;
    QVERIFY(win.revisionButton(rev2Id) != nullptr);

    // Toggle PrevRevision -> chunk #2 returns to Rev 1 spot cleanly, undo() toggles back to Rev 2
    QVERIFY(win.triggerAction(ActionId::PrevRevision));
    QCOMPARE(win.session().viewedRevisionId, rev1Id);
    QCOMPARE(win.documentState().chunks.find(chunk2Id)->pos, chunk2Rev1Pos);
    QCOMPARE(win.session().workingDraft.chunks.find(chunk2Id)->pos, chunk2Rev2Pos);

    win.undoStack()->undo();
    QVERIFY(win.session().viewedRevisionId.isEmpty());
    QCOMPARE(win.documentState().chunks.find(chunk2Id)->pos, chunk2Rev2Pos);

    // Also verify NextRevision from Rev 1 -> Rev 2, then PrevRevision -> Rev 1 -> undo() -> Rev 2
    QVERIFY(win.triggerAction(ActionId::PrevRevision));
    QCOMPARE(win.session().viewedRevisionId, rev1Id);
    QVERIFY(win.triggerAction(ActionId::NextRevision));
    QCOMPARE(win.session().viewedRevisionId, rev2Id);
    QCOMPARE(win.documentState().chunks.find(chunk2Id)->pos, chunk2Rev2Pos);
    QVERIFY(win.triggerAction(ActionId::PrevRevision));
    QCOMPARE(win.session().viewedRevisionId, rev1Id);
    QCOMPARE(win.documentState().chunks.find(chunk2Id)->pos, chunk2Rev1Pos);
    win.undoStack()->undo();
    QCOMPARE(win.session().viewedRevisionId, rev2Id);
    QCOMPARE(win.documentState().chunks.find(chunk2Id)->pos, chunk2Rev2Pos);
}

void TestMainWindowSmoke::testSplitToolbarAutoLayerSwitch()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());

    const QString pngPath = tmp.filePath(QStringLiteral("layers.png"));
    QVERIFY(makeTestQuadrantImage(QSize(160, 120)).save(pngPath, "PNG"));

    MainWindow win(makeIsolatedPaths(tmp));
    win.resize(1200, 760);
    win.show();
    QVERIFY(QTest::qWaitForWindowExposed(&win));
    QVERIFY(win.openImageFile(pngPath));

    QCOMPARE(win.canvas()->activeLayer(), ActiveLayer::Chunks);
    QVERIFY(win.chunksLayerButton()->isChecked());
    QVERIFY(!win.markupLayerButton()->isChecked());

    QToolButton* pencilBtn = win.actionButton(ActionId::MarkupPencil);
    QToolButton* moveBtn = win.actionButton(ActionId::SelectMove);
    QVERIFY(pencilBtn && moveBtn);

    QTest::mouseClick(pencilBtn, Qt::LeftButton);
    QCOMPARE(win.canvas()->activeLayer(), ActiveLayer::Markup);
    QCOMPARE(win.canvas()->activeTool(), EditorTool::MarkupPencil);
    QVERIFY(win.markupLayerButton()->isChecked());
    QVERIFY(!win.chunksLayerButton()->isChecked());

    QTest::mouseClick(moveBtn, Qt::LeftButton);
    QCOMPARE(win.canvas()->activeLayer(), ActiveLayer::Chunks);
    QCOMPARE(win.canvas()->activeTool(), EditorTool::SelectMove);
    QVERIFY(win.chunksLayerButton()->isChecked());
    QVERIFY(!win.markupLayerButton()->isChecked());

    // Also verify Phase 2 chunk-ops button (e.g. DiffOutlines) while on Markup auto-switches to Chunks
    QToolButton* sliceHBtn = win.actionButton(ActionId::SliceH);
    QToolButton* applyBtn = win.actionButton(ActionId::ApplyCuts);
    QVERIFY(sliceHBtn && applyBtn);
    QTest::mouseClick(sliceHBtn, Qt::LeftButton);
    const QPoint midW = win.canvas()->canvasToWidget(QPointF(80.0, 60.0)).toPoint();
    QTest::mouseClick(win.canvas(), Qt::LeftButton, Qt::NoModifier, midW);
    QTest::mouseClick(applyBtn, Qt::LeftButton);
    QVERIFY(win.session().workingDraft.slicedPhase);

    QTest::mouseClick(pencilBtn, Qt::LeftButton);
    QCOMPARE(win.canvas()->activeLayer(), ActiveLayer::Markup);
    QToolButton* diffBtn = win.actionButton(ActionId::ToggleDiffOutlines);
    QVERIFY(diffBtn && diffBtn->isEnabled());
    QTest::mouseClick(diffBtn, Qt::LeftButton);
    QCOMPARE(win.canvas()->activeLayer(), ActiveLayer::Chunks);
}

void TestMainWindowSmoke::testAutoSaveAndExportToTempFolder()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());

    const QString pngPath = tmp.filePath(QStringLiteral("export_src.png"));
    QVERIFY(makeTestQuadrantImage(QSize(200, 140)).save(pngPath, "PNG"));

    const StoragePaths paths = makeIsolatedPaths(tmp);
    const QString exportDir = tmp.filePath(QStringLiteral("default_exports"));

    QString savedSessionDir;
    {
        MainWindow win(paths);
        win.config().defaultExportDir = exportDir;
        win.config().filenameTemplate = QStringLiteral("shot_{date}_{time}");
        win.resize(1200, 760);
        win.show();
        QVERIFY(QTest::qWaitForWindowExposed(&win));

        QVERIFY(win.openImageFile(pngPath));
        savedSessionDir = win.session().sessionDir;
        QVERIFY(!savedSessionDir.isEmpty());

        QVERIFY(win.triggerAction(ActionId::SliceH));
        const QPoint centerW = win.canvas()->canvasToWidget(QPointF(100.0, 70.0)).toPoint();
        QTest::mouseClick(win.canvas(), Qt::LeftButton, Qt::NoModifier, centerW);
        QVERIFY(win.triggerAction(ActionId::ApplyCuts));
        QCOMPARE(win.session().workingDraft.chunks.chunks().size(), 2);

        // Quick export via Export button
        QToolButton* exportBtn = win.exportButton();
        QVERIFY(exportBtn);
        QTest::mouseClick(exportBtn, Qt::LeftButton);

        const QDir outDir(exportDir);
        QVERIFY(outDir.exists());
        const QStringList exportedFiles = outDir.entryList({QStringLiteral("*.png")}, QDir::Files);
        QCOMPARE(exportedFiles.size(), 1);
        const QImage exportedImg(outDir.filePath(exportedFiles.first()));
        QVERIFY(!exportedImg.isNull());
        QVERIFY(exportedImg.width() >= 200 && exportedImg.height() >= 140);

        // Export individual slices + manifest to temp folder
        const QString slicesDir = tmp.filePath(QStringLiteral("slices_out"));
        QVERIFY(win.exportSlicesTo(slicesDir));
        QVERIFY(QFileInfo::exists(QDir(slicesDir).filePath(QStringLiteral("slice_01.png"))));
        QVERIFY(QFileInfo::exists(QDir(slicesDir).filePath(QStringLiteral("slice_02.png"))));
        QVERIFY(QFileInfo::exists(QDir(slicesDir).filePath(QStringLiteral("manifest.json"))));

        // Adjust opacity via inspector slider and verify undoable mutation
        const int firstId = win.session().workingDraft.chunks.chunks().first().id;
        win.canvas()->selectChunks({firstId});
        QSlider* opSlider = win.opacitySlider();
        QVERIFY(opSlider && opSlider->isEnabled());
        opSlider->setValue(60);
        QVERIFY(qAbs(win.documentState().chunks.find(firstId)->opacity - 0.6) < 0.01);
        win.undoStack()->undo();
        QVERIFY(qAbs(win.documentState().chunks.find(firstId)->opacity - 1.0) < 0.01);

        // Copy Notes check
        win.copyNotesToClipboard();
        QVERIFY(QGuiApplication::clipboard()->text().contains(QStringLiteral("Layout Changes Summary")));

        // Apply config changes stays isolated inside QTemporaryDir
        win.config().motionIntensity = 40;
        win.applyConfigChanges();
        QVERIFY(QFileInfo::exists(paths.configPath));
        QCOMPARE(win.canvas()->animator()->intensity(), 40);

        // Close window cleanly -> flushes .decoupage session and releases .lock
        QVERIFY(win.close());
    }

    QVERIFY(!QFileInfo::exists(QDir(savedSessionDir).filePath(QStringLiteral(".lock"))));
    QVERIFY(QFileInfo::exists(QDir(savedSessionDir).filePath(QStringLiteral("session.json"))));

    QString err;
    const auto reloaded = SessionStore::loadSession(savedSessionDir, &err);
    QVERIFY2(reloaded.has_value(), qPrintable(err));
    QCOMPARE(reloaded->workingDraft.slicedPhase, true);
    QCOMPARE(reloaded->workingDraft.chunks.chunks().size(), 2);

    // Reopen saved session into a fresh MainWindow and also test openFromClipboard()
    {
        MainWindow win2(paths);
        QVERIFY(win2.openSessionDir(savedSessionDir));
        QCOMPARE(win2.documentState().chunks.chunks().size(), 2);
        QCOMPARE(win2.config().motionIntensity, 40);

        QGuiApplication::clipboard()->setImage(makeTestQuadrantImage(QSize(120, 90)));
        QVERIFY(win2.openFromClipboard());
        QCOMPARE(win2.session().sourceImage.size(), QSize(120, 90));
        QVERIFY(win2.close());
    }
}

void TestMainWindowSmoke::testAiPromptPopupAndImmutableRevisionFork()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());

    const QString pngPath = tmp.filePath(QStringLiteral("ai_popup.png"));
    QVERIFY(makeTestQuadrantImage(QSize(200, 160)).save(pngPath, "PNG"));

    MainWindow win(makeIsolatedPaths(tmp));
    win.providerRegistry()->setProvidersForTest({
        AiProviderInfo{QStringLiteral("gemini"),
                       QStringLiteral("Google Gemini"),
                       QStringLiteral("gemini"),
                       QStringLiteral("Ready"),
                       true,
                       true,
                       true,
                       true,
                       {},
                       QStringLiteral("gemini-nano-banana-3")},
        AiProviderInfo{QStringLiteral("claude"),
                       QStringLiteral("Claude Code"),
                       QStringLiteral("claude"),
                       QStringLiteral("Ready"),
                       true,
                       true,
                       false,
                       true,
                       {},
                       {}},
    });

    win.resize(1200, 760);
    win.show();
    QVERIFY(QTest::qWaitForWindowExposed(&win));
    QVERIFY(win.openImageFile(pngPath));

    QVERIFY(win.triggerAction(ActionId::SliceV));
    const QPoint centerW = win.canvas()->canvasToWidget(QPointF(100.0, 80.0)).toPoint();
    QTest::mouseClick(win.canvas(), Qt::LeftButton, Qt::NoModifier, centerW);
    QVERIFY(win.triggerAction(ActionId::ApplyCuts));
    QCOMPARE(win.session().workingDraft.chunks.chunks().size(), 2);

    const int leftId = findChunkIdByOriginalPos(win.session().workingDraft.chunks, QPoint(0, 0));
    QVERIFY(leftId > 0);
    const QString rev1Id = win.saveRevision(QStringLiteral("Rev 1"));
    QVERIFY(!rev1Id.isEmpty());

    // Make Working Draft dirty, switch to Rev 1, then edit Rev 1 -> auto-bookmarks dirty draft
    // and leaves Rev 1 immutable!
    win.canvas()->selectChunks({leftId});
    QVERIFY(win.triggerAction(ActionId::MoveLeft));
    const QPoint dirtyPos = win.session().workingDraft.chunks.find(leftId)->pos;
    QVERIFY(dirtyPos.x() < 0);
    QVERIFY(win.session().workingDraftDirty);

    QVERIFY(win.switchToRevision(rev1Id));
    QCOMPARE(win.session().viewedRevisionId, rev1Id);
    // Stage chunk while viewing Rev 1 -> forks a fresh working draft & preserves dirty draft
    win.canvas()->selectChunks({leftId});
    QVERIFY(win.triggerAction(ActionId::StageChunk));
    QVERIFY(win.session().viewedRevisionId.isEmpty());
    QCOMPARE(win.session().revisions.size(), 2);
    QVERIFY(win.session().revisions.last().isAutoDraft);
    const DocumentState rev1After = SessionStore::viewRevision(const_cast<SessionData&>(win.session()), rev1Id);
    QCOMPARE(rev1After.chunks.find(leftId)->staged, false);
    QCOMPARE(rev1After.chunks.find(leftId)->pos, QPoint(0, 0));

    // Switch back to working draft and test AiPromptPopup
    QVERIFY(win.switchToRevision(QString()));
    const int rightId = findChunkIdByOriginalPos(win.session().workingDraft.chunks, QPoint(100, 0));
    QVERIFY(rightId > 0);
    win.canvas()->selectChunks({rightId});
    QVERIFY(win.triggerAction(ActionId::AiFill));

    AiPromptPopup* popup = win.aiPromptPopup();
    QVERIFY(popup && popup->isVisible());
    QCOMPARE(popup->targetChunkId(), rightId);
    QCOMPARE(popup->providerCombo()->count(), 2);
    QVERIFY(popup->providerCombo()->itemText(0).contains(QStringLiteral("Raster")));
    QVERIFY(popup->providerCombo()->itemText(1).contains(QStringLiteral("SVG")));

    QSignalSpy submitSpy(popup, &AiPromptPopup::submitted);
    QTest::mouseClick(popup->autoFillButton(), Qt::LeftButton);
    QCOMPARE(submitSpy.count(), 1);
    QCOMPARE(submitSpy.first().at(0).toString(), QString());
    QVERIFY(!popup->isVisible());

    // Open again and cancel with Escape
    QVERIFY(win.triggerAction(ActionId::AiFill));
    QVERIFY(popup->isVisible());
    QSignalSpy cancelSpy(popup, &AiPromptPopup::cancelled);
    QTest::keyClick(popup->promptInput(), Qt::Key_Escape);
    QCOMPARE(cancelSpy.count(), 1);
    QVERIFY(!popup->isVisible());
}

void TestMainWindowSmoke::testDeleteViewedRevisionPreservesWorkingDraftAndGuardsUndo()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());

    const QString pngPath = tmp.filePath(QStringLiteral("delete_rev.png"));
    QVERIFY(makeTestQuadrantImage(QSize(200, 160)).save(pngPath, "PNG"));

    MainWindow win(makeIsolatedPaths(tmp));
    win.resize(1200, 760);
    win.show();
    QVERIFY(QTest::qWaitForWindowExposed(&win));
    QVERIFY(win.openImageFile(pngPath));

    QVERIFY(win.triggerAction(ActionId::SliceV));
    const QPoint centerW = win.canvas()->canvasToWidget(QPointF(100.0, 80.0)).toPoint();
    QTest::mouseClick(win.canvas(), Qt::LeftButton, Qt::NoModifier, centerW);
    QVERIFY(win.triggerAction(ActionId::ApplyCuts));

    const int leftId = findChunkIdByOriginalPos(win.session().workingDraft.chunks, QPoint(0, 0));
    QVERIFY(leftId > 0);
    const QPoint rev1Pos = win.session().workingDraft.chunks.find(leftId)->pos;
    const QString rev1Id = win.saveRevision(QStringLiteral("Rev 1"));
    QVERIFY(!rev1Id.isEmpty());

    // Mutate Working Draft so it diverges distinctly from Rev 1
    win.canvas()->selectChunks({leftId});
    QVERIFY(win.triggerAction(ActionId::MoveRight));
    const QPoint draftPos = win.session().workingDraft.chunks.find(leftId)->pos;
    QVERIFY(draftPos != rev1Pos);

    // View Rev 1, then delete the currently viewed revision
    QVERIFY(win.switchToRevision(rev1Id));
    QCOMPARE(win.session().viewedRevisionId, rev1Id);
    QCOMPARE(win.documentState().chunks.find(leftId)->pos, rev1Pos);

    QVERIFY(win.deleteRevisionById(rev1Id));
    QVERIFY(win.session().viewedRevisionId.isEmpty());
    QCOMPARE(win.documentState().chunks.find(leftId)->pos, draftPos);
    QCOMPARE(win.session().workingDraft.chunks.find(leftId)->pos, draftPos);

    // Save session and verify persisted workingDraft was NOT overwritten by deleted Rev 1
    QVERIFY(win.saveCurrentSession());
    QString err;
    const auto reloaded = SessionStore::loadSession(win.session().sessionDir, &err);
    QVERIFY2(reloaded.has_value(), qPrintable(err));
    QCOMPARE(reloaded->workingDraft.chunks.find(leftId)->pos, draftPos);

    // Stale SwitchRevisionCommand entries referencing deleted rev1Id must never revive it
    QVERIFY(win.triggerAction(ActionId::Undo));
    QVERIFY(win.session().viewedRevisionId.isEmpty());
    QCOMPARE(win.documentState().chunks.find(leftId)->pos, draftPos);

    QVERIFY(win.triggerAction(ActionId::Redo));
    QVERIFY(win.session().viewedRevisionId.isEmpty());
    QCOMPARE(win.documentState().chunks.find(leftId)->pos, draftPos);
    QCOMPARE(win.session().workingDraft.chunks.find(leftId)->pos, draftPos);
}

void TestMainWindowSmoke::testUndoRedoAfterImmutableRevisionEditDoesNotDuplicateDraft()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());

    const QString pngPath = tmp.filePath(QStringLiteral("undo_redo_fork.png"));
    QVERIFY(makeTestQuadrantImage(QSize(200, 160)).save(pngPath, "PNG"));

    MainWindow win(makeIsolatedPaths(tmp));
    win.resize(1200, 760);
    win.show();
    QVERIFY(QTest::qWaitForWindowExposed(&win));
    QVERIFY(win.openImageFile(pngPath));

    QVERIFY(win.triggerAction(ActionId::SliceV));
    const QPoint centerW = win.canvas()->canvasToWidget(QPointF(100.0, 80.0)).toPoint();
    QTest::mouseClick(win.canvas(), Qt::LeftButton, Qt::NoModifier, centerW);
    QVERIFY(win.triggerAction(ActionId::ApplyCuts));

    const int leftId = findChunkIdByOriginalPos(win.session().workingDraft.chunks, QPoint(0, 0));
    QVERIFY(leftId > 0);
    const QString rev1Id = win.saveRevision(QStringLiteral("Rev 1"));
    QVERIFY(!rev1Id.isEmpty());

    // Make Working Draft dirty before viewing Rev 1
    win.canvas()->selectChunks({leftId});
    QVERIFY(win.triggerAction(ActionId::MoveLeft));
    QVERIFY(win.session().workingDraftDirty);

    // Switch to Rev 1 and edit via CanvasView (StageChunk) -> forks ONCE with 1 auto-draft
    QVERIFY(win.switchToRevision(rev1Id));
    QCOMPARE(win.session().viewedRevisionId, rev1Id);
    win.canvas()->selectChunks({leftId});
    QVERIFY(win.triggerAction(ActionId::StageChunk));
    QVERIFY(win.session().viewedRevisionId.isEmpty());
    QCOMPARE(win.session().revisions.size(), 2);

    int autoDraftCount = 0;
    for (const LayoutRevision& rev : win.session().revisions) {
        if (rev.isAutoDraft) {
            ++autoDraftCount;
        }
    }
    QCOMPARE(autoDraftCount, 1);

    // Repeated Undo -> Redo via both triggerAction and QUndoStack must create 0 duplicate Drafts
    for (int i = 0; i < 2; ++i) {
        QVERIFY(win.triggerAction(ActionId::Undo));
        QCOMPARE(win.session().viewedRevisionId, rev1Id);
        QCOMPARE(win.documentState().chunks.find(leftId)->staged, false);

        QVERIFY(win.triggerAction(ActionId::Redo));
        QVERIFY(win.session().viewedRevisionId.isEmpty());
        QCOMPARE(win.documentState().chunks.find(leftId)->staged, true);
    }

    win.undoStack()->undo();
    QCOMPARE(win.session().viewedRevisionId, rev1Id);
    win.undoStack()->redo();
    QVERIFY(win.session().viewedRevisionId.isEmpty());
    QCOMPARE(win.documentState().chunks.find(leftId)->staged, true);

    // Also test a MainWindow-originated edit (inspector opacity) while viewing Rev 1
    QVERIFY(win.switchToRevision(rev1Id));
    win.canvas()->selectChunks({leftId});
    QSlider* opSlider = win.opacitySlider();
    QVERIFY(opSlider && opSlider->isEnabled());
    opSlider->setValue(50);
    QVERIFY(win.session().viewedRevisionId.isEmpty());

    const int revsAfterMainWindowEdit = win.session().revisions.size();
    win.undoStack()->undo();
    QCOMPARE(win.session().viewedRevisionId, rev1Id);
    win.undoStack()->redo();
    QVERIFY(win.session().viewedRevisionId.isEmpty());
    QVERIFY(qAbs(win.documentState().chunks.find(leftId)->opacity - 0.5) < 0.01);
    QCOMPARE(win.session().revisions.size(), revsAfterMainWindowEdit);

    autoDraftCount = 0;
    for (const LayoutRevision& rev : win.session().revisions) {
        if (rev.isAutoDraft) {
            ++autoDraftCount;
        }
    }
    QCOMPARE(autoDraftCount, 2);
}

void TestMainWindowSmoke::testClickingActiveLayerAndRevisionPillsKeepsThemChecked()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());

    const QString pngPath = tmp.filePath(QStringLiteral("pills.png"));
    QVERIFY(makeTestQuadrantImage(QSize(160, 120)).save(pngPath, "PNG"));

    MainWindow win(makeIsolatedPaths(tmp));
    win.resize(1200, 760);
    win.show();
    QVERIFY(QTest::qWaitForWindowExposed(&win));
    QVERIFY(win.openImageFile(pngPath));

    QToolButton* chunksBtn = win.chunksLayerButton();
    QToolButton* markupBtn = win.markupLayerButton();
    QVERIFY(chunksBtn && markupBtn);

    // Click already-checked Chunks pill -> remains checked
    QVERIFY(chunksBtn->isChecked());
    QTest::mouseClick(chunksBtn, Qt::LeftButton);
    QVERIFY(chunksBtn->isChecked());
    QVERIFY(!markupBtn->isChecked());

    // Switch to Markup pill and click it again -> remains checked
    QTest::mouseClick(markupBtn, Qt::LeftButton);
    QVERIFY(markupBtn->isChecked());
    QVERIFY(!chunksBtn->isChecked());
    QTest::mouseClick(markupBtn, Qt::LeftButton);
    QVERIFY(markupBtn->isChecked());
    QVERIFY(!chunksBtn->isChecked());

    // Revision pills: click already-checked Working Draft pill -> remains checked
    QToolButton* draftBtn = win.workingDraftButton();
    QVERIFY(draftBtn && draftBtn->isChecked());
    QTest::mouseClick(draftBtn, Qt::LeftButton);
    QVERIFY(draftBtn->isChecked());

    const QString rev1Id = win.saveRevision(QStringLiteral("Rev 1"));
    QVERIFY(!rev1Id.isEmpty());
    QToolButton* rev1Btn = win.revisionButton(rev1Id);
    QVERIFY(rev1Btn);

    QTest::mouseClick(rev1Btn, Qt::LeftButton);
    QCOMPARE(win.session().viewedRevisionId, rev1Id);
    rev1Btn = win.revisionButton(rev1Id);
    QVERIFY(rev1Btn);
    QVERIFY(rev1Btn->isChecked());
    QVERIFY(!draftBtn->isChecked());

    // Click already-checked Rev 1 pill -> remains checked
    QTest::mouseClick(rev1Btn, Qt::LeftButton);
    QCOMPARE(win.session().viewedRevisionId, rev1Id);
    rev1Btn = win.revisionButton(rev1Id);
    QVERIFY(rev1Btn && rev1Btn->isChecked());
    QVERIFY(!draftBtn->isChecked());
}

void TestMainWindowSmoke::testAiFillContextAndMaskAlignmentOutsideExportBounds()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());

    const QString pngPath = tmp.filePath(QStringLiteral("ai_bounds.png"));
    QVERIFY(makeTestQuadrantImage(QSize(200, 160)).save(pngPath, "PNG"));

    MainWindow win(makeIsolatedPaths(tmp));
    win.config().backdropMode = ExportBackdropMode::ThemeSurface;
    win.config().boundsMode = ExportBoundsMode::AutoTrim;
    win.config().exportMarginPx = 16;
    win.resize(1200, 760);
    win.show();
    QVERIFY(QTest::qWaitForWindowExposed(&win));
    QVERIFY(win.openImageFile(pngPath));

    QVERIFY(win.triggerAction(ActionId::SliceV));
    const QPoint centerW = win.canvas()->canvasToWidget(QPointF(100.0, 80.0)).toPoint();
    QTest::mouseClick(win.canvas(), Qt::LeftButton, Qt::NoModifier, centerW);
    QVERIFY(win.triggerAction(ActionId::ApplyCuts));

    const ExportOptions opts = Exporter::optionsFromConfig(win.config());
    const QRect exportBounds = Exporter::computeExportBounds(
        win.documentState().chunks, win.documentState().markup, win.session().sourceImage.size(), opts);
    QCOMPARE(exportBounds, QRect(-16, -16, 232, 192));

    // Case 1: Standalone AI slot extending left and above exportBounds (negative x/y)
    const QRect topLeftSlot(-60, -40, 80, 60);
    const ChunkFillRequest reqTopLeft =
        win.buildChunkFillRequest(-1, topLeftSlot, QRect(), QStringLiteral("floating badge"));
    const QRect expectedTopLeftBounds = exportBounds.united(topLeftSlot);
    QCOMPARE(expectedTopLeftBounds, QRect(-60, -40, 276, 216));
    QCOMPARE(reqTopLeft.contextImage.size(), expectedTopLeftBounds.size());
    QCOMPARE(reqTopLeft.binaryMask.size(), reqTopLeft.contextImage.size());

    const QRect expectedTopLeftMask = topLeftSlot.translated(-expectedTopLeftBounds.topLeft());
    QCOMPARE(expectedTopLeftMask, QRect(0, 0, 80, 60));
    QCOMPARE(QColor(reqTopLeft.binaryMask.pixel(0, 0)), QColor(Qt::white));
    QCOMPARE(QColor(reqTopLeft.binaryMask.pixel(79, 59)), QColor(Qt::white));
    QCOMPARE(QColor(reqTopLeft.binaryMask.pixel(80, 60)), QColor(Qt::black));
    // Verify top-left quadrant chunk at canvas (0,0) aligns at (0 - (-60), 0 - (-40)) = (60, 40)
    QCOMPARE(QColor(reqTopLeft.contextImage.pixel(60, 40)), QColor(0xf7, 0x76, 0x8e));

    // Case 2: Standalone AI slot extending right and below exportBounds
    const QRect bottomRightSlot(220, 180, 60, 50);
    const ChunkFillRequest reqBottomRight =
        win.buildChunkFillRequest(-1, bottomRightSlot, QRect(), QStringLiteral("footer pill"));
    const QRect expectedBottomRightBounds = exportBounds.united(bottomRightSlot);
    QCOMPARE(expectedBottomRightBounds, QRect(-16, -16, 296, 246));
    QCOMPARE(reqBottomRight.contextImage.size(), expectedBottomRightBounds.size());
    QCOMPARE(reqBottomRight.binaryMask.size(), reqBottomRight.contextImage.size());

    const QRect expectedBottomRightMask =
        bottomRightSlot.translated(-expectedBottomRightBounds.topLeft());
    QCOMPARE(expectedBottomRightMask, QRect(236, 196, 60, 50));
    QCOMPARE(QColor(reqBottomRight.binaryMask.pixel(236, 196)), QColor(Qt::white));
    QCOMPARE(QColor(reqBottomRight.binaryMask.pixel(295, 245)), QColor(Qt::white));
    QCOMPARE(QColor(reqBottomRight.binaryMask.pixel(235, 195)), QColor(Qt::black));
    // Top-left quadrant chunk at canvas (0,0) aligns at (16, 16)
    QCOMPARE(QColor(reqBottomRight.contextImage.pixel(16, 16)), QColor(0xf7, 0x76, 0x8e));
}

void TestMainWindowSmoke::testPhase1ExportClipboardThumbnailAndSingleUnslicedSlices()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());

    const QString pngPath = tmp.filePath(QStringLiteral("phase1_src.png"));
    QVERIFY(makeTestQuadrantImage(QSize(240, 180)).save(pngPath, "PNG"));

    MainWindow win(makeIsolatedPaths(tmp));
    win.config().backdropMode = ExportBackdropMode::ThemeSurface;
    win.config().boundsMode = ExportBoundsMode::OriginalFrame;
    win.config().strictOriginalCrop = true;
    win.resize(1280, 820);
    win.show();
    QVERIFY(QTest::qWaitForWindowExposed(&win));

    QVERIFY(win.openImageFile(pngPath));
    QVERIFY(!win.documentState().slicedPhase);

    // Individual Slices menu action is disabled in Phase 1 before Apply Cuts.
    QMenu* exportMenu = win.exportButton()->menu();
    QVERIFY(exportMenu);
    QAction* slicesAct = exportMenu->actions().value(2, nullptr);
    QVERIFY(slicesAct);
    QVERIFY(!slicesAct->isEnabled());

    // Add a markup rectangle stroke spanning into the blue top-right quadrant in Phase 1.
    QTest::mouseClick(win.actionButton(ActionId::MarkupRect), Qt::LeftButton);
    QCOMPARE(win.canvas()->activeLayer(), ActiveLayer::Markup);
    const QPoint p1 = win.canvas()->canvasToWidget(QPointF(20.0, 20.0)).toPoint();
    const QPoint p2 = win.canvas()->canvasToWidget(QPointF(160.0, 60.0)).toPoint();
    QTest::mousePress(win.canvas(), Qt::LeftButton, Qt::NoModifier, p1);
    QTest::mouseMove(win.canvas(), p2);
    QTest::mouseRelease(win.canvas(), Qt::LeftButton, Qt::NoModifier, p2);
    QCOMPARE(win.documentState().markup.items().size(), 1);

    // Save session and verify thumb.png renders actual source pixels (multiple quadrant colors, not flat backdrop).
    QVERIFY(win.saveCurrentSession());
    const QImage thumb(QDir(win.session().sessionDir).filePath(QStringLiteral("thumb.png")));
    QVERIFY(!thumb.isNull());
    QSet<QRgb> thumbColors;
    for (int y = 0; y < thumb.height(); y += 4) {
        for (int x = 0; x < thumb.width(); x += 4) {
            thumbColors.insert(thumb.pixelColor(x, y).rgb());
        }
    }
    QVERIFY2(thumbColors.size() >= 4, "Phase 1 thumb.png must contain actual screenshot quadrant pixels");

    // Export single PNG in Phase 1 -> contains source quadrant pixels + markup stroke.
    const QString outPng = tmp.filePath(QStringLiteral("phase1_export.png"));
    QVERIFY(win.exportSingleImageTo(outPng));
    const QImage exported(outPng);
    QCOMPARE(exported.size(), QSize(240, 180));
    QCOMPARE(exported.pixelColor(180, 30), QColor(0x7a, 0xa2, 0xf7));
    QCOMPARE(exported.pixelColor(30, 150), QColor(0x9e, 0xce, 0x6a));
    QCOMPARE(exported.pixelColor(180, 150), QColor(0xe0, 0xaf, 0x68));
    QVERIFY(exported.pixelColor(160, 20) != QColor(0x7a, 0xa2, 0xf7)); // rose markup rect over blue quadrant

    // Copy assembled image to clipboard in Phase 1 -> contains actual screenshot pixels + markup.
    QVERIFY(win.copyAssembledImageToClipboard());
    const QImage clipImg = QGuiApplication::clipboard()->image();
    QCOMPARE(clipImg.size(), QSize(240, 180));
    QCOMPARE(clipImg.pixelColor(180, 30), QColor(0x7a, 0xa2, 0xf7));
    QCOMPARE(clipImg.pixelColor(30, 150), QColor(0x9e, 0xce, 0x6a));

    // Direct call to exportSlicesTo() in Phase 1 falls back cleanly to single slice_01.png + manifest.json.
    const QString phase1SlicesDir = tmp.filePath(QStringLiteral("phase1_slices"));
    QVERIFY(win.exportSlicesTo(phase1SlicesDir));
    QVERIFY(QFileInfo::exists(QDir(phase1SlicesDir).filePath(QStringLiteral("slice_01.png"))));
    QVERIFY(QFileInfo::exists(QDir(phase1SlicesDir).filePath(QStringLiteral("manifest.json"))));
    const QImage slice1(QDir(phase1SlicesDir).filePath(QStringLiteral("slice_01.png")));
    QCOMPARE(slice1.size(), QSize(240, 180));
    QCOMPARE(slice1.pixelColor(180, 30), QColor(0x7a, 0xa2, 0xf7));
}

void TestMainWindowSmoke::testTabLayerToggleFocusAndLeftDockLayout()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());

    const QString pngPath = tmp.filePath(QStringLiteral("tab_focus.png"));
    QVERIFY(makeTestQuadrantImage(QSize(200, 160)).save(pngPath, "PNG"));

    MainWindow win(makeIsolatedPaths(tmp));
    win.resize(1280, 820);
    win.show();
    QVERIFY(QTest::qWaitForWindowExposed(&win));
    win.activateWindow();
    QApplication::processEvents();

    QVERIFY(win.openImageFile(pngPath));
    QApplication::processEvents();

    auto* leftScroll = win.findChild<QScrollArea*>(QStringLiteral("LeftToolbarScroll"));
    auto* trayScroll = win.findChild<QScrollArea*>(QStringLiteral("StagingTrayScroll"));
    QVERIFY(leftScroll && trayScroll);
    QCOMPARE(leftScroll->focusPolicy(), Qt::NoFocus);
    QCOMPARE(trayScroll->focusPolicy(), Qt::NoFocus);
    QCOMPARE(leftScroll->verticalScrollBar()->maximum(), 0);

    QCOMPARE(win.focusWidget(), win.canvas());
    QVERIFY(win.canvas()->hasFocus());
    QCOMPARE(win.canvas()->activeLayer(), ActiveLayer::Chunks);

    // Tab toggles Chunks -> Markup directly without moving focus to any scroll area.
    QTest::keyClick(win.canvas(), Qt::Key_Tab);
    QCOMPARE(win.canvas()->activeLayer(), ActiveLayer::Markup);
    QCOMPARE(win.focusWidget(), win.canvas());
    QVERIFY(win.canvas()->hasFocus());
    QVERIFY(!win.actionButton(ActionId::DeleteChunk)->isEnabled());

    // Tab toggles Markup -> Chunks cleanly.
    QTest::keyClick(win.canvas(), Qt::Key_Tab);
    QCOMPARE(win.canvas()->activeLayer(), ActiveLayer::Chunks);
    QCOMPARE(win.focusWidget(), win.canvas());
    QVERIFY(win.canvas()->hasFocus());
}

void TestMainWindowSmoke::testSaveSessionAsLockSafetySameDirReopenRevisionNamingAndSessionJsonOpen()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());

    const QString pngPath = tmp.filePath(QStringLiteral("lock_safety.png"));
    QVERIFY(makeTestQuadrantImage(QSize(200, 160)).save(pngPath, "PNG"));

    MainWindow win(makeIsolatedPaths(tmp));
    win.resize(1280, 820);
    win.show();
    QVERIFY(QTest::qWaitForWindowExposed(&win));
    QVERIFY(win.openImageFile(pngPath));

    const QString origDir = win.session().sessionDir;
    const QString origTitle = win.session().title;
    QVERIFY(!origDir.isEmpty());
    QVERIFY(win.session().isManagedScratch);

    // Lock target dir with another live PID (PID 1 exists on Linux).
    const QString lockedDir = tmp.filePath(QStringLiteral("locked_bundle.decoupage"));
    QVERIFY(QDir().mkpath(lockedDir));
    QVERIFY(QFileInfo::exists(QStringLiteral("/proc/1")));
    {
        QFile lockFile(QDir(lockedDir).filePath(QStringLiteral(".lock")));
        QVERIFY(lockFile.open(QIODevice::WriteOnly | QIODevice::Truncate));
        lockFile.write("1\n");
    }

    QVERIFY(!win.saveSessionAs(lockedDir));
    QCOMPARE(win.session().sessionDir, origDir);
    QCOMPARE(win.session().title, origTitle);
    QCOMPARE(win.session().isManagedScratch, true);

    // Unlocked target succeeds and releases old lock.
    const QString savedAsDir = tmp.filePath(QStringLiteral("saved_project.decoupage"));
    QVERIFY(win.saveSessionAs(savedAsDir));
    QCOMPARE(QDir::cleanPath(win.session().sessionDir), QDir::cleanPath(savedAsDir));
    QCOMPARE(win.session().isManagedScratch, false);
    QVERIFY(!QFileInfo::exists(QDir(origDir).filePath(QStringLiteral(".lock"))));

    // Revision naming uses max existing Rev N + 1 so deleting Rev 1 does not duplicate Rev 2.
    QVERIFY(win.triggerAction(ActionId::SliceV));
    const QPoint centerW = win.canvas()->canvasToWidget(QPointF(100.0, 80.0)).toPoint();
    QTest::mouseClick(win.canvas(), Qt::LeftButton, Qt::NoModifier, centerW);
    QVERIFY(win.triggerAction(ActionId::ApplyCuts));

    const QString rev1Id = win.saveRevision();
    const QString rev2Id = win.saveRevision();
    QCOMPARE(win.session().revisions.at(0).name, QStringLiteral("Rev 1"));
    QCOMPARE(win.session().revisions.at(1).name, QStringLiteral("Rev 2"));
    QVERIFY(win.deleteRevisionById(rev1Id));
    const QString rev3Id = win.saveRevision();
    QVERIFY(!rev2Id.isEmpty() && !rev3Id.isEmpty());
    QCOMPARE(win.session().revisions.last().name, QStringLiteral("Rev 3"));
    QVERIFY(win.saveCurrentSession());

    // Reopening same dir cancels AI busy shimmer cleanly.
    win.canvas()->setAiBusyRect(QRect(0, 0, 50, 50));
    QVERIFY(win.canvas()->aiBusyRect().has_value());
    QVERIFY(win.openSessionDir(savedAsDir));
    QVERIFY(!win.canvas()->aiBusyRect().has_value());

    // Opening <bundle.decoupage>/session.json via openImageFile routes to openSessionDir cleanly.
    QVERIFY(win.openImageFile(QDir(savedAsDir).filePath(QStringLiteral("session.json"))));
    QCOMPARE(QDir::cleanPath(win.session().sessionDir), QDir::cleanPath(savedAsDir));
    QCOMPARE(win.session().revisions.size(), 2);
}

void TestMainWindowSmoke::testErrorStatusSelectableCopyButtonExportFlashAndFriendlyTitle()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());

    const QString capturePath = tmp.filePath(QStringLiteral("omarchy-decoupage-capture-HsnNm4.png"));
    QVERIFY(makeTestQuadrantImage(QSize(240, 180)).save(capturePath, "PNG"));

    MainWindow win(makeIsolatedPaths(tmp));
    win.config().defaultExportDir = tmp.filePath(QStringLiteral("exports"));
    win.resize(1280, 820);
    win.show();
    QVERIFY(QTest::qWaitForWindowExposed(&win));

    // Friendly title for mktemp capture files instead of raw random suffix.
    QVERIFY(win.openImageFile(capturePath));
    QVERIFY2(win.session().title.startsWith(QStringLiteral("Capture ")),
             qPrintable(win.session().title));

    // Status label must allow mouse/keyboard text selection, and Copy Error button appears on errors.
    auto* statusLbl = win.findChild<QLabel*>(QStringLiteral("StatusHintLabel"));
    auto* copyErrBtn = win.findChild<QToolButton*>(QStringLiteral("CopyErrorBtn"));
    auto* dismissErrBtn = win.findChild<QToolButton*>(QStringLiteral("DismissErrorBtn"));
    QVERIFY(statusLbl != nullptr);
    QVERIFY(copyErrBtn != nullptr);
    QVERIFY(dismissErrBtn != nullptr);
    QVERIFY(statusLbl->textInteractionFlags().testFlag(Qt::TextSelectableByMouse));
    QVERIFY(copyErrBtn->isHidden());

    const QString rawQuotaErr = QStringLiteral(
        "HTTP 429: You exceeded your current quota.\n"
        "* Quota exceeded for metric: generate_content_free_tier_requests, limit: 0, model: gemini-nano-banana-3");
    win.reportErrorStatusForTest(rawQuotaErr);

    QVERIFY(!copyErrBtn->isHidden());
    QVERIFY(!dismissErrBtn->isHidden());
    // Status label stays compact (no embedded newlines inflating the footer bar).
    QVERIFY(!statusLbl->text().contains(QLatin1Char('\n')));
    QVERIFY(statusLbl->text().contains(QStringLiteral("Antigravity (agy)")));

    // Clicking Copy Error copies full raw error (with original newlines/details) to clipboard.
    QTest::mouseClick(copyErrBtn, Qt::LeftButton);
    QVERIFY(QGuiApplication::clipboard()->text().contains(QStringLiteral("HTTP 429")));
    QVERIFY(QGuiApplication::clipboard()->text().contains(QStringLiteral("gemini-nano-banana-3")));

    // Dismissing hides error controls and clears error styling.
    QTest::mouseClick(dismissErrBtn, Qt::LeftButton);
    QVERIFY(copyErrBtn->isHidden());
    QVERIFY(dismissErrBtn->isHidden());

    // Quick Export & Copy Image show immediate visual button flash feedback.
    auto* exportBtn = win.findChild<QToolButton*>(QStringLiteral("ExportSplitBtn"));
    auto* copyBtn = win.findChild<QToolButton*>(QStringLiteral("CopyImageBtn"));
    QVERIFY(exportBtn != nullptr);
    QVERIFY(copyBtn != nullptr);

    const QString exported = win.quickExportToDefaultFolder();
    QVERIFY(!exported.isEmpty());
    QVERIFY(QFileInfo::exists(exported));
    QVERIFY2(exportBtn->text().contains(QStringLiteral("Saved")), qPrintable(exportBtn->text()));

    QVERIFY(win.copyAssembledImageToClipboard());
    QVERIFY2(copyBtn->text().contains(QStringLiteral("Copied")), qPrintable(copyBtn->text()));
}

void TestMainWindowSmoke::testInAppCaptureButtonsAndHelperRoundTrip()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());

    const QString mockPng = tmp.filePath(QStringLiteral("omarchy-decoupage-capture-mock.png"));
    QVERIFY(makeTestQuadrantImage(QSize(320, 200)).save(mockPng, "PNG"));

    const QString logFile = tmp.filePath(QStringLiteral("capture_args.log"));
    const QString mockHelper = tmp.filePath(QStringLiteral("mock-capture"));
    {
        QFile f(mockHelper);
        QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
        const QByteArray script = QStringLiteral(
            "#!/usr/bin/env bash\n"
            "set -euo pipefail\n"
            "printf '%s\\n' \"$*\" >> '%1'\n"
            "if [[ \"${MOCK_MODE:-ok}\" == \"cancel\" ]]; then\n"
            "  exit 0\n"
            "fi\n"
            "if [[ \"${MOCK_MODE:-ok}\" == \"fail\" ]]; then\n"
            "  printf 'mock grim failure\\n' >&2\n"
            "  exit 1\n"
            "fi\n"
            "printf 'CAPTURED:%2\\n'\n")
            .arg(logFile, mockPng)
            .toUtf8();
        QCOMPARE(f.write(script), script.size());
        f.close();
        QVERIFY(f.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
    }

    MainWindow win(makeIsolatedPaths(tmp));
    win.setCaptureHelperOverrideForTest(mockHelper);
    win.resize(1280, 820);
    win.show();
    QVERIFY(QTest::qWaitForWindowExposed(&win));

    // All 4 in-app header capture buttons and the empty-canvas welcome capture card exist.
    auto* screenBtn = win.findChild<QToolButton*>(QStringLiteral("CaptureFullscreenBtn"));
    auto* windowBtn = win.findChild<QToolButton*>(QStringLiteral("CaptureWindowBtn"));
    auto* scrollBtn = win.findChild<QToolButton*>(QStringLiteral("CaptureScrollBtn"));
    auto* regionBtn = win.findChild<QToolButton*>(QStringLiteral("CaptureRegionBtn"));
    auto* welcomeCard = win.findChild<QWidget*>(QStringLiteral("EmptyCanvasBanner"));
    QVERIFY(screenBtn != nullptr);
    QVERIFY(windowBtn != nullptr);
    QVERIFY(scrollBtn != nullptr);
    QVERIFY(regionBtn != nullptr);
    QVERIFY(welcomeCard != nullptr);
    QVERIFY(welcomeCard->isVisible());

    // Clicking Full Page (Scroll) invokes helper with --print-path scroll and opens the captured PNG.
    QTest::mouseClick(scrollBtn, Qt::LeftButton);
    QTRY_VERIFY_WITH_TIMEOUT(!win.session().sourceImage.isNull(), 3000);
    QCOMPARE(win.session().sourceImage.size(), QSize(320, 200));
    QVERIFY2(win.session().title.startsWith(QStringLiteral("Full Page ")),
             qPrintable(win.session().title));
    QVERIFY(!welcomeCard->isVisible());

    // Clicking Whole Screen invokes --print-path fullscreen and updates friendly title.
    QTest::mouseClick(screenBtn, Qt::LeftButton);
    QTRY_VERIFY_WITH_TIMEOUT(win.session().title.startsWith(QStringLiteral("Whole Screen ")), 3000);

    // Cancelled capture leaves current session completely intact.
    const QString sessionBeforeCancel = win.session().sessionDir;
    qputenv("MOCK_MODE", "cancel");
    QTest::mouseClick(windowBtn, Qt::LeftButton);
    QTest::qWait(150);
    QCOMPARE(win.session().sessionDir, sessionBeforeCancel);

    // Failed capture surfaces selectable error bar + Copy Error button without losing session.
    qputenv("MOCK_MODE", "fail");
    QTest::mouseClick(regionBtn, Qt::LeftButton);
    auto* copyErrBtn = win.findChild<QToolButton*>(QStringLiteral("CopyErrorBtn"));
    QVERIFY(copyErrBtn != nullptr);
    QTRY_VERIFY_WITH_TIMEOUT(!copyErrBtn->isHidden(), 3000);
    QCOMPARE(win.session().sessionDir, sessionBeforeCancel);
    qunsetenv("MOCK_MODE");

    // Verify all 4 modes were passed verbatim with --print-path.
    QFile lf(logFile);
    QVERIFY(lf.open(QIODevice::ReadOnly));
    const QString logged = QString::fromUtf8(lf.readAll());
    QVERIFY(logged.contains(QStringLiteral("--print-path scroll")));
    QVERIFY(logged.contains(QStringLiteral("--print-path fullscreen")));
    QVERIFY(logged.contains(QStringLiteral("--print-path window")));
    QVERIFY(logged.contains(QStringLiteral("--print-path region")));
}

void TestMainWindowSmoke::testRichTooltipsQuickGuideAndScrollCaptureGuide()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());

    const StoragePaths paths = makeIsolatedPaths(tmp);
    MainWindow win(paths);
    win.resize(1280, 820);
    win.show();
    QVERIFY(QTest::qWaitForWindowExposed(&win));

    // Rich tooltips are populated across capture buttons, layers, toolbar actions, and Help button.
    auto* scrollBtn = win.findChild<QToolButton*>(QStringLiteral("CaptureScrollBtn"));
    auto* helpBtn = win.helpButton();
    auto* notesBtn = win.findChild<QToolButton*>(QStringLiteral("CopyNotesBtn"));
    QToolButton* ghostBtn = win.actionButton(ActionId::ToggleGhost);
    QToolButton* cutModeBtn = win.actionButton(ActionId::ToggleCutMode);
    QToolButton* aiFillBtn = win.actionButton(ActionId::AiFill);
    QVERIFY(scrollBtn && helpBtn && notesBtn && ghostBtn && cutModeBtn && aiFillBtn);

    QVERIFY(scrollBtn->toolTip().contains(QStringLiteral("Pill-Free")));
    QVERIFY(scrollBtn->toolTip().contains(QStringLiteral("auto-scrolls")));
    QVERIFY(helpBtn->toolTip().contains(QStringLiteral("Quick Guide")));
    QVERIFY(notesBtn->toolTip().contains(QStringLiteral("Markdown")));
    QVERIFY(ghostBtn->toolTip().contains(QStringLiteral("overlap")));
    QVERIFY(aiFillBtn->toolTip().contains(QStringLiteral("prompt")));
    QVERIFY(win.chunksLayerButton()->toolTip().contains(QStringLiteral("Chunks Layer")));
    QVERIFY(win.markupLayerButton()->toolTip().contains(QStringLiteral("Markup Layer")));

    // ToggleCutMode updates its tooltip dynamically between Cull and Stop-at-Path.
    QVERIFY(cutModeBtn->toolTip().contains(QStringLiteral("Cull")));
    QVERIFY(win.triggerAction(ActionId::ToggleCutMode));
    QVERIFY(cutModeBtn->toolTip().contains(QStringLiteral("Stop-at-Path")));

    // Contextual status bar hint updates when switching tools, but does not clobber active error banner.
    auto* statusLbl = win.findChild<QLabel*>(QStringLiteral("StatusHintLabel"));
    QVERIFY(statusLbl != nullptr);
    win.canvas()->setActiveTool(EditorTool::MarkupBadge);
    QVERIFY(statusLbl->text().contains(QStringLiteral("Markup Badge")));

    win.reportErrorStatusForTest(QStringLiteral("Simulated error stays visible"));
    win.canvas()->setActiveTool(EditorTool::MarkupArrow);
    QVERIFY(statusLbl->text().contains(QStringLiteral("Simulated error stays visible")));

    // Quick Guide dialog has all 4 documentation tabs with zero unreplaced placeholders and persists scroll-guide toggle.
    std::unique_ptr<QDialog> guideDlg(win.createHelpGuideDialog(&win));
    QVERIFY(guideDlg != nullptr);
    auto* tabs = guideDlg->findChild<QTabWidget*>(QStringLiteral("HelpGuideTabs"));
    QVERIFY(tabs != nullptr);
    QCOMPARE(tabs->count(), 4);
    for (int i = 0; i < tabs->count(); ++i) {
        const auto labels = tabs->widget(i)->findChildren<QLabel*>();
        QVERIFY(!labels.isEmpty());
        for (QLabel* lbl : labels) {
            QVERIFY2(!lbl->text().contains(QStringLiteral("%1"))
                         && !lbl->text().contains(QStringLiteral("%2"))
                         && !lbl->text().contains(QStringLiteral("%19")),
                     qPrintable(lbl->text()));
        }
    }

    auto* showScrollCheck = guideDlg->findChild<QCheckBox*>(QStringLiteral("HelpShowScrollGuideCheck"));
    QVERIFY(showScrollCheck != nullptr);
    QVERIFY(showScrollCheck->isChecked());
    showScrollCheck->setChecked(false);
    QCOMPARE(win.config().showScrollCaptureGuide, false);

    // Reloading config confirms showScrollCaptureGuide persisted cleanly.
    AppConfig reloaded;
    QVERIFY(reloaded.loadConfig(paths.configPath, paths.secretsPath));
    QCOMPARE(reloaded.showScrollCaptureGuide, false);

    // Pre-flight Full Page (Scroll) Capture guide dialog includes all 3 steps and checkbox.
    QCheckBox* dontShow = nullptr;
    std::unique_ptr<QDialog> scrollGuide(win.createScrollCaptureGuideDialog(&dontShow, &win));
    QVERIFY(scrollGuide != nullptr);
    QVERIFY(dontShow != nullptr);
    QVERIFY(dontShow->isChecked()); // reflects showScrollCaptureGuide == false
    QString allScrollText;
    for (QLabel* lbl : scrollGuide->findChildren<QLabel*>()) {
        allScrollText += lbl->text() + QLatin1Char('\n');
    }
    QVERIFY(allScrollText.contains(QStringLiteral("pill-free")));
    QVERIFY(allScrollText.contains(QStringLiteral("auto-scrolls")));
    QVERIFY(allScrollText.contains(QStringLiteral("Move your mouse")));
}

void TestMainWindowSmoke::testCloseButtonCopyAndCloseAndSessionFlush()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());

    const QString pngPath = tmp.filePath(QStringLiteral("close_flow.png"));
    QVERIFY(makeTestQuadrantImage(QSize(220, 150)).save(pngPath, "PNG"));

    const StoragePaths paths = makeIsolatedPaths(tmp);
    const QString exportDir = tmp.filePath(QStringLiteral("close_exports"));

    // 1. Clicking top-right Close button flushes session and releases .lock cleanly.
    QString sessionDir1;
    {
        MainWindow win(paths);
        win.resize(1280, 820);
        win.show();
        QVERIFY(QTest::qWaitForWindowExposed(&win));
        QVERIFY(win.openImageFile(pngPath));
        sessionDir1 = win.session().sessionDir;
        QVERIFY(!sessionDir1.isEmpty());
        QVERIFY(QFileInfo::exists(QDir(sessionDir1).filePath(QStringLiteral(".lock"))));

        QToolButton* closeBtn = win.closeButton();
        QVERIFY(closeBtn != nullptr);
        QVERIFY(closeBtn->toolTip().contains(QStringLiteral("Ctrl+Q")));
        QTest::mouseClick(closeBtn, Qt::LeftButton);
        QVERIFY(!win.isVisible());
        QVERIFY(!QFileInfo::exists(QDir(sessionDir1).filePath(QStringLiteral(".lock"))));
        QVERIFY(QFileInfo::exists(QDir(sessionDir1).filePath(QStringLiteral("session.json"))));
    }

    // 2. Copy & Close copies the assembled image to clipboard and closes cleanly.
    {
        MainWindow win(paths);
        win.resize(1280, 820);
        win.show();
        QVERIFY(QTest::qWaitForWindowExposed(&win));
        QVERIFY(win.openSessionDir(sessionDir1));

        QGuiApplication::clipboard()->clear();
        QVERIFY(win.copyImageAndClose());
        QVERIFY(!win.isVisible());
        QVERIFY(!QGuiApplication::clipboard()->image().isNull());
        QVERIFY(!QFileInfo::exists(QDir(sessionDir1).filePath(QStringLiteral(".lock"))));
    }

    // 3. Quick Save & Close saves PNG to default export folder and closes cleanly.
    {
        MainWindow win(paths);
        win.config().defaultExportDir = exportDir;
        win.resize(1280, 820);
        win.show();
        QVERIFY(QTest::qWaitForWindowExposed(&win));
        QVERIFY(win.openSessionDir(sessionDir1));

        QVERIFY(win.quickExportAndClose());
        QVERIFY(!win.isVisible());
        const QStringList saved = QDir(exportDir).entryList({QStringLiteral("*.png")}, QDir::Files);
        QCOMPARE(saved.size(), 1);
        QVERIFY(!QFileInfo::exists(QDir(sessionDir1).filePath(QStringLiteral(".lock"))));
    }
}

QTEST_MAIN(TestMainWindowSmoke)
#include "test_mainwindow_smoke.moc"
