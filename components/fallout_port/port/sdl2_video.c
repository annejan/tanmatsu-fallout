// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: MIT
//
// SDL2 video for Fallout CE, on the badge's panel.
//
// The engine draws into an 8-bit surface with a palette (gSdlSurface in
// plib/gnw/svga.cc), blits it to a 32-bit "texture surface", and then
// calls SDL_UpdateTexture, SDL_RenderCopy and SDL_RenderPresent. Here the
// blit to a 32-bit surface converts nothing: it remembers the 8-bit
// surface. SDL_RenderPresent has the PPA's blending engine turn that
// surface into an RGB565 picture through its palette (reading it as L8,
// components/esp_driver_ppa) and hands the picture to display.c, whose
// task rotates it onto the panel and flips on the panel's refresh signal.
// Without the PPA the CPU converts. After tanmatsu-devilutionx's
// port/sdl12_video.c.

#include <SDL.h>

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "crashlog.h"
#include "display.h"
#include "driver/ppa.h"
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "sdl2_tanmatsu.h"

static char const TAG[] = "sdl-video";

struct SDL_Window {
    int w, h;
};
struct SDL_Renderer {
    int dummy;
};
struct SDL_Texture {
    Uint32 format;
    int    w, h;
};
struct SDL_Cursor {
    int dummy;
};

// The 8-bit surface the game blitted last; shown at SDL_RenderPresent.
static SDL_Surface* frame;
// Something was drawn since the last present. The game presents in every
// loop, also when nothing changed; a present that changes nothing costs a
// PPA conversion and rotation (about 2 MB of PSRAM traffic) for nothing.
// While the game loads from the card, that traffic made the panel's DMA
// run short of PSRAM (light-blue flashes: a bridge underrun,
// esp_lcd_panel_dpi.c "underrun happens").
static bool     frame_dirty;
static unsigned shown_palette_version;

static ppa_client_handle_t blend_client;  // NULL: the CPU converts
static Uint16*             pictures[2];   // RGB565, alternating
static int                 back;
static int                 picture_w, picture_h;  // the game's screen; the pictures hold this many pixels
static int                 shown_w, shown_h;      // what the panel is set up for now

// A film frame (int/movie.cc blits it from a surface of its own into the
// game's screen, at its own size): shown alone, scaled up by the PPA to
// the largest size that fits the panel.
static SDL_Surface* film_src;
static SDL_Rect     film_rect;
static bool         film_this_frame;
// Fallout 2 draws its films into the game's screen itself (movie.cc,
// patched by components/fallout2): film_rect is then a part of the screen.
static bool film_in_screen;
static bool                display_ready;
static unsigned            frame_number;

static Uint32 clut[256];  // ARGB8888, for the PPA
static Uint16 lut[256];   // RGB565, for the CPU

static bool    show_fps;
static int     fps_now, fps_count;
static int64_t fps_second_start;
#ifndef FO_RELEASE
static int64_t stat_convert_us, stat_present_us, stat_start;
static int     stat_frames;
#endif

static inline int64_t now_us(void)
{
    return esp_timer_get_time();
}

// Surfaces

static SDL_PixelFormat* new_format(Uint32 format, int depth)
{
    SDL_PixelFormat* f = (SDL_PixelFormat*)calloc(1, sizeof(SDL_PixelFormat));
    if (f == NULL) {
        return NULL;
    }
    // As in SDL: a named format decides the size. SDL_PIXELFORMAT_RGB888
    // has 24 bits in 4 bytes.
    f->format        = format;
    f->BitsPerPixel  = (Uint8)(format ? SDL_BITSPERPIXEL(format) : depth);
    f->BytesPerPixel = (Uint8)(format ? SDL_BYTESPERPIXEL(format) : (depth + 7) / 8);
    f->refcount      = 1;
    if (f->BytesPerPixel == 1) {
        SDL_Palette* p = (SDL_Palette*)calloc(1, sizeof(SDL_Palette));
        SDL_Color*   c = (SDL_Color*)calloc(256, sizeof(SDL_Color));
        if (p == NULL || c == NULL) {
            free(p);
            free(c);
            free(f);
            return NULL;
        }
        for (int i = 0; i < 256; i++) {
            c[i].r = c[i].g = c[i].b = (Uint8)i;
            c[i].a                   = 255;
        }
        p->ncolors  = 256;
        p->colors   = c;
        p->version  = 1;
        p->refcount = 1;
        f->palette  = p;
    } else if (f->BytesPerPixel == 4) {
        f->Rmask  = 0x00FF0000;
        f->Gmask  = 0x0000FF00;
        f->Bmask  = 0x000000FF;
        f->Rshift = 16;
        f->Gshift = 8;
    }
    return f;
}

