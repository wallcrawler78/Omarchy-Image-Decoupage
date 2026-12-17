# Omarchy Image Decoupage — Design Specification

> **Status:** Approved — Proceeding to Implementation Plan  
> **GitHub Repository:** `https://github.com/wallcrawler78/Omarchy-Image-Decoupage`  
> **Local Repo Location:** `/home/dbacon/.gemini/antigravity/scratch/Omarchy-Image-Decoupage`  
> **Omarchy Plugin Install Path:** `~/.config/omarchy/plugins/io.github.wallcrawler78.omarchy-image-decoupage`  
> **Plugin ID:** `io.github.wallcrawler78.omarchy-image-decoupage`  
> **Binary / CLI Names:** `omarchy-decoupage`, `omarchy-decoupage-capture`  
> **Config / Sessions / Default Export:** `~/.config/omarchy-decoupage/`, `~/.local/share/omarchy-decoupage/sessions/*.decoupage`, `~/Pictures/OmarchyDecoupage`

---

## 1. Intent & Why

When directing AI coding agents to redesign or reorganize an application screen or long web page, plain text descriptions ("move the sidebar filter card above the header and put a settings cog button next to the search bar") are slow to write and easy for agents to misinterpret. Full photo editors like Photoshop or GIMP are far too heavy for quick UI layout rearrangements.

**Omarchy Slice** is a fast, tactile Omarchy screenshot plugin and companion editor purpose-built for dicing up app screens and long scrolling web pages into rigid, non-resizing puzzle pieces, snapping them effortlessly into new arrangements via keyboard, marking them up on a separate annotation layer, optionally filling gaps or generating matching UI widgets with AI, and copying or exporting the result straight into a coding agent.

This is the craft/art side of development: it should feel lightweight, responsive, theme-native, and genuinely joyful to use—with crisp custom SVG icons, live Omarchy theme adaptation, configurable opacity, and subtle spring physics ("wiggle" and mass) whenever chunks slide and snap into place.

---

## 2. Goals, Non-Goals, and Anti-Goals

### Goals
- **Seamless Omarchy integration:** Proper `omarchy plugin validate`-compliant shell plugin (`BarWidget.qml` + `Panel.qml`) with quick capture modes (Region, Window, Fullscreen, Scroll for long pages, Clipboard, Open File) and a non-conflicting launch shortcut.
- **Fast, predictable slicing:** Keyboard-driven and pointer-driven orthogonal (horizontal/vertical) cut planning supporting both **Cull/Pass-Through** and **Stop-at-Path** (T-junction) modes, segment-level or full-line deletion, AI-proposed auto-slicing, and post-slice re-split/weld.
- **Magnetic puzzle-piece rearrangement:** Rigid, non-resizing chunks that snap edge-to-edge automatically without tiny gaps or overlaps—moving via **Slide & Leap** by default (`Arrow`/`HJKL`), **Swap** (`Shift + direction`), **Ghost** mode for temporary overlap, **Pin**, **Staging Tray**, **Duplicate**, **Delete-to-Hole**, **Ripple Band** (insert/collapse gaps on long pages), **Multi-Select/Group**, **Edge-Align Cycle**, **Per-Chunk Opacity**, and **Reset**.
- **Clean two-layer workflow:** Dedicated **Chunks** layer and **Markup** layer (pencil, shapes, text, numbered callout badges) with obvious active-layer status, grouped toolbar sections, and automatic layer switching whenever any tool is picked.
- **Zero-fuss Omarchy AI integration:** Auto-discover agents and local models already configured in Omarchy (`omarchy agent account list --json`, `omarchy models status --json`, `agy`, `claude`, `codex`) plus optional direct API keys (Gemini Nano Banana `gemini-nano-banana-3`, OpenAI, OpenRouter). Supports both **Auto-Slicer** and **Prompted / Auto Chunk Fill**.
- **Tactile craft & polish:** Damped spring physics (configurable wiggle intensity + reduce-motion option), live Omarchy `colors.toml` theming, window/ghost/chunk opacity settings, crisp bespoke SVG icon set, GUI Settings Cog, and GUI Keybinding Recorder with Omarchy conflict protection.
- **Zero lost work & revision comparison:** Auto-saved and resumable project sessions (`.oslice`), lightweight named **Layout Revisions** for instant A/B toggling before pasting to a coding agent, and **Per-Chunk AI Variants** (`◀ 1/2 ▶`) so multiple AI-generated versions of a button or hole fill can be toggled in place without overwriting earlier attempts.
- **Flexible export:** One-click copy to clipboard (plus optional layout change notes for coding agents), quick save to a configurable default folder, or picked-folder export of either the assembled single image or individual slice PNGs.

### Non-Goals
- Full raster photo retouching (brushes, smudge, color grading, non-rectangular/freeform polygon slicing, layer blend modes, PSD/XCF compatibility).
- Video / screen recording editing.
- Multi-user real-time collaboration or cloud project syncing.

