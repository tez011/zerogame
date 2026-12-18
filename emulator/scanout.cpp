#include <cstdint>
#include <thread>
#include <hwy/highway.h>
#include <semaphore.h>
#include "fiber.h"
#include "globals.h"

static constexpr int TILES_PER_SLOT = 16;
static constexpr int MAX_LINES = EMU_DISPLAY_HEIGHT / 4,
                     MAX_SLOTS = EMU_DISPLAY_WIDTH / (4 * TILES_PER_SLOT);
static std::atomic_int consumed_slots = 0;

static std::array<std::atomic_bool, MAX_SLOTS> ready_slots;
extern std::atomic_bool POWERON;
extern uint8_t penguins[];

static Task<void> ddr4_read(size_t addr, size_t len, void* data)
{
    if (addr < 1228800)
        memcpy(data, penguins + addr, len);
    co_return;
}

namespace simd = hwy::HWY_NAMESPACE;
HWY_NOINLINE static void dealpha_scanout(int wr_slot, const std::array<uint8_t, TILES_PER_SLOT * 4 * 4 * 4>& wire)
{
    const simd::ScalableTag<uint8_t> d;
    const size_t N = simd::Lanes(d), PIXELS = wire.size() / 4;

    size_t i = 0;
    for (; i + N <= PIXELS; i += N) {
        simd::Vec<decltype(d)> b, g, r, a;
        simd::LoadInterleaved4(d, wire.data() + i * 4, b, g, r, a);
        simd::StoreInterleaved3(b, g, r, d, SCANOUT_TILES.data() + (wr_slot * 4 * (16 * 4) + i) * 3);
    }
    for (; i < PIXELS; i++) {
        SCANOUT_TILES[(wr_slot * 4 * (16 * 4) + i) * 3 + 0] = wire[i * 4 + 0];
        SCANOUT_TILES[(wr_slot * 4 * (16 * 4) + i) * 3 + 1] = wire[i * 4 + 1];
        SCANOUT_TILES[(wr_slot * 4 * (16 * 4) + i) * 3 + 2] = wire[i * 4 + 2];
    }
}

static Process scanout_bufferer()
{
    int free_slots = MAX_SLOTS, wr_slot = 0, wr_line = 0;
    uint32_t scanout_address = SCANOUT_ADDRESS.load(std::memory_order_relaxed);
    std::array<uint8_t, TILES_PER_SLOT * 4 * 4 * 4> ddr4_wire;
    while (true) {
        while (free_slots >= 1) {
            co_await ddr4_read(scanout_address + (wr_line * 4 * EMU_DISPLAY_WIDTH + wr_slot * 4 * (16 * 4)) * 4, ddr4_wire.size(), ddr4_wire.data());
            dealpha_scanout(wr_slot, ddr4_wire);
            ready_slots[wr_slot].store(true, std::memory_order_release);
            if (wr_line == MAX_LINES - 1 && wr_slot == MAX_SLOTS - 1) {
                wr_line = 0;
                wr_slot = 0;
                scanout_address = SCANOUT_ADDRESS.load(std::memory_order_acquire);
            } else if (wr_slot == MAX_SLOTS - 1) {
                wr_slot = 0;
                wr_line++;
            } else {
                wr_slot++;
            }
            free_slots--;
        }
        int new_free_slots = consumed_slots.exchange(0, std::memory_order_acq_rel);
        if (new_free_slots == 0)
            co_await Yield { };
        else
            free_slots += new_free_slots;
    }
}

constexpr static std::array<uint32_t, 4> zorderv = { 0, 1, 4, 5 };
void scanout_task(emu_display_t* shm, sem_t* frame_free, sem_t* frame_ready)
{
    uint32_t frame = 0;
    while (atomic_load_explicit(&POWERON, std::memory_order_relaxed)) {
        sem_wait(frame_free);

        for (uint32_t y = 0; y < EMU_DISPLAY_HEIGHT; y++) {
            for (uint32_t x = 0; x < EMU_DISPLAY_WIDTH; x++) {
                uint32_t tile = x / 4, zorder = zorderv[x % 4] + 2 * zorderv[y % 4],
                         pixel = (tile * 16 + zorder);

                while (ready_slots[tile / TILES_PER_SLOT].load(std::memory_order_acquire) == false && atomic_load_explicit(&POWERON, std::memory_order_relaxed))
                    std::this_thread::yield();

                uint8_t b = SCANOUT_TILES[pixel * 3 + 0],
                        g = SCANOUT_TILES[pixel * 3 + 1],
                        r = SCANOUT_TILES[pixel * 3 + 2];
                shm->pixels[y * EMU_DISPLAY_WIDTH + x] = (0xFFu << 24) | (r << 16) | (g << 8) | b;

                if (x % 64 == 63 && y % 4 == 3) {
                    // In hardware, this line goes back to scanout_bufferer through a 2-FF synchronizer,
                    // bumping consumed_slots on the bufferer side. ready_slots is just for PC synchronization.
                    ready_slots[tile / TILES_PER_SLOT].store(false, std::memory_order_release);
                    consumed_slots.fetch_add(1, std::memory_order_acq_rel);
                }
            }
        }
        frame++;
        sem_post(frame_ready);
    }
}

void start_scanout()
{
    SCANOUT_ADDRESS = 0;
    scanout_bufferer();
}
