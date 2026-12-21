#pragma once

// Stands in for the IDF header so canvas.cpp links on a PC
#include <stdlib.h>

#define MALLOC_CAP_SPIRAM 0

static inline void* heap_caps_malloc(size_t size, int caps) {
    (void)caps;
    return malloc(size);
}
