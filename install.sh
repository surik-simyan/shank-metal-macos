#!/bin/bash
set -euo pipefail

ROOT="$(cd "$(dirname "$0")" && pwd)"
CREATE_APPS=0
for arg in "$@"; do
    case "$arg" in
        --apps) CREATE_APPS=1 ;;
        -h|--help)
            cat <<'EOF'
Usage: ./install.sh [--apps]

Builds Shank 1 and/or Shank 2 Metal compatibility layers from your local Steam install.
Options:
  --apps    Also generate clickable Shank.app and Shank 2.app bundles in the repo folder.
EOF
            exit 0
            ;;
        *)
            echo "Unknown option: $arg" >&2
            exit 1
            ;;
    esac
done

if [ "$(uname -s)" != "Darwin" ]; then
    echo "ERROR: This project requires macOS." >&2
    exit 1
fi

if ! command -v clang++ >/dev/null 2>&1; then
    echo "ERROR: clang++ not found. Install Xcode Command Line Tools with: xcode-select --install" >&2
    exit 1
fi

if [ "$(uname -m)" = "arm64" ] && [ ! -f /Library/Apple/usr/share/rosetta/rosetta ] && ! pgrep -q oahd; then
    echo "ERROR: Rosetta 2 is required on Apple Silicon." >&2
    echo "Install it with: softwareupdate --install-rosetta --agree-to-license" >&2
    exit 1
fi

STEAM_DIR="${STEAM_DIR:-$HOME/Library/Application Support/Steam}"
STEAM_HELPER_LIB="${STEAM_HELPER_LIB:-$STEAM_DIR/Steam.AppBundle/Steam/Contents/MacOS/Frameworks/Steam Helper.app/Contents/MacOS/libsteam_api.dylib}"
if [ ! -f "$STEAM_HELPER_LIB" ]; then
    echo "ERROR: Could not find Steam client's universal libsteam_api.dylib at:" >&2
    echo "  $STEAM_HELPER_LIB" >&2
    echo "Launch Steam once or set STEAM_DIR=/path/to/Steam." >&2
    exit 1
fi

find_steam_game() {
    local rel="$1"
    if [ -d "$STEAM_DIR/steamapps/common/$rel" ]; then
        printf '%s\n' "$STEAM_DIR/steamapps/common/$rel"
        return 0
    fi
    local vdf="$STEAM_DIR/steamapps/libraryfolders.vdf"
    if [ -f "$vdf" ]; then
        while IFS= read -r libpath; do
            if [ -d "$libpath/steamapps/common/$rel" ]; then
                printf '%s\n' "$libpath/steamapps/common/$rel"
                return 0
            fi
        done < <(awk -F'"' '/"path"/{print $4}' "$vdf")
    fi
    return 1
}

SHANK1_DIR="${SHANK1_DIR:-$(find_steam_game "Shank" || true)}"
SHANK2_DIR="${SHANK2_DIR:-$(find_steam_game "Shank 2" || true)}"

has_x86_64() {
    local lib="$1"
    [ -f "$lib" ] && lipo -archs "$lib" 2>/dev/null | grep -qw "x86_64"
}

find_x86_64_sdl2() {
    local candidates=()
    if [ -n "${SDL2_DYLIB:-}" ]; then candidates+=("$SDL2_DYLIB"); fi
    if [ -n "$SHANK2_DIR" ]; then candidates+=("$SHANK2_DIR/shank2.app/Contents/MacOS/osx/libSDL2-2.0.0.dylib"); fi
    candidates+=(
        "/usr/local/opt/sdl2/lib/libSDL2-2.0.0.dylib"
        "/usr/local/lib/libSDL2-2.0.0.dylib"
        "/Library/Frameworks/SDL2.framework/SDL2"
        "$HOME/Library/Frameworks/SDL2.framework/SDL2"
    )
    for c in "${candidates[@]}"; do
        if has_x86_64 "$c"; then
            printf '%s\n' "$c"
            return 0
        fi
    done
    return 1
}

SDL2_X86_64="$(find_x86_64_sdl2 || true)"

BUILT_SHANK1=0
BUILT_SHANK2=0

if [ -n "$SHANK2_DIR" ] && [ -d "$SHANK2_DIR/shank2.app" ]; then
    echo "=== Building Shank 2 Metal ==="
    make -C "$ROOT/shank2" all \
        STEAM_DIR="$STEAM_DIR" \
        SHANK2_DIR="$SHANK2_DIR" \
        STEAM_HELPER_LIB="$STEAM_HELPER_LIB"
    make -C "$ROOT/shank2" test
    BUILT_SHANK2=1
else
    echo "Note: Shank 2 not found in Steam library; skipping Shank 2."
fi

if [ -n "$SHANK1_DIR" ] && [ -d "$SHANK1_DIR/Shank.app" ]; then
    if [ -z "$SDL2_X86_64" ]; then
        echo "ERROR: Shank 1 needs an x86_64-capable SDL2 dylib (universal or Intel)." >&2
        echo "Since Shank 2 was not found, install SDL2.framework from libsdl.org into /Library/Frameworks/SDL2.framework" >&2
        echo "or pass SDL2_DYLIB=/path/to/x86_64/libSDL2-2.0.0.dylib." >&2
        exit 1
    fi
    echo "=== Building Shank 1 Metal ==="
    make -C "$ROOT/shank1" all \
        STEAM_DIR="$STEAM_DIR" \
        SHANK1_DIR="$SHANK1_DIR" \
        STEAM_HELPER_LIB="$STEAM_HELPER_LIB" \
        SDL2_DYLIB="$SDL2_X86_64"
    SHANK1_GAME_DIR="$SHANK1_DIR" make -C "$ROOT/shank1" test_runtime
    BUILT_SHANK1=1
