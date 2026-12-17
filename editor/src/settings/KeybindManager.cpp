#include "settings/KeybindManager.h"

#include "settings/AppConfig.h"

#include <QKeyCombination>
#include <QKeyEvent>

namespace {

bool isModifierOnlyKey(int key)
{
    switch (key) {
    case Qt::Key_Shift:
    case Qt::Key_Control:
    case Qt::Key_Meta:
    case Qt::Key_Alt:
    case Qt::Key_AltGr:
    case Qt::Key_CapsLock:
    case Qt::Key_NumLock:
    case Qt::Key_ScrollLock:
    case Qt::Key_Super_L:
    case Qt::Key_Super_R:
    case Qt::Key_Hyper_L:
    case Qt::Key_Hyper_R:
        return true;
    default:
        return false;
    }
}

QKeySequence normalizeSequence(const QKeySequence& seq)
{
    if (seq.isEmpty()) {
        return {};
    }
    return QKeySequence::fromString(seq.toString(QKeySequence::PortableText),
                                    QKeySequence::PortableText);
}

} // namespace

KeybindManager::KeybindManager(QObject* parent)
    : QObject(parent)
{
    resetToDefaults();
}

QList<ActionMeta> KeybindManager::allActions()
{
    static const QList<ActionMeta> kActions = {
        {ActionId::ToggleLayer, QStringLiteral("toggle_layer"), QStringLiteral("Toggle Chunks / Markup Layer"), QStringLiteral("Layers & Slice"), QStringLiteral("Tab")},
        {ActionId::SliceH, QStringLiteral("slice_h"), QStringLiteral("Horizontal Slice"), QStringLiteral("Layers & Slice"), QStringLiteral("H")},
        {ActionId::SliceV, QStringLiteral("slice_v"), QStringLiteral("Vertical Slice"), QStringLiteral("Layers & Slice"), QStringLiteral("V")},
        {ActionId::ToggleCutMode, QStringLiteral("toggle_cut_mode"), QStringLiteral("Toggle Cull / Stop-at-Path"), QStringLiteral("Layers & Slice"), QStringLiteral("T")},
        {ActionId::SliceEraser, QStringLiteral("slice_eraser"), QStringLiteral("Slice Segment Eraser"), QStringLiteral("Layers & Slice"), QStringLiteral("X")},
        {ActionId::ApplyCuts, QStringLiteral("apply_cuts"), QStringLiteral("Apply Planned Slices"), QStringLiteral("Layers & Slice"), QStringLiteral("Return")},
        {ActionId::SelectMove, QStringLiteral("select_move"), QStringLiteral("Select / Move Tool"), QStringLiteral("Chunks"), QStringLiteral("M")},

        {ActionId::MoveUp, QStringLiteral("move_up"), QStringLiteral("Move Chunk Up"), QStringLiteral("Chunks"), QStringLiteral("Up")},
        {ActionId::MoveDown, QStringLiteral("move_down"), QStringLiteral("Move Chunk Down"), QStringLiteral("Chunks"), QStringLiteral("Down")},
        {ActionId::MoveLeft, QStringLiteral("move_left"), QStringLiteral("Move Chunk Left"), QStringLiteral("Chunks"), QStringLiteral("Left")},
        {ActionId::MoveRight, QStringLiteral("move_right"), QStringLiteral("Move Chunk Right"), QStringLiteral("Chunks"), QStringLiteral("Right")},

        {ActionId::SwapUp, QStringLiteral("swap_up"), QStringLiteral("Swap Chunk Up"), QStringLiteral("Chunks"), QStringLiteral("Shift+Up")},
        {ActionId::SwapDown, QStringLiteral("swap_down"), QStringLiteral("Swap Chunk Down"), QStringLiteral("Chunks"), QStringLiteral("Shift+Down")},
        {ActionId::SwapLeft, QStringLiteral("swap_left"), QStringLiteral("Swap Chunk Left"), QStringLiteral("Chunks"), QStringLiteral("Shift+Left")},
        {ActionId::SwapRight, QStringLiteral("swap_right"), QStringLiteral("Swap Chunk Right"), QStringLiteral("Chunks"), QStringLiteral("Shift+Right")},

        {ActionId::NudgeUp, QStringLiteral("nudge_up"), QStringLiteral("Nudge Chunk Up"), QStringLiteral("Chunks"), QStringLiteral("Ctrl+Up")},
        {ActionId::NudgeDown, QStringLiteral("nudge_down"), QStringLiteral("Nudge Chunk Down"), QStringLiteral("Chunks"), QStringLiteral("Ctrl+Down")},
        {ActionId::NudgeLeft, QStringLiteral("nudge_left"), QStringLiteral("Nudge Chunk Left"), QStringLiteral("Chunks"), QStringLiteral("Ctrl+Left")},
        {ActionId::NudgeRight, QStringLiteral("nudge_right"), QStringLiteral("Nudge Chunk Right"), QStringLiteral("Chunks"), QStringLiteral("Ctrl+Right")},

        {ActionId::FineNudgeUp, QStringLiteral("fine_nudge_up"), QStringLiteral("Fine Nudge Up (1px)"), QStringLiteral("Chunks"), QStringLiteral("Ctrl+Alt+Up")},
        {ActionId::FineNudgeDown, QStringLiteral("fine_nudge_down"), QStringLiteral("Fine Nudge Down (1px)"), QStringLiteral("Chunks"), QStringLiteral("Ctrl+Alt+Down")},
        {ActionId::FineNudgeLeft, QStringLiteral("fine_nudge_left"), QStringLiteral("Fine Nudge Left (1px)"), QStringLiteral("Chunks"), QStringLiteral("Ctrl+Alt+Left")},
        {ActionId::FineNudgeRight, QStringLiteral("fine_nudge_right"), QStringLiteral("Fine Nudge Right (1px)"), QStringLiteral("Chunks"), QStringLiteral("Ctrl+Alt+Right")},

        {ActionId::ToggleGhost, QStringLiteral("toggle_ghost"), QStringLiteral("Toggle Ghost Chunk"), QStringLiteral("Chunks"), QStringLiteral("G")},
        {ActionId::TogglePin, QStringLiteral("toggle_pin"), QStringLiteral("Toggle Pin Wall"), QStringLiteral("Chunks"), QStringLiteral("P")},
        {ActionId::StageChunk, QStringLiteral("stage_chunk"), QStringLiteral("Stage Chunk to Tray"), QStringLiteral("Chunks"), QStringLiteral("S")},
        {ActionId::DuplicateChunk, QStringLiteral("duplicate_chunk"), QStringLiteral("Duplicate Chunk"), QStringLiteral("Chunks"), QStringLiteral("D")},
        {ActionId::DeleteChunk, QStringLiteral("delete_chunk"), QStringLiteral("Delete Chunk to Hole"), QStringLiteral("Chunks"), QStringLiteral("Delete")},
        {ActionId::EdgeAlignCycle, QStringLiteral("edge_align_cycle"), QStringLiteral("Cycle Edge Align"), QStringLiteral("Chunks"), QStringLiteral("A")},
        {ActionId::WeldChunks, QStringLiteral("weld_chunks"), QStringLiteral("Weld Touching Chunks"), QStringLiteral("Chunks"), QStringLiteral("W")},
        {ActionId::RippleBand, QStringLiteral("ripple_band"), QStringLiteral("Ripple Band Tool"), QStringLiteral("Chunks"), QStringLiteral("B")},
        {ActionId::ResetChunk, QStringLiteral("reset_chunk"), QStringLiteral("Reset Chunk Position"), QStringLiteral("Chunks"), QStringLiteral("R")},
        {ActionId::ToggleDiffOutlines, QStringLiteral("toggle_diff_outlines"), QStringLiteral("Toggle Original Outlines"), QStringLiteral("Chunks"), QStringLiteral("O")},
        {ActionId::OpacityDown, QStringLiteral("opacity_down"), QStringLiteral("Decrease Chunk Opacity"), QStringLiteral("Chunks"), QStringLiteral("[")},
        {ActionId::OpacityUp, QStringLiteral("opacity_up"), QStringLiteral("Increase Chunk Opacity"), QStringLiteral("Chunks"), QStringLiteral("]")},
        {ActionId::GroupChunks, QStringLiteral("group_chunks"), QStringLiteral("Group / Ungroup Chunks"), QStringLiteral("Chunks"), QStringLiteral("Ctrl+G")},

        {ActionId::AiFill, QStringLiteral("ai_fill"), QStringLiteral("AI Fill / Prompt Chunk"), QStringLiteral("AI"), QStringLiteral("F")},
        {ActionId::AiAutoSlice, QStringLiteral("ai_auto_slice"), QStringLiteral("AI Auto-Slice"), QStringLiteral("AI"), QStringLiteral("Ctrl+Shift+A")},

        {ActionId::MarkupSelect, QStringLiteral("markup_select"), QStringLiteral("Markup Select / Move"), QStringLiteral("Markup"), QStringLiteral("0")},
        {ActionId::MarkupPencil, QStringLiteral("markup_pencil"), QStringLiteral("Markup Pencil"), QStringLiteral("Markup"), QStringLiteral("1")},
        {ActionId::MarkupArrow, QStringLiteral("markup_arrow"), QStringLiteral("Markup Arrow"), QStringLiteral("Markup"), QStringLiteral("2")},
        {ActionId::MarkupRect, QStringLiteral("markup_rect"), QStringLiteral("Markup Rectangle"), QStringLiteral("Markup"), QStringLiteral("3")},
        {ActionId::MarkupEllipse, QStringLiteral("markup_ellipse"), QStringLiteral("Markup Ellipse"), QStringLiteral("Markup"), QStringLiteral("4")},
        {ActionId::MarkupLine, QStringLiteral("markup_line"), QStringLiteral("Markup Line"), QStringLiteral("Markup"), QStringLiteral("5")},
        {ActionId::MarkupText, QStringLiteral("markup_text"), QStringLiteral("Markup Text"), QStringLiteral("Markup"), QStringLiteral("6")},
        {ActionId::MarkupBadge, QStringLiteral("markup_badge"), QStringLiteral("Markup Callout Badge"), QStringLiteral("Markup"), QStringLiteral("7")},
        {ActionId::MarkupEraser, QStringLiteral("markup_eraser"), QStringLiteral("Markup Eraser"), QStringLiteral("Markup"), QStringLiteral("8")},

        {ActionId::SaveSession, QStringLiteral("save_session"), QStringLiteral("Save Session"), QStringLiteral("Session & Export"), QStringLiteral("Ctrl+S")},
        {ActionId::SaveRevision, QStringLiteral("save_revision"), QStringLiteral("Snapshot Layout Revision"), QStringLiteral("Session & Export"), QStringLiteral("Ctrl+Shift+S")},
        {ActionId::PrevRevision, QStringLiteral("prev_revision"), QStringLiteral("Previous Layout Revision"), QStringLiteral("Session & Export"), QStringLiteral("Alt+[")},
        {ActionId::NextRevision, QStringLiteral("next_revision"), QStringLiteral("Next Layout Revision"), QStringLiteral("Session & Export"), QStringLiteral("Alt+]")},
        {ActionId::PrevVariant, QStringLiteral("prev_variant"), QStringLiteral("Previous AI Variant"), QStringLiteral("AI"), QStringLiteral(",")},
        {ActionId::NextVariant, QStringLiteral("next_variant"), QStringLiteral("Next AI Variant"), QStringLiteral("AI"), QStringLiteral(".")},

        {ActionId::Undo, QStringLiteral("undo"), QStringLiteral("Undo"), QStringLiteral("Edit & View"), QStringLiteral("Ctrl+Z")},
        {ActionId::Redo, QStringLiteral("redo"), QStringLiteral("Redo"), QStringLiteral("Edit & View"), QStringLiteral("Ctrl+Shift+Z")},
        {ActionId::CopyImage, QStringLiteral("copy_image"), QStringLiteral("Copy Assembled Image"), QStringLiteral("Session & Export"), QStringLiteral("Ctrl+C")},
        {ActionId::QuickExport, QStringLiteral("quick_export"), QStringLiteral("Quick Export PNG"), QStringLiteral("Session & Export"), QStringLiteral("Ctrl+E")},
        {ActionId::ExportAs, QStringLiteral("export_as"), QStringLiteral("Export As..."), QStringLiteral("Session & Export"), QStringLiteral("Ctrl+Shift+E")},

        {ActionId::ZoomIn, QStringLiteral("zoom_in"), QStringLiteral("Zoom In"), QStringLiteral("Edit & View"), QStringLiteral("Ctrl+=")},
        {ActionId::ZoomOut, QStringLiteral("zoom_out"), QStringLiteral("Zoom Out"), QStringLiteral("Edit & View"), QStringLiteral("Ctrl+-")},
        {ActionId::ZoomFit, QStringLiteral("zoom_fit"), QStringLiteral("Zoom to Fit"), QStringLiteral("Edit & View"), QStringLiteral("Ctrl+0")},
        {ActionId::Zoom100, QStringLiteral("zoom_100"), QStringLiteral("Zoom to 100%"), QStringLiteral("Edit & View"), QStringLiteral("Ctrl+1")},
        {ActionId::OpenSettings, QStringLiteral("open_settings"), QStringLiteral("Open Settings"), QStringLiteral("Edit & View"), QStringLiteral("Ctrl+,")},
    };
    return kActions;
}

