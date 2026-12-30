/*
 * halodial_ui.c — Dark, minimal round 480x480 LVGL UI:
 *   Pill 1 (Home):  Clock + date + weather strip + dimmed stale badge + BL overlay
 *   Pill 2 (Light): Adaptive WiZ light control:
 *                     - RGB bulb (Balcony Light): touch color wheel + outer dim arc
 *                     - TW bulb  (Desk Light):    Warm <-> Cool slider + outer dim arc
 *                     - < / > buttons switch bulbs; center button toggles ON/OFF
 */
#include "halodial_ui.h"
#include "halodial_wiz.h"
#include "halodial_hid.h"
#include "halodial_photos.h"
#include "hal_board.h"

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
#define COL_WARM        lv_color_hex(0xFFB357)
#define COL_COOL        lv_color_hex(0xDCEEFF)

static halodial_screen_t s_screen = HALODIAL_SCREEN_HOME;
static int s_active_bulb = 0;

/* Shared top mode pills */
static lv_obj_t *s_pills[3];
static lv_obj_t *s_dot_wifi = NULL;

/* Screen containers */
static lv_obj_t *s_home_grp = NULL;
static lv_obj_t *s_light_grp = NULL;
static lv_obj_t *s_media_grp = NULL;

/* Media widgets */
static lv_obj_t *s_media_arc = NULL;
static lv_obj_t *s_media_title = NULL;
static lv_obj_t *s_media_status = NULL;
static lv_obj_t *s_media_vol_lbl = NULL;
static lv_obj_t *s_media_btn_mute = NULL;
static int s_media_vol_est = 50;
static bool s_media_muted = false;
static int64_t s_last_media_input_ms = 0;
static uint32_t s_last_media_seq = 0;
static bool s_media_pending_sync = false;
static bool s_media_ui_inited = false;
static char s_shown_media_title[96] = "";
static char s_shown_media_status[64] = "";
static bool s_shown_media_usb = false;
static uint32_t s_last_photo_gen = 0xFFFFFFFFu;

/* Home widgets */
static lv_obj_t *s_bg_photo = NULL;
static lv_obj_t *s_bg_scrim = NULL;
static lv_obj_t *s_lbl_time = NULL;
static lv_obj_t *s_lbl_date = NULL;
static lv_obj_t *s_lbl_city = NULL;
static lv_obj_t *s_lbl_temp = NULL;
static lv_obj_t *s_lbl_cond = NULL;
static lv_obj_t *s_lbl_badge = NULL;
static lv_obj_t *s_setup_card = NULL;
static lv_obj_t *s_info_btn = NULL;
static lv_obj_t *s_info_popup = NULL;
static lv_obj_t *s_info_url_lbl = NULL;
static lv_obj_t *s_overlay_arc = NULL;
static lv_obj_t *s_overlay_lbl = NULL;
static int64_t s_overlay_hide_ms = 0;

/* Light widgets */
static lv_obj_t *s_light_arc = NULL;
static lv_obj_t *s_light_name = NULL;
static lv_obj_t *s_light_dim_lbl = NULL;
static lv_obj_t *s_light_btn_pwr = NULL;
static lv_obj_t *s_light_pwr_lbl = NULL;
static lv_obj_t *s_light_colorwheel = NULL;
static lv_obj_t *s_light_tw_slider = NULL;
static lv_obj_t *s_light_tw_lbl = NULL;
static lv_obj_t *s_light_empty_lbl = NULL;
static lv_obj_t *s_light_btn_prev = NULL;
static lv_obj_t *s_light_btn_next = NULL;

static int64_t s_last_touch_ctrl_ms = 0;

static void update_pills(void)
{
    for (int i = 0; i < 3; i++) {
        bool active = (i == (int)s_screen);
        lv_obj_set_width(s_pills[i], active ? 20 : 8);
        lv_obj_set_style_bg_color(s_pills[i], active ? COL_ACCENT : COL_RING_TRACK, 0);
    }
}

/* ---------------- Event callbacks ---------------- */
static void on_pill_zone_click(lv_event_t *e)
{
    (void)e;
    halodial_ui_next_screen();
}

static void on_bulb_prev(lv_event_t *e)
{
    (void)e;
    int cnt = halodial_wiz_get_count();
    if (cnt > 0) {
        s_active_bulb = (s_active_bulb - 1 + cnt) % cnt;
        s_last_touch_ctrl_ms = 0;
    }
}

static void on_bulb_next(lv_event_t *e)
{
    (void)e;
    int cnt = halodial_wiz_get_count();
    if (cnt > 0) {
        s_active_bulb = (s_active_bulb + 1) % cnt;
        s_last_touch_ctrl_ms = 0;
    }
}

static void on_bulb_power(lv_event_t *e)
{
    (void)e;
    halodial_wiz_bulb_t b;
    if (halodial_wiz_get_bulb(s_active_bulb, &b)) {
        halodial_wiz_set_power(s_active_bulb, !b.state);
        s_last_touch_ctrl_ms = esp_timer_get_time() / 1000;
    }
}

static void on_colorwheel_changed(lv_event_t *e)
{
    (void)e;
    lv_color_t c = lv_colorwheel_get_rgb(s_light_colorwheel);
    uint8_t r = (uint8_t)(LV_COLOR_GET_R(c) * 255 / 31);
    uint8_t g = (uint8_t)(LV_COLOR_GET_G(c) * 255 / 63);
    uint8_t bl = (uint8_t)(LV_COLOR_GET_B(c) * 255 / 31);
    halodial_wiz_set_rgb(s_active_bulb, r, g, bl);
    s_last_touch_ctrl_ms = esp_timer_get_time() / 1000;
}