else
    echo "Note: Shank 1 not found in Steam library; skipping Shank 1."
fi

if [ "$BUILT_SHANK1" -eq 0 ] && [ "$BUILT_SHANK2" -eq 0 ]; then
    echo "ERROR: Neither Shank nor Shank 2 was found under $STEAM_DIR." >&2
    exit 1
fi

create_app_bundle() {
    local app_path="$1"
    local name="$2"
    local disp="$3"
    local bid="$4"
    local exec_name="$5"
    local icon_src="$6"
    local icon_name="$7"
    local sig="$8"
    local hidpi="$9"
    local script_path="${10}"

    rm -rf "$app_path"
    mkdir -p "$app_path/Contents/MacOS" "$app_path/Contents/Resources"
    printf 'APPL%s' "$sig" > "$app_path/Contents/PkgInfo"
    if [ -f "$icon_src" ]; then
        cp "$icon_src" "$app_path/Contents/Resources/$icon_name"
    fi
    cat > "$app_path/Contents/Info.plist" <<EOF
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
	<key>CFBundleDevelopmentRegion</key>
	<string>en</string>
	<key>CFBundleDisplayName</key>
	<string>$disp</string>
	<key>CFBundleExecutable</key>
	<string>$exec_name</string>
	<key>CFBundleIconFile</key>
	<string>$icon_name</string>
	<key>CFBundleIdentifier</key>
	<string>$bid</string>
	<key>CFBundleInfoDictionaryVersion</key>
	<string>6.0</string>
	<key>CFBundleName</key>
	<string>$name</string>
	<key>CFBundlePackageType</key>
	<string>APPL</string>
	<key>CFBundleShortVersionString</key>
	<string>1.0</string>
	<key>CFBundleSignature</key>
	<string>$sig</string>
	<key>CFBundleVersion</key>
	<string>1</string>
	<key>NSHighResolutionCapable</key>
	<$hidpi/>
</dict>
</plist>
EOF
    clang -arch x86_64 -O2 -Wall -Wextra -x c - -o "$app_path/Contents/MacOS/$exec_name" <<EOF
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
int main(int argc, char** argv) {
    const char* script = "$script_path";
    if (!isatty(STDOUT_FILENO)) {
        int fd = open("/tmp/${exec_name}_metal.log", O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (fd >= 0) { dup2(fd, STDOUT_FILENO); dup2(fd, STDERR_FILENO); close(fd); }
    }
    char** args = (char**)calloc((size_t)argc + 2, sizeof(char*));
    int n = 0;
    args[n++] = (char*)"/bin/bash";
    args[n++] = (char*)script;
    for (int i = 1; i < argc; ++i) {
        if (strncmp(argv[i], "-psn_", 5) == 0) continue;
        args[n++] = argv[i];
    }
    args[n] = NULL;
    execv("/bin/bash", args);
    perror("execv");
    return 1;
}
EOF
    codesign -f -s - "$app_path" >/dev/null
    echo "Created clickable app bundle: $app_path"
}

if [ "$CREATE_APPS" -eq 1 ]; then
    echo ""
    if [ "$BUILT_SHANK1" -eq 1 ]; then
        create_app_bundle "$ROOT/Shank.app" "Shank" "Shank" "com.local.Shank1Metal" "Shank" \
            "$SHANK1_DIR/Shank.app/Contents/Resources/shank.icns" "shank.icns" "Shnk" "true" \
            "$ROOT/shank1/run_shank1_metal.sh"
    fi
    if [ "$BUILT_SHANK2" -eq 1 ]; then
        create_app_bundle "$ROOT/Shank 2.app" "Shank 2" "Shank 2" "com.local.Shank2Metal" "Shank2" \
            "$SHANK2_DIR/shank2.app/Contents/Resources/Shank2.icns" "Shank2.icns" "EETS" "false" \
            "$ROOT/shank2/run_shank2_metal.sh"
    fi
fi

echo ""
echo "============================================================"
echo "Setup complete! To launch directly from Steam's Play button:"
if [ "$BUILT_SHANK1" -eq 1 ]; then
    echo "  Shank   (Properties -> Launch Options):"
    echo "    \"$ROOT/shank1/run_shank1_metal.sh\" # %command%"
fi
if [ "$BUILT_SHANK2" -eq 1 ]; then
    echo "  Shank 2 (Properties -> Launch Options):"
    echo "    \"$ROOT/shank2/run_shank2_metal.sh\" # %command%"
fi
echo ""
echo "Or run from Terminal:"
[ "$BUILT_SHANK1" -eq 1 ] && echo "  $ROOT/shank1/run_shank1_metal.sh"
[ "$BUILT_SHANK2" -eq 1 ] && echo "  $ROOT/shank2/run_shank2_metal.sh"
echo "============================================================"
