// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: MIT
//
// Fallout for Tanmatsu: brings up the badge, picks the game (Fallout or
// Fallout 2), finds its data on the SD card, and hands over to the engine
// (components/fallout1, components/fallout2, components/fallout_port).
// After tanmatsu-devilutionx's main/main.c.

#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include "bsp/device.h"
#include "bsp/display.h"
#include "bsp/input.h"
#include "bsp/storage.h"
#include "crashlog.h"
#include "esp_log.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs_flash.h"
#include "pax_fonts.h"
#include "pax_gfx.h"
#include "pax_text.h"
#include "sdlog.h"
#include "fo_tanmatsu.h"

static char const TAG[] = "main";

// The title on the screens before the game starts.
static const char* screen_title = "Fallout";

// Makes a picture as large as the panel, turned the way the panel is, with
// the title on it. Only used before the game owns the display.
static bool screen_begin(pax_buf_t* fb, size_t* h_res, size_t* v_res) {
    bsp_display_color_format_t format = 0;
    bsp_display_endianness_t   endian = 0;
    if (bsp_display_get_parameters(h_res, v_res, &format, &endian) != ESP_OK) {
        return false;
    }
    pax_buf_init(fb, NULL, *h_res, *v_res, PAX_BUF_16_565RGB);
    pax_buf_reversed(fb, endian == BSP_DISPLAY_ENDIAN_BIG);
    switch (bsp_display_get_default_rotation()) {
        case BSP_DISPLAY_ROTATION_90:
            pax_buf_set_orientation(fb, PAX_O_ROT_CCW);
            break;
        case BSP_DISPLAY_ROTATION_180:
            pax_buf_set_orientation(fb, PAX_O_ROT_HALF);
            break;
        case BSP_DISPLAY_ROTATION_270:
            pax_buf_set_orientation(fb, PAX_O_ROT_CW);
            break;
        default:
            break;
    }
    pax_background(fb, 0xFF000000);
    pax_draw_text(fb, 0xFF40C040, pax_font_sky_mono, 24, 48, 40, screen_title);
    return true;
}

// Puts the picture on the panel. It stays up until the game draws its
// first picture.
static void screen_end(pax_buf_t* fb, size_t h_res, size_t v_res, const char* footer) {
    pax_draw_text(fb, 0xFFA0A0A0, pax_font_sky_mono, 16, 48, pax_buf_get_height(fb) - 56, footer);
    bsp_display_blit(0, 0, h_res, v_res, pax_buf_get_pixels(fb));
    // The panel driver copies the picture after the call: wait for that
    // before the picture goes away.
    bsp_display_wait(UINT32_MAX);
    pax_buf_destroy(fb);
}

// Draws a screen with the title, a message and a footer.
static void show_screen(const char* message, const char* footer) {
    pax_buf_t fb    = {0};
    size_t    h_res = 0, v_res = 0;
    if (screen_begin(&fb, &h_res, &v_res)) {
        pax_draw_text(&fb, 0xFFFFFFFF, pax_font_sky_mono, 16, 48, 80, message);
        screen_end(&fb, h_res, v_res, footer);
    }
}

// Shows a message on the panel until a key is pressed, then returns to the
// launcher.
static void fatal_message(const char* message) {
    ESP_LOGE(TAG, "%s", message);
    show_screen(message, "Press any key to return to the launcher");

    QueueHandle_t queue = NULL;
    if (bsp_input_get_queue(&queue) == ESP_OK) {
        bsp_input_event_t event;
        // A key that was down when the game stopped is released about now:
        // that is not an answer. Nor is a USB mouse. Every key of the badge
        // and of a USB keyboard sends a scancode when it goes down, and a
        // mouse sends none.
        vTaskDelay(pdMS_TO_TICKS(500));
        xQueueReset(queue);
        while (xQueueReceive(queue, &event, portMAX_DELAY) == pdTRUE) {
            if (event.type == INPUT_EVENT_TYPE_KEYBOARD) {
                break;
            }
            if (event.type == INPUT_EVENT_TYPE_SCANCODE &&
                (event.args_scancode.scancode & BSP_INPUT_SCANCODE_RELEASE_MODIFIER) == 0) {
                break;
            }
        }
    }
#ifndef FO_RELEASE
    sdlog_stop();
#endif
    bsp_device_restart_to_launcher();
}

