#pragma once

#include <stdint.h>

#define LGFX_USE_V1
#include <LovyanGFX.hpp>

#include "strokes.hpp"

const int CANVAS_W = 480;
const int CANVAS_H = 320;

// Room for about 20k segments, near enough 400kB of PSRAM
const int MAX_EVENTS = 20000;

// Owned by whoever set up the display
extern LGFX_Sprite canvas;

/* Graphics State */
extern int size_index;
extern bool is_eraser;
extern uint16_t current_color;
extern uint16_t bg_color;
extern bool is_light_mode;

int getBrushSize();
uint16_t hsv_to_rgb565(float h, float s, float v);

void drawStroke(LGFX_Sprite& dst, int x0, int y0, int x1, int y1, int r, uint16_t c);
void swapPalette(uint16_t a, uint16_t b);

/* Canvas Packing */
int rleEncode(const uint16_t* src, int pixels, uint8_t* out, int cap);
bool rleDecode(const uint8_t* in, int len, uint16_t* dst, int pixels);

void syncBaseline();
void eventBounds(const StrokeEvent& e, int& l, int& t, int& r, int& b);

/* Stroke Log */
extern StrokeEvent* strokeLog;
extern int logCount;

bool logInit();
void applyEvent(const StrokeEvent& e);
uint16_t undoLastStroke(uint16_t dev);
bool undoStroke(uint16_t dev, uint16_t stroke);
void clearCanvas();
