#!/usr/bin/env bash
# Builds and runs the canvas tests on a PC. No board, no ESP-IDF.
set -e

HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$HERE/../.."
LGFX="$ROOT/components/LovyanGFX/src"
OUT="$HERE/build"

mkdir -p "$OUT"

# LGFX_LINUX_FB drops LovyanGFX onto its framebuffer backend. Nothing ever
# opens /dev/fb0 because the sprite is built without a device behind it.
g++ -std=gnu++17 -O1 -g -Wall \
    -DLGFX_LINUX_FB \
    -I"$LGFX" -I"$ROOT/main" -I"$HERE/shim" \
    -include esp_heap_caps.h \
    "$HERE/test_canvas.cpp" \
    "$ROOT/main/canvas.cpp" \
    "$LGFX"/lgfx/v1/LGFXBase.cpp \
    "$LGFX"/lgfx/v1/LGFX_Sprite.cpp \
    "$LGFX"/lgfx/v1/lgfx_fonts.cpp \
    "$LGFX"/lgfx/v1/misc/*.cpp \
    "$LGFX"/lgfx/v1/panel/Panel_FrameBufferBase.cpp \
    "$LGFX"/lgfx/v1/panel/Panel_Device.cpp \
    "$LGFX"/lgfx/v1/platforms/framebuffer/common.cpp \
    "$LGFX"/lgfx/Fonts/efont/*.c \
    "$LGFX"/lgfx/Fonts/IPA/*.c \
    "$LGFX"/lgfx/utility/*.c \
    -lpthread \
    -o "$OUT/test_canvas"

"$OUT/test_canvas"
