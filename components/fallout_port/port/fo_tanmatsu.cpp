// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: MIT
//
// Starts Fallout or Fallout 2 on its own task, gives the game a way out,
// and makes its relative paths work. After tanmatsu-devilutionx's
// port/dvx_tanmatsu.cpp and tanmatsu-duke3d's file wrappers (relicensed
// from GPL-3.0-or-later to MIT by their author for this port).
//
// One binary holds both engines (components/fallout1, components/fallout2).
// The launcher starts it from one of two "script" apps, with the path of
// that app's game file as the AppFS boot argument; the file names the game.
// Started without one, it takes the game whose data is on the card.

#include "fo_tanmatsu.h"

#include <SDL.h>

#include <atomic>
#include <cctype>
#include <string>
#include <algorithm>
#include <cerrno>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include "appfs.h"
#include "audio_out.h"
#include "bsp/device.h"
#include "crashlog.h"
#include "display.h"
#include "esp_app_desc.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_pm.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "sdkconfig.h"
#include "sdl2_tanmatsu.h"
#include "sdlog.h"
#include "usb_mouse.h"

static const char TAG[] = "fallout";

extern "C" {
static void files_start(void);  // the file wrappers' lock and folder lists, below
}

// The engines' main(), renamed by the build (-Dmain=fallout1_main), so with
// C++ linkage. A game that is not in this build is NULL.
int fallout1_main(int argc, char* argv[]) __attribute__((weak));
int fallout2_main(int argc, char* argv[]) __attribute__((weak));

// The game's stack lives in PSRAM.
#define GAME_STACK_SIZE (256 * 1024)
#define LEAVE_TIMEOUT_MS 5000

static const fo_game_t games[] = {
    {1, "Fallout", FO_SD_MOUNT "/fallout", "master.dat"},
    {2, "Fallout 2", FO_SD_MOUNT "/fallout2", "master.dat"},
};

static const fo_game_t* game;
static TaskHandle_t     game_handle;
static void (*show_error)(const char* message);
static std::atomic<bool> exiting;
static char              error_text[300];

extern "C" __attribute__((noreturn)) void __wrap_exit(int status);

static bool have(const char* dir, const char* name)
{
    char        path[160];
    struct stat st;
    snprintf(path, sizeof(path), "%s/%s", dir, name);
    return stat(path, &st) == 0;
}

static bool linked(int number)
{
    return number == 1 ? fallout1_main != nullptr : fallout2_main != nullptr;
}

const fo_game_t* fo_tanmatsu_select(void)
{
    // The launcher's boot argument: a game file names its game ("fallout1"
    // or "fallout2" on its first line). A plain launch passes a folder.
    const char* arg = NULL;
    if (appfsBootselGet(NULL, &arg) != APPFS_INVALID_FD && arg != NULL && arg[0] != '\0') {
        ESP_LOGI(TAG, "Boot argument: %s", arg);
        // The game file is in the launcher's app folder, /int/apps/...,
        // on the internal FAT, which this app does not mount: then its name
        // (fallout.game, fallout2.game) says the game.
        char        line[32] = {0};
        struct stat st;
        if (stat(arg, &st) == 0 && S_ISREG(st.st_mode)) {
            FILE* f = fopen(arg, "r");
            if (f != NULL) {
                fgets(line, sizeof(line), f);
                fclose(f);
            }
        } else {
            const char* name = strrchr(arg, '/');
            snprintf(line, sizeof(line), "%s", name != NULL ? name + 1 : arg);
        }
        if (strstr(line, "fallout") != NULL) {
            const int number = strstr(line, "fallout2") != NULL ? 2 : 1;
            ESP_LOGI(TAG, "Started for %s by %s", games[number - 1].title, arg);
            game = &games[number - 1];
            return linked(number) ? game : NULL;
        }
    }
    // No game file: the first game that is in this build and on the card.
    for (const fo_game_t& g : games) {
        if (linked(g.number) && have(g.data_dir, g.master_dat)) {
            game = &g;
            return game;
        }
    }
    for (const fo_game_t& g : games) {
        if (linked(g.number)) {
            game = &g;
            return game;
        }
    }
    return NULL;
}

