// Runs canvas.cpp on a PC, no panel and no board.
// Build with test/host/build.sh

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vector>

#include "canvas.hpp"

LGFX_Sprite canvas;

int checks = 0;
int failures = 0;

void check(bool ok, const char* what) {
    checks++;
    if (!ok) {
        failures++;
        printf("  FAIL  %s\n", what);
    }
}

/* Helpers */
// readPixel, not the raw buffer, the sprite stores 565 byte swapped
uint16_t pixelAt(int x, int y) {
    return (uint16_t)canvas.readPixel(x, y);
}

std::vector<uint16_t> grabCanvas() {
    uint16_t* buf = (uint16_t*)canvas.getBuffer();
    return std::vector<uint16_t>(buf, buf + CANVAS_W * CANVAS_H);
}

bool sameAs(const std::vector<uint16_t>& before) {
    return memcmp(canvas.getBuffer(), before.data(), CANVAS_W * CANVAS_H * 2) == 0;
}

uint32_t test_seq = 0;
uint16_t test_stroke = 0;

// Wipe back to a known state between tests
void reset() {
    is_eraser = false;
    size_index = 1;
    bg_color = TFT_WHITE;
    current_color = TFT_BLACK;
    clearCanvas();
}

// One press, drag through the points, release
void strokeThrough(uint16_t dev, const int (*pts)[2], int count, int r, uint16_t c) {
    test_stroke++;
    for (int i = 1; i < count; i++) {
        StrokeEvent e = {};
        e.seq    = test_seq++;
        e.dev    = dev;
        e.stroke = test_stroke;
        e.x0 = pts[i-1][0]; e.y0 = pts[i-1][1];
        e.x1 = pts[i][0];   e.y1 = pts[i][1];
        e.colour = c;
        e.size   = r;
        applyEvent(e);
    }
}

/* Tests */
void undo_restores_the_pixels() {
    reset();
    const int pts[][2] = {{100, 100}, {160, 130}, {200, 90}};

    std::vector<uint16_t> before = grabCanvas();
    strokeThrough(1, pts, 3, 4, TFT_BLACK);
    check(!sameAs(before), "stroke changed the canvas");

    check(0 != undoLastStroke(1), "undo reported work done");
    check(sameAs(before), "undo restored every pixel");
}

void undo_only_takes_the_last_stroke() {
    reset();
    const int keep[][2] = {{40, 40}, {120, 40}};
    const int drop[][2] = {{40, 200}, {120, 200}};
    strokeThrough(1, keep, 2, 4, TFT_BLACK);

    std::vector<uint16_t> after_first = grabCanvas();
    strokeThrough(1, drop, 2, 4, TFT_BLACK);

    check(0 != undoLastStroke(1), "undo reported work done");
    check(sameAs(after_first), "the earlier stroke survived");
}

void fast_moves_leave_no_gap() {
    // The old code stamped one circle per frame, so a quick flick dotted
    int sizes[] = {2, 4, 8, 24};
    for (int si = 0; si < 4; si++) {
        int r = sizes[si];
        for (int jump = 1; jump <= 60; jump += 7) {
            reset();
            const int pts[][2] = {{60, 160}, {60 + jump, 160 + jump/2}};
            strokeThrough(1, pts, 2, r, TFT_BLACK);

            for (int i = 0; i <= jump; i++) {
                int y = 160 + (i * (jump/2)) / jump;
                if (pixelAt(60 + i, y) != TFT_BLACK) {
                    printf("  gap at brush %d jump %d\n", r, jump);
                    check(false, "stroke is solid end to end");
                    return;
                }
            }
        }
    }
    check(true, "stroke is solid end to end at every size and speed");
}

void log_caps_and_keeps_drawing() {
    reset();
    for (int i = 0; i < MAX_EVENTS + 500; i++) {
        const int pts[][2] = {{20 + (i % 400), 40}, {30 + (i % 400), 60}};
        strokeThrough(1, pts, 2, 2, TFT_BLACK);
    }
    check(logCount <= MAX_EVENTS, "log stops growing at MAX_EVENTS");
    check(logCount > 0, "log did not throw everything away");
    check(pixelAt(25, 50) == TFT_BLACK, "baked strokes are still on the canvas");
}

