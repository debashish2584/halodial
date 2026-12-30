/*
 * halodial_hid.h — Driverless wired TinyUSB composite HID (Consumer Control) + CDC.
 *
 * Also receives optional OS-agnostic 1-line JSON media metadata & native-script
 * 4-bpp alpha bitmap strips over CDC:
 *   {"title":"...","artist":"...","raw_title":"...","raw_artist":"...","playing":true,"vol":64,"muted":false}\n
 *   {"img":0,"w":240,"h":28,"b64":"..."}\n
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    HALODIAL_MEDIA_IMG_TITLE = 0,       /* Media screen title  (max 276x28) */
    HALODIAL_MEDIA_IMG_ARTIST = 1,      /* Media screen artist (max 220x22) */
    HALODIAL_MEDIA_IMG_HOME_TITLE = 2,  /* Home NP title       (max 184x20) */
    HALODIAL_MEDIA_IMG_HOME_ARTIST = 3, /* Home NP artist      (max 184x18) */
    HALODIAL_MEDIA_IMG_COUNT = 4,
} halodial_media_img_slot_t;

typedef struct {
    bool valid;
    bool playing;
    bool has_vol;
    bool muted;
    uint8_t vol;          /* 0..100 real host master volume */
    char title[128];      /* ASCII/romanized title for LVGL fallback */
    char artist[96];      /* ASCII/romanized artist for LVGL fallback */
    char raw_title[160];  /* Native UTF-8 title (for Web Dashboard /api/status) */
    char raw_artist[128]; /* Native UTF-8 artist (for Web Dashboard /api/status) */
    int64_t updated_ms;
    uint32_t seq;         /* monotonic counter bumped on every CDC JSON packet */
    uint32_t img_seq;     /* monotonic counter bumped when any native-script strip changes */
} halodial_media_info_t;

/** Initialize TinyUSB composite device (CDC serial + HID Consumer Control + MSC). */
esp_err_t halodial_hid_init(void);

/** Returns true when enumerated by a USB host (Windows / macOS / Linux). */
bool halodial_hid_is_mounted(void);

/** Copy latest Now Playing / volume snapshot received over CDC. */
void halodial_hid_get_media_info(halodial_media_info_t *out);

/**
 * Commit any staged native-script 4-bpp alpha bitmap into the active LVGL descriptor.
 * MUST be called only on the LVGL thread (halodial_ui_tick) for tear-free double buffering.
 * Returns NULL if no native-script image is active for that slot (use ASCII lv_label).
 */
const lv_img_dsc_t *halodial_hid_sync_media_img(halodial_media_img_slot_t slot);

/** Bitmask of currently active native-script image slots (bit 0..3). */
uint8_t halodial_hid_get_img_mask(void);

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
