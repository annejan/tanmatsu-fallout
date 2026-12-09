// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: MIT
//
// SDL2 events for Fallout CE, made from the badge's keyboard and a USB
// mouse. After tanmatsu-devilutionx's port/sdl12_events.c.
//
// The game reads keys as SDL scancodes, and the mouse as relative motion
// with SDL_GetRelativeMouseState() (plib/gnw/dxinput.cc). Fallout is played
// with the mouse, so without one the badge keys make a pointer:
//   arrows        move the pointer (faster while held)
//   left space    left mouse button
//   right space   right mouse button (changes the cursor mode)
//   middle space  the space key (ends a turn in combat)
//   Fn + arrows   the arrow keys (scroll the map)
//   Fn + F1..F6   F7..F12
//   Fn + F        the frame rate on screen
// The volume keys change the speaker volume; the power button leaves.
// A USB mouse in the USB-A port (port/usb_mouse.c) works as on a PC.

#include <SDL.h>

#include <string.h>

#include "audio_out.h"
#include "bsp/input.h"
#include "crashlog.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "sdl2_tanmatsu.h"
#include "usb_mouse.h"


typedef struct {
    uint16_t pc;
    uint16_t sc;
} scancode_map_t;

// PC set 1 (BSP) to SDL scancode.
static const scancode_map_t scancode_map[] = {
    {BSP_INPUT_SCANCODE_ESC, SDL_SCANCODE_ESCAPE},
    {BSP_INPUT_SCANCODE_1, SDL_SCANCODE_1},
    {BSP_INPUT_SCANCODE_2, SDL_SCANCODE_2},
    {BSP_INPUT_SCANCODE_3, SDL_SCANCODE_3},
    {BSP_INPUT_SCANCODE_4, SDL_SCANCODE_4},
    {BSP_INPUT_SCANCODE_5, SDL_SCANCODE_5},
    {BSP_INPUT_SCANCODE_6, SDL_SCANCODE_6},
    {BSP_INPUT_SCANCODE_7, SDL_SCANCODE_7},
    {BSP_INPUT_SCANCODE_8, SDL_SCANCODE_8},
    {BSP_INPUT_SCANCODE_9, SDL_SCANCODE_9},
    {BSP_INPUT_SCANCODE_0, SDL_SCANCODE_0},
    {BSP_INPUT_SCANCODE_MINUS, SDL_SCANCODE_MINUS},
    {BSP_INPUT_SCANCODE_EQUAL, SDL_SCANCODE_EQUALS},
    {BSP_INPUT_SCANCODE_BACKSPACE, SDL_SCANCODE_BACKSPACE},
    {BSP_INPUT_SCANCODE_TAB, SDL_SCANCODE_TAB},
    {BSP_INPUT_SCANCODE_Q, SDL_SCANCODE_Q},
    {BSP_INPUT_SCANCODE_W, SDL_SCANCODE_W},
    {BSP_INPUT_SCANCODE_E, SDL_SCANCODE_E},
    {BSP_INPUT_SCANCODE_R, SDL_SCANCODE_R},
    {BSP_INPUT_SCANCODE_T, SDL_SCANCODE_T},
    {BSP_INPUT_SCANCODE_Y, SDL_SCANCODE_Y},
    {BSP_INPUT_SCANCODE_U, SDL_SCANCODE_U},
    {BSP_INPUT_SCANCODE_I, SDL_SCANCODE_I},
    {BSP_INPUT_SCANCODE_O, SDL_SCANCODE_O},
    {BSP_INPUT_SCANCODE_P, SDL_SCANCODE_P},
    {BSP_INPUT_SCANCODE_LEFTBRACE, SDL_SCANCODE_LEFTBRACKET},
    {BSP_INPUT_SCANCODE_RIGHTBRACE, SDL_SCANCODE_RIGHTBRACKET},
    {BSP_INPUT_SCANCODE_ENTER, SDL_SCANCODE_RETURN},
    {BSP_INPUT_SCANCODE_LEFTCTRL, SDL_SCANCODE_LCTRL},
    {BSP_INPUT_SCANCODE_A, SDL_SCANCODE_A},
    {BSP_INPUT_SCANCODE_S, SDL_SCANCODE_S},
    {BSP_INPUT_SCANCODE_D, SDL_SCANCODE_D},
    {BSP_INPUT_SCANCODE_F, SDL_SCANCODE_F},
    {BSP_INPUT_SCANCODE_G, SDL_SCANCODE_G},
    {BSP_INPUT_SCANCODE_H, SDL_SCANCODE_H},
    {BSP_INPUT_SCANCODE_J, SDL_SCANCODE_J},
    {BSP_INPUT_SCANCODE_K, SDL_SCANCODE_K},
    {BSP_INPUT_SCANCODE_L, SDL_SCANCODE_L},
    {BSP_INPUT_SCANCODE_SEMICOLON, SDL_SCANCODE_SEMICOLON},
    {BSP_INPUT_SCANCODE_APOSTROPHE, SDL_SCANCODE_APOSTROPHE},
    {BSP_INPUT_SCANCODE_GRAVE, SDL_SCANCODE_GRAVE},
    {BSP_INPUT_SCANCODE_LEFTSHIFT, SDL_SCANCODE_LSHIFT},
    {BSP_INPUT_SCANCODE_BACKSLASH, SDL_SCANCODE_BACKSLASH},
    {BSP_INPUT_SCANCODE_Z, SDL_SCANCODE_Z},
    {BSP_INPUT_SCANCODE_X, SDL_SCANCODE_X},
    {BSP_INPUT_SCANCODE_C, SDL_SCANCODE_C},
    {BSP_INPUT_SCANCODE_V, SDL_SCANCODE_V},
    {BSP_INPUT_SCANCODE_B, SDL_SCANCODE_B},
    {BSP_INPUT_SCANCODE_N, SDL_SCANCODE_N},
    {BSP_INPUT_SCANCODE_M, SDL_SCANCODE_M},
    {BSP_INPUT_SCANCODE_COMMA, SDL_SCANCODE_COMMA},
    {BSP_INPUT_SCANCODE_DOT, SDL_SCANCODE_PERIOD},
    {BSP_INPUT_SCANCODE_SLASH, SDL_SCANCODE_SLASH},
    {BSP_INPUT_SCANCODE_RIGHTSHIFT, SDL_SCANCODE_RSHIFT},
    {BSP_INPUT_SCANCODE_KPASTERISK, SDL_SCANCODE_KP_MULTIPLY},
    {BSP_INPUT_SCANCODE_LEFTALT, SDL_SCANCODE_LALT},
    {BSP_INPUT_SCANCODE_CAPSLOCK, SDL_SCANCODE_CAPSLOCK},
    {BSP_INPUT_SCANCODE_F1, SDL_SCANCODE_F1},
    {BSP_INPUT_SCANCODE_F2, SDL_SCANCODE_F2},
    {BSP_INPUT_SCANCODE_F3, SDL_SCANCODE_F3},
    {BSP_INPUT_SCANCODE_F4, SDL_SCANCODE_F4},
    {BSP_INPUT_SCANCODE_F5, SDL_SCANCODE_F5},
    {BSP_INPUT_SCANCODE_F6, SDL_SCANCODE_F6},
    {BSP_INPUT_SCANCODE_F7, SDL_SCANCODE_F7},
    {BSP_INPUT_SCANCODE_F8, SDL_SCANCODE_F8},
    {BSP_INPUT_SCANCODE_F9, SDL_SCANCODE_F9},
    {BSP_INPUT_SCANCODE_F10, SDL_SCANCODE_F10},
    {BSP_INPUT_SCANCODE_F11, SDL_SCANCODE_F11},
    {BSP_INPUT_SCANCODE_F12, SDL_SCANCODE_F12},
    {BSP_INPUT_SCANCODE_NUMLOCK, SDL_SCANCODE_NUMLOCKCLEAR},
    {BSP_INPUT_SCANCODE_SCROLLLOCK, SDL_SCANCODE_SCROLLLOCK},
    {BSP_INPUT_SCANCODE_KP7, SDL_SCANCODE_KP_7},
    {BSP_INPUT_SCANCODE_KP8, SDL_SCANCODE_KP_8},
    {BSP_INPUT_SCANCODE_KP9, SDL_SCANCODE_KP_9},
    {BSP_INPUT_SCANCODE_KPMINUS, SDL_SCANCODE_KP_MINUS},
    {BSP_INPUT_SCANCODE_KP4, SDL_SCANCODE_KP_4},
    {BSP_INPUT_SCANCODE_KP5, SDL_SCANCODE_KP_5},
    {BSP_INPUT_SCANCODE_KP6, SDL_SCANCODE_KP_6},
    {BSP_INPUT_SCANCODE_KPPLUS, SDL_SCANCODE_KP_PLUS},
    {BSP_INPUT_SCANCODE_KP1, SDL_SCANCODE_KP_1},
    {BSP_INPUT_SCANCODE_KP2, SDL_SCANCODE_KP_2},
    {BSP_INPUT_SCANCODE_KP3, SDL_SCANCODE_KP_3},
    {BSP_INPUT_SCANCODE_KP0, SDL_SCANCODE_KP_0},
    {BSP_INPUT_SCANCODE_KPDOT, SDL_SCANCODE_KP_PERIOD},
    {BSP_INPUT_SCANCODE_ESCAPED_KPENTER, SDL_SCANCODE_KP_ENTER},
    {BSP_INPUT_SCANCODE_ESCAPED_RCTRL, SDL_SCANCODE_RCTRL},
    {BSP_INPUT_SCANCODE_ESCAPED_GREY_KPSLASH, SDL_SCANCODE_KP_DIVIDE},
    {BSP_INPUT_SCANCODE_ESCAPED_RALT, SDL_SCANCODE_RALT},
    {BSP_INPUT_SCANCODE_ESCAPED_GREY_HOME, SDL_SCANCODE_HOME},
    {BSP_INPUT_SCANCODE_ESCAPED_GREY_PGUP, SDL_SCANCODE_PAGEUP},
    {BSP_INPUT_SCANCODE_ESCAPED_GREY_END, SDL_SCANCODE_END},
    {BSP_INPUT_SCANCODE_ESCAPED_GREY_PGDN, SDL_SCANCODE_PAGEDOWN},
    {BSP_INPUT_SCANCODE_ESCAPED_GREY_INSERT, SDL_SCANCODE_INSERT},
    {BSP_INPUT_SCANCODE_ESCAPED_GREY_DEL, SDL_SCANCODE_DELETE},
};