static void game_task(void* arg)
{
    (void)arg;
    ESP_LOGI(TAG, "Starting %s, data in %s", game->title, game->data_dir);
    sdlog_flush();
    static char arg0[] = "fallout";
    char*       argv[] = {arg0, nullptr};
    const int   result = game->number == 1 ? fallout1_main(1, argv) : fallout2_main(1, argv);
    ESP_LOGI(TAG, "The game returned %d", result);
    __wrap_exit(result);
}

static void alloc_failed(size_t size, uint32_t caps, const char* function)
{
    static int64_t window;
    static int     count;
    const int64_t  now = esp_timer_get_time();
    if (now - window > 1000000) {
        window = now;
        count  = 0;
    }
    if (++count > 5) {
        return;
    }
    ESP_LOGW(TAG, "Allocation of %u bytes (caps 0x%x) failed in %s; internal %u free (largest %u), PSRAM %u free (largest %u)",
             (unsigned)size, (unsigned)caps, function ? function : "?",
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM));
}

#ifndef FO_RELEASE
// File calls that take 5 ms or more (the first 50), and the time all file
// calls took: how the slow archive opens and name checks were found
// (NOTES.md, builds 20 to 24).
static uint32_t file_calls, slow_file_calls;
static int64_t  file_call_us;

static void file_call_done(const char* what, const char* path, int64_t start_us)
{
    const int64_t dt = esp_timer_get_time() - start_us;
    file_calls++;
    file_call_us += dt;
    if (dt >= 5000 && ++slow_file_calls <= 50) {
        ESP_LOGI(TAG, "slow %s %s: %lld ms at %lld ms", what, path ? path : "?", (long long)(dt / 1000),
                 (long long)(esp_timer_get_time() / 1000));
    }
}
#define FILE_CALL_START() const int64_t file_call_t0 = esp_timer_get_time()
#define FILE_CALL_DONE(what, path) file_call_done(what, path, file_call_t0)
#else
#define FILE_CALL_START() ((void)0)
#define FILE_CALL_DONE(what, path) ((void)0)
#endif

#ifndef FO_RELEASE
static void heartbeat_task(void* arg)
{
    (void)arg;
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(2000));
        // Free sizes only. heap_caps_get_largest_free_block() walks every
        // block of the heap under its spinlock, with interrupts off; with
        // Fallout's many small blocks that took 15 to 27 ms, a malloc() on
        // the other core spun on the lock with interrupts off too, the
        // panel's refresh interrupt came late and the panel showed light
        // blue (NOTES.md, builds 3 to 15).
        ESP_LOGI(TAG, "alive: internal %u free, PSRAM %u free, game stack %u bytes left, frame %u",
                 (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                 (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM),
                 game_handle ? (unsigned)uxTaskGetStackHighWaterMark(game_handle) : 0u,
                 sdl2_video_frame_number());
        ESP_LOGI(TAG, "file calls: %u, %lld ms in all, %u of 5 ms or more", (unsigned)file_calls,
                 (long long)(file_call_us / 1000), (unsigned)slow_file_calls);
        sdlog_sync();
        fflush(stdout);
        fsync(fileno(stdout));
    }
}
#endif

