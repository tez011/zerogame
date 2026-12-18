#pragma once
#include <stdint.h>
#define EMU_DISPLAY_WIDTH 640
#define EMU_DISPLAY_HEIGHT 480
typedef struct emu_display {
    uint32_t pixels[EMU_DISPLAY_WIDTH * EMU_DISPLAY_HEIGHT];
} emu_display_t;
