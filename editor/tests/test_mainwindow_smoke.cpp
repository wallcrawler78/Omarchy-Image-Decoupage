#include <QtTest/QtTest>

#include <QClipboard>
#include <QComboBox>
#include <QDir>
#include <QFileInfo>
#include <QGuiApplication>
#include <QImage>
#include <QLineEdit>
#include <QPainter>
#include <QPushButton>
#include <QSignalSpy>
#include <QSlider>
#include <QTemporaryDir>
#include <QToolButton>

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

QTEST_MAIN(TestMainWindowSmoke)
#include "test_mainwindow_smoke.moc"