std::optional<ActionMeta> KeybindManager::metaForAction(ActionId id)
{
    for (const ActionMeta& meta : allActions()) {
        if (meta.id == id) {
            return meta;
        }
    }
    return std::nullopt;
}

std::optional<ActionId> KeybindManager::actionFromKey(const QString& key)
{
    for (const ActionMeta& meta : allActions()) {
        if (meta.key == key) {
            return meta.id;
        }
    }
    return std::nullopt;
}

QKeySequence KeybindManager::binding(ActionId id) const
{
    return m_bindings.value(id);
}

bool KeybindManager::isOmarchyReservedSequence(const QKeySequence& seq, QString& outReason)
{
    for (int i = 0; i < seq.count(); ++i) {
        const QKeyCombination comb = seq[i];
        const Qt::KeyboardModifiers mods = comb.keyboardModifiers();
        const Qt::Key key = comb.key();

        if (key == Qt::Key_Print || key == Qt::Key_SysReq) {
            if (mods.testFlag(Qt::MetaModifier) && mods.testFlag(Qt::ControlModifier)) {
                outReason = QStringLiteral("Conflicts with reserved Omarchy shortcut (Super+Ctrl+Print).");
            } else if (mods.testFlag(Qt::MetaModifier)) {
                outReason = QStringLiteral("Conflicts with reserved Omarchy shortcut (Super+Print).");
            } else if (mods.testFlag(Qt::AltModifier)) {
                outReason = QStringLiteral("Conflicts with reserved Omarchy shortcut (Alt+Print).");
            } else {
                outReason = QStringLiteral("Conflicts with reserved Omarchy screenshot shortcut (Print).");
            }
            return true;
        }

        if (mods.testFlag(Qt::MetaModifier)
            || key == Qt::Key_Super_L
            || key == Qt::Key_Super_R
            || key == Qt::Key_Meta) {
            if (mods.testFlag(Qt::ControlModifier) && mods.testFlag(Qt::AltModifier) && key == Qt::Key_C) {
                outReason = QStringLiteral("Conflicts with reserved Omarchy shortcut (Super+Ctrl+Alt+C).");
            } else if (mods.testFlag(Qt::ControlModifier) && key == Qt::Key_C) {
                outReason = QStringLiteral("Conflicts with reserved Omarchy color picker shortcut (Super+Ctrl+C).");
            } else {
                outReason = QStringLiteral("Conflicts with reserved Hyprland/Omarchy Super (Meta) global shortcut.");
            }
            return true;
        }
    }
    return false;
}

