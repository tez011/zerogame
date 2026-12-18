#include <cstdio>
#include <cstring>
#include <thread>
#include <vector>
#include <fcntl.h>
#include <semaphore.h>
#include <signal.h>
#include <stdatomic.h>
#include <sys/mman.h>
#include <unistd.h>
#include "display.h"
#include "fiber.h"

#define INSTANTIATE_GLOBALS
#include "globals.h"

static char s_shm_name[256];
static int s_shm_name_len = 0;
atomic_bool POWERON = true;

static void int_handler(int)
{
    atomic_store(&POWERON, false);
    for (size_t i = 0; i < std::max(std::thread::hardware_concurrency(), 1U); i++)
        Scheduler::instance().push(std::noop_coroutine());
}

static void work_runner()
{
    while (atomic_load_explicit(&POWERON, std::memory_order_relaxed)) {
        auto work_item = Scheduler::instance().pop();
        work_item.resume();
    }
}

extern void scanout_task(emu_display_t* shm, sem_t* frame_free, sem_t* frame_ready);
extern void start_scanout();

int main(int argc, char** argv)
{
    char shm_name[256];
    int shm_name_len;
    if (argc < 2 || (shm_name_len = strlen(argv[1])) > 250) {
        printf("usage: %s /[shm_handle]\n", argv[0]);
        return 1;
    }

    signal(SIGINT, int_handler);
    strncpy(shm_name, argv[1], sizeof(shm_name));
    strcpy(shm_name + shm_name_len, "_fb");
    int shm_fd = shm_open(shm_name, O_CREAT | O_RDWR, 0600);
    if (shm_fd == -1)
        return 1;
    ftruncate(shm_fd, sizeof(emu_display_t));
    emu_display_t* shm = static_cast<emu_display_t*>(mmap(nullptr, sizeof(emu_display_t), PROT_READ | PROT_WRITE, MAP_SHARED, shm_fd, 0));
    if (shm == MAP_FAILED)
        return 1;

    strcpy(shm_name + shm_name_len, "_sr");
    sem_t* sem_frame_ready = sem_open(shm_name, O_CREAT, 0600, 0);
    strcpy(shm_name + shm_name_len, "_sf");
    sem_t* sem_frame_free = sem_open(shm_name, O_CREAT, 0600, 1);
    if (sem_frame_ready == SEM_FAILED || sem_frame_free == SEM_FAILED)
        return 1;

    start_scanout();

    std::vector<std::thread> work_threads;
    for (size_t i = 0; i < std::max(std::thread::hardware_concurrency(), 1U); i++)
        work_threads.emplace_back(work_runner);
    scanout_task(shm, sem_frame_free, sem_frame_ready);
    for (auto it = work_threads.begin(); it != work_threads.end(); ++it)
        it->join();

    printf("Shutting down...\n");
    sem_close(sem_frame_free);
    sem_close(sem_frame_ready);
    close(shm_fd);
    strcpy(shm_name + shm_name_len, "_sf");
    sem_unlink(shm_name);
    strcpy(shm_name + shm_name_len, "_sr");
    sem_unlink(shm_name);
    strcpy(shm_name + shm_name_len, "_fb");
    shm_unlink(shm_name);
}
