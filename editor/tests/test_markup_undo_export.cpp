#include <QtTest/QtTest>

#include <QColor>
#include <QDir>
#include <QFile>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPainter>
#include <QRect>
#include <QSet>
#include <QTemporaryDir>
#include <QUndoStack>

#include "core/ChunkModel.h"
#include "core/Exporter.h"
#include "core/LayoutPhysics.h"
#include "core/MarkupModel.h"
#include "core/SliceGraph.h"
#include "core/UndoCommands.h"
#include "settings/AppConfig.h"
#include "theme/OmarchyTheme.h"

namespace {

QImage makeBorderedPageImage(QSize size, QColor borderColor, QColor centerColor)
{
    QImage img(size, QImage::Format_ARGB32);
    img.fill(borderColor);
    const QRect inner(size.width() / 4, size.height() / 4, size.width() / 2, size.height() / 2);
    QPainter p(&img);
    p.fillRect(inner, centerColor);
    return img;
}

} // namespace

class TestMarkupUndoExport : public QObject {
    Q_OBJECT

private slots:
    void testUndoRedoAcrossApplySlices();
    void testMarkupAutoNumberingAndBoundingRect();
    void testMarkupHitTestTranslateJsonAndOffscreenPaint();
    void testExportBoundsIncludeMarginAnnotations();
    void testExportBackdropModesPixelChecks();
    void testIndividualSlicesPreserveAlphaAndManifest();
    void testLayoutSummaryMentionsMovesDeletesAiAndBadges();
};

