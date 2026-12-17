# Omarchy Image Decoupage

A fast, tactile Omarchy Linux screenshot slicer, magnetic puzzle-piece layout editor, and two-layer markup studio—purpose-built for rearranging app screens and long scrolling web pages into clear visual mockups for AI coding agents.

- **Plugin ID:** `io.github.wallcrawler78.omarchy-image-decoupage`
- **Binaries:** `omarchy-decoupage`, `omarchy-decoupage-capture`
- **Config & Secrets:** `~/.config/omarchy-decoupage/config.json`, `~/.config/omarchy-decoupage/secrets.json` (`0600`)
- **Sessions & Recents:** `~/.local/share/omarchy-decoupage/sessions/*.decoupage`, `~/.local/share/omarchy-decoupage/recent.json`
- **Default Export Folder:** `~/Pictures/OmarchyDecoupage`

---

## Features

- **Omarchy Shell Plugin (`plugin/`):**
  - **Bar Widget (`BarWidget.qml`):** Theme-tinted vector icon in your Omarchy bar. Left-click opens the quick-capture & recent sessions popover; middle-click immediately launches your configured default capture mode.
  - **Quick-Capture Panel (`Panel.qml`):** One-click triggers for **Region**, **Window**, **Fullscreen**, **Scroll (Long Page)**, **From Clipboard**, **Open Image...**, **Settings**, and up to 5 live-reloaded **Recent Sessions** (`.decoupage` thumbnails, chunk/revision counts, and relative timestamps).
- **Two-Phase Orthogonal Slicing:**
  - **Slice Planning:** Drop horizontal (`H`) and vertical (`V`) cuts at the cursor with instant toggle between **Cull / Pass-Through** and **Stop-at-Path** (T-junction) modes (`T`), erase individual segments or full lines (`X`), or propose cuts with **AI Auto-Slice** (`Ctrl+Shift+A`).
  - **Chunk Mode (`Return`):** Extracts lossless pixel-exact chunks. Re-split any individual chunk (`H`/`V`), **Weld** flush rectangular chunks back together (`W`), or `Ctrl+Z` straight back into Slice Planning.
- **Magnetic Puzzle-Piece Physics & Spring Feel:**
  - Rigid non-resizing chunks with automatic non-overlap enforcement (unless **Ghosted** with `G`).
  - **Slide & Leap** (`Arrow` keys), **Swap** (`Shift+Arrow`), **Fine Nudge** (`Ctrl+Arrow` / `Ctrl+Alt+Arrow` 1px), **Pin** (`P`), **Staging Tray** (`S`), **Duplicate** (`D`), **Delete-to-Hole** (`Delete` / `Backspace`), **Edge-Align Cycle** (`A`), **Ripple Band** (`B`), **Reset Position** (`R`), **Original-Position Diff Outlines** (`O`), **Per-Chunk Opacity** (`[` / `]`), and **Group / Ungroup** (`Ctrl+G`).
  - Configurable damped spring wiggle & recoil physics (`0–100%` intensity with interactive **Test Wiggle** preview in Settings).
- **Two-Layer Workflow (`Tab`):**
  - Dedicated **Chunks** layer and **Markup** layer (Select `0`, Pencil `1`, Arrow `2`, Rectangle `3`, Ellipse `4`, Line `5`, Text `6`, Callout Badge `7`, Markup Eraser `8`). Selecting any tool or shortcut automatically activates its owning layer.
- **Auto-Saved Sessions, Revisions & Per-Chunk AI Variants:**
  - Auto-saved `.decoupage` session bundles with deduplicated SHA-256 PNG assets and `.lock` protection against concurrent edits.
  - Immutable named **Layout Revisions** (`Ctrl+Shift+S`, `Alt+[` / `Alt+]`) for A/B comparisons without losing Working Draft changes.
  - Non-destructive **Per-Chunk AI Variants** (`,` / `.`) to cycle between original pixels and AI-generated fills or UI replacements.