static void on_tw_slider_changed(lv_event_t *e)
{
    (void)e;
    int32_t k = lv_slider_get_value(s_light_tw_slider);
    char buf[16];
    snprintf(buf, sizeof(buf), "%ld K", (long)k);
    lv_label_set_text(s_light_tw_lbl, buf);
    halodial_wiz_set_temp(s_active_bulb, (uint16_t)k);
    s_last_touch_ctrl_ms = esp_timer_get_time() / 1000;
}

static void on_info_open(lv_event_t *e)
{
    (void)e;
    halodial_net_status_t net;
    halodial_net_get_status(&net);
    char buf[96];
    if (net.wifi_connected && net.ip[0]) {
        snprintf(buf, sizeof(buf),
                 "Open in browser:\nhttp://%s/\n\nHold knob 3s\nto change Wi-Fi", net.ip);
    } else {
        snprintf(buf, sizeof(buf), "Not connected to Wi-Fi.\n\nHold knob 3s\nto run Wi-Fi Setup");
    }
    lv_label_set_text(s_info_url_lbl, buf);
    lv_obj_clear_flag(s_info_popup, LV_OBJ_FLAG_HIDDEN);
}

static void on_info_close(lv_event_t *e)
{
    (void)e;
    lv_obj_add_flag(s_info_popup, LV_OBJ_FLAG_HIDDEN);
}

