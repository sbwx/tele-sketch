#include <stdlib.h>
#include <string.h>
#include "esp_heap_caps.h"

#include "canvas.hpp"

/* Graphics State */
int size_index = 1;
bool is_eraser = false;
uint16_t current_color = TFT_BLACK;
uint16_t bg_color = TFT_WHITE;
bool is_light_mode = false;

int BRUSH_SIZES[]  = {2, 4, 8};
int ERASER_SIZES[] = {6, 12, 24};

int getBrushSize() {
    if (is_eraser) return ERASER_SIZES[size_index];
    else return BRUSH_SIZES[size_index];
}

/* Colour math */
uint16_t hsv_to_rgb565(float h, float s, float v) {
    float r, g, b;
    int i = (int)(h / 60.0);
    float f = (h / 60.0) - i;
    float p = v * (1.0 - s);
    float q = v * (1.0 - s * f);
    float t = v * (1.0 - s * (1.0 - f));

    switch(i % 6) {
        case 0: r = v; g = t; b = p; break;
        case 1: r = q; g = v; b = p; break;
        case 2: r = p; g = v; b = t; break;
        case 3: r = p; g = q; b = v; break;
        case 4: r = t; g = p; b = v; break;
        case 5: r = v; g = p; b = q; break;
        default: r=1; g=1; b=1; break;
    }
    return lgfx::color565((uint8_t)(r*255), (uint8_t)(g*255), (uint8_t)(b*255));
}

/* Painting */
// Stamp down the whole segment, a fast flick used to skip pixels
void drawStroke(LGFX_Sprite& dst, int x0, int y0, int x1, int y1, int r, uint16_t c) {
    int dx = x1 - x0;
    int dy = y1 - y0;
    int span = abs(dx) > abs(dy) ? abs(dx) : abs(dy);

    int steps = span / r;   // circles still overlap at this spacing
    if (steps < 1) steps = 1;

    for (int i = 0; i <= steps; i++) {
        dst.fillCircle(x0 + (dx * i) / steps, y0 + (dy * i) / steps, r, c);
    }
}

// Flip the paper and the plain ink over, coloured strokes stay put
void swapPalette(uint16_t a, uint16_t b) {
    uint16_t* buf = (uint16_t*)canvas.getBuffer();
    if (!buf) return;

    // The sprite keeps 565 byte swapped, so find out what these two look
    // like in memory rather than assuming
    uint16_t keep = buf[0];
    canvas.drawPixel(0, 0, a); uint16_t raw_a = buf[0];
    canvas.drawPixel(0, 0, b); uint16_t raw_b = buf[0];
    buf[0] = keep;

    for (int i = 0; i < CANVAS_W * CANVAS_H; i++) {
        if      (buf[i] == raw_a) buf[i] = raw_b;
        else if (buf[i] == raw_b) buf[i] = raw_a;
    }
}

/* Canvas Packing */
// Runs of (count, value) over the raw sprite words. Line art is nearly all
// paper, so this usually comes out tiny. Caller handles it not fitting.
int rleEncode(const uint16_t* src, int pixels, uint8_t* out, int cap) {
    int used = 0;
    int i = 0;
    while (i < pixels) {
        uint16_t v = src[i];
        int run = 1;
        while (i + run < pixels && src[i + run] == v && run < 65535) run++;
        if (used + 4 > cap) return -1;
        out[used++] = run & 0xff;
        out[used++] = run >> 8;
        out[used++] = v & 0xff;
        out[used++] = v >> 8;
        i += run;
    }
    return used;
}

bool rleDecode(const uint8_t* in, int len, uint16_t* dst, int pixels) {
    int at = 0;
    for (int i = 0; i + 3 < len; i += 4) {
        int run = in[i] | (in[i+1] << 8);
        uint16_t v = in[i+2] | (in[i+3] << 8);
        if (at + run > pixels) return false;
        for (int k = 0; k < run; k++) dst[at++] = v;
    }
    return at == pixels;
}

/* Stroke Log */
// baseline holds the canvas as it was before strokeLog[0], so undo can
// rebuild any patch by restoring from it and replaying what is left.
LGFX_Sprite baseline;
StrokeEvent* strokeLog = nullptr;
int logCount = 0;

struct Box { int l, t, r, b; };

Box eventBox(const StrokeEvent& e) {
    int r = e.size;
    int lo_x = e.x0 < e.x1 ? e.x0 : e.x1;
    int hi_x = e.x0 > e.x1 ? e.x0 : e.x1;
    int lo_y = e.y0 < e.y1 ? e.y0 : e.y1;
    int hi_y = e.y0 > e.y1 ? e.y0 : e.y1;

    Box box;
    box.l = lo_x - r; if (box.l < 0) box.l = 0;
    box.t = lo_y - r; if (box.t < 0) box.t = 0;
    box.r = hi_x + r; if (box.r > CANVAS_W - 1) box.r = CANVAS_W - 1;
    box.b = hi_y + r; if (box.b > CANVAS_H - 1) box.b = CANVAS_H - 1;
    return box;
}

bool overlaps(const Box& a, const Box& b) {
    return !(a.r < b.l || a.l > b.r || a.b < b.t || a.t > b.b);
}

