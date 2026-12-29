/*
 * halodial_ui.h — Round 480x480 LVGL UI (Home: clock + weather + brightness overlay).
 */
#pragma once

#include <stdint.h>
#include "halodial_net.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Build the round 480x480 Home screen (call while holding hal_lvgl_lock). */
void halodial_ui_init(void);

/** Update clock, date, weather strip, and setup/status state. */
void halodial_ui_update(const halodial_net_status_t *net,
                        const halodial_weather_t *wx);

/** Show temporary 2-second brightness overlay arc when knob turns on Home. */
void halodial_ui_show_brightness_overlay(uint8_t percent);

/** Hide brightness overlay after timeout (call periodically from main task). */
void halodial_ui_tick(void);

#ifdef __cplusplus
}
#endif
