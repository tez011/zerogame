#define SDL_MAIN_USE_CALLBACKS
#include <algorithm>
#include <fcntl.h>
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <semaphore.h>
#include <sys/mman.h>
#include <unistd.h>
#include "emulator/display.h"
#define SHM_NAME "/viewer"

static SDL_Window* s_window = nullptr;
static SDL_Renderer* s_renderer = nullptr;
static SDL_Texture* s_texture = nullptr;
static emu_display_t* shm = nullptr;
static sem_t* sem_frame_ready = nullptr;
static sem_t* sem_frame_free = nullptr;
static int shm_fd = 0;
static unsigned int misses = 0;
static uint64_t last_frame_time = 0;

static const char* exe_name(const char* argv0)
{
    const char* slash = strrchr(argv0, '/');
    const char* bslash = strrchr(argv0, '\\');
    const char* lsep = slash > bslash ? slash : bslash;
    return lsep ? lsep + 1 : argv0;
}

static bool open_shm()
{
    void* mmap_shm;
    if ((shm_fd = shm_open(SHM_NAME "_fb", O_RDWR, 0600)) == -1)
        return false;
    if ((sem_frame_ready = sem_open(SHM_NAME "_sr", 0, 0600, 0)) == SEM_FAILED)
        return false;
    if ((sem_frame_free = sem_open(SHM_NAME "_sf", 0, 0600, 1)) == SEM_FAILED)
        return false;
    if ((mmap_shm = mmap(nullptr, sizeof(emu_display_t), PROT_READ | PROT_WRITE, MAP_SHARED, shm_fd, 0)) == MAP_FAILED)
        return false;
    if (sem_trywait(sem_frame_free) == 0)
        sem_post(sem_frame_free);

    shm = static_cast<emu_display_t*>(mmap_shm);
    return true;
}

SDL_AppResult SDL_AppInit(void** _appstate, int argc, char** argv)
{
    if (SDL_Init(SDL_INIT_VIDEO) == false) {
        SDL_LogCritical(SDL_LOG_CATEGORY_ERROR, "SDL_Init: %s", SDL_GetError());
        return SDL_APP_FAILURE;
    }
    if (SDL_CreateWindowAndRenderer("zerogame", EMU_DISPLAY_WIDTH, EMU_DISPLAY_HEIGHT, SDL_WINDOW_RESIZABLE, &s_window, &s_renderer) == false) {
        SDL_LogCritical(SDL_LOG_CATEGORY_ERROR, "SDL_CreateWindowAndRenderer: %s", SDL_GetError());
        return SDL_APP_FAILURE;
    }
    if ((s_texture = SDL_CreateTexture(s_renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, EMU_DISPLAY_WIDTH, EMU_DISPLAY_HEIGHT)) == nullptr) {
        SDL_LogCritical(SDL_LOG_CATEGORY_ERROR, "SDL_CreateTexture: %s", SDL_GetError());
        return SDL_APP_FAILURE;
    }
    SDL_SetRenderVSync(s_renderer, 1);
    open_shm();

    return SDL_APP_CONTINUE;
}

SDL_AppResult SDL_AppEvent(void* _appstate, SDL_Event* evt)
{
    if (evt->type == SDL_EVENT_QUIT)
        return SDL_APP_SUCCESS;

    return SDL_APP_CONTINUE;
}

SDL_AppResult SDL_AppIterate(void* _appstate)
{
    char fpsbuf[64];
    if (shm) {
        if (sem_trywait(sem_frame_ready) == 0) {
            uint64_t frame_time = SDL_GetTicks(), frame_diff = std::max(frame_time - last_frame_time, (uint64_t)1);
            snprintf(fpsbuf, sizeof(fpsbuf), "Connected @ %03d fps", 1000 / static_cast<int>(frame_diff));
            SDL_Rect upload_rect = { 0, 0, EMU_DISPLAY_WIDTH, EMU_DISPLAY_HEIGHT };
            SDL_UpdateTexture(s_texture, &upload_rect, shm->pixels, upload_rect.w * 4);
            sem_post(sem_frame_free);

            SDL_FRect src_frect = { 0, 0, EMU_DISPLAY_WIDTH, EMU_DISPLAY_HEIGHT };
            SDL_SetRenderDrawColor(s_renderer, 0, 0, 0, 255);
            SDL_RenderClear(s_renderer);
            SDL_RenderTexture(s_renderer, s_texture, &src_frect, nullptr);
            SDL_SetRenderDrawColor(s_renderer, 255, 255, 0, 255);
            SDL_RenderDebugText(s_renderer, 10.f, 10.f, fpsbuf);
            SDL_RenderPresent(s_renderer);
            last_frame_time = frame_time;
            misses = 0;
        } else if (misses > 1000) {
            if (sem_trywait(sem_frame_free) == 0)
                sem_post(sem_frame_free);
            sem_close(sem_frame_free);
            sem_close(sem_frame_ready);
            if (shm != nullptr)
                munmap(shm, sizeof(emu_display_t));
            if (shm_fd != -1)
                close(shm_fd);
            shm = nullptr;
        } else {
            misses++;
            SDL_Delay(1);
        }
    } else {
        SDL_SetRenderDrawColor(s_renderer, 0, 0, 0, 255);
        SDL_RenderClear(s_renderer);
        SDL_SetRenderDrawColor(s_renderer, 255, 255, 0, 255);
        SDL_RenderDebugText(s_renderer, 10.f, 10.f, "Disconnected from zerogame");
        SDL_RenderPresent(s_renderer);

        SDL_Delay(20);
        open_shm();
    }

    return SDL_APP_CONTINUE;
}

void SDL_AppQuit(void* _appstate, SDL_AppResult result)
{
    SDL_DestroyTexture(s_texture);
    SDL_DestroyRenderer(s_renderer);
    SDL_DestroyWindow(s_window);
    SDL_Quit();

    sem_close(sem_frame_free);
    sem_close(sem_frame_ready);
    if (shm != nullptr)
        munmap(shm, sizeof(emu_display_t));
    if (shm_fd != -1)
        close(shm_fd);
}
