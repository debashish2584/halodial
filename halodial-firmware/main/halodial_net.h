/*
 * halodial_net.h — NVS config, HaloDial-Setup captive portal, SNTP clock,
 *                  and keyless Open-Meteo weather client (15-min cache).
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <time.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    bool configured;
    bool wifi_connected;
    bool portal_active;
    bool time_synced;
    char ssid[33];
    char ip[16];
    char city[48];
    char tz[48];
    float lat;
    float lon;
} halodial_net_status_t;

typedef struct {
    bool valid;
    bool stale;
    float temp_c;
    int weather_code;
    char condition[32];
    int64_t updated_epoch;
} halodial_weather_t;

/** Initialize NVS, load cached weather & config, start Wi-Fi STA or captive portal. */
esp_err_t halodial_net_init(void);

/** Force-start the HaloDial-Setup captive portal (e.g., on 3 s button hold). */
void halodial_net_start_portal(void);

/** Copy current network/time status safely. */
void halodial_net_get_status(halodial_net_status_t *out);

/** Copy latest weather snapshot safely (includes NVS-cached fallback). */
void halodial_net_get_weather(halodial_weather_t *out);

#ifdef __cplusplus
}
#endif
