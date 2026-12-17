#pragma once

#include <QKeySequence>
#include <QList>
#include <QMap>
#include <QObject>
#include <QString>

#include <optional>

class QKeyEvent;
struct AppConfig;

enum class ActionId {
    ToggleLayer,
    SliceH,
    SliceV,
    ToggleCutMode,
    SliceEraser,
    ApplyCuts,
    SelectMove,
    MoveUp,
    MoveDown,
    MoveLeft,
    MoveRight,
    SwapUp,
    SwapDown,
    SwapLeft,
    SwapRight,
    NudgeUp,
    NudgeDown,
    NudgeLeft,
    NudgeRight,
    FineNudgeUp,
    FineNudgeDown,
    FineNudgeLeft,
    FineNudgeRight,
    ToggleGhost,
    TogglePin,
    StageChunk,
    DuplicateChunk,
    DeleteChunk,
    EdgeAlignCycle,
    WeldChunks,
    RippleBand,
    ResetChunk,
    ToggleDiffOutlines,
    OpacityDown,
    OpacityUp,
    GroupChunks,
    AiFill,
    AiAutoSlice,
    MarkupSelect,
    MarkupPencil,
    MarkupArrow,
    MarkupRect,
    MarkupEllipse,
    MarkupLine,
    MarkupText,
    MarkupBadge,
    MarkupEraser,
    SaveSession,
    SaveRevision,
    PrevRevision,
    NextRevision,
    PrevVariant,
    NextVariant,
    Undo,
    Redo,
    CopyImage,
    QuickExport,
    ExportAs,
    ZoomIn,
    ZoomOut,
    ZoomFit,
    Zoom100,
    OpenSettings,
};

struct ActionMeta {
    ActionId id;
    QString key;
    QString label;
    QString category;
    QString defaultShortcut;
};

struct ConflictInfo {
    bool hasConflict = false;
    bool isOmarchyReserved = false;
    QString conflictingActionId;
    QString message;
};

class KeybindManager : public QObject {
    Q_OBJECT

public:
    explicit KeybindManager(QObject* parent = nullptr);

    QKeySequence binding(ActionId id) const;
    ConflictInfo checkConflict(ActionId target, const QKeySequence& seq) const;
    bool setBinding(ActionId id, const QKeySequence& seq, bool allowOverrideInternal = false);
    void resetToDefaults();

    std::optional<ActionId> matchKeyEvent(const QKeyEvent* e) const;
    QString hyprlandBindLine(const QString& shortcut, const QString& captureCmd) const;

    void loadFromConfig(const AppConfig& cfg);
    void saveToConfig(AppConfig& cfg) const;

    static QList<ActionMeta> allActions();
    static std::optional<ActionMeta> metaForAction(ActionId id);
    static std::optional<ActionId> actionFromKey(const QString& key);

signals:
    void bindingsChanged();

private:
    static bool isOmarchyReservedSequence(const QKeySequence& seq, QString& outReason);

    QMap<ActionId, QKeySequence> m_bindings;
};