void TestMarkupUndoExport::testUndoRedoAcrossApplySlices()
{
    const QSize frameSize(200, 200);
    const QImage source = makeBorderedPageImage(frameSize, QColor(30, 34, 48), QColor(120, 140, 210));

    DocumentState state;
    state.slicedPhase = false;
    state.sliceGraph = SliceGraph(frameSize);
    state.activeRevisionId = QStringLiteral("working");

    int callbackCount = 0;
    auto onChanged = [&callbackCount]() { ++callbackCount; };

    QUndoStack undoStack;

    // Phase 1: add H and V cuts via EditSliceGraphCommand
    DocumentState beforeCuts = state;
    DocumentState afterCuts = state;
    QVERIFY(afterCuts.sliceGraph.addCut(CutOrientation::Horizontal, QPoint(50, 100), CutMode::Cull));
    QVERIFY(afterCuts.sliceGraph.addCut(CutOrientation::Vertical, QPoint(100, 50), CutMode::Cull));
    const SliceGraph expectedGraph = afterCuts.sliceGraph;

    undoStack.push(new EditSliceGraphCommand(state, beforeCuts, afterCuts, onChanged));
    QCOMPARE(state.slicedPhase, false);
    QCOMPARE(state.sliceGraph, expectedGraph);

    // Transition Phase 1 -> Phase 2 via ApplySlicesCommand (4 chunks)
    DocumentState beforeApply = state;
    DocumentState afterApply = state;
    afterApply.slicedPhase = true;
    afterApply.chunks.applyFromFaces(source, afterApply.sliceGraph.extractFaces());
    QCOMPARE(afterApply.chunks.chunks().size(), 4);

    undoStack.push(new ApplySlicesCommand(state, beforeApply, afterApply, onChanged));
    QCOMPARE(state.slicedPhase, true);
    QCOMPARE(state.chunks.chunks().size(), 4);

    // Move first chunk via MoveChunksCommand
    const int firstId = state.chunks.chunks().first().id;
    const QPoint origPos = state.chunks.find(firstId)->pos;
    DocumentState beforeMove = state;
    DocumentState afterMove = state;
    const MoveResult moveRes =
        LayoutPhysics::slideOrLeap(afterMove.chunks, {firstId}, Direction::Right, frameSize, 64);
    QVERIFY(moveRes.outcome == MoveOutcome::Moved || moveRes.outcome == MoveOutcome::SnappedToBorder);
    QVERIFY(afterMove.chunks.applyPositions(moveRes.newPositions));
    const QPoint movedPos = afterMove.chunks.find(firstId)->pos;
    QVERIFY(movedPos != origPos);

    undoStack.push(new MoveChunksCommand(state, beforeMove, afterMove, onChanged));
    QCOMPARE(state.chunks.find(firstId)->pos, movedPos);

    // Switch revision and undo back to verify activeRevisionId + full snapshot restore
    DocumentState beforeSwitch = state;
    DocumentState afterSwitch = state;
    afterSwitch.activeRevisionId = QStringLiteral("rev_1");
    undoStack.push(new SwitchRevisionCommand(state, beforeSwitch, afterSwitch, onChanged));
    QCOMPARE(state.activeRevisionId, QStringLiteral("rev_1"));
    undoStack.undo();
    QCOMPARE(state.activeRevisionId, QStringLiteral("working"));
    QCOMPARE(state.chunks.find(firstId)->pos, movedPos);

    // Undo twice from moved chunk -> cleanly back to Phase 1 with original SliceGraph intact
    undoStack.undo();
    QCOMPARE(state.slicedPhase, true);
    QCOMPARE(state.chunks.find(firstId)->pos, origPos);

    undoStack.undo();
    QCOMPARE(state.slicedPhase, false);
    QVERIFY(state.chunks.chunks().isEmpty());
    QCOMPARE(state.sliceGraph, expectedGraph);

    // Redo twice restores Phase 2 and moved chunk
    undoStack.redo();
    QCOMPARE(state.slicedPhase, true);
    QCOMPARE(state.chunks.chunks().size(), 4);
    QCOMPARE(state.chunks.find(firstId)->pos, origPos);

    undoStack.redo();
    QCOMPARE(state.slicedPhase, true);
    QCOMPARE(state.chunks.find(firstId)->pos, movedPos);
    QVERIFY(callbackCount >= 8);

    // Exercise MutateMarkupCommand, MutateChunksCommand, and convenience ApplySlicesCommand(target, source)
    MarkupModel nextMarkup = state.markup;
    MarkupItem mark;
    mark.kind = MarkupKind::Rect;
    mark.rect = QRectF(10, 10, 30, 20);
    nextMarkup.addItem(mark);
    undoStack.push(new MutateMarkupCommand(state, nextMarkup, onChanged));
    QCOMPARE(state.markup.items().size(), 1);
    undoStack.undo();
    QVERIFY(state.markup.isEmpty());

    ChunkModel nextChunks = state.chunks;
    nextChunks.setPinned({firstId}, true);
    undoStack.push(new MutateChunksCommand(state, nextChunks, onChanged));
    QVERIFY(state.chunks.find(firstId)->pinned);
    undoStack.undo();
    QVERIFY(!state.chunks.find(firstId)->pinned);

    DocumentState quickPhase1;
    quickPhase1.slicedPhase = false;
    quickPhase1.sliceGraph = expectedGraph;
    QUndoStack quickStack;
    quickStack.push(new ApplySlicesCommand(quickPhase1, source, onChanged));
    QCOMPARE(quickPhase1.slicedPhase, true);
    QCOMPARE(quickPhase1.chunks.chunks().size(), 4);
    quickStack.undo();
    QCOMPARE(quickPhase1.slicedPhase, false);
    QVERIFY(quickPhase1.chunks.chunks().isEmpty());
}

void TestMarkupUndoExport::testMarkupAutoNumberingAndBoundingRect()
{
    MarkupModel model;
    QCOMPARE(model.nextBadgeNumber(), 1);
    QVERIFY(model.isEmpty());

    MarkupItem badge1;
    badge1.kind = MarkupKind::CalloutBadge;
    badge1.points = {QPointF(50, 50)};
    badge1.color = QColor(0x7a, 0xa2, 0xf7);
    badge1.badgeNumber = 1;
    const int b1Id = model.addItem(badge1);
    QVERIFY(b1Id > 0);
    QCOMPARE(model.nextBadgeNumber(), 2);

    MarkupItem badge2;
    badge2.kind = MarkupKind::CalloutBadge;
    badge2.points = {QPointF(120, 80)};
    badge2.color = QColor(0x7a, 0xa2, 0xf7);
    badge2.badgeNumber = 2;
    const int b2Id = model.addItem(badge2);
    QVERIFY(b2Id > b1Id);
    QCOMPARE(model.nextBadgeNumber(), 3);

    MarkupItem arrow;
    arrow.kind = MarkupKind::Arrow;
    arrow.points = {QPointF(-40, 40), QPointF(20, 40)};
    arrow.color = QColor(0xf7, 0x76, 0x8e);
    arrow.strokeWidth = 3.0;
    model.addItem(arrow);

    MarkupItem label;
    label.kind = MarkupKind::Text;
    label.points = {QPointF(10, 120)};
    label.text = QStringLiteral("Move header");
    label.color = QColor(0xe0, 0xaf, 0x68);
    model.addItem(label);

    QVERIFY(!model.isEmpty());
    const QRectF bounds = model.boundingRect();
    QVERIFY2(bounds.left() <= -40.0, qPrintable(QStringLiteral("left=%1").arg(bounds.left())));
    QVERIFY(bounds.width() > 60.0);
    QVERIFY(bounds.height() > 60.0);
}

