/*
 * halodial_main.c — HaloDial v2.0 firmware entry point.
 *
 * 5-Screen Clean Luminous Dial:
 *   1. Home     — 92 px clock + weather pill + photo slideshow + Now Playing (Dial = Volume)
 *   2. Light    — Ambient Aura WiZ control + 1-tap presets (Dial = Bulb Dimming)
 *   3. Media    — Turntable Pulse USB HID + event-driven CDC sync (Dial = Volume)
 *   4. Focus    — Pomodoro timer 1-60 min (Dial = Duration when idle/paused)
 *   5. Settings — Quick Actions + Web QR (Dial = Screen Brightness)
 *
 * Controls:
 *   - Short press / Swipe L/R / Tap top pills : Cycle screens
 *   - Long press (900 ms)                     : Jump to Settings & Quick Actions (or return)
 */
#include <stdint.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "nvs_flash.h"

#include "hal_board.h"
#include "halodial_boot.h"
#include "halodial_crash.h"
#include "halodial_net.h"
#include "halodial_ui.h"
#include "halodial_wiz.h"
#include "halodial_hid.h"
#include "halodial_web.h"
#include "halodial_photos.h"

static const char *TAG = "halodial";

void app_main(void)
{
    ESP_LOGI(TAG, "HaloDial v2.0 starting (Neon Boot + 5-Screen Clean Luminous Dial)...");

    /* Initialize NVS FIRST so hal_board_init() can load saved display settings
     * (always_on, home_np, home_analog) immediately on boot. */
    esp_err_t nvs_err = nvs_flash_init();
    if (nvs_err == ESP_ERR_NVS_NO_FREE_PAGES || nvs_err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        nvs_err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(nvs_err);

    /* Commit any panic backtrace captured in RTC_NOINIT into the 2-slot NVS crash log */
    halodial_crash_init();

    ESP_ERROR_CHECK(hal_board_init());
    ESP_ERROR_CHECK(halodial_hid_init());
    ESP_ERROR_CHECK(halodial_net_init());
    ESP_ERROR_CHECK(halodial_photos_init());
    ESP_ERROR_CHECK(halodial_wiz_init());
    ESP_ERROR_CHECK(halodial_web_init());

    /* Play signature 2.4 s neon boot animation while Wi-Fi/USB initialize on Core 0,
     * then build main 5-screen UI and free 100% of boot screen RAM. */
    halodial_boot_play(halodial_ui_init);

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

        /* 2. Short press cycles screens; 900 ms long-press jumps to Settings & Quick Actions */
        if (hal_button_take_press()) {
            if (hal_lvgl_lock(50)) {
                halodial_ui_next_screen();
                hal_lvgl_unlock();
            }
        }
        if (hal_button_take_long_press()) {
            ESP_LOGI(TAG, "Long-press detected — toggling Settings & Quick Actions");
            if (hal_lvgl_lock(50)) {
                halodial_ui_toggle_settings();
                hal_lvgl_unlock();
            }
        }

        /* 3. Advance photo slideshow (skip while Analog Clock or sleeping so UI never stalls!)
         *    and refresh slow UI (250 ms) */
        if (!hal_get_home_analog() && !hal_is_sleeping()) {
            (void)halodial_photos_tick();
        }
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

        /* 4. Gamma backlight ramp / idle sleep & fast UI tick */
        hal_sleep_tick();
        if (hal_lvgl_lock(50)) {
            halodial_ui_tick();
            lv_timer_handler();
            hal_lvgl_unlock();
        }

        /* Tight 5 ms cadence during active Analog Clock for liquid 50-60 FPS neon orbit */
        vTaskDelay(pdMS_TO_TICKS((hal_get_home_analog() && !hal_is_sleeping()) ? 5 : 10));
    }
}
