/*
 * halodial_main.c — HaloDial v1.0 firmware entry point.
 *
 * Active slices:
 *   Pill 1 (Home):  Clock + date + weather (auto Geo-IP, SNTP, Open-Meteo)
 *   Pill 2 (Light): Local Philips WiZ smart light control (UDP :38899)
 *
 * Controls:
 *   - Short press / tap top pills: Cycle Home <-> Light
 *   - Twist knob:  Home = screen brightness | Light = bulb dimming (10-100%)
 *   - Hold 3 s:    Reopen HaloDial-Setup Wi-Fi captive portal
 */
#include <stdint.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_timer.h"

#include "hal_board.h"
#include "halodial_net.h"
#include "halodial_ui.h"
#include "halodial_wiz.h"
#include "halodial_hid.h"
#include "halodial_web.h"
#include "halodial_photos.h"

static const char *TAG = "halodial";

void app_main(void)
{
    ESP_LOGI(TAG, "HaloDial starting (Home + Photos + WiZ + Media HID + Web UI)...");

    ESP_ERROR_CHECK(hal_board_init());
    ESP_ERROR_CHECK(halodial_hid_init());
    ESP_ERROR_CHECK(halodial_net_init());
    ESP_ERROR_CHECK(halodial_photos_init());
    ESP_ERROR_CHECK(halodial_wiz_init());
    ESP_ERROR_CHECK(halodial_web_init());

    if (hal_lvgl_lock(1000)) {
        halodial_ui_init();
        hal_lvgl_unlock();
    }

    int64_t last_ui_refresh_ms = 0;
    halodial_net_status_t net;
    halodial_weather_t wx;

    while (1) {
        /* 1. Rotary encoder -> active screen handler */
        int32_t delta = hal_encoder_take_delta();
        if (delta != 0) {
            if (hal_lvgl_lock(50)) {
                halodial_ui_on_encoder(delta);
                hal_lvgl_unlock();
            }
        }

        /* 2. Short press cycles screens; 3 s hold opens setup portal */
        if (hal_button_take_press()) {
            if (hal_lvgl_lock(50)) {
                halodial_ui_next_screen();
                hal_lvgl_unlock();
            }
        }
        if (hal_button_take_long_press()) {
            ESP_LOGI(TAG, "3s hold detected — opening HaloDial-Setup portal");
            halodial_net_start_portal();
        }

        /* 3. Advance photo slideshow & refresh UI (250 ms) */
        (void)halodial_photos_tick();
        int64_t t = esp_timer_get_time() / 1000;
        if ((t - last_ui_refresh_ms) >= 250) {
            last_ui_refresh_ms = t;
            halodial_net_get_status(&net);
            halodial_net_get_weather(&wx);
            if (hal_lvgl_lock(50)) {
                halodial_ui_update(&net, &wx);
                hal_lvgl_unlock();
            }
        }

        /* 4. Idle sleep & LVGL tick */
        hal_sleep_tick();
        if (hal_lvgl_lock(50)) {
            halodial_ui_tick();
            lv_timer_handler();
            hal_lvgl_unlock();
        }

        vTaskDelay(pdMS_TO_TICKS(10));
    }
}