void TestMarkupUndoExport::testMarkupHitTestTranslateJsonAndOffscreenPaint()
{
    MarkupModel model;

    MarkupItem pencil;
    pencil.kind = MarkupKind::Pencil;
    pencil.points = {QPointF(10, 10), QPointF(30, 20), QPointF(50, 15), QPointF(70, 35)};
    pencil.color = QColor(0xf7, 0x76, 0x8e);
    const int pencilId = model.addItem(pencil);

    MarkupItem rectItem;
    rectItem.kind = MarkupKind::Rect;
    rectItem.rect = QRectF(80, 20, 60, 40);
    rectItem.filled = true;
    rectItem.color = QColor(0x9e, 0xce, 0x6a);
    const int rectId = model.addItem(rectItem);

    MarkupItem ellipseItem;
    ellipseItem.kind = MarkupKind::Ellipse;
    ellipseItem.rect = QRectF(150, 20, 50, 40);
    ellipseItem.filled = false;
    ellipseItem.color = QColor(0x7a, 0xa2, 0xf7);
    const int ellipseId = model.addItem(ellipseItem);

    MarkupItem lineItem;
    lineItem.kind = MarkupKind::Line;
    lineItem.points = {QPointF(20, 90), QPointF(120, 90)};
    lineItem.color = QColor(0xbb, 0x9a, 0xf7);
    model.addItem(lineItem);

    MarkupItem arrowItem;
    arrowItem.kind = MarkupKind::Arrow;
    arrowItem.points = {QPointF(20, 120), QPointF(120, 120)};
    arrowItem.color = QColor(0xe0, 0xaf, 0x68);
    model.addItem(arrowItem);

    MarkupItem textItem;
    textItem.kind = MarkupKind::Text;
    textItem.points = {QPointF(20, 140)};
    textItem.text = QStringLiteral("Check spacing");
    textItem.textPillBackdrop = true;
    textItem.color = QColor(0xc0, 0xca, 0xf5);
    model.addItem(textItem);

    MarkupItem badge;
    badge.kind = MarkupKind::CalloutBadge;
    badge.points = {QPointF(200, 140)};
    badge.color = QColor(0x7a, 0xa2, 0xf7);
    const int badgeId = model.addItem(badge);
    QCOMPARE(model.find(badgeId)->badgeNumber, 1);

    QCOMPARE(model.hitTest(QPointF(100, 40)), std::optional<int>(rectId));
    QCOMPARE(model.hitTest(QPointF(150, 40)), std::optional<int>(ellipseId));
    QCOMPARE(model.hitTest(QPointF(200, 140)), std::optional<int>(badgeId));
    QVERIFY(!model.hitTest(QPointF(500, 500)).has_value());

    model.translateItem(pencilId, QPointF(15, 5));
    QCOMPARE(model.find(pencilId)->points.first(), QPointF(25, 15));

    MarkupItem updatedRect = *model.find(rectId);
    updatedRect.filled = false;
    QVERIFY(model.updateItem(updatedRect));
    QCOMPARE(model.find(rectId)->filled, false);

    // Paint cleanly under QT_QPA_PLATFORM=offscreen onto QImage
    QImage surface(260, 200, QImage::Format_ARGB32_Premultiplied);
    surface.fill(Qt::transparent);
    QPainter p(&surface);
    model.paint(p);
    p.end();

    bool anyPainted = false;
    for (int y = 0; y < surface.height() && !anyPainted; ++y) {
        for (int x = 0; x < surface.width(); ++x) {
            if (surface.pixelColor(x, y).alpha() > 0) {
                anyPainted = true;
                break;
            }
        }
    }
    QVERIFY(anyPainted);

    const QJsonArray json = model.toJson();
    const MarkupModel roundTripped = MarkupModel::fromJson(json);
    QCOMPARE(roundTripped, model);
}

