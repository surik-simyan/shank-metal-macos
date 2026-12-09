#!/bin/bash
set -euo pipefail

PROJECT_DIR="$(cd "$(dirname "$0")" && pwd)"
if [[ "${1:-}" == *"/shank2.app"* ]] || [[ "${1:-}" == *"/Shank2.app"* ]] || [[ "${1:-}" == *"/Shank 2.app"* ]]; then
    shift
fi

STEAM_DIR="${STEAM_DIR:-$HOME/Library/Application Support/Steam}"

if [ -z "${SHANK2_GAME_DIR:-}" ]; then
    if [ -d "$STEAM_DIR/steamapps/common/Shank 2/shank2.app" ]; then
        SHANK2_GAME_DIR="$STEAM_DIR/steamapps/common/Shank 2"
    elif [ -f "$STEAM_DIR/steamapps/libraryfolders.vdf" ]; then
        while IFS= read -r libpath; do
            if [ -d "$libpath/steamapps/common/Shank 2/shank2.app" ]; then
                SHANK2_GAME_DIR="$libpath/steamapps/common/Shank 2"
                break
            fi
        done < <(awk -F'"' '/"path"/{print $4}' "$STEAM_DIR/steamapps/libraryfolders.vdf")
    fi
fi

SHANK2_GAME_DIR="${SHANK2_GAME_DIR:-$STEAM_DIR/steamapps/common/Shank 2}"
APP_MACOS="$SHANK2_GAME_DIR/shank2.app/Contents/MacOS"
GFX_INI="$HOME/Library/Klei/Shank2/users/graphics.ini"

if [ ! -f "$GFX_INI" ]; then
    mkdir -p "$(dirname "$GFX_INI")"
    cat > "$GFX_INI" <<'EOF'
[Settings]
Monitor=0
Width=1920
Height=1080
AspectRatio=16:9
Fullscreen=1
Bloom=1
Displacement=1
EOF
fi

cd "$APP_MACOS"
export SteamAppId=102840
export DYLD_LIBRARY_PATH="$PROJECT_DIR/build"
export DYLD_INSERT_LIBRARIES="$PROJECT_DIR/build/libshank2_metal.dylib"
exec ./shank2 "$@"