- **Live Omarchy Theme & Flexible Export:**
  - Hot-reloads `~/.config/omarchy/current/theme/colors.toml` (and `light.mode`) with Tokyo Night fallback.
  - **Copy Image** (`Ctrl+C`, using `wl-copy --type image/png` on Wayland), **Copy Layout Notes**, **Quick Export PNG** (`Ctrl+E`), **Export As...** (`Ctrl+Shift+E`), and **Export Individual Slices**.

---

## Installation

### Prerequisites

- Qt 6 (`Core`, `Gui`, `Widgets`, `Svg`, `Network`, `Test`), `cmake`, and a C++20 compiler (`g++` or `clang++`)
- Wayland capture utilities: `grim`, `slurp`, `wl-copy`, `wl-paste`, `hyprctl`, `jq`, and `omarchy`

### Build, Test & Install

```bash
./scripts/install.sh
```

`scripts/install.sh` configures and builds `editor/` in `Release` mode, runs the headless CTest suite, installs `omarchy-decoupage` and `omarchy-decoupage-capture` into `~/.local/bin/`, copies `plugin/` to `~/.config/omarchy/plugins/io.github.wallcrawler78.omarchy-image-decoupage/`, and validates the installed plugin with `omarchy plugin validate`.

Installer options:

- `--prefix <dir>` / `DESTDIR=<dir>`: Stage binaries to a custom prefix (default `~/.local`).
- `--plugin-dir <dir>`: Override the plugin installation directory.
- `--enable`: Automatically run `omarchy plugin enable io.github.wallcrawler78.omarchy-image-decoupage` after installation.
- `--dry-run`: Print planned commands without modifying target paths.
- `--skip-build` / `--skip-tests`: Reuse existing build or skip CTest.

### Enable the Omarchy Plugin

```bash
omarchy-shell shell rescanPlugins
omarchy plugin enable io.github.wallcrawler78.omarchy-image-decoupage
```

### Optional Global Hyprland Keybinding

