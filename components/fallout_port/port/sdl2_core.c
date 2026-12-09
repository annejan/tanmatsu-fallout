// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: MIT
//
// The parts of SDL2 that Fallout CE uses and that are not video, input or
// sound: start-up, errors, hints, time, timers and a few string functions.

#include <SDL.h>

#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

static char const TAG[] = "sdl-core";

// Start-up

static Uint32 initialized;

int SDL_Init(Uint32 flags)
{
    return SDL_InitSubSystem(flags);
}

int SDL_InitSubSystem(Uint32 flags)
{
    initialized |= flags;
    return 0;
}

void SDL_QuitSubSystem(Uint32 flags)
{
    initialized &= ~flags;
}

Uint32 SDL_WasInit(Uint32 flags)
{
    return initialized & (flags ? flags : 0xFFFFFFFFu);
}

void SDL_Quit(void)
{
    initialized = 0;
}

SDL_bool SDL_SetHint(const char* name, const char* value)
{
    (void)name;
    (void)value;
    return SDL_TRUE;
}

// Errors

static char error_text[256];

int SDL_SetError(SDL_PRINTF_FORMAT_STRING const char* fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(error_text, sizeof(error_text), fmt, ap);
    va_end(ap);
    ESP_LOGW(TAG, "%s", error_text);
    return -1;
}

const char* SDL_GetError(void)
{
    return error_text;
}

int SDL_Error(SDL_errorcode code)
{
    return SDL_SetError(code == SDL_ENOMEM ? "Out of memory" : "SDL error %d", (int)code);
}

// Time

Uint32 SDL_GetTicks(void)
{
    return (Uint32)(esp_timer_get_time() / 1000);
}

void SDL_Delay(Uint32 ms)
{
    // vTaskDelay() works in ticks of 10 ms: shorter waits round to zero
    // and the game would spin. Sleep the ticks there are, and busy-wait
    // the rest only for very short waits.
    const TickType_t ticks = pdMS_TO_TICKS(ms);
    if (ticks > 0) {
        vTaskDelay(ticks);
    } else if (ms > 0) {
        vTaskDelay(1);
    }
}

// Timers. esp_timer keeps the time; the callbacks run on a task of their
// own: the esp_timer task runs at priority 22 on the game's core with a
// small stack, and a callback of the game that loops there would stop the
// game. The callback returns the next interval, or 0 to stop.

typedef struct {
    SDL_TimerCallback  callback;
    void*              param;
    esp_timer_handle_t timer;
    SDL_TimerID        id;
} sdl_timer_t;

#define MAX_TIMERS 8
static sdl_timer_t   timers[MAX_TIMERS];
static SDL_TimerID   next_id = 1;
static QueueHandle_t timer_queue;  // ids of timers that are due

static void timer_due(void* arg)
{
    const SDL_TimerID id = ((sdl_timer_t*)arg)->id;
    xQueueSend(timer_queue, &id, 0);
}

static void timer_task(void* arg)
{
    (void)arg;
    SDL_TimerID id;
    for (;;) {
        if (xQueueReceive(timer_queue, &id, portMAX_DELAY) != pdTRUE) {
            continue;
        }
        for (int i = 0; i < MAX_TIMERS; i++) {
            sdl_timer_t* t = &timers[i];
            if (t->timer == NULL || t->id != id) {
                continue;
            }
            const Uint32 interval = t->callback(0, t->param);
            if (interval > 0 && t->timer != NULL && t->id == id) {
                esp_timer_start_once(t->timer, (uint64_t)interval * 1000);
            }
            break;
        }
    }
}

SDL_TimerID SDL_AddTimer(Uint32 interval, SDL_TimerCallback callback, void* param)
{
    if (timer_queue == NULL) {
        timer_queue = xQueueCreate(16, sizeof(SDL_TimerID));
        if (timer_queue == NULL ||
            xTaskCreatePinnedToCore(timer_task, "sdl-timers", 8192, NULL, 4, NULL, 1) != pdPASS) {
            SDL_SetError("Could not start the timer task");
            return 0;
        }
    }
    for (int i = 0; i < MAX_TIMERS; i++) {
        sdl_timer_t* t = &timers[i];
        if (t->timer != NULL) {
            continue;
        }
        t->callback                        = callback;
        t->param                           = param;
        t->id                              = next_id++;
        const esp_timer_create_args_t args = {.callback = timer_due, .arg = t, .name = "sdl-timer"};
        if (esp_timer_create(&args, &t->timer) != ESP_OK) {
            t->timer = NULL;
            return 0;
        }
        esp_timer_start_once(t->timer, (uint64_t)interval * 1000);
        return t->id;
    }
    SDL_SetError("No free timer");
    return 0;
}

SDL_bool SDL_RemoveTimer(SDL_TimerID id)
{
    for (int i = 0; i < MAX_TIMERS; i++) {
        sdl_timer_t* t = &timers[i];
        if (t->timer != NULL && t->id == id) {
            esp_timer_handle_t h = t->timer;
            t->timer             = NULL;
            esp_timer_stop(h);
            esp_timer_delete(h);
            return SDL_TRUE;
        }
    }
    return SDL_FALSE;
}

// Strings

int SDL_strcasecmp(const char* a, const char* b)
{
    return strcasecmp(a, b);
}

int SDL_strncasecmp(const char* a, const char* b, size_t n)
{
    return strncasecmp(a, b, n);
}

char* SDL_strdup(const char* s)
{
    return strdup(s);
}

char* SDL_strupr(char* s)
{
    for (char* p = s; *p; p++) {
        *p = (char)toupper((unsigned char)*p);
    }
    return s;
}

char* SDL_strlwr(char* s)
{
    for (char* p = s; *p; p++) {
        *p = (char)tolower((unsigned char)*p);
    }
    return s;
}

char* SDL_itoa(int value, char* str, int radix)
{
    char         buf[36];
    char*        p   = buf + sizeof(buf) - 1;
    unsigned int v   = (value < 0 && radix == 10) ? (unsigned int)(-value) : (unsigned int)value;
    *p               = '\0';
    do {
        const int d = (int)(v % (unsigned)radix);
        *--p        = (char)(d < 10 ? '0' + d : 'a' + d - 10);
        v /= (unsigned)radix;
    } while (v != 0);
    if (value < 0 && radix == 10) {
        *--p = '-';
    }
    strcpy(str, p);
    return str;
}

void SDL_free(void* mem)
{
    free(mem);
}

// Fallout 2's debugPrint() (debug.cc), when no other debug output is set:
// to the game's messages (stdout, which main.c points at stdout.txt).
void SDL_LogMessageV(int category, SDL_LogPriority priority, const char* fmt, va_list ap)
{
    (void)category;
    (void)priority;
    vfprintf(stdout, fmt, ap);
    fputc('\n', stdout);
}
