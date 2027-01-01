/*
 * halodial_wiz.h — Local Philips WiZ smart light discovery & control (UDP :38899).
 *
 * MAC-keyed discovery survives power cuts and DHCP IP changes.
 * Supports both Full RGB+TW bulbs (e.g. ESP25_SHRGB_01) and
 * Tunable White bulbs (e.g. ESP25_SHTW_01).
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

#define WIZ_MAX_BULBS 8

typedef struct {
    bool valid;
    bool online;
    bool is_rgb;
    bool state;
    char mac[13];         /* 12 lowercase hex chars, e.g. "9877d5d769ec" */
    char ip[16];          /* dotted IPv4 */
    char module[32];      /* e.g. "ESP25_SHRGB_01", "ESP25_SHTW_01" */
    char name[32];        /* friendly name mapped by MAC */
    uint8_t dimming;      /* 10..100 */
    uint16_t temp_k;      /* 2200..6500 */
    uint8_t r, g, b;      /* 0..255 (RGB bulbs) */
} halodial_wiz_bulb_t;

/** Start WiZ UDP discovery & rate-limited control task. */
esp_err_t halodial_wiz_init(void);

/** Trigger a fresh LAN broadcast discovery scan. */
void halodial_wiz_trigger_discovery(void);

/** Immediately poll live bulb status (unicast getPilot, ~5-30 ms round-trip). */
void halodial_wiz_request_sync(void);

/** Monotonic sequence counter bumped whenever any bulb state updates from LAN. */
uint32_t halodial_wiz_get_seq(void);

/** Minimum free stack bytes ever observed on wiz_task (for live diagnostics). */
uint32_t halodial_wiz_get_stack_hwm(void);

/** Save a custom friendly name for a bulb MAC in NVS and update live state. */
esp_err_t halodial_wiz_rename_bulb(const char *mac, const char *name);

/** Number of discovered bulbs (0..WIZ_MAX_BULBS). */
int halodial_wiz_get_count(void);

/** Copy snapshot of bulb at index (returns false if out of range). */
bool halodial_wiz_get_bulb(int index, halodial_wiz_bulb_t *out);

/** Stateful commands (rate-limited at ~16 Hz; never overwrite RGB/temp on dim). */
void halodial_wiz_set_power(int index, bool on);
void halodial_wiz_set_dimming(int index, uint8_t dimming);
void halodial_wiz_set_temp(int index, uint16_t temp_k);
void halodial_wiz_set_rgb(int index, uint8_t r, uint8_t g, uint8_t b);
void halodial_wiz_set_scene(int index, uint8_t scene_id, uint8_t dimming);

#ifdef __cplusplus
}
#endif