void TestMarkupUndoExport::testExportBoundsIncludeMarginAnnotations()
{
    const QSize sourceSize(400, 300);
    const QImage source = makeBorderedPageImage(sourceSize, QColor(40, 40, 40), QColor(80, 80, 80));

    ChunkModel chunks;
    chunks.applyFromFaces(source, {QRect(0, 0, 200, 300), QRect(200, 0, 200, 300)});
    const int rightId = chunks.chunks().last().id;
    QVERIFY(chunks.applyPositions({{rightId, QPoint(260, 0)}})); // pushed 60px past right edge (460)

    MarkupModel markup;
    MarkupItem arrow;
    arrow.kind = MarkupKind::Arrow;
    arrow.points = {QPointF(-40, 150), QPointF(20, 150)};
    arrow.strokeWidth = 3.0;
    markup.addItem(arrow);

    ExportOptions autoOpts;
    autoOpts.backdrop = ExportBackdropMode::SampledPage;
    autoOpts.bounds = ExportBoundsMode::AutoTrim;
    autoOpts.marginPx = 16;
    autoOpts.includeMarkup = true;

    const QRect autoBounds = Exporter::computeExportBounds(chunks, markup, sourceSize, autoOpts);
    QVERIFY2(autoBounds.left() <= -56, qPrintable(QStringLiteral("left=%1").arg(autoBounds.left())));
    QVERIFY2(autoBounds.right() >= 475, qPrintable(QStringLiteral("right=%1").arg(autoBounds.right())));

    // Rendered PNG in AutoTrim includes the left-margin arrow at (-40, 150)
    const QImage autoImg = Exporter::renderAssembled(
        chunks, markup, source, OmarchyTheme::tokyoNightFallback(), autoOpts);
    QCOMPARE(autoImg.size(), autoBounds.size());
    const QPoint arrowCanvasPt = QPoint(-40, 150) - autoBounds.topLeft();
    QVERIFY(autoImg.rect().contains(arrowCanvasPt));
    QVERIFY(autoImg.pixelColor(arrowCanvasPt) != QColor(40, 40, 40));

    ExportOptions origExpandedOpts;
    origExpandedOpts.bounds = ExportBoundsMode::OriginalFrame;
    origExpandedOpts.strictOriginalCrop = false;
    origExpandedOpts.includeMarkup = true;

    const QRect origExpanded =
        Exporter::computeExportBounds(chunks, markup, sourceSize, origExpandedOpts);
    QVERIFY(origExpanded.left() <= -40);
    QVERIFY(origExpanded.width() > sourceSize.width());
    QVERIFY(origExpanded.right() >= 459);

    ExportOptions origStrictOpts = origExpandedOpts;
    origStrictOpts.strictOriginalCrop = true;

    const QRect origStrict =
        Exporter::computeExportBounds(chunks, markup, sourceSize, origStrictOpts);
    QCOMPARE(origStrict, QRect(0, 0, sourceSize.width(), sourceSize.height()));
}