static SDL_Scancode to_scancode(uint32_t pc)
{
    for (size_t i = 0; i < sizeof(scancode_map) / sizeof(scancode_map[0]); i++) {
        if (scancode_map[i].pc == pc) {
            return (SDL_Scancode)scancode_map[i].sc;
        }
    }
    return SDL_SCANCODE_UNKNOWN;
}

// The game's event queue

#define QUEUE_SIZE 128
static SDL_Event queue[QUEUE_SIZE];
static int       queue_head, queue_count;

static void push(const SDL_Event* ev)
{
    if (queue_count == QUEUE_SIZE) {
        return;
    }
    queue[(queue_head + queue_count) % QUEUE_SIZE] = *ev;
    queue_count++;
}

int SDL_PushEvent(SDL_Event* event)
{
    if (event == NULL) {
        return -1;
    }
    push(event);
    return 1;
}

void SDL_FlushEvents(Uint32 minType, Uint32 maxType)
{
    SDL_Event kept[QUEUE_SIZE];
    int       n = 0;
    for (int i = 0; i < queue_count; i++) {
        const SDL_Event* ev = &queue[(queue_head + i) % QUEUE_SIZE];
        if (ev->type < minType || ev->type > maxType) {
            kept[n++] = *ev;
        }
    }
    memcpy(queue, kept, (size_t)n * sizeof(SDL_Event));
    queue_head  = 0;
    queue_count = n;
}

