/*
 * halodial_boot.h — Signature 2.4 s Neon Boot-Up Animation ("Halodial.").
 *
 * Plays once at startup while Core 0 Wi-Fi/USB/WiZ tasks initialize in parallel,
 * then frees 100% of its LVGL objects before transitioning to Home.
 */
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Play the blocking ~2.4 s neon boot animation on a temporary LVGL screen,
 * then call ui_init_cb (under LVGL lock) to build & load the main UI before
 * deleting the boot screen so zero boot RAM remains allocated.
 */
void halodial_boot_play(void (*ui_init_cb)(void));

#ifdef __cplusplus
}
#endif
