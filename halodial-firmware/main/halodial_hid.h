/*
 * halodial_hid.h — Driverless wired TinyUSB composite HID (Consumer Control) + CDC.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Initialize TinyUSB composite device (CDC serial + HID Consumer Control). */
esp_err_t halodial_hid_init(void);

/** Returns true when enumerated by a USB host (Windows / macOS / Linux). */
bool halodial_hid_is_mounted(void);

/** Send relative volume steps (+ = Vol Up, - = Vol Down). */
void halodial_hid_volume_step(int32_t steps);

/** Send media transport actions. */
void halodial_hid_play_pause(void);
void halodial_hid_mute(void);
void halodial_hid_next(void);
void halodial_hid_prev(void);

#ifdef __cplusplus
}
#endif