// Keyboard state

static Uint8   key_state[SDL_NUM_SCANCODES];
static SDL_Keymod mod_state;

static SDL_Keymod mod_of(SDL_Scancode sc)
{
    switch (sc) {
        case SDL_SCANCODE_LSHIFT: return KMOD_LSHIFT;
        case SDL_SCANCODE_RSHIFT: return KMOD_RSHIFT;
        case SDL_SCANCODE_LCTRL: return KMOD_LCTRL;
        case SDL_SCANCODE_RCTRL: return KMOD_RCTRL;
        case SDL_SCANCODE_LALT: return KMOD_LALT;
        case SDL_SCANCODE_RALT: return KMOD_RALT;
        default: return KMOD_NONE;
    }
}

static void push_key(SDL_Scancode sc, bool pressed)
{
    if (sc == SDL_SCANCODE_UNKNOWN) {
        return;
    }
    const SDL_Keymod mod = mod_of(sc);
    if (mod != KMOD_NONE) {
        mod_state = (SDL_Keymod)(pressed ? (mod_state | mod) : (mod_state & ~mod));
    }
    key_state[sc] = pressed ? 1 : 0;
    SDL_Event ev;
    memset(&ev, 0, sizeof(ev));
    ev.type                = pressed ? SDL_KEYDOWN : SDL_KEYUP;
    ev.key.state           = pressed ? SDL_PRESSED : SDL_RELEASED;
    ev.key.keysym.scancode = sc;
    ev.key.keysym.sym      = SDL_SCANCODE_TO_KEYCODE(sc);
    ev.key.keysym.mod      = (Uint16)mod_state;
    push(&ev);
}

