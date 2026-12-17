#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "$SCRIPT_DIR/.." && pwd)"

PLUGIN_ID="io.github.wallcrawler78.omarchy-image-decoupage"
DESTDIR="${DESTDIR:-}"
PREFIX="${PREFIX:-$HOME/.local}"
PLUGIN_DIR="${XDG_CONFIG_HOME:-$HOME/.config}/omarchy/plugins/$PLUGIN_ID"
BUILD_TYPE="Release"
BUILD_DIR="$REPO_ROOT/editor/build"
SKIP_BUILD=0
SKIP_TESTS=0
DRY_RUN=0
ENABLE_PLUGIN=0

usage() {
    cat <<EOF
Usage: scripts/install.sh [options]

Build Omarchy Image Decoupage, run tests, install binaries and the Omarchy shell
plugin, and validate the installed plugin folder.

Options:
  --prefix <dir>       Install prefix for binaries (default: ~/.local)
  --plugin-dir <dir>   Target plugin directory (default: ~/.config/omarchy/plugins/$PLUGIN_ID)
  --build-type <type>  CMake build type (default: Release)
  --build-dir <dir>    CMake build directory (default: editor/build)
  --skip-build         Reuse existing built binary without re-running CMake
  --skip-tests         Skip running the headless CTest suite
  --enable             Enable the plugin in Omarchy after installation
  --dry-run            Print planned install actions without modifying target paths
  -h, --help           Show this help message
EOF
}

die() {
    printf 'install.sh: %s\n' "$*" >&2
    exit 1
}

while [[ $# -gt 0 ]]; do
    case "$1" in
        --prefix)
            [[ $# -ge 2 ]] || die "--prefix requires a directory argument"
            PREFIX="$2"
            shift 2
            ;;
        --plugin-dir)
            [[ $# -ge 2 ]] || die "--plugin-dir requires a directory argument"
            PLUGIN_DIR="$2"
            shift 2
            ;;
        --build-type)
            [[ $# -ge 2 ]] || die "--build-type requires a value"
            BUILD_TYPE="$2"
            shift 2
            ;;
        --build-dir)
            [[ $# -ge 2 ]] || die "--build-dir requires a directory argument"
            BUILD_DIR="$2"
            shift 2
            ;;
        --skip-build)
            SKIP_BUILD=1
            shift
            ;;
        --skip-tests)
            SKIP_TESTS=1
            shift
            ;;
        --enable)
            ENABLE_PLUGIN=1
            shift
            ;;
        --dry-run)
            DRY_RUN=1
            shift
            ;;
        -h|--help)
            usage
            exit 0
            ;;
        *)
            usage >&2
            die "unknown option: $1"
            ;;
    esac
done

[[ -n "$PLUGIN_DIR" && "$PLUGIN_DIR" != "/" ]] || die "refusing unsafe --plugin-dir: '$PLUGIN_DIR'"
[[ -n "$PREFIX" && "$PREFIX" != "/" ]] || die "refusing unsafe --prefix: '$PREFIX'"

TARGET_PREFIX="${DESTDIR}${PREFIX}"
TARGET_PLUGIN_DIR="${DESTDIR}${PLUGIN_DIR}"
BIN_DIR="$TARGET_PREFIX/bin"
EDITOR_BIN="$BUILD_DIR/omarchy-decoupage"
CAPTURE_SRC="$REPO_ROOT/bin/omarchy-decoupage-capture"
PLUGIN_SRC="$REPO_ROOT/plugin"
DESKTOP_SRC="$REPO_ROOT/assets/omarchy-decoupage.desktop"
APP_ICON_SRC="$REPO_ROOT/assets/omarchy-decoupage.svg"
DESKTOP_DIR="$TARGET_PREFIX/share/applications"
ICON_DIR="$TARGET_PREFIX/share/icons/hicolor/scalable/apps"

[[ -f "$CAPTURE_SRC" ]] || die "missing capture helper: $CAPTURE_SRC"
[[ -d "$PLUGIN_SRC" ]] || die "missing plugin directory: $PLUGIN_SRC"

if [[ "$SKIP_BUILD" -eq 0 ]]; then
    if [[ "$DRY_RUN" -eq 1 ]]; then
        printf '[dry-run] cmake -S %q -B %q -DCMAKE_BUILD_TYPE=%q\n' "$REPO_ROOT/editor" "$BUILD_DIR" "$BUILD_TYPE"
        printf '[dry-run] cmake --build %q -j\n' "$BUILD_DIR"
    else
        printf '==> Configuring & building omarchy-decoupage (%s)...\n' "$BUILD_TYPE"
        cmake -S "$REPO_ROOT/editor" -B "$BUILD_DIR" -DCMAKE_BUILD_TYPE="$BUILD_TYPE"
        cmake --build "$BUILD_DIR" -j
    fi
fi

if [[ "$SKIP_TESTS" -eq 0 ]]; then
    if [[ "$DRY_RUN" -eq 1 ]]; then
        printf '[dry-run] ctest --test-dir %q --output-on-failure\n' "$BUILD_DIR"
    else
        printf '==> Running CTest suite...\n'
        ctest --test-dir "$BUILD_DIR" --output-on-failure
    fi
fi

if command -v omarchy >/dev/null 2>&1; then
    printf '==> Validating source plugin directory...\n'
    omarchy plugin validate "$PLUGIN_SRC"
fi

