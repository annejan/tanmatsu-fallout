// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: MIT
//
// SDL2 audio for Fallout CE (audio_engine.cc).
//
// The game opens one device at 22050 Hz, signed 16 bit, stereo, and mixes
// in its callback. The codec runs at 44100 Hz (audio_out.c): its task asks
// for codec frames, made from blocks the callback fills, with linear
// interpolation between the game's samples. After tanmatsu-devilutionx's
// port/sdl12_audio.c.
//
// Each sound goes through an SDL_AudioStream, one source frame at a time
// (audio_engine.cc, audioEngineMixin()): from 8 or 16 bit, mono or stereo,
// at the sound's rate, to the device's format. The stream here converts to
// signed 16-bit stereo at the device's rate, holding the last frame for
// rates below it.

#include <SDL.h>

#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

#include "audio_out.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

static char const TAG[] = "sdl-audio";

#define DEVICE_ID 1

static SemaphoreHandle_t lock;  // the device lock, recursive
static SDL_AudioSpec     spec;  // what the game got
static volatile bool     opened;
static volatile bool     paused = true;
static bool              task_started;

static Uint8*   block;  // one callback's worth, S16 stereo
static int      block_frames;
static int      block_bytes;
static uint32_t step;  // game frames per codec frame, 16.16
static uint32_t pos;
static int      frames_in_block;
static int16_t  prev_l, prev_r;

static inline void read_frame(int i, int16_t* l, int16_t* r)
{
    if (i < 0) {
        *l = prev_l;
        *r = prev_r;
        return;
    }
    const int16_t* p = (const int16_t*)block + i * 2;
    *l               = p[0];
    *r               = p[1];
}

static void refill(void)
{
    if (frames_in_block > 0) {
        read_frame(frames_in_block - 1, &prev_l, &prev_r);
    }
    memset(block, 0, block_bytes);
    if (opened && !paused && spec.callback != NULL) {
        spec.callback(spec.userdata, block, block_bytes);
    }
    frames_in_block = block_frames;
}

static void fill(int16_t* out, int frames)
{
    xSemaphoreTakeRecursive(lock, portMAX_DELAY);
    if (!opened || paused || block == NULL) {
        xSemaphoreGiveRecursive(lock);
        memset(out, 0, (size_t)frames * 2 * sizeof(int16_t));
        return;
    }
    for (int n = 0; n < frames; n++) {
        int i = (int)(pos >> 16);
        while (i >= frames_in_block) {
            pos -= (uint32_t)frames_in_block << 16;
            refill();
            i = (int)(pos >> 16);
        }
        int16_t l0, r0, l1, r1;
        read_frame(i - 1, &l0, &r0);
        read_frame(i, &l1, &r1);
        const int32_t t = (int32_t)(pos & 0xFFFF);
        out[2 * n]      = (int16_t)(l0 + (int32_t)(((int64_t)(l1 - l0) * t) >> 16));
        out[2 * n + 1]  = (int16_t)(r0 + (int32_t)(((int64_t)(r1 - r0) * t) >> 16));
        pos += step;
    }
    xSemaphoreGiveRecursive(lock);
}

