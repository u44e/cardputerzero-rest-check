#!/usr/bin/env bash
# build-emu.sh — build rest_check as a .dylib for the cardputer-emu desktop emulator.
#
#   ./build-emu.sh           # build only
#   ./build-emu.sh --shot    # build + headless screenshot -> build-emu/shot.bmp
#   ./build-emu.sh --run     # build + launch interactive emulator window
#
# Compiles lv_sdl_keyboard.c into the .so so the emulator's real SDL keyboard
# (full keys incl. arrows/ESC) binds at dlopen. Requires the cardputer-emu tree
# (set EMU_DIR; default ~/cardputer-zero/emulator).
set -euo pipefail
APP="$(cd "$(dirname "$0")" && pwd)"
EMU="${EMU_DIR:-$HOME/cardputer-zero/emulator}"
EMUBIN="$EMU/build/cardputer-emu"
OUT="$APP/build-emu"
DYLIB="$OUT/librest_check.dylib"
mkdir -p "$OUT"

if [ ! -d "$EMU" ]; then
  echo "ERROR: emulator tree not found at $EMU"
  echo "  set EMU_DIR=/path/to/cardputer-zero/emulator and retry."
  exit 1
fi

INC_COMPAT=()
[ -f "$EMU/src/emu_compat.h" ] && INC_COMPAT=(-include "$EMU/src/emu_compat.h")

clang -dynamiclib -O2 -std=gnu11 -arch arm64 -fPIC \
  -DLV_CONF_INCLUDE_SIMPLE -DLV_LVGL_H_INCLUDE_SIMPLE -DAPP_EMU -DRESTCHECK_TEST_HOOKS \
  "${INC_COMPAT[@]}" \
  -I "$EMU" -I "$EMU/lib" -I "$EMU/lib/lvgl" -I "$APP/emu" -I "$APP/third_party" \
  $(pkg-config --cflags sdl2) $(pkg-config --cflags libcurl) \
  "$APP/src/main.c" "$APP/src/http.c" "$APP/src/jsonfmt.c" "$APP/src/store.c" \
  "$APP/third_party/cJSON.c" \
  "$EMU/lib/lvgl/src/drivers/sdl/lv_sdl_keyboard.c" \
  $(pkg-config --libs libcurl) \
  -undefined dynamic_lookup -lpthread -lm \
  -o "$DYLIB"

echo "built: $DYLIB"
nm -gU "$DYLIB" 2>/dev/null | grep -q lv_sdl_keyboard_create \
  && echo "ok: lv_sdl_keyboard_create exported (real keyboard)" \
  || echo "WARN: keyboard sym missing"

case "${1:-}" in
  --shot)
    echo "headless screenshot -> $OUT/shot.bmp"
    SDL_VIDEODRIVER=dummy EMU_SHOT="$OUT/shot.bmp" EMU_SHOT_MS=1200 EMU_SHOT_QUIT=1 \
      "$EMUBIN" "$DYLIB" || true
    ls -la "$OUT/shot.bmp" 2>/dev/null || echo "(no screenshot produced)"
    ;;
  --run)
    echo "launching interactive emulator (close window to exit)"
    "$EMUBIN" "$DYLIB"
    ;;
  *)
    echo "run interactively:  $EMUBIN $DYLIB"
    ;;
esac
