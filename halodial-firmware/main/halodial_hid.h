/*
 * halodial_hid.h — Driverless wired TinyUSB composite HID (Consumer Control) + CDC.
 *
 * Also receives optional OS-agnostic 1-line JSON media metadata over CDC:
 *   {"title":"...","artist":"...","playing":true,"vol":64,"muted":false}\n
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    bool valid;
    bool playing;
    bool has_vol;
    bool muted;
    uint8_t vol;          /* 0..100 real host master volume */
    char title[96];
    char artist[64];
    int64_t updated_ms;
    uint32_t seq;         /* monotonic counter bumped on every CDC JSON packet */
} halodial_media_info_t;

/** Initialize TinyUSB composite device (CDC serial + HID Consumer Control). */
esp_err_t halodial_hid_init(void);

/** Returns true when enumerated by a USB host (Windows / macOS / Linux). */
bool halodial_hid_is_mounted(void);

/** Copy latest Now Playing / volume snapshot received over CDC. */
void halodial_hid_get_media_info(halodial_media_info_t *out);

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