void fo_tanmatsu_start(void (*show_error_function)(const char* message))
{
    show_error = show_error_function;
#if CONFIG_PM_ENABLE
    static esp_pm_lock_handle_t pm_lock;
    if (esp_pm_lock_create(ESP_PM_CPU_FREQ_MAX, 0, "fallout", &pm_lock) == ESP_OK) {
        esp_pm_lock_acquire(pm_lock);
    }
#endif
    heap_caps_register_failed_alloc_callback(alloc_failed);
    files_start();
    char sha[17] = {0};
    esp_app_get_elf_sha256(sha, sizeof(sha));
    ESP_LOGI(TAG, "Build %s, ELF %s", esp_app_get_description()->version, sha);

    if (xTaskCreatePinnedToCoreWithCaps(game_task, "fo-game", GAME_STACK_SIZE, nullptr, 5, &game_handle, 0,
                                        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
        if (show_error != nullptr) {
            show_error("Not enough memory to start the game.");
        }
        sdl2_tanmatsu_quit();
    }
    usb_mouse_start();
#ifndef FO_RELEASE
    xTaskCreatePinnedToCore(heartbeat_task, "fo-heartbeat", 3072, nullptr, 2, nullptr, 1);
    crashlog_watch();
#endif
}

extern "C" void sdl2_tanmatsu_quit(void)
{
    static std::atomic_flag quitting = ATOMIC_FLAG_INIT;
    if (quitting.test_and_set()) {
        for (;;) {
            vTaskDelay(portMAX_DELAY);
        }
    }
    ESP_LOGI(TAG, "Quitting to the launcher");
    audio_out_stop();
    if (!display_present_wait_ms(500)) {
        ESP_LOGW(TAG, "The last picture did not finish in 500 ms");
    }
    fflush(stdout);
    fflush(stderr);
    fsync(fileno(stdout));
    sdlog_stop();
    bsp_device_restart_to_launcher();
    for (;;) {
        vTaskDelay(portMAX_DELAY);
    }
}

static void leave_task(void* arg)
{
    (void)arg;
    vTaskDelay(pdMS_TO_TICKS(LEAVE_TIMEOUT_MS));
    if (!exiting.load()) {
        ESP_LOGW(TAG, "The game did not stop in %d ms", LEAVE_TIMEOUT_MS);
        sdl2_tanmatsu_quit();
    }
    vTaskDelete(nullptr);
}

extern "C" void sdl2_tanmatsu_leave(void)
{
    static std::atomic_flag asked = ATOMIC_FLAG_INIT;
    if (asked.test_and_set()) {
        sdl2_tanmatsu_quit();
    }
    ESP_LOGI(TAG, "Power button: asking the game to stop");
    SDL_Event ev;
    memset(&ev, 0, sizeof(ev));
    ev.type = SDL_QUIT;
    SDL_PushEvent(&ev);
    xTaskCreatePinnedToCore(leave_task, "fo-leave", 4096, nullptr, 7, nullptr, 1);
}

extern "C" void sdl2_tanmatsu_error_text(const char* text)
{
    if (text == nullptr || text[0] == '\0') {
        return;
    }
    snprintf(error_text, sizeof(error_text), "%s", text);
}

extern "C" __attribute__((noreturn)) void __wrap_exit(int status)
{
    static TaskHandle_t exit_task;
    ESP_LOGI(TAG, "exit(%d)", status);
    if (exiting.exchange(true)) {
        if (xTaskGetCurrentTaskHandle() == exit_task) {
            sdl2_tanmatsu_quit();
        }
        for (;;) {
            vTaskDelay(portMAX_DELAY);
        }
    }
    exit_task = xTaskGetCurrentTaskHandle();
    if (status != 0 && show_error != nullptr) {
        audio_out_stop();
        fflush(stdout);
        sdlog_flush();
        display_present_wait_ms(500);
        sdl2_events_stop();
        show_error(error_text[0] ? error_text
                                 : "The game stopped with an error.\n\nThe debug build keeps stdout.txt and\nlog.txt in the game's folder on the card.");
    }
    sdl2_tanmatsu_quit();
    for (;;) {
    }
}

// Paths. ESP-IDF has no working directory, and the game opens everything
// by relative paths: "master.dat", "data\\SAVEGAME\\...", opendir(".").
// These wrappers (-Wl,--wrap) put the game's folder in front of a relative
// path and turn backslashes into slashes. Absolute paths pass unchanged.

#define PATH_SIZE 256

static const char* absolute(const char* path, char* buf)
{
    if (path == nullptr || path[0] == '/' || game == nullptr) {
        return path;
    }
    while (path[0] == '.' && (path[1] == '/' || path[1] == '\\')) {
        path += 2;
    }
    if (path[0] == '.' && path[1] == '\0') {
        path++;
    }
    int n = snprintf(buf, PATH_SIZE, "%s%s%s", game->data_dir, path[0] ? "/" : "", path);
    if (n >= PATH_SIZE) {
        n = PATH_SIZE - 1;
    }
    for (int i = 0; i < n; i++) {
        if (buf[i] == '\\') {
            buf[i] = '/';
        }
    }
    // FatFS does not take a slash at the end of a folder name.
    while (n > 1 && buf[n - 1] == '/') {
        buf[--n] = '\0';
    }
    return buf;
}

extern "C" {

FILE* __real_fopen(const char* path, const char* mode);
int __real_stat(const char* path, struct stat* st);
DIR* __real_opendir(const char* path);
static bool path_missing(const char* full);
static void folder_lists_clear(void);
static void files_changed(void);
static bool dat_files_close_idle(void);
static FILE* dat_file_reuse(const char* path, const char* mode);
static void dat_file_park(FILE* f, const char* path, const char* mode);

// Fallout 2 takes its screen size from f2_res.ini (svga.cc). A copy from
// GOG or the high-resolution patch may ask for 1024x768, which the panel
// does not have, so Fallout 2 reads tanmatsu_res.ini in its place: the
// whole panel, 800x480, unless the player changes that file.
#define RES_INI_NAME "tanmatsu_res.ini"
static const char res_ini_text[] =
    "; Fallout 2's screen on the Tanmatsu. The game reads this file in place\n"
    "; of f2_res.ini. The panel is 800x480; 640x480 has black bars.\n"
    "[MAIN]\n"
    "SCR_WIDTH=800\n"
    "SCR_HEIGHT=480\n"
    "WINDOWED=0\n"
    "SCALE_2X=0\n";

static bool is_res_ini(const char* path)
{
    if (game == nullptr || game->number != 2 || path == nullptr) {
        return false;
    }
    const char* name = path;
    for (const char* p = path; *p != '\0'; p++) {
        if (*p == '/' || *p == '\\') {
            name = p + 1;
        }
    }
    return strcasecmp(name, "f2_res.ini") == 0;
}

static void write_res_ini_once(void)
{
    char        path[PATH_SIZE];
    struct stat st;
    snprintf(path, sizeof(path), "%s/" RES_INI_NAME, game->data_dir);
    if (__real_stat(path, &st) == 0) {
        return;
    }
    FILE* f = __real_fopen(path, "w");
    if (f != nullptr) {
        fputs(res_ini_text, f);
        fclose(f);
        ESP_LOGI(TAG, "Wrote %s", path);
    }
}

FILE* __wrap_fopen(const char* path, const char* mode)
{
    char buf[PATH_SIZE];
    if (is_res_ini(path)) {
        write_res_ini_once();
        snprintf(buf, sizeof(buf), "%s/" RES_INI_NAME, game->data_dir);
        return __real_fopen(buf, mode);
    }
    if (mode != nullptr && (mode[0] != 'r' || strchr(mode, '+') != nullptr)) {
        files_changed();
    }
    const char* full = absolute(path, buf);
    FILE*       f    = dat_file_reuse(full, mode);
    if (f != nullptr) {
        return f;
    }
    if (mode != nullptr && mode[0] == 'r' && strchr(mode, '+') == nullptr && path_missing(full)) {
        errno = ENOENT;
        return nullptr;
    }
    FILE_CALL_START();
    f = __real_fopen(full, mode);
    FILE_CALL_DONE("fopen", path);
    if (f == nullptr && errno == EMFILE && dat_files_close_idle()) {
        // The kept archive handles took the last file the card allows.
        f = __real_fopen(full, mode);
    }
#ifndef FO_RELEASE
    if (f == nullptr && (mode[0] != 'r' || errno != ENOENT)) {
        ESP_LOGW(TAG, "fopen %s \"%s\": %s", full, mode, strerror(errno));
    }
#endif
    dat_file_park(f, full, mode);
    return f;
}

int __real_open(const char* path, int flags, int mode);
int __wrap_open(const char* path, int flags, ...)
{
    char    buf[PATH_SIZE];
    va_list ap;
    va_start(ap, flags);
    const int mode = (flags & O_CREAT) ? va_arg(ap, int) : 0;
    va_end(ap);
    if ((flags & O_ACCMODE) != O_RDONLY || (flags & O_CREAT)) {
        files_changed();
    }
    const char* full = absolute(path, buf);
    if ((flags & O_ACCMODE) == O_RDONLY && !(flags & O_CREAT) && path_missing(full)) {
        errno = ENOENT;
        return -1;
    }
    FILE_CALL_START();
    const int fd = __real_open(full, flags, mode);
    FILE_CALL_DONE("open", path);
    return fd;
}

DIR* __real_opendir(const char* path);
DIR* __wrap_opendir(const char* path)
{
    char buf[PATH_SIZE];
    FILE_CALL_START();
    DIR* d = __real_opendir(absolute(path, buf));
    FILE_CALL_DONE("opendir", path);
    return d;
}

int __real_stat(const char* path, struct stat* st);
int __wrap_stat(const char* path, struct stat* st)
{
    char        buf[PATH_SIZE];
    const char* full = absolute(path, buf);
    if (path_missing(full)) {
        errno = ENOENT;
        return -1;
    }
    FILE_CALL_START();
    const int r = __real_stat(full, st);
    FILE_CALL_DONE("stat", path);
    return r;
}

// The file wrappers' lock, made by fo_tanmatsu_start(): before the game
// starts (main.c makes the game's folder and its log there) every call
// goes straight to the card.
static SemaphoreHandle_t files_lock;

// Open read handles of the game's .dat archives. Opening master.dat takes
// 68 ms (FatFS fast seek maps all its clusters at every open), up to 1.3 s
// while other reads wait, and the archive code opens it again for every
// file it reads from it: 4663 opens, 264 s in 5 minutes of play. fclose()
// keeps the handle here, and the next fopen() of the same archive for
// reading gets it back, at its start.
struct dat_file {
    FILE* file;
    bool  in_use;
    char  path[PATH_SIZE];  // empty: closes at its fclose()
};
static dat_file dat_files[4];

static bool is_dat_read(const char* path, const char* mode)
{
    if (files_lock == nullptr || path == nullptr || mode == nullptr) {
        return false;
    }
    if (strcmp(mode, "rb") != 0 && strcmp(mode, "r") != 0) {
        return false;
    }
    const size_t length = strlen(path);
    return length > 4 && length < PATH_SIZE && strcasecmp(path + length - 4, ".dat") == 0;
}

static FILE* dat_file_reuse(const char* path, const char* mode)
{
    if (!is_dat_read(path, mode)) {
        return nullptr;
    }
    FILE* found = nullptr;
    xSemaphoreTakeRecursive(files_lock, portMAX_DELAY);
    for (dat_file& slot : dat_files) {
        if (slot.file != nullptr && !slot.in_use && strcmp(slot.path, path) == 0) {
            slot.in_use = true;
            found       = slot.file;
            break;
        }
    }
    xSemaphoreGiveRecursive(files_lock);
    if (found != nullptr) {
        clearerr(found);
        fseek(found, 0, SEEK_SET);
    }
    return found;
}

static void dat_file_park(FILE* f, const char* path, const char* mode)
{
    if (f == nullptr || !is_dat_read(path, mode)) {
        return;
    }
    xSemaphoreTakeRecursive(files_lock, portMAX_DELAY);
    for (dat_file& slot : dat_files) {
        if (slot.file == nullptr) {
            slot.file   = f;
            slot.in_use = true;
            strcpy(slot.path, path);
            break;
        }
    }
    xSemaphoreGiveRecursive(files_lock);
}

int __real_fclose(FILE* f);
int __wrap_fclose(FILE* f)
{
    if (files_lock != nullptr && f != nullptr) {
        xSemaphoreTakeRecursive(files_lock, portMAX_DELAY);
        for (dat_file& slot : dat_files) {
            if (slot.file == f) {
                slot.in_use = false;
                if (slot.path[0] == '\0') {
                    slot.file = nullptr;
                    break;
                }
                xSemaphoreGiveRecursive(files_lock);
                return 0;
            }
        }
        xSemaphoreGiveRecursive(files_lock);
    }
    return __real_fclose(f);
}

// Closes the kept archive handles nobody uses; true if there were any.
static bool dat_files_close_idle(void)
{
    if (files_lock == nullptr) {
        return false;
    }
    bool closed = false;
    xSemaphoreTakeRecursive(files_lock, portMAX_DELAY);
    for (dat_file& slot : dat_files) {
        if (slot.file != nullptr && !slot.in_use) {
            __real_fclose(slot.file);
            slot.file = nullptr;
            closed    = true;
        }
    }
    xSemaphoreGiveRecursive(files_lock);
    return closed;
}

static void files_changed(void)
{
    if (files_lock == nullptr) {
        return;
    }
    xSemaphoreTakeRecursive(files_lock, portMAX_DELAY);
    folder_lists_clear();
    // A write may change an archive: no handle opened before it is used
    // again. One in use closes at its fclose().
    for (dat_file& slot : dat_files) {
        if (slot.file != nullptr && !slot.in_use) {
            __real_fclose(slot.file);
            slot.file = nullptr;
        }
        slot.path[0] = '\0';
    }
    xSemaphoreGiveRecursive(files_lock);
}

// Name lists of the folders under the game's folder, read once each.
// FatFS takes about 10 ms to find that a name is not there (it reads the
// whole folder). Fallout 2 asks for patch000.dat to patch999.dat at every
// start (10 s), and looks in data/ first for every file it then reads from
// master.dat (1462 misses in 3 minutes of play). fopen() and open() for
// reading, stat() and access() answer "not there" from these lists. A list
// holds hashes of the lower-case names, in PSRAM: two names with one hash
// only send a lookup to the card. Any write, delete, rename or new folder
// clears them all.
struct folder_names {
    char      path[PATH_SIZE];  // lower case; empty: a free slot
    uint32_t* hashes;           // sorted
    size_t    count;
};
#define FOLDER_LISTS 24
static folder_names* folder_lists;  // FOLDER_LISTS of them, in PSRAM
static int           next_folder_list;

static uint32_t name_hash(const char* name, size_t length)
{
    uint32_t hash = 2166136261u;
    for (size_t i = 0; i < length; i++) {
        hash = (hash ^ (uint8_t)tolower((unsigned char)name[i])) * 16777619u;
    }
    return hash;
}

static void folder_lists_clear(void)
{
    for (int i = 0; folder_lists != nullptr && i < FOLDER_LISTS; i++) {
        free(folder_lists[i].hashes);
        folder_lists[i] = {};
    }
}

// The list of folder dir (lower case, from the root), read now if needed;
// nullptr if the folder cannot be read. Call with files_lock held.
static const folder_names* folder_list(const char* dir)
{
    for (int i = 0; i < FOLDER_LISTS; i++) {
        if (folder_lists[i].path[0] != '\0' && strcmp(folder_lists[i].path, dir) == 0) {
            return &folder_lists[i];
        }
    }
    DIR* d = __real_opendir(dir);
    if (d == nullptr) {
        return nullptr;
    }
    size_t    capacity = 64, count = 0;
    uint32_t* hashes   = (uint32_t*)heap_caps_malloc(capacity * sizeof(uint32_t), MALLOC_CAP_SPIRAM);
    while (hashes != nullptr) {
        struct dirent* entry = readdir(d);
        if (entry == nullptr) {
            break;
        }
        if (count == capacity) {
            capacity *= 2;
            uint32_t* bigger =
                (uint32_t*)heap_caps_realloc(hashes, capacity * sizeof(uint32_t), MALLOC_CAP_SPIRAM);
            if (bigger == nullptr) {
                free(hashes);
                hashes = nullptr;
                break;
            }
            hashes = bigger;
        }
        hashes[count++] = name_hash(entry->d_name, strlen(entry->d_name));
    }
    closedir(d);
    if (hashes == nullptr) {
        return nullptr;
    }
    std::sort(hashes, hashes + count);
    folder_names& slot = folder_lists[next_folder_list];
    next_folder_list   = (next_folder_list + 1) % FOLDER_LISTS;
    free(slot.hashes);
    strcpy(slot.path, dir);
    slot.hashes = hashes;
    slot.count  = count;
    return &slot;
}

// True when full (a path from the root) is under the game's folder and is
// not there: its name, or one of its folders, is not in the folder above.
static bool path_missing(const char* full)
{
    if (files_lock == nullptr || folder_lists == nullptr || game == nullptr || full == nullptr) {
        return false;
    }
    const size_t base = strlen(game->data_dir);
    if (strncasecmp(full, game->data_dir, base) != 0 || full[base] != '/') {
        return false;
    }
    char dir[PATH_SIZE];
    for (size_t i = 0; i <= base; i++) {
        dir[i] = (char)tolower((unsigned char)game->data_dir[i]);
    }
    size_t dir_length = base;
    bool   missing    = false;
    xSemaphoreTakeRecursive(files_lock, portMAX_DELAY);
    for (const char* name = full + base + 1; *name != '\0';) {
        const char*  end    = strchr(name, '/');
        const size_t length = end != nullptr ? (size_t)(end - name) : strlen(name);
        if (length == 2 && name[0] == '.' && name[1] == '.') {
            break;  // not followed: the card answers
        }
        if (length > 0 && !(length == 1 && name[0] == '.')) {
            const folder_names* list = folder_list(dir);
            if (list == nullptr) {
                break;
            }
            if (!std::binary_search(list->hashes, list->hashes + list->count, name_hash(name, length))) {
                missing = true;
                break;
            }
            if (end == nullptr || dir_length + 1 + length >= sizeof(dir)) {
                break;
            }
            dir[dir_length++] = '/';
            for (size_t i = 0; i < length; i++) {
                dir[dir_length++] = (char)tolower((unsigned char)name[i]);
            }
            dir[dir_length] = '\0';
        }
        if (end == nullptr) {
            break;
        }
        name = end + 1;
    }
    xSemaphoreGiveRecursive(files_lock);
    return missing;
}

static void files_start(void)
{
    folder_lists = (folder_names*)heap_caps_calloc(FOLDER_LISTS, sizeof(folder_names), MALLOC_CAP_SPIRAM);
    files_lock   = xSemaphoreCreateRecursiveMutex();
}

int __real_access(const char* path, int mode);
int __wrap_access(const char* path, int mode)
{
    char        buf[PATH_SIZE];
    const char* full = absolute(path, buf);
    if (path_missing(full)) {
        errno = ENOENT;
        return -1;
    }
    FILE_CALL_START();
    const int r = __real_access(full, mode);
    FILE_CALL_DONE("access", path);
    return r;
}

int __real_unlink(const char* path);
int __wrap_unlink(const char* path)
{
    char buf[PATH_SIZE];
    files_changed();
    return __real_unlink(absolute(path, buf));
}

int __real_remove(const char* path);
int __wrap_remove(const char* path)
{
    char buf[PATH_SIZE];
    files_changed();
    return __real_remove(absolute(path, buf));
}

int __real_rename(const char* from, const char* to);
int __wrap_rename(const char* from, const char* to)
{
    char a[PATH_SIZE], b[PATH_SIZE];
    files_changed();
    return __real_rename(absolute(from, a), absolute(to, b));
}

// ESP-IDF has no working folder. Fallout 2 (xbaseOpen) checks that its
// "data" folder is there with getcwd() and chdir(): without these, data/
// is never searched, and saved games go to a SAVEGAME folder in the top
// folder that is not there ("Error saving game"). getcwd() gives the
// game's folder; chdir() changes nothing, and succeeds for a folder.
char* __wrap_getcwd(char* buf, size_t size)
{
    const char* dir = game != nullptr ? game->data_dir : "/";
    if (buf == nullptr || size <= strlen(dir)) {
        errno = buf == nullptr ? EINVAL : ERANGE;
        return nullptr;
    }
    strcpy(buf, dir);
    return buf;
}

int __wrap_chdir(const char* path)
{
    char        buf[PATH_SIZE];
    struct stat st;
    if (__real_stat(absolute(path, buf), &st) != 0) {
        return -1;
    }
    if (!S_ISDIR(st.st_mode)) {
        errno = ENOTDIR;
        return -1;
    }
    return 0;
}

int __real_mkdir(const char* path, mode_t mode);
int __wrap_mkdir(const char* path, mode_t mode)
{
    char buf[PATH_SIZE];
    files_changed();
    return __real_mkdir(absolute(path, buf), mode);
}

}  // extern "C"
