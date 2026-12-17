#pragma once

#include "core/ChunkModel.h"
#include "core/MarkupModel.h"
#include "core/SliceGraph.h"

#include <QImage>
#include <QMap>
#include <QPoint>
#include <QString>
#include <QUndoCommand>

#include <functional>

struct DocumentState {
    bool slicedPhase = false;
    SliceGraph sliceGraph;
    ChunkModel chunks;
    MarkupModel markup;
    QString activeRevisionId;

    bool operator==(const DocumentState& other) const = default;
};

class StateSnapshotCommand : public QUndoCommand {
public:
    using ChangeCallback = std::function<void()>;

    StateSnapshotCommand(DocumentState& target,
                         DocumentState before,
                         DocumentState after,
                         const QString& text,
                         ChangeCallback onChanged = {},
                         QUndoCommand* parent = nullptr);

    void undo() override;
    void redo() override;

    const DocumentState& beforeState() const { return m_before; }
    const DocumentState& afterState() const { return m_after; }
    bool lastWasReplay() const { return m_lastWasReplay; }
    virtual bool isRevisionSwitch() const { return false; }

private:
    DocumentState& m_target;
    DocumentState m_before;
    DocumentState m_after;
    ChangeCallback m_onChanged;
    bool m_executedOnce = false;
    bool m_lastWasReplay = false;
};

class ApplySlicesCommand : public StateSnapshotCommand {
public:
    ApplySlicesCommand(DocumentState& target,
                       DocumentState before,
                       DocumentState after,
                       ChangeCallback onChanged = {},
                       const QString& text = QStringLiteral("Apply Slices"),
                       QUndoCommand* parent = nullptr);

    ApplySlicesCommand(DocumentState& target,
                       const QImage& sourceImage,
                       ChangeCallback onChanged = {},
                       const QString& text = QStringLiteral("Apply Slices"),
                       QUndoCommand* parent = nullptr);
};

class MoveChunksCommand : public StateSnapshotCommand {
public:
    MoveChunksCommand(DocumentState& target,
                      DocumentState before,
                      DocumentState after,
                      ChangeCallback onChanged = {},
                      const QString& text = QStringLiteral("Move Chunks"),
                      QUndoCommand* parent = nullptr);

    MoveChunksCommand(DocumentState& target,
                      const QMap<int, QPoint>& newPositions,
                      ChangeCallback onChanged = {},
                      const QString& text = QStringLiteral("Move Chunks"),
                      QUndoCommand* parent = nullptr);
};

class EditSliceGraphCommand : public StateSnapshotCommand {
public:
    EditSliceGraphCommand(DocumentState& target,
                          DocumentState before,
                          DocumentState after,
                          ChangeCallback onChanged = {},
                          const QString& text = QStringLiteral("Edit Slice Plan"),
                          QUndoCommand* parent = nullptr);

    EditSliceGraphCommand(DocumentState& target,
                          SliceGraph nextGraph,
                          ChangeCallback onChanged = {},
                          const QString& text = QStringLiteral("Edit Slice Plan"),
                          QUndoCommand* parent = nullptr);
};

class MutateChunksCommand : public StateSnapshotCommand {
public:
    MutateChunksCommand(DocumentState& target,
                        DocumentState before,
                        DocumentState after,
                        ChangeCallback onChanged = {},
                        const QString& text = QStringLiteral("Edit Chunks"),
                        QUndoCommand* parent = nullptr);

    MutateChunksCommand(DocumentState& target,
                        ChunkModel nextChunks,
                        ChangeCallback onChanged = {},
                        const QString& text = QStringLiteral("Edit Chunks"),
                        QUndoCommand* parent = nullptr);
};

class MutateMarkupCommand : public StateSnapshotCommand {
public:
    MutateMarkupCommand(DocumentState& target,
                        DocumentState before,
                        DocumentState after,
                        ChangeCallback onChanged = {},
                        const QString& text = QStringLiteral("Edit Markup"),
                        QUndoCommand* parent = nullptr);

    MutateMarkupCommand(DocumentState& target,
                        MarkupModel nextMarkup,
                        ChangeCallback onChanged = {},
                        const QString& text = QStringLiteral("Edit Markup"),
                        QUndoCommand* parent = nullptr);
};

class SwitchRevisionCommand : public StateSnapshotCommand {
public:
    SwitchRevisionCommand(DocumentState& target,
                          DocumentState before,
                          DocumentState after,
                          ChangeCallback onChanged = {},
                          const QString& text = QStringLiteral("Switch Revision"),
                          QUndoCommand* parent = nullptr);

    bool isRevisionSwitch() const override { return true; }
};
