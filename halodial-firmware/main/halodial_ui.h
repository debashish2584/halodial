/*
 * halodial_ui.h — HaloDial v2.0 Clean Luminous Dial 5-Screen LVGL UI.
 *
 * Screens:
 *   0: Home     (92 px tabular clock, radial photo vignette, weather pill,
 *                live Now Playing strip [default ON], Dial = Master Volume)
 *   1: Light    (Ambient Aura, live % inside orb, notched arc, 1-tap WiZ presets)
 *   2: Media    (Turntable Pulse dynamic Play/Pause, breathing halo, mini EQ, Dial = Volume)
 *   3: Focus    (Pomodoro timer 1-60 min, emerald sweep arc, wake-on-done pulse)
 *   4: Settings (Quick Actions + Dial = Screen Brightness, Always-On, Home Media, Web QR, Wi-Fi)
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
    HALODIAL_SCREEN_FOCUS = 3,
    HALODIAL_SCREEN_SETTINGS = 4,
    HALODIAL_SCREEN_COUNT = 5,
} halodial_screen_t;

/** Build the 5-screen LVGL interface on the active screen. */
void halodial_ui_init(void);

/** Switch active screen directly or cycle forward/backward. */
void halodial_ui_set_screen(halodial_screen_t screen);
halodial_screen_t halodial_ui_get_screen(void);
void halodial_ui_next_screen(void);
void halodial_ui_prev_screen(void);

/** Toggle jump to Settings & Quick Actions (called on 900 ms long-press). */
void halodial_ui_toggle_settings(void);

/** Dispatch rotary encoder delta (+CW / -CCW) to the active screen. */
void halodial_ui_on_encoder(int32_t delta);

/** Refresh clock, weather, photo background, and WiZ light widgets (called ~250 ms). */
void halodial_ui_update(const halodial_net_status_t *net,
                        const halodial_weather_t *wx);

/** Fast 10 ms tick: CDC media/volume sync, transient Volume HUD, Focus timer, EQ/halo pulse. */
void halodial_ui_tick(void);

#ifdef __cplusplus
}
#endif
