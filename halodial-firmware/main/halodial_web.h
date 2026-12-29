/*
 * halodial_web.h — Router-style LAN web dashboard (http://<ip>/) once on Wi-Fi.
 */
#pragma once

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Start the LAN dashboard web server (starts automatically when Wi-Fi connects). */
esp_err_t halodial_web_init(void);

#ifdef __cplusplus
}
#endif