void clear_wipes_the_log() {
    reset();
    const int pts[][2] = {{200, 200}, {260, 240}};
    strokeThrough(1, pts, 2, 8, TFT_BLACK);
    check(logCount > 0, "log holds the stroke");

    clearCanvas();
    check(logCount == 0, "clear emptied the log");
    check(pixelAt(230, 220) == TFT_WHITE, "clear wiped the canvas");
    check(0 == undoLastStroke(1), "nothing left to undo after a clear");
}

void undo_on_empty_does_nothing() {
    reset();
    std::vector<uint16_t> before = grabCanvas();
    check(0 == undoLastStroke(1), "undo on an empty log reports nothing done");
    check(sameAs(before), "undo on an empty log left the canvas alone");
}

void strokes_stay_inside_the_canvas() {
    reset();
    // Hard against every edge and corner, with the fattest eraser
    const int pts[][2] = {{0, 0}, {CANVAS_W - 1, 0}, {CANVAS_W - 1, CANVAS_H - 1},
                          {0, CANVAS_H - 1}, {0, 0}};
    std::vector<uint16_t> before = grabCanvas();
    strokeThrough(1, pts, 5, 24, TFT_BLACK);

    check(0 != undoLastStroke(1), "undo reported work done");
    check(sameAs(before), "an edge hugging stroke undoes cleanly");
}

void undo_leaves_the_other_device_alone() {
    // The whole reason undo replays instead of restoring a rectangle
    reset();
    const int mine[][2]  = {{100, 160}, {300, 160}};
    const int theirs[][2] = {{200, 100}, {200, 220}};

    strokeThrough(1, mine, 2, 6, TFT_BLACK);
    uint16_t teal = hsv_to_rgb565(180.0, 1.0, 1.0);
    strokeThrough(2, theirs, 2, 6, teal);

    check(0 != undoLastStroke(1), "undo reported work done");
    check(pixelAt(150, 160) == TFT_WHITE, "my stroke went");
    check(pixelAt(200, 120) == teal, "their stroke outside the crossing survived");
    check(pixelAt(200, 160) == teal, "their stroke through the crossing survived");
}

void undo_is_per_device() {
    reset();
    const int mine[][2]   = {{40, 40}, {120, 40}};
    const int theirs[][2] = {{40, 240}, {120, 240}};
    strokeThrough(1, mine, 2, 4, TFT_BLACK);
    strokeThrough(2, theirs, 2, 4, TFT_BLACK);

    check(0 != undoLastStroke(1), "undo found my stroke even though theirs is newer");
    check(pixelAt(80, 40) == TFT_WHITE, "mine went");
    check(pixelAt(80, 240) == TFT_BLACK, "theirs stayed");
    check(0 == undoLastStroke(1), "I have nothing left to undo");
    check(0 != undoLastStroke(2), "they still do");
}

void a_peer_can_undo_over_the_wire() {
    reset();
    const int mine[][2]   = {{40, 40}, {200, 40}};
    const int theirs[][2] = {{40, 240}, {200, 240}};
    strokeThrough(1, mine, 2, 4, TFT_BLACK);

    uint16_t their_stroke = test_stroke + 1;
    strokeThrough(2, theirs, 2, 4, TFT_BLACK);
    check(pixelAt(120, 240) == TFT_BLACK, "their stroke is down");

    // What arrives when the other board presses undo
    StrokeEvent ue = {};
    ue.dev    = 2;
    ue.stroke = their_stroke;
    ue.flags  = EV_UNDO;
    applyEvent(ue);

    check(pixelAt(120, 240) == TFT_WHITE, "their undo took their stroke back");
    check(pixelAt(120, 40) == TFT_BLACK, "my stroke was not touched");
}

void a_peer_can_clear_over_the_wire() {
    reset();
    const int mine[][2] = {{40, 40}, {200, 40}};
    strokeThrough(1, mine, 2, 4, TFT_BLACK);

    StrokeEvent ce = {};
    ce.dev   = 2;
    ce.flags = EV_CLEAR;
    applyEvent(ce);

    check(pixelAt(120, 40) == TFT_WHITE, "their clear wiped the canvas");
    check(logCount == 0, "their clear emptied the log");
}