void TestMarkupUndoExport::testExportBackdropModesPixelChecks()
{
    const QSize sourceSize(180, 180);
    const QColor pageColor(228, 232, 238);
    const QImage source = makeBorderedPageImage(sourceSize, pageColor, QColor(40, 120, 180));

    // 3x3 grid of 60x60 chunks, delete the center chunk at (60, 60, 60, 60)
    QVector<QRect> faces;
    for (int gy = 0; gy < 3; ++gy) {
        for (int gx = 0; gx < 3; ++gx) {
            faces.push_back(QRect(gx * 60, gy * 60, 60, 60));
        }
    }
    ChunkModel chunks;
    chunks.applyFromFaces(source, faces);
    int centerId = -1;
    for (const Chunk& c : chunks.chunks()) {
        if (c.originalRect == QRect(60, 60, 60, 60)) {
            centerId = c.id;
            break;
        }
    }
    QVERIFY(centerId > 0);
    QVERIFY(chunks.deleteChunks({centerId}));

    MarkupModel markup;
    ThemePalette theme = OmarchyTheme::tokyoNightFallback();
    theme.surface = QColor(0x24, 0x28, 0x3b);

    ExportOptions opts;
    opts.bounds = ExportBoundsMode::OriginalFrame;
    opts.strictOriginalCrop = true;
    opts.marginPx = 0;
    opts.includeMarkup = false;

    // 1. Transparent
    opts.backdrop = ExportBackdropMode::Transparent;
    const QImage transparentImg = Exporter::renderAssembled(chunks, markup, source, theme, opts);
    QCOMPARE(transparentImg.size(), sourceSize);
    QCOMPARE(transparentImg.pixelColor(90, 90).alpha(), 0);

    // 2. SampledPage
    opts.backdrop = ExportBackdropMode::SampledPage;
    const QImage sampledImg = Exporter::renderAssembled(chunks, markup, source, theme, opts);
    QCOMPARE(sampledImg.pixelColor(90, 90), pageColor);

    // 3. ThemeSurface
    opts.backdrop = ExportBackdropMode::ThemeSurface;
    const QImage themeImg = Exporter::renderAssembled(chunks, markup, source, theme, opts);
    QCOMPARE(themeImg.pixelColor(90, 90), theme.surface);

    // 4. SubtleHatched -> non-uniform hatch lines inside the center hole
    opts.backdrop = ExportBackdropMode::SubtleHatched;
    const QImage hatchedImg = Exporter::renderAssembled(chunks, markup, source, theme, opts);
    QSet<QRgb> uniqueHoleColors;
    for (int y = 65; y < 115; ++y) {
        for (int x = 65; x < 115; ++x) {
            const QColor px = hatchedImg.pixelColor(x, y);
            QCOMPARE(px.alpha(), 255);
            uniqueHoleColors.insert(px.rgb());
        }
    }
    QVERIFY2(uniqueHoleColors.size() >= 2, "SubtleHatched backdrop must draw non-uniform hatch lines");

    // Verify SubtleHatched remains visible even when theme.surface is pure black and border is invalid
    ThemePalette blackTheme = theme;
    blackTheme.surface = QColor(0, 0, 0);
    blackTheme.border = QColor();
    const QImage blackHatched = Exporter::renderAssembled(chunks, markup, source, blackTheme, opts);
    QSet<QRgb> blackHoleColors;
    for (int y = 65; y < 115; ++y) {
        for (int x = 65; x < 115; ++x) {
            blackHoleColors.insert(blackHatched.pixelColor(x, y).rgb());
        }
    }
    QVERIFY2(blackHoleColors.size() >= 2, "SubtleHatched must stay visible on pure black surface");

    // Also test exportAssembledPng writes a valid readable PNG
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString outPng = tmp.filePath(QStringLiteral("assembled.png"));
    QVERIFY(Exporter::exportAssembledPng(outPng, chunks, markup, source, theme, opts));
    QImage reloaded(outPng);
    QVERIFY(!reloaded.isNull());
    QCOMPARE(reloaded.size(), sourceSize);
}

