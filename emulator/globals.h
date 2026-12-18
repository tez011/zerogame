#pragma once
#include <array>
#include <atomic>
#include "display.h"
#ifdef INSTANTIATE_GLOBALS
#define LUTREG extern
#define LUTRAM extern
#define BRAM extern
#define DDR4RAM extern
#else
#define LUTREG
#define LUTRAM
#define BRAM
#define DDR4RAM
#endif

LUTREG std::atomic_uint32_t SCANOUT_ADDRESS;

BRAM std::array<uint8_t, 3 * EMU_DISPLAY_WIDTH * 4> SCANOUT_TILES;