/* ---------------- Build Home screen ---------------- */
static void build_home_group(lv_obj_t *parent)
{
    s_home_grp = lv_obj_create(parent);
    lv_obj_set_size(s_home_grp, 480, 480);
    lv_obj_center(s_home_grp);
    lv_obj_set_style_bg_opa(s_home_grp, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(s_home_grp, 0, 0);
    lv_obj_clear_flag(s_home_grp, LV_OBJ_FLAG_SCROLLABLE);

    /* Background photo slideshow + dark readability scrim */
    s_bg_photo = lv_img_create(s_home_grp);
    lv_obj_set_size(s_bg_photo, 480, 480);
    lv_obj_center(s_bg_photo);
    lv_obj_add_flag(s_bg_photo, LV_OBJ_FLAG_HIDDEN);

    s_bg_scrim = lv_obj_create(s_home_grp);
    lv_obj_set_size(s_bg_scrim, 480, 480);
    lv_obj_center(s_bg_scrim);
    lv_obj_set_style_border_width(s_bg_scrim, 0, 0);
    lv_obj_set_style_bg_color(s_bg_scrim, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(s_bg_scrim, LV_OPA_50, 0);
    lv_obj_clear_flag(s_bg_scrim, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(s_bg_scrim, LV_OBJ_FLAG_HIDDEN);

    /* Subtle outer ambient ring */
    lv_obj_t *ring = lv_arc_create(s_home_grp);
    lv_obj_set_size(ring, 456, 456);
    lv_obj_center(ring);
    lv_arc_set_bg_angles(ring, 0, 360);
    lv_arc_set_angles(ring, 0, 360);
    lv_obj_set_style_arc_color(ring, COL_RING_TRACK, LV_PART_MAIN);
    lv_obj_set_style_arc_width(ring, 4, LV_PART_MAIN);
    lv_obj_set_style_arc_width(ring, 0, LV_PART_INDICATOR);
    lv_obj_remove_style(ring, NULL, LV_PART_KNOB);
    lv_obj_clear_flag(ring, LV_OBJ_FLAG_CLICKABLE);

    /* Large clock */
    s_lbl_time = lv_label_create(s_home_grp);
    lv_label_set_text(s_lbl_time, "--:--");
    lv_obj_set_style_text_font(s_lbl_time, &lv_font_montserrat_48, 0);
    lv_obj_set_style_text_color(s_lbl_time, COL_TEXT_MAIN, 0);
    lv_obj_align(s_lbl_time, LV_ALIGN_CENTER, 0, -48);

    s_lbl_date = lv_label_create(s_home_grp);
    lv_label_set_text(s_lbl_date, "Syncing time...");
    lv_obj_set_style_text_font(s_lbl_date, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(s_lbl_date, COL_TEXT_DIM, 0);
    lv_obj_align(s_lbl_date, LV_ALIGN_CENTER, 0, 12);

    lv_obj_t *div = lv_obj_create(s_home_grp);
    lv_obj_set_size(div, 180, 2);
    lv_obj_set_style_border_width(div, 0, 0);
    lv_obj_set_style_bg_color(div, COL_RING_TRACK, 0);
    lv_obj_align(div, LV_ALIGN_CENTER, 0, 52);

    s_lbl_temp = lv_label_create(s_home_grp);
    lv_label_set_text(s_lbl_temp, "--°C");
    lv_obj_set_style_text_font(s_lbl_temp, &lv_font_montserrat_28, 0);
    lv_obj_set_style_text_color(s_lbl_temp, COL_TEXT_MAIN, 0);
    lv_obj_align(s_lbl_temp, LV_ALIGN_CENTER, 0, 88);

    s_lbl_cond = lv_label_create(s_home_grp);
    lv_label_set_text(s_lbl_cond, "Waiting for weather");
    lv_obj_set_style_text_font(s_lbl_cond, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(s_lbl_cond, COL_TEXT_DIM, 0);
    lv_obj_align(s_lbl_cond, LV_ALIGN_CENTER, 0, 122);

    s_lbl_city = lv_label_create(s_home_grp);
    lv_label_set_text(s_lbl_city, "");
    lv_obj_set_style_text_font(s_lbl_city, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(s_lbl_city, COL_TEXT_DIM, 0);
    lv_obj_align(s_lbl_city, LV_ALIGN_CENTER, 0, 148);

    s_lbl_badge = lv_label_create(s_home_grp);
    lv_label_set_text(s_lbl_badge, "stale");
    lv_obj_set_style_text_font(s_lbl_badge, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(s_lbl_badge, COL_AMBER, 0);
    lv_obj_set_style_bg_color(s_lbl_badge, COL_SURFACE, 0);
    lv_obj_set_style_bg_opa(s_lbl_badge, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_hor(s_lbl_badge, 10, 0);
    lv_obj_set_style_pad_ver(s_lbl_badge, 3, 0);
    lv_obj_set_style_radius(s_lbl_badge, 10, 0);
    lv_obj_align(s_lbl_badge, LV_ALIGN_BOTTOM_MID, 0, -82);
    lv_obj_add_flag(s_lbl_badge, LV_OBJ_FLAG_HIDDEN);

    /* Subtle tappable "Setup" pill button on Home */
    s_info_btn = lv_btn_create(s_home_grp);
    lv_obj_set_size(s_info_btn, 92, 30);
    lv_obj_set_style_radius(s_info_btn, 15, 0);
    lv_obj_set_style_bg_color(s_info_btn, COL_SURFACE, 0);
    lv_obj_set_style_border_width(s_info_btn, 1, 0);
    lv_obj_set_style_border_color(s_info_btn, COL_RING_TRACK, 0);
    lv_obj_align(s_info_btn, LV_ALIGN_BOTTOM_MID, 0, -34);
    lv_obj_add_event_cb(s_info_btn, on_info_open, LV_EVENT_CLICKED, NULL);
    lv_obj_t *sbl = lv_label_create(s_info_btn);
    lv_label_set_text(sbl, "Setup");
    lv_obj_set_style_text_font(sbl, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(sbl, COL_TEXT_DIM, 0);
    lv_obj_center(sbl);

    /* Live dashboard IP popup */
    s_info_popup = lv_obj_create(s_home_grp);
    lv_obj_set_size(s_info_popup, 320, 224);
    lv_obj_center(s_info_popup);
    lv_obj_set_style_bg_color(s_info_popup, COL_SURFACE, 0);
    lv_obj_set_style_border_color(s_info_popup, COL_ACCENT, 0);
    lv_obj_set_style_border_width(s_info_popup, 2, 0);
    lv_obj_set_style_radius(s_info_popup, 22, 0);
    lv_obj_clear_flag(s_info_popup, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *ipt = lv_label_create(s_info_popup);
    lv_label_set_text(ipt, "HaloDial Web");
    lv_obj_set_style_text_font(ipt, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(ipt, COL_TEXT_MAIN, 0);
    lv_obj_align(ipt, LV_ALIGN_TOP_MID, 0, 10);

    s_info_url_lbl = lv_label_create(s_info_popup);
    lv_label_set_text(s_info_url_lbl, "");
    lv_obj_set_style_text_align(s_info_url_lbl, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(s_info_url_lbl, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(s_info_url_lbl, COL_ACCENT, 0);
    lv_obj_align(s_info_url_lbl, LV_ALIGN_CENTER, 0, -4);

    lv_obj_t *cbtn = lv_btn_create(s_info_popup);
    lv_obj_set_size(cbtn, 100, 34);
    lv_obj_set_style_radius(cbtn, 12, 0);
    lv_obj_set_style_bg_color(cbtn, COL_ACCENT, 0);
    lv_obj_align(cbtn, LV_ALIGN_BOTTOM_MID, 0, -6);
    lv_obj_add_event_cb(cbtn, on_info_close, LV_EVENT_CLICKED, NULL);
    lv_obj_t *cl = lv_label_create(cbtn);
    lv_label_set_text(cl, "Close");
    lv_obj_set_style_text_color(cl, COL_BG, 0);
    lv_obj_center(cl);
    lv_obj_add_flag(s_info_popup, LV_OBJ_FLAG_HIDDEN);

    /* Captive portal card */
    s_setup_card = lv_obj_create(s_home_grp);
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

    /* Brightness overlay arc */
    s_overlay_arc = lv_arc_create(s_home_grp);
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

    s_overlay_lbl = lv_label_create(s_home_grp);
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

/* ---------------- Build adaptive WiZ Light screen ---------------- */
static void build_light_group(lv_obj_t *parent)
{
    s_light_grp = lv_obj_create(parent);
    lv_obj_set_size(s_light_grp, 480, 480);
    lv_obj_center(s_light_grp);
    lv_obj_set_style_bg_opa(s_light_grp, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(s_light_grp, 0, 0);
    lv_obj_clear_flag(s_light_grp, LV_OBJ_FLAG_SCROLLABLE);

    /* Outer brightness arc (controlled by rotary knob) */
    s_light_arc = lv_arc_create(s_light_grp);
    lv_obj_set_size(s_light_arc, 456, 456);
    lv_obj_center(s_light_arc);
    lv_arc_set_rotation(s_light_arc, 135);
    lv_arc_set_bg_angles(s_light_arc, 0, 270);
    lv_arc_set_range(s_light_arc, 10, 100);
    lv_arc_set_value(s_light_arc, 100);
    lv_obj_set_style_arc_color(s_light_arc, COL_RING_TRACK, LV_PART_MAIN);
    lv_obj_set_style_arc_color(s_light_arc, COL_ACCENT, LV_PART_INDICATOR);
    lv_obj_set_style_arc_width(s_light_arc, 14, LV_PART_MAIN);
    lv_obj_set_style_arc_width(s_light_arc, 14, LV_PART_INDICATOR);
    lv_obj_remove_style(s_light_arc, NULL, LV_PART_KNOB);
    lv_obj_clear_flag(s_light_arc, LV_OBJ_FLAG_CLICKABLE);

    /* Bulb switcher header (< Balcony Light >) */
    s_light_name = lv_label_create(s_light_grp);
    lv_label_set_text(s_light_name, "Searching...");
    lv_obj_set_style_text_font(s_light_name, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(s_light_name, COL_TEXT_MAIN, 0);
    lv_obj_align(s_light_name, LV_ALIGN_TOP_MID, 0, 86);

    s_light_btn_prev = lv_btn_create(s_light_grp);
    lv_obj_set_size(s_light_btn_prev, 46, 40);
    lv_obj_set_style_bg_color(s_light_btn_prev, COL_SURFACE, 0);
    lv_obj_set_style_radius(s_light_btn_prev, 12, 0);
    lv_obj_align(s_light_btn_prev, LV_ALIGN_TOP_MID, -112, 78);
    lv_obj_add_event_cb(s_light_btn_prev, on_bulb_prev, LV_EVENT_CLICKED, NULL);
    lv_obj_t *pl = lv_label_create(s_light_btn_prev);
    lv_label_set_text(pl, LV_SYMBOL_LEFT);
    lv_obj_center(pl);

    s_light_btn_next = lv_btn_create(s_light_grp);
    lv_obj_set_size(s_light_btn_next, 46, 40);
    lv_obj_set_style_bg_color(s_light_btn_next, COL_SURFACE, 0);
    lv_obj_set_style_radius(s_light_btn_next, 12, 0);
    lv_obj_align(s_light_btn_next, LV_ALIGN_TOP_MID, 112, 78);
    lv_obj_add_event_cb(s_light_btn_next, on_bulb_next, LV_EVENT_CLICKED, NULL);
    lv_obj_t *nl = lv_label_create(s_light_btn_next);
    lv_label_set_text(nl, LV_SYMBOL_RIGHT);
    lv_obj_center(nl);

    /* RGB Color Wheel (shown for RGB bulbs like Balcony Light) */
    s_light_colorwheel = lv_colorwheel_create(s_light_grp, true);
    lv_obj_set_size(s_light_colorwheel, 224, 224);
    lv_obj_set_style_arc_width(s_light_colorwheel, 28, LV_PART_MAIN);
    lv_obj_align(s_light_colorwheel, LV_ALIGN_CENTER, 0, 12);
    lv_obj_add_event_cb(s_light_colorwheel, on_colorwheel_changed, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_add_flag(s_light_colorwheel, LV_OBJ_FLAG_HIDDEN);

    /* Tunable White Warm <-> Cool Slider (shown for TW bulbs like Desk Light) */
    s_light_tw_slider = lv_slider_create(s_light_grp);
    lv_obj_set_size(s_light_tw_slider, 250, 26);
    lv_slider_set_range(s_light_tw_slider, 2700, 6500);
    lv_slider_set_value(s_light_tw_slider, 4000, LV_ANIM_OFF);
    lv_obj_set_style_bg_color(s_light_tw_slider, COL_WARM, LV_PART_MAIN);
    lv_obj_set_style_bg_grad_color(s_light_tw_slider, COL_COOL, LV_PART_MAIN);
    lv_obj_set_style_bg_grad_dir(s_light_tw_slider, LV_GRAD_DIR_HOR, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(s_light_tw_slider, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(s_light_tw_slider, LV_OPA_TRANSP, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(s_light_tw_slider, COL_TEXT_MAIN, LV_PART_KNOB);
    lv_obj_set_style_pad_all(s_light_tw_slider, 6, LV_PART_KNOB);
    lv_obj_align(s_light_tw_slider, LV_ALIGN_CENTER, 0, 74);
    lv_obj_add_event_cb(s_light_tw_slider, on_tw_slider_changed, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_add_flag(s_light_tw_slider, LV_OBJ_FLAG_HIDDEN);

    s_light_tw_lbl = lv_label_create(s_light_grp);
    lv_label_set_text(s_light_tw_lbl, "4000 K");
    lv_obj_set_style_text_font(s_light_tw_lbl, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(s_light_tw_lbl, COL_TEXT_DIM, 0);
    lv_obj_align(s_light_tw_lbl, LV_ALIGN_CENTER, 0, 108);
    lv_obj_add_flag(s_light_tw_lbl, LV_OBJ_FLAG_HIDDEN);

    /* Center ON/OFF power button */
    s_light_btn_pwr = lv_btn_create(s_light_grp);
    lv_obj_set_size(s_light_btn_pwr, 104, 104);
    lv_obj_set_style_radius(s_light_btn_pwr, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(s_light_btn_pwr, COL_SURFACE, 0);
    lv_obj_set_style_border_width(s_light_btn_pwr, 3, 0);
    lv_obj_set_style_border_color(s_light_btn_pwr, COL_ACCENT, 0);
    lv_obj_align(s_light_btn_pwr, LV_ALIGN_CENTER, 0, 12);
    lv_obj_add_event_cb(s_light_btn_pwr, on_bulb_power, LV_EVENT_CLICKED, NULL);

    s_light_pwr_lbl = lv_label_create(s_light_btn_pwr);
    lv_label_set_text(s_light_pwr_lbl, "ON");
    lv_obj_set_style_text_font(s_light_pwr_lbl, &lv_font_montserrat_28, 0);
    lv_obj_set_style_text_color(s_light_pwr_lbl, COL_TEXT_MAIN, 0);
    lv_obj_center(s_light_pwr_lbl);

    /* Brightness % readout */
    s_light_dim_lbl = lv_label_create(s_light_grp);
    lv_label_set_text(s_light_dim_lbl, "--%");
    lv_obj_set_style_text_font(s_light_dim_lbl, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(s_light_dim_lbl, COL_ACCENT, 0);
    lv_obj_align(s_light_dim_lbl, LV_ALIGN_BOTTOM_MID, 0, -48);

    /* Empty state label */
    s_light_empty_lbl = lv_label_create(s_light_grp);
    lv_label_set_text(s_light_empty_lbl, "Discovering WiZ lights...");
    lv_obj_set_style_text_font(s_light_empty_lbl, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(s_light_empty_lbl, COL_TEXT_DIM, 0);
    lv_obj_center(s_light_empty_lbl);

    lv_obj_add_flag(s_light_grp, LV_OBJ_FLAG_HIDDEN);
}

/* ---------------- Media callbacks ---------------- */
static void on_media_play_pause(lv_event_t *e)
{
    (void)e;
    halodial_hid_play_pause();
}

static void on_media_prev(lv_event_t *e)
{
    (void)e;
    halodial_hid_prev();
}

static void on_media_next(lv_event_t *e)
{
    (void)e;
    halodial_hid_next();
}

static void on_media_mute(lv_event_t *e)
{
    (void)e;
    s_media_muted = !s_media_muted;
    s_last_media_input_ms = esp_timer_get_time() / 1000;
    s_media_pending_sync = true;
    halodial_hid_mute();
    char vbuf[16];
    snprintf(vbuf, sizeof(vbuf), s_media_muted ? "MUTED" : "VOL %d%%", s_media_vol_est);
    lv_label_set_text(s_media_vol_lbl, vbuf);
    lv_obj_set_style_border_width(s_media_btn_mute, s_media_muted ? 2 : 0, 0);
    lv_obj_set_style_border_color(s_media_btn_mute, COL_AMBER, 0);
}

/* ---------------- Build Media / Volume HID screen ---------------- */
static void build_media_group(lv_obj_t *parent)
{
    s_media_grp = lv_obj_create(parent);
    lv_obj_set_size(s_media_grp, 480, 480);
    lv_obj_center(s_media_grp);
    lv_obj_set_style_bg_opa(s_media_grp, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(s_media_grp, 0, 0);
    lv_obj_clear_flag(s_media_grp, LV_OBJ_FLAG_SCROLLABLE);

    /* Outer volume arc (relative estimate; knob sends real HID Vol+/-) */
    s_media_arc = lv_arc_create(s_media_grp);
    lv_obj_set_size(s_media_arc, 456, 456);
    lv_obj_center(s_media_arc);
    lv_arc_set_rotation(s_media_arc, 135);
    lv_arc_set_bg_angles(s_media_arc, 0, 270);
    lv_arc_set_range(s_media_arc, 0, 100);
    lv_arc_set_value(s_media_arc, s_media_vol_est);
    lv_obj_set_style_arc_color(s_media_arc, COL_RING_TRACK, LV_PART_MAIN);
    lv_obj_set_style_arc_color(s_media_arc, COL_ACCENT, LV_PART_INDICATOR);
    lv_obj_set_style_arc_width(s_media_arc, 14, LV_PART_MAIN);
    lv_obj_set_style_arc_width(s_media_arc, 14, LV_PART_INDICATOR);
    lv_obj_remove_style(s_media_arc, NULL, LV_PART_KNOB);
    lv_obj_clear_flag(s_media_arc, LV_OBJ_FLAG_CLICKABLE);

    /* Header (auto-scrolls long song titles from CDC bridge) */
    s_media_title = lv_label_create(s_media_grp);
    lv_label_set_text(s_media_title, "Media & Volume");
    lv_obj_set_width(s_media_title, 280);
    lv_obj_set_style_text_align(s_media_title, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(s_media_title, LV_LABEL_LONG_SCROLL_CIRCULAR);
    lv_obj_set_style_text_font(s_media_title, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(s_media_title, COL_TEXT_MAIN, 0);
    lv_obj_align(s_media_title, LV_ALIGN_TOP_MID, 0, 86);

    s_media_status = lv_label_create(s_media_grp);
    lv_label_set_text(s_media_status, "USB Ready");
    lv_obj_set_width(s_media_status, 240);
    lv_obj_set_style_text_align(s_media_status, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(s_media_status, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_font(s_media_status, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(s_media_status, COL_GREEN, 0);
    lv_obj_align(s_media_status, LV_ALIGN_TOP_MID, 0, 114);

    /* Center Play / Pause button */
    lv_obj_t *btn_play = lv_btn_create(s_media_grp);
    lv_obj_set_size(btn_play, 118, 118);
    lv_obj_set_style_radius(btn_play, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(btn_play, COL_SURFACE, 0);
    lv_obj_set_style_border_width(btn_play, 3, 0);
    lv_obj_set_style_border_color(btn_play, COL_ACCENT, 0);
    lv_obj_align(btn_play, LV_ALIGN_CENTER, 0, -10);
    lv_obj_add_event_cb(btn_play, on_media_play_pause, LV_EVENT_CLICKED, NULL);

    lv_obj_t *lbl_play = lv_label_create(btn_play);
    lv_label_set_text(lbl_play, LV_SYMBOL_PLAY " " LV_SYMBOL_PAUSE);
    lv_obj_set_style_text_font(lbl_play, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(lbl_play, COL_TEXT_MAIN, 0);
    lv_obj_center(lbl_play);

    /* Bottom transport row: Prev / Mute / Next */
    lv_obj_t *btn_prev = lv_btn_create(s_media_grp);
    lv_obj_set_size(btn_prev, 64, 50);
    lv_obj_set_style_bg_color(btn_prev, COL_SURFACE, 0);
    lv_obj_set_style_radius(btn_prev, 16, 0);
    lv_obj_align(btn_prev, LV_ALIGN_CENTER, -96, 86);
    lv_obj_add_event_cb(btn_prev, on_media_prev, LV_EVENT_CLICKED, NULL);
    lv_obj_t *lp = lv_label_create(btn_prev);
    lv_label_set_text(lp, LV_SYMBOL_PREV);
    lv_obj_center(lp);

    s_media_btn_mute = lv_btn_create(s_media_grp);
    lv_obj_set_size(s_media_btn_mute, 78, 50);
    lv_obj_set_style_bg_color(s_media_btn_mute, COL_SURFACE, 0);
    lv_obj_set_style_radius(s_media_btn_mute, 16, 0);
    lv_obj_align(s_media_btn_mute, LV_ALIGN_CENTER, 0, 86);
    lv_obj_add_event_cb(s_media_btn_mute, on_media_mute, LV_EVENT_CLICKED, NULL);
    lv_obj_t *lm = lv_label_create(s_media_btn_mute);
    lv_label_set_text(lm, LV_SYMBOL_MUTE);
    lv_obj_center(lm);

    lv_obj_t *btn_next = lv_btn_create(s_media_grp);
    lv_obj_set_size(btn_next, 64, 50);
    lv_obj_set_style_bg_color(btn_next, COL_SURFACE, 0);
    lv_obj_set_style_radius(btn_next, 16, 0);
    lv_obj_align(btn_next, LV_ALIGN_CENTER, 96, 86);
    lv_obj_add_event_cb(btn_next, on_media_next, LV_EVENT_CLICKED, NULL);
    lv_obj_t *ln = lv_label_create(btn_next);
    lv_label_set_text(ln, LV_SYMBOL_NEXT);
    lv_obj_center(ln);

    /* Volume label */
    s_media_vol_lbl = lv_label_create(s_media_grp);
    lv_label_set_text(s_media_vol_lbl, "VOL 50%");
    lv_obj_set_style_text_font(s_media_vol_lbl, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(s_media_vol_lbl, COL_ACCENT, 0);
    lv_obj_align(s_media_vol_lbl, LV_ALIGN_BOTTOM_MID, 0, -48);

    lv_obj_add_flag(s_media_grp, LV_OBJ_FLAG_HIDDEN);
}

/* ---------------- Public API ---------------- */
void halodial_ui_init(void)
{
    lv_obj_t *scr = lv_scr_act();
    lv_obj_set_style_bg_color(scr, COL_BG, 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    lv_obj_clear_flag(scr, LV_OBJ_FLAG_SCROLLABLE);

    build_home_group(scr);
    build_light_group(scr);
    build_media_group(scr);

    /* Top mode pills (tappable zone to switch screens) */
    lv_obj_t *pill_zone = lv_obj_create(scr);
    lv_obj_set_size(pill_zone, 140, 44);
    lv_obj_set_style_bg_opa(pill_zone, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(pill_zone, 0, 0);
    lv_obj_align(pill_zone, LV_ALIGN_TOP_MID, 0, 26);
    lv_obj_add_event_cb(pill_zone, on_pill_zone_click, LV_EVENT_CLICKED, NULL);

    const int xs[3] = { -22, 0, 22 };
    for (int i = 0; i < 3; i++) {
        s_pills[i] = lv_obj_create(scr);
        lv_obj_set_size(s_pills[i], i == 0 ? 20 : 8, 8);
        lv_obj_set_style_radius(s_pills[i], LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_border_width(s_pills[i], 0, 0);
        lv_obj_set_style_bg_color(s_pills[i], i == 0 ? COL_ACCENT : COL_RING_TRACK, 0);
        lv_obj_align(s_pills[i], LV_ALIGN_TOP_MID, xs[i], 44);
        lv_obj_clear_flag(s_pills[i], LV_OBJ_FLAG_CLICKABLE);
    }

    /* Tiny Wi-Fi status dot */
    s_dot_wifi = lv_obj_create(scr);
    lv_obj_set_size(s_dot_wifi, 8, 8);
    lv_obj_set_style_radius(s_dot_wifi, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_border_width(s_dot_wifi, 0, 0);
    lv_obj_set_style_bg_color(s_dot_wifi, COL_AMBER, 0);
    lv_obj_align(s_dot_wifi, LV_ALIGN_TOP_MID, 0, 62);
    lv_obj_clear_flag(s_dot_wifi, LV_OBJ_FLAG_CLICKABLE);

    update_pills();
}

void halodial_ui_set_screen(halodial_screen_t screen)
{
    s_screen = screen;
    if (s_screen == HALODIAL_SCREEN_HOME) {
        lv_obj_clear_flag(s_home_grp, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_light_grp, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_media_grp, LV_OBJ_FLAG_HIDDEN);
    } else if (s_screen == HALODIAL_SCREEN_LIGHT) {
        lv_obj_add_flag(s_home_grp, LV_OBJ_FLAG_HIDDEN);
        lv_obj_clear_flag(s_light_grp, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_media_grp, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(s_home_grp, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_light_grp, LV_OBJ_FLAG_HIDDEN);
        lv_obj_clear_flag(s_media_grp, LV_OBJ_FLAG_HIDDEN);
    }
    update_pills();
}

halodial_screen_t halodial_ui_get_screen(void)
{
    return s_screen;
}

void halodial_ui_next_screen(void)
{
    halodial_ui_set_screen((halodial_screen_t)(((int)s_screen + 1) % 3));
}

void halodial_ui_on_encoder(int32_t delta)
{
    if (delta == 0) return;

    if (s_screen == HALODIAL_SCREEN_HOME) {
        int next = (int)hal_backlight_get() + (int)(delta * 5);
        if (next < 5) next = 5;
        if (next > 100) next = 100;
        hal_backlight_set((uint8_t)next);
        halodial_ui_show_brightness_overlay((uint8_t)next);
    } else if (s_screen == HALODIAL_SCREEN_LIGHT) {
        halodial_wiz_bulb_t b;
        if (halodial_wiz_get_bulb(s_active_bulb, &b)) {
            int next = (int)b.dimming + (int)(delta * 5);
            if (next < 10) next = 10;
            if (next > 100) next = 100;
            halodial_wiz_set_dimming(s_active_bulb, (uint8_t)next);
            lv_arc_set_value(s_light_arc, next);
            char buf[16];
            snprintf(buf, sizeof(buf), "%d%%", next);
            lv_label_set_text(s_light_dim_lbl, buf);
            s_last_touch_ctrl_ms = esp_timer_get_time() / 1000;
        }
    } else {
        /* Media screen: rotary knob sends HID Vol+/- */
        s_media_muted = false;
        s_last_media_input_ms = esp_timer_get_time() / 1000;
        s_media_pending_sync = true;
        halodial_hid_volume_step(delta);
        s_media_vol_est += (int)(delta * 2); /* Windows moves ~2% per HID step */
        if (s_media_vol_est < 0) s_media_vol_est = 0;
        if (s_media_vol_est > 100) s_media_vol_est = 100;
        lv_arc_set_value(s_media_arc, s_media_vol_est);
        char buf[16];
        snprintf(buf, sizeof(buf), "VOL %d%%", s_media_vol_est);
        lv_label_set_text(s_media_vol_lbl, buf);
        lv_obj_set_style_border_width(s_media_btn_mute, 0, 0);
    }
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

    /* Update Home screen */
    if (net->portal_active) {
        lv_obj_clear_flag(s_setup_card, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_lbl_time, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_lbl_date, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_lbl_temp, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_lbl_cond, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_lbl_city, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_lbl_badge, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(s_setup_card, LV_OBJ_FLAG_HIDDEN);
        lv_obj_clear_flag(s_lbl_time, LV_OBJ_FLAG_HIDDEN);
        lv_obj_clear_flag(s_lbl_date, LV_OBJ_FLAG_HIDDEN);
        lv_obj_clear_flag(s_lbl_temp, LV_OBJ_FLAG_HIDDEN);
        lv_obj_clear_flag(s_lbl_cond, LV_OBJ_FLAG_HIDDEN);
        lv_obj_clear_flag(s_lbl_city, LV_OBJ_FLAG_HIDDEN);

        /* Update Home background photo slideshow only when decoded image changes */
        uint32_t pgen = halodial_photos_get_generation();
        if (pgen != s_last_photo_gen) {
            s_last_photo_gen = pgen;
            const lv_img_dsc_t *img = halodial_photos_get_current_img();
            if (img) {
                lv_img_set_src(s_bg_photo, img);
                lv_obj_clear_flag(s_bg_photo, LV_OBJ_FLAG_HIDDEN);
                lv_obj_clear_flag(s_bg_scrim, LV_OBJ_FLAG_HIDDEN);
                lv_obj_invalidate(s_bg_photo);
            } else {
                lv_obj_add_flag(s_bg_photo, LV_OBJ_FLAG_HIDDEN);
                lv_obj_add_flag(s_bg_scrim, LV_OBJ_FLAG_HIDDEN);
            }
        }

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

    /* Media USB & CDC updates now run on the 10 ms fast path inside halodial_ui_tick() */

    /* Update Light screen */
    int cnt = halodial_wiz_get_count();
    if (cnt <= 0) {
        lv_label_set_text(s_light_name, "No lights");
        lv_obj_clear_flag(s_light_empty_lbl, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_light_colorwheel, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_light_tw_slider, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_light_tw_lbl, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_light_btn_pwr, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_light_dim_lbl, LV_OBJ_FLAG_HIDDEN);
        return;
    }

    if (s_active_bulb >= cnt) s_active_bulb = 0;
    halodial_wiz_bulb_t b;
    if (!halodial_wiz_get_bulb(s_active_bulb, &b)) return;

    lv_obj_add_flag(s_light_empty_lbl, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(s_light_btn_pwr, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(s_light_dim_lbl, LV_OBJ_FLAG_HIDDEN);
    lv_label_set_text(s_light_name, b.name);

    lv_color_t accent = b.is_rgb
        ? lv_color_make(b.r, b.g, b.b)
        : lv_color_mix(COL_COOL, COL_WARM, (uint8_t)(((int)b.temp_k - 2700) * 255 / (6500 - 2700)));
    if (!b.state) {
        accent = COL_RING_TRACK;
    }

    lv_obj_set_style_arc_color(s_light_arc, accent, LV_PART_INDICATOR);
    lv_obj_set_style_border_color(s_light_btn_pwr, b.state ? accent : COL_TEXT_DIM, 0);
    lv_label_set_text(s_light_pwr_lbl, b.state ? "ON" : "OFF");
    lv_obj_set_style_text_color(s_light_pwr_lbl, b.state ? COL_TEXT_MAIN : COL_TEXT_DIM, 0);

    bool user_dragging = ((esp_timer_get_time() / 1000) - s_last_touch_ctrl_ms) < 500;

    if (!user_dragging) {
        lv_arc_set_value(s_light_arc, b.dimming);
    }
    char dbuf[16];
    snprintf(dbuf, sizeof(dbuf), "%u%%", (unsigned)b.dimming);
    lv_label_set_text(s_light_dim_lbl, dbuf);

    if (b.is_rgb) {
        lv_obj_clear_flag(s_light_colorwheel, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_light_tw_slider, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_light_tw_lbl, LV_OBJ_FLAG_HIDDEN);
        lv_obj_align(s_light_btn_pwr, LV_ALIGN_CENTER, 0, 12);
        if (!user_dragging) {
            lv_colorwheel_set_rgb(s_light_colorwheel, lv_color_make(b.r, b.g, b.b));
        }
    } else {
        lv_obj_add_flag(s_light_colorwheel, LV_OBJ_FLAG_HIDDEN);
        lv_obj_clear_flag(s_light_tw_slider, LV_OBJ_FLAG_HIDDEN);
        lv_obj_clear_flag(s_light_tw_lbl, LV_OBJ_FLAG_HIDDEN);
        lv_obj_align(s_light_btn_pwr, LV_ALIGN_CENTER, 0, -18);
        if (!user_dragging) {
            lv_slider_set_value(s_light_tw_slider, b.temp_k, LV_ANIM_OFF);
        }
        char kbuf[16];
        snprintf(kbuf, sizeof(kbuf), "%u K", (unsigned)b.temp_k);
        lv_label_set_text(s_light_tw_lbl, kbuf);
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

static void update_media_fast(void)
{
    if (!s_media_title || !s_media_status || !s_media_arc) return;

    bool usb_ok = halodial_hid_is_mounted();
    halodial_media_info_t mi;
    halodial_hid_get_media_info(&mi);

    bool has_new_pkt = (mi.seq != s_last_media_seq);
    bool usb_changed = (!s_media_ui_inited || usb_ok != s_shown_media_usb);

    /* Only rewrite title/status labels when text actually changes (preserves marquee scroll!) */
    if (has_new_pkt || usb_changed) {
        const char *want_title = (usb_ok && mi.valid && mi.title[0] != '\0')
            ? mi.title : "Media & Volume";
        const char *want_status = (usb_ok && mi.valid && mi.title[0] != '\0')
            ? (mi.artist[0] ? mi.artist : (mi.playing ? "Playing" : "Paused"))
            : (usb_ok ? "USB HID Ready" : "No USB Host");
        lv_color_t want_col = (usb_ok && mi.valid && mi.title[0] != '\0')
            ? COL_TEXT_DIM : (usb_ok ? COL_GREEN : COL_AMBER);

        if (!s_media_ui_inited || strcmp(s_shown_media_title, want_title) != 0) {
            strncpy(s_shown_media_title, want_title, sizeof(s_shown_media_title) - 1);
            s_shown_media_title[sizeof(s_shown_media_title) - 1] = '\0';
            lv_label_set_text(s_media_title, s_shown_media_title);
        }
        if (!s_media_ui_inited || usb_changed || strcmp(s_shown_media_status, want_status) != 0) {
            strncpy(s_shown_media_status, want_status, sizeof(s_shown_media_status) - 1);
            s_shown_media_status[sizeof(s_shown_media_status) - 1] = '\0';
            lv_label_set_text(s_media_status, s_shown_media_status);
            lv_obj_set_style_text_color(s_media_status, want_col, 0);
        }
        s_shown_media_usb = usb_ok;
    }

    /* Event-driven volume sync with 350 ms dial turn-settle guard (zero rubber-banding) */
    int64_t now = esp_timer_get_time() / 1000;
    bool user_turning = ((now - s_last_media_input_ms) < 350);

    if (mi.has_vol) {
        if (user_turning) {
            if (has_new_pkt) {
                s_media_pending_sync = true;
                s_last_media_seq = mi.seq;
            }
        } else if (has_new_pkt || s_media_pending_sync || !s_media_ui_inited) {
            s_media_vol_est = mi.vol;
            s_media_muted = mi.muted;
            lv_arc_set_value(s_media_arc, s_media_vol_est);
            char vbuf[16];
            snprintf(vbuf, sizeof(vbuf), s_media_muted ? "MUTED" : "VOL %d%%", s_media_vol_est);
            lv_label_set_text(s_media_vol_lbl, vbuf);
            lv_obj_set_style_border_width(s_media_btn_mute, s_media_muted ? 2 : 0, 0);
            lv_obj_set_style_border_color(s_media_btn_mute, COL_AMBER, 0);
            s_last_media_seq = mi.seq;
            s_media_pending_sync = false;
        }
    } else if (has_new_pkt) {
        s_last_media_seq = mi.seq;
    }

    s_media_ui_inited = true;
}

void halodial_ui_tick(void)
{
    if (s_overlay_hide_ms > 0 && (esp_timer_get_time() / 1000) >= s_overlay_hide_ms) {
        lv_obj_add_flag(s_overlay_arc, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_overlay_lbl, LV_OBJ_FLAG_HIDDEN);
        s_overlay_hide_ms = 0;
    }
    update_media_fast();
}
