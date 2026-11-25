#!/bin/bash
set -euo pipefail

DIR="$(cd "$(dirname "$0")" && pwd)"
unset DYLD_INSERT_LIBRARIES
if [[ "${1:-}" == *"/Shank.app"* ]]; then
    shift
fi

STEAM_DIR="${STEAM_DIR:-$HOME/Library/Application Support/Steam}"

if [ -z "${SHANK1_GAME_DIR:-}" ]; then
    if [ -d "$STEAM_DIR/steamapps/common/Shank/Shank.app" ]; then
        SHANK1_GAME_DIR="$STEAM_DIR/steamapps/common/Shank"
    elif [ -f "$STEAM_DIR/steamapps/libraryfolders.vdf" ]; then
        while IFS= read -r libpath; do
            if [ -d "$libpath/steamapps/common/Shank/Shank.app" ]; then
                SHANK1_GAME_DIR="$libpath/steamapps/common/Shank"
                break
            fi
        done < <(awk -F'"' '/"path"/{print $4}' "$STEAM_DIR/steamapps/libraryfolders.vdf")
    fi
fi

export SHANK1_GAME_DIR="${SHANK1_GAME_DIR:-$STEAM_DIR/steamapps/common/Shank}"
export SteamAppId=6120
export SteamGameId=6120
export DYLD_LIBRARY_PATH="$DIR/build:${DYLD_LIBRARY_PATH:-}"
exec "$DIR/build/shank1_metal" "$@"