Add a non-conflicting launch shortcut (default proposal `SUPER SHIFT, X`, which never conflicts with Omarchy's `Print` or `Super+Ctrl+C` bindings) to `~/.config/hypr/bindings.conf`:

```ini
bindd = SUPER SHIFT, X, Omarchy Image Decoupage, exec, ~/.local/bin/omarchy-decoupage-capture default
```

You can also customize the Hyprland key chord, default capture mode (`region`, `window`, `fullscreen`, `scroll`, `clipboard`), and global shortcut action (**Run Default Capture** vs. **Open Capture Menu**) inside **Settings (`Ctrl+,`)**.

---

## AI Omarchy Agent Setup

Omarchy Image Decoupage works with both zero-config Omarchy agents/models and optional direct API keys:

1. **Omarchy Signed-In Agents (Zero Extra API Keys):**
   - `ProviderRegistry` runs `omarchy agent account list --json` and inspects `PATH` for `agy`, `claude`, `codex`, and `grok`.
   - `agy` runs **Auto-Slice** and **Raster Chunk Fill** (via its Nano Banana image tool inside an isolated `/tmp` job directory).
   - `claude` and `codex` run strictly read-only to synthesize **Auto-Slice** JSON proposals and crisp resolution-independent **UI-SVG** fills.
2. **Local / Tailnet Omarchy Models:**
   - Discovered automatically via `omarchy models status --json`. Running vision/image/text recipes appear in **Settings → AI Agents & Models**.
3. **Optional Direct API Keys:**
   - Configure `GEMINI_API_KEY` (`gemini-nano-banana-3` for raster fills, `gemini-4-hydrogen` for Auto-Slice), `OPENAI_API_KEY` (`gpt-image-1`), or `OPENROUTER_API_KEY` via environment variables or **Settings → AI Agents & Models**.
   - Keys entered in Settings are stored exclusively in `~/.config/omarchy-decoupage/secrets.json` with `0600` permissions and are never written to `config.json`, exports, or logs.

---

## CLI Usage

```bash
# Editor binary
omarchy-decoupage [<image.png> | <session.decoupage> | --open-dialog | --clipboard | --settings]

# Capture bridge helper
omarchy-decoupage-capture <default|region|window|fullscreen|scroll|clipboard|open|settings|session> [arg]
```

---

## Default Keyboard Shortcuts

All editor shortcuts are editable in **Settings (`Ctrl+,`) → Keybindings** with built-in collision detection against internal bindings and reserved Omarchy/Hyprland shortcuts (`Print`, `Super+...`).

### Layers & Slice Planning

| Shortcut | Action |
|---|---|
| `Tab` | Toggle Chunks / Markup layer |
| `H` | Horizontal Slice (or re-split chunk) |
| `V` | Vertical Slice (or re-split chunk) |
| `T` | Toggle Cull / Stop-at-Path cut mode |
| `X` | Slice Segment Eraser (`Shift+Click` / double-click removes full line) |
| `Return` | Apply Planned Slices |

### Chunk Operations

| Shortcut | Action |
|---|---|
| `M` | Select / Move Tool |
| `Up` / `Down` / `Left` / `Right` | Magnetic Slide & Leap |
| `Shift+Arrow` | Swap Chunk with Adjacent Neighbor |
| `Ctrl+Arrow` | Nudge Chunk (configurable step, default `8px`) |
| `Ctrl+Alt+Arrow` | Fine Nudge (`1px`) |
| `G` | Toggle Ghost Chunk (allow overlap) |
| `P` | Toggle Pin Wall |
| `S` | Stage Chunk to Tray |
| `D` | Duplicate Chunk |
| `Delete` / `Backspace` | Delete Chunk to Hole |
| `A` | Cycle Edge Alignment |
| `W` | Weld Touching Rectangular Chunks |
| `B` | Ripple Band Tool |
| `R` | Reset Chunk Position |
| `O` | Toggle Original-Position Diff Outlines |
| `[` / `]` | Decrease / Increase Chunk Opacity |
| `Ctrl+G` | Group / Ungroup Selected Chunks |

### AI & Variants

| Shortcut | Action |
|---|---|
| `F` | AI Fill / Prompt Chunk |
| `Ctrl+Shift+A` | AI Auto-Slice |
| `,` / `.` | Previous / Next AI Variant |

### Markup Layer

| Shortcut | Action |
|---|---|
| `0` | Markup Select / Move |
| `1` | Pencil |
| `2` | Arrow |
| `3` | Rectangle |
| `4` | Ellipse |
| `5` | Line |
| `6` | Text |
| `7` | Callout Badge (`1`, `2`, `3`…) |
| `8` | Markup Eraser |

### Session, Revisions, View & Export

| Shortcut | Action |
|---|---|
| `Ctrl+Z` / `Ctrl+Shift+Z` | Undo / Redo |
| `Ctrl+S` | Save Session |
| `Ctrl+Shift+S` | Snapshot Layout Revision |
| `Alt+[` / `Alt+]` | Previous / Next Layout Revision |
| `Ctrl+C` | Copy Assembled Image |
| `Ctrl+E` | Quick Export PNG |
| `Ctrl+Shift+E` | Export As... |
| `Ctrl+=` / `Ctrl+-` | Zoom In / Out |
| `Ctrl+0` / `Ctrl+1` | Zoom to Fit / Zoom to 100% |
| `Ctrl+,` | Open Settings |

---

## Development & Verification

```bash
# Build & run all 10 headless CTest suites
cmake -S editor -B editor/build -DCMAKE_BUILD_TYPE=Release
cmake --build editor/build -j
ctest --test-dir editor/build --output-on-failure

# Validate Omarchy plugin manifest & files
omarchy plugin validate plugin/
```