bool logInit() {
    baseline.setColorDepth(16);
    baseline.setPsram(true);
    if (!baseline.createSprite(CANVAS_W, CANVAS_H)) return false;

    strokeLog = (StrokeEvent*)heap_caps_malloc(MAX_EVENTS * sizeof(StrokeEvent),
                                               MALLOC_CAP_SPIRAM);
    if (!strokeLog) return false;

    logCount = 0;
    baseline.fillScreen(bg_color);
    return true;
}

// Copy a patch straight across, both sprites are the same format
void copyPatch(LGFX_Sprite& from, LGFX_Sprite& to, const Box& box) {
    uint16_t* src = (uint16_t*)from.getBuffer();
    uint16_t* dst = (uint16_t*)to.getBuffer();
    int w = box.r - box.l + 1;
    for (int y = box.t; y <= box.b; y++) {
        memcpy(dst + y * CANVAS_W + box.l, src + y * CANVAS_W + box.l, w * 2);
    }
}

// Full log, so fold the oldest quarter into the baseline and shuffle up.
// Anything folded in is past the undo horizon.
void bakeOldest() {
    int bake = MAX_EVENTS / 4;
    for (int i = 0; i < bake; i++) {
        StrokeEvent& e = strokeLog[i];
        drawStroke(baseline, e.x0, e.y0, e.x1, e.y1, e.size, e.colour);
    }
    memmove(strokeLog, strokeLog + bake, (logCount - bake) * sizeof(StrokeEvent));
    logCount -= bake;
}

void clearCanvas() {
    canvas.fillScreen(bg_color);
    baseline.fillScreen(bg_color);
    logCount = 0;
}

void applyEvent(const StrokeEvent& e) {
    if (e.flags & EV_CLEAR) {
        clearCanvas();
        return;
    }

    if (e.flags & EV_UNDO) {
        undoStroke(e.dev, e.stroke);
        return;
    }

    if (e.flags & EV_PALETTE) {
        uint16_t old_bg = bg_color;
        bg_color = e.colour;
        if (old_bg != bg_color) swapPalette(old_bg, bg_color);
        is_light_mode = (bg_color == TFT_BLACK);
        return;
    }

    drawStroke(canvas, e.x0, e.y0, e.x1, e.y1, e.size, e.colour);

    if (!strokeLog) return;
    if (logCount >= MAX_EVENTS) bakeOldest();
    strokeLog[logCount++] = e;
}

// Drop this device's newest stroke, then rebuild the patch it covered.
// Replaying is what keeps a peer's overlapping strokes intact.
uint16_t undoLastStroke(uint16_t dev) {
    if (!strokeLog || logCount == 0) return 0;

    int last = -1;
    for (int i = logCount - 1; i >= 0; i--) {
        if (strokeLog[i].dev == dev) { last = i; break; }
    }
    if (last < 0) return 0;

    uint16_t stroke = strokeLog[last].stroke;
    return undoStroke(dev, stroke) ? stroke : 0;
}

bool undoStroke(uint16_t dev, uint16_t stroke) {
    if (!strokeLog || logCount == 0) return false;

    int first = -1;
    for (int i = 0; i < logCount; i++) {
        if (strokeLog[i].dev == dev && strokeLog[i].stroke == stroke) { first = i; break; }
    }
    if (first < 0) return false;

    Box hole = eventBox(strokeLog[first]);
    for (int i = 0; i < logCount; i++) {
        if (strokeLog[i].dev != dev || strokeLog[i].stroke != stroke) continue;
        Box b = eventBox(strokeLog[i]);
        if (b.l < hole.l) hole.l = b.l;
        if (b.t < hole.t) hole.t = b.t;
        if (b.r > hole.r) hole.r = b.r;
        if (b.b > hole.b) hole.b = b.b;
    }

    int kept = 0;
    for (int i = 0; i < logCount; i++) {
        if (strokeLog[i].dev == dev && strokeLog[i].stroke == stroke) continue;
        strokeLog[kept++] = strokeLog[i];
    }
    logCount = kept;

    copyPatch(baseline, canvas, hole);

    // Clipped, otherwise replaying an old stroke would paint over a newer
    // one everywhere outside the patch
    canvas.setClipRect(hole.l, hole.t, hole.r - hole.l + 1, hole.b - hole.t + 1);
    for (int i = 0; i < logCount; i++) {
        if (overlaps(eventBox(strokeLog[i]), hole)) {
            StrokeEvent& e = strokeLog[i];
            drawStroke(canvas, e.x0, e.y0, e.x1, e.y1, e.size, e.colour);
        }
    }
    canvas.clearClipRect();
    return true;
}

// Loading drops a finished picture straight in, so the baseline has to
// match it and the log starts empty
void syncBaseline() {
    memcpy(baseline.getBuffer(), canvas.getBuffer(), CANVAS_W * CANVAS_H * 2);
    logCount = 0;
}

// What patch of screen an event dirtied, for a partial push
void eventBounds(const StrokeEvent& e, int& l, int& t, int& r, int& b) {
    Box box = eventBox(e);
    l = box.l; t = box.t; r = box.r; b = box.b;
}