// The BSP owns the SD card. A card that was busy in the launcher a moment ago
// can need a second try.
static esp_err_t mount_sd_card(void) {
    esp_err_t err = ESP_FAIL;
    for (int attempt = 0; attempt < 3; attempt++) {
        // 20 open files, not the BSP's 10: the game keeps its archives
        // open, the engine keeps up to 4 more of their handles (fo_tanmatsu.cpp),
        // and a save writes several files at once.
        err = bsp_storage_mount_advanced(BSP_STORAGE_TYPE_SDCARD, FO_SD_MOUNT, 20, false);
        if (err == ESP_OK) {
            return ESP_OK;
        }
        ESP_LOGW(TAG, "SD mount attempt %d failed: %s", attempt + 1, esp_err_to_name(err));
        vTaskDelay(pdMS_TO_TICKS(300));
    }
    return err;
}


void app_main(void) {
    // A run after a crash. In the debug build it reports the crash and goes
    // to the launcher (crashlog.c). The release build keeps no report, but
    // must not start the game into the same crash again and again: a badge
    // that loops cannot be reached over badgelink.
    const bool               crashed = crashlog_pending();
    const esp_reset_reason_t reason  = esp_reset_reason();
#ifdef FO_RELEASE
    if (reason == ESP_RST_PANIC || reason == ESP_RST_INT_WDT || reason == ESP_RST_TASK_WDT || reason == ESP_RST_WDT) {
        bsp_device_restart_to_launcher();
        return;
    }
#endif

    esp_err_t res = nvs_flash_init();
    if (res == ESP_ERR_NVS_NO_FREE_PAGES || res == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        nvs_flash_erase();
        nvs_flash_init();
    }

    const bsp_configuration_t bsp_configuration = {
        .display =
            {
                .requested_color_format = BSP_DISPLAY_COLOR_FORMAT_16_565RGB,
                .num_fbs                = 2,  // the PPA draws into one while the other is on screen
            },
    };
    res = bsp_device_initialize(&bsp_configuration);
    if (res != ESP_OK) {
        ESP_LOGE(TAG, "Failed to initialize BSP: %s", esp_err_to_name(res));
        return;
    }

    if (mount_sd_card() != ESP_OK) {
        fatal_message("No SD card found.\n\nFallout keeps its game data, settings\nand saved games on the SD card.");
        return;
    }

    const fo_game_t* game = fo_tanmatsu_select();
    if (game == NULL) {
        fatal_message("This game is not in this build of the\nFallout engine. Update the engine app.");
        return;
    }
    screen_title = game->title;
    mkdir(game->data_dir, 0777);
#ifndef FO_RELEASE
    // The P4 has no serial console on the Tanmatsu: keep the log on the card,
    // in the game's folder.
    static char log_path[96], old_path[96], out_path[96];
    snprintf(log_path, sizeof(log_path), "%s/log.txt", game->data_dir);
    snprintf(old_path, sizeof(old_path), "%s/log.old.txt", game->data_dir);
    snprintf(out_path, sizeof(out_path), "%s/stdout.txt", game->data_dir);
    sdlog_start(log_path, old_path);
    // The game's own messages, on stdout and stderr. With picolibc, stderr
    // is a plain global pointer that shares one static stream with stdout,
    // and freopen() on that does not take: point them at a new stream
    // instead. A run that only reports a crash keeps the crashed run's
    // stdout.txt.
    FILE* game_log = crashed ? NULL : fopen(out_path, "w");
    if (game_log != NULL) {
        setvbuf(game_log, NULL, _IOLBF, 512);
        stderr = game_log;
        stdout = game_log;
    }
    ESP_LOGI(TAG, "%s for Tanmatsu starting (reset reason %d)", game->title, (int)reason);
    // A crash early in start-up must not take its own report with it: write
    // the previous one now, and get it onto the card.
    crashlog_report();
    crashlog_report_stall();
    sdlog_flush();
#else
    (void)reason;
#endif
    if (crashed) {
        // This run only reports the crash of the previous one (crashlog.c).
#ifndef FO_RELEASE
        sdlog_stop();
#endif
        bsp_device_restart_to_launcher();
        return;
    }

    // The game data from the player's own copy (CD, GOG or Steam).
    char        path[128];
    struct stat st;
    snprintf(path, sizeof(path), "%s/%s", game->data_dir, game->master_dat);
    if (stat(path, &st) != 0) {
        ESP_LOGE(TAG, "No %s", path);
        static char message[300];
        snprintf(message, sizeof(message),
                 "Game data not found.\n\n"
                 "Copy master.dat, critter.dat and the data\n"
                 "folder of your %s copy (CD, GOG\n"
                 "or Steam) to %s on the SD card.",
                 game->title, game->data_dir + strlen(FO_SD_MOUNT));
        fatal_message(message);
        return;
    }

    show_screen("Loading...", "Leave the game with the power button");
#ifndef FO_RELEASE
    sdlog_flush();
#endif
    fo_tanmatsu_start(fatal_message);
}
