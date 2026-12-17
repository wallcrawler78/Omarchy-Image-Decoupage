#include "core/UndoCommands.h"

namespace {

DocumentState buildAppliedSlicesState(const DocumentState& current, const QImage& sourceImage)
{
    DocumentState next = current;
    next.activeRevisionId.clear();
    next.slicedPhase = true;
    next.chunks.applyFromFaces(sourceImage, next.sliceGraph.extractFaces());
    return next;
}

DocumentState buildMovedChunksState(const DocumentState& current,
                                    const QMap<int, QPoint>& newPositions)
{
    DocumentState next = current;
    next.activeRevisionId.clear();
    next.chunks.applyPositions(newPositions);
    return next;
}

DocumentState buildEditedSliceGraphState(const DocumentState& current, SliceGraph nextGraph)
{
    DocumentState next = current;
    next.activeRevisionId.clear();
    next.sliceGraph = std::move(nextGraph);
    return next;
}

DocumentState buildMutatedChunksState(const DocumentState& current, ChunkModel nextChunks)
{
    DocumentState next = current;
    next.activeRevisionId.clear();
    next.chunks = std::move(nextChunks);
    return next;
}

DocumentState buildMutatedMarkupState(const DocumentState& current, MarkupModel nextMarkup)
{
    DocumentState next = current;
    next.activeRevisionId.clear();
    next.markup = std::move(nextMarkup);
    return next;
}

} // namespace

StateSnapshotCommand::StateSnapshotCommand(DocumentState& target,
                                           DocumentState before,
                                           DocumentState after,
                                           const QString& text,
                                           ChangeCallback onChanged,
                                           QUndoCommand* parent)
    : QUndoCommand(text, parent)
    , m_target(target)
    , m_before(std::move(before))
    , m_after(std::move(after))
    , m_onChanged(std::move(onChanged))
{
}

void StateSnapshotCommand::undo()
{
    m_lastWasReplay = true;
    m_target = m_before;
    if (m_onChanged) {
        m_onChanged();
    }
}

void StateSnapshotCommand::redo()
{
    m_lastWasReplay = m_executedOnce;
    m_executedOnce = true;
    m_target = m_after;
    if (m_onChanged) {
        m_onChanged();
    }
}

ApplySlicesCommand::ApplySlicesCommand(DocumentState& target,
                                       DocumentState before,
                                       DocumentState after,
                                       ChangeCallback onChanged,
                                       const QString& text,
                                       QUndoCommand* parent)
    : StateSnapshotCommand(target,
                           std::move(before),
                           std::move(after),
                           text,
                           std::move(onChanged),
                           parent)
{
}

ApplySlicesCommand::ApplySlicesCommand(DocumentState& target,
                                       const QImage& sourceImage,
                                       ChangeCallback onChanged,
                                       const QString& text,
                                       QUndoCommand* parent)
    : StateSnapshotCommand(target,
                           target,
                           buildAppliedSlicesState(target, sourceImage),
                           text,
                           std::move(onChanged),
                           parent)
{
}

MoveChunksCommand::MoveChunksCommand(DocumentState& target,
                                     DocumentState before,
                                     DocumentState after,
                                     ChangeCallback onChanged,
                                     const QString& text,
                                     QUndoCommand* parent)
    : StateSnapshotCommand(target,
                           std::move(before),
                           std::move(after),
                           text,
                           std::move(onChanged),
                           parent)
{
}

MoveChunksCommand::MoveChunksCommand(DocumentState& target,
                                     const QMap<int, QPoint>& newPositions,
                                     ChangeCallback onChanged,
                                     const QString& text,
                                     QUndoCommand* parent)
    : StateSnapshotCommand(target,
                           target,
                           buildMovedChunksState(target, newPositions),
                           text,
                           std::move(onChanged),
                           parent)
{
}

EditSliceGraphCommand::EditSliceGraphCommand(DocumentState& target,
                                             DocumentState before,
                                             DocumentState after,
                                             ChangeCallback onChanged,
                                             const QString& text,
                                             QUndoCommand* parent)
    : StateSnapshotCommand(target,
                           std::move(before),
                           std::move(after),
                           text,
                           std::move(onChanged),
                           parent)
{
}

EditSliceGraphCommand::EditSliceGraphCommand(DocumentState& target,
                                             SliceGraph nextGraph,
                                             ChangeCallback onChanged,
                                             const QString& text,
                                             QUndoCommand* parent)
    : StateSnapshotCommand(target,
                           target,
                           buildEditedSliceGraphState(target, std::move(nextGraph)),
                           text,
                           std::move(onChanged),
                           parent)
{
}

MutateChunksCommand::MutateChunksCommand(DocumentState& target,
                                         DocumentState before,
                                         DocumentState after,
                                         ChangeCallback onChanged,
                                         const QString& text,
                                         QUndoCommand* parent)
    : StateSnapshotCommand(target,
                           std::move(before),
                           std::move(after),
                           text,
                           std::move(onChanged),
                           parent)
{
}

MutateChunksCommand::MutateChunksCommand(DocumentState& target,
                                         ChunkModel nextChunks,
                                         ChangeCallback onChanged,
                                         const QString& text,
                                         QUndoCommand* parent)
    : StateSnapshotCommand(target,
                           target,
                           buildMutatedChunksState(target, std::move(nextChunks)),
                           text,
                           std::move(onChanged),
                           parent)
{
}

MutateMarkupCommand::MutateMarkupCommand(DocumentState& target,
                                         DocumentState before,
                                         DocumentState after,
                                         ChangeCallback onChanged,
                                         const QString& text,
                                         QUndoCommand* parent)
    : StateSnapshotCommand(target,
                           std::move(before),
                           std::move(after),
                           text,
                           std::move(onChanged),
                           parent)
{
}

MutateMarkupCommand::MutateMarkupCommand(DocumentState& target,
                                         MarkupModel nextMarkup,
                                         ChangeCallback onChanged,
                                         const QString& text,
                                         QUndoCommand* parent)
    : StateSnapshotCommand(target,
                           target,
                           buildMutatedMarkupState(target, std::move(nextMarkup)),
                           text,
                           std::move(onChanged),
                           parent)
{
}

SwitchRevisionCommand::SwitchRevisionCommand(DocumentState& target,
                                             DocumentState before,
                                             DocumentState after,
                                             ChangeCallback onChanged,
                                             const QString& text,
                                             QUndoCommand* parent)
    : StateSnapshotCommand(target,
                           std::move(before),
                           std::move(after),
                           text,
                           std::move(onChanged),
                           parent)
{
}