void packing_round_trips() {
    reset();
    uint16_t teal = hsv_to_rgb565(180.0, 1.0, 1.0);
    const int a[][2] = {{20, 20}, {460, 300}};
    const int b[][2] = {{460, 20}, {20, 300}};
    strokeThrough(1, a, 2, 6, TFT_BLACK);
    strokeThrough(1, b, 2, 6, teal);

    std::vector<uint16_t> before = grabCanvas();
    int cap = CANVAS_W * CANVAS_H * 4;
    uint8_t* packed = (uint8_t*)malloc(cap);

    int len = rleEncode(before.data(), CANVAS_W * CANVAS_H, packed, cap);
    check(len > 0, "a drawing packs");
    check(len < CANVAS_W * CANVAS_H * 2, "packing a drawing beats storing it flat");

    canvas.fillScreen(TFT_BLACK);
    check(!sameAs(before), "canvas really was wiped before unpacking");

    check(rleDecode(packed, len, (uint16_t*)canvas.getBuffer(), CANVAS_W * CANVAS_H),
          "unpacking reports success");
    check(sameAs(before), "unpacked canvas is pixel identical");

    free(packed);
}

void packing_gives_up_rather_than_overflowing() {
    reset();
    // Every pixel different, the worst case for runs
    uint16_t* buf = (uint16_t*)canvas.getBuffer();
    for (int i = 0; i < CANVAS_W * CANVAS_H; i++) buf[i] = (uint16_t)i;

    uint8_t small[1024];
    check(rleEncode(buf, CANVAS_W * CANVAS_H, small, sizeof(small)) == -1,
          "packing reports failure instead of running off the end");
}

void palette_swap_keeps_the_drawing() {
    reset();
    uint16_t teal = hsv_to_rgb565(180.0, 1.0, 1.0);

    const int black_line[][2] = {{100, 60}, {180, 60}};
    const int teal_line[][2]  = {{100, 90}, {180, 90}};
    strokeThrough(1, black_line, 2, 4, TFT_BLACK);
    strokeThrough(1, teal_line, 2, 4, teal);

    std::vector<uint16_t> before = grabCanvas();

    swapPalette(TFT_WHITE, TFT_BLACK);
    check(pixelAt(5, 5) == TFT_BLACK, "paper went black");
    check(pixelAt(140, 60) == TFT_WHITE, "plain ink went white");
    check(pixelAt(140, 90) == teal, "coloured ink was left alone");

    swapPalette(TFT_BLACK, TFT_WHITE);
    check(sameAs(before), "swapping back is a clean round trip");
}

void eraser_paints_the_paper() {
    reset();
    const int line[][2] = {{100, 160}, {200, 160}};
    strokeThrough(1, line, 2, 8, TFT_BLACK);
    check(pixelAt(150, 160) == TFT_BLACK, "line is down");

    is_eraser = true;
    const int rub[][2] = {{140, 160}, {160, 160}};
    strokeThrough(1, rub, 2, getBrushSize(), bg_color);
    check(pixelAt(150, 160) == TFT_WHITE, "eraser took it back to the paper colour");
}

/* Runner */
struct Test { const char* name; void (*run)(); };

Test tests[] = {
    {"undo restores the pixels",            undo_restores_the_pixels},
    {"undo only takes the last stroke",     undo_only_takes_the_last_stroke},
    {"fast moves leave no gap",             fast_moves_leave_no_gap},
    {"log caps and keeps drawing",          log_caps_and_keeps_drawing},
    {"clear wipes the log",                 clear_wipes_the_log},
    {"undo on empty does nothing",          undo_on_empty_does_nothing},
    {"strokes stay inside the canvas",      strokes_stay_inside_the_canvas},
    {"undo leaves the other device alone",  undo_leaves_the_other_device_alone},
    {"undo is per device",                  undo_is_per_device},
    {"a peer can undo over the wire",       a_peer_can_undo_over_the_wire},
    {"a peer can clear over the wire",      a_peer_can_clear_over_the_wire},
    {"packing round trips",                 packing_round_trips},
    {"packing gives up rather than overflowing", packing_gives_up_rather_than_overflowing},
    {"palette swap keeps the drawing",      palette_swap_keeps_the_drawing},
    {"eraser paints the paper",             eraser_paints_the_paper},
};

int main() {
    canvas.setColorDepth(16);
    if (!canvas.createSprite(CANVAS_W, CANVAS_H)) {
        printf("could not allocate the canvas\n");
        return 1;
    }
    if (!logInit()) {
        printf("could not allocate the stroke log\n");
        return 1;
    }

    for (Test& t : tests) {
        int before = failures;
        t.run();
        printf("%s  %s\n", failures == before ? "ok  " : "FAIL", t.name);
    }

    printf("\n%d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
