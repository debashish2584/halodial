/*
 * halodial_ui.c — Dark, minimal round 480x480 LVGL Home screen:
 *   - Top mode pill indicator
 *   - Subtle outer ring accent
 *   - Large crisp clock + date
 *   - Bottom weather strip (temperature + condition + dimmed "stale" badge)
 *   - Setup card when HaloDial-Setup captive portal is active
 *   - Temporary 2-second brightness overlay arc on knob twist
 */
#include "halodial_ui.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

#include "esp_timer.h"
#include "lvgl.h"

#define OVERLAY_TIMEOUT_MS 2000

/* Palette */
#define COL_BG          lv_color_hex(0x0B0F17)
#define COL_RING_TRACK  lv_color_hex(0x1B2434)
#define COL_ACCENT      lv_color_hex(0x38BDF8)
#define COL_TEXT_MAIN   lv_color_hex(0xF1F5F9)
#define COL_TEXT_DIM    lv_color_hex(0x8B98AB)
#define COL_AMBER       lv_color_hex(0xF59E0B)
#define COL_GREEN       lv_color_hex(0x22C55E)
#define COL_SURFACE     lv_color_hex(0x151D2B)

static lv_obj_t *s_lbl_time = NULL;
static lv_obj_t *s_lbl_date = NULL;
static lv_obj_t *s_lbl_city = NULL;
static lv_obj_t *s_lbl_temp = NULL;
static lv_obj_t *s_lbl_cond = NULL;
static lv_obj_t *s_lbl_badge = NULL;
static lv_obj_t *s_dot_wifi = NULL;

static lv_obj_t *s_setup_card = NULL;

static lv_obj_t *s_overlay_arc = NULL;
static lv_obj_t *s_overlay_lbl = NULL;
static int64_t s_overlay_hide_ms = 0;