const Uint8* SDL_GetKeyboardState(int* numkeys)
{
    if (numkeys != NULL) {
        *numkeys = SDL_NUM_SCANCODES;
    }
    return key_state;
}

SDL_Keymod SDL_GetModState(void)
{
    return mod_state;
}

void SDL_StartTextInput(void)
{
}

void SDL_StopTextInput(void)
{
}

// The mouse: the game wants relative motion and the buttons. A USB mouse
// and the badge keys both feed it.

static int   mouse_dx, mouse_dy;
static Uint8 usb_buttons, key_buttons;
// Buttons that went down since the game last read them. The game reads the
// buttons' state once a frame (plib/gnw/dxinput.cc): a click that went
// down and up between two reads still counts as down for one read.
static Uint8 pressed_since_read;

// The pointer keys: which arrow is down, and since when.
static bool    arrow_down[4];  // left, right, up, down
static int64_t arrow_since;
static int64_t last_move;

Uint32 SDL_GetRelativeMouseState(int* x, int* y)
{
    if (x) *x = mouse_dx;
    if (y) *y = mouse_dy;
    mouse_dx = mouse_dy = 0;
    const Uint8 b      = usb_buttons | key_buttons | pressed_since_read;
    pressed_since_read = 0;
    return (b & 1 ? SDL_BUTTON_LMASK : 0) | (b & 2 ? SDL_BUTTON_RMASK : 0) | (b & 4 ? SDL_BUTTON_MMASK : 0);
}

int SDL_SetRelativeMouseMode(SDL_bool enabled)
{
    (void)enabled;
    return 0;
}

static void push_mouse_button(int b, bool pressed)
{
    static const Uint8 sdl_button[3] = {SDL_BUTTON_LEFT, SDL_BUTTON_RIGHT, SDL_BUTTON_MIDDLE};
    SDL_Event          ev;
    memset(&ev, 0, sizeof(ev));
    ev.type          = pressed ? SDL_MOUSEBUTTONDOWN : SDL_MOUSEBUTTONUP;
    ev.button.button = sdl_button[b];
    ev.button.state  = pressed ? SDL_PRESSED : SDL_RELEASED;
    push(&ev);
}

static void key_button(int b, bool pressed)
{
    if (((key_buttons >> b) & 1) == pressed) {
        return;
    }
    key_buttons = (Uint8)(pressed ? (key_buttons | (1 << b)) : (key_buttons & ~(1 << b)));
    if (pressed) {
        pressed_since_read |= (Uint8)(1 << b);
    }
    push_mouse_button(b, pressed);
}

static void poll_mouse(void)
{
    int     dx, dy, wheel;
    uint8_t now, changed;
    if (!usb_mouse_poll(&dx, &dy, &wheel, &now, &changed)) {
        return;
    }
    mouse_dx += dx;
    mouse_dy += dy;
    for (int b = 0; b < 3; b++) {
        if ((now ^ usb_buttons) & (1 << b)) {
            push_mouse_button(b, (now >> b) & 1);
        }
        // Down now, or down and up again since the last report.
        if (((now >> b) & 1) || ((changed >> b) & 1)) {
            if (((now >> b) & 1) || !((usb_buttons >> b) & 1)) {
                pressed_since_read |= (Uint8)(1 << b);
            }
        }
    }
    usb_buttons = now;
    if (wheel != 0) {
        SDL_Event ev;
        memset(&ev, 0, sizeof(ev));
        ev.type    = SDL_MOUSEWHEEL;
        ev.wheel.y = wheel;
        push(&ev);
    }
}

// Move the pointer for the arrows that are down: 4 pixels a step at first,
// up to 16 after a second, every 16 ms.
static void move_pointer(void)
{
    const int64_t now = esp_timer_get_time();
    if (!(arrow_down[0] || arrow_down[1] || arrow_down[2] || arrow_down[3])) {
        return;
    }
    if (now - last_move < 16000) {
        return;
    }
    last_move        = now;
    const int64_t held = now - arrow_since;
    const int     step = held < 300000 ? 4 : (held < 1000000 ? 8 : 16);
    mouse_dx += (arrow_down[1] ? step : 0) - (arrow_down[0] ? step : 0);
    mouse_dy += (arrow_down[3] ? step : 0) - (arrow_down[2] ? step : 0);
}

