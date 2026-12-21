#include <stdio.h>
#include <string.h>
#include "esp_heap_caps.h"
#include "esp_partition.h"

#include "canvas.hpp"
#include "storage.hpp"

#define CANVAS_MAGIC 0x314B5354   // "TSK1"
#define ENC_RAW 0
#define ENC_RLE 1

// RLE that does worse than this falls back to raw, which always fits
#define PACK_CAP (256 * 1024)

struct CanvasHeader {
    uint32_t magic;
    uint16_t version;
    uint16_t width;
    uint16_t height;
    uint16_t bg;
    uint8_t  light;
    uint8_t  encoding;
    uint32_t bytes;
};

const esp_partition_t* canvasPart() {
    return esp_partition_find_first(ESP_PARTITION_TYPE_DATA,
                                    (esp_partition_subtype_t)0x40, "canvas");
}

bool saveCanvas() {
    const esp_partition_t* part = canvasPart();
    if (!part) return false;

    uint8_t* packed = (uint8_t*)heap_caps_malloc(PACK_CAP, MALLOC_CAP_SPIRAM);
    if (!packed) return false;

    const uint16_t* pixels = (const uint16_t*)canvas.getBuffer();
    int len = rleEncode(pixels, CANVAS_W * CANVAS_H, packed, PACK_CAP);

    CanvasHeader h = {};
    h.magic   = CANVAS_MAGIC;
    h.version = 1;
    h.width   = CANVAS_W;
    h.height  = CANVAS_H;
    h.bg      = bg_color;
    h.light   = is_light_mode ? 1 : 0;

    const uint8_t* body;
    if (len < 0) {
        // Too busy to pack, write it out flat
        h.encoding = ENC_RAW;
        h.bytes    = CANVAS_W * CANVAS_H * 2;
        body       = (const uint8_t*)pixels;
    } else {
        h.encoding = ENC_RLE;
        h.bytes    = len;
        body       = packed;
    }

    bool ok = false;
    if (sizeof(h) + h.bytes <= part->size
        && esp_partition_erase_range(part, 0, part->size) == ESP_OK
        && esp_partition_write(part, 0, &h, sizeof(h)) == ESP_OK
        && esp_partition_write(part, sizeof(h), body, h.bytes) == ESP_OK) {
        ok = true;
    }

    heap_caps_free(packed);
    printf("Canvas save %s, %s, %lu bytes\n", ok ? "ok" : "FAILED",
           h.encoding == ENC_RLE ? "packed" : "flat", (unsigned long)h.bytes);
    return ok;
}

bool loadCanvas() {
    const esp_partition_t* part = canvasPart();
    if (!part) return false;

    CanvasHeader h = {};
    if (esp_partition_read(part, 0, &h, sizeof(h)) != ESP_OK) return false;
    if (h.magic != CANVAS_MAGIC || h.version != 1) return false;
    if (h.width != CANVAS_W || h.height != CANVAS_H) return false;
    if (sizeof(h) + h.bytes > part->size) return false;

    uint16_t* pixels = (uint16_t*)canvas.getBuffer();

    if (h.encoding == ENC_RAW) {
        if (h.bytes != CANVAS_W * CANVAS_H * 2) return false;
        if (esp_partition_read(part, sizeof(h), pixels, h.bytes) != ESP_OK) return false;
    } else {
        uint8_t* packed = (uint8_t*)heap_caps_malloc(h.bytes, MALLOC_CAP_SPIRAM);
        if (!packed) return false;
        bool ok = esp_partition_read(part, sizeof(h), packed, h.bytes) == ESP_OK
                  && rleDecode(packed, h.bytes, pixels, CANVAS_W * CANVAS_H);
        heap_caps_free(packed);
        if (!ok) return false;
    }

    bg_color = h.bg;
    is_light_mode = h.light != 0;
    syncBaseline();
    printf("Canvas loaded, %lu bytes\n", (unsigned long)h.bytes);
    return true;
}
