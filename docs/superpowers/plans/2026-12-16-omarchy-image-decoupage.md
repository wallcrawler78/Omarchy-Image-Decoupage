# Omarchy Image Decoupage Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use `superpowers:subagent-driven-development` (recommended) or `superpowers:executing-plans` to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Build **Omarchy Image Decoupage**, an Omarchy shell plugin (`BarWidget.qml` + `Panel.qml`) paired with a native Qt6 C++20 screenshot slicer, magnetic puzzle-piece layout editor, two-layer markup tool, revision/variant manager, and Omarchy-integrated AI assistant.

**Architecture:** A thin Quickshell QML plugin (`io.github.wallcrawler78.omarchy-image-decoupage`) lives in `omarchy-shell` and launches a standalone native Qt6/C++20 editor (`omarchy-decoupage`) via `bin/omarchy-decoupage-capture`, keeping `omarchy-shell` isolated from crashes and huge scrolling captures. Inside the editor, all slicing geometry, rigid magnetic chunk physics, markup state, undo history, session/revision persistence, and PNG export live in a display-independent `decoupage_core` static library tested headlessly via CTest/QtTest, while the Qt6Widgets UI layer adds 60fps zoom/pan, damped spring wiggle physics, live Omarchy `colors.toml` theming, bespoke Qt6Svg icons, Settings/Keybinding Recorder dialogs, and async Omarchy AI agent + Nano Banana workers.

**Tech Stack:** C++20, CMake, Qt6 (`Qt6Core`, `Qt6Gui`, `Qt6Widgets`, `Qt6Svg`, `Qt6Network`, `Qt6Test`), Quickshell QML (`PluginBarApi`, `BarWidget`, `Panel`), Bash, `grim`/`slurp`/`wl-copy`/`wl-paste`/`hyprctl`, Omarchy CLI (`omarchy capture screenshot`, `omarchy plugin validate`, `omarchy agent account list`, `omarchy models status`, `omarchy agent look`).