// Badge input

static bool fn_held;

// Keys that are another key with Fn held. `sent` is what the key sent when
// it went down, so that it releases the same key whatever Fn does.
static struct {
    uint32_t     pc;
    SDL_Scancode plain;
    SDL_Scancode with_fn;
    SDL_Scancode sent;
} fn_keys[] = {
    {BSP_INPUT_SCANCODE_F1, SDL_SCANCODE_F1, SDL_SCANCODE_F7, SDL_SCANCODE_UNKNOWN},
    {BSP_INPUT_SCANCODE_F2, SDL_SCANCODE_F2, SDL_SCANCODE_F8, SDL_SCANCODE_UNKNOWN},
    {BSP_INPUT_SCANCODE_F3, SDL_SCANCODE_F3, SDL_SCANCODE_F9, SDL_SCANCODE_UNKNOWN},
    {BSP_INPUT_SCANCODE_F4, SDL_SCANCODE_F4, SDL_SCANCODE_F10, SDL_SCANCODE_UNKNOWN},
    {BSP_INPUT_SCANCODE_F5, SDL_SCANCODE_F5, SDL_SCANCODE_F11, SDL_SCANCODE_UNKNOWN},
    {BSP_INPUT_SCANCODE_F6, SDL_SCANCODE_F6, SDL_SCANCODE_F12, SDL_SCANCODE_UNKNOWN},
    {BSP_INPUT_SCANCODE_BACKSPACE, SDL_SCANCODE_BACKSPACE, SDL_SCANCODE_DELETE, SDL_SCANCODE_UNKNOWN},
};

static void handle_arrow(int which, SDL_Scancode sc, bool pressed)
{
    // Fn + arrow is the arrow key; an arrow alone moves the pointer. An
    // arrow that went down as a key goes up as a key.
    static bool as_key[4];
    if (pressed) {
        as_key[which] = fn_held;
    }
    if (as_key[which]) {
        push_key(sc, pressed);
        return;
    }
    if (pressed && !(arrow_down[0] || arrow_down[1] || arrow_down[2] || arrow_down[3])) {
        arrow_since = esp_timer_get_time();
        last_move   = 0;
    }
    arrow_down[which] = pressed;
}

static void handle_scancode(uint32_t code)
{
    const bool release = (code & BSP_INPUT_SCANCODE_RELEASE_MODIFIER) != 0;
    code &= ~(uint32_t)BSP_INPUT_SCANCODE_RELEASE_MODIFIER;
    if (code == BSP_INPUT_SCANCODE_SPACE) {
        return;  // the space keys come as navigation events
    }
    if (code == BSP_INPUT_SCANCODE_FN) {
        fn_held = !release;
        return;
    }
    switch (code) {
        case BSP_INPUT_SCANCODE_ESCAPED_GREY_LEFT: handle_arrow(0, SDL_SCANCODE_LEFT, !release); return;
        case BSP_INPUT_SCANCODE_ESCAPED_GREY_RIGHT: handle_arrow(1, SDL_SCANCODE_RIGHT, !release); return;
        case BSP_INPUT_SCANCODE_ESCAPED_GREY_UP: handle_arrow(2, SDL_SCANCODE_UP, !release); return;
        case BSP_INPUT_SCANCODE_ESCAPED_GREY_DOWN: handle_arrow(3, SDL_SCANCODE_DOWN, !release); return;
        default: break;
    }
    for (size_t i = 0; i < sizeof(fn_keys) / sizeof(fn_keys[0]); i++) {
        if (fn_keys[i].pc == code) {
            if (!release) {
                fn_keys[i].sent = fn_held ? fn_keys[i].with_fn : fn_keys[i].plain;
            }
            push_key(fn_keys[i].sent, !release);
            return;
        }
    }
    if (code == BSP_INPUT_SCANCODE_F) {
        static bool f_is_key;
        if (!release) {
            f_is_key = !fn_held;
            if (fn_held) {
                sdl2_video_toggle_fps();
            }
        }
        if (!f_is_key) {
            return;
        }
    }
    push_key(to_scancode(code), !release);
}

