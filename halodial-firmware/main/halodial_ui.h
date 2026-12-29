/*
 * halodial_ui.h — Round 480x480 LVGL UI:
 *   Screen 0 (Home):  Clock + date + weather strip + brightness overlay
 *   Screen 1 (Light): Adaptive WiZ light control (RGB color wheel vs TW 2700-6500K)
 */
#pragma once

#include <stdint.h>
#include "halodial_net.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    HALODIAL_SCREEN_HOME = 0,
    HALODIAL_SCREEN_LIGHT = 1,
    HALODIAL_SCREEN_MEDIA = 2,
} halodial_screen_t;

/** Build the round 480x480 UI screens (call while holding hal_lvgl_lock). */
void halodial_ui_init(void);

/** Switch active screen (updates top mode pills). */
void halodial_ui_set_screen(halodial_screen_t screen);
halodial_screen_t halodial_ui_get_screen(void);

/** Cycle between Home <-> Light (called on short press or pill tap). */
void halodial_ui_next_screen(void);

/** Update Home clock/weather + Light bulb state. */
void halodial_ui_update(const halodial_net_status_t *net,
                        const halodial_weather_t *wx);

/** Handle rotary knob delta for the active screen. */
void halodial_ui_on_encoder(int32_t delta);

/** Show temporary 2-second brightness overlay arc on Home. */
void halodial_ui_show_brightness_overlay(uint8_t percent);

/** Hide overlays after timeout (call periodically from main task). */
void halodial_ui_tick(void);

#ifdef __cplusplus
}
#endif
