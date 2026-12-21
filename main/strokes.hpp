#pragma once

#include <stdint.h>

/* One drawn segment. Same shape on the wire as in the log. */
#define EV_ERASER 0x01
#define EV_CLEAR  0x02
#define EV_UNDO   0x04
#define EV_PALETTE 0x08

struct StrokeEvent {
    uint32_t seq;      // per device, so a peer can spot a gap
    uint16_t dev;      // who drew it
    uint16_t stroke;   // segments of one press share this
    int16_t  x0, y0;
    int16_t  x1, y1;
    uint16_t colour;   // plain 565, never the byte swapped sprite word
    uint8_t  size;     // brush radius
    uint8_t  flags;
};

/* On the wire: events back to back, little endian, exactly as laid out
   here. 20 bytes each, so a payload holds len / 20 of them. */
static_assert(sizeof(StrokeEvent) == 20, "wire format is 20 bytes per event");