SDL_AudioDeviceID SDL_OpenAudioDevice(const char* device, int iscapture, const SDL_AudioSpec* desired,
                                      SDL_AudioSpec* obtained, int allowed_changes)
{
    (void)device;
    (void)iscapture;
    (void)allowed_changes;
    if (lock == NULL) {
        lock = xSemaphoreCreateRecursiveMutex();
    }
    if (lock == NULL || desired == NULL || desired->freq <= 0) {
        return 0;
    }
    if (!task_started) {
        if (audio_out_start(fill) != ESP_OK) {
            SDL_SetError("Could not start the codec");
            return 0;
        }
        task_started = true;
    }
    SDL_AudioSpec want = *desired;
    want.format        = AUDIO_S16SYS;
    want.channels      = 2;
    want.silence       = 0;
    if (want.samples == 0) {
        want.samples = 1024;
    }
    want.size              = (Uint32)want.samples * 4;
    Uint8* new_block       = (Uint8*)heap_caps_malloc(want.size, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (new_block == NULL) {
        SDL_OutOfMemory();
        return 0;
    }
    xSemaphoreTakeRecursive(lock, portMAX_DELAY);
    Uint8* old      = block;
    spec            = want;
    block           = new_block;
    block_frames    = want.samples;
    block_bytes     = (int)want.size;
    step            = (uint32_t)(((uint64_t)spec.freq << 16) / AUDIO_SAMPLE_RATE);
    pos             = 0;
    frames_in_block = 0;
    prev_l = prev_r = 0;
    paused          = true;
    opened          = true;
    xSemaphoreGiveRecursive(lock);
    free(old);
    if (obtained != NULL) {
        *obtained = spec;
    }
    ESP_LOGI(TAG, "Opened %d Hz, S16 stereo, %d frames per block", spec.freq, block_frames);
    return DEVICE_ID;
}

void SDL_PauseAudioDevice(SDL_AudioDeviceID dev, int pause_on)
{
    (void)dev;
    paused = pause_on != 0;
}

void SDL_CloseAudioDevice(SDL_AudioDeviceID dev)
{
    (void)dev;
    if (lock == NULL) {
        return;
    }
    xSemaphoreTakeRecursive(lock, portMAX_DELAY);
    opened = false;
    paused = true;
    xSemaphoreGiveRecursive(lock);
}

void SDL_LockAudioDevice(SDL_AudioDeviceID dev)
{
    (void)dev;
    if (lock != NULL) {
        xSemaphoreTakeRecursive(lock, portMAX_DELAY);
    }
}

void SDL_UnlockAudioDevice(SDL_AudioDeviceID dev)
{
    (void)dev;
    if (lock != NULL) {
        xSemaphoreGiveRecursive(lock);
    }
}

// Mixes S16 samples at a volume of 0 to SDL_MIX_MAXVOLUME, with clipping.
void SDL_MixAudioFormat(Uint8* dst, const Uint8* src, SDL_AudioFormat format, Uint32 len, int volume)
{
    (void)format;
    int16_t*       d = (int16_t*)dst;
    const int16_t* s = (const int16_t*)src;
    for (Uint32 i = 0; i < len / 2; i++) {
        const int v = d[i] + (s[i] * volume) / SDL_MIX_MAXVOLUME;
        d[i]        = (int16_t)(v > 32767 ? 32767 : (v < -32768 ? -32768 : v));
    }
}

// Audio streams

struct _SDL_AudioStream {
    SDL_AudioFormat src_format;
    int             src_channels;
    int             src_rate;
    int             dst_rate;
    uint32_t        step;  // source frames per output frame, 16.16
    uint32_t        phase;
    int16_t         last_l, last_r;  // the newest source frame
    int16_t*        out;             // converted frames, S16 stereo
    int             out_frames, out_cap;
};

SDL_AudioStream* SDL_NewAudioStream(const SDL_AudioFormat src_format, const Uint8 src_channels, const int src_rate,
                                    const SDL_AudioFormat dst_format, const Uint8 dst_channels, const int dst_rate)
{
    (void)dst_format;
    (void)dst_channels;
    SDL_AudioStream* s = (SDL_AudioStream*)calloc(1, sizeof(SDL_AudioStream));
    if (s == NULL) {
        SDL_OutOfMemory();
        return NULL;
    }
    s->src_format   = src_format;
    s->src_channels = src_channels;
    s->src_rate     = src_rate > 0 ? src_rate : dst_rate;
    s->dst_rate     = dst_rate;
    s->step         = (uint32_t)(((uint64_t)s->src_rate << 16) / (dst_rate > 0 ? dst_rate : 1));
    return s;
}

void SDL_FreeAudioStream(SDL_AudioStream* s)
{
    if (s != NULL) {
        free(s->out);
        free(s);
    }
}

static bool out_reserve(SDL_AudioStream* s, int frames)
{
    if (s->out_frames + frames <= s->out_cap) {
        return true;
    }
    int cap = s->out_cap ? s->out_cap * 2 : 256;
    while (cap < s->out_frames + frames) {
        cap *= 2;
    }
    int16_t* p = (int16_t*)realloc(s->out, (size_t)cap * 4);
    if (p == NULL) {
        return false;
    }
    s->out     = p;
    s->out_cap = cap;
    return true;
}

// Takes source frames; makes output frames at the device's rate. Each
// source frame covers 65536 / step output frames: zero-order hold, which
// for the game's 22050 Hz sounds on a 22050 Hz device is a plain copy.
int SDL_AudioStreamPut(SDL_AudioStream* s, const void* buf, int len)
{
    if (s == NULL || buf == NULL || len < 0) {
        return -1;
    }
    const bool is16       = SDL_AUDIO_BITSIZE(s->src_format) == 16;
    const int  frame_size = (is16 ? 2 : 1) * s->src_channels;
    const int  frames     = len / frame_size;
    for (int f = 0; f < frames; f++) {
        int16_t l, r;
        if (is16) {
            const int16_t* p = (const int16_t*)buf + f * s->src_channels;
            l                = p[0];
            r                = s->src_channels > 1 ? p[1] : l;
        } else {
            const Uint8* p = (const Uint8*)buf + f * s->src_channels;
            // AUDIO_S8 is signed; AUDIO_U8 has its zero at 128.
            const bool sgn = SDL_AUDIO_ISSIGNED(s->src_format);
            const int  v0  = sgn ? (int)(int8_t)p[0] : (int)p[0] - 128;
            const int  v1  = s->src_channels > 1 ? (sgn ? (int)(int8_t)p[1] : (int)p[1] - 128) : v0;
            l              = (int16_t)(v0 * 256);
            r              = (int16_t)(v1 * 256);
        }
        s->last_l = l;
        s->last_r = r;
        // Output frames until this source frame is used up.
        while (s->phase < 65536) {
            if (!out_reserve(s, 1)) {
                return -1;
            }
            s->out[s->out_frames * 2]     = l;
            s->out[s->out_frames * 2 + 1] = r;
            s->out_frames++;
            s->phase += s->step;
        }
        s->phase -= 65536;
    }
    return 0;
}

int SDL_AudioStreamGet(SDL_AudioStream* s, void* buf, int len)
{
    if (s == NULL || buf == NULL) {
        return -1;
    }
    int frames = len / 4;
    if (frames > s->out_frames) {
        frames = s->out_frames;
    }
    memcpy(buf, s->out, (size_t)frames * 4);
    memmove(s->out, s->out + frames * 2, (size_t)(s->out_frames - frames) * 4);
    s->out_frames -= frames;
    return frames * 4;
}

int SDL_AudioStreamAvailable(SDL_AudioStream* s)
{
    return s ? s->out_frames * 4 : 0;
}

void SDL_AudioStreamClear(SDL_AudioStream* s)
{
    if (s != NULL) {
        s->out_frames = 0;
        s->phase      = 0;
    }
}
