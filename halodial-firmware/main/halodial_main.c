/*
 * halodial_main.c — HaloDial v1.0 firmware entry point.
 *
 * Active slice: Board HAL (ST7701S + LVGL + CST816S + PCF8574 + EC28A)
 *               + Desk Clock & Weather (NVS + HaloDial-Setup portal + SNTP + Open-Meteo).
 *
 * Controls on Home screen:
 *   - Twist knob:       Adjust backlight brightness (shows 2 s arc overlay)
 *   - Short press:      Wake display / refresh UI
 *   - Hold 3 seconds:   Reopen HaloDial-Setup Wi-Fi captive portal
 */
#include <stdint.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_timer.h"

#include "hal_board.h"
#include "halodial_net.h"
#include "halodial_ui.h"

static const char *TAG = "halodial";

void app_main(void)
{
    ESP_LOGI(TAG, "HaloDial starting (Clock + Weather slice)...");

    ESP_ERROR_CHECK(hal_board_init());
    ESP_ERROR_CHECK(halodial_net_init());

    if (hal_lvgl_lock(1000)) {
        halodial_ui_init();
        hal_lvgl_unlock();
    }

    int64_t last_ui_refresh_ms = 0;
    halodial_net_status_t net;
    halodial_weather_t wx;

    while (1) {
        /* 1. Handle rotary encoder -> backlight brightness + 2 s overlay */
        int32_t delta = hal_encoder_take_delta();
        if (delta != 0) {
            int next = (int)hal_backlight_get() + (int)(delta * 5);
            if (next < 5) next = 5;
            if (next > 100) next = 100;
            hal_backlight_set((uint8_t)next);
            if (hal_lvgl_lock(50)) {
                halodial_ui_show_brightness_overlay((uint8_t)next);
                hal_lvgl_unlock();
            }
        }

        /* 2. Handle short press & 3 s long press */
        (void)hal_button_take_press();
        if (hal_button_take_long_press()) {
            ESP_LOGI(TAG, "3s hold detected — opening HaloDial-Setup portal");
            halodial_net_start_portal();
        }

        /* 3. Periodic clock / weather UI refresh (every 500 ms) */
        int64_t t = esp_timer_get_time() / 1000;
        if ((t - last_ui_refresh_ms) >= 500) {
            last_ui_refresh_ms = t;
            halodial_net_get_status(&net);
            halodial_net_get_weather(&wx);
            if (hal_lvgl_lock(50)) {
                halodial_ui_update(&net, &wx);
                hal_lvgl_unlock();
            }
        }

        /* 4. Idle sleep & LVGL handler */
        hal_sleep_tick();
        if (hal_lvgl_lock(50)) {
            halodial_ui_tick();
            lv_timer_handler();
            hal_lvgl_unlock();
        }

        vTaskDelay(pdMS_TO_TICKS(10));
    }
}
