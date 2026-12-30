#pragma once

#include <stdbool.h>
#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

LV_FONT_DECLARE(halodial_font_clock_92);
LV_FONT_DECLARE(halodial_font_logo_54);

/**
 * Return the 20x20 LV_IMG_CF_ALPHA_4BIT weather icon descriptor for a WMO code.
 * Set style_img_recolor to halodial_weather_color_for_wmo(wmo_code, is_night).
 */
const lv_img_dsc_t *halodial_weather_icon_for_wmo(int wmo_code, bool is_night);

/**
 * Return the accent color associated with a WMO weather code (day/night aware).
 */
lv_color_t halodial_weather_color_for_wmo(int wmo_code, bool is_night);

#ifdef __cplusplus
}
#endif