void halodial_ui_init(void)
{
    lv_obj_t *scr = lv_scr_act();
    lv_obj_set_style_bg_color(scr, COL_BG, 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    lv_obj_clear_flag(scr, LV_OBJ_FLAG_SCROLLABLE);

    /* Subtle outer ambient ring */
    lv_obj_t *ring = lv_arc_create(scr);
    lv_obj_set_size(ring, 456, 456);
    lv_obj_center(ring);
    lv_arc_set_bg_angles(ring, 0, 360);
    lv_arc_set_angles(ring, 0, 360);
    lv_obj_set_style_arc_color(ring, COL_RING_TRACK, LV_PART_MAIN);
    lv_obj_set_style_arc_width(ring, 4, LV_PART_MAIN);
    lv_obj_set_style_arc_width(ring, 0, LV_PART_INDICATOR);
    lv_obj_remove_style(ring, NULL, LV_PART_KNOB);
    lv_obj_clear_flag(ring, LV_OBJ_FLAG_CLICKABLE);

    /* Top mode pills (Home active) */
    const int xs[3] = { -22, 0, 22 };
    for (int i = 0; i < 3; i++) {
        lv_obj_t *dot = lv_obj_create(scr);
        lv_obj_set_size(dot, i == 0 ? 18 : 8, 8);
        lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_border_width(dot, 0, 0);
        lv_obj_set_style_bg_color(dot, i == 0 ? COL_ACCENT : COL_RING_TRACK, 0);
        lv_obj_align(dot, LV_ALIGN_TOP_MID, xs[i], 46);
    }

    /* Tiny Wi-Fi status dot */
    s_dot_wifi = lv_obj_create(scr);
    lv_obj_set_size(s_dot_wifi, 8, 8);
    lv_obj_set_style_radius(s_dot_wifi, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_border_width(s_dot_wifi, 0, 0);
    lv_obj_set_style_bg_color(s_dot_wifi, COL_AMBER, 0);
    lv_obj_align(s_dot_wifi, LV_ALIGN_TOP_MID, 0, 72);

    /* Large clock time */
    s_lbl_time = lv_label_create(scr);
    lv_label_set_text(s_lbl_time, "--:--");
    lv_obj_set_style_text_font(s_lbl_time, &lv_font_montserrat_48, 0);
    lv_obj_set_style_text_color(s_lbl_time, COL_TEXT_MAIN, 0);
    lv_obj_align(s_lbl_time, LV_ALIGN_CENTER, 0, -48);

    /* Date label */
    s_lbl_date = lv_label_create(scr);
    lv_label_set_text(s_lbl_date, "Syncing time...");
    lv_obj_set_style_text_font(s_lbl_date, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(s_lbl_date, COL_TEXT_DIM, 0);
    lv_obj_align(s_lbl_date, LV_ALIGN_CENTER, 0, 12);

    /* Subtle divider */
    lv_obj_t *div = lv_obj_create(scr);
    lv_obj_set_size(div, 180, 2);
    lv_obj_set_style_border_width(div, 0, 0);
    lv_obj_set_style_bg_color(div, COL_RING_TRACK, 0);
    lv_obj_align(div, LV_ALIGN_CENTER, 0, 52);

    /* Weather strip */
    s_lbl_temp = lv_label_create(scr);
    lv_label_set_text(s_lbl_temp, "--°C");
    lv_obj_set_style_text_font(s_lbl_temp, &lv_font_montserrat_28, 0);
    lv_obj_set_style_text_color(s_lbl_temp, COL_TEXT_MAIN, 0);
    lv_obj_align(s_lbl_temp, LV_ALIGN_CENTER, 0, 88);

    s_lbl_cond = lv_label_create(scr);
    lv_label_set_text(s_lbl_cond, "Waiting for weather");
    lv_obj_set_style_text_font(s_lbl_cond, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(s_lbl_cond, COL_TEXT_DIM, 0);
    lv_obj_align(s_lbl_cond, LV_ALIGN_CENTER, 0, 122);

    s_lbl_city = lv_label_create(scr);
    lv_label_set_text(s_lbl_city, "");
    lv_obj_set_style_text_font(s_lbl_city, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(s_lbl_city, COL_TEXT_DIM, 0);
    lv_obj_align(s_lbl_city, LV_ALIGN_CENTER, 0, 148);

    /* Dimmed "stale" badge (desk furniture never shows harsh errors) */
    s_lbl_badge = lv_label_create(scr);
    lv_label_set_text(s_lbl_badge, "stale");
    lv_obj_set_style_text_font(s_lbl_badge, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(s_lbl_badge, COL_AMBER, 0);
    lv_obj_set_style_bg_color(s_lbl_badge, COL_SURFACE, 0);
    lv_obj_set_style_bg_opa(s_lbl_badge, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_hor(s_lbl_badge, 10, 0);
    lv_obj_set_style_pad_ver(s_lbl_badge, 3, 0);
    lv_obj_set_style_radius(s_lbl_badge, 10, 0);
    lv_obj_align(s_lbl_badge, LV_ALIGN_BOTTOM_MID, 0, -48);
    lv_obj_add_flag(s_lbl_badge, LV_OBJ_FLAG_HIDDEN);

    /* First-run / captive portal card */
    s_setup_card = lv_obj_create(scr);
    lv_obj_set_size(s_setup_card, 320, 220);
    lv_obj_center(s_setup_card);
    lv_obj_set_style_bg_color(s_setup_card, COL_SURFACE, 0);
    lv_obj_set_style_border_color(s_setup_card, COL_ACCENT, 0);
    lv_obj_set_style_border_width(s_setup_card, 2, 0);
    lv_obj_set_style_radius(s_setup_card, 24, 0);
    lv_obj_clear_flag(s_setup_card, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *t = lv_label_create(s_setup_card);
    lv_label_set_text(t, "Wi-Fi Setup");
    lv_obj_set_style_text_font(t, &lv_font_montserrat_28, 0);
    lv_obj_set_style_text_color(t, COL_TEXT_MAIN, 0);
    lv_obj_align(t, LV_ALIGN_TOP_MID, 0, 18);

    lv_obj_t *b = lv_label_create(s_setup_card);
    lv_label_set_text(b, "1. Join Wi-Fi:\nHaloDial-Setup\n\n2. Open browser:\n192.168.4.1");
    lv_obj_set_style_text_align(b, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(b, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(b, COL_TEXT_DIM, 0);
    lv_obj_align(b, LV_ALIGN_CENTER, 0, 22);
    lv_obj_add_flag(s_setup_card, LV_OBJ_FLAG_HIDDEN);

    /* Brightness overlay arc (shown for 2 s when knob rotates) */
    s_overlay_arc = lv_arc_create(scr);
    lv_obj_set_size(s_overlay_arc, 456, 456);
    lv_obj_center(s_overlay_arc);
    lv_arc_set_rotation(s_overlay_arc, 135);
    lv_arc_set_bg_angles(s_overlay_arc, 0, 270);
    lv_arc_set_range(s_overlay_arc, 5, 100);
    lv_arc_set_value(s_overlay_arc, 80);
    lv_obj_set_style_arc_color(s_overlay_arc, COL_RING_TRACK, LV_PART_MAIN);
    lv_obj_set_style_arc_color(s_overlay_arc, COL_ACCENT, LV_PART_INDICATOR);
    lv_obj_set_style_arc_width(s_overlay_arc, 14, LV_PART_MAIN);
    lv_obj_set_style_arc_width(s_overlay_arc, 14, LV_PART_INDICATOR);
    lv_obj_remove_style(s_overlay_arc, NULL, LV_PART_KNOB);
    lv_obj_clear_flag(s_overlay_arc, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(s_overlay_arc, LV_OBJ_FLAG_HIDDEN);

    s_overlay_lbl = lv_label_create(scr);
    lv_label_set_text(s_overlay_lbl, "80%");
    lv_obj_set_style_text_font(s_overlay_lbl, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(s_overlay_lbl, COL_ACCENT, 0);
    lv_obj_set_style_bg_color(s_overlay_lbl, COL_SURFACE, 0);
    lv_obj_set_style_bg_opa(s_overlay_lbl, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_hor(s_overlay_lbl, 14, 0);
    lv_obj_set_style_pad_ver(s_overlay_lbl, 6, 0);
    lv_obj_set_style_radius(s_overlay_lbl, 14, 0);
    lv_obj_align(s_overlay_lbl, LV_ALIGN_BOTTOM_MID, 0, -40);
    lv_obj_add_flag(s_overlay_lbl, LV_OBJ_FLAG_HIDDEN);
}

void halodial_ui_update(const halodial_net_status_t *net,
                        const halodial_weather_t *wx)
{
    if (!net || !wx) return;

    /* Wi-Fi dot */
    if (net->wifi_connected) {
        lv_obj_set_style_bg_color(s_dot_wifi, COL_GREEN, 0);
    } else if (net->portal_active) {
        lv_obj_set_style_bg_color(s_dot_wifi, COL_ACCENT, 0);
    } else {
        lv_obj_set_style_bg_color(s_dot_wifi, COL_AMBER, 0);
    }

    /* Setup portal card */
    if (net->portal_active) {
        lv_obj_clear_flag(s_setup_card, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_lbl_time, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_lbl_date, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_lbl_temp, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_lbl_cond, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_lbl_city, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_lbl_badge, LV_OBJ_FLAG_HIDDEN);
        return;
    } else {
        lv_obj_add_flag(s_setup_card, LV_OBJ_FLAG_HIDDEN);
        lv_obj_clear_flag(s_lbl_time, LV_OBJ_FLAG_HIDDEN);
        lv_obj_clear_flag(s_lbl_date, LV_OBJ_FLAG_HIDDEN);
        lv_obj_clear_flag(s_lbl_temp, LV_OBJ_FLAG_HIDDEN);
        lv_obj_clear_flag(s_lbl_cond, LV_OBJ_FLAG_HIDDEN);
        lv_obj_clear_flag(s_lbl_city, LV_OBJ_FLAG_HIDDEN);
    }

    /* Clock & date */
    if (net->time_synced) {
        time_t now = time(NULL);
        struct tm ti;
        localtime_r(&now, &ti);

        char tbuf[16];
        snprintf(tbuf, sizeof(tbuf), "%02d:%02d", ti.tm_hour, ti.tm_min);
        lv_label_set_text(s_lbl_time, tbuf);

        char dbuf[32];
        strftime(dbuf, sizeof(dbuf), "%a, %d %b", &ti);
        lv_label_set_text(s_lbl_date, dbuf);
    } else {
        lv_label_set_text(s_lbl_time, "--:--");
        lv_label_set_text(s_lbl_date, net->wifi_connected ? "Syncing time..." : "Offline");
    }

    /* Weather strip */
    if (wx->valid) {
        char tmp[16];
        snprintf(tmp, sizeof(tmp), "%.0f°C", wx->temp_c);
        lv_label_set_text(s_lbl_temp, tmp);
        lv_label_set_text(s_lbl_cond, wx->condition);
        lv_label_set_text(s_lbl_city, net->city);

        if (wx->stale) {
            lv_obj_clear_flag(s_lbl_badge, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(s_lbl_badge, LV_OBJ_FLAG_HIDDEN);
        }
    } else {
        lv_label_set_text(s_lbl_temp, "--°C");
        lv_label_set_text(s_lbl_cond, net->wifi_connected ? "Fetching weather..." : "No cached data");
        lv_label_set_text(s_lbl_city, net->city);
        lv_obj_add_flag(s_lbl_badge, LV_OBJ_FLAG_HIDDEN);
    }
}

void halodial_ui_show_brightness_overlay(uint8_t percent)
{
    char buf[16];
    snprintf(buf, sizeof(buf), "BL %u%%", (unsigned)percent);
    lv_arc_set_value(s_overlay_arc, percent);
    lv_label_set_text(s_overlay_lbl, buf);
    lv_obj_clear_flag(s_overlay_arc, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(s_overlay_lbl, LV_OBJ_FLAG_HIDDEN);
    s_overlay_hide_ms = (esp_timer_get_time() / 1000) + OVERLAY_TIMEOUT_MS;
}

void halodial_ui_tick(void)
{
    if (s_overlay_hide_ms > 0 && (esp_timer_get_time() / 1000) >= s_overlay_hide_ms) {
        lv_obj_add_flag(s_overlay_arc, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_overlay_lbl, LV_OBJ_FLAG_HIDDEN);
        s_overlay_hide_ms = 0;
    }
}
