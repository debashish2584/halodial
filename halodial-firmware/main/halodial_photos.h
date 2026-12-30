/*
 * halodial_photos.h — 20-photo 480x480 JPEG background slideshow (4MB SPIFFS + PSRAM decode).
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"
#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

#define HALODIAL_MAX_PHOTOS      20
#define HALODIAL_PHOTO_W         480
#define HALODIAL_PHOTO_H         480
#define HALODIAL_PHOTO_MAX_BYTES (256 * 1024)

/** Mount /photos SPIFFS partition, allocate PSRAM decode buffer, load slideshow config. */
esp_err_t halodial_photos_init(void);

/** Current photo count (0..HALODIAL_MAX_PHOTOS). */
int halodial_photos_get_count(void);

/** Copy sorted list of stored photo filenames (e.g. "p01.jpg"). Returns count copied. */
int halodial_photos_list(char names[][16], int max_out);

/** Save an uploaded 480x480 JPEG into the next free slot (rejects if >= 20 photos). */
esp_err_t halodial_photos_save(const uint8_t *jpeg_data, size_t len, char *out_name, size_t out_len);

/** Delete a stored photo by filename (e.g. "p01.jpg"). */
esp_err_t halodial_photos_delete(const char *name);

/** Delete all stored photos. */
esp_err_t halodial_photos_clear(void);

/** Slideshow interval in seconds (0 = disabled/off). Persisted in NVS. */
void halodial_photos_set_interval(uint16_t seconds);
uint16_t halodial_photos_get_interval(void);

/** Get LVGL image descriptor pointing to the decoded 480x480 RGB565 PSRAM buffer.
 *  Returns NULL if no photo is currently decoded. */
const lv_img_dsc_t *halodial_photos_get_current_img(void);

/** Monotonic generation counter incremented whenever the active photo changes or clears. */
uint32_t halodial_photos_get_generation(void);

/** Advance slideshow or process pending reloads on the LVGL thread. Returns true on change. */
bool halodial_photos_tick(void);

/** Force decode of a specific photo immediately. */
bool halodial_photos_show_index(int index);

#ifdef __cplusplus
}
#endif