### Anti-Goals (Failure even if technically working)
- **Accidental overlap or micro-gaps** when zoomed out rearranging chunks.
- **Domino-effect layout explosions** where moving one chunk unexpectedly scrambles unrelated parts of the screenshot.
- **Layer confusion** where drawing an arrow bumps a chunk, or trying to nudge a chunk drags an annotation.
- **Shell instability:** An editor crash or huge 12,000px scrolling screenshot freezing or killing `omarchy-shell` (the user's status bar).
- **Keybinding collisions** with Omarchy/Hyprland global shortcuts (`Print`, `Super+Ctrl+C`, `Super+H/J/K/L`, `Super+Space`, etc.).
- **Mandatory extra API key friction** when the user already has signed-in Omarchy agents (`agy`, `claude`, `codex`) ready to go.

---

## 3. Constraints & Environment Findings

- **Target OS / Desktop:** Omarchy Linux (Arch + Hyprland + Quickshell 0.3.2).
- **Available System Toolchains (zero external download requirement for core app):**
  - Qt6 SDK (`Qt6Core`, `Qt6Gui`, `Qt6Widgets`, `Qt6Svg`, `Qt6SvgWidgets`, `Qt6Network`), `g++`, `cmake`, `pkg-config`.
  - Capture & Wayland utilities: `omarchy capture screenshot [smart|region|windows|fullscreen|scroll] [copy|save]`, `grim`, `slurp`, `wl-copy`, `wl-paste`, `hyprctl`.
  - Omarchy verification & discovery CLIs: `omarchy plugin validate`, `omarchy agent look plugin`, `omarchy agent look app`, `omarchy agent account list --json`, `omarchy models status --json`.
  - Active theme palette source: `~/.config/omarchy/current/theme/colors.toml` (plus `light.mode` file for light themes).
- **Omarchy Plugin Rules:**
  - Third-party plugin IDs must be lowercase reverse-DNS and must NOT use the reserved `omarchy.*` namespace.
  - Plugin directory must pass `omarchy plugin validate`.
  - Bar widgets interact with the shell via `PluginBarApi` (never raw internal host objects).
- **Reserved Omarchy / Hyprland Global Keybindings:**
  - `Print`, `Alt+Print`, `Super+Print`, `Super+Ctrl+Print`, `Super+Ctrl+C`, `Super+Ctrl+Alt+C`, plus standard Hyprland `Super+...` chords.
  - All in-editor shortcuts default to plain keys, `Shift`, `Ctrl`, or `Alt`—never `Super`.

---

## 4. Approaches Considered

| Approach | Summary | Trade-offs |
|---|---|---|
| **1. Omarchy QML Shell Plugin + Native Qt6/C++ Companion Editor *(Selected)*** | Thin `manifest.json` + `BarWidget.qml` + `Panel.qml` in `omarchy-shell` launches a standalone native Qt6 C++ (`Qt6Widgets` + `QPainter` + `QImage` + `Qt6Svg` + `Qt6Network`) editor binary. | **Pros:** Isolates `omarchy-shell` from memory spikes/crashes; instant startup; silky 60fps zoom/pan on huge scrolling screenshots; native pixel-exact PNG/clipboard/folder dialogs; zero extra runtime dependencies; headless-testable C++ core.<br>**Cons:** Requires a ~10s local `cmake --build` install step when building from source. |
| **2. Omarchy QML Shell Plugin + Local Node Web-Canvas App** | Same QML plugin launching a local Node 26 server + HTML5 Canvas inside `omarchy-launch-webapp`. | **Pros:** Zero C++ compile step; CSS/HTML UI iteration.<br>**Cons:** Heavier memory & slower cold start (browser window + server lifecycle); shelling out for dialogs/clipboard; browser canvas height limits (~16k px) hurt long scrolling captures. |
| **3. Pure Quickshell QML Plugin (Inside `omarchy-shell`)** | Entire editor in a Quickshell `FloatingWindow`, shelling out to `magick` and `curl`. | **Pros:** Single QML folder, no build step.<br>**Cons:** Runs inside `omarchy-shell`'s single process (crash/memory risk to status bar); Quickshell `FloatingWindow` remap/focus quirks; QML Canvas is sluggish and fragile for rich vector markup and keybinding recording. |

**Why Approach 1 was chosen:** The user selected Approach 1 for native desktop feel, process isolation from `omarchy-shell`, effortless handling of tall scrolling web pages, tactile spring animation smoothness, and zero extra dependency downloads on Omarchy.

---

## 5. System Architecture

```text
omarchy-slice/
├── plugin/                             # Installed to ~/.config/omarchy/plugins/io.omarchyslice.slicer/
│   ├── manifest.json                   # Omarchy plugin manifest (bar-widget + panel)
│   ├── BarWidget.qml                   # Status bar icon button (PluginBarApi themed)
│   ├── Panel.qml                       # Quick capture popover (Region/Window/Full/Scroll/Clipboard/File)
│   └── icons/                          # Bar & panel SVG glyphs
├── bin/
│   └── omarchy-slice-capture           # Thin shell helper bridging Omarchy capture modes -> editor launch
├── editor/                             # Native Qt6 C++20 companion editor
│   ├── CMakeLists.txt
│   ├── assets/icons/*.svg              # Bespoke crisp vector icon set (Qt resources)
│   ├── src/
│   │   ├── core/                       # Display-independent, 100% unit-testable engine
│   │   │   ├── SliceGraph.h/.cpp       # Cut paths (Cull & Stop-at-Path), segment splitting, face extraction
│   │   │   ├── ChunkModel.h/.cpp       # Rigid chunks, groups, pin, ghost, staging, opacity, holes
│   │   │   ├── LayoutPhysics.h/.cpp    # Magnetic Slide & Leap, Shift-Swap, Edge-Align, Ripple Band
│   │   │   ├── MarkupModel.h/.cpp      # Separate vector layer (pencil, shapes, text, callout badges)
│   │   │   ├── UndoCommands.h/.cpp     # Full undo/redo command history across both layers
│   │   │   ├── SessionStore.h/.cpp     # Auto-save, .oslice project bundles, Revisions & AI variant storage
│   │   │   └── Exporter.h/.cpp         # Assembled PNG, individual slice PNGs, layout notes
│   │   ├── ai/                         # Async AI provider discovery & workers
│   │   │   ├── ProviderRegistry.h/.cpp # Discovers Omarchy agents, local models, API keys
│   │   │   ├── AutoSlicerWorker.h/.cpp # Vision -> JSON cut proposals
│   │   │   └── ChunkFillWorker.h/.cpp  # Raster (Nano Banana / agy / local) + SVG (claude/codex) fills
│   │   ├── theme/
│   │   │   ├── OmarchyTheme.h/.cpp     # Parses ~/.config/omarchy/current/theme/colors.toml + live watch
│   │   │   └── IconLoader.h/.cpp       # HiDPI theme-tinted Qt6Svg icon renderer
│   │   ├── settings/
│   │   │   ├── AppConfig.h/.cpp        # JSON persistence (~/.config/omarchy-slice/config.json)
│   │   │   └── KeybindManager.h/.cpp   # Action map, Omarchy conflict checker, shortcut dispatch
│   │   └── ui/
│   │       ├── MainWindow.h/.cpp       # Window chrome, split toolbars, layer pill, staging tray, export bar
│   │       ├── CanvasView.h/.cpp       # 60fps zoom/pan viewport, spring wiggle physics, slice & markup painting
│   │       ├── SpringAnimator.h/.cpp   # Damped harmonic oscillator for chunk mass, overshoot, thud recoil
│   │       ├── AiPromptPopup.h/.cpp    # Floating prompt bar for Nano Banana / Omarchy agents
│   │       └── SettingsDialog.h/.cpp   # Settings Cog GUI (General, Appearance/Motion, AI, Keybind Recorder)
│   └── tests/                          # Standalone headless CTest suite for core/ + config + theme
├── scripts/
│   └── install.sh                      # Builds editor binary, installs to ~/.local/bin, installs & validates plugin
└── docs/
    └── superpowers/specs/              # Design specification
```

---

## 6. Detailed Feature & Behavioral Design

### 6.1 Capture & Entry Flow (Omarchy Plugin)
- **Bar Widget (`BarWidget.qml`):** Displays a sharp scissor/grid icon tinted via `PluginBarApi`. Left-click opens `Panel.qml`; middle-click immediately starts the user's configured default capture mode (defaults to Region).
- **Quick-Launch Popover (`Panel.qml`):**
  - **Region** — interactive region capture (`slurp` + `grim`, instant handoff).
  - **Window** — active/picked window capture (`omarchy capture screenshot windows` / `hyprctl` geometry + `grim`).
  - **Fullscreen** — active monitor capture (`grim`).
  - **Scroll (Long Web Page)** — invokes `omarchy capture screenshot scroll save`, captures the newly written PNG, and opens it directly in `omarchy-slice`.
  - **From Clipboard** — reads PNG from Wayland clipboard (`wl-paste -t image/png`).
  - **Open Image...** — opens `omarchy-slice --open-dialog` with native file picker.
  - **Recent Sessions** — quick list of last 5 saved/auto-saved `.oslice` sessions (with thumbnail & timestamp) for instant resume right where you left off.
- **Global Keybinding & Window Lifecycle:**
  - `install.sh` prints (and optionally appends via opt-in flag or Settings button) a non-conflicting Hyprland binding (default proposal: `SUPER + SHIFT + X`), never overriding `Print` or `Super+Ctrl+C`.
  - **[Design call — assistant] Multi-window lifecycle & global shortcut behavior:** Each new capture spawns an independent Wayland editor window (idiomatic Hyprland tiling so you can even place two captures side-by-side). `recent.json` uses atomic temp-file-and-rename writes, and open `.oslice` session folders hold a lightweight `.lock` file so reopening an active session warns or focuses cleanly without corrupting state. Pressing `SUPER + SHIFT + X` immediately triggers the user's configured default capture mode (defaults to Region; configurable in Settings to open the capture menu instead).

### 6.2 Slicing System (Slice Planning & Post-Slice Editing)
- **Orthogonal Cut Geometry *(Design call — assistant, accepted)*:** Cut paths are strictly horizontal or vertical straight lines in exact source-image integer pixel coordinates `[0..W] × [0..H]`.
- **Two-Phase State Machine *(Design call — assistant)*:**
  - **Phase 1 — Slice Planning (Pre-Apply):** Full `SliceGraph` editing over `[0..W] × [0..H]` with Cull/Pass-Through vs. Stop-at-Path, draggable cut lines, atomic segment or full-line deletion (`X`), and AI Auto-Slice proposals. Hovering over the canvas and pressing `H` or `V` drops a cut at the cursor immediately (all undoable with `Ctrl+Z`).
  - **Phase 2 — Chunk Mode (Post-Apply):** Triggered by **Apply Cuts** (`Enter`). Once chunks are live and movable, pressing `H` or `V` switches into **Re-Split Preview** (showing a laser line inside the hovered chunk; click to split that chunk cleanly without accidental mid-layout cuts). Full `Ctrl+Z` can always step back across Apply into Phase 1 if you want to redo the entire cut plan.
- **Two Cut Modes (Phase 1, instant toggle `T`):**
  1. **Cull / Pass-Through:** Cut extends across the full image span (0 to W or 0 to H), slicing straight through any existing perpendicular cuts.
  2. **Stop-at-Path (T-Junction):** From the cursor coordinate `(x, y)`, rays cast in both directions along the cut axis and terminate at the nearest perpendicular cut segment (or image edge), cleanly subdividing only the local region.
- **Quick Keyboard Slicing:**
  - In Phase 1, hover anywhere over the image and press `H` (horizontal cut at cursor Y) or `V` (vertical cut at cursor X) to lay down a cut instantaneously—no dragging needed!
  - Live translucent preview laser line follows the cursor while a slice tool is selected, clearly showing whether it will pass through or stop at intersecting paths.
  - Dragging an existing cut line repositions it before applying; holding `Shift` snaps to 8px / UI-edge increments.
- **Slice Segment Selection & Removal:**
  - Intersecting cuts automatically partition each line into atomic **segments** bounded by perpendicular intersections (or image edges).
  - With the **Remove Slice / Segment** tool (`X`):
    - Hover highlights the atomic segment between two perpendicular cuts; **Click** removes just that segment.
    - **Shift + Click** (or double-click) removes the entire continuous cut line.
- **Apply Cuts (`Enter` or Apply button):**
  - Planar rectilinear face extraction computes every minimal closed rectangle defined by the boundary + surviving cut segments (skipping dangling stub segments that don't close a face, with a clear visual hint before apply).
  - Crops lossless pixel-exact `QImage` chunks from the source screenshot and switches cleanly into Chunk Mode with a brief tactile "pop-split" spring micro-animation!
- **Post-Slice Refinement (Phase 2):**
  - **Re-Split:** Press `H`/`V` (or pick the Slice tool) and click inside any individual chunk to split it into two flush chunks without losing your layout.
  - **Weld / Merge (`W`):** Selecting 2+ flush-touching chunks whose union forms a clean rectangle merges them back into a single seamless chunk. (If selected chunks don't form an exact rectangle, Weld notifies the user gently and suggests **Group** instead.)

### 6.3 Magnetic Chunk Physics & Usability Tools
- **Non-Resizing Invariant:** Every chunk preserves its exact original pixel width and height permanently (`QSize` is immutable).
- **Non-Overlap Invariant:** Unless marked **Ghosted**, no two active (non-staged) chunks may overlap.
- **Default Movement — Slide & Leap (`Arrow` keys or `H/J/K/L`, configurable):**
  - Moves the selected chunk (or multi-select / group unit) along the chosen cardinal axis:
    - **Into open space:** Slides magnetically to the next flush edge along the corridor (either another chunk's facing edge, an aligned neighbor's collinear edge stop, or the original screenshot frame border). If already past the border in open infinite canvas space, steps by a configurable stride (default 64px) or snaps to any collinear chunk edge along that axis.
    - **When immediately flush against a blocking chunk:** Leaps cleanly over the blocking chunk(s) to the first non-overlapping magnetic edge position on its far side, leaving neighbors untouched and leaving an empty hole behind where the chunk came from.
    - **Pinned chunks** are never moved; Slide & Leap can jump *over* a pinned chunk to open space beyond it without disturbing it.
- **Explicit Swap (`Shift + direction`):**
  - Finds the adjacent unpinned chunk in the pressed direction and trades their anchor positions, snapping flush edge-to-edge.
  - If the adjacent chunk is **Pinned**, or if mismatched sizes would collide with a third chunk, the swap refuses cleanly with a tactile recoil wiggle and a status hint (e.g., *"Blocked by pinned chunk"* or *"Sizes collide — press G to Ghost"*).
- **Fine Nudge (`Ctrl + direction`):** Nudges by a small configurable step (default 8px; `Ctrl+Alt+direction` for 1px), clamping flush against any non-ghosted neighbor edge (never overlapping).
- **Mouse Drag with Magnetic Snap:** Clicking and dragging a chunk snaps magnetically edge-to-edge (and edge-to-edge collinear alignment) within a configurable snap threshold (default 14px), continuously preventing overlap unless Ghosted.
- **Ghost Mode (`G`):**
  - Allows the selected chunk(s) to share space on top of any other chunk(s) while finding a new home.
  - Visual cues: translucent (configurable Ghost Opacity, default 55%), glowing dashed accent outline, elevated z-order, small ghost badge.
  - Pressing `G` again attempts to solidify: if clear, snaps magnetically to any nearby flush edge; if still overlapping, offers one-tap snap to the nearest non-overlapping flush slot (or wiggles with a hint).
- **Pin (`P`):** Bolts chunk(s) down (crisp pin corner badge). Pinned chunks cannot be moved, swapped, deleted accidentally, or pushed by Ripple Bands.
- **Per-Chunk Opacity (`[` / `]` or inspector slider):** Adjusts individual chunk opacity from 10% to 100%, useful for comparing overlapping ghosted states or dimming background regions for coding agents.
- **Staging Tray (`S`):** Collapsible side dock holding parked chunks off-canvas (leaving clean holes on the canvas). Clicking a tray card or pressing `S` restores it—back to its original slot if open, or as a Ghosted chunk centered in the viewport ready to place.
- **Duplicate (`D`) & Delete-to-Hole (`Del` / `Backspace`):**
  - **Duplicate** clones the selected chunk(s), placing the copy flush-adjacent in the first open spot (or Ghosted slightly offset if surrounded).
  - **Delete** removes the chunk(s) cleanly (undoable), leaving an empty hole.
- **Ripple Band (Insert / Collapse Gap):**
  - Tool lets you place a horizontal or vertical band line across the canvas and drag (or use arrow keys) to **open a gap** (pushing all unpinned chunks strictly below/right together as a block) or **collapse an empty band** (pulling chunks together until flush). Pinned chunks stay fixed and prevent overlaps.
- **Multi-Select & Group (`Shift+Click`, marquee drag, `Ctrl+G`):**
  - Selected or grouped chunks move, leap, ghost, pin, stage, and adjust opacity as one rigid magnetic unit while maintaining exact relative spacing.
- **Edge-Align Cycle (`A`):**
  - When a chunk is flush against a neighbor on Left/Right, tapping `A` cycles Top → Center → Bottom alignment against that neighbor; when flush on Top/Bottom, cycles Left → Center → Right—checking non-overlap at each step.
- **Reset Chunk (`R`):** Snaps selected chunk back to its `originalRect` (or enters Ghost mode at `originalRect` if another chunk currently occupies that space).
- **Original Position Diff Outlines (Toggle `O`):** Renders subtle dashed boxes at moved chunks' original coordinates (configurable opacity), optionally included in exports so coding agents clearly see what moved from where.

### 6.4 Tactile Spring Physics ("Wiggle & Mass")
- Driven by a smooth damped harmonic oscillator (`SpringAnimator`, ~60–120fps tick while active, zero CPU when idle):
  - **Slide & Snap:** Slight inertial velocity tilt (up to ±1.2°), crisp underdamped overshoot (2–6px), and micro-squash settle upon magnetic edge contact.
  - **Blocked / Pinned Recoil:** Quick horizontal/vertical damped head-shake when a move or swap is blocked.
  - **Apply Split / Duplicate / AI Fill Pop-In:** Subtle elastic scale-in (`0.94 → 1.01 → 1.0`).
- **Motion Intensity Slider in Settings:** `0%` (instant / Reduce Motion) up to `100%` (playful bounce), defaulting to `70%` (crisp tactile mass).

### 6.5 Two-Layer System & Toolbar Organization
- **Strict Layer Isolation:**
  - **Chunks Layer** owns slice planning, chunks, holes, and AI slots.
  - **Markup Layer** sits strictly above Chunks and owns vector annotations:
    - **Pencil** (smooth freehand Bezier strokes)
    - **Shapes:** Arrow, Rectangle (stroke or translucent highlight fill), Ellipse, Line
    - **Text** (inline canvas editor with optional high-contrast pill backdrop)
    - **Numbered Callout Badges** (`1`, `2`, `3`… auto-incrementing circles for referencing changes in agent prompts)
    - **Markup Select / Move & Eraser** (operates exclusively on Markup objects)
- **Visual Clarity & Automatic Layer Switching:**
  - Toolbar is organized into clearly separated, labeled visual sections:
    - **Section A — Slice & Chunks:** Select/Move Hand, H-Slice, V-Slice, Cull/Stop Toggle, Remove Slice Segment, AI Auto-Slice, Ghost, Pin, Stage, Ripple Band, Weld, AI Fill / Slot.
    - **Section B — Markup:** Markup Select, Pencil, Arrow, Rectangle, Ellipse, Line, Text, Callout Badge (`1,2,3`), Markup Eraser, Color & Stroke Picker.
  - Prominent **Active Layer Toggle Pill** (`[ Chunks ] | [ Markup ]`, shortcut `Tab`) in the top bar, styled with the Omarchy theme accent color, plus a subtle border tint around the canvas indicating the active layer.
  - **Auto-Activation Rule:** Clicking any tool button—or pressing its keyboard shortcut—in Section A immediately switches the active layer to **Chunks**; picking any tool in Section B immediately switches the active layer to **Markup**.

### 6.6 AI Integration (Omarchy Agents, Local Models & Nano Banana)
- **Live Provider Discovery (`ProviderRegistry`):**
  - Queries `omarchy agent account list --json` (signed-in `claude`, `codex`, `grok`), inspects PATH (`agy`, `claude`, `codex`, `gemini-api`), queries `omarchy models status --json` (running local/tailnet `text` and `image` recipes), and checks configured/env API keys (`GEMINI_API_KEY`, `OPENAI_API_KEY`, `OPENROUTER_API_KEY`).
  - Settings displays discovered providers with live status pills (*Signed in via Omarchy*, *Local Omarchy Model*, *API Key configured*, *Not configured*) and lets the user choose separate defaults for **Auto-Slicer** and **Chunk Fill / Generator**.
- **AI Auto-Slicer:**
  - Downscales tall images cleanly for vision inference (preserving aspect ratio and exact scale factors), sends a structured JSON prompt asking for UI layout boundaries (headers, sidebars, navbars, cards, buttons, footers) as horizontal/vertical cut segments, maps coordinates back to full resolution, and renders them as an **editable Slice Plan preview** before anything is cut.
  - Works with `agy -p`, `claude -p`, `codex exec`, Gemini API (`gemini-4-hydrogen`), running `omarchy models` vision model, or OpenAI/OpenRouter.
- **AI Chunk Fill / UI Generation:**
  - **Three ways to target *(User decision: Option A for overlapping AI Slots)*:**
    1. Click any auto-detected **empty hole** (highlighted subtly when AI Fill tool is active) → generates a new standalone movable AI chunk filling that hole.
    2. Draw a blank **AI Slot** rectangle in empty canvas space → clamps cleanly against surrounding non-ghosted chunks and generates a new standalone movable AI chunk.
    3. Draw an **AI Slot over an existing chunk** (or select an existing chunk directly and press `F`) → binds to that underlying chunk (clamping the drawn sub-region inside that chunk's bounds with a clear visual highlight), runs masked fill/SVG compositing on that exact sub-region, and **appends the composited result as a new AI Variant (`v1`, `v2`…) on that chunk**—preserving `v0` (original pixels) without shattering the chunk, letting you flip `,` / `.` between generations cleanly (and you can Re-Split the generated element out anytime if you later want to move it independently).
  - **Floating Prompt Bar:** Lets the user type a custom instruction (e.g., *"Insert a button with a cog that matches the theme of this page's design and layout"*) OR hit **Auto-Fill** with no prompt to seamlessly continue surrounding UI/background. Includes a quick provider dropdown right in the popup.
  - **Execution Modes & Subprocess Permission Policy *(User decision: Option A)*:**
    - **Raster Image Fill:**
      - **`agy` (Zero-API-Key Omarchy Agent):** Runs `agy -p` strictly inside a freshly created isolated temp directory (`/tmp/omarchy-slice-job-<uuid>/`) with scoped tool execution enabled solely so it can invoke its built-in Nano Banana image generator and write the output PNG inside that temp folder (never touching user home or project directories; temp folder cleaned up after reading the PNG).
      - **Direct HTTP Backends (Zero tool execution):** Gemini Nano Banana API (`gemini-nano-banana-3` / `2.1` via `GEMINI_API_KEY`), OpenAI Image Edit API (`OPENAI_API_KEY`), or any running local/tailnet `omarchy models` image recipe—called directly via `Qt6Network`.
      - All raster backends receive the composited surrounding context + binary target mask, crop/fit the returned fill to exact target `(W × H)`, and insert it cleanly (with full Undo support and prompt metadata).
    - **UI-SVG Synthesis (`claude`, `codex`, or `agy` SVG mode — Strictly Read-Only):**
      - `claude` and `codex` always run strictly **read-only** (no file-write or shell tool execution)—receiving a cropped neighborhood context PNG + sampled theme hex palette + exact `(W × H)` dimensions + user prompt and returning a standalone `<svg>` on stdout, rendered pixel-crisp to a `QImage` via `Qt6Svg`.
  - All AI calls run asynchronously off the UI thread with a smooth animated shimmer placeholder inside the target region and a Cancel button.

### 6.7 Theme, Opacity, Icons, Settings Cog & Keybindings
- **Omarchy Theme Engine:**
  - Reads `~/.config/omarchy/current/theme/colors.toml` (`background`, `foreground`, `accent`, `selection_background`, `color0`–`color15`) and checks `light.mode` to derive surface, elevated panel, subtle border, muted text, accent, success, and warning tokens.
  - Uses `QFileSystemWatcher` on `~/.config/omarchy/current/theme/` for instant hot-reload when the user switches Omarchy themes.
  - Fallback palette: Tokyo Night (matching Omarchy's default).
- **Opacity Controls:**
  - Window / toolbar backdrop opacity (works seamlessly with Hyprland transparency & blur).
  - Ghost chunk opacity, original-position outline opacity, and per-chunk opacity.
- **High-Quality Custom SVG Icons:**
  - Custom, stroke-consistent 24×24 vector SVG icons bundled via Qt resources (`:/icons/*.svg`), dynamically tinted to active Omarchy theme colors and crisp at any HiDPI scale.
- **Settings Cog Dialog (4 clean tabs):**
  1. **General & Export:** Default save folder (`~/Pictures/OmarchySlice`), filename template, default export mode (Trimmed Bounds vs. Original Frame), include Markup / Ghost / Diff Outlines toggles, auto-copy to clipboard on export.
  2. **Appearance & Motion:** Follow Omarchy Theme toggle, optional accent override, Window/Chrome Opacity slider, Ghost Opacity slider, Original Outline Opacity slider, Wiggle / Spring Physics Intensity slider (with interactive test bounce preview), Magnetic Snap Threshold (px).
  3. **AI Agents & Models:** Live-discovered Omarchy agents & local models list + Refresh button, Auto-Slicer provider picker, Chunk Fill provider picker (with Raster vs. SVG mode indicator), optional API key fields (`GEMINI_API_KEY`, `OPENAI_API_KEY`, `OPENROUTER_API_KEY`, stored in `~/.config/omarchy-slice/secrets.json` with `0600` perms, never written to exports/logs), model overrides (`gemini-nano-banana-3`, `gemini-4-hydrogen`, etc.), and a Test Provider button.
  4. **Keybindings:** Searchable table of all actions grouped by section, click-to-record GUI shortcut input, real-time **Conflict Guard** warning on collisions with other editor actions or reserved Omarchy/Hyprland bindings, Reset to Defaults, plus a copy/install snippet for the global Hyprland launch shortcut.
- **Default Conflict-Free In-Editor Keybindings (editable in GUI):**
  - `Tab`: Toggle Chunks / Markup layer
  - `V` / `H`: Place Vertical / Horizontal cut at cursor (auto-activates Chunks)
  - `T`: Toggle Cull vs. Stop-at-Path cut mode
  - `E`: Remove Slice Segment tool
  - `Enter`: Apply planned slices
  - `Arrow` / `I,J,K,L` or `W,A,S,D` (let's use **Arrow keys** primary + optional **Vim `H/J/K/L` when in Move mode**? Wait — `H` is Horizontal cut! Let's make sure defaults have ZERO self-conflicts! Let's assign clean non-overlapping defaults in the spec:
    - **Move Chunk:** `Arrow` keys (Up/Down/Left/Right)
    - **Swap Chunk:** `Shift + Arrow` keys
    - **Fine Nudge:** `Ctrl + Arrow` keys (8px) / `Ctrl + Alt + Arrow` (1px)
    - **Horizontal / Vertical Cut:** `H` / `V`
    - **Toggle Cull / Stop-at-Path:** `T`
    - **Slice Segment Eraser:** `X`
    - **Apply Cuts:** `Enter`
    - **Move / Select Hand:** `M` (or `Esc` returns to Select/Move)
    - **Ghost Toggle:** `G`
    - **Pin Toggle:** `P`
    - **Stage to Tray:** `S`
    - **Duplicate:** `D`
    - **Delete-to-Hole:** `Delete` / `Backspace`
    - **Edge-Align Cycle:** `A`
    - **Weld Touching Chunks:** `W`
    - **Ripple Band Tool:** `B`
    - **Reset Chunk Position:** `R`
    - **Original-Position Outlines Toggle:** `O`
    - **Chunk Opacity Down / Up:** `[` / `]`
    - **AI Fill / Prompt:** `F`
    - **AI Auto-Slice:** `Ctrl + Shift + A`
    - **Markup Tools:** `1` Pencil, `2` Arrow, `3` Rectangle, `4` Ellipse, `5` Line, `6` Text, `7` Callout Badge, `8` Markup Eraser
    - **Zoom / Pan:** `Ctrl + =` / `Ctrl + -` / `Ctrl + 0` (Fit) / `Ctrl + 1` (100%) / `Space + Drag` or Middle-Drag to Pan, Wheel to Zoom (or Scroll on long pages + `Ctrl + Wheel` to Zoom!)
- **Undo/Redo & Revisions (`Ctrl+Z` / `Ctrl+Shift+Z`, `Ctrl+Shift+S`, `Alt+[` / `Alt+]`):**
    - `Ctrl + Z` / `Ctrl + Shift + Z`: Undo / Redo
    - `Ctrl + S`: Save Session now (auto-save also runs automatically)
    - `Ctrl + Shift + S`: Snapshot New Layout Revision
    - `Alt + [` / `Alt + ]`: Toggle Previous / Next Layout Revision
    - `,` / `.`: Cycle Previous / Next AI Variant on selected AI-generated chunk
    - **Copy Assembled Image:** `Ctrl + C`
    - **Quick Export to Default Folder:** `Ctrl + E`
    - **Export As / Pick Folder:** `Ctrl + Shift + E`
    - **Settings Cog:** `Ctrl + ,`
  - Every single default is 100% self-consistent, zero collisions with each other, and zero collisions with Omarchy's `Print` / `Super+...` bindings!

### 6.8 Export System
- **Single Assembled Image (`PNG`):**
  - Renders chunks in z-order respecting per-chunk opacity, optional ghosted chunks, optional original-position diff outlines, and the Markup layer on top.
  - **[Design call — assistant] Empty Holes Backdrop:** Configurable in Settings (**Sampled Page Background**, **Theme Surface**, **Subtle Hatched Empty Pattern**, or **Transparent Alpha**). Defaults to **Sampled Page Background** (falling back to Theme Surface) for assembled PNGs so coding-agent chat UIs never render harsh black alpha boxes, while individual slice PNGs always preserve native alpha.
  - **[Design call — assistant] Export Bounds Rules:**
    - **Auto-Trim** *(default)*: Computes the union of all active non-staged chunks **plus** all Markup items and enabled Diff Outlines, plus configurable margin padding (default `16px`) so arrows/callouts in margins never get clipped.
    - **Original Screenshot Frame**: Exports `originalFrame ∪ activeChunks ∪ markup` so chunks pushed past the original border by Ripple Band or sliding aren't silently clipped (with an optional *Strict Crop to Original Frame* checkbox in Settings).
- **Export Individual Slices (Folder):**
  - Saves each chunk as `slice_01.png`, `slice_02.png`, ... inside a timestamped subfolder (or directly in chosen folder), preserving native alpha, plus an optional `manifest.json` recording original/final coordinates and AI prompts.
- **Destinations:**
  - **Copy Image to Clipboard** (`Ctrl+C`, via `wl-copy` / `QClipboard`) — fastest path to paste into a coding agent!
  - **Copy Layout Summary Text** (optional quick button next to Copy Image): generates a clean bullet summary of moved chunks, deleted regions, duplicated chunks, AI-generated fills, and numbered callout labels (`1`, `2`, `3`) to pair with the screenshot.
  - **Quick Save to Default Folder** (`~/Pictures/OmarchySlice` by default, configurable in Settings).
  - **Save to Picked Folder...** (native `QFileDialog` folder/file picker).

### 6.9 Session Persistence, Layout Revisions & AI Chunk Variants
- **Never Lose Work (Auto-Save & Resumable `.oslice` Sessions):**
  - Every new capture or opened image automatically creates a managed session folder under `~/.local/share/omarchy-slice/sessions/<timestamp-id>.oslice/` (and users can also **Save Session As...** / **Open Session...** anywhere).
  - A debounced auto-save (every edit after a short idle delay + guaranteed flush on clean window close) writes `session.json` alongside deduplicated PNG assets (`source.png`, `chunks/*.png`, `variants/*.png`, `thumb.png`)—so closing the window mid-edit preserves the exact slice plan, chunk positions, staged chunks, pin/ghost/opacity/group states, markup layer, AI variants, and layout revisions.
  - Recent sessions appear both in the Omarchy bar popover (`Panel.qml`) and in the editor's top bar for one-click resume.
- **Per-Chunk AI Variants (In-Place A/B Toggling):**
  - Whenever AI Fill / Edit generates an image for a hole, AI Slot, or existing chunk (including sub-region AI Slots drawn over an existing chunk), the new composited PNG + prompt + provider metadata is **appended** to that chunk's `variants[]` list (keeping original pixels as `v0` when editing an existing chunk, and every AI generation as `v1`, `v2`, `v3`…).
  - Selecting a chunk with 2+ variants displays a compact floating pill (`◀ 2 / 3 ▶` + prompt tooltip + `+ Regenerate`) right above the chunk, and `,` / `.` cycles variants instantaneously with a subtle crossfade/pop animation—making it effortless to compare e.g. two different AI-generated cog buttons in context!
- **Whole-Layout Revisions (Snapshots) & Undo Semantics *(Design call — assistant)*:**
  - A compact **Revisions Strip** (toggleable along the bottom status bar) lets the user bookmark full canvas states at any moment (`+ Save Revision`, `Ctrl+Shift+S`, with optional custom name like *"Sidebar Top + Cog v1"* vs. *"Sidebar Left + Cog v2"*).
  - Saved Revisions are **immutable bookmarks** (renamable/deletable, with an explicit *"Update Revision"* menu action if you intentionally want to overwrite one) storing lightweight JSON state referencing the deduplicated PNG assets already in the session folder.
  - Switching revisions via the Revisions Strip or `Alt+[` / `Alt+]` pushes a single undoable `SwitchRevisionCommand` onto the session's `QUndoStack` (so even `Ctrl+Z` flips right back) and never clobbers unsaved work:
    - Toggling to inspect `Rev 1` vs `Rev 2` vs the active **Working Draft** preserves your current Working Draft intact.
    - Starting a new edit while inspecting an older saved revision automatically forks a fresh **Working Draft**—and if your previous Working Draft had unsaved changes, it is automatically bookmarked as `Draft (HH:MM)` first so nothing is ever lost!

---

## 7. What's Left to the Builder

- Exact CMake target structure, Qt resource (`.qrc`) layout, and C++ class method signatures.
- Exact SVG path coordinates for the bespoke icon set (must remain visually cohesive, crisp at 16px/20px/24px, stroke-aligned, and dynamically tinted to active Omarchy theme colors).
- Exact spring constants (`stiffness`, `damping`, `mass`) tuned so `70%` feels snappy and physical without feeling sluggish or bouncy-annoying.
- Exact CLI argument flags and JSON response extraction wrappers for `agy -p`, `claude -p`, `codex exec`, `omarchy models`, and Gemini REST API (verified against installed binaries during implementation).
- Exact scroll/zoom input ergonomics for very tall scrolling web pages (e.g., plain mouse wheel scrolls vertically on tall images, `Ctrl + Wheel` zooms smoothly toward cursor).
- Exact session retention/cleanup cap (e.g., auto-pruning oldest auto-saved scratch sessions beyond a configurable count while never touching user-pinned/saved-as `.oslice` projects).
- Unit test cases covering SliceGraph face extraction, stop-at-path T-junctions, segment deletion, Slide & Leap non-overlap invariants, Shift-Swap & Pinned walls, Edge-Align cycling, Ripple Band, Weld/Re-Split, SessionStore round-trip + Revision/Variant switching, Undo/Redo, Omarchy `colors.toml` parsing, and Keybind conflict detection.
- Visual verification via `omarchy plugin validate`, `omarchy agent look plugin`, and `omarchy agent look app`.