if [[ "$DRY_RUN" -eq 1 ]]; then
    printf '[dry-run] install -Dm755 %q %q\n' "$EDITOR_BIN" "$BIN_DIR/omarchy-decoupage"
    printf '[dry-run] install -Dm755 %q %q\n' "$CAPTURE_SRC" "$BIN_DIR/omarchy-decoupage-capture"
    printf '[dry-run] install -Dm644 %q %q\n' "$APP_ICON_SRC" "$ICON_DIR/omarchy-decoupage.svg"
    printf '[dry-run] install -Dm644 %q %q\n' "$DESKTOP_SRC" "$DESKTOP_DIR/omarchy-decoupage.desktop"
    printf '[dry-run] copy plugin files from %q -> %q\n' "$PLUGIN_SRC" "$TARGET_PLUGIN_DIR"
    if command -v omarchy >/dev/null 2>&1; then
        printf '[dry-run] omarchy plugin validate %q\n' "$TARGET_PLUGIN_DIR"
    fi
    if [[ "$ENABLE_PLUGIN" -eq 1 ]]; then
        printf '[dry-run] omarchy-shell shell rescanPlugins\n'
        printf '[dry-run] omarchy plugin enable %q\n' "$PLUGIN_ID"
    fi
else
    [[ -x "$EDITOR_BIN" ]] || die "built editor binary not found at $EDITOR_BIN"

    printf '==> Installing binaries to %s...\n' "$BIN_DIR"
    install -Dm755 "$EDITOR_BIN" "$BIN_DIR/omarchy-decoupage"
    install -Dm755 "$CAPTURE_SRC" "$BIN_DIR/omarchy-decoupage-capture"

    if [[ -f "$APP_ICON_SRC" && -f "$DESKTOP_SRC" ]]; then
        printf '==> Installing desktop launcher & dock icon to %s...\n' "$TARGET_PREFIX/share"
        install -Dm644 "$APP_ICON_SRC" "$ICON_DIR/omarchy-decoupage.svg"
        mkdir -p "$DESKTOP_DIR"
        sed -e "s|^Exec=omarchy-decoupage |Exec=$PREFIX/bin/omarchy-decoupage |" \
            -e "s|^Exec=omarchy-decoupage-capture |Exec=$PREFIX/bin/omarchy-decoupage-capture |" \
            "$DESKTOP_SRC" > "$DESKTOP_DIR/omarchy-decoupage.desktop"
        chmod 644 "$DESKTOP_DIR/omarchy-decoupage.desktop"
        if [[ -z "$DESTDIR" ]] && command -v update-desktop-database >/dev/null 2>&1; then
            update-desktop-database "$DESKTOP_DIR" >/dev/null 2>&1 || true
        fi
    fi

    printf '==> Installing Omarchy shell plugin to %s...\n' "$TARGET_PLUGIN_DIR"
    rm -rf "$TARGET_PLUGIN_DIR"
    mkdir -p "$TARGET_PLUGIN_DIR/icons"
    install -Dm644 "$PLUGIN_SRC/manifest.json" "$TARGET_PLUGIN_DIR/manifest.json"
    install -Dm644 "$PLUGIN_SRC/Panel.qml" "$TARGET_PLUGIN_DIR/Panel.qml"
    install -Dm644 "$PLUGIN_SRC/icons/decoupage.svg" "$TARGET_PLUGIN_DIR/icons/decoupage.svg"

    if command -v omarchy >/dev/null 2>&1; then
        printf '==> Validating installed plugin...\n'
        omarchy plugin validate "$TARGET_PLUGIN_DIR"
        if command -v omarchy-shell >/dev/null 2>&1; then
            printf '==> Rescanning Omarchy shell plugins...\n'
            omarchy-shell shell rescanPlugins >/dev/null 2>&1 || true
        fi
        if [[ "$ENABLE_PLUGIN" -eq 1 ]]; then
            printf '==> Enabling plugin %s...\n' "$PLUGIN_ID"
            omarchy plugin enable "$PLUGIN_ID"
        fi
    else
        printf 'Note: omarchy CLI not found; skipped omarchy plugin validate.\n'
    fi
fi

CAPTURE_BIND_CMD="$PREFIX/bin/omarchy-decoupage-capture default"
if [[ "$PREFIX" == "$HOME/.local" ]]; then
    CAPTURE_BIND_CMD="~/.local/bin/omarchy-decoupage-capture default"
fi

cat <<EOF

Installation complete!
  Editor binary : $BIN_DIR/omarchy-decoupage
  Capture bridge: $BIN_DIR/omarchy-decoupage-capture
  Desktop entry : $DESKTOP_DIR/omarchy-decoupage.desktop
  Plugin folder : $TARGET_PLUGIN_DIR

Next steps:
EOF

if [[ "$ENABLE_PLUGIN" -eq 0 ]]; then
    cat <<EOF
  1. Rescan and enable the Omarchy bar widget & quick-capture panel:
     omarchy-shell shell rescanPlugins
     omarchy plugin enable $PLUGIN_ID

  2. Optional non-conflicting Hyprland global shortcut (in ~/.config/hypr/bindings.conf):
     bindd = SUPER SHIFT, X, Omarchy Image Decoupage, exec, $CAPTURE_BIND_CMD
EOF
else
    cat <<EOF
  1. Optional non-conflicting Hyprland global shortcut (in ~/.config/hypr/bindings.conf):
     bindd = SUPER SHIFT, X, Omarchy Image Decoupage, exec, $CAPTURE_BIND_CMD
EOF
fi

if [[ ":$PATH:" != *":$BIN_DIR:"* ]]; then
    printf '\n  Note: %s is not currently in your PATH.\n' "$BIN_DIR"
fi