static SDL_Surface* new_surface(int w, int h, int depth, Uint32 format)
{
    if (depth != 8 && depth != 16 && depth != 24 && depth != 32) {
        SDL_SetError("No %d-bit surfaces", depth);
        return NULL;
    }
    SDL_Surface* s = (SDL_Surface*)calloc(1, sizeof(SDL_Surface));
    if (s == NULL) {
        return NULL;
    }
    s->format = new_format(format, depth);
    if (s->format == NULL) {
        free(s);
        return NULL;
    }
    s->w           = w;
    s->h           = h;
    s->pitch       = (w * s->format->BytesPerPixel + 3) & ~3;
    s->refcount    = 1;
    s->clip_rect.w = w;
    s->clip_rect.h = h;
    // The 8-bit screen is read by the PPA: 64-byte aligned, in PSRAM. A
    // 32-bit "texture surface" gets no pixels at all: nothing reads them.
    if (s->format->BytesPerPixel == 4 && w * h > 64 * 64) {
        s->flags |= SDL_PREALLOC;
        return s;
    }
    const size_t size = (size_t)s->pitch * (h > 0 ? h : 1);
    s->pixels         = heap_caps_aligned_calloc(64, 1, size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (s->pixels == NULL) {
        ESP_LOGW(TAG, "No memory for a %dx%d surface of %d bits", w, h, depth);
        free(s->format);
        free(s);
        SDL_OutOfMemory();
        return NULL;
    }
    return s;
}

SDL_Surface* SDL_CreateRGBSurface(Uint32 flags, int width, int height, int depth, Uint32 Rmask, Uint32 Gmask,
                                  Uint32 Bmask, Uint32 Amask)
{
    (void)flags;
    (void)Rmask;
    (void)Gmask;
    (void)Bmask;
    (void)Amask;
    return new_surface(width, height, depth, depth == 8 ? SDL_PIXELFORMAT_INDEX8 : 0);
}

SDL_Surface* SDL_CreateRGBSurfaceWithFormat(Uint32 flags, int width, int height, int depth, Uint32 format)
{
    (void)flags;
    return new_surface(width, height, depth, format);
}

void SDL_FreeSurface(SDL_Surface* s)
{
    if (s == NULL || --s->refcount > 0) {
        return;
    }
    if (s == frame) {
        frame = NULL;
    }
    if (s == film_src) {
        film_src        = NULL;
        film_this_frame = false;
    }
    if ((s->flags & SDL_PREALLOC) == 0) {
        heap_caps_free(s->pixels);
    }
    if (s->format != NULL) {
        if (s->format->palette != NULL) {
            free(s->format->palette->colors);
            free(s->format->palette);
        }
        free(s->format);
    }
    free(s);
}

int SDL_LockSurface(SDL_Surface* s)
{
    if (s != NULL) {
        s->locked++;
    }
    return 0;
}

void SDL_UnlockSurface(SDL_Surface* s)
{
    if (s != NULL && s->locked > 0) {
        s->locked--;
    }
}

int SDL_SetPaletteColors(SDL_Palette* palette, const SDL_Color* colors, int first, int ncolors)
{
    if (palette == NULL || colors == NULL) {
        return -1;
    }
    for (int i = 0; i < ncolors && first + i < palette->ncolors; i++) {
        palette->colors[first + i] = colors[i];
    }
    palette->version++;
    return 0;
}

int SDL_SetSurfacePalette(SDL_Surface* s, SDL_Palette* palette)
{
    if (s == NULL || s->format == NULL || s->format->palette == NULL || palette == NULL) {
        return -1;
    }
    return SDL_SetPaletteColors(s->format->palette, palette->colors, 0, palette->ncolors);
}

// SDL's blit, clipped to the destination. Between surfaces of the same
// depth it copies. To a 32-bit surface from an 8-bit one it remembers the
// 8-bit surface for SDL_RenderPresent: the game's whole picture is in it.
int SDL_UpperBlit(SDL_Surface* src, const SDL_Rect* srcrect, SDL_Surface* dst, SDL_Rect* dstrect)
{
    if (src == NULL || dst == NULL) {
        return SDL_SetError("SDL_UpperBlit: passed a NULL surface");
    }
    if (src->format->BytesPerPixel == 1 && dst->format->BytesPerPixel > 1) {
        frame       = src;
        frame_dirty = true;
        return 0;
    }
    if (src->format->BytesPerPixel != dst->format->BytesPerPixel || src->pixels == NULL || dst->pixels == NULL) {
        return SDL_SetError("No blit from %d to %d bits", src->format->BitsPerPixel, dst->format->BitsPerPixel);
    }
    int sx = srcrect ? srcrect->x : 0, sy = srcrect ? srcrect->y : 0;
    int w = srcrect ? srcrect->w : src->w, h = srcrect ? srcrect->h : src->h;
    int dx = dstrect ? dstrect->x : 0, dy = dstrect ? dstrect->y : 0;
    if (sx < 0) {
        w += sx;
        dx -= sx;
        sx = 0;
    }
    if (sy < 0) {
        h += sy;
        dy -= sy;
        sy = 0;
    }
    if (sx + w > src->w) w = src->w - sx;
    if (sy + h > src->h) h = src->h - sy;
    if (dx < 0) {
        w += dx;
        sx -= dx;
        dx = 0;
    }
    if (dy < 0) {
        h += dy;
        sy -= dy;
        dy = 0;
    }
    if (dx + w > dst->w) w = dst->w - dx;
    if (dy + h > dst->h) h = dst->h - dy;
    if (w <= 0 || h <= 0) {
        return 0;
    }
    const int bpp = src->format->BytesPerPixel;
    if (bpp == 1 && src != dst && dst->w == picture_w && dst->h == picture_h && (w < dst->w || h < dst->h) &&
        src->pitch == src->w) {
        film_src        = src;
        film_rect       = (SDL_Rect){sx, sy, w, h};
        film_this_frame = true;
    }
    for (int y = 0; y < h; y++) {
        memmove((Uint8*)dst->pixels + (dy + y) * dst->pitch + dx * bpp,
                (const Uint8*)src->pixels + (sy + y) * src->pitch + sx * bpp, (size_t)w * bpp);
    }
    return 0;
}

// Window, renderer, texture: there is one panel, and SDL_RenderPresent
// does the work.

SDL_Window* SDL_CreateWindow(const char* title, int x, int y, int w, int h, Uint32 flags)
{
    (void)title;
    (void)x;
    (void)y;
    (void)flags;
    SDL_Window* win = (SDL_Window*)calloc(1, sizeof(SDL_Window));
    if (win != NULL) {
        win->w = w;
        win->h = h;
    }
    ESP_LOGI(TAG, "Window %dx%d", w, h);
    return win;
}

void SDL_DestroyWindow(SDL_Window* window)
{
    free(window);
}

void SDL_SetWindowTitle(SDL_Window* window, const char* title)
{
    (void)window;
    (void)title;
}

SDL_Renderer* SDL_CreateRenderer(SDL_Window* window, int index, Uint32 flags)
{
    (void)window;
    (void)index;
    (void)flags;
    return (SDL_Renderer*)calloc(1, sizeof(SDL_Renderer));
}

void SDL_DestroyRenderer(SDL_Renderer* renderer)
{
    free(renderer);
}

// The size of the game's picture: the pictures and the panel layout follow it.
int SDL_RenderSetLogicalSize(SDL_Renderer* renderer, int w, int h)
{
    (void)renderer;
    if (w == picture_w && h == picture_h && display_ready) {
        return 0;
    }
    Uint16* p0 = display_alloc_buffer(w, h);
    Uint16* p1 = display_alloc_buffer(w, h);
    if (p0 == NULL || p1 == NULL) {
        heap_caps_free(p0);
        heap_caps_free(p1);
        return SDL_OutOfMemory();
    }
    if (display_ready) {
        display_present_wait();
    }
    display_set_pixel_aspect(1.0f);
    esp_err_t res = display_ready ? display_set_picture_size(w, h) : display_init(w, h);
    if (res != ESP_OK) {
        heap_caps_free(p0);
        heap_caps_free(p1);
        return SDL_SetError("Display set-up failed: %s", esp_err_to_name(res));
    }
    for (int i = 0; i < 2; i++) {
        heap_caps_free(pictures[i]);
    }
    pictures[0]   = p0;
    pictures[1]   = p1;
    back          = 0;
    picture_w     = w;
    picture_h     = h;
    shown_w       = w;
    shown_h       = h;
    display_ready = true;
    if (blend_client == NULL) {
        const ppa_client_config_t config = {
            .oper_type             = PPA_OPERATION_BLEND,
            .max_pending_trans_num = 1,
        };
        if (ppa_register_client(&config, &blend_client) != ESP_OK) {
            ESP_LOGW(TAG, "No PPA blend client, converting with the CPU");
            blend_client = NULL;
        }
    }
    ESP_LOGI(TAG, "Picture %dx%d", w, h);
    return 0;
}

SDL_Texture* SDL_CreateTexture(SDL_Renderer* renderer, Uint32 format, int access, int w, int h)
{
    (void)renderer;
    (void)access;
    SDL_Texture* t = (SDL_Texture*)calloc(1, sizeof(SDL_Texture));
    if (t != NULL) {
        t->format = format;
        t->w      = w;
        t->h      = h;
    }
    return t;
}

void SDL_DestroyTexture(SDL_Texture* texture)
{
    free(texture);
}

int SDL_QueryTexture(SDL_Texture* texture, Uint32* format, int* access, int* w, int* h)
{
    if (texture == NULL) {
        return -1;
    }
    if (format) *format = texture->format;
    if (access) *access = SDL_TEXTUREACCESS_STREAMING;
    if (w) *w = texture->w;
    if (h) *h = texture->h;
    return 0;
}

int SDL_UpdateTexture(SDL_Texture* texture, const SDL_Rect* rect, const void* pixels, int pitch)
{
    (void)texture;
    (void)rect;
    (void)pixels;
    (void)pitch;
    return 0;
}

int SDL_RenderClear(SDL_Renderer* renderer)
{
    (void)renderer;
    return 0;
}

int SDL_RenderCopy(SDL_Renderer* renderer, SDL_Texture* texture, const SDL_Rect* srcrect, const SDL_Rect* dstrect)
{
    (void)renderer;
    (void)texture;
    (void)srcrect;
    (void)dstrect;
    return 0;
}

// The colour conversion

static IRAM_ATTR __attribute__((noinline)) void convert_cpu(Uint16* out, const Uint8* in, int n)
{
    int i = 0;
    if ((((uintptr_t)in | (uintptr_t)out) & 3) == 0) {
        for (; i + 4 <= n; i += 4) {
            const uint32_t p = *(const uint32_t*)(in + i);
            uint32_t*      q = (uint32_t*)(out + i);
            q[0]             = lut[p & 0xFF] | ((uint32_t)lut[(p >> 8) & 0xFF] << 16);
            q[1]             = lut[(p >> 16) & 0xFF] | ((uint32_t)lut[p >> 24] << 16);
        }
    }
    for (; i < n; i++) {
        out[i] = lut[in[i]];
    }
}

// The rectangle r of the 8-bit surface s into `picture` (r.w x r.h).
static bool convert_ppa(Uint16* picture, const SDL_Surface* s, SDL_Rect r)
{
    if (blend_client == NULL || s->pitch != s->w) {
        return false;
    }
    const ppa_in_pic_blk_config_t in = {
        .buffer         = s->pixels,
        .pic_w          = (uint32_t)s->w,
        .pic_h          = (uint32_t)s->h,
        .block_w        = (uint32_t)r.w,
        .block_h        = (uint32_t)r.h,
        .block_offset_x = (uint32_t)r.x,
        .block_offset_y = (uint32_t)r.y,
        .blend_cm       = PPA_BLEND_COLOR_MODE_A8,  // read as L8 through the table
    };
    const ppa_blend_oper_config_t op = {
        .in_bg = in,
        .in_fg = in,
        .out =
            {
                .buffer      = picture,
                .buffer_size = ((size_t)picture_w * picture_h * 2 + 63) & ~(size_t)63,  // display_alloc_buffer()
                .pic_w       = (uint32_t)r.w,
                .pic_h       = (uint32_t)r.h,
                .blend_cm    = PPA_BLEND_COLOR_MODE_RGB565,
            },
        .bg_alpha_update_mode = PPA_ALPHA_FIX_VALUE,
        .bg_alpha_fix_val     = 255,
        .fg_alpha_update_mode = PPA_ALPHA_FIX_VALUE,
        .fg_alpha_fix_val     = 255,
        .mode                 = PPA_TRANS_MODE_BLOCKING,
    };
    ppa_blend_set_l8_clut(clut);
    const esp_err_t res = ppa_do_blend(blend_client, &op);
    ppa_blend_set_l8_clut(NULL);
    if (res != ESP_OK) {
        ESP_LOGW(TAG, "PPA blend failed (%s), converting with the CPU", esp_err_to_name(res));
        ppa_unregister_client(blend_client);
        blend_client = NULL;
        return false;
    }
    return true;
}

// A 3x5 digit font for the frame rate, one bit for each pixel, top row first.
static const Uint16 digit_font[10] = {
    075557, 022222, 071747, 071717, 055711, 074717, 074757, 071111, 075757, 075717,
};

static void draw_fps(Uint16* picture, int w)
{
    char text[8];
    int  len = snprintf(text, sizeof(text), "%d", fps_now);
    for (int c = 0; c < len; c++) {
        const Uint16 glyph = digit_font[text[c] - '0'];
        for (int y = 0; y < 5; y++) {
            for (int x = 0; x < 3; x++) {
                const bool on = (glyph >> (14 - (y * 3 + x))) & 1;
                for (int sy = 0; sy < 2; sy++) {
                    Uint16* p = picture + (2 + y * 2 + sy) * w + 2 + c * 8 + x * 2;
                    p[0] = p[1] = on ? 0xFFFF : 0;
                }
            }
        }
    }
}

void SDL_RenderPresent(SDL_Renderer* renderer)
{
    (void)renderer;
    crashlog_progress();
    SDL_Surface* s = frame;
    if (s == NULL || !display_ready || s->w != picture_w || s->h != picture_h) {
#ifndef FO_RELEASE
        static int64_t last_skip_log;
        if (esp_timer_get_time() - last_skip_log > 1000000) {
            last_skip_log = esp_timer_get_time();
            ESP_LOGW(TAG, "Present skipped: frame %p %dx%d, picture %dx%d", (void*)s, s ? s->w : 0, s ? s->h : 0,
                     picture_w, picture_h);
        }
#endif
        return;
    }
    const SDL_Palette* pal = s->format->palette;
    if (!frame_dirty && !film_this_frame && pal->version == shown_palette_version) {
        return;  // nothing new to show
    }
    frame_dirty           = false;
    shown_palette_version = pal->version;
#ifndef FO_RELEASE
    const int64_t t0 = esp_timer_get_time();
#endif
    // The palette, as the PPA and the CPU want it.
    for (int i = 0; i < 256; i++) {
        const SDL_Color c = pal->colors[i];
        clut[i]           = 0xFF000000u | ((Uint32)c.r << 16) | ((Uint32)c.g << 8) | c.b;
        lut[i]            = (Uint16)(((c.r >> 3) << 11) | ((c.g >> 2) << 5) | (c.b >> 3));
    }
#ifndef FO_RELEASE
    // A frame that is all one colour (looking for light-blue flashes):
    // nine pixels on a grid, logged at most once a second.
    {
        const Uint8* px = (const Uint8*)s->pixels;
        const Uint8  i0 = px[(s->h / 4) * s->pitch + s->w / 4];
        bool         uniform = true;
        for (int gy = 1; gy <= 3 && uniform; gy++) {
            for (int gx = 1; gx <= 3; gx++) {
                if (px[(s->h * gy / 4) * s->pitch + s->w * gx / 4] != i0) {
                    uniform = false;
                    break;
                }
            }
        }
        static int64_t last_uniform_log;
        const SDL_Color c = pal->colors[i0];
        if (uniform && (c.r | c.g | c.b) != 0 && now_us() - last_uniform_log > 1000000) {
            last_uniform_log = now_us();
            ESP_LOGW(TAG, "Uniform frame %u: index %u = %u,%u,%u", frame_number, i0, c.r, c.g, c.b);
        }
    }
#endif
    // A film frame this time: show only the film, scaled to the panel.
    const SDL_Surface* src = s;
    SDL_Rect           r   = {0, 0, s->w, s->h};
    if (film_this_frame && film_src != NULL) {
        src = film_src;
        r   = film_rect;
    } else if (film_this_frame && film_in_screen) {
        r = film_rect;
    }
    film_this_frame = false;
    film_in_screen  = false;
    if (r.w != shown_w || r.h != shown_h) {
        display_present_wait();
        if (display_set_picture_size(r.w, r.h) == ESP_OK) {
            shown_w = r.w;
            shown_h = r.h;
            ESP_LOGI(TAG, "Showing %dx%d%s", r.w, r.h, (src != s || r.w != s->w || r.h != s->h) ? " (a film)" : "");
        } else {
            src = s;
            r   = (SDL_Rect){0, 0, s->w, s->h};
        }
    }
    Uint16* picture = pictures[back];
    if (!convert_ppa(picture, src, r)) {
        for (int y = 0; y < r.h; y++) {
            convert_cpu(picture + y * r.w, (const Uint8*)src->pixels + (r.y + y) * src->pitch + r.x, r.w);
        }
    }
    if (show_fps && r.w >= 40 && r.h >= 20) {
        draw_fps(picture, r.w);
    }
#ifndef FO_RELEASE
    const int64_t t1 = esp_timer_get_time();
#endif
    // Returns once the previous picture is on the panel.
    display_present_async(picture);
    back ^= 1;
    frame_number++;

    const int64_t now = esp_timer_get_time();
    fps_count++;
    if (now - fps_second_start >= 1000000) {
        fps_now          = (int)((fps_count * 1000000LL + 500000) / (now - fps_second_start));
        fps_count        = 0;
        fps_second_start = now;
    }
#ifndef FO_RELEASE
    stat_convert_us += t1 - t0;
    stat_present_us += esp_timer_get_time() - t1;
    stat_frames++;
    if (stat_start == 0) {
        stat_start = now;
        stat_frames = 0;
        stat_convert_us = stat_present_us = 0;
    } else if (now - stat_start >= 5000000) {
        const double frame_ms = (now - stat_start) / 1000.0 / stat_frames;
        ESP_LOGI(TAG, "%.1f fps at %dx%d: %.1f ms a frame, %.1f colour conversion, %.1f waiting for the panel",
                 1000.0 / frame_ms, s->w, s->h, frame_ms, stat_convert_us / 1000.0 / stat_frames,
                 stat_present_us / 1000.0 / stat_frames);
        stat_start = now;
        stat_frames = 0;
        stat_convert_us = stat_present_us = 0;
    }
#endif
}

unsigned sdl2_video_frame_number(void)
{
    return frame_number;
}

void sdl2_video_toggle_fps(void)
{
    show_fps = !show_fps;
}

void sdl2_video_size(int* w, int* h)
{
    *w = picture_w ? picture_w : 640;
    *h = picture_h ? picture_h : 480;
}

// Cursors: the game draws its own.

SDL_Cursor* SDL_CreateSystemCursor(SDL_SystemCursor id)
{
    (void)id;
    static SDL_Cursor cursor;
    return &cursor;
}

SDL_Cursor* SDL_GetCursor(void)
{
    return SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_ARROW);
}

void SDL_SetCursor(SDL_Cursor* cursor)
{
    (void)cursor;
}

void SDL_FreeCursor(SDL_Cursor* cursor)
{
    (void)cursor;
}

int SDL_ShowCursor(int toggle)
{
    (void)toggle;
    return SDL_DISABLE;
}

int SDL_ShowSimpleMessageBox(Uint32 flags, const char* title, const char* message, SDL_Window* window)
{
    (void)flags;
    (void)window;
    ESP_LOGE(TAG, "%s: %s", title ? title : "", message ? message : "");
    sdl2_tanmatsu_error_text(message);
    return 0;
}

// Fallout 2's films (see film_in_screen): the next present shows only this
// part of the game's screen.
void sdl2_video_film_rect(int x, int y, int w, int h)
{
    if (frame == NULL || x < 0 || y < 0 || w <= 0 || h <= 0 || x + w > frame->w || y + h > frame->h ||
        (w == frame->w && h == frame->h)) {
        return;
    }
    film_rect       = (SDL_Rect){x, y, w, h};
    film_in_screen  = true;
    film_this_frame = true;
}