ConflictInfo KeybindManager::checkConflict(ActionId target, const QKeySequence& seq) const
{
    const QKeySequence normalized = normalizeSequence(seq);
    if (normalized.isEmpty()) {
        return {};
    }

    QString reservedReason;
    if (isOmarchyReservedSequence(normalized, reservedReason)) {
        return ConflictInfo{
            true,
            true,
            {},
            reservedReason,
        };
    }

    for (const ActionMeta& meta : allActions()) {
        if (meta.id == target) {
            continue;
        }
        const QKeySequence existing = normalizeSequence(m_bindings.value(meta.id));
        if (!existing.isEmpty() && existing == normalized) {
            return ConflictInfo{
                true,
                false,
                meta.key,
                QStringLiteral("Shortcut %1 is already assigned to \"%2\".")
                    .arg(normalized.toString(QKeySequence::NativeText), meta.label),
            };
        }
    }

    return {};
}

bool KeybindManager::setBinding(ActionId id, const QKeySequence& seq, bool allowOverrideInternal)
{
    const QKeySequence normalized = normalizeSequence(seq);
    const ConflictInfo conflict = checkConflict(id, normalized);

    if (conflict.isOmarchyReserved) {
        return false;
    }

    if (conflict.hasConflict) {
        if (!allowOverrideInternal) {
            return false;
        }
        if (const auto conflictingId = actionFromKey(conflict.conflictingActionId)) {
            m_bindings.insert(*conflictingId, QKeySequence{});
        }
    }

    m_bindings.insert(id, normalized);
    emit bindingsChanged();
    return true;
}