static void handle_navigation(const bsp_input_event_args_navigation_t* nav)
{
    switch (nav->key) {
        case BSP_INPUT_NAVIGATION_KEY_SPACE_L: key_button(0, nav->state); break;
        case BSP_INPUT_NAVIGATION_KEY_SPACE_R: key_button(1, nav->state); break;
        case BSP_INPUT_NAVIGATION_KEY_SPACE_M: push_key(SDL_SCANCODE_SPACE, nav->state); break;
        case BSP_INPUT_NAVIGATION_KEY_VOLUME_UP:
        case BSP_INPUT_NAVIGATION_KEY_VOLUME_DOWN:
            if (nav->state) {
                audio_set_volume(audio_get_volume() + (nav->key == BSP_INPUT_NAVIGATION_KEY_VOLUME_UP ? 5 : -5));
            }
            break;
        default: break;
    }
}

// The BSP's input queue has 32 places, and what does not fit is lost. A
// task takes the events from it at once into a queue with more room.
static QueueHandle_t bsp_queue, game_queue;
static TaskHandle_t  drain_handle;

static void drain_task(void* arg)
{
    (void)arg;
    bsp_input_event_t event;
    for (;;) {
        if (xQueueReceive(bsp_queue, &event, portMAX_DELAY) != pdTRUE) {
            continue;
        }
        bool wanted = false;
        switch (event.type) {
            case INPUT_EVENT_TYPE_SCANCODE: wanted = true; break;
            case INPUT_EVENT_TYPE_ACTION:
                wanted = true;
                // A second press of the power button leaves a game that
                // did not stop on the first.
                if (event.args_action.type == BSP_INPUT_ACTION_TYPE_POWER_BUTTON && event.args_action.state) {
                    static int presses;
                    if (++presses > 1) {
                        sdl2_tanmatsu_quit();
                    }
                }
                break;
            case INPUT_EVENT_TYPE_NAVIGATION:
                switch (event.args_navigation.key) {
                    case BSP_INPUT_NAVIGATION_KEY_SPACE_L:
                    case BSP_INPUT_NAVIGATION_KEY_SPACE_M:
                    case BSP_INPUT_NAVIGATION_KEY_SPACE_R:
                    case BSP_INPUT_NAVIGATION_KEY_VOLUME_UP:
                    case BSP_INPUT_NAVIGATION_KEY_VOLUME_DOWN: wanted = true; break;
                    default: break;
                }
                break;
            default: break;
        }
        if (wanted) {
            xQueueSend(game_queue, &event, 0);
        }
    }
}

static void start_drain(void)
{
    if (bsp_input_get_queue(&bsp_queue) != ESP_OK || bsp_queue == NULL) {
        return;
    }
    game_queue = xQueueCreate(256, sizeof(bsp_input_event_t));
    if (game_queue == NULL) {
        game_queue = bsp_queue;
        return;
    }
    if (xTaskCreatePinnedToCore(drain_task, "fo-input", 3072, NULL, 6, &drain_handle, 1) != pdPASS) {
        vQueueDelete(game_queue);
        game_queue = bsp_queue;
    }
}

void sdl2_events_stop(void)
{
    if (drain_handle != NULL) {
        vTaskDelete(drain_handle);
        drain_handle = NULL;
    }
}

void SDL_PumpEvents(void)
{
    crashlog_progress();
    if (game_queue == NULL) {
        start_drain();
    }
    bsp_input_event_t event;
    while (game_queue != NULL && queue_count < QUEUE_SIZE - 4 && xQueueReceive(game_queue, &event, 0) == pdTRUE) {
        switch (event.type) {
            case INPUT_EVENT_TYPE_SCANCODE: handle_scancode(event.args_scancode.scancode); break;
            case INPUT_EVENT_TYPE_NAVIGATION: handle_navigation(&event.args_navigation); break;
            case INPUT_EVENT_TYPE_ACTION:
                if (event.args_action.type == BSP_INPUT_ACTION_TYPE_POWER_BUTTON && event.args_action.state) {
                    sdl2_tanmatsu_leave();
                }
                break;
            default: break;
        }
    }
    if (queue_count < QUEUE_SIZE - 16) {
        poll_mouse();
    }
    move_pointer();
}

int SDL_PollEvent(SDL_Event* event)
{
    SDL_PumpEvents();
    if (queue_count == 0) {
        return 0;
    }
    if (event != NULL) {
        *event      = queue[queue_head];
        queue_head  = (queue_head + 1) % QUEUE_SIZE;
        queue_count--;
    }
    return 1;
}
