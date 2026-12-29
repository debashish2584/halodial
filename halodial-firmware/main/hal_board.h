/*
 * hal_board.h — CrowPanel 2.1" Rotary Display hardware abstraction layer.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Initialize I2C0, PCF8574, backlight PWM, ST7701S RGB panel, CST816S touch,
 *  EC28A rotary encoder, and LVGL v8. */
esp_err_t hal_board_init(void);

/** Thread-safe LVGL lock (call before touching LVGL objects outside LVGL task). */
bool hal_lvgl_lock(int timeout_ms);
void hal_lvgl_unlock(void);

/** Backlight brightness control (0 = off/sleep, 1..100 = %). */
void hal_backlight_set(uint8_t percent);
uint8_t hal_backlight_get(void);

/** Wake display immediately if sleeping; resets idle timer. */
void hal_activity_ping(void);

/** Returns true if display is currently in idle backlight sleep. */
bool hal_is_sleeping(void);

/** Poll idle sleep state (call periodically from main task). */
void hal_sleep_tick(void);

/** Always-On Screen setting (default false = 25 s idle backlight sleep).
 *  Persisted in NVS so it survives reboots. */
void hal_set_always_on(bool enabled);
bool hal_get_always_on(void);

/** Read accumulated rotary encoder steps since last call (+CW / -CCW). */
int32_t hal_encoder_take_delta(void);

/** Returns true once per debounced whole-face / knob button short press. */
bool hal_button_take_press(void);

/** Returns true once if button was held >= 3000 ms (used to force setup portal). */
bool hal_button_take_long_press(void);

#ifdef __cplusplus
}
#endif