void KeybindManager::resetToDefaults()
{
    m_bindings.clear();
    for (const ActionMeta& meta : allActions()) {
        m_bindings.insert(meta.id, normalizeSequence(QKeySequence(meta.defaultShortcut)));
    }
    emit bindingsChanged();
}

std::optional<ActionId> KeybindManager::matchKeyEvent(const QKeyEvent* e) const
{
    if (!e) {
        return std::nullopt;
    }

    const int rawKey = e->key();
    if (rawKey == 0 || rawKey == Qt::Key_unknown || isModifierOnlyKey(rawKey)) {
        return std::nullopt;
    }

    const Qt::KeyboardModifiers relevantMods = e->modifiers()
        & (Qt::ShiftModifier | Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier);
    const Qt::Key qtKey = static_cast<Qt::Key>(rawKey);
    const QKeySequence candidate = normalizeSequence(QKeySequence(QKeyCombination(relevantMods, qtKey)));

    if (!candidate.isEmpty()) {
        for (const ActionMeta& meta : allActions()) {
            const QKeySequence bound = m_bindings.value(meta.id);
            if (!bound.isEmpty() && bound == candidate) {
                return meta.id;
            }
        }
    }

    // Convenience fallbacks when not explicitly overridden by another binding:
    // - Ctrl++ / Ctrl+Shift+= -> ZoomIn (when bound to Ctrl+=)
    // - Backspace -> DeleteChunk (when bound to Delete)
    // - Keypad Enter -> ApplyCuts (when bound to Return)
    if (qtKey == Qt::Key_Plus
        && (relevantMods == Qt::ControlModifier
            || relevantMods == (Qt::ControlModifier | Qt::ShiftModifier))) {
        if (m_bindings.value(ActionId::ZoomIn) == QKeySequence(QStringLiteral("Ctrl+="))) {
            return ActionId::ZoomIn;
        }
    }
    if (qtKey == Qt::Key_Equal && relevantMods == (Qt::ControlModifier | Qt::ShiftModifier)) {
        if (m_bindings.value(ActionId::ZoomIn) == QKeySequence(QStringLiteral("Ctrl+="))) {
            return ActionId::ZoomIn;
        }
    }
    if (qtKey == Qt::Key_Backspace && relevantMods == Qt::NoModifier) {
        if (m_bindings.value(ActionId::DeleteChunk) == QKeySequence(QStringLiteral("Delete"))) {
            return ActionId::DeleteChunk;
        }
    }
    if (qtKey == Qt::Key_Enter && relevantMods == Qt::NoModifier) {
        if (m_bindings.value(ActionId::ApplyCuts) == QKeySequence(QStringLiteral("Return"))) {
            return ActionId::ApplyCuts;
        }
    }

    return std::nullopt;
}