void TestMarkupUndoExport::testIndividualSlicesPreserveAlphaAndManifest()
{
    QImage alphaImg(80, 50, QImage::Format_ARGB32_Premultiplied);
    alphaImg.fill(Qt::transparent);
    {
        QPainter p(&alphaImg);
        p.fillRect(10, 10, 60, 30, QColor(255, 90, 110, 180));
    }

    ChunkModel chunks;
    chunks.applyFromFaces(alphaImg, {QRect(0, 0, 80, 50)});
    const int c1 = chunks.chunks().first().id;
    QVERIFY(chunks.applyPositions({{c1, QPoint(120, 40)}}));

    QImage aiImg(44, 44, QImage::Format_ARGB32_Premultiplied);
    aiImg.fill(QColor(122, 162, 247, 255));
    ChunkVariant v;
    v.id = QStringLiteral("v0");
    v.image = aiImg;
    v.prompt = QStringLiteral("Insert a settings cog button");
    v.provider = QStringLiteral("agy");
    const int c2 = chunks.addStandaloneAiChunk(QRect(20, 20, 44, 44), v);
    QVERIFY(c2 > 0);

    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString outDir = tmp.filePath(QStringLiteral("slices"));
    QVERIFY(Exporter::exportIndividualSlices(outDir, chunks, true));

    const QString slice1Path = QDir(outDir).filePath(QStringLiteral("slice_01.png"));
    const QString slice2Path = QDir(outDir).filePath(QStringLiteral("slice_02.png"));
    QVERIFY(QFile::exists(slice1Path));
    QVERIFY(QFile::exists(slice2Path));

    const QImage s1(slice1Path);
    const QImage s2(slice2Path);
    QCOMPARE(s1.size(), QSize(80, 50));
    QCOMPARE(s2.size(), QSize(44, 44));
    QCOMPARE(s1.pixelColor(0, 0).alpha(), 0);
    QCOMPARE(s1.pixelColor(20, 20).alpha(), 180);

    QFile manifestFile(QDir(outDir).filePath(QStringLiteral("manifest.json")));
    QVERIFY(manifestFile.open(QIODevice::ReadOnly));
    const QJsonDocument doc = QJsonDocument::fromJson(manifestFile.readAll());
    QVERIFY(doc.isObject());
    const QJsonArray arr = doc.object().value(QStringLiteral("slices")).toArray();
    QCOMPARE(arr.size(), 2);

    const QJsonObject firstObj = arr.at(0).toObject();
    QCOMPARE(firstObj.value(QStringLiteral("file")).toString(), QStringLiteral("slice_01.png"));
    QCOMPARE(firstObj.value(QStringLiteral("originalRect")).toObject().value(QStringLiteral("x")).toInt(), 0);
    QCOMPARE(firstObj.value(QStringLiteral("pos")).toObject().value(QStringLiteral("x")).toInt(), 120);

    const QJsonObject secondObj = arr.at(1).toObject();
    QCOMPARE(secondObj.value(QStringLiteral("file")).toString(), QStringLiteral("slice_02.png"));
    QCOMPARE(secondObj.value(QStringLiteral("aiPrompt")).toString(),
             QStringLiteral("Insert a settings cog button"));
    QCOMPARE(secondObj.value(QStringLiteral("provider")).toString(), QStringLiteral("agy"));
}

void TestMarkupUndoExport::testLayoutSummaryMentionsMovesDeletesAiAndBadges()
{
    const QImage src = makeBorderedPageImage(QSize(300, 200), Qt::white, Qt::gray);
    ChunkModel chunks;
    chunks.applyFromFaces(src, {QRect(0, 0, 100, 200), QRect(100, 0, 100, 200), QRect(200, 0, 100, 200)});
    const int id1 = chunks.chunks().at(0).id;
    const int id2 = chunks.chunks().at(1).id;

    // Delete chunk 2 and move chunk 1 to (320, 25) -> delta (+320, +25)
    QVERIFY(chunks.deleteChunks({id2}));
    QVERIFY(chunks.applyPositions({{id1, QPoint(320, 25)}}));

    // Add AI standalone chunk inside the cleared hole
    ChunkVariant aiVar;
    aiVar.prompt = QStringLiteral("Insert cog button matching header");
    aiVar.provider = QStringLiteral("agy");
    aiVar.image = QImage(40, 40, QImage::Format_ARGB32_Premultiplied);
    aiVar.image.fill(Qt::blue);
    chunks.addStandaloneAiChunk(QRect(110, 10, 40, 40), aiVar);

    // Add callout badge #1 and a text note
    MarkupModel markup;
    MarkupItem badge;
    badge.kind = MarkupKind::CalloutBadge;
    badge.points = {QPointF(130, 30)};
    badge.badgeNumber = 1;
    badge.text = QStringLiteral("Align cog here");
    markup.addItem(badge);

    const QString summary = Exporter::generateLayoutSummary(chunks, markup);
    QVERIFY(summary.contains(QStringLiteral("+320")));
    QVERIFY(summary.contains(QStringLiteral("+25")));
    QVERIFY(summary.contains(QStringLiteral("Deleted"), Qt::CaseInsensitive));
    QVERIFY(summary.contains(QStringLiteral("Insert cog button matching header")));
    QVERIFY(summary.contains(QStringLiteral("#1")));
}

QTEST_MAIN(TestMarkupUndoExport)
#include "test_markup_undo_export.moc"