**Spec:** [omarchy-slice-design.md](file:///home/dbacon/.gemini/antigravity/brain/03c48b34-47f9-4b07-93e7-4de574921ed1/omarchy-slice-design.md) (committed into the repo in Task 1 at `docs/superpowers/specs/2026-12-16-omarchy-image-decoupage-design.md`).

## Global Constraints

- **Repository & Local Path:** `https://github.com/wallcrawler78/Omarchy-Image-Decoupage`, checked out at `/home/dbacon/.gemini/antigravity/scratch/Omarchy-Image-Decoupage`.
- **Omarchy Plugin ID & Schema:** `io.github.wallcrawler78.omarchy-image-decoupage`, `schemaVersion: 1`, must never use `omarchy.*`, must interact via `PluginBarApi`, and must pass `omarchy plugin validate`.
- **Zero External Runtime Downloads:** Core binary builds and runs solely against system-installed Qt6 SDK, CMake, g++, and standard Omarchy/Wayland CLI tools.
- **Rigid Non-Resizing Chunks:** Every chunk's `QSize` is strictly immutable after slicing or generation.
- **Strict Non-Overlap Invariant:** No two active (non-staged, non-ghosted) chunks may ever have intersecting rects (`a.rect().intersects(b.rect()) == false`).
- **Strict Layer Isolation:** `Chunks` and `Markup` are independent layers; picking any tool in either section automatically activates that tool's layer, and actions in one layer never mutate the other.
- **Zero Omarchy Keybinding Conflicts:** Default in-editor shortcuts never use `Super` or `Print`; KeybindManager flags collisions against `Print`, `Alt+Print`, `Super+Print`, `Super+Ctrl+Print`, `Super+Ctrl+C`, `Super+Ctrl+Alt+C`, and standard Hyprland `Super+...` bindings.
- **Subprocess Permission Boundary:** `claude` and `codex` always run strictly read-only (stdout JSON/SVG only); `agy` raster fill runs only inside an isolated `/tmp/omarchy-decoupage-job-<uuid>/` directory (cleaned on completion/cancel); API keys are stored only in `~/.config/omarchy-decoupage/secrets.json` (`0600`) and never logged or exported.
- **Storage Paths:** Config `~/.config/omarchy-decoupage/config.json`, secrets `~/.config/omarchy-decoupage/secrets.json`, managed sessions `~/.local/share/omarchy-decoupage/sessions/<id>.decoupage/`, recents `~/.local/share/omarchy-decoupage/recent.json`, default export folder `~/Pictures/OmarchyDecoupage`.

## Review Focus

1. **Very tall scrolling web captures (e.g., `1440×12000`):** Auto-Slicer downscale→upscale coordinate mapping must stay within exact `[0..W]×[0..H]` integer bounds without rounding overflow, and CanvasView zoom/scroll must stay bounded and responsive (tested in Task 7 & Task 8).
2. **Dangling non-closing slice stubs and collinear/duplicate cuts:** Deleting one middle segment of an internal T-junction or adding a cut at an identical coordinate must never crash face extraction, produce zero-area chunks, or drop pixels from `[0..W]×[0..H]` (tested in Task 3).
3. **Mismatched-size chunk leaping and swapping around pinned walls:** Moving a wide chunk past a narrow pinned chunk next to an unpinned chunk must strictly preserve Non-Overlap across every chunk and never move any pinned chunk (tested in Task 4).
4. **Missing or malformed host environment files:** Absent/corrupt `colors.toml`, empty `omarchy agent account list`, corrupt `recent.json`, or a stale `.lock` left after a crash must degrade gracefully (Tokyo Night fallback, "Not configured" provider badge, stale-PID lock recovery) without crashing (tested in Task 1, Task 6, Task 7).
5. **AI Slot spanning a chunk boundary & malformed/mismatched AI outputs:** Dragging an AI Slot starting inside a chunk across its border must clamp cleanly to that chunk's bounds (starting in open space must clamp to empty space), and non-SVG/invalid or wrong-dimension AI outputs must either crop/scale cleanly to exact target `(W×H)` or report a non-destructive error leaving the chunk intact (tested in Task 7 & Task 8).

---

## File Map

```text
Omarchy-Image-Decoupage/
├── README.md
├── docs/superpowers/
│   ├── specs/2026-12-16-omarchy-image-decoupage-design.md
│   └── plans/2026-12-16-omarchy-image-decoupage.md
├── scripts/install.sh
├── bin/omarchy-decoupage-capture
├── plugin/
│   ├── manifest.json
│   ├── BarWidget.qml
│   ├── Panel.qml
│   └── icons/decoupage.svg
└── editor/
    ├── CMakeLists.txt
    ├── assets/icons.qrc + assets/icons/*.svg
    ├── src/
    │   ├── main.cpp
    │   ├── theme/{OmarchyTheme,IconLoader}.{h,cpp}
    │   ├── settings/{AppConfig,KeybindManager}.{h,cpp}
    │   ├── core/{SliceGraph,ChunkModel,LayoutPhysics,MarkupModel,UndoCommands,Exporter,SessionStore}.{h,cpp}
    │   ├── ai/{ProviderRegistry,AutoSlicerWorker,ChunkFillWorker}.{h,cpp}
    │   └── ui/{SpringAnimator,CanvasView,AiPromptPopup,SettingsDialog,MainWindow}.{h,cpp}
    └── tests/
        ├── test_theme_and_icons.cpp
        ├── test_config_and_keybinds.cpp
        ├── test_slice_graph.cpp
        ├── test_chunk_physics.cpp
        ├── test_markup_undo_export.cpp
        ├── test_session_store.cpp
        ├── test_ai_providers.cpp
        ├── test_spring_and_canvas.cpp
        ├── test_mainwindow_smoke.cpp
        └── test_settings_dialog.cpp
```

---

### Task 1: Repository Bootstrap, CMake Qt6 Skeleton, OmarchyTheme & Bespoke SVG IconLoader

**Files:**
- Create: `docs/superpowers/specs/2026-12-16-omarchy-image-decoupage-design.md`
- Create: `docs/superpowers/plans/2026-12-16-omarchy-image-decoupage.md`
- Create: `editor/CMakeLists.txt`
- Create: `editor/assets/icons.qrc`
- Create: `editor/assets/icons/*.svg` (complete cohesive 24×24 stroke-aligned icon pack)
- Create: `editor/src/theme/OmarchyTheme.h`, `editor/src/theme/OmarchyTheme.cpp`
- Create: `editor/src/theme/IconLoader.h`, `editor/src/theme/IconLoader.cpp`
- Create: `editor/src/main.cpp` (minimal compilable entry stub replaced in Task 9)
- Test: `editor/tests/test_theme_and_icons.cpp`

**Interfaces:**
- Consumes: Qt6 (`Core`, `Gui`, `Widgets`, `Svg`, `Network`, `Test`).
- Produces:
  - `struct ThemePalette { QString name; bool isLight; QColor background, surface, surfaceElevated, border, foreground, foregroundMuted, accent, accentSoft, selection, danger, warning, success; QColor ansi[16]; };`
  - `class OmarchyTheme : public QObject` with `static ThemePalette parseColorsToml(const QString& tomlText, bool isLight, const QString& themeName = {})`, `static ThemePalette tokyoNightFallback()`, `bool loadFromDirectory(const QString& themeDir)`, `void watchCurrentTheme()`, `const ThemePalette& palette() const`, `QString buildStyleSheet(double chromeOpacity, const QColor& accentOverride = {}) const`, signal `void themeChanged(const ThemePalette&)`.
  - `class IconLoader` with `static QIcon load(const QString& name, const QColor& tint, int px = 20)`, `static QPixmap renderPixmap(const QString& name, const QColor& tint, int px, qreal dpr = 1.0)`, `static QStringList allIconNames()`.

- [ ] **Step 1: Initialize repository and commit design + plan docs**

Clone `https://github.com/wallcrawler78/Omarchy-Image-Decoupage` into `/home/dbacon/.gemini/antigravity/scratch/Omarchy-Image-Decoupage` (or `git init` with remote `origin` pointing to it if network is sandboxed during bootstrap). Copy the approved design spec and this plan into `docs/superpowers/`. Add `.gitignore` ignoring `editor/build/` and editor swap files.

- [ ] **Step 2: Create `editor/CMakeLists.txt`, `editor/assets/icons.qrc`, minimal `editor/src/main.cpp`, and failing `editor/tests/test_theme_and_icons.cpp`**

Configure `CMakeLists.txt` with C++20, `CMAKE_AUTOMOC ON`, `CMAKE_AUTORCC ON`, `find_package(Qt6 REQUIRED COMPONENTS Core Gui Widgets Svg Network Test)`, static library `decoupage_core`, executable `omarchy-decoupage`, and `enable_testing()` with helper macro `add_decoupage_test(name src)` running tests with `QT_QPA_PLATFORM=offscreen`.

Write `test_theme_and_icons.cpp` asserting:
- `testParseDarkColorsToml()`: parses sample `colors.toml` (`background = "#1a1b26"`, `foreground = "#c0caf5"`, `accent = "#7aa2f7"`, `color0`..`color15`), verifies `isLight == false` and derived `surface`/`surfaceElevated`/`border` contrast cleanly against `background`.
- `testParseLightMode()`: loads a temp dir containing `colors.toml` + empty `light.mode` file, verifies `palette().isLight == true`.
- `testMalformedAndMissingFallback()` *(Review Focus #4)*: verifies missing dir and truncated garbage `colors.toml` return `tokyoNightFallback()` without crashing.
- `testAllBespokeIconsRender()`: iterates `IconLoader::allIconNames()` (must include at least 36 named icons covering every Slice, Chunk, Markup, Revision, Export, Settings, and Capture tool), asserts each loads non-null `QPixmap` at `24px` (`dpr=2.0`, `48×48` non-transparent pixels) tinted to `#7aa2f7`.

- [ ] **Step 3: Run CTest to verify failure**

Run: `cmake -S editor -B editor/build && cmake --build editor/build --target test_theme_and_icons && ctest --test-dir editor/build -R test_theme_and_icons --output-on-failure`
Expected: FAIL (missing `OmarchyTheme` / `IconLoader` / icon resources).

- [ ] **Step 4: Author bespoke 24×24 vector SVG icon set and implement `OmarchyTheme` + `IconLoader`**

Author crisp, stroke-consistent (`stroke-width="1.75"`, `stroke-linecap="round"`, `stroke-linejoin="round"`, `currentColor`) SVGs in `editor/assets/icons/` registered in `icons.qrc`.
Implement `OmarchyTheme` (line-based TOML key=`"#rrggbb"` parser, `light.mode` check, derived surface/border/accentSoft tokens, `QFileSystemWatcher` on `~/.config/omarchy/current/theme` and `~/.config/omarchy/current`, modern QSS generator respecting `chromeOpacity`) and `IconLoader` (replaces `currentColor` with `tint.name(QColor::HexRgb)` and renders via `QSvgRenderer` at `px * dpr`).

- [ ] **Step 5: Run tests to verify pass**

Run: `cmake --build editor/build --target test_theme_and_icons omarchy-decoupage && ctest --test-dir editor/build -R test_theme_and_icons --output-on-failure`
Expected: PASS (100% tests passed).

- [ ] **Step 6: Commit**

```bash
git add docs/ .gitignore editor/
git commit -m "feat: bootstrap Qt6 CMake build, OmarchyTheme, and bespoke SVG icon pack"
```

---

### Task 2: Config Persistence & Omarchy-Safe KeybindManager

**Files:**
- Create: `editor/src/settings/AppConfig.h`, `editor/src/settings/AppConfig.cpp`
- Create: `editor/src/settings/KeybindManager.h`, `editor/src/settings/KeybindManager.cpp`
- Modify: `editor/CMakeLists.txt` (add settings sources & test)
- Test: `editor/tests/test_config_and_keybinds.cpp`

**Interfaces:**
- Consumes: `Qt6Core`, `Qt6Gui` (`QKeySequence`).
- Produces:
  - `enum class ExportBackdropMode { SampledPage, ThemeSurface, SubtleHatched, Transparent };`
  - `enum class ExportBoundsMode { AutoTrim, OriginalFrame };`
  - `enum class CaptureMode { Region, Window, Fullscreen, Scroll, Clipboard };`
  - `enum class GlobalShortcutAction { RunDefaultCapture, OpenCaptureMenu };`
  - `struct AppConfig`: all persisted fields with spec defaults (`defaultExportDir = "~/Pictures/OmarchyDecoupage"`, `filenameTemplate = "decoupage_{date}_{time}"`, `backdropMode = SampledPage`, `boundsMode = AutoTrim`, `strictOriginalCrop = false`, `exportMarginPx = 16`, `includeMarkupOnExport = true`, `includeGhostsOnExport = false`, `includeDiffOutlinesOnExport = false`, `autoCopyOnExport = false`, `followOmarchyTheme = true`, `customAccentHex = ""`, `chromeOpacity = 0.94`, `ghostOpacity = 0.55`, `diffOutlineOpacity = 0.45`, `motionIntensity = 70`, `snapThresholdPx = 14`, `nudgeStepPx = 8`, `openCanvasStridePx = 64`, `defaultCaptureMode = Region`, `globalShortcutAction = RunDefaultCapture`, `globalHyprShortcut = "SUPER SHIFT, X"`, `autoSlicerProviderId = "auto"`, `chunkFillProviderId = "auto"`, `geminiImageModel = "gemini-nano-banana-3"`, `geminiVisionModel = "gemini-4-hydrogen"`, `openaiImageModel = "gpt-image-1"`, `maxAutoSavedSessions = 25`, `QMap<QString, QString> keybindings`), plus `struct ApiSecrets { QString geminiApiKey, openaiApiKey, openrouterApiKey; }`.
  - Methods: `bool loadConfig(const QString& configPath, const QString& secretsPath)`, `bool saveConfig(const QString& configPath, const QString& secretsPath) const` (enforcing `0600` on `secretsPath`), `QString effectiveGeminiKey() const` (config secret else `qEnvironmentVariable("GEMINI_API_KEY")`), same for OpenAI/OpenRouter.
  - `enum class ActionId`: full set of actions (ToggleLayer, SliceH, SliceV, ToggleCutMode, SliceEraser, ApplyCuts, SelectMove, MoveUp/Down/Left/Right, SwapUp/Down/Left/Right, NudgeUp/Down/Left/Right, FineNudgeUp/Down/Left/Right, ToggleGhost, TogglePin, StageChunk, DuplicateChunk, DeleteChunk, EdgeAlignCycle, WeldChunks, RippleBand, ResetChunk, ToggleDiffOutlines, OpacityDown, OpacityUp, GroupChunks, AiFill, AiAutoSlice, MarkupSelect, MarkupPencil, MarkupArrow, MarkupRect, MarkupEllipse, MarkupLine, MarkupText, MarkupBadge, MarkupEraser, SaveSession, SaveRevision, PrevRevision, NextRevision, PrevVariant, NextVariant, Undo, Redo, CopyImage, QuickExport, ExportAs, ZoomIn, ZoomOut, ZoomFit, Zoom100, OpenSettings).
  - `struct ConflictInfo { bool hasConflict; bool isOmarchyReserved; QString conflictingActionId; QString message; };`
  - `class KeybindManager : public QObject` with `QKeySequence binding(ActionId) const`, `ConflictInfo checkConflict(ActionId target, const QKeySequence& seq) const`, `bool setBinding(ActionId, const QKeySequence&, bool allowOverrideInternal = false)`, `void resetToDefaults()`, `std::optional<ActionId> matchKeyEvent(QKeyEvent* e) const`, `QString hyprlandBindLine(const QString& shortcut, const QString& captureCmd) const`, `static QList<ActionMeta> allActions()`.

- [ ] **Step 1: Write failing `editor/tests/test_config_and_keybinds.cpp`**

Assert:
- `testConfigRoundTripAndSecretPermissions()`: saves `AppConfig` + `ApiSecrets` to temp paths, verifies `secrets.json` has POSIX mode `0600` and API keys never appear in `config.json`, reloads and verifies all fields match verbatim.
- `testDefaultKeybindsHaveZeroConflicts()`: iterates all `ActionId` defaults, asserts zero internal duplicates and zero `isOmarchyReserved` hits (`Print`, `Super+...`).
- `testOmarchyReservedConflictDetection()`: asserts `checkConflict(ActionId::AiFill, QKeySequence("Print"))` and `QKeySequence("Meta+Ctrl+C")` and `QKeySequence("Meta+H")` return `hasConflict == true && isOmarchyReserved == true`.
- `testInternalConflictAndRebind()`: binds `ActionId::ToggleGhost` to `"K"`, asserts binding `ActionId::TogglePin` to `"K"` flags `conflictingActionId == "toggle_ghost"`, and `resetToDefaults()` restores `"G"` / `"P"`.

- [ ] **Step 2: Run test to verify failure**

Run: `cmake --build editor/build --target test_config_and_keybinds && ctest --test-dir editor/build -R test_config_and_keybinds --output-on-failure`
Expected: FAIL.

- [ ] **Step 3: Implement `AppConfig` and `KeybindManager`**

Implement JSON read/write with atomic `QSaveFile` and `QFile::setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner)` for `secrets.json`. Implement full `ActionId` table with exact spec default keybindings (Tab, H, V, T, X, Return, M, Arrows, Shift+Arrows, Ctrl+Arrows, Ctrl+Alt+Arrows, G, P, S, D, Delete, A, W, B, R, O, `[`, `]`, Ctrl+G, F, Ctrl+Shift+A, 1–8, Ctrl+S, Ctrl+Shift+S, Alt+`[`, Alt+`]`, `,`, `.`, Ctrl+Z, Ctrl+Shift+Z, Ctrl+C, Ctrl+E, Ctrl+Shift+E, Ctrl+=, Ctrl+-, Ctrl+0, Ctrl+1, Ctrl+,) and Omarchy/Hyprland reserved-chord checker (rejects any `Meta`/Super modifier or `Print` key with descriptive warning).

- [ ] **Step 4: Run test to verify pass**

Run: `cmake --build editor/build --target test_config_and_keybinds && ctest --test-dir editor/build -R test_config_and_keybinds --output-on-failure`
Expected: PASS.

- [ ] **Step 5: Commit**

```bash
git add editor/CMakeLists.txt editor/src/settings/ editor/tests/test_config_and_keybinds.cpp
git commit -m "feat: add AppConfig JSON/secrets store and Omarchy-safe KeybindManager"
```

---

### Task 3: Orthogonal SliceGraph Engine (Cull, Stop-at-Path, Segment Erasure & Planar Face Extraction)

**Files:**
- Create: `editor/src/core/SliceGraph.h`, `editor/src/core/SliceGraph.cpp`
- Modify: `editor/CMakeLists.txt`
- Test: `editor/tests/test_slice_graph.cpp`

**Interfaces:**
- Consumes: `Qt6Core` (`QRect`, `QPoint`, `QSize`, `QJsonObject`).
- Produces:
  - `enum class CutOrientation { Horizontal, Vertical };`
  - `enum class CutMode { Cull, StopAtPath };`
  - `struct CutSegment { int id; CutOrientation orientation; int coord; int start; int end; };` (integer source-pixel coordinates: for Horizontal `coord = y`, `[start, end] = [x1, x2]`; for Vertical `coord = x`, `[start, end] = [y1, y2]`).
  - `class SliceGraph`:
    - `explicit SliceGraph(QSize imageSize);`
    - `CutSegment previewCut(CutOrientation orientation, QPoint cursorPt, CutMode mode) const;`
    - `bool addCut(CutOrientation orientation, QPoint cursorPt, CutMode mode);` (returns false if out of interior bounds `<=0` or `>=W/H`, or exact duplicate)
    - `bool addRawSegment(CutOrientation orientation, int coord, int start, int end);` (used by AI Auto-Slicer & deserialization)
    - `QVector<CutSegment> atomicSegments() const;` (all segments split at every perpendicular intersection)
    - `std::optional<CutSegment> hitTestSegment(QPointF pt, qreal tolerancePx) const;`
    - `bool removeAtomicSegment(int atomicSegId);`
    - `bool removeFullLine(int atomicSegId);` (removes all contiguous collinear segments on the same line)
    - `bool moveLine(int atomicSegId, int newCoord);` (moves continuous line clamped to `[1..W-1]`/`[1..H-1]`, updating attached T-junction endpoints cleanly)
    - `QVector<CutSegment> danglingSegments() const;` (segments with an endpoint not touching boundary or a perpendicular segment)
    - `QVector<QRect> extractFaces() const;` (rectilinear planar face extraction returning minimal closed rectangles)
    - `QJsonObject toJson() const; static SliceGraph fromJson(const QJsonObject&);`

- [ ] **Step 1: Write failing `editor/tests/test_slice_graph.cpp`**

Assert:
- `testCullGridExtraction()`: on `400×300`, Cull H at `y=100`, Cull V at `x=150` → 4 faces (`150×100`, `250×100`, `150×200`, `250×200`), zero pairwise overlap, sum of face areas `== 400*300`.
- `testStopAtPathTJunction()`: on `400×300`, Cull H at `y=100`, then StopAtPath V at `(200, 200)` → vertical segment spans `y=[100..300]` only; extracts 3 faces (`400×100` header + `200×200` left + `200×200` right).
- `testAtomicSegmentRemovalMergesAdjacentFaces()`: on a `2×2` Cull grid (`x=200, y=150`), remove only the top vertical segment `y=[0..150]` at `x=200` → extracts 3 faces (merged `400×150` top + two `200×150` bottom faces).
- `testFullLineRemoval()`: Shift-delete on `y=150` removes both left and right segments of `y=150` cleanly.
- `testDanglingStubAndDuplicateCuts()` *(Review Focus #2)*: create a 2×3 grid, delete a middle horizontal segment leaving an interior dangling stub, also add a duplicate cut at an existing coordinate and out-of-bounds cut at `x=0` → `danglingSegments()` reports the stub, `extractFaces()` ignores the stub, never produces zero-area rects, has zero overlaps, and total face area `== 400*300`.
- `testJsonRoundTrip()`: serializes & reloads complex T-junction graph with identical faces.

- [ ] **Step 2: Run test to verify failure**

Run: `cmake --build editor/build --target test_slice_graph && ctest --test-dir editor/build -R test_slice_graph --output-on-failure`
Expected: FAIL.

- [ ] **Step 3: Implement `SliceGraph`**

Algorithm for rectilinear face extraction (clean, exact, fast):
1. Normalize collinear overlapping segments per orientation/coord into maximal intervals.
2. Iteratively prune any interval endpoints that do not touch an outer image boundary (`0`, `W`, `H`) or a perpendicular interval (this identifies `danglingSegments()` non-destructively and produces the clean closed graph).
3. Collect sorted unique X coordinates (`0`, all vertical cut X's, `W`) and Y coordinates (`0`, all horizontal cut Y's, `H`) forming an elementary grid of cells `cell(i, j)`.
4. Build wall adjacency between adjacent cells (vertical wall exists between `(i, j)` and `(i+1, j)` iff a pruned vertical segment covers `[ys[j], ys[j+1]]` at `xs[i+1]`; symmetric for horizontal).
5. BFS/flood-fill connected cell components (every valid rectilinear face bounded by axis-aligned walls is a union of cells; because internal non-closing stubs were pruned, every component is a crisp rectangle `QRect(minX, minY, maxX-minX, maxY-minY)`—and if an L-shaped region arises from removing an inner corner segment, verify or decompose cleanly along remaining rays so every chunk is always a crisp non-overlapping rectangle covering 100% of `[0..W]×[0..H]`!).
   - *Note on L-shaped face after interior segment removal:* When removing an interior segment leaves an L-shaped component (not a single rectangle), decompose into minimal rectangles (horizontal-first greedy maximal rectangle sweep) so every chunk remains strictly rectangular while covering 100% of the pixel area with zero gaps/overlaps!

- [ ] **Step 4: Run test to verify pass**

Run: `cmake --build editor/build --target test_slice_graph && ctest --test-dir editor/build -R test_slice_graph --output-on-failure`
Expected: PASS.

- [ ] **Step 5: Commit**

```bash
git add editor/CMakeLists.txt editor/src/core/SliceGraph.* editor/tests/test_slice_graph.cpp
git commit -m "feat: implement orthogonal SliceGraph with Cull, Stop-at-Path, segment erasure, and face extraction"
```

---

### Task 4: ChunkModel, Per-Chunk AI Variants, Hole Detection & Magnetic LayoutPhysics

**Files:**
- Create: `editor/src/core/ChunkModel.h`, `editor/src/core/ChunkModel.cpp`
- Create: `editor/src/core/LayoutPhysics.h`, `editor/src/core/LayoutPhysics.cpp`
- Modify: `editor/CMakeLists.txt`
- Test: `editor/tests/test_chunk_physics.cpp`

**Interfaces:**
- Consumes: `SliceGraph` (`CutOrientation`), `Qt6Gui` (`QImage`).
- Produces:
  - `enum class Direction { Left, Right, Up, Down };`
  - `struct ChunkVariant { QString id; QImage image; QString prompt; QString provider; QRect subRegion; QString assetHash; };`
  - `struct Chunk { int id; QRect originalRect; QPoint pos; QSize size; qreal opacity = 1.0; bool pinned = false; bool ghosted = false; bool staged = false; int groupId = 0; bool isAiCreated = false; QVector<ChunkVariant> variants; int activeVariant = 0; QRect rect() const; const QImage& activeImage() const; };`
  - `class ChunkModel`:
    - `void applyFromFaces(const QImage& source, const QVector<QRect>& faces);`
    - `Chunk* find(int id); const Chunk* find(int id) const; const QVector<Chunk>& chunks() const; QVector<int> activeChunkIds() const; QVector<int> stagedChunkIds() const;`
    - `QVector<int> expandSelectionWithGroups(const QVector<int>& ids) const;`
    - `std::optional<QPair<int,int>> reSplitChunk(int chunkId, CutOrientation ori, int localCoord);`
    - `struct WeldResult { bool ok; int mergedId = -1; QString reason; }; WeldResult weldChunks(const QVector<int>& ids);`
    - `QVector<int> duplicateChunks(const QVector<int>& ids);`
    - `int addStandaloneAiChunk(QRect rect, const ChunkVariant& variant);`
    - `bool appendChunkVariant(int chunkId, const ChunkVariant& variant);`
    - `bool cycleChunkVariant(int chunkId, int delta);`
    - `QVector<QRect> detectEmptyHoles(QSize sourceFrame) const;`
    - `bool hasNonGhostOverlap() const;` (invariant assertion helper)
  - `enum class MoveOutcome { Moved, SnappedToBorder, BlockedByPin, BlockedByCollision, NoTarget };`
  - `struct MoveResult { MoveOutcome outcome; QMap<int, QPoint> newPositions; QVector<int> blockerIds; QString statusHint; };`
  - `class LayoutPhysics`:
    - `static MoveResult slideOrLeap(const ChunkModel& model, const QVector<int>& selectionIds, Direction dir, QSize sourceFrame, int openStridePx = 64);`
    - `static MoveResult swapAdjacent(const ChunkModel& model, int chunkId, Direction dir);`
    - `static MoveResult fineNudge(const ChunkModel& model, const QVector<int>& selectionIds, Direction dir, int stepPx);`
    - `static QPoint snapDragPosition(const ChunkModel& model, const QVector<int>& selectionIds, QPoint proposedTopLeft, QSize sourceFrame, int snapThresholdPx, QVector<QLine>* outGuides = nullptr);`
    - `static MoveResult unghost(const ChunkModel& model, const QVector<int>& selectionIds, QSize sourceFrame, int snapThresholdPx);`
    - `static MoveResult cycleEdgeAlign(const ChunkModel& model, int chunkId);`
    - `static MoveResult applyRippleBand(const ChunkModel& model, CutOrientation ori, int lineCoord, int deltaPx);`
    - `static MoveResult resetToOriginal(const ChunkModel& model, int chunkId, bool* outNeedsGhost = nullptr);`

- [ ] **Step 1: Write failing `editor/tests/test_chunk_physics.cpp`**

Assert:
- `testSlideIntoOpenSpaceSnapsFlush()`: chunk at `(0,0,100×100)`, neighbor at `(240,0,100×100)` → `slideOrLeap(Right)` places chunk flush at `x=140` (`rect.right()+1 == 240`), zero gap, zero overlap.
- `testLeapOverBlockingChunkLeavesNeighborsUntouched()`: flush chunks A `(0,0,100×100)`, B `(100,0,120×100)` → `slideOrLeap(A, Right)` leaps A to `x=220`, B remains at `x=100`, `detectEmptyHoles()` detects `(0,0,100×100)`.
- `testMismatchedSizesAndPinnedWalls()` *(Review Focus #3)*: 400×80 header above 150×200 pinned sidebar + 250×200 unpinned panel; verify leaping wide/narrow pieces across pinned walls never moves any pinned chunk and `model.hasNonGhostOverlap() == false` across all 4 directions, and `swapAdjacent` toward pinned sidebar returns `BlockedByPin`.
- `testShiftSwapAndCollisionRejection()`: adjacent equal-height unpinned cards swap cleanly flush; swapping a taller chunk into a tight slot blocked by a third chunk returns `BlockedByCollision` without overlapping.
- `testGhostOverlapAndUnghostSnap()`: ghosted chunk overlaps neighbor cleanly; `unghost()` finds nearest flush non-overlapping position with `hasNonGhostOverlap() == false`.
- `testRigidGroupLeap()`: grouped chunks `(A, B)` move together preserving `B.pos - A.pos` identically.
- `testEdgeAlignCycle()`: `60×60` chunk flush on right edge of `200×240` panel cycles `y = 0 → 90 → 180 → 0`.
- `testRippleBandOpenAndCollapseWithPin()`: horizontal Ripple Band at `y=100` pushes unpinned chunks below by `+80px` while pinned chunk stays fixed; negative delta collapses empty band without causing overlaps.
- `testReSplitAndWeld()`: `reSplitChunk` splits `200×100` into two flush `100×100` chunks with exact cropped pixels; `weldChunks` merges flush rectangle back cleanly and rejects L-shaped non-rectangular selection with helpful message.
- `testVariantsPreserveV0AndCycle()`: appending `v1`, `v2` onto chunk keeps `v0` original pixels and `cycleChunkVariant` wraps `0→1→2→0`.

- [ ] **Step 2: Run test to verify failure**

Run: `cmake --build editor/build --target test_chunk_physics && ctest --test-dir editor/build -R test_chunk_physics --output-on-failure`
Expected: FAIL.

- [ ] **Step 3: Implement `ChunkModel` and `LayoutPhysics`**

Key algorithms:
- **Slide & Leap (`slideOrLeap`):** Compute moving unit's relative rects `{r_i}`. If any chunk in selection is `pinned`, return `BlockedByPin`. If all selected chunks are `ghosted`, step to next magnetic edge stop along `dir` (allowing overlap). Otherwise collect candidate displacements `Δ > 0` along `dir` from: (a) facing edges of static non-ghosted chunks and original frame borders (`staticEdge - movingLeadingEdge`), (b) leap-past edges (`staticTrailingEdge - movingTrailingEdge` so moving unit lands flush on the far side of any blocker), and (c) collinear alignment stops of nearby chunks. Sort unique `Δ > 0` ascending; pick the **smallest `Δ > 0`** where EVERY moved rect `{r_i + Δ·dir}` has zero intersection with every static non-ghosted chunk! (If already clear past all obstacles, snap to `sourceFrame` border if ahead, else step by `openStridePx`.) This guarantees by construction: flush magnetic contact, zero micro-gaps, clean leaping over arbitrary mismatched clusters & pinned chunks, and **100% Non-Overlap invariant**!
- **Hole Detection (`detectEmptyHoles`):** Build coordinate compression grid over `boundingBox(activeChunks ∪ sourceFrame)`, mark cells covered by active non-ghosted chunks, merge maximal contiguous empty rectangles (ignoring outer margins open to infinity if desired, or returning all enclosed interior rectangular holes inside `sourceFrame ∪ activeBounds`).

- [ ] **Step 4: Run test to verify pass**

Run: `cmake --build editor/build --target test_chunk_physics && ctest --test-dir editor/build -R test_chunk_physics --output-on-failure`
Expected: PASS.

- [ ] **Step 5: Commit**

```bash
git add editor/CMakeLists.txt editor/src/core/ChunkModel.* editor/src/core/LayoutPhysics.* editor/tests/test_chunk_physics.cpp
git commit -m "feat: implement ChunkModel, AI variants, hole detection, and magnetic LayoutPhysics"
```

---

### Task 5: MarkupModel, Unified Undo/Redo Stack & Exporter

**Files:**
- Create: `editor/src/core/MarkupModel.h`, `editor/src/core/MarkupModel.cpp`
- Create: `editor/src/core/UndoCommands.h`, `editor/src/core/UndoCommands.cpp`
- Create: `editor/src/core/Exporter.h`, `editor/src/core/Exporter.cpp`
- Modify: `editor/CMakeLists.txt`
- Test: `editor/tests/test_markup_undo_export.cpp`

**Interfaces:**
- Consumes: `ChunkModel`, `SliceGraph`, `OmarchyTheme` (`ThemePalette`), `AppConfig` (`ExportBackdropMode`, `ExportBoundsMode`).
- Produces:
  - `enum class MarkupKind { Pencil, Arrow, Rect, Ellipse, Line, Text, CalloutBadge };`
  - `struct MarkupItem { int id; MarkupKind kind; QVector<QPointF> points; QRectF rect; QColor color; qreal strokeWidth = 3.0; bool filled = false; QString text; bool textPillBackdrop = true; int badgeNumber = 0; qreal fontSize = 15.0; };`
  - `class MarkupModel`: `int addItem(MarkupItem)`, `bool removeItem(int id)`, `bool updateItem(const MarkupItem&)`, `std::optional<int> hitTest(QPointF pt, qreal tol = 8.0) const`, `void translateItem(int id, QPointF delta)`, `int nextBadgeNumber() const`, `QRectF boundingRect() const`, `void paint(QPainter& p) const`, `QJsonArray toJson() const`, `static MarkupModel fromJson(const QJsonArray&)`.
  - `struct DocumentState`: unified snapshot holding `{ bool slicedPhase; SliceGraph sliceGraph; ChunkModel chunks; MarkupModel markup; QString activeRevisionId; }`.
  - `class StateSnapshotCommand : public QUndoCommand` + dedicated lightweight `QUndoCommand` wrappers (`ApplySlicesCommand`, `MoveChunksCommand`, `EditSliceGraphCommand`, `MutateChunksCommand`, `MutateMarkupCommand`, `SwitchRevisionCommand`) operating on `DocumentState&` with change callback notification.
  - `struct ExportOptions { ExportBackdropMode backdrop; ExportBoundsMode bounds; bool strictOriginalCrop; int marginPx; bool includeMarkup; bool includeGhosts; bool includeDiffOutlines; qreal diffOutlineOpacity; };`
  - `class Exporter`:
    - `static QColor samplePageBackdrop(const QImage& source, const QColor& fallback);`
    - `static QRect computeExportBounds(const ChunkModel& chunks, const MarkupModel& markup, QSize sourceSize, const ExportOptions& opts);`
    - `static QImage renderAssembled(const ChunkModel& chunks, const MarkupModel& markup, const QImage& source, const ThemePalette& theme, const ExportOptions& opts);`
    - `static bool exportAssembledPng(const QString& filePath, ...);`
    - `static bool exportIndividualSlices(const QString& folderDir, const ChunkModel& chunks, bool writeManifest = true);`
    - `static QString generateLayoutSummary(const ChunkModel& chunks, const MarkupModel& markup);`

- [ ] **Step 1: Write failing `editor/tests/test_markup_undo_export.cpp`**

Assert:
- `testUndoRedoAcrossApplySlices()`: starts in Phase 1 (`slicedPhase == false`), applies cuts → Phase 2 with 4 chunks, moves a chunk, calls `undo()` twice → returns cleanly to Phase 1 with original `SliceGraph` intact; `redo()` twice restores moved chunk.
- `testMarkupAutoNumberingAndBoundingRect()`: adds 2 CalloutBadges (`1`, `2`), an Arrow extending to `x = -40` in the left margin, and Text; asserts `nextBadgeNumber() == 3` and `boundingRect().left() <= -40`.
- `testExportBoundsIncludeMarginAnnotations()`: with `AutoTrim` + `marginPx = 16`, asserts `computeExportBounds` includes the `-40` margin arrow; with `OriginalFrame` + chunk moved past right edge, asserts expansion when `strictOriginalCrop == false` and exact `[0..W]×[0..H]` when `strictOriginalCrop == true`.
- `testExportBackdropModesPixelChecks()`: with an empty hole in the center, renders all 4 `ExportBackdropMode` values and verifies center pixel alpha `== 0` for `Transparent`, equals sampled page color for `SampledPage`, equals `theme.surface` for `ThemeSurface`, and shows non-uniform hatch lines for `SubtleHatched`.
- `testIndividualSlicesPreserveAlphaAndManifest()`: exports to temp folder, asserts `slice_01.png`..`slice_0N.png` exist with exact chunk dimensions and `manifest.json` records `originalRect`, `pos`, and `aiPrompt`.
- `testLayoutSummaryMentionsMovesDeletesAiAndBadges()`: verifies generated markdown/text mentions moved chunk delta, AI prompt string, and callout badge `#1`.

- [ ] **Step 2: Run test to verify failure**

Run: `cmake --build editor/build --target test_markup_undo_export && ctest --test-dir editor/build -R test_markup_undo_export --output-on-failure`
Expected: FAIL.

- [ ] **Step 3: Implement `MarkupModel`, `UndoCommands`, and `Exporter`**

Implement crisp antialiasing in `MarkupModel::paint` (quadratic-Bezier smoothing for Pencil, sharp arrowheads for Arrow, rounded high-contrast pill behind Text, accent circle with centered bold digit for CalloutBadge). Implement `Exporter::samplePageBackdrop` using median RGB of the 4 outer border strips of `source` (falling back to `theme.surface`).

- [ ] **Step 4: Run test to verify pass**

Run: `cmake --build editor/build --target test_markup_undo_export && ctest --test-dir editor/build -R test_markup_undo_export --output-on-failure`
Expected: PASS.

- [ ] **Step 5: Commit**

```bash
git add editor/CMakeLists.txt editor/src/core/{MarkupModel,UndoCommands,Exporter}.* editor/tests/test_markup_undo_export.cpp
git commit -m "feat: implement MarkupModel, unified UndoCommands, and PNG/slice Exporter"
```

---

### Task 6: SessionStore (Auto-Save `.decoupage` Bundles, Immutable Layout Revisions & Safe Working Draft)

**Files:**
- Create: `editor/src/core/SessionStore.h`, `editor/src/core/SessionStore.cpp`
- Modify: `editor/CMakeLists.txt`
- Test: `editor/tests/test_session_store.cpp`

**Interfaces:**
- Consumes: `DocumentState` (`SliceGraph`, `ChunkModel`, `MarkupModel`), `Exporter`.
- Produces:
  - `struct LayoutRevision { QString id; QString name; QDateTime createdAt; bool isAutoDraft = false; QJsonObject stateJson; };`
  - `struct RecentSessionEntry { QString sessionDir; QString title; QString thumbPath; QDateTime updatedAt; int chunkCount; int revisionCount; };`
  - `struct SessionData { QString sessionDir; QString title; QImage sourceImage; DocumentState workingDraft; bool workingDraftDirty = false; QString viewedRevisionId; /* empty = workingDraft */ QVector<LayoutRevision> revisions; bool isManagedScratch = true; };`
  - `class SessionStore`:
    - `static QString createManagedSessionDir(const QString& sessionsRoot);`
    - `static bool saveSession(SessionData& session, const QImage& previewThumb);` (content-addressed SHA-256 PNG deduplication in `assets/`, atomic `QSaveFile` write of `session.json`, refreshes `thumb.png`)
    - `static std::optional<SessionData> loadSession(const QString& sessionDir, QString* outError = nullptr);`
    - `static bool acquireLock(const QString& sessionDir, qint64* outHolderPid = nullptr);` (checks `/proc/<pid>` to auto-recover stale locks from crashed instances!)
    - `static void releaseLock(const QString& sessionDir);`
    - `static QString bookmarkRevision(SessionData& session, const QString& name, const DocumentState& state, bool isAutoDraft = false);`
    - `static DocumentState viewRevision(SessionData& session, const QString& revisionId);` (non-destructive toggle between immutable revision & working draft)
    - `static void beginEditFromCurrentView(SessionData& session, const DocumentState& currentState);` (if viewing an immutable revision, auto-bookmarks any prior dirty Working Draft as `Draft (HH:MM)` first, then forks `currentState` into the new active Working Draft!)
    - `static QVector<RecentSessionEntry> loadRecents(const QString& recentJsonPath);`
    - `static bool recordRecent(const QString& recentJsonPath, const RecentSessionEntry& entry, int maxEntries = 10);` (atomic temp+rename write)
    - `static int pruneManagedSessions(const QString& sessionsRoot, int maxManagedCount);`

- [ ] **Step 1: Write failing `editor/tests/test_session_store.cpp`**

Assert:
- `testFullSessionRoundTripAndAssetDeduplication()`: creates session with 4 chunks, 2 AI variants on chunk #1, Markup items, and 3 saved Revisions; saves to temp `.decoupage` dir; verifies each unique PNG is written only once in `assets/<sha256>.png`; reloads and verifies identical `SliceGraph`, `ChunkModel` (including `variants[]`, `pinned`, `ghosted`, `staged`, `opacity`, `groupId`), `MarkupModel`, and all 3 Revisions.
- `testRevisionSwitchNeverClobbersDirtyDraft()`: edits Working Draft (marks dirty), switches view to `Rev 1`, starts editing `Rev 1` via `beginEditFromCurrentView()` → asserts previous dirty draft was auto-bookmarked as `Draft (...)` inside `revisions[]`, `Rev 1` itself remained immutable, and new Working Draft contains the fork!
- `testStaleLockRecoveryAndCorruptRecents()` *(Review Focus #4)*: writes a `.lock` file with nonexistent PID `9999999` → `acquireLock()` recovers cleanly and returns true; writes garbage JSON to `recent.json` → `loadRecents()` returns empty vector without crashing and `recordRecent()` repairs it atomically.
- `testPruneKeepsNewestAndNeverTouchesPinned()`: creates 6 managed sessions, prunes to `maxManagedCount = 3` → 3 newest survive.

- [ ] **Step 2: Run test to verify failure**

Run: `cmake --build editor/build --target test_session_store && ctest --test-dir editor/build -R test_session_store --output-on-failure`
Expected: FAIL.

- [ ] **Step 3: Implement `SessionStore`**

Use `QCryptographicHash::Sha256` over encoded PNG bytes for zero-duplication asset files across revisions and variants; use `QSaveFile` for atomic writes of `session.json` and `recent.json`; verify lock-holder liveness via `QFileInfo::exists("/proc/" + pid)` on Linux.

- [ ] **Step 4: Run test to verify pass**

Run: `cmake --build editor/build --target test_session_store && ctest --test-dir editor/build -R test_session_store --output-on-failure`
Expected: PASS.

- [ ] **Step 5: Commit**

```bash
git add editor/CMakeLists.txt editor/src/core/SessionStore.* editor/tests/test_session_store.cpp
git commit -m "feat: implement SessionStore with deduplicated .decoupage bundles, immutable Revisions, and stale-lock recovery"
```

---

### Task 7: AI Provider Registry & Async Workers (Omarchy Agents, Nano Banana & Local Models)

**Files:**
- Create: `editor/src/ai/ProviderRegistry.h`, `editor/src/ai/ProviderRegistry.cpp`
- Create: `editor/src/ai/AutoSlicerWorker.h`, `editor/src/ai/AutoSlicerWorker.cpp`
- Create: `editor/src/ai/ChunkFillWorker.h`, `editor/src/ai/ChunkFillWorker.cpp`
- Modify: `editor/CMakeLists.txt`
- Test: `editor/tests/test_ai_providers.cpp`

**Interfaces:**
- Consumes: `AppConfig`, `SliceGraph`, `ChunkModel`, `Qt6Network`, `Qt6Svg`.
- Produces:
  - `enum class AiCapability { AutoSlice, RasterFill, SvgFill };`
  - `struct AiProviderInfo { QString id; QString displayName; QString kind; /* "agy"|"claude"|"codex"|"gemini"|"openai"|"openrouter"|"omarchy-model" */ QString statusLabel; bool available = false; bool supportsAutoSlice = false; bool supportsRasterFill = false; bool supportsSvgFill = false; QString endpointUrl; QString modelName; };`
  - `class ProviderRegistry : public QObject`:
    - `void refreshAsync(const AppConfig& cfg);` (runs `omarchy agent account list --json`, `omarchy models status --json`, `QStandardPaths::findExecutable` for `agy`/`claude`/`codex`, and checks API keys)
    - `static QVector<AiProviderInfo> parseOmarchyAccountsJson(const QByteArray& json, const QMap<QString, QString>& foundClis);`
    - `static QVector<AiProviderInfo> parseOmarchyModelsJson(const QByteArray& json);`
    - `QVector<AiProviderInfo> providers() const;`
    - `std::optional<AiProviderInfo> resolveAutoSlicer(const AppConfig& cfg) const;`
    - `std::optional<AiProviderInfo> resolveChunkFill(const AppConfig& cfg, const QString& overrideId = {}) const;`
    - signal `void providersUpdated(const QVector<AiProviderInfo>&);`
  - `struct AutoSliceProposal { QVector<CutSegment> segments; QString summary; };`
  - `class AutoSlicerWorker : public QObject`:
    - `void start(const QImage& sourceImage, const AiProviderInfo& provider, const AppConfig& cfg);`
    - `void cancel();`
    - `static QImage downscaleForVision(const QImage& src, int maxEdge, double* outScaleX, double* outScaleY);`
    - `static std::optional<AutoSliceProposal> parseCutProposalJson(const QString& rawText, QSize fullSize, double scaleX, double scaleY);`
    - signals `void finished(const AutoSliceProposal&); void failed(const QString& error);`
  - `struct ChunkFillRequest { int targetChunkId = -1; /* -1 = new standalone chunk */ QRect canvasRect; QRect localSubRect; /* non-empty when drawn over an existing chunk */ QString userPrompt; /* empty = Auto-Fill Context */ QImage contextImage; QImage binaryMask; QStringList sampledHexPalette; };`
  - `struct ChunkFillResult { int targetChunkId; QRect canvasRect; QRect localSubRect; QImage generatedImage; /* exact target W×H, composited onto existing chunk if sub-region */ QString promptUsed; QString providerName; bool usedSvgMode = false; };`
  - `class ChunkFillWorker : public QObject`:
    - `void start(const ChunkFillRequest& req, const AiProviderInfo& provider, const AppConfig& cfg);`
    - `void cancel();`
    - `static std::optional<QString> extractSvgMarkup(const QString& rawText);`
    - `static QImage renderSvgToSize(const QString& svgMarkup, QSize exactSize);`
    - `static QImage compositeSubRegion(const QImage& baseChunk, const QRect& localSubRect, const QImage& fillPatch);`
    - signals `void finished(const ChunkFillResult&); void failed(const QString& error);`

- [ ] **Step 1: Write failing `editor/tests/test_ai_providers.cpp`**

Assert:
- `testParseOmarchyAccountsAndModels()` *(Review Focus #4)*: feeds real `omarchy agent account list --json` output (signed-in Claude & Codex, signed-out Grok) + empty/malformed JSON; verifies Claude & Codex are marked available (`supportsAutoSlice = true, supportsSvgFill = true, supportsRasterFill = false`), signed-out Grok unavailable, and malformed JSON produces empty list safely.
- `testAutoSliceTallImageCoordinateMapping()` *(Review Focus #1)*: downscales a synthetic `1440×12000` image (`maxEdge = 2048`), parses model JSON wrapped in markdown fences with horizontal/vertical cuts, asserts all mapped coordinates fall strictly inside `[1..1439]` / `[1..11999]` with zero overflow or out-of-range segments.
- `testSvgExtractionAndExactSizeRendering()` *(Review Focus #5)*: extracts `<svg>...</svg>` from noisy prose output, renders to exact `120×44` `QImage`, asserts exact size and non-empty pixels; malformed non-SVG text returns `std::nullopt` cleanly.
- `testSubRegionVariantCompositingPreservesOutsidePixels()` *(Review Focus #5)*: composites a `40×40` cog patch at `(100, 10)` inside a `300×60` header chunk, verifies pixels inside `(100,10,40,40)` match patch (scaled safely if patch size differed!) while every pixel outside `(100,10,40,40)` stays byte-identical to original `v0`.

- [ ] **Step 2: Run test to verify failure**

Run: `cmake --build editor/build --target test_ai_providers && ctest --test-dir editor/build -R test_ai_providers --output-on-failure`
Expected: FAIL.

- [ ] **Step 3: Implement `ProviderRegistry`, `AutoSlicerWorker`, and `ChunkFillWorker`**

Implementation specifics:
- **Subprocess isolation:**
  - `claude`: invokes `claude -p --tools "" --output-format text` (strictly read-only; passes prompt referencing temp read-only PNG copy).
  - `codex`: invokes `codex exec --sandbox read-only -i <context.png>` (strictly read-only).
  - `agy` Auto-Slicer / SVG mode: `agy -p --output-format text --sandbox` (read-only).
  - `agy` Raster Fill mode: creates `QTemporaryDir("/tmp/omarchy-decoupage-job-XXXXXX")`, writes `context.png` and `mask.png`, runs `agy -p --mode auto` with working directory set strictly to that temp dir instructing it to invoke its Nano Banana image generator and save the resulting PNG to `./output.png`, reads `./output.png`, scales/crops to exact target `QSize`, and removes the temp directory unconditionally in both completion and `cancel()` paths!
- **Direct HTTP (`QNetworkAccessManager`):**
  - Gemini Vision (`gemini-4-hydrogen`) & Gemini Nano Banana (`gemini-nano-banana-3` / `2.1`) via `generativelanguage.googleapis.com/v1beta/models/<model>:generateContent` with `inlineData` base64 PNGs and `responseModalities: ["IMAGE"]` for Nano Banana.
  - OpenAI / OpenRouter / local `omarchy models` OpenAI-compatible endpoints (`/v1/chat/completions`, `/v1/images/edits`).

- [ ] **Step 4: Run test to verify pass**

Run: `cmake --build editor/build --target test_ai_providers && ctest --test-dir editor/build -R test_ai_providers --output-on-failure`
Expected: PASS.

- [ ] **Step 5: Commit**

```bash
git add editor/CMakeLists.txt editor/src/ai/ editor/tests/test_ai_providers.cpp
git commit -m "feat: add Omarchy AI ProviderRegistry, AutoSlicerWorker, and Nano Banana/SVG ChunkFillWorker"
```

---

### Task 8: Tactile SpringAnimator & 60fps Interactive CanvasView

**Files:**
- Create: `editor/src/ui/SpringAnimator.h`, `editor/src/ui/SpringAnimator.cpp`
- Create: `editor/src/ui/CanvasView.h`, `editor/src/ui/CanvasView.cpp`
- Modify: `editor/CMakeLists.txt`
- Test: `editor/tests/test_spring_and_canvas.cpp`

**Interfaces:**
- Consumes: `DocumentState`, `SliceGraph`, `ChunkModel`, `LayoutPhysics`, `MarkupModel`, `UndoCommands`, `OmarchyTheme`, `AppConfig`, `KeybindManager`, `IconLoader`.
- Produces:
  - `struct ChunkVisualTransform { QPointF offset; qreal scaleX = 1.0; qreal scaleY = 1.0; qreal rotationDeg = 0.0; qreal opacityBoost = 0.0; };`
  - `class SpringAnimator : public QObject`:
    - `void setIntensity(int percent);` (`0..100`, `0` = instant settle)
    - `void triggerMove(int chunkId, QPointF fromPos, QPointF toPos);` (spring overshoot + subtle inertial velocity tilt + micro-squash on snap)
    - `void triggerBlockedRecoil(int chunkId, Direction dir);` (damped head-shake recoil)
    - `void triggerPopIn(int chunkId);` (elastic scale `0.94 -> 1.01 -> 1.0`)
    - `void triggerVariantSwap(int chunkId);`
    - `void step(qreal dtSeconds);` (also callable deterministically in tests!)
    - `bool isActive() const;`
    - `ChunkVisualTransform transformFor(int chunkId) const;`
    - signal `void frameUpdated();`
  - `enum class ActiveLayer { Chunks, Markup };`
  - `enum class EditorTool { SelectMove, SliceH, SliceV, SliceEraser, RippleH, RippleV, AiSlot, MarkupSelect, MarkupPencil, MarkupArrow, MarkupRect, MarkupEllipse, MarkupLine, MarkupText, MarkupBadge, MarkupEraser };`
  - `class CanvasView : public QWidget`:
    - `void bindState(DocumentState* state, QUndoStack* undoStack, const QImage* sourceImage, OmarchyTheme* theme, AppConfig* config, KeybindManager* keybinds);`
    - `ActiveLayer activeLayer() const; void setActiveLayer(ActiveLayer);`
    - `EditorTool activeTool() const; void setActiveTool(EditorTool);` (automatically switches `activeLayer()` to match the tool's section!)
    - `CutMode cutMode() const; void setCutMode(CutMode);`
    - `QVector<int> selectedChunkIds() const; void selectChunks(const QVector<int>& ids);`
    - `void setShowDiffOutlines(bool); void setAiBusyRect(std::optional<QRect> rect);`
    - `void zoomIn(); void zoomOut(); void zoomFit(); void zoom100(); qreal zoomFactor() const;`
    - `void setMarkupColor(QColor); void setMarkupStrokeWidth(qreal); void setMarkupFilled(bool);`
    - `static QRect clampAiSlotRect(const ChunkModel& chunks, QPoint dragStartImg, QPoint dragEndImg, int* outTargetChunkId);` *(pure helper for Review Focus #5!)*
    - signals: `layerChanged(ActiveLayer)`, `toolChanged(EditorTool)`, `selectionChanged(const QVector<int>&)`, `cutModeChanged(CutMode)`, `documentMutated()`, `aiPromptRequested(int targetChunkId, QRect canvasRect, QRect localSubRect)`, `statusHint(const QString&)`.

- [ ] **Step 1: Write failing `editor/tests/test_spring_and_canvas.cpp`**

Assert:
- `testSpringAnimatorSettlesAndRespectsZeroIntensity()`: triggers `triggerMove(1, {0,0}, {120,0})` at `intensity=70`, steps 120 frames at `1/60s` → non-zero overshoot/tilt early, settles to `offset ≈ (0,0)` & `isActive() == false` within 1.5s; at `intensity=0`, `isActive() == false` immediately.
- `testToolSelectionAutoSwitchesLayer()`: calling `setActiveTool(EditorTool::MarkupPencil)` forces `activeLayer() == ActiveLayer::Markup`; calling `setActiveTool(EditorTool::SliceH)` forces `activeLayer() == ActiveLayer::Chunks`.
- `testMarkupLayerIsolationNeverMovesChunks()`: selects a chunk, switches to `MarkupPencil`, simulates mouse press/drag/release over that chunk → asserts markup item added and every chunk's `pos` is byte-identical.
- `testAiSlotClampAcrossChunkBoundary()` *(Review Focus #5)*: drag starting inside chunk `(0,0,300×60)` and ending outside at `(350,120)` clamps cleanly to `(x,y) ⊆ (0,0,300×60)` with `*outTargetChunkId == chunk.id`; drag starting in empty space clamps outside non-ghosted chunks with `*outTargetChunkId == -1`.
- `testTallCanvasZoomAndScrollBounds()` *(Review Focus #1)*: binds a `1440×12000` image, calls `zoomFit()` and `zoom100()`, verifies positive finite `zoomFactor()` and clean coordinate transforms.

- [ ] **Step 2: Run test to verify failure**

Run: `cmake --build editor/build --target test_spring_and_canvas && ctest --test-dir editor/build -R test_spring_and_canvas --output-on-failure`
Expected: FAIL.

- [ ] **Step 3: Implement `SpringAnimator` and `CanvasView`**

Implement 60fps `QTimer` (16ms interval, starts on impulse, stops automatically when all springs settle), crisp custom `paintEvent` layering:
1. Subtle workspace dot grid + original screenshot frame border.
2. Phase 1: source image + live SliceGraph cuts (glowing accent lines, dangling stubs dashed amber, hover-highlighted atomic segment for `X` eraser, live Cull/Stop-at-Path laser preview).
3. Phase 2: optional Original-Position dashed diff outlines → empty hole clickable highlights (when `AiSlot` active) → static chunks in z-order (with `SpringAnimator` transform, soft elevation shadow, per-chunk opacity, pin/group badges) → ghosted chunks on top (translucent dashed glow + ghost badge) → magnetic snap guide lines during drag → animated shimmer overlay if `aiBusyRect` is active → floating `◀ 2/3 ▶` variant pill over selected multi-variant chunk.
4. Markup Layer strictly on top (`MarkupModel::paint` + active drag preview + inline `QLineEdit` for Text tool).
5. Subtle active-layer viewport accent frame so Chunks vs. Markup is unmistakable at a glance.

- [ ] **Step 4: Run test to verify pass**

Run: `cmake --build editor/build --target test_spring_and_canvas && ctest --test-dir editor/build -R test_spring_and_canvas --output-on-failure`
Expected: PASS.

- [ ] **Step 5: Commit**

```bash
git add editor/CMakeLists.txt editor/src/ui/{SpringAnimator,CanvasView}.* editor/tests/test_spring_and_canvas.cpp
git commit -m "feat: implement tactile SpringAnimator and 60fps two-layer CanvasView"
```

---

### Task 9: MainWindow, Split Toolbars, Staging Tray, Revisions Strip, AiPromptPopup & CLI Entry

**Files:**
- Create: `editor/src/ui/AiPromptPopup.h`, `editor/src/ui/AiPromptPopup.cpp`
- Create: `editor/src/ui/MainWindow.h`, `editor/src/ui/MainWindow.cpp`
- Modify: `editor/src/main.cpp` (full CLI flag parsing & startup wiring)
- Modify: `editor/CMakeLists.txt`
- Test: `editor/tests/test_mainwindow_smoke.cpp`

**Interfaces:**
- Consumes: `CanvasView`, `SessionStore`, `Exporter`, `ProviderRegistry`, `AutoSlicerWorker`, `ChunkFillWorker`, `OmarchyTheme`, `IconLoader`, `AppConfig`, `KeybindManager`.
- Produces:
  - `class AiPromptPopup : public QFrame`: floating theme-styled prompt bar anchored to canvas target with prompt input, **Auto-Fill Context** button, provider selector combo (showing Raster vs. SVG tag), Run/Cancel signals (`submitted(QString prompt, QString providerId)`, `cancelled()`).
  - `class MainWindow : public QMainWindow`:
    - `bool openImageFile(const QString& pngPath);`
    - `bool openSessionDir(const QString& decoupageDir);`
    - `bool openFromClipboard();`
    - `void openSettingsDialog();` (connected in Task 10; stub slot ready now)
    - Exposes accessors for tests: `CanvasView* canvas() const`, `const SessionData& session() const`, `QUndoStack* undoStack() const`.
  - CLI in `main.cpp`: `omarchy-decoupage [<image.png> | <session.decoupage> | --open-dialog | --clipboard | --settings]`.

- [ ] **Step 1: Write failing `editor/tests/test_mainwindow_smoke.cpp`**

Assert (under `QT_QPA_PLATFORM=offscreen`):
- `testOpenImageSliceApplyStageAndRevisionFlow()`: creates temp PNG, calls `win.openImageFile(path)`, triggers `SliceH` + `SliceV` + `ApplyCuts` → 4 chunks created; stages chunk #1 to Staging Tray → 3 active + 1 staged; restores from tray → 4 active; saves `Rev 1`, moves chunk #2, saves `Rev 2`, toggles `PrevRevision` → chunk #2 returns to `Rev 1` spot cleanly, `undo()` toggles back to `Rev 2`.
- `testSplitToolbarAutoLayerSwitch()`: clicks Markup Pencil button → `canvas()->activeLayer() == ActiveLayer::Markup`; clicks Move/Select button → `canvas()->activeLayer() == ActiveLayer::Chunks`.
- `testAutoSaveAndExportToTempFolder()`: triggers quick export to temp default folder → PNG written and valid; closes window cleanly → `.decoupage` session saved on disk.

- [ ] **Step 2: Run test to verify failure**

Run: `cmake --build editor/build --target test_mainwindow_smoke && ctest --test-dir editor/build -R test_mainwindow_smoke --output-on-failure`
Expected: FAIL.

- [ ] **Step 3: Implement `AiPromptPopup`, `MainWindow`, and `main.cpp`**

Layout & UX details:
- **Top Header Bar:** Prominent segmented **Active Layer Pill** (`[ Chunks ] | [ Markup ]` with icon + accent highlight), session title + Recent Sessions dropdown + Save/Open Session, Undo/Redo, **Copy Image (`Ctrl+C`)**, **Copy Notes**, **Export** split button (Quick Save to Default Folder / Pick Folder / Export Individual Slices), and **Settings Cog** icon button.
- **Left/Top Grouped Toolbars:** Two clearly titled, visually distinct pill panels—**Slice & Chunks** (Select/Move, H-Slice, V-Slice, Cull/Stop toggle, Segment Eraser, AI Auto-Slice, Apply Cuts, Ghost, Pin, Stage, Duplicate, Delete, Edge-Align, Weld, Ripple H/V, Reset, Diff Outlines, AI Fill/Slot) and **Markup** (Markup Select, Pencil, Arrow, Rect, Ellipse, Line, Text, Callout Badge, Markup Eraser, Color Swatches + Stroke slider + Fill toggle).
- **Right Collapsible Dock:** **Staging Tray** (visual thumbnail cards of parked chunks, click to restore) + compact **Selected Chunk Inspector** (Opacity slider `10–100%`, Variant `◀ 1/2 ▶` controls, Pin/Ghost/Group toggles).
- **Bottom Revisions Strip:** `Working Draft` pill + saved Revision pills (`Rev 1`, `Rev 2`… with rename/delete/update context menu) + `+ Save Revision` button + live status/keybind hint bar + zoom readout.
- **Clipboard Copy:** Uses `wl-copy --type image/png` when on Wayland (with `QGuiApplication::clipboard()->setImage()` fallback) so copied images persist even after closing the editor window!
- **Auto-Save:** 1.5s debounced `QTimer` after any `documentMutated()` + synchronous flush in `closeEvent`.

- [ ] **Step 4: Run test to verify pass**

Run: `cmake --build editor/build --target test_mainwindow_smoke omarchy-decoupage && ctest --test-dir editor/build -R test_mainwindow_smoke --output-on-failure`
Expected: PASS.

- [ ] **Step 5: Commit**

```bash
git add editor/CMakeLists.txt editor/src/main.cpp editor/src/ui/{AiPromptPopup,MainWindow}.* editor/tests/test_mainwindow_smoke.cpp
git commit -m "feat: implement MainWindow, split layer toolbars, Staging Tray, Revisions strip, and AiPromptPopup"
```

---

### Task 10: Settings Cog GUI & Interactive Keybinding Recorder Dialog

**Files:**
- Create: `editor/src/ui/SettingsDialog.h`, `editor/src/ui/SettingsDialog.cpp`
- Modify: `editor/src/ui/MainWindow.cpp` (wire Settings Cog button & `Ctrl+,` to live-apply theme/opacity/motion/keybind changes)
- Modify: `editor/CMakeLists.txt`
- Test: `editor/tests/test_settings_dialog.cpp`

**Interfaces:**
- Consumes: `AppConfig`, `KeybindManager`, `OmarchyTheme`, `ProviderRegistry`, `SpringAnimator`, `IconLoader`.
- Produces:
  - `class KeyRecorderButton : public QPushButton`: click to capture next key press (`Esc` cancels recording), emits `sequenceCaptured(const QKeySequence&)`.
  - `class SettingsDialog : public QDialog`:
    - `SettingsDialog(AppConfig& config, KeybindManager& keybinds, OmarchyTheme& theme, ProviderRegistry& providers, QWidget* parent = nullptr);`
    - 4 clean themed tabs: **General & Export**, **Appearance & Motion** (including interactive **"Test Wiggle"** animated preview box!), **AI Agents & Models** (live discovered Omarchy agents + status badges + Refresh + Auto-Slicer & Chunk Fill dropdowns + masked API keys + model overrides + Test Provider), and **Keybindings** (searchable grouped action table + `KeyRecorderButton` + live **Omarchy Conflict Guard** banner + Reset to Defaults + copyable Hyprland binding snippet).
    - signal `void configApplied();`

- [ ] **Step 1: Write failing `editor/tests/test_settings_dialog.cpp`**

Assert:
- `testAppearanceAndExportRoundTrip()`: sets `motionIntensity` slider to `35`, `chromeOpacity` to `80%`, `backdropMode` to `Transparent`, accepts dialog → verifies `AppConfig` reflects exact values.
- `testKeybindingRecorderWarnsOnOmarchyConflict()`: simulates assigning `Print` and `Meta+Ctrl+C` in Keybindings tab → asserts conflict warning label becomes visible and binding is rejected; assigns clean `K` → persists in `KeybindManager` and `AppConfig`.
- `testAiTabListsDiscoveredOmarchyProviders()`: injects mock `ProviderRegistry` entries (`agy`, `claude`, `codex`, `gemini`) → asserts Auto-Slicer and Chunk Fill dropdowns populate accurately with Raster/SVG tags.

- [ ] **Step 2: Run test to verify failure**

Run: `cmake --build editor/build --target test_settings_dialog && ctest --test-dir editor/build -R test_settings_dialog --output-on-failure`
Expected: FAIL.

- [ ] **Step 3: Implement `SettingsDialog` and wire into `MainWindow`**

Connect `configApplied()` in `MainWindow` to immediately reload QSS/opacity/theme, update `SpringAnimator::setIntensity`, refresh `KeybindManager`, and save `config.json`/`secrets.json`.

- [ ] **Step 4: Run test to verify pass**

Run: `cmake --build editor/build --target test_settings_dialog omarchy-decoupage && ctest --test-dir editor/build -R test_settings_dialog --output-on-failure`
Expected: PASS.

- [ ] **Step 5: Commit**

```bash
git add editor/CMakeLists.txt editor/src/ui/{SettingsDialog.*,MainWindow.cpp} editor/tests/test_settings_dialog.cpp
git commit -m "feat: add Settings Cog GUI with Appearance/Wiggle preview, Omarchy AI picker, and conflict-checked Keybind Recorder"
```

---

### Task 11: Omarchy Shell Plugin (`manifest.json`, `BarWidget.qml`, `Panel.qml`), Capture Bridge, Installer & Visual Verification

**Files:**
- Create: `plugin/manifest.json`
- Create: `plugin/BarWidget.qml`
- Create: `plugin/Panel.qml`
- Create: `plugin/icons/decoupage.svg`
- Create: `bin/omarchy-decoupage-capture`
- Create: `scripts/install.sh`
- Create: `README.md`

**Interfaces:**
- Consumes: `omarchy-decoupage` binary, `~/.local/share/omarchy-decoupage/recent.json`, Omarchy `PluginBarApi`, `BarWidget`, `Panel`, `Quickshell.Io.Process`, `omarchy capture screenshot`, `grim`, `slurp`, `wl-paste`, `hyprctl`.
- Produces:
  - `omarchy plugin validate`-passing plugin folder (`plugin/`).
  - Executable capture helper `bin/omarchy-decoupage-capture <region|window|fullscreen|scroll|clipboard|open|settings|session> [arg]`.
  - One-command `scripts/install.sh` that builds Release `omarchy-decoupage`, installs binaries to `~/.local/bin/`, copies plugin to `~/.config/omarchy/plugins/io.github.wallcrawler78.omarchy-image-decoupage/`, validates it, and prints opt-in `omarchy plugin enable` + Hyprland binding snippet.

- [ ] **Step 1: Author `plugin/manifest.json`, `plugin/icons/decoupage.svg`, `plugin/BarWidget.qml`, and `plugin/Panel.qml`**

Follow Omarchy Quattro plugin conventions (`schemaVersion: 1`, `id: "io.github.wallcrawler78.omarchy-image-decoupage"`, `kinds: ["bar-widget", "panel"]`, `entryPoints: { barWidget: "BarWidget.qml", panel: "Panel.qml" }`, `barWidget` metadata).
- `BarWidget.qml`: `PluginBarApi`-safe bar button with crisp icon, tooltip `"Omarchy Image Decoupage"`, left-click toggles `Panel.qml`, middle-click runs `omarchy-decoupage-capture default`.
- `Panel.qml`: clean Omarchy-themed quick-capture popover with buttons for **Region**, **Window**, **Fullscreen**, **Scroll (Long Page)**, **From Clipboard**, **Open Image...**, **Settings**, plus live-reloaded **Recent Sessions** (up to 5 `.decoupage` cards read from `~/.local/share/omarchy-decoupage/recent.json`).

- [ ] **Step 2: Author `bin/omarchy-decoupage-capture`, `scripts/install.sh`, and `README.md`**

- `bin/omarchy-decoupage-capture` (`chmod +x`):
  - `region`: `slurp` geometry → `grim -g` into temp PNG → launches `omarchy-decoupage "$tmp"` detached.
  - `window`: `hyprctl -j activewindow` (or `slurp` window boxes via `hyprctl -j clients`) → `grim -g` → launches `omarchy-decoupage "$tmp"`.
  - `fullscreen`: `grim` → launches `omarchy-decoupage "$tmp"`.
  - `scroll`: records timestamp marker, invokes `omarchy capture screenshot scroll save`, locates the newly created PNG in `${OMARCHY_SCREENSHOT_DIR:-$HOME/Pictures/Screenshots}` (falling back to `wl-paste -t image/png` if user copied), and launches `omarchy-decoupage`.
  - `clipboard`: launches `omarchy-decoupage --clipboard`.
  - `open`: launches `omarchy-decoupage --open-dialog`.
  - `settings`: launches `omarchy-decoupage --settings`.
  - `default`: reads `defaultCaptureMode` from `~/.config/omarchy-decoupage/config.json` (defaults to `region`) and dispatches.
- `scripts/install.sh` (`chmod +x`): builds Release binary via CMake, runs CTest, installs `omarchy-decoupage` and `omarchy-decoupage-capture` to `~/.local/bin`, copies `plugin/` to `~/.config/omarchy/plugins/io.github.wallcrawler78.omarchy-image-decoupage`, runs `omarchy plugin validate`, and prints exact commands to enable (`omarchy plugin enable io.github.wallcrawler78.omarchy-image-decoupage`) and optionally add the non-conflicting Hyprland binding (`bindd = SUPER SHIFT, X, Omarchy Image Decoupage, exec, ~/.local/bin/omarchy-decoupage-capture default`).

- [ ] **Step 3: Run full test suite & Omarchy validation/visual checks**

1. Run full headless CTest suite:
   `cmake --build editor/build && ctest --test-dir editor/build --output-on-failure`
   Expected: 100% of all 10 test suites PASS.
2. Validate Omarchy shell plugin manifest & QML structure:
   `omarchy plugin validate plugin/`
   Expected: exit code `0`, valid manifest & entrypoints.
3. Visually verify rendered bar widget and native editor window (using Omarchy's built-in visual look commands if Wayland/display allows, or verifying offscreen rendered PNG snapshot):
   `omarchy agent look plugin plugin/ --out /tmp/decoupage-plugin-preview.png`
   `omarchy agent look app --size 1280x820 --out /tmp/decoupage-app-preview.png -- ./editor/build/omarchy-decoupage <sample.png>`
   Inspect rendered PNGs via `read_file` to verify crisp vector icons, clean Tokyo Night theme styling, separated Chunks/Markup sections, and zero clipping/overlap.

- [ ] **Step 4: Commit & summarize**

```bash
git add plugin/ bin/ scripts/ README.md
git commit -m "feat: add Omarchy shell plugin, capture bridge, installer, and README"
```