QString KeybindManager::hyprlandBindLine(const QString& shortcut, const QString& captureCmd) const
{
    const QString cleanShortcut = shortcut.trimmed().isEmpty()
        ? QStringLiteral("SUPER SHIFT, X")
        : shortcut.trimmed();
    const QString cleanCmd = captureCmd.trimmed().isEmpty()
        ? QStringLiteral("~/.local/bin/omarchy-decoupage-capture default")
        : captureCmd.trimmed();
    return QStringLiteral("bindd = %1, Omarchy Image Decoupage, exec, %2")
        .arg(cleanShortcut, cleanCmd);
}

void KeybindManager::loadFromConfig(const AppConfig& cfg)
{
    m_bindings.clear();
    // Pass 1: only assign defaults to actions absent from cfg.keybindings so
    // swapped shortcuts present in cfg.keybindings do not collide with defaults.
    for (const ActionMeta& meta : allActions()) {
        if (cfg.keybindings.contains(meta.key)) {
            m_bindings.insert(meta.id, QKeySequence{});
        } else {
            m_bindings.insert(meta.id, normalizeSequence(QKeySequence(meta.defaultShortcut)));
        }
    }

    // Pass 2: apply configured bindings; record malformed/reserved/conflicting
    // non-empty entries so Pass 3 can restore defaults where safe.
    QList<ActionId> fallbackCandidates;
    for (auto it = cfg.keybindings.constBegin(); it != cfg.keybindings.constEnd(); ++it) {
        const auto idOpt = actionFromKey(it.key());
        if (!idOpt.has_value()) {
            continue;
        }
        if (it.value().trimmed().isEmpty()) {
            m_bindings.insert(*idOpt, QKeySequence{});
            continue;
        }
        const QKeySequence seq = normalizeSequence(QKeySequence::fromString(it.value(), QKeySequence::PortableText));
        if (seq.isEmpty() || checkConflict(*idOpt, seq).hasConflict) {
            fallbackCandidates.append(*idOpt);
            continue;
        }
        m_bindings.insert(*idOpt, seq);
    }

    // Pass 3: restore conflict-free defaults for rejected non-empty config entries.
    for (const ActionId id : fallbackCandidates) {
        const auto metaOpt = metaForAction(id);
        if (!metaOpt.has_value()) {
            continue;
        }
        const QKeySequence defSeq = normalizeSequence(QKeySequence(metaOpt->defaultShortcut));
        if (!defSeq.isEmpty() && !checkConflict(id, defSeq).hasConflict) {
            m_bindings.insert(id, defSeq);
        }
    }

    emit bindingsChanged();
}

void KeybindManager::saveToConfig(AppConfig& cfg) const
{
    cfg.keybindings.clear();
    for (const ActionMeta& meta : allActions()) {
        cfg.keybindings.insert(
            meta.key,
            m_bindings.value(meta.id).toString(QKeySequence::PortableText));
    }
}
