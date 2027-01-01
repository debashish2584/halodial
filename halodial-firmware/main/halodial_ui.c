/*
 * halodial_ui.c — HaloDial v2.0 "Clean Luminous Dial" 5-Screen LVGL UI.
 *
 * Screens:
 *   0. Home     — 92 px tabular clock, pre-vignetted photo background, clean cyan halo
 *                 (no watch ticks / seconds line), weather complication pill with WMO icons,
 *                 live Home Now Playing pill (default ON, tap -> Media), Dial = Master Volume.
 *   1. Light    — Ambient Aura (2 non-clickable concentric glow rings <=148 px), live % + ON
 *                 inside power orb, notched 270° dimming arc, 1-tap WiZ presets (Focus/Cozy/Sunset/Night).
 *   2. Media    — Turntable Pulse (dynamic Play/Pause icon, fixed-size breathing cyan ring,
 *                 3-bar 7 Hz mini EQ, notched 270° volume arc, Dial = Master Volume).
 *   3. Focus    — Pomodoro / Focus Timer (1-60 min, monotonic esp_timer, emerald sweep arc,
 *                 wake-on-complete + 3× gentle LEDC backlight pulse).
 *   4. Settings — Quick Actions + Dial = Screen Brightness (5-100% gamma LEDC + outer 270° arc),
 *                 Sleep Now (400 ms wake guard), Always On, Home Media toggle, Web QR popup,
 *                 and 2-tap-confirmed Wi-Fi Setup.
 */
#include "halodial_ui.h"
#include "halodial_wiz.h"
#include "halodial_hid.h"
#include "halodial_photos.h"
#include "hal_board.h"
#include "assets/halodial_assets.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <sys/time.h>
#include <time.h>

#include "esp_timer.h"
#include "lvgl.h"

#define VOL_HUD_TIMEOUT_MS      1200
#define WIFI_CONFIRM_TIMEOUT_MS 3500

/* Palette */
#define COL_BG          lv_color_hex(0x0B0F17)
#define COL_BG_DEEP     lv_color_hex(0x070A10)
#define COL_RING_TRACK  lv_color_hex(0x1B2434)
#define COL_ACCENT      lv_color_hex(0x38BDF8)
#define COL_TEAL        lv_color_hex(0x14B8A6)
#define COL_TEXT_MAIN   lv_color_hex(0xF4F8FF)
#define COL_TEXT_DIM    lv_color_hex(0x94A3B8)
#define COL_AMBER       lv_color_hex(0xF59E0B)
#define COL_CORAL       lv_color_hex(0xF97316)
#define COL_INDIGO      lv_color_hex(0x818CF8)
#define COL_GREEN       lv_color_hex(0x22C55E)
#define COL_SURFACE     lv_color_hex(0x151D2B)
#define COL_BORDER      lv_color_hex(0x334155)
#define COL_WARM        lv_color_hex(0xFFB357)
#define COL_COOL        lv_color_hex(0xDCEEFF)
#define COL_NEON_ORG    lv_color_hex(0xFF8A2B)
#define COL_NEON_BLOOM  lv_color_hex(0xF97316)
#define COL_NEON_HOT    lv_color_hex(0xFFE0B2)
#define COL_NEON_EMBER  lv_color_hex(0x9A3412)

static halodial_screen_t s_screen = HALODIAL_SCREEN_HOME;
static halodial_screen_t s_prev_screen = HALODIAL_SCREEN_HOME;
static int s_active_bulb = 0;

/* Shared top 5 mode pills + Wi-Fi dot */
static lv_obj_t *s_pills[HALODIAL_SCREEN_COUNT];
static lv_obj_t *s_dot_wifi = NULL;

/* Screen containers */
static lv_obj_t *s_home_grp = NULL;
static lv_obj_t *s_light_grp = NULL;
static lv_obj_t *s_media_grp = NULL;
static lv_obj_t *s_focus_grp = NULL;
static lv_obj_t *s_settings_grp = NULL;

/* Home widgets */
static lv_obj_t *s_bg_photo = NULL;
static lv_obj_t *s_home_ring = NULL;
static lv_obj_t *s_analog_rail = NULL;
static lv_obj_t *s_analog_face = NULL;
static lv_obj_t *s_lbl_time = NULL;
static lv_obj_t *s_lbl_date = NULL;
static lv_obj_t *s_wx_pill = NULL;
static lv_obj_t *s_wx_icon = NULL;
static lv_obj_t *s_wx_lbl = NULL;
static lv_obj_t *s_home_np_pill = NULL;
static lv_obj_t *s_home_np_title = NULL;
static lv_obj_t *s_home_np_title_img = NULL;
static lv_obj_t *s_home_np_artist = NULL;
static lv_obj_t *s_home_np_artist_img = NULL;
static lv_obj_t *s_home_eq_bars[3] = { NULL };
static lv_obj_t *s_setup_card = NULL;
static lv_obj_t *s_setup_qr_box = NULL;
static lv_obj_t *s_setup_qr = NULL;
static uint32_t s_last_photo_gen = 0xFFFFFFFFu;
static bool s_portal_was_active = false;
static bool s_home_time_synced = false;
static int8_t s_applied_home_analog = -1; /* -1 unapplied, 0 photo, 1 analog */

/* Analog Clock state (sub-millisecond continuous polar neon light-trail shader -> 60 FPS!) */
#define ANALOG_ORBIT_R      221.0f
#define ANALOG_TRAIL_DEG    78.0f
#define ANALOG_TRAIL_RAD    (78.0f * 0.0174532925f)
#define ANALOG_BAND_HALF    17.0f
#define EXP_LUT_SIZE        128
#define EXP_LUT_MAX_X       6.0f

static uint8_t s_exp_lut[EXP_LUT_SIZE];
static int16_t s_analog_mark_xy[12][4];
static bool s_analog_marks_inited = false;
static float s_analog_sec_f = 0.0f;
static float s_analog_min_f = 0.0f;
static float s_analog_hour_f = 0.0f;
static float s_analog_prev_sec_f = -1.0f;
static int s_analog_last_hand_bucket = -1;
static int64_t s_last_analog_ms = 0;

/* Light widgets */
static lv_obj_t *s_light_arc = NULL;
static lv_obj_t *s_light_name = NULL;
static lv_obj_t *s_light_aura_outer = NULL;
static lv_obj_t *s_light_aura_inner = NULL;
static lv_obj_t *s_light_btn_pwr = NULL;
static lv_obj_t *s_light_pct_lbl = NULL;
static lv_obj_t *s_light_state_lbl = NULL;
static lv_obj_t *s_light_colorwheel = NULL;
static lv_obj_t *s_light_tw_slider = NULL;
static lv_obj_t *s_light_tw_lbl = NULL;
static lv_obj_t *s_light_empty_lbl = NULL;
static lv_obj_t *s_light_btn_prev = NULL;
static lv_obj_t *s_light_btn_next = NULL;
static lv_obj_t *s_light_presets[4] = { NULL };
static int s_light_active_preset = -1;
static int64_t s_last_touch_ctrl_ms = 0;
static uint32_t s_last_wiz_seq = 0xFFFFFFFFu;
static int64_t s_last_wiz_poll_ms = 0;
static void refresh_light_ui(void);

/* Media widgets */
static lv_obj_t *s_media_arc = NULL;
static lv_obj_t *s_media_title = NULL;
static lv_obj_t *s_media_title_img = NULL;
static lv_obj_t *s_media_status = NULL;
static lv_obj_t *s_media_artist_img = NULL;
static lv_obj_t *s_media_vol_lbl = NULL;
static lv_obj_t *s_media_btn_mute = NULL;
static lv_obj_t *s_media_play_ring = NULL;
static lv_obj_t *s_media_play_lbl = NULL;
static lv_obj_t *s_media_eq_bars[3] = { NULL };
static int s_media_vol_est = 50;
static bool s_media_muted = false;
static bool s_media_playing_opt = false;
static int64_t s_last_media_input_ms = 0;
static uint32_t s_last_media_seq = 0;
static uint32_t s_last_media_img_seq = 0xFFFFFFFFu;
static bool s_media_pending_sync = false;
static bool s_media_ui_inited = false;
static bool s_shown_media_usb = false;
static bool s_shown_media_valid = false;
static bool s_shown_media_playing = false;
static bool s_last_home_np_cfg = true;
static int64_t s_last_eq_step_ms = 0;
static uint8_t s_eq_phase = 0;
static int64_t s_last_pulse_ms = 0;

/* Transient full-focus Volume HUD (shared across Home & Media) */
static lv_obj_t *s_vol_hud_grp = NULL;
static lv_obj_t *s_vol_hud_arc = NULL;
static lv_obj_t *s_vol_hud_val = NULL;
static lv_obj_t *s_vol_hud_sub = NULL;
static int64_t s_vol_hud_hide_ms = 0;

/* Focus / Pomodoro Timer widgets */
static lv_obj_t *s_focus_arc = NULL;
static lv_obj_t *s_focus_tag = NULL;
static lv_obj_t *s_focus_time_lbl = NULL;
static lv_obj_t *s_focus_hint_lbl = NULL;
static lv_obj_t *s_focus_btn_start = NULL;
static lv_obj_t *s_focus_start_lbl = NULL;
static int s_focus_set_min = 25;
static int s_focus_rem_sec = 25 * 60;
static bool s_focus_running = false;
static bool s_focus_done = false;
static int64_t s_focus_end_us = 0;
static int s_focus_last_shown_sec = -1;

/* Settings & Quick Actions widgets (5th screen, Dial = Screen Brightness) */
static lv_obj_t *s_set_bl_arc = NULL;
static lv_obj_t *s_set_bl_val_lbl = NULL;
static lv_obj_t *s_set_tile_ao = NULL;
static lv_obj_t *s_set_sub_ao = NULL;
static lv_obj_t *s_set_tile_np = NULL;
static lv_obj_t *s_set_sub_np = NULL;
static lv_obj_t *s_set_sub_qr = NULL;
static lv_obj_t *s_set_btn_mode = NULL;
static lv_obj_t *s_set_lbl_mode = NULL;
static lv_obj_t *s_set_btn_wifi = NULL;
static lv_obj_t *s_set_lbl_wifi = NULL;
static int64_t s_wifi_confirm_until_ms = 0;

/* Lazy Web QR Popup (created on open, deleted on close -> 0 idle DIRAM) */
static lv_obj_t *s_qr_popup = NULL;
static lv_obj_t *s_qr_box = NULL;
static lv_obj_t *s_qr_widget = NULL;
static lv_obj_t *s_qr_url_lbl = NULL;

/* Precomputed clip-culled radial notch lines for 270° arcs (135°..405°, 19 notches) */
#define ARC_NOTCH_COUNT 19
static int16_t s_notch_xy[ARC_NOTCH_COUNT][4];
static bool s_notch_inited = false;

static inline int64_t now_ms(void)
{
    return esp_timer_get_time() / 1000;
}

/* Mandatory Architect Fix: avoid unconditional LVGL invalidation & DIRAM reallocs */
static void label_set_if_changed(lv_obj_t *lbl, const char *txt)
{
    if (!lbl || !txt) return;
    if (strcmp(lv_label_get_text(lbl), txt) != 0) {
        lv_label_set_text(lbl, txt);
    }
}

/* Precompute radial notch coordinates for 456×456 outer arcs (center 240,240, r=212..230) */
static void init_arc_notches(void)
{
    if (s_notch_inited) return;
    for (int i = 0; i < ARC_NOTCH_COUNT; i++) {
        float deg = 135.0f + ((float)i / (float)(ARC_NOTCH_COUNT - 1)) * 270.0f;
        float rad = deg * 0.0174532925f;
        float cs = cosf(rad), sn = sinf(rad);
        s_notch_xy[i][0] = (int16_t)lroundf(240.0f + 212.0f * cs);
        s_notch_xy[i][1] = (int16_t)lroundf(240.0f + 212.0f * sn);
        s_notch_xy[i][2] = (int16_t)lroundf(240.0f + 230.0f * cs);
        s_notch_xy[i][3] = (int16_t)lroundf(240.0f + 230.0f * sn);
    }
    s_notch_inited = true;
}

static inline float fast_exp_neg(float x)
{
    if (!(x > 0.0f)) return 1.0f;
    if (!(x < EXP_LUT_MAX_X)) return 0.0f;
    int idx = (int)(x * ((float)(EXP_LUT_SIZE - 1) / EXP_LUT_MAX_X));
    if (idx < 0) idx = 0;
    if (idx >= EXP_LUT_SIZE) idx = EXP_LUT_SIZE - 1;
    return (float)s_exp_lut[idx] * (1.0f / 255.0f);
}

static void init_analog_markers(void)
{
    if (s_analog_marks_inited) return;
    for (int i = 0; i < 12; i++) {
        float deg = -90.0f + (float)i * 30.0f;
        float rad = deg * 0.0174532925f;
        float cs = cosf(rad), sn = sinf(rad);
        /* Placed cleanly at r=194..204 so 12-o'clock stays clear of both the neon bloom (r=204..238) and top pills (y=44) */
        float r_in = ((i % 3) == 0) ? 195.0f : 199.0f;
        float r_out = 204.0f;
        s_analog_mark_xy[i][0] = (int16_t)lroundf(240.0f + r_in * cs);
        s_analog_mark_xy[i][1] = (int16_t)lroundf(240.0f + r_in * sn);
        s_analog_mark_xy[i][2] = (int16_t)lroundf(240.0f + r_out * cs);
        s_analog_mark_xy[i][3] = (int16_t)lroundf(240.0f + r_out * sn);
    }
    /* 128-byte exp(-x) LUT for x in [0, 6.0] -> zero libm expf() calls per pixel */
    for (int i = 0; i < EXP_LUT_SIZE; i++) {
        float x = ((float)i / (float)(EXP_LUT_SIZE - 1)) * EXP_LUT_MAX_X;
        float e = expf(-x);
        /* Smooth zero floor at the very end so outer neon bloom never shows a hard boundary */
        float w = 1.0f - ((float)i / (float)(EXP_LUT_SIZE - 1));
        int v = (int)lroundf(e * (w > 0.15f ? 1.0f : (w / 0.15f)) * 255.0f);
        s_exp_lut[i] = (uint8_t)(v < 0 ? 0 : (v > 255 ? 255 : v));
    }
    s_analog_marks_inited = true;
}

static bool area_intersects(const lv_area_t *a, lv_coord_t x1, lv_coord_t y1, lv_coord_t x2, lv_coord_t y2)
{
    return !(x2 < a->x1 || x1 > a->x2 || y2 < a->y1 || y1 > a->y2);
}

static void draw_filled_circle(lv_draw_ctx_t *draw_ctx, int16_t cx, int16_t cy, int16_t r,
                               lv_color_t col, lv_opa_t opa, lv_color_t border_col, int16_t border_w)
{
    lv_area_t a = { (lv_coord_t)(cx - r), (lv_coord_t)(cy - r), (lv_coord_t)(cx + r), (lv_coord_t)(cy + r) };
    if (!area_intersects(draw_ctx->clip_area, a.x1 - 2, a.y1 - 2, a.x2 + 2, a.y2 + 2)) return;
    lv_draw_rect_dsc_t rd;
    lv_draw_rect_dsc_init(&rd);
    rd.radius = LV_RADIUS_CIRCLE;
    rd.bg_color = col;
    rd.bg_opa = opa;
    rd.border_color = border_col;
    rd.border_width = border_w;
    rd.border_opa = (border_w > 0) ? LV_OPA_COVER : LV_OPA_TRANSP;
    lv_draw_rect(draw_ctx, &rd, &a);
}

static void analog_arc_bbox(float head_deg, float start_off_deg, float end_off_deg, int16_t pad, lv_area_t *out)
{
    float minx = 480.0f, maxx = 0.0f, miny = 480.0f, maxy = 0.0f;
    const int steps = 12;
    for (int i = 0; i <= steps; i++) {
        float off = start_off_deg + (end_off_deg - start_off_deg) * ((float)i / (float)steps);
        float rad = (head_deg - off) * 0.0174532925f;
        float x = 240.0f + ANALOG_ORBIT_R * cosf(rad);
        float y = 240.0f + ANALOG_ORBIT_R * sinf(rad);
        if (x < minx) minx = x;
        if (x > maxx) maxx = x;
        if (y < miny) miny = y;
        if (y > maxy) maxy = y;
    }
    int16_t x1 = (int16_t)floorf(minx) - pad;
    int16_t y1 = (int16_t)floorf(miny) - pad;
    int16_t x2 = (int16_t)ceilf(maxx) + pad;
    int16_t y2 = (int16_t)ceilf(maxy) + pad;
    if (x1 < 0) x1 = 0;
    if (y1 < 0) y1 = 0;
    if (x2 > 479) x2 = 479;
    if (y2 > 479) y2 = 479;
    out->x1 = x1;
    out->y1 = y1;
    out->x2 = x2;
    out->y2 = y2;
}

static void invalidate_analog_comet(float sec_f)
{
    float head_deg = -90.0f + (sec_f / 60.0f) * 360.0f;
    lv_area_t b1, b2;
    /* Split into 2 tight sub-boxes so curved corners flush ~40% fewer pixels */
    analog_arc_bbox(head_deg, 0.0f, ANALOG_TRAIL_DEG * 0.5f, 18, &b1);
    analog_arc_bbox(head_deg, ANALOG_TRAIL_DEG * 0.5f, ANALOG_TRAIL_DEG, 14, &b2);
    lv_obj_invalidate_area(s_analog_face, &b1);
    lv_obj_invalidate_area(s_analog_face, &b2);
}

static void draw_polar_neon_comet(lv_draw_ctx_t *draw_ctx, float sec_f)
{
    if (!draw_ctx || !draw_ctx->buf || !draw_ctx->buf_area || !draw_ctx->clip_area) return;

    float head_deg = -90.0f + (sec_f / 60.0f) * 360.0f;
    lv_area_t bbox;
    analog_arc_bbox(head_deg, 0.0f, ANALOG_TRAIL_DEG, (int16_t)ANALOG_BAND_HALF + 1, &bbox);

    lv_area_t area;
    if (!_lv_area_intersect(&area, draw_ctx->clip_area, &bbox)) return;
    if (!_lv_area_intersect(&area, &area, draw_ctx->buf_area)) return;

    const float head_rad = head_deg * 0.0174532925f;
    const float hx = cosf(head_rad), hy = sinf(head_rad);
    const float head_x = 240.0f + ANALOG_ORBIT_R * hx;
    const float head_y = 240.0f + ANALOG_ORBIT_R * hy;

    const float r_min2 = (ANALOG_ORBIT_R - ANALOG_BAND_HALF) * (ANALOG_ORBIT_R - ANALOG_BAND_HALF);
    const float r_max2 = (ANALOG_ORBIT_R + ANALOG_BAND_HALF) * (ANALOG_ORBIT_R + ANALOG_BAND_HALF);
    const float r2_center = ANALOG_ORBIT_R * ANALOG_ORBIT_R;
    const float inv_2r = 1.0f / (2.0f * ANALOG_ORBIT_R);
    const float inv_trail = 1.0f / ANALOG_TRAIL_RAD;
    const float orb_r2_max = ANALOG_BAND_HALF * ANALOG_BAND_HALF;

    lv_color_t *buf = (lv_color_t *)draw_ctx->buf;
    const lv_coord_t buf_w = lv_area_get_width(draw_ctx->buf_area);
    const lv_coord_t buf_x1 = draw_ctx->buf_area->x1;
    const lv_coord_t buf_y1 = draw_ctx->buf_area->y1;

    for (lv_coord_t py = area.y1; py <= area.y2; py++) {
        const float dy = (float)py - 240.0f;
        const float dy2 = dy * dy;
        const float oy = (float)py - head_y;
        const float oy2 = oy * oy;
        lv_color_t *row = buf + (py - buf_y1) * buf_w + (area.x1 - buf_x1);

        for (lv_coord_t px = area.x1; px <= area.x2; px++, row++) {
            const float dx = (float)px - 240.0f;
            const float r2 = dx * dx + dy2;
            if (r2 < r_min2 || r2 > r_max2) continue;

            float core = 0.0f;
            float glow = 0.0f;

            /* 1. Continuous polar neon light beam (zero beads / zero seams) */
            const float dot_par = dx * hx + dy * hy;
            const float dot_ccw = dx * hy - dy * hx;
            if (dot_ccw >= 0.0f && dot_par > 0.0f) {
                float alpha;
                if (dot_ccw <= dot_par) {
                    float z = dot_ccw / dot_par;
                    float z2 = z * z;
                    alpha = z * (0.999866f - z2 * (0.3302995f - 0.180141f * z2));
                } else {
                    float z = dot_par / dot_ccw;
                    float z2 = z * z;
                    alpha = 1.5707963f - z * (0.999866f - z2 * (0.3302995f - 0.180141f * z2));
                }
                if (alpha < ANALOG_TRAIL_RAD) {
                    const float u = 1.0f - alpha * inv_trail;
                    const float dr = fabsf((r2 - r2_center) * inv_2r);
                    const float dr2 = dr * dr;
                    const float cw = 0.9f + 2.3f * u;    /* 0.9 -> 3.2 px silky laser core */
                    const float gw = 3.0f + 7.0f * u;    /* 3.0 -> 10.0 px soft neon halo */
                    const float u_f = u * u * (0.35f + 0.65f * u);
                    core = fast_exp_neg(dr2 / (cw * cw)) * (u_f * 0.88f);
                    glow = fast_exp_neg(dr2 / (gw * gw)) * (u_f * 0.78f);
                }
            }

            /* 2. Seamless leading neon-orange orb (C1 matched halo sigma = 10 px -> 0 shelf!) */
            const float ox = (float)px - head_x;
            const float od2 = ox * ox + oy2;
            if (od2 < orb_r2_max) {
                float c_orb = fast_exp_neg(od2 * (1.0f / 20.0f)) * 1.15f;
                float g_orb = fast_exp_neg(od2 * (1.0f / 100.0f)) * 0.85f;
                if (c_orb > 1.0f) c_orb = 1.0f;
                if (c_orb > core) core = c_orb;
                if (g_orb > glow) glow = g_orb;
            }

            /* 3. Additive incandescent neon-orange RGB565 blend */
            if (core > 0.008f || glow > 0.008f) {
                int r = (int)row->ch.red   + (int)(glow * 31.0f + core * 31.0f);
                int g = (int)row->ch.green + (int)(glow * 23.0f + core * 54.0f);
                int b = (int)row->ch.blue  + (int)(glow *  1.5f + core * 20.5f);
                if (r > 31) r = 31;
                if (g > 63) g = 63;
                if (b > 31) b = 31;
                row->ch.red   = (uint16_t)r;
                row->ch.green = (uint16_t)g;
                row->ch.blue  = (uint16_t)b;
            }
        }
    }
}

static void on_analog_draw(lv_event_t *e)
{
    lv_draw_ctx_t *draw_ctx = lv_event_get_draw_ctx(e);
    if (!draw_ctx || !draw_ctx->clip_area) return;
    const lv_area_t *clip = draw_ctx->clip_area;

    /* 1. 12 minimalist hour indices (clip-culled) */
    lv_draw_line_dsc_t mdsc;
    lv_draw_line_dsc_init(&mdsc);
    mdsc.round_start = 1;
    mdsc.round_end = 1;

    for (int i = 0; i < 12; i++) {
        int16_t x1 = s_analog_mark_xy[i][0], y1 = s_analog_mark_xy[i][1];
        int16_t x2 = s_analog_mark_xy[i][2], y2 = s_analog_mark_xy[i][3];
        int16_t bx1 = (x1 < x2) ? x1 : x2;
        int16_t bx2 = (x1 > x2) ? x1 : x2;
        int16_t by1 = (y1 < y2) ? y1 : y2;
        int16_t by2 = (y1 > y2) ? y1 : y2;
        if (!area_intersects(clip, bx1 - 4, by1 - 4, bx2 + 4, by2 + 4)) continue;

        if (i == 0) {
            mdsc.color = lv_color_hex(0xE0F2FE);
            mdsc.width = 4;
            mdsc.opa = LV_OPA_COVER;
        } else if ((i % 3) == 0) {
            mdsc.color = lv_color_hex(0x7DD3FC);
            mdsc.width = 3;
            mdsc.opa = LV_OPA_80;
        } else {
            mdsc.color = lv_color_hex(0x475569);
            mdsc.width = 2;
            mdsc.opa = LV_OPA_70;
        }
        lv_point_t p1 = { x1, y1 }, p2 = { x2, y2 };
        lv_draw_line(draw_ctx, &mdsc, &p1, &p2);
    }

    /* 2. Hour & Minute hands (only when clip touches central 360x360 dial area) */
    if (area_intersects(clip, 64, 64, 416, 416)) {
        lv_draw_line_dsc_t hdsc;
        lv_draw_line_dsc_init(&hdsc);
        hdsc.round_start = 1;
        hdsc.round_end = 1;

        /* Hour hand */
        float h_rad = (-90.0f + (s_analog_hour_f / 12.0f) * 360.0f) * 0.0174532925f;
        float h_cs = cosf(h_rad), h_sn = sinf(h_rad);
        lv_point_t h_p0 = { (lv_coord_t)lroundf(240.0f - 18.0f * h_cs), (lv_coord_t)lroundf(240.0f - 18.0f * h_sn) };
        lv_point_t h_p1 = { (lv_coord_t)lroundf(240.0f + 106.0f * h_cs), (lv_coord_t)lroundf(240.0f + 106.0f * h_sn) };
        lv_point_t h_in0 = { 240, 240 };
        lv_point_t h_in1 = { (lv_coord_t)lroundf(240.0f + 92.0f * h_cs), (lv_coord_t)lroundf(240.0f + 92.0f * h_sn) };

        hdsc.color = lv_color_hex(0x05080E);
        hdsc.width = 11;
        hdsc.opa = LV_OPA_50;
        lv_draw_line(draw_ctx, &hdsc, &h_p0, &h_p1);

        hdsc.color = COL_TEXT_MAIN;
        hdsc.width = 8;
        hdsc.opa = LV_OPA_COVER;
        lv_draw_line(draw_ctx, &hdsc, &h_p0, &h_p1);

        hdsc.color = lv_color_hex(0x7DD3FC);
        hdsc.width = 2;
        hdsc.opa = LV_OPA_80;
        lv_draw_line(draw_ctx, &hdsc, &h_in0, &h_in1);

        /* Minute hand */
        float m_rad = (-90.0f + (s_analog_min_f / 60.0f) * 360.0f) * 0.0174532925f;
        float m_cs = cosf(m_rad), m_sn = sinf(m_rad);
        lv_point_t m_p0 = { (lv_coord_t)lroundf(240.0f - 24.0f * m_cs), (lv_coord_t)lroundf(240.0f - 24.0f * m_sn) };
        lv_point_t m_p1 = { (lv_coord_t)lroundf(240.0f + 158.0f * m_cs), (lv_coord_t)lroundf(240.0f + 158.0f * m_sn) };
        lv_point_t m_in0 = { 240, 240 };
        lv_point_t m_in1 = { (lv_coord_t)lroundf(240.0f + 144.0f * m_cs), (lv_coord_t)lroundf(240.0f + 144.0f * m_sn) };

        hdsc.color = lv_color_hex(0x05080E);
        hdsc.width = 8;
        hdsc.opa = LV_OPA_50;
        lv_draw_line(draw_ctx, &hdsc, &m_p0, &m_p1);

        hdsc.color = lv_color_hex(0xE0F2FE);
        hdsc.width = 5;
        hdsc.opa = LV_OPA_COVER;
        lv_draw_line(draw_ctx, &hdsc, &m_p0, &m_p1);

        hdsc.color = COL_ACCENT;
        hdsc.width = 2;
        hdsc.opa = LV_OPA_90;
        lv_draw_line(draw_ctx, &hdsc, &m_in0, &m_in1);

        /* Center metallic hub + neon-orange jewel core */
        draw_filled_circle(draw_ctx, 240, 240, 9, lv_color_hex(0x0B111E), LV_OPA_COVER, COL_ACCENT, 2);
        draw_filled_circle(draw_ctx, 240, 240, 3, COL_NEON_ORG, LV_OPA_COVER, COL_NEON_ORG, 0);
    }

    /* 3. Continuous 78 deg polar neon light-trail shader (zero beads / zero caterpillar / <1 ms!) */
    draw_polar_neon_comet(draw_ctx, s_analog_sec_f);
}

static void apply_home_mode(bool analog, bool portal_active)
{
    if (!s_home_grp) return;
    if (portal_active) {
        if (s_bg_photo) lv_obj_add_flag(s_bg_photo, LV_OBJ_FLAG_HIDDEN);
        if (s_home_ring) lv_obj_add_flag(s_home_ring, LV_OBJ_FLAG_HIDDEN);
        if (s_analog_rail) lv_obj_add_flag(s_analog_rail, LV_OBJ_FLAG_HIDDEN);
        if (s_analog_face) lv_obj_add_flag(s_analog_face, LV_OBJ_FLAG_HIDDEN);
        return;
    }

    if (analog) {
        /* Analog Clock mode: hide digital clock & photo slideshow; show neon analog face */
        if (s_home_time_synced) {
            struct timeval tv;
            gettimeofday(&tv, NULL);
            struct tm ti;
            localtime_r(&tv.tv_sec, &ti);
            s_analog_sec_f = (float)ti.tm_sec + (float)tv.tv_usec / 1000000.0f;
            s_analog_min_f = (float)ti.tm_min + s_analog_sec_f / 60.0f;
            s_analog_hour_f = (float)(ti.tm_hour % 12) + s_analog_min_f / 60.0f;
        }
        lv_obj_add_flag(s_lbl_time, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_bg_photo, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_home_ring, LV_OBJ_FLAG_HIDDEN);
        lv_obj_clear_flag(s_analog_rail, LV_OBJ_FLAG_HIDDEN);
        lv_obj_clear_flag(s_analog_face, LV_OBJ_FLAG_HIDDEN);
        lv_obj_align(s_lbl_date, LV_ALIGN_CENTER, 0, -78);
        lv_obj_invalidate(s_analog_face);
        s_analog_prev_sec_f = -1.0f;
        s_analog_last_hand_bucket = -1;
    } else {
        /* Photo Slideshow + Digital Clock mode */
        lv_obj_add_flag(s_analog_rail, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_analog_face, LV_OBJ_FLAG_HIDDEN);
        lv_obj_clear_flag(s_home_ring, LV_OBJ_FLAG_HIDDEN);
        lv_obj_clear_flag(s_lbl_time, LV_OBJ_FLAG_HIDDEN);
        lv_obj_align(s_lbl_date, LV_ALIGN_CENTER, 0, 22);
        if (halodial_photos_get_current_img() != NULL) {
            lv_obj_clear_flag(s_bg_photo, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(s_bg_photo, LV_OBJ_FLAG_HIDDEN);
        }
    }
    s_applied_home_analog = analog ? 1 : 0;
}

static void on_arc_draw_notches(lv_event_t *e)
{
    lv_draw_ctx_t *draw_ctx = lv_event_get_draw_ctx(e);
    if (!draw_ctx || !draw_ctx->clip_area) return;

    lv_draw_line_dsc_t ldsc;
    lv_draw_line_dsc_init(&ldsc);
    ldsc.color = COL_BG;
    ldsc.width = 3;
    ldsc.opa = LV_OPA_COVER;

    const lv_area_t *clip = draw_ctx->clip_area;
    for (int i = 1; i < ARC_NOTCH_COUNT - 1; i++) {
        int16_t x1 = s_notch_xy[i][0], y1 = s_notch_xy[i][1];
        int16_t x2 = s_notch_xy[i][2], y2 = s_notch_xy[i][3];
        int16_t minx = (x1 < x2) ? x1 : x2;
        int16_t maxx = (x1 > x2) ? x1 : x2;
        int16_t miny = (y1 < y2) ? y1 : y2;
        int16_t maxy = (y1 > y2) ? y1 : y2;
        /* Clip-cull: skip notches outside dirty rect */
        if (maxx + 2 < clip->x1 || minx - 2 > clip->x2 ||
            maxy + 2 < clip->y1 || miny - 2 > clip->y2) {
            continue;
        }
        lv_point_t p1 = { x1, y1 };
        lv_point_t p2 = { x2, y2 };
        lv_draw_line(draw_ctx, &ldsc, &p1, &p2);
    }
}

/* ---------------- Top pills & screen accent ---------------- */
static lv_color_t screen_accent_color(halodial_screen_t sc)
{
    switch (sc) {
        case HALODIAL_SCREEN_LIGHT:    return COL_WARM;
        case HALODIAL_SCREEN_FOCUS:    return COL_TEAL;
        case HALODIAL_SCREEN_SETTINGS: return COL_TEXT_MAIN;
        default:                       return COL_ACCENT;
    }
}

static void update_pills(void)
{
    lv_color_t act = screen_accent_color(s_screen);
    const int xs[HALODIAL_SCREEN_COUNT] = { -36, -18, 0, 18, 36 };
    for (int i = 0; i < HALODIAL_SCREEN_COUNT; i++) {
        bool active = (i == (int)s_screen);
        lv_obj_set_width(s_pills[i], active ? 20 : 7);
        lv_obj_set_style_bg_color(s_pills[i], active ? act : COL_RING_TRACK, 0);
        lv_obj_align(s_pills[i], LV_ALIGN_TOP_MID, xs[i], 44);
    }
}

/* ---------------- Transient Full-Focus Volume HUD ---------------- */
static void update_vol_hud_visual(void)
{
    if (!s_vol_hud_grp) return;
    lv_arc_set_value(s_vol_hud_arc, s_media_vol_est);
    char buf[16];
    if (s_media_muted) {
        snprintf(buf, sizeof(buf), "--");
        label_set_if_changed(s_vol_hud_sub, "MUTED");
        lv_obj_set_style_text_color(s_vol_hud_sub, COL_AMBER, 0);
        lv_obj_set_style_arc_color(s_vol_hud_arc, COL_AMBER, LV_PART_INDICATOR);
    } else {
        snprintf(buf, sizeof(buf), "%d%%", s_media_vol_est);
        label_set_if_changed(s_vol_hud_sub, halodial_hid_is_mounted() ? "USB HID Audio" : "No USB Host");
        lv_obj_set_style_text_color(s_vol_hud_sub, COL_TEXT_DIM, 0);
        lv_obj_set_style_arc_color(s_vol_hud_arc, COL_ACCENT, LV_PART_INDICATOR);
    }
    label_set_if_changed(s_vol_hud_val, buf);
}

static void show_vol_hud(void)
{
    if (!s_vol_hud_grp) return;
    update_vol_hud_visual();
    lv_obj_clear_flag(s_vol_hud_grp, LV_OBJ_FLAG_HIDDEN);
    s_vol_hud_hide_ms = now_ms() + VOL_HUD_TIMEOUT_MS;
}

static void hide_vol_hud(void)
{
    if (s_vol_hud_grp && !lv_obj_has_flag(s_vol_hud_grp, LV_OBJ_FLAG_HIDDEN)) {
        lv_obj_add_flag(s_vol_hud_grp, LV_OBJ_FLAG_HIDDEN);
    }
    s_vol_hud_hide_ms = 0;
}

static void on_vol_hud_tap(lv_event_t *e)
{
    (void)e;
    hide_vol_hud();
}

static void apply_volume_delta(int32_t delta)
{
    s_media_muted = false;
    s_last_media_input_ms = now_ms();
    s_media_pending_sync = true;
    halodial_hid_volume_step(delta);

    s_media_vol_est += (int)(delta * 2); /* Windows moves ~2% per HID step */
    if (s_media_vol_est < 0) s_media_vol_est = 0;
    if (s_media_vol_est > 100) s_media_vol_est = 100;

    lv_arc_set_value(s_media_arc, s_media_vol_est);
    char buf[16];
    snprintf(buf, sizeof(buf), "VOL %d%%", s_media_vol_est);
    label_set_if_changed(s_media_vol_lbl, buf);
    lv_obj_set_style_border_width(s_media_btn_mute, 0, 0);

    show_vol_hud();
}

/* ---------------- Web QR Popup (lazy 150×150 LVGL QR code) ---------------- */
static void close_qr_popup(void)
{
    if (s_qr_widget) {
        lv_obj_del(s_qr_widget);
        s_qr_widget = NULL;
    }
    if (s_qr_popup) {
        lv_obj_add_flag(s_qr_popup, LV_OBJ_FLAG_HIDDEN);
    }
}

static void open_qr_popup(void)
{
    if (!s_qr_popup) return;
    halodial_net_status_t net;
    halodial_net_get_status(&net);

    if (s_qr_widget) {
        lv_obj_del(s_qr_widget);
        s_qr_widget = NULL;
    }

    char url[64];
    if (net.wifi_connected && net.ip[0]) {
        snprintf(url, sizeof(url), "http://%s/", net.ip);
        label_set_if_changed(s_qr_url_lbl, url);
#if LV_USE_QRCODE
        s_qr_widget = lv_qrcode_create(s_qr_box, 146, lv_color_hex(0x0B0F17), lv_color_hex(0xFFFFFF));
        if (s_qr_widget) {
            lv_qrcode_update(s_qr_widget, url, (uint32_t)strlen(url));
            lv_obj_center(s_qr_widget);
        }
#endif
        lv_obj_clear_flag(s_qr_box, LV_OBJ_FLAG_HIDDEN);
    } else {
        label_set_if_changed(s_qr_url_lbl, "Not connected to Wi-Fi\nUse Wi-Fi Setup below");
        lv_obj_add_flag(s_qr_box, LV_OBJ_FLAG_HIDDEN);
    }
    lv_obj_clear_flag(s_qr_popup, LV_OBJ_FLAG_HIDDEN);
}

static void on_qr_close(lv_event_t *e)
{
    (void)e;
    close_qr_popup();
}

/* ---------------- Global Navigation & Swipe Gestures ---------------- */
static void on_pill_zone_click(lv_event_t *e)
{
    (void)e;
    halodial_ui_next_screen();
}

static void on_screen_gesture(lv_event_t *e)
{
    (void)e;
    /* Disable swipes while modal popups or captive portal card are visible */
    if ((s_qr_popup && !lv_obj_has_flag(s_qr_popup, LV_OBJ_FLAG_HIDDEN)) ||
        (s_setup_card && !lv_obj_has_flag(s_setup_card, LV_OBJ_FLAG_HIDDEN))) {
        return;
    }
    lv_indev_t *indev = lv_indev_get_act();
    if (!indev) return;
    lv_dir_t dir = lv_indev_get_gesture_dir(indev);
    if (dir == LV_DIR_LEFT) {
        halodial_ui_next_screen();
    } else if (dir == LV_DIR_RIGHT) {
        halodial_ui_prev_screen();
    }
}

static void on_home_np_click(lv_event_t *e)
{
    (void)e;
    halodial_ui_set_screen(HALODIAL_SCREEN_MEDIA);
}

/* ---------------- Light Callbacks & 1-Tap Presets ---------------- */
static void on_bulb_prev(lv_event_t *e)
{
    (void)e;
    int cnt = halodial_wiz_get_count();
    if (cnt > 0) {
        s_active_bulb = (s_active_bulb - 1 + cnt) % cnt;
        s_last_touch_ctrl_ms = 0;
        s_light_active_preset = -1;
        halodial_wiz_request_sync();
        refresh_light_ui();
    }
}

static void on_bulb_next(lv_event_t *e)
{
    (void)e;
    int cnt = halodial_wiz_get_count();
    if (cnt > 0) {
        s_active_bulb = (s_active_bulb + 1) % cnt;
        s_last_touch_ctrl_ms = 0;
        s_light_active_preset = -1;
        halodial_wiz_request_sync();
        refresh_light_ui();
    }
}

static void on_bulb_power(lv_event_t *e)
{
    (void)e;
    halodial_wiz_bulb_t b;
    if (halodial_wiz_get_bulb(s_active_bulb, &b)) {
        halodial_wiz_set_power(s_active_bulb, !b.state);
        s_last_touch_ctrl_ms = now_ms();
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
    s_light_active_preset = -1;
    s_last_touch_ctrl_ms = now_ms();
}

static void on_tw_slider_changed(lv_event_t *e)
{
    (void)e;
    int32_t k = lv_slider_get_value(s_light_tw_slider);
    char buf[24];
    snprintf(buf, sizeof(buf), "%ld K", (long)k);
    label_set_if_changed(s_light_tw_lbl, buf);
    halodial_wiz_set_temp(s_active_bulb, (uint16_t)k);
    s_light_active_preset = -1;
    s_last_touch_ctrl_ms = now_ms();
}

static void style_light_presets(void)
{
    const lv_color_t cols[4] = { COL_ACCENT, COL_WARM, COL_CORAL, COL_INDIGO };
    for (int i = 0; i < 4; i++) {
        if (!s_light_presets[i]) continue;
        bool active = (i == s_light_active_preset);
        lv_obj_set_style_border_color(s_light_presets[i], active ? cols[i] : COL_BORDER, 0);
        lv_obj_set_style_border_width(s_light_presets[i], active ? 2 : 1, 0);
        lv_obj_set_style_bg_color(s_light_presets[i], active ? cols[i] : COL_SURFACE, 0);
        lv_obj_set_style_bg_opa(s_light_presets[i], active ? LV_OPA_20 : LV_OPA_COVER, 0);
        lv_obj_t *lbl = lv_obj_get_child(s_light_presets[i], 0);
        if (lbl) {
            lv_obj_set_style_text_color(lbl, active ? cols[i] : COL_TEXT_DIM, 0);
        }
    }
}

static void on_light_preset_click(lv_event_t *e)
{
    int idx = (int)(intptr_t)lv_event_get_user_data(e);
    halodial_wiz_bulb_t b;
    if (!halodial_wiz_get_bulb(s_active_bulb, &b)) return;

    s_light_active_preset = idx;
    s_last_touch_ctrl_ms = now_ms();
    style_light_presets();

    switch (idx) {
        case 0: /* Focus: crisp 5000 K @ 100% */
            halodial_wiz_set_dimming(s_active_bulb, 100);
            halodial_wiz_set_temp(s_active_bulb, 5000);
            break;
        case 1: /* Cozy: warm 2700 K @ 65% */
            halodial_wiz_set_dimming(s_active_bulb, 65);
            halodial_wiz_set_temp(s_active_bulb, 2700);
            break;
        case 2: /* Sunset: RGB sceneId=3 @ 70%, TW fallback 2200 K @ 45% */
            if (b.is_rgb) {
                halodial_wiz_set_scene(s_active_bulb, 3, 70);
            } else {
                halodial_wiz_set_dimming(s_active_bulb, 45);
                halodial_wiz_set_temp(s_active_bulb, 2200);
            }
            break;
        case 3: /* Night: WiZ Night Light sceneId=14 @ 15% */
        default:
            halodial_wiz_set_scene(s_active_bulb, 14, 15);
            break;
    }
}

/* ---------------- Media Callbacks ---------------- */
static void on_media_play_pause(lv_event_t *e)
{
    (void)e;
    s_media_playing_opt = !s_media_playing_opt;
    s_last_media_input_ms = now_ms();
    if (s_shown_media_valid && s_media_play_lbl) {
        label_set_if_changed(s_media_play_lbl, s_media_playing_opt ? LV_SYMBOL_PAUSE : LV_SYMBOL_PLAY);
    }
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
    s_last_media_input_ms = now_ms();
    s_media_pending_sync = true;
    halodial_hid_mute();
    char vbuf[16];
    snprintf(vbuf, sizeof(vbuf), s_media_muted ? "MUTED" : "VOL %d%%", s_media_vol_est);
    label_set_if_changed(s_media_vol_lbl, vbuf);
    lv_obj_set_style_border_width(s_media_btn_mute, s_media_muted ? 2 : 0, 0);
    lv_obj_set_style_border_color(s_media_btn_mute, COL_AMBER, 0);
}

/* ---------------- Focus Timer Callbacks ---------------- */
static void update_focus_visual(bool force)
{
    if (!s_focus_time_lbl || !s_focus_arc) return;
    if (!force && s_focus_rem_sec == s_focus_last_shown_sec) return;
    s_focus_last_shown_sec = s_focus_rem_sec;

    int mm = s_focus_rem_sec / 60;
    int ss = s_focus_rem_sec % 60;
    char buf[16];
    snprintf(buf, sizeof(buf), "%02d:%02d", mm, ss);
    label_set_if_changed(s_focus_time_lbl, buf);

    int total = s_focus_set_min * 60;
    int permille = (total > 0) ? (s_focus_rem_sec * 1000 / total) : 0;
    if (permille < 0) permille = 0;
    if (permille > 1000) permille = 1000;
    lv_arc_set_value(s_focus_arc, permille);

    if (s_focus_done) {
        label_set_if_changed(s_focus_tag, "SESSION DONE");
        lv_obj_set_style_text_color(s_focus_tag, COL_AMBER, 0);
        lv_obj_set_style_arc_color(s_focus_arc, COL_AMBER, LV_PART_INDICATOR);
        label_set_if_changed(s_focus_start_lbl, "START");
        label_set_if_changed(s_focus_hint_lbl, "Tap Start or twist 1-60 min");
    } else if (s_focus_running) {
        label_set_if_changed(s_focus_tag, "FOCUS SESSION");
        lv_obj_set_style_text_color(s_focus_tag, COL_TEAL, 0);
        lv_obj_set_style_arc_color(s_focus_arc, COL_TEAL, LV_PART_INDICATOR);
        label_set_if_changed(s_focus_start_lbl, "PAUSE");
        label_set_if_changed(s_focus_hint_lbl, "Stay in flow");
    } else {
        label_set_if_changed(s_focus_tag, "FOCUS TIMER");
        lv_obj_set_style_text_color(s_focus_tag, COL_TEAL, 0);
        lv_obj_set_style_arc_color(s_focus_arc, COL_TEAL, LV_PART_INDICATOR);
        label_set_if_changed(s_focus_start_lbl, "START");
        label_set_if_changed(s_focus_hint_lbl, "Twist knob: 1-60 min");
    }
}

static void on_focus_start_pause(lv_event_t *e)
{
    (void)e;
    if (s_focus_done || s_focus_rem_sec <= 0) {
        s_focus_rem_sec = s_focus_set_min * 60;
        s_focus_done = false;
    }
    if (!s_focus_running) {
        s_focus_running = true;
        s_focus_end_us = esp_timer_get_time() + (int64_t)s_focus_rem_sec * 1000000LL;
    } else {
        int64_t left_us = s_focus_end_us - esp_timer_get_time();
        s_focus_rem_sec = (left_us > 0) ? (int)((left_us + 999999LL) / 1000000LL) : 0;
        s_focus_running = false;
    }
    update_focus_visual(true);
}

static void on_focus_reset(lv_event_t *e)
{
    (void)e;
    s_focus_running = false;
    s_focus_done = false;
    s_focus_rem_sec = s_focus_set_min * 60;
    update_focus_visual(true);
}

/* ---------------- Settings & Quick Actions Callbacks ---------------- */
static void refresh_settings_tiles(const char *ip_str)
{
    if (!s_settings_grp) return;

    uint8_t bl = hal_backlight_get();
    lv_arc_set_value(s_set_bl_arc, bl);
    char bbuf[12];
    snprintf(bbuf, sizeof(bbuf), "%u%%", (unsigned)bl);
    label_set_if_changed(s_set_bl_val_lbl, bbuf);

    bool ao = hal_get_always_on();
    label_set_if_changed(s_set_sub_ao, ao ? "Currently ON" : "Currently OFF");
    lv_obj_set_style_border_color(s_set_tile_ao, ao ? COL_ACCENT : COL_BORDER, 0);
    lv_obj_set_style_bg_color(s_set_tile_ao, ao ? COL_ACCENT : COL_SURFACE, 0);
    lv_obj_set_style_bg_opa(s_set_tile_ao, ao ? LV_OPA_20 : LV_OPA_COVER, 0);
    lv_obj_set_style_text_color(s_set_sub_ao, ao ? COL_ACCENT : COL_TEXT_DIM, 0);

    bool hnp = hal_get_home_now_playing();
    label_set_if_changed(s_set_sub_np, hnp ? "Now Playing: ON" : "Now Playing: OFF");
    lv_obj_set_style_border_color(s_set_tile_np, hnp ? COL_ACCENT : COL_BORDER, 0);
    lv_obj_set_style_bg_color(s_set_tile_np, hnp ? COL_ACCENT : COL_SURFACE, 0);
    lv_obj_set_style_bg_opa(s_set_tile_np, hnp ? LV_OPA_20 : LV_OPA_COVER, 0);
    lv_obj_set_style_text_color(s_set_sub_np, hnp ? COL_ACCENT : COL_TEXT_DIM, 0);

    bool analog = hal_get_home_analog();
    if (s_set_btn_mode && s_set_lbl_mode) {
        label_set_if_changed(s_set_lbl_mode, analog ? "HOME: ANALOG CLOCK" : "HOME: PHOTO SLIDESHOW");
        lv_obj_set_style_border_color(s_set_btn_mode, analog ? COL_NEON_ORG : COL_ACCENT, 0);
        lv_obj_set_style_bg_color(s_set_btn_mode, analog ? lv_color_hex(0x23140B) : lv_color_hex(0x0D1B2A), 0);
        lv_obj_set_style_text_color(s_set_lbl_mode, analog ? COL_NEON_HOT : COL_ACCENT, 0);
    }

    if (ip_str) {
        label_set_if_changed(s_set_sub_qr, ip_str[0] ? ip_str : "Offline");
    }

    if (s_wifi_confirm_until_ms > 0 && now_ms() >= s_wifi_confirm_until_ms) {
        s_wifi_confirm_until_ms = 0;
        label_set_if_changed(s_set_lbl_wifi, "WI-FI SETUP");
    }
}

static void on_set_sleep_now(lv_event_t *e)
{
    (void)e;
    hal_sleep_now();
}

static void on_set_always_on(lv_event_t *e)
{
    (void)e;
    hal_set_always_on(!hal_get_always_on());
    refresh_settings_tiles(NULL);
}

static void on_set_home_np(lv_event_t *e)
{
    (void)e;
    hal_set_home_now_playing(!hal_get_home_now_playing());
    refresh_settings_tiles(NULL);
}

static void on_set_home_mode(lv_event_t *e)
{
    (void)e;
    bool next_analog = !hal_get_home_analog();
    hal_set_home_analog(next_analog);
    apply_home_mode(next_analog, s_portal_was_active);
    refresh_settings_tiles(NULL);
}

static void on_set_web_qr(lv_event_t *e)
{
    (void)e;
    open_qr_popup();
}

static void on_set_wifi_setup(lv_event_t *e)
{
    (void)e;
    int64_t t = now_ms();
    if (s_wifi_confirm_until_ms > 0 && t < s_wifi_confirm_until_ms) {
        s_wifi_confirm_until_ms = 0;
        label_set_if_changed(s_set_lbl_wifi, "WI-FI SETUP");
        halodial_ui_set_screen(HALODIAL_SCREEN_HOME);
        halodial_net_start_portal();
    } else {
        s_wifi_confirm_until_ms = t + WIFI_CONFIRM_TIMEOUT_MS;
        label_set_if_changed(s_set_lbl_wifi, "TAP AGAIN TO RESET");
    }
}

/* ---------------- Build Screen 1: Home (Clean Luminous Dial) ---------------- */
static void build_home_group(lv_obj_t *parent)
{
    s_home_grp = lv_obj_create(parent);
    lv_obj_set_size(s_home_grp, 480, 480);
    lv_obj_center(s_home_grp);
    lv_obj_set_style_bg_opa(s_home_grp, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(s_home_grp, 0, 0);
    lv_obj_set_style_pad_all(s_home_grp, 0, 0);
    lv_obj_clear_flag(s_home_grp, LV_OBJ_FLAG_SCROLLABLE);

    /* Background photo (radial vignette is pre-composited in halodial_photos.c; zero scrim!) */
    s_bg_photo = lv_img_create(s_home_grp);
    lv_obj_set_size(s_bg_photo, 480, 480);
    lv_obj_center(s_bg_photo);
    lv_obj_add_flag(s_bg_photo, LV_OBJ_FLAG_HIDDEN);

    /* Clean subtle luminous perimeter halo (NO watch ticks / NO seconds line) */
    s_home_ring = lv_arc_create(s_home_grp);
    lv_obj_set_size(s_home_ring, 456, 456);
    lv_obj_center(s_home_ring);
    lv_arc_set_rotation(s_home_ring, 215);
    lv_arc_set_bg_angles(s_home_ring, 0, 360);
    lv_arc_set_angles(s_home_ring, 0, 110);
    lv_obj_set_style_arc_color(s_home_ring, COL_RING_TRACK, LV_PART_MAIN);
    lv_obj_set_style_arc_opa(s_home_ring, LV_OPA_70, LV_PART_MAIN);
    lv_obj_set_style_arc_width(s_home_ring, 4, LV_PART_MAIN);
    lv_obj_set_style_arc_color(s_home_ring, COL_ACCENT, LV_PART_INDICATOR);
    lv_obj_set_style_arc_opa(s_home_ring, LV_OPA_70, LV_PART_INDICATOR);
    lv_obj_set_style_arc_width(s_home_ring, 4, LV_PART_INDICATOR);
    lv_obj_remove_style(s_home_ring, NULL, LV_PART_KNOB);
    lv_obj_clear_flag(s_home_ring, LV_OBJ_FLAG_CLICKABLE);

    /* Subtle dark circular orbit track for Analog Clock neon dot (hidden in Photo mode) */
    s_analog_rail = lv_obj_create(s_home_grp);
    lv_obj_set_size(s_analog_rail, 444, 444);
    lv_obj_center(s_analog_rail);
    lv_obj_set_style_radius(s_analog_rail, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(s_analog_rail, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(s_analog_rail, 2, 0);
    lv_obj_set_style_border_color(s_analog_rail, lv_color_hex(0x182334), 0);
    lv_obj_set_style_border_opa(s_analog_rail, LV_OPA_70, 0);
    lv_obj_clear_flag(s_analog_rail, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(s_analog_rail, LV_OBJ_FLAG_HIDDEN);

    /* Hero 92 px Tabular Clock */
    s_lbl_time = lv_label_create(s_home_grp);
    lv_label_set_text(s_lbl_time, "--:--");
    lv_obj_set_style_text_font(s_lbl_time, &halodial_font_clock_92, 0);
    lv_obj_set_style_text_color(s_lbl_time, COL_TEXT_MAIN, 0);
    lv_obj_set_style_text_letter_space(s_lbl_time, 2, 0);
    lv_obj_align(s_lbl_time, LV_ALIGN_CENTER, 0, -44);

    /* Tracked uppercase date */
    s_lbl_date = lv_label_create(s_home_grp);
    lv_label_set_text(s_lbl_date, "SYNCING TIME...");
    lv_obj_set_style_text_font(s_lbl_date, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(s_lbl_date, COL_TEXT_DIM, 0);
    lv_obj_set_style_text_letter_space(s_lbl_date, 2, 0);
    lv_obj_align(s_lbl_date, LV_ALIGN_CENTER, 0, 22);

    /* Weather-aware frosted complication pill */
    s_wx_pill = lv_obj_create(s_home_grp);
    lv_obj_set_size(s_wx_pill, LV_SIZE_CONTENT, 40);
    lv_obj_set_style_max_width(s_wx_pill, 330, 0);
    lv_obj_set_style_radius(s_wx_pill, 20, 0);
    lv_obj_set_style_bg_color(s_wx_pill, lv_color_hex(0x0E1420), 0);
    lv_obj_set_style_bg_opa(s_wx_pill, LV_OPA_80, 0);
    lv_obj_set_style_border_width(s_wx_pill, 1, 0);
    lv_obj_set_style_border_color(s_wx_pill, COL_BORDER, 0);
    lv_obj_set_style_pad_hor(s_wx_pill, 14, 0);
    lv_obj_set_style_pad_ver(s_wx_pill, 0, 0);
    lv_obj_set_flex_flow(s_wx_pill, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(s_wx_pill, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(s_wx_pill, 8, 0);
    lv_obj_clear_flag(s_wx_pill, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_align(s_wx_pill, LV_ALIGN_CENTER, 0, 78);

    s_wx_icon = lv_img_create(s_wx_pill);
    lv_img_set_src(s_wx_icon, halodial_weather_icon_for_wmo(3, false));
    lv_obj_set_style_img_recolor(s_wx_icon, COL_TEXT_DIM, 0);
    lv_obj_set_style_img_recolor_opa(s_wx_icon, LV_OPA_COVER, 0);

    s_wx_lbl = lv_label_create(s_wx_pill);
    lv_label_set_text(s_wx_lbl, "Waiting for weather");
    lv_obj_set_style_max_width(s_wx_lbl, 268, 0);
    lv_label_set_long_mode(s_wx_lbl, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_font(s_wx_lbl, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(s_wx_lbl, COL_TEXT_MAIN, 0);

    /* Zero-RAM Analog Clock face (above subtle date/weather complications, below clickable NP pill) */
    s_analog_face = lv_obj_create(s_home_grp);
    lv_obj_set_size(s_analog_face, 480, 480);
    lv_obj_center(s_analog_face);
    lv_obj_set_style_bg_opa(s_analog_face, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(s_analog_face, 0, 0);
    lv_obj_set_style_pad_all(s_analog_face, 0, 0);
    lv_obj_clear_flag(s_analog_face, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(s_analog_face, on_analog_draw, LV_EVENT_DRAW_MAIN, NULL);
    lv_obj_add_flag(s_analog_face, LV_OBJ_FLAG_HIDDEN);

    /* Home Now Playing pill (default ON, shown only when actively playing; tap -> Media) */
    s_home_np_pill = lv_obj_create(s_home_grp);
    lv_obj_set_size(s_home_np_pill, 246, 44);
    lv_obj_set_style_radius(s_home_np_pill, 22, 0);
    lv_obj_set_style_bg_color(s_home_np_pill, lv_color_hex(0x0C1826), 0);
    lv_obj_set_style_bg_opa(s_home_np_pill, LV_OPA_80, 0);
    lv_obj_set_style_border_width(s_home_np_pill, 1, 0);
    lv_obj_set_style_border_color(s_home_np_pill, COL_ACCENT, 0);
    lv_obj_set_style_pad_all(s_home_np_pill, 0, 0);
    lv_obj_clear_flag(s_home_np_pill, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_align(s_home_np_pill, LV_ALIGN_CENTER, 0, 140);
    lv_obj_add_event_cb(s_home_np_pill, on_home_np_click, LV_EVENT_CLICKED, NULL);
    lv_obj_add_flag(s_home_np_pill, LV_OBJ_FLAG_HIDDEN);

    /* 3-bar mini cyan EQ inside left of Home Now Playing pill */
    for (int i = 0; i < 3; i++) {
        s_home_eq_bars[i] = lv_obj_create(s_home_np_pill);
        lv_obj_set_size(s_home_eq_bars[i], 3, 6 + (i % 2) * 5);
        lv_obj_set_style_radius(s_home_eq_bars[i], 2, 0);
        lv_obj_set_style_bg_color(s_home_eq_bars[i], COL_ACCENT, 0);
        lv_obj_set_style_border_width(s_home_eq_bars[i], 0, 0);
        lv_obj_clear_flag(s_home_eq_bars[i], LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_align(s_home_eq_bars[i], LV_ALIGN_LEFT_MID, 18 + i * 5, 0);
    }

    s_home_np_title = lv_label_create(s_home_np_pill);
    lv_label_set_text(s_home_np_title, "");
    lv_obj_set_width(s_home_np_title, 184);
    lv_label_set_long_mode(s_home_np_title, LV_LABEL_LONG_SCROLL_CIRCULAR);
    lv_obj_set_style_text_align(s_home_np_title, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(s_home_np_title, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(s_home_np_title, COL_TEXT_MAIN, 0);
    lv_obj_align(s_home_np_title, LV_ALIGN_TOP_MID, 10, 5);

    s_home_np_title_img = lv_img_create(s_home_np_pill);
    lv_obj_set_style_bg_opa(s_home_np_title_img, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(s_home_np_title_img, 0, 0);
    lv_obj_set_style_img_recolor(s_home_np_title_img, COL_TEXT_MAIN, 0);
    lv_obj_set_style_img_recolor_opa(s_home_np_title_img, LV_OPA_COVER, 0);
    lv_obj_align(s_home_np_title_img, LV_ALIGN_TOP_MID, 10, 3);
    lv_obj_add_flag(s_home_np_title_img, LV_OBJ_FLAG_HIDDEN);

    s_home_np_artist = lv_label_create(s_home_np_pill);
    lv_label_set_text(s_home_np_artist, "");
    lv_obj_set_width(s_home_np_artist, 184);
    lv_label_set_long_mode(s_home_np_artist, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_align(s_home_np_artist, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(s_home_np_artist, &lv_font_montserrat_12, 0);
    lv_obj_set_style_text_color(s_home_np_artist, COL_ACCENT, 0);
    lv_obj_align(s_home_np_artist, LV_ALIGN_BOTTOM_MID, 10, -5);

    s_home_np_artist_img = lv_img_create(s_home_np_pill);
    lv_obj_set_style_bg_opa(s_home_np_artist_img, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(s_home_np_artist_img, 0, 0);
    lv_obj_set_style_img_recolor(s_home_np_artist_img, COL_ACCENT, 0);
    lv_obj_set_style_img_recolor_opa(s_home_np_artist_img, LV_OPA_COVER, 0);
    lv_obj_align(s_home_np_artist_img, LV_ALIGN_BOTTOM_MID, 10, -3);
    lv_obj_add_flag(s_home_np_artist_img, LV_OBJ_FLAG_HIDDEN);

    /* Captive Portal Setup Card (with lazy Wi-Fi QR code) */
    s_setup_card = lv_obj_create(s_home_grp);
    lv_obj_set_size(s_setup_card, 330, 310);
    lv_obj_center(s_setup_card);
    lv_obj_set_style_bg_color(s_setup_card, COL_SURFACE, 0);
    lv_obj_set_style_border_color(s_setup_card, COL_ACCENT, 0);
    lv_obj_set_style_border_width(s_setup_card, 2, 0);
    lv_obj_set_style_radius(s_setup_card, 26, 0);
    lv_obj_clear_flag(s_setup_card, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *st = lv_label_create(s_setup_card);
    lv_label_set_text(st, "Wi-Fi Setup");
    lv_obj_set_style_text_font(st, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(st, COL_TEXT_MAIN, 0);
    lv_obj_align(st, LV_ALIGN_TOP_MID, 0, 4);

    s_setup_qr_box = lv_obj_create(s_setup_card);
    lv_obj_set_size(s_setup_qr_box, 146, 146);
    lv_obj_set_style_radius(s_setup_qr_box, 14, 0);
    lv_obj_set_style_bg_color(s_setup_qr_box, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_style_border_width(s_setup_qr_box, 0, 0);
    lv_obj_set_style_pad_all(s_setup_qr_box, 8, 0);
    lv_obj_clear_flag(s_setup_qr_box, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_align(s_setup_qr_box, LV_ALIGN_CENTER, 0, -14);

    lv_obj_t *sb = lv_label_create(s_setup_card);
    lv_label_set_text(sb, "Join: HaloDial-Setup\nOpen: http://192.168.4.1/");
    lv_obj_set_style_text_align(sb, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(sb, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(sb, COL_ACCENT, 0);
    lv_obj_align(sb, LV_ALIGN_BOTTOM_MID, 0, -4);
    lv_obj_add_flag(s_setup_card, LV_OBJ_FLAG_HIDDEN);
}

/* ---------------- Build Screen 2: Light (Ambient Aura + 1-Tap Presets) ---------------- */
static void build_light_group(lv_obj_t *parent)
{
    s_light_grp = lv_obj_create(parent);
    lv_obj_set_size(s_light_grp, 480, 480);
    lv_obj_center(s_light_grp);
    lv_obj_set_style_bg_opa(s_light_grp, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(s_light_grp, 0, 0);
    lv_obj_set_style_pad_all(s_light_grp, 0, 0);
    lv_obj_clear_flag(s_light_grp, LV_OBJ_FLAG_SCROLLABLE);

    /* Outer 270° notched brightness arc */
    s_light_arc = lv_arc_create(s_light_grp);
    lv_obj_set_size(s_light_arc, 456, 456);
    lv_obj_center(s_light_arc);
    lv_arc_set_rotation(s_light_arc, 135);
    lv_arc_set_bg_angles(s_light_arc, 0, 270);
    lv_arc_set_range(s_light_arc, 10, 100);
    lv_arc_set_value(s_light_arc, 100);
    lv_obj_set_style_arc_color(s_light_arc, COL_RING_TRACK, LV_PART_MAIN);
    lv_obj_set_style_arc_color(s_light_arc, COL_WARM, LV_PART_INDICATOR);
    lv_obj_set_style_arc_width(s_light_arc, 14, LV_PART_MAIN);
    lv_obj_set_style_arc_width(s_light_arc, 14, LV_PART_INDICATOR);
    lv_obj_remove_style(s_light_arc, NULL, LV_PART_KNOB);
    lv_obj_clear_flag(s_light_arc, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(s_light_arc, on_arc_draw_notches, LV_EVENT_DRAW_POST, NULL);

    /* Bulb switcher header */
    s_light_name = lv_label_create(s_light_grp);
    lv_label_set_text(s_light_name, "Searching...");
    lv_obj_set_width(s_light_name, 174);
    lv_label_set_long_mode(s_light_name, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_align(s_light_name, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(s_light_name, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(s_light_name, COL_TEXT_MAIN, 0);
    lv_obj_align(s_light_name, LV_ALIGN_TOP_MID, 0, 82);

    s_light_btn_prev = lv_btn_create(s_light_grp);
    lv_obj_set_size(s_light_btn_prev, 38, 38);
    lv_obj_set_style_bg_color(s_light_btn_prev, COL_SURFACE, 0);
    lv_obj_set_style_radius(s_light_btn_prev, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_border_width(s_light_btn_prev, 1, 0);
    lv_obj_set_style_border_color(s_light_btn_prev, COL_BORDER, 0);
    lv_obj_align(s_light_btn_prev, LV_ALIGN_TOP_MID, -112, 74);
    lv_obj_add_event_cb(s_light_btn_prev, on_bulb_prev, LV_EVENT_CLICKED, NULL);
    lv_obj_t *pl = lv_label_create(s_light_btn_prev);
    lv_label_set_text(pl, LV_SYMBOL_LEFT);
    lv_obj_center(pl);

    s_light_btn_next = lv_btn_create(s_light_grp);
    lv_obj_set_size(s_light_btn_next, 38, 38);
    lv_obj_set_style_bg_color(s_light_btn_next, COL_SURFACE, 0);
    lv_obj_set_style_radius(s_light_btn_next, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_border_width(s_light_btn_next, 1, 0);
    lv_obj_set_style_border_color(s_light_btn_next, COL_BORDER, 0);
    lv_obj_align(s_light_btn_next, LV_ALIGN_TOP_MID, 112, 74);
    lv_obj_add_event_cb(s_light_btn_next, on_bulb_next, LV_EVENT_CLICKED, NULL);
    lv_obj_t *nl = lv_label_create(s_light_btn_next);
    lv_label_set_text(nl, LV_SYMBOL_RIGHT);
    lv_obj_center(nl);

    /* Ambient Aura: 2 non-clickable concentric rings <=148 px (fits inside RGB colorwheel hole!) */
    s_light_aura_outer = lv_obj_create(s_light_grp);
    lv_obj_set_size(s_light_aura_outer, 148, 148);
    lv_obj_set_style_radius(s_light_aura_outer, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(s_light_aura_outer, COL_WARM, 0);
    lv_obj_set_style_bg_opa(s_light_aura_outer, LV_OPA_10, 0);
    lv_obj_set_style_border_width(s_light_aura_outer, 0, 0);
    lv_obj_clear_flag(s_light_aura_outer, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_align(s_light_aura_outer, LV_ALIGN_CENTER, 0, -14);

    s_light_aura_inner = lv_obj_create(s_light_grp);
    lv_obj_set_size(s_light_aura_inner, 124, 124);
    lv_obj_set_style_radius(s_light_aura_inner, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(s_light_aura_inner, COL_WARM, 0);
    lv_obj_set_style_bg_opa(s_light_aura_inner, LV_OPA_20, 0);
    lv_obj_set_style_border_width(s_light_aura_inner, 0, 0);
    lv_obj_clear_flag(s_light_aura_inner, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_align(s_light_aura_inner, LV_ALIGN_CENTER, 0, -14);

    /* RGB Color Wheel (200×200, arc_width 22 -> 156 px inner hole; GESTURE_BUBBLE cleared!) */
    s_light_colorwheel = lv_colorwheel_create(s_light_grp, true);
    lv_obj_set_size(s_light_colorwheel, 200, 200);
    lv_obj_set_style_arc_width(s_light_colorwheel, 22, LV_PART_MAIN);
    lv_obj_align(s_light_colorwheel, LV_ALIGN_CENTER, 0, -14);
    lv_obj_clear_flag(s_light_colorwheel, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(s_light_colorwheel, on_colorwheel_changed, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_add_flag(s_light_colorwheel, LV_OBJ_FLAG_HIDDEN);

    /* Tunable White Warm <-> Cool Slider (2200..6500 K; GESTURE_BUBBLE cleared!) */
    s_light_tw_slider = lv_slider_create(s_light_grp);
    lv_obj_set_size(s_light_tw_slider, 232, 20);
    lv_slider_set_range(s_light_tw_slider, 2200, 6500);
    lv_slider_set_value(s_light_tw_slider, 4000, LV_ANIM_OFF);
    lv_obj_set_style_bg_color(s_light_tw_slider, COL_WARM, LV_PART_MAIN);
    lv_obj_set_style_bg_grad_color(s_light_tw_slider, COL_COOL, LV_PART_MAIN);
    lv_obj_set_style_bg_grad_dir(s_light_tw_slider, LV_GRAD_DIR_HOR, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(s_light_tw_slider, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(s_light_tw_slider, LV_OPA_TRANSP, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(s_light_tw_slider, COL_TEXT_MAIN, LV_PART_KNOB);
    lv_obj_set_style_pad_all(s_light_tw_slider, 5, LV_PART_KNOB);
    lv_obj_align(s_light_tw_slider, LV_ALIGN_CENTER, 0, 68);
    lv_obj_clear_flag(s_light_tw_slider, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(s_light_tw_slider, on_tw_slider_changed, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_add_flag(s_light_tw_slider, LV_OBJ_FLAG_HIDDEN);

    s_light_tw_lbl = lv_label_create(s_light_grp);
    lv_label_set_text(s_light_tw_lbl, "4000 K");
    lv_obj_set_style_text_font(s_light_tw_lbl, &lv_font_montserrat_12, 0);
    lv_obj_set_style_text_color(s_light_tw_lbl, COL_TEXT_DIM, 0);
    lv_obj_set_style_text_letter_space(s_light_tw_lbl, 1, 0);
    lv_obj_align(s_light_tw_lbl, LV_ALIGN_CENTER, 0, 94);
    lv_obj_add_flag(s_light_tw_lbl, LV_OBJ_FLAG_HIDDEN);

    /* Center tactile Power Orb showing live % + ON/OFF */
    s_light_btn_pwr = lv_btn_create(s_light_grp);
    lv_obj_set_size(s_light_btn_pwr, 102, 102);
    lv_obj_set_style_radius(s_light_btn_pwr, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(s_light_btn_pwr, COL_SURFACE, 0);
    lv_obj_set_style_border_width(s_light_btn_pwr, 3, 0);
    lv_obj_set_style_border_color(s_light_btn_pwr, COL_WARM, 0);
    lv_obj_align(s_light_btn_pwr, LV_ALIGN_CENTER, 0, -14);
    lv_obj_add_event_cb(s_light_btn_pwr, on_bulb_power, LV_EVENT_CLICKED, NULL);

    s_light_pct_lbl = lv_label_create(s_light_btn_pwr);
    lv_label_set_text(s_light_pct_lbl, "100%");
    lv_obj_set_style_text_font(s_light_pct_lbl, &lv_font_montserrat_28, 0);
    lv_obj_set_style_text_color(s_light_pct_lbl, COL_TEXT_MAIN, 0);
    lv_obj_align(s_light_pct_lbl, LV_ALIGN_CENTER, 0, -9);

    s_light_state_lbl = lv_label_create(s_light_btn_pwr);
    lv_label_set_text(s_light_state_lbl, "ON");
    lv_obj_set_style_text_font(s_light_state_lbl, &lv_font_montserrat_12, 0);
    lv_obj_set_style_text_color(s_light_state_lbl, COL_GREEN, 0);
    lv_obj_set_style_text_letter_space(s_light_state_lbl, 2, 0);
    lv_obj_align(s_light_state_lbl, LV_ALIGN_CENTER, 0, 20);

    /* 4 curved 1-tap WiZ scene preset pills along lower arc */
    const char *p_names[4] = { "Focus", "Cozy", "Sunset", "Night" };
    const lv_coord_t px[4] = { -104, -35, 35, 104 };
    const lv_coord_t py[4] = { 126, 146, 146, 126 };
    for (int i = 0; i < 4; i++) {
        lv_obj_t *b = lv_btn_create(s_light_grp);
        lv_obj_set_size(b, 62, 28);
        lv_obj_set_style_radius(b, 14, 0);
        lv_obj_set_style_bg_color(b, COL_SURFACE, 0);
        lv_obj_set_style_border_width(b, 1, 0);
        lv_obj_set_style_border_color(b, COL_BORDER, 0);
        lv_obj_set_style_pad_all(b, 0, 0);
        lv_obj_set_ext_click_area(b, 6);
        lv_obj_align(b, LV_ALIGN_CENTER, px[i], py[i]);
        lv_obj_add_event_cb(b, on_light_preset_click, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        lv_obj_t *l = lv_label_create(b);
        lv_label_set_text(l, p_names[i]);
        lv_obj_set_style_text_font(l, &lv_font_montserrat_12, 0);
        lv_obj_set_style_text_color(l, COL_TEXT_DIM, 0);
        lv_obj_center(l);
        s_light_presets[i] = b;
    }

    s_light_empty_lbl = lv_label_create(s_light_grp);
    lv_label_set_text(s_light_empty_lbl, "Discovering WiZ lights...");
    lv_obj_set_style_text_font(s_light_empty_lbl, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(s_light_empty_lbl, COL_TEXT_DIM, 0);
    lv_obj_center(s_light_empty_lbl);

    lv_obj_add_flag(s_light_grp, LV_OBJ_FLAG_HIDDEN);
}

/* ---------------- Build Screen 3: Media (Turntable Pulse) ---------------- */
static void build_media_group(lv_obj_t *parent)
{
    s_media_grp = lv_obj_create(parent);
    lv_obj_set_size(s_media_grp, 480, 480);
    lv_obj_center(s_media_grp);
    lv_obj_set_style_bg_opa(s_media_grp, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(s_media_grp, 0, 0);
    lv_obj_set_style_pad_all(s_media_grp, 0, 0);
    lv_obj_clear_flag(s_media_grp, LV_OBJ_FLAG_SCROLLABLE);

    /* Outer 270° notched volume arc */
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
    lv_obj_add_event_cb(s_media_arc, on_arc_draw_notches, LV_EVENT_DRAW_POST, NULL);

    /* Auto-scrolling song title (ASCII label + native-script 4-bpp image sibling) */
    s_media_title = lv_label_create(s_media_grp);
    lv_label_set_text(s_media_title, "Media & Volume");
    lv_obj_set_width(s_media_title, 280);
    lv_obj_set_style_text_align(s_media_title, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(s_media_title, LV_LABEL_LONG_SCROLL_CIRCULAR);
    lv_obj_set_style_text_font(s_media_title, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(s_media_title, COL_TEXT_MAIN, 0);
    lv_obj_align(s_media_title, LV_ALIGN_TOP_MID, 0, 84);

    s_media_title_img = lv_img_create(s_media_grp);
    lv_obj_set_style_bg_opa(s_media_title_img, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(s_media_title_img, 0, 0);
    lv_obj_set_style_img_recolor(s_media_title_img, COL_TEXT_MAIN, 0);
    lv_obj_set_style_img_recolor_opa(s_media_title_img, LV_OPA_COVER, 0);
    lv_obj_align(s_media_title_img, LV_ALIGN_TOP_MID, 0, 80);
    lv_obj_add_flag(s_media_title_img, LV_OBJ_FLAG_HIDDEN);

    /* Artist row + mini 3-bar EQ */
    lv_obj_t *art_row = lv_obj_create(s_media_grp);
    lv_obj_set_size(art_row, LV_SIZE_CONTENT, 24);
    lv_obj_set_style_max_width(art_row, 260, 0);
    lv_obj_set_style_bg_opa(art_row, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(art_row, 0, 0);
    lv_obj_set_style_pad_all(art_row, 0, 0);
    lv_obj_set_flex_flow(art_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(art_row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(art_row, 8, 0);
    lv_obj_clear_flag(art_row, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_align(art_row, LV_ALIGN_TOP_MID, 0, 114);

    lv_obj_t *eq_box = lv_obj_create(art_row);
    lv_obj_set_size(eq_box, 18, 16);
    lv_obj_set_style_bg_opa(eq_box, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(eq_box, 0, 0);
    lv_obj_set_style_pad_all(eq_box, 0, 0);
    lv_obj_clear_flag(eq_box, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    for (int i = 0; i < 3; i++) {
        s_media_eq_bars[i] = lv_obj_create(eq_box);
        lv_obj_set_size(s_media_eq_bars[i], 3, 4);
        lv_obj_set_style_radius(s_media_eq_bars[i], 2, 0);
        lv_obj_set_style_bg_color(s_media_eq_bars[i], COL_TEXT_DIM, 0);
        lv_obj_set_style_border_width(s_media_eq_bars[i], 0, 0);
        lv_obj_clear_flag(s_media_eq_bars[i], LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_align(s_media_eq_bars[i], LV_ALIGN_BOTTOM_LEFT, 2 + i * 5, 0);
    }

    s_media_status = lv_label_create(art_row);
    lv_label_set_text(s_media_status, "USB Ready");
    lv_obj_set_style_max_width(s_media_status, 224, 0);
    lv_label_set_long_mode(s_media_status, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_font(s_media_status, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(s_media_status, COL_GREEN, 0);

    s_media_artist_img = lv_img_create(art_row);
    lv_obj_set_style_bg_opa(s_media_artist_img, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(s_media_artist_img, 0, 0);
    lv_obj_set_style_img_recolor(s_media_artist_img, COL_TEXT_DIM, 0);
    lv_obj_set_style_img_recolor_opa(s_media_artist_img, LV_OPA_COVER, 0);
    lv_obj_add_flag(s_media_artist_img, LV_OBJ_FLAG_HIDDEN);

    /* Fixed-size breathing cyan pulse ring (animates border_opa only, zero relayout!) */
    s_media_play_ring = lv_obj_create(s_media_grp);
    lv_obj_set_size(s_media_play_ring, 138, 138);
    lv_obj_set_style_radius(s_media_play_ring, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(s_media_play_ring, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(s_media_play_ring, 3, 0);
    lv_obj_set_style_border_color(s_media_play_ring, COL_ACCENT, 0);
    lv_obj_set_style_border_opa(s_media_play_ring, LV_OPA_20, 0);
    lv_obj_clear_flag(s_media_play_ring, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_align(s_media_play_ring, LV_ALIGN_CENTER, 0, -6);

    /* Center dynamic Play / Pause orb */
    lv_obj_t *btn_play = lv_btn_create(s_media_grp);
    lv_obj_set_size(btn_play, 114, 114);
    lv_obj_set_style_radius(btn_play, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(btn_play, COL_SURFACE, 0);
    lv_obj_set_style_border_width(btn_play, 3, 0);
    lv_obj_set_style_border_color(btn_play, COL_ACCENT, 0);
    lv_obj_align(btn_play, LV_ALIGN_CENTER, 0, -6);
    lv_obj_add_event_cb(btn_play, on_media_play_pause, LV_EVENT_CLICKED, NULL);

    s_media_play_lbl = lv_label_create(btn_play);
    lv_label_set_text(s_media_play_lbl, LV_SYMBOL_PLAY " " LV_SYMBOL_PAUSE);
    lv_obj_set_style_text_font(s_media_play_lbl, &lv_font_montserrat_28, 0);
    lv_obj_set_style_text_color(s_media_play_lbl, COL_TEXT_MAIN, 0);
    lv_obj_center(s_media_play_lbl);

    /* Bottom transport row: Prev / Mute / Next */
    lv_obj_t *btn_prev = lv_btn_create(s_media_grp);
    lv_obj_set_size(btn_prev, 64, 48);
    lv_obj_set_style_bg_color(btn_prev, COL_SURFACE, 0);
    lv_obj_set_style_border_width(btn_prev, 1, 0);
    lv_obj_set_style_border_color(btn_prev, COL_BORDER, 0);
    lv_obj_set_style_radius(btn_prev, 16, 0);
    lv_obj_align(btn_prev, LV_ALIGN_CENTER, -94, 88);
    lv_obj_add_event_cb(btn_prev, on_media_prev, LV_EVENT_CLICKED, NULL);
    lv_obj_t *lp = lv_label_create(btn_prev);
    lv_label_set_text(lp, LV_SYMBOL_PREV);
    lv_obj_center(lp);

    s_media_btn_mute = lv_btn_create(s_media_grp);
    lv_obj_set_size(s_media_btn_mute, 76, 48);
    lv_obj_set_style_bg_color(s_media_btn_mute, COL_SURFACE, 0);
    lv_obj_set_style_border_width(s_media_btn_mute, 1, 0);
    lv_obj_set_style_border_color(s_media_btn_mute, COL_BORDER, 0);
    lv_obj_set_style_radius(s_media_btn_mute, 16, 0);
    lv_obj_align(s_media_btn_mute, LV_ALIGN_CENTER, 0, 88);
    lv_obj_add_event_cb(s_media_btn_mute, on_media_mute, LV_EVENT_CLICKED, NULL);
    lv_obj_t *lm = lv_label_create(s_media_btn_mute);
    lv_label_set_text(lm, LV_SYMBOL_MUTE);
    lv_obj_center(lm);

    lv_obj_t *btn_next = lv_btn_create(s_media_grp);
    lv_obj_set_size(btn_next, 64, 48);
    lv_obj_set_style_bg_color(btn_next, COL_SURFACE, 0);
    lv_obj_set_style_border_width(btn_next, 1, 0);
    lv_obj_set_style_border_color(btn_next, COL_BORDER, 0);
    lv_obj_set_style_radius(btn_next, 16, 0);
    lv_obj_align(btn_next, LV_ALIGN_CENTER, 94, 88);
    lv_obj_add_event_cb(btn_next, on_media_next, LV_EVENT_CLICKED, NULL);
    lv_obj_t *ln = lv_label_create(btn_next);
    lv_label_set_text(ln, LV_SYMBOL_NEXT);
    lv_obj_center(ln);

    s_media_vol_lbl = lv_label_create(s_media_grp);
    lv_label_set_text(s_media_vol_lbl, "VOL 50%");
    lv_obj_set_style_text_font(s_media_vol_lbl, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(s_media_vol_lbl, COL_ACCENT, 0);
    lv_obj_set_style_text_letter_space(s_media_vol_lbl, 1, 0);
    lv_obj_align(s_media_vol_lbl, LV_ALIGN_BOTTOM_MID, 0, -48);

    lv_obj_add_flag(s_media_grp, LV_OBJ_FLAG_HIDDEN);
}

/* ---------------- Build Screen 4: Focus / Pomodoro Timer ---------------- */
static void build_focus_group(lv_obj_t *parent)
{
    s_focus_grp = lv_obj_create(parent);
    lv_obj_set_size(s_focus_grp, 480, 480);
    lv_obj_center(s_focus_grp);
    lv_obj_set_style_bg_opa(s_focus_grp, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(s_focus_grp, 0, 0);
    lv_obj_set_style_pad_all(s_focus_grp, 0, 0);
    lv_obj_clear_flag(s_focus_grp, LV_OBJ_FLAG_SCROLLABLE);

    /* Outer 360° emerald countdown arc */
    s_focus_arc = lv_arc_create(s_focus_grp);
    lv_obj_set_size(s_focus_arc, 456, 456);
    lv_obj_center(s_focus_arc);
    lv_arc_set_rotation(s_focus_arc, 270);
    lv_arc_set_bg_angles(s_focus_arc, 0, 360);
    lv_arc_set_range(s_focus_arc, 0, 1000);
    lv_arc_set_value(s_focus_arc, 1000);
    lv_obj_set_style_arc_color(s_focus_arc, COL_RING_TRACK, LV_PART_MAIN);
    lv_obj_set_style_arc_color(s_focus_arc, COL_TEAL, LV_PART_INDICATOR);
    lv_obj_set_style_arc_width(s_focus_arc, 14, LV_PART_MAIN);
    lv_obj_set_style_arc_width(s_focus_arc, 14, LV_PART_INDICATOR);
    lv_obj_remove_style(s_focus_arc, NULL, LV_PART_KNOB);
    lv_obj_clear_flag(s_focus_arc, LV_OBJ_FLAG_CLICKABLE);

    s_focus_tag = lv_label_create(s_focus_grp);
    lv_label_set_text(s_focus_tag, "FOCUS TIMER");
    lv_obj_set_style_text_font(s_focus_tag, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(s_focus_tag, COL_TEAL, 0);
    lv_obj_set_style_text_letter_space(s_focus_tag, 3, 0);
    lv_obj_align(s_focus_tag, LV_ALIGN_CENTER, 0, -76);

    /* Tapable 92 px countdown numeral -> also starts/pauses */
    s_focus_time_lbl = lv_label_create(s_focus_grp);
    lv_label_set_text(s_focus_time_lbl, "25:00");
    lv_obj_set_style_text_font(s_focus_time_lbl, &halodial_font_clock_92, 0);
    lv_obj_set_style_text_color(s_focus_time_lbl, COL_TEXT_MAIN, 0);
    lv_obj_set_style_text_letter_space(s_focus_time_lbl, 2, 0);
    lv_obj_align(s_focus_time_lbl, LV_ALIGN_CENTER, 0, -6);
    lv_obj_add_flag(s_focus_time_lbl, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(s_focus_time_lbl, on_focus_start_pause, LV_EVENT_CLICKED, NULL);

    s_focus_hint_lbl = lv_label_create(s_focus_grp);
    lv_label_set_text(s_focus_hint_lbl, "Twist knob: 1-60 min");
    lv_obj_set_style_text_font(s_focus_hint_lbl, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(s_focus_hint_lbl, COL_TEXT_DIM, 0);
    lv_obj_align(s_focus_hint_lbl, LV_ALIGN_CENTER, 0, 52);

    /* Start/Pause + Reset buttons */
    s_focus_btn_start = lv_btn_create(s_focus_grp);
    lv_obj_set_size(s_focus_btn_start, 98, 42);
    lv_obj_set_style_radius(s_focus_btn_start, 21, 0);
    lv_obj_set_style_bg_color(s_focus_btn_start, COL_TEAL, 0);
    lv_obj_align(s_focus_btn_start, LV_ALIGN_CENTER, -56, 112);
    lv_obj_add_event_cb(s_focus_btn_start, on_focus_start_pause, LV_EVENT_CLICKED, NULL);
    s_focus_start_lbl = lv_label_create(s_focus_btn_start);
    lv_label_set_text(s_focus_start_lbl, "START");
    lv_obj_set_style_text_font(s_focus_start_lbl, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(s_focus_start_lbl, lv_color_hex(0x061418), 0);
    lv_obj_center(s_focus_start_lbl);

    lv_obj_t *btn_rst = lv_btn_create(s_focus_grp);
    lv_obj_set_size(btn_rst, 98, 42);
    lv_obj_set_style_radius(btn_rst, 21, 0);
    lv_obj_set_style_bg_color(btn_rst, COL_SURFACE, 0);
    lv_obj_set_style_border_width(btn_rst, 1, 0);
    lv_obj_set_style_border_color(btn_rst, COL_BORDER, 0);
    lv_obj_align(btn_rst, LV_ALIGN_CENTER, 56, 112);
    lv_obj_add_event_cb(btn_rst, on_focus_reset, LV_EVENT_CLICKED, NULL);
    lv_obj_t *rl = lv_label_create(btn_rst);
    lv_label_set_text(rl, "RESET");
    lv_obj_set_style_text_font(rl, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(rl, COL_TEXT_DIM, 0);
    lv_obj_center(rl);

    lv_obj_add_flag(s_focus_grp, LV_OBJ_FLAG_HIDDEN);
}

/* ---------------- Build Screen 5: Settings & Quick Actions (Dial = Brightness) ---------------- */
static lv_obj_t *make_settings_tile(lv_obj_t *parent, lv_coord_t ox, lv_coord_t oy,
                                    const char *title, const char *sub, lv_color_t dot_col,
                                    lv_event_cb_t cb, lv_obj_t **out_sub)
{
    lv_obj_t *tile = lv_btn_create(parent);
    lv_obj_set_size(tile, 130, 82);
    lv_obj_set_style_radius(tile, 20, 0);
    lv_obj_set_style_bg_color(tile, COL_SURFACE, 0);
    lv_obj_set_style_border_width(tile, 1, 0);
    lv_obj_set_style_border_color(tile, COL_BORDER, 0);
    lv_obj_set_style_pad_all(tile, 0, 0);
    lv_obj_align(tile, LV_ALIGN_CENTER, ox, oy);
    lv_obj_add_event_cb(tile, cb, LV_EVENT_CLICKED, NULL);

    lv_obj_t *dot = lv_obj_create(tile);
    lv_obj_set_size(dot, 8, 8);
    lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(dot, dot_col, 0);
    lv_obj_set_style_border_width(dot, 0, 0);
    lv_obj_clear_flag(dot, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_align(dot, LV_ALIGN_TOP_MID, 0, 12);

    lv_obj_t *tl = lv_label_create(tile);
    lv_label_set_text(tl, title);
    lv_obj_set_style_text_font(tl, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(tl, COL_TEXT_MAIN, 0);
    lv_obj_align(tl, LV_ALIGN_CENTER, 0, 2);

    lv_obj_t *sl = lv_label_create(tile);
    lv_label_set_text(sl, sub);
    lv_obj_set_style_text_font(sl, &lv_font_montserrat_12, 0);
    lv_obj_set_style_text_color(sl, COL_TEXT_DIM, 0);
    lv_obj_align(sl, LV_ALIGN_BOTTOM_MID, 0, -10);
    if (out_sub) *out_sub = sl;
    return tile;
}

static void build_settings_group(lv_obj_t *parent)
{
    s_settings_grp = lv_obj_create(parent);
    lv_obj_set_size(s_settings_grp, 480, 480);
    lv_obj_center(s_settings_grp);
    lv_obj_set_style_bg_opa(s_settings_grp, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(s_settings_grp, 0, 0);
    lv_obj_set_style_pad_all(s_settings_grp, 0, 0);
    lv_obj_clear_flag(s_settings_grp, LV_OBJ_FLAG_SCROLLABLE);

    /* Outer 270° Screen Brightness arc (controlled by rotating dial on Settings) */
    s_set_bl_arc = lv_arc_create(s_settings_grp);
    lv_obj_set_size(s_set_bl_arc, 456, 456);
    lv_obj_center(s_set_bl_arc);
    lv_arc_set_rotation(s_set_bl_arc, 135);
    lv_arc_set_bg_angles(s_set_bl_arc, 0, 270);
    lv_arc_set_range(s_set_bl_arc, 5, 100);
    lv_arc_set_value(s_set_bl_arc, hal_backlight_get());
    lv_obj_set_style_arc_color(s_set_bl_arc, COL_RING_TRACK, LV_PART_MAIN);
    lv_obj_set_style_arc_color(s_set_bl_arc, COL_TEXT_MAIN, LV_PART_INDICATOR);
    lv_obj_set_style_arc_width(s_set_bl_arc, 13, LV_PART_MAIN);
    lv_obj_set_style_arc_width(s_set_bl_arc, 13, LV_PART_INDICATOR);
    lv_obj_remove_style(s_set_bl_arc, NULL, LV_PART_KNOB);
    lv_obj_clear_flag(s_set_bl_arc, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(s_set_bl_arc, on_arc_draw_notches, LV_EVENT_DRAW_POST, NULL);

    lv_obj_t *hdr = lv_label_create(s_settings_grp);
    lv_label_set_text(hdr, "SETTINGS  " LV_SYMBOL_BULLET "  BRIGHTNESS");
    lv_obj_set_style_text_font(hdr, &lv_font_montserrat_12, 0);
    lv_obj_set_style_text_color(hdr, COL_TEXT_DIM, 0);
    lv_obj_set_style_text_letter_space(hdr, 2, 0);
    lv_obj_align(hdr, LV_ALIGN_TOP_MID, 0, 80);

    /* Home Screen Mode selector pill: Photo Slideshow <-> Analog Clock */
    s_set_btn_mode = lv_btn_create(s_settings_grp);
    lv_obj_set_size(s_set_btn_mode, 224, 32);
    lv_obj_set_style_radius(s_set_btn_mode, 16, 0);
    lv_obj_set_style_bg_color(s_set_btn_mode, lv_color_hex(0x0D1B2A), 0);
    lv_obj_set_style_border_width(s_set_btn_mode, 1, 0);
    lv_obj_set_style_border_color(s_set_btn_mode, COL_ACCENT, 0);
    lv_obj_set_style_pad_all(s_set_btn_mode, 0, 0);
    lv_obj_align(s_set_btn_mode, LV_ALIGN_TOP_MID, 0, 108);
    lv_obj_add_event_cb(s_set_btn_mode, on_set_home_mode, LV_EVENT_CLICKED, NULL);

    s_set_lbl_mode = lv_label_create(s_set_btn_mode);
    lv_label_set_text(s_set_lbl_mode, "HOME: PHOTO SLIDESHOW");
    lv_obj_set_style_text_font(s_set_lbl_mode, &lv_font_montserrat_12, 0);
    lv_obj_set_style_text_color(s_set_lbl_mode, COL_ACCENT, 0);
    lv_obj_set_style_text_letter_space(s_set_lbl_mode, 1, 0);
    lv_obj_center(s_set_lbl_mode);

    /* 4 Quick Action Tiles */
    make_settings_tile(s_settings_grp, -76, -42, "Sleep Now", "Screen off", COL_TEXT_DIM, on_set_sleep_now, NULL);
    s_set_tile_ao = make_settings_tile(s_settings_grp, 76, -42, "Always On", "Currently OFF", COL_ACCENT, on_set_always_on, &s_set_sub_ao);
    s_set_tile_np = make_settings_tile(s_settings_grp, -76, 66, "Home Media", "Now Playing: ON", COL_ACCENT, on_set_home_np, &s_set_sub_np);
    make_settings_tile(s_settings_grp, 76, 66, "Web QR", "Offline", COL_TEAL, on_set_web_qr, &s_set_sub_qr);

    /* Center live Brightness Orb */
    lv_obj_t *bl_orb = lv_obj_create(s_settings_grp);
    lv_obj_set_size(bl_orb, 68, 68);
    lv_obj_set_style_radius(bl_orb, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(bl_orb, lv_color_hex(0x0C111A), 0);
    lv_obj_set_style_border_width(bl_orb, 2, 0);
    lv_obj_set_style_border_color(bl_orb, COL_TEXT_MAIN, 0);
    lv_obj_set_style_pad_all(bl_orb, 0, 0);
    lv_obj_clear_flag(bl_orb, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_align(bl_orb, LV_ALIGN_CENTER, 0, 12);

    s_set_bl_val_lbl = lv_label_create(bl_orb);
    lv_label_set_text(s_set_bl_val_lbl, "80%");
    lv_obj_set_style_text_font(s_set_bl_val_lbl, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(s_set_bl_val_lbl, COL_TEXT_MAIN, 0);
    lv_obj_align(s_set_bl_val_lbl, LV_ALIGN_CENTER, 0, -7);

    lv_obj_t *bl_sub = lv_label_create(bl_orb);
    lv_label_set_text(bl_sub, "BRIGHT");
    lv_obj_set_style_text_font(bl_sub, &lv_font_montserrat_12, 0);
    lv_obj_set_style_text_color(bl_sub, COL_TEXT_DIM, 0);
    lv_obj_align(bl_sub, LV_ALIGN_CENTER, 0, 13);

    /* Bottom 2-tap-confirmed Wi-Fi Setup pill */
    s_set_btn_wifi = lv_btn_create(s_settings_grp);
    lv_obj_set_size(s_set_btn_wifi, LV_SIZE_CONTENT, 30);
    lv_obj_set_style_min_width(s_set_btn_wifi, 124, 0);
    lv_obj_set_style_radius(s_set_btn_wifi, 15, 0);
    lv_obj_set_style_bg_color(s_set_btn_wifi, lv_color_hex(0x241A10), 0);
    lv_obj_set_style_border_width(s_set_btn_wifi, 1, 0);
    lv_obj_set_style_border_color(s_set_btn_wifi, COL_AMBER, 0);
    lv_obj_set_style_pad_hor(s_set_btn_wifi, 16, 0);
    lv_obj_align(s_set_btn_wifi, LV_ALIGN_BOTTOM_MID, 0, -40);
    lv_obj_add_event_cb(s_set_btn_wifi, on_set_wifi_setup, LV_EVENT_CLICKED, NULL);

    s_set_lbl_wifi = lv_label_create(s_set_btn_wifi);
    lv_label_set_text(s_set_lbl_wifi, "WI-FI SETUP");
    lv_obj_set_style_text_font(s_set_lbl_wifi, &lv_font_montserrat_12, 0);
    lv_obj_set_style_text_color(s_set_lbl_wifi, COL_AMBER, 0);
    lv_obj_set_style_text_letter_space(s_set_lbl_wifi, 1, 0);
    lv_obj_center(s_set_lbl_wifi);

    lv_obj_add_flag(s_settings_grp, LV_OBJ_FLAG_HIDDEN);
}

/* ---------------- Build Global Overlays: Transient Volume HUD & Web QR Popup ---------------- */
static void build_global_overlays(lv_obj_t *scr)
{
    /* 1. Transient Full-Focus Volume HUD (opaque inner backdrop reduces fast-spin redraws!) */
    s_vol_hud_grp = lv_obj_create(scr);
    lv_obj_set_size(s_vol_hud_grp, 480, 480);
    lv_obj_center(s_vol_hud_grp);
    lv_obj_set_style_bg_color(s_vol_hud_grp, COL_BG_DEEP, 0);
    lv_obj_set_style_bg_opa(s_vol_hud_grp, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(s_vol_hud_grp, 0, 0);
    lv_obj_set_style_pad_all(s_vol_hud_grp, 0, 0);
    lv_obj_clear_flag(s_vol_hud_grp, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(s_vol_hud_grp, on_vol_hud_tap, LV_EVENT_CLICKED, NULL);

    s_vol_hud_arc = lv_arc_create(s_vol_hud_grp);
    lv_obj_set_size(s_vol_hud_arc, 456, 456);
    lv_obj_center(s_vol_hud_arc);
    lv_arc_set_rotation(s_vol_hud_arc, 135);
    lv_arc_set_bg_angles(s_vol_hud_arc, 0, 270);
    lv_arc_set_range(s_vol_hud_arc, 0, 100);
    lv_arc_set_value(s_vol_hud_arc, 50);
    lv_obj_set_style_arc_color(s_vol_hud_arc, COL_RING_TRACK, LV_PART_MAIN);
    lv_obj_set_style_arc_color(s_vol_hud_arc, COL_ACCENT, LV_PART_INDICATOR);
    lv_obj_set_style_arc_width(s_vol_hud_arc, 18, LV_PART_MAIN);
    lv_obj_set_style_arc_width(s_vol_hud_arc, 18, LV_PART_INDICATOR);
    lv_obj_remove_style(s_vol_hud_arc, NULL, LV_PART_KNOB);
    lv_obj_clear_flag(s_vol_hud_arc, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(s_vol_hud_arc, on_arc_draw_notches, LV_EVENT_DRAW_POST, NULL);

    lv_obj_t *vl = lv_label_create(s_vol_hud_grp);
    lv_label_set_text(vl, "MASTER VOLUME");
    lv_obj_set_style_text_font(vl, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(vl, COL_ACCENT, 0);
    lv_obj_set_style_text_letter_space(vl, 3, 0);
    lv_obj_align(vl, LV_ALIGN_CENTER, 0, -82);

    s_vol_hud_val = lv_label_create(s_vol_hud_grp);
    lv_label_set_text(s_vol_hud_val, "50%");
    lv_obj_set_style_text_font(s_vol_hud_val, &halodial_font_clock_92, 0);
    lv_obj_set_style_text_color(s_vol_hud_val, COL_TEXT_MAIN, 0);
    lv_obj_align(s_vol_hud_val, LV_ALIGN_CENTER, 0, 2);

    s_vol_hud_sub = lv_label_create(s_vol_hud_grp);
    lv_label_set_text(s_vol_hud_sub, "USB HID Audio");
    lv_obj_set_style_text_font(s_vol_hud_sub, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(s_vol_hud_sub, COL_TEXT_DIM, 0);
    lv_obj_align(s_vol_hud_sub, LV_ALIGN_CENTER, 0, 86);
    lv_obj_add_flag(s_vol_hud_grp, LV_OBJ_FLAG_HIDDEN);

    /* 2. Instant Web QR Popup (full circular opaque modal; QR canvas created lazily) */
    s_qr_popup = lv_obj_create(scr);
    lv_obj_set_size(s_qr_popup, 480, 480);
    lv_obj_center(s_qr_popup);
    lv_obj_set_style_bg_color(s_qr_popup, lv_color_hex(0x090D14), 0);
    lv_obj_set_style_bg_opa(s_qr_popup, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(s_qr_popup, 0, 0);
    lv_obj_set_style_pad_all(s_qr_popup, 0, 0);
    lv_obj_clear_flag(s_qr_popup, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *qring = lv_arc_create(s_qr_popup);
    lv_obj_set_size(qring, 456, 456);
    lv_obj_center(qring);
    lv_arc_set_bg_angles(qring, 0, 360);
    lv_arc_set_angles(qring, 0, 360);
    lv_obj_set_style_arc_color(qring, COL_BORDER, LV_PART_MAIN);
    lv_obj_set_style_arc_width(qring, 3, LV_PART_MAIN);
    lv_obj_set_style_arc_width(qring, 0, LV_PART_INDICATOR);
    lv_obj_remove_style(qring, NULL, LV_PART_KNOB);
    lv_obj_clear_flag(qring, LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t *qt = lv_label_create(s_qr_popup);
    lv_label_set_text(qt, "HaloDial Web");
    lv_obj_set_style_text_font(qt, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(qt, COL_TEXT_MAIN, 0);
    lv_obj_align(qt, LV_ALIGN_TOP_MID, 0, 56);

    s_qr_box = lv_obj_create(s_qr_popup);
    lv_obj_set_size(s_qr_box, 168, 168);
    lv_obj_set_style_radius(s_qr_box, 16, 0);
    lv_obj_set_style_bg_color(s_qr_box, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_style_border_width(s_qr_box, 0, 0);
    lv_obj_set_style_pad_all(s_qr_box, 10, 0); /* 10 px white quiet zone for fast phone scan */
    lv_obj_clear_flag(s_qr_box, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_align(s_qr_box, LV_ALIGN_CENTER, 0, -14);

    s_qr_url_lbl = lv_label_create(s_qr_popup);
    lv_label_set_text(s_qr_url_lbl, "");
    lv_obj_set_style_text_align(s_qr_url_lbl, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(s_qr_url_lbl, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(s_qr_url_lbl, COL_ACCENT, 0);
    lv_obj_align(s_qr_url_lbl, LV_ALIGN_CENTER, 0, 104);

    lv_obj_t *qclose = lv_btn_create(s_qr_popup);
    lv_obj_set_size(qclose, 114, 36);
    lv_obj_set_style_radius(qclose, 18, 0);
    lv_obj_set_style_bg_color(qclose, COL_ACCENT, 0);
    lv_obj_align(qclose, LV_ALIGN_BOTTOM_MID, 0, -44);
    lv_obj_add_event_cb(qclose, on_qr_close, LV_EVENT_CLICKED, NULL);
    lv_obj_t *ql = lv_label_create(qclose);
    lv_label_set_text(ql, "CLOSE");
    lv_obj_set_style_text_font(ql, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(ql, lv_color_hex(0x06121C), 0);
    lv_obj_set_style_text_letter_space(ql, 2, 0);
    lv_obj_center(ql);

    lv_obj_add_flag(s_qr_popup, LV_OBJ_FLAG_HIDDEN);
}

/* ---------------- Public API ---------------- */
void halodial_ui_init(void)
{
    init_arc_notches();
    init_analog_markers();

    lv_obj_t *scr = lv_scr_act();
    lv_obj_set_style_bg_color(scr, COL_BG, 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    lv_obj_clear_flag(scr, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(scr, on_screen_gesture, LV_EVENT_GESTURE, NULL);

    build_home_group(scr);
    build_light_group(scr);
    build_media_group(scr);
    build_focus_group(scr);
    build_settings_group(scr);

    /* Top mode pills (tappable zone to cycle screens) */
    lv_obj_t *pill_zone = lv_obj_create(scr);
    lv_obj_set_size(pill_zone, 160, 44);
    lv_obj_set_style_bg_opa(pill_zone, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(pill_zone, 0, 0);
    lv_obj_align(pill_zone, LV_ALIGN_TOP_MID, 0, 24);
    lv_obj_add_event_cb(pill_zone, on_pill_zone_click, LV_EVENT_CLICKED, NULL);

    for (int i = 0; i < HALODIAL_SCREEN_COUNT; i++) {
        s_pills[i] = lv_obj_create(scr);
        lv_obj_set_size(s_pills[i], i == 0 ? 20 : 7, 7);
        lv_obj_set_style_radius(s_pills[i], LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_border_width(s_pills[i], 0, 0);
        lv_obj_clear_flag(s_pills[i], LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    }

    /* Tiny Wi-Fi status dot */
    s_dot_wifi = lv_obj_create(scr);
    lv_obj_set_size(s_dot_wifi, 7, 7);
    lv_obj_set_style_radius(s_dot_wifi, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_border_width(s_dot_wifi, 0, 0);
    lv_obj_set_style_bg_color(s_dot_wifi, COL_AMBER, 0);
    lv_obj_align(s_dot_wifi, LV_ALIGN_TOP_MID, 0, 60);
    lv_obj_clear_flag(s_dot_wifi, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);

    build_global_overlays(scr);

    update_pills();
    apply_home_mode(hal_get_home_analog(), false);
    refresh_settings_tiles(NULL);
    update_focus_visual(true);
}

void halodial_ui_set_screen(halodial_screen_t screen)
{
    if (screen >= HALODIAL_SCREEN_COUNT) screen = HALODIAL_SCREEN_HOME;
    hide_vol_hud();
    close_qr_popup();

    if (s_screen != HALODIAL_SCREEN_SETTINGS && screen == HALODIAL_SCREEN_SETTINGS) {
        s_prev_screen = s_screen;
    }
    s_screen = screen;

    lv_obj_t *groups[HALODIAL_SCREEN_COUNT] = {
        s_home_grp, s_light_grp, s_media_grp, s_focus_grp, s_settings_grp
    };
    for (int i = 0; i < HALODIAL_SCREEN_COUNT; i++) {
        if (!groups[i]) continue;
        if (i == (int)s_screen) {
            lv_obj_clear_flag(groups[i], LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(groups[i], LV_OBJ_FLAG_HIDDEN);
        }
    }

    /* Show tiny Wi-Fi dot on Home only to keep other screens ultra-clean */
    if (s_dot_wifi) {
        if (s_screen == HALODIAL_SCREEN_HOME) {
            lv_obj_clear_flag(s_dot_wifi, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(s_dot_wifi, LV_OBJ_FLAG_HIDDEN);
        }
    }

    if (s_screen == HALODIAL_SCREEN_LIGHT) {
        /* Immediately poll live WiZ status on LAN (~5-30 ms) and paint latest state */
        s_last_wiz_poll_ms = now_ms();
        halodial_wiz_request_sync();
        refresh_light_ui();
    } else if (s_screen == HALODIAL_SCREEN_SETTINGS) {
        refresh_settings_tiles(NULL);
    }
    update_pills();
}

halodial_screen_t halodial_ui_get_screen(void)
{
    return s_screen;
}

void halodial_ui_next_screen(void)
{
    halodial_ui_set_screen((halodial_screen_t)(((int)s_screen + 1) % HALODIAL_SCREEN_COUNT));
}

void halodial_ui_prev_screen(void)
{
    halodial_ui_set_screen((halodial_screen_t)(((int)s_screen + HALODIAL_SCREEN_COUNT - 1) % HALODIAL_SCREEN_COUNT));
}

void halodial_ui_toggle_settings(void)
{
    if (s_screen == HALODIAL_SCREEN_SETTINGS) {
        halodial_ui_set_screen(s_prev_screen);
    } else {
        halodial_ui_set_screen(HALODIAL_SCREEN_SETTINGS);
    }
}

void halodial_ui_on_encoder(int32_t delta)
{
    if (delta == 0) return;

    /* Dismiss QR popup if user starts turning knob */
    if (s_qr_popup && !lv_obj_has_flag(s_qr_popup, LV_OBJ_FLAG_HIDDEN)) {
        close_qr_popup();
    }

    switch (s_screen) {
        case HALODIAL_SCREEN_HOME:
        case HALODIAL_SCREEN_MEDIA:
            /* Both Home and Media dial control Master Volume + transient HUD */
            apply_volume_delta(delta);
            break;

        case HALODIAL_SCREEN_LIGHT: {
            halodial_wiz_bulb_t b;
            if (halodial_wiz_get_bulb(s_active_bulb, &b)) {
                int next = (int)b.dimming + (int)(delta * 5);
                if (next < 10) next = 10;
                if (next > 100) next = 100;
                halodial_wiz_set_dimming(s_active_bulb, (uint8_t)next);
                lv_arc_set_value(s_light_arc, next);
                char buf[16];
                snprintf(buf, sizeof(buf), "%d%%", next);
                label_set_if_changed(s_light_pct_lbl, buf);
                label_set_if_changed(s_light_state_lbl, "ON");
                lv_obj_set_style_text_color(s_light_state_lbl, COL_GREEN, 0);
                s_last_touch_ctrl_ms = now_ms();
            }
            break;
        }

        case HALODIAL_SCREEN_FOCUS:
            if (!s_focus_running) {
                s_focus_set_min += (int)delta;
                if (s_focus_set_min < 1) s_focus_set_min = 1;
                if (s_focus_set_min > 60) s_focus_set_min = 60;
                s_focus_rem_sec = s_focus_set_min * 60;
                s_focus_done = false;
                update_focus_visual(true);
            }
            break;

        case HALODIAL_SCREEN_SETTINGS: {
            /* Settings screen dial controls Screen Brightness (5-100%, gamma LEDC) */
            int next = (int)hal_backlight_get() + (int)(delta * 5);
            if (next < 5) next = 5;
            if (next > 100) next = 100;
            hal_backlight_set((uint8_t)next);
            refresh_settings_tiles(NULL);
            break;
        }

        default:
            break;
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

    /* Update Settings screen tiles only when visible (avoid hidden style work during Home animation) */
    if (s_screen == HALODIAL_SCREEN_SETTINGS) {
        refresh_settings_tiles(net->wifi_connected ? net->ip : "");
    }

    /* Update Home screen */
    if (net->portal_active) {
        if (!s_portal_was_active) {
            s_portal_was_active = true;
#if LV_USE_QRCODE
            if (!s_setup_qr && s_setup_qr_box) {
                static const char wifi_qr[] = "WIFI:T:nopass;S:HaloDial-Setup;;";
                s_setup_qr = lv_qrcode_create(s_setup_qr_box, 128, lv_color_hex(0x0B0F17), lv_color_hex(0xFFFFFF));
                if (s_setup_qr) {
                    lv_qrcode_update(s_setup_qr, wifi_qr, sizeof(wifi_qr) - 1);
                    lv_obj_center(s_setup_qr);
                }
            }
#endif
        }
        lv_obj_clear_flag(s_setup_card, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_lbl_time, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_lbl_date, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_wx_pill, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_home_np_pill, LV_OBJ_FLAG_HIDDEN);
        apply_home_mode(hal_get_home_analog(), true);
        s_applied_home_analog = -1;
    } else {
        if (s_portal_was_active) {
            s_portal_was_active = false;
            if (s_setup_qr) {
                lv_obj_del(s_setup_qr);
                s_setup_qr = NULL;
            }
        }
        bool analog = hal_get_home_analog();
        lv_obj_add_flag(s_setup_card, LV_OBJ_FLAG_HIDDEN);
        lv_obj_clear_flag(s_lbl_date, LV_OBJ_FLAG_HIDDEN);
        lv_obj_clear_flag(s_wx_pill, LV_OBJ_FLAG_HIDDEN);
        if (s_applied_home_analog != (analog ? 1 : 0)) {
            apply_home_mode(analog, false);
        }

        /* Update pre-vignetted Home photo only when generation changes */
        uint32_t pgen = halodial_photos_get_generation();
        if (pgen != s_last_photo_gen) {
            s_last_photo_gen = pgen;
            const lv_img_dsc_t *img = halodial_photos_get_current_img();
            if (img) {
                lv_img_set_src(s_bg_photo, img);
                if (!analog) {
                    lv_obj_clear_flag(s_bg_photo, LV_OBJ_FLAG_HIDDEN);
                    lv_obj_invalidate(s_bg_photo);
                }
            } else {
                lv_obj_add_flag(s_bg_photo, LV_OBJ_FLAG_HIDDEN);
            }
        }

        bool is_night = false;
        s_home_time_synced = net->time_synced;
        if (net->time_synced) {
            time_t now = time(NULL);
            struct tm ti;
            localtime_r(&now, &ti);
            is_night = (ti.tm_hour < 6 || ti.tm_hour >= 19);

            char tbuf[16];
            snprintf(tbuf, sizeof(tbuf), "%02d:%02d", ti.tm_hour, ti.tm_min);
            label_set_if_changed(s_lbl_time, tbuf);

            char dbuf[36];
            strftime(dbuf, sizeof(dbuf), "%a  " LV_SYMBOL_BULLET "  %d %b", &ti);
            for (size_t i = 0; dbuf[i]; i++) {
                if ((unsigned char)dbuf[i] < 0x80) {
                    dbuf[i] = (char)toupper((unsigned char)dbuf[i]);
                }
            }
            label_set_if_changed(s_lbl_date, dbuf);
        } else {
            label_set_if_changed(s_lbl_time, "--:--");
            label_set_if_changed(s_lbl_date, net->wifi_connected ? "SYNCING TIME..." : "OFFLINE");
        }

        /* Weather complication pill */
        if (wx->valid) {
            const lv_img_dsc_t *wicon = halodial_weather_icon_for_wmo(wx->weather_code, is_night);
            lv_color_t wcol = wx->stale ? COL_AMBER : halodial_weather_color_for_wmo(wx->weather_code, is_night);
            if (lv_img_get_src(s_wx_icon) != wicon) {
                lv_img_set_src(s_wx_icon, wicon);
            }
            lv_obj_set_style_img_recolor(s_wx_icon, wcol, 0);
            lv_obj_set_style_border_color(s_wx_pill, wcol, 0);

            char wbuf[160];
            if (net->city[0]) {
                snprintf(wbuf, sizeof(wbuf), "%.0f°C  " LV_SYMBOL_BULLET "  %.31s  " LV_SYMBOL_BULLET "  %.47s%s",
                         wx->temp_c, wx->condition, net->city, wx->stale ? " (cached)" : "");
            } else {
                snprintf(wbuf, sizeof(wbuf), "%.0f°C  " LV_SYMBOL_BULLET "  %.31s%s",
                         wx->temp_c, wx->condition, wx->stale ? " (cached)" : "");
            }
            label_set_if_changed(s_wx_lbl, wbuf);
        } else {
            lv_obj_set_style_img_recolor(s_wx_icon, COL_TEXT_DIM, 0);
            lv_obj_set_style_border_color(s_wx_pill, COL_BORDER, 0);
            label_set_if_changed(s_wx_lbl, net->wifi_connected ? "Fetching weather..." : "No cached weather");
        }
    }

    /* Update Light screen only when visible (avoid hidden WiZ/LVGL work during Home animation) */
    if (s_screen == HALODIAL_SCREEN_LIGHT) {
        refresh_light_ui();
    }
}

static void refresh_light_ui(void)
{
    if (!s_light_grp) return;

    int cnt = halodial_wiz_get_count();
    if (cnt <= 0) {
        label_set_if_changed(s_light_name, "No lights");
        lv_obj_clear_flag(s_light_empty_lbl, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_light_aura_outer, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_light_aura_inner, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_light_colorwheel, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_light_tw_slider, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_light_tw_lbl, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_light_btn_pwr, LV_OBJ_FLAG_HIDDEN);
        for (int i = 0; i < 4; i++) lv_obj_add_flag(s_light_presets[i], LV_OBJ_FLAG_HIDDEN);
        return;
    }

    if (s_active_bulb >= cnt) s_active_bulb = 0;
    halodial_wiz_bulb_t b;
    if (!halodial_wiz_get_bulb(s_active_bulb, &b)) return;

    lv_obj_add_flag(s_light_empty_lbl, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(s_light_btn_pwr, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(s_light_aura_outer, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(s_light_aura_inner, LV_OBJ_FLAG_HIDDEN);
    for (int i = 0; i < 4; i++) lv_obj_clear_flag(s_light_presets[i], LV_OBJ_FLAG_HIDDEN);
    label_set_if_changed(s_light_name, b.name);

    int k_clamped = (int)b.temp_k;
    if (k_clamped < 2200) k_clamped = 2200;
    if (k_clamped > 6500) k_clamped = 6500;
    lv_color_t accent = b.is_rgb
        ? lv_color_make(b.r, b.g, b.b)
        : lv_color_mix(COL_COOL, COL_WARM, (uint8_t)((k_clamped - 2200) * 255 / (6500 - 2200)));
    if (!b.state) {
        accent = COL_RING_TRACK;
    }

    lv_obj_set_style_arc_color(s_light_arc, accent, LV_PART_INDICATOR);
    lv_obj_set_style_border_color(s_light_btn_pwr, b.state ? accent : COL_TEXT_DIM, 0);

    /* Scale Ambient Aura intensity gently with dimming (0 when OFF) */
    lv_opa_t opa_out = b.state ? (lv_opa_t)(12 + (b.dimming * 28 / 100)) : LV_OPA_TRANSP;
    lv_opa_t opa_in  = b.state ? (lv_opa_t)(22 + (b.dimming * 42 / 100)) : LV_OPA_TRANSP;
    lv_obj_set_style_bg_color(s_light_aura_outer, accent, 0);
    lv_obj_set_style_bg_opa(s_light_aura_outer, opa_out, 0);
    lv_obj_set_style_bg_color(s_light_aura_inner, accent, 0);
    lv_obj_set_style_bg_opa(s_light_aura_inner, opa_in, 0);

    bool user_dragging = (now_ms() - s_last_touch_ctrl_ms) < 500;

    if (!user_dragging) {
        lv_arc_set_value(s_light_arc, b.dimming);
        char dbuf[16];
        snprintf(dbuf, sizeof(dbuf), "%u%%", (unsigned)b.dimming);
        label_set_if_changed(s_light_pct_lbl, dbuf);
        label_set_if_changed(s_light_state_lbl, b.state ? "ON" : "OFF");
        lv_obj_set_style_text_color(s_light_state_lbl, b.state ? COL_GREEN : COL_TEXT_DIM, 0);
    }

    if (b.is_rgb) {
        lv_obj_clear_flag(s_light_colorwheel, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_light_tw_slider, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_light_tw_lbl, LV_OBJ_FLAG_HIDDEN);
        lv_obj_align(s_light_btn_pwr, LV_ALIGN_CENTER, 0, -14);
        lv_obj_align(s_light_aura_outer, LV_ALIGN_CENTER, 0, -14);
        lv_obj_align(s_light_aura_inner, LV_ALIGN_CENTER, 0, -14);
        if (!user_dragging) {
            lv_colorwheel_set_rgb(s_light_colorwheel, lv_color_make(b.r, b.g, b.b));
        }
    } else {
        lv_obj_add_flag(s_light_colorwheel, LV_OBJ_FLAG_HIDDEN);
        lv_obj_clear_flag(s_light_tw_slider, LV_OBJ_FLAG_HIDDEN);
        lv_obj_clear_flag(s_light_tw_lbl, LV_OBJ_FLAG_HIDDEN);
        lv_obj_align(s_light_btn_pwr, LV_ALIGN_CENTER, 0, -24);
        lv_obj_align(s_light_aura_outer, LV_ALIGN_CENTER, 0, -24);
        lv_obj_align(s_light_aura_inner, LV_ALIGN_CENTER, 0, -24);
        if (!user_dragging) {
            lv_slider_set_value(s_light_tw_slider, k_clamped, LV_ANIM_OFF);
        }
        char kbuf[32];
        const char *tone = (k_clamped <= 3200) ? "WARM" : (k_clamped >= 4800 ? "COOL" : "NEUTRAL");
        snprintf(kbuf, sizeof(kbuf), "%u K  " LV_SYMBOL_BULLET "  %s", (unsigned)k_clamped, tone);
        label_set_if_changed(s_light_tw_lbl, kbuf);
    }
    style_light_presets();
}

static void sync_native_img_widget(lv_obj_t *img_obj, lv_obj_t *lbl_obj,
                                   halodial_media_img_slot_t slot, bool allow)
{
    const lv_img_dsc_t *dsc = allow ? halodial_hid_sync_media_img(slot) : NULL;
    if (dsc) {
        lv_img_cache_invalidate_src(dsc);
        lv_img_set_src(img_obj, dsc);
        lv_obj_clear_flag(img_obj, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(lbl_obj, LV_OBJ_FLAG_HIDDEN);
        lv_obj_invalidate(img_obj);
    } else {
        lv_obj_add_flag(img_obj, LV_OBJ_FLAG_HIDDEN);
        lv_obj_clear_flag(lbl_obj, LV_OBJ_FLAG_HIDDEN);
    }
}

/* ---------------- 10 ms Fast Tick: CDC Media/Vol, Home NP, EQ/Pulse, Focus Timer ---------------- */
static void update_media_fast(void)
{
    if (!s_media_title || !s_media_status || !s_media_arc) return;

    int64_t t = now_ms();
    bool usb_ok = halodial_hid_is_mounted();
    static halodial_media_info_t mi;
    halodial_hid_get_media_info(&mi);

    bool has_new_pkt = (mi.seq != s_last_media_seq);
    bool has_new_img = (mi.img_seq != s_last_media_img_seq);
    bool usb_changed = (!s_media_ui_inited || usb_ok != s_shown_media_usb);
    bool hnp_cfg = hal_get_home_now_playing();
    bool hnp_cfg_changed = (hnp_cfg != s_last_home_np_cfg);
    static bool s_last_portal_seen = false;
    bool portal_changed = (s_portal_was_active != s_last_portal_seen);

    if (has_new_pkt || has_new_img || usb_changed || hnp_cfg_changed || portal_changed) {
        bool valid_track = (usb_ok && mi.valid && mi.title[0] != '\0');
        const char *want_title = valid_track ? mi.title : "Media & Volume";
        const char *want_status = valid_track
            ? (mi.artist[0] ? mi.artist : (mi.playing ? "Playing" : "Paused"))
            : (usb_ok ? "USB HID Ready" : "No USB Host");
        lv_color_t want_col = valid_track ? COL_TEXT_DIM : (usb_ok ? COL_GREEN : COL_AMBER);

        label_set_if_changed(s_media_title, want_title);
        label_set_if_changed(s_media_status, want_status);
        lv_obj_set_style_text_color(s_media_status, want_col, 0);

        /* Dynamic Play/Pause orb icon */
        if (valid_track) {
            s_media_playing_opt = mi.playing;
            label_set_if_changed(s_media_play_lbl, mi.playing ? LV_SYMBOL_PAUSE : LV_SYMBOL_PLAY);
        } else {
            label_set_if_changed(s_media_play_lbl, LV_SYMBOL_PLAY " " LV_SYMBOL_PAUSE);
        }

        /* Home Now Playing pill (shown only when enabled + actively playing + not in portal) */
        bool show_home_np = (hnp_cfg && valid_track && mi.playing && !s_portal_was_active);
        if (show_home_np) {
            label_set_if_changed(s_home_np_title, mi.title);
            label_set_if_changed(s_home_np_artist, mi.artist[0] ? mi.artist : "Playing");
            lv_obj_clear_flag(s_home_np_pill, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(s_home_np_pill, LV_OBJ_FLAG_HIDDEN);
        }

        /* Sync double-buffered native-script 4-bpp image strips (Malayalam, Hindi, CJK, Arabic...) */
        if (has_new_img || usb_changed) {
            sync_native_img_widget(s_media_title_img, s_media_title, HALODIAL_MEDIA_IMG_TITLE, valid_track);
            sync_native_img_widget(s_media_artist_img, s_media_status, HALODIAL_MEDIA_IMG_ARTIST, valid_track && mi.artist[0] != '\0');
            sync_native_img_widget(s_home_np_title_img, s_home_np_title, HALODIAL_MEDIA_IMG_HOME_TITLE, valid_track);
            sync_native_img_widget(s_home_np_artist_img, s_home_np_artist, HALODIAL_MEDIA_IMG_HOME_ARTIST, valid_track && mi.artist[0] != '\0');
            s_last_media_img_seq = mi.img_seq;
        }

        s_shown_media_usb = usb_ok;
        s_shown_media_valid = valid_track;
        s_shown_media_playing = (valid_track && mi.playing);
        s_last_home_np_cfg = hnp_cfg;
        s_last_portal_seen = s_portal_was_active;
    }

    /* Event-driven volume sync with 350 ms dial turn-settle guard */
    bool user_turning = ((t - s_last_media_input_ms) < 350);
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
            label_set_if_changed(s_media_vol_lbl, vbuf);
            lv_obj_set_style_border_width(s_media_btn_mute, s_media_muted ? 2 : 1, 0);
            lv_obj_set_style_border_color(s_media_btn_mute, s_media_muted ? COL_AMBER : COL_BORDER, 0);

            /* If transient Volume HUD is currently visible, update numeral seamlessly without extending timeout */
            if (s_vol_hud_hide_ms > 0) {
                update_vol_hud_visual();
            }
            s_last_media_seq = mi.seq;
            s_media_pending_sync = false;
        }
    } else if (has_new_pkt) {
        s_last_media_seq = mi.seq;
    }
    s_media_ui_inited = true;

    /* Auto-dismiss transient Volume HUD after 1.2 s */
    if (s_vol_hud_hide_ms > 0 && t >= s_vol_hud_hide_ms) {
        hide_vol_hud();
    }

    /* Lightweight 7 Hz Mini EQ & ~12 Hz Breathing Cyan Halo (STRICTLY gated on active screen & awake!) */
    bool awake = !hal_is_sleeping();
    bool eq_active_media = (awake && s_screen == HALODIAL_SCREEN_MEDIA && s_shown_media_playing && s_vol_hud_hide_ms == 0);
    bool eq_active_home  = (awake && s_screen == HALODIAL_SCREEN_HOME && s_shown_media_playing && hnp_cfg && !s_portal_was_active && s_vol_hud_hide_ms == 0);

    if ((eq_active_media || eq_active_home) && (t - s_last_eq_step_ms) >= 140) {
        s_last_eq_step_ms = t;
        s_eq_phase = (uint8_t)((s_eq_phase + 1) & 7);
        static const uint8_t eq_pat[8][3] = {
            { 6, 13, 8 }, { 10, 9, 14 }, { 14, 6, 9 }, { 8, 14, 6 },
            { 5, 11, 13 }, { 12, 8, 6 }, { 9, 14, 10 }, { 13, 7, 11 },
        };
        if (eq_active_media) {
            for (int i = 0; i < 3; i++) {
                lv_obj_set_height(s_media_eq_bars[i], eq_pat[s_eq_phase][i]);
                lv_obj_set_style_bg_color(s_media_eq_bars[i], COL_ACCENT, 0);
            }
        }
        if (eq_active_home) {
            for (int i = 0; i < 3; i++) {
                lv_obj_set_height(s_home_eq_bars[i], eq_pat[s_eq_phase][i]);
            }
        }
    } else if (!s_shown_media_playing && s_screen == HALODIAL_SCREEN_MEDIA) {
        for (int i = 0; i < 3; i++) {
            if (lv_obj_get_height(s_media_eq_bars[i]) != 4) {
                lv_obj_set_height(s_media_eq_bars[i], 4);
                lv_obj_set_style_bg_color(s_media_eq_bars[i], COL_TEXT_DIM, 0);
            }
        }
    }

    if (eq_active_media && (t - s_last_pulse_ms) >= 80) {
        s_last_pulse_ms = t;
        float phase = (float)(t % 2400) / 2400.0f;
        float s_val = 0.5f - 0.5f * cosf(phase * 6.2831853f);
        lv_opa_t opa = (lv_opa_t)(LV_OPA_20 + (int)(s_val * 145.0f));
        lv_obj_set_style_border_opa(s_media_play_ring, opa, 0);
    } else if (!eq_active_media && s_media_play_ring) {
        if (lv_obj_get_style_border_opa(s_media_play_ring, 0) != LV_OPA_10) {
            lv_obj_set_style_border_opa(s_media_play_ring, LV_OPA_10, 0);
        }
    }
}

static void update_focus_tick(void)
{
    if (!s_focus_running) return;
    int64_t left_us = s_focus_end_us - esp_timer_get_time();
    if (left_us <= 0) {
        s_focus_running = false;
        s_focus_done = true;
        s_focus_rem_sec = 0;
        halodial_ui_set_screen(HALODIAL_SCREEN_FOCUS);
        update_focus_visual(true);
        hal_pulse_backlight(3); /* Wakes screen if asleep + 3 gentle LEDC pulses! */
    } else {
        int sec = (int)((left_us + 999999LL) / 1000000LL);
        if (sec != s_focus_rem_sec) {
            s_focus_rem_sec = sec;
            update_focus_visual(false);
        }
    }
}

static void update_analog_tick(void)
{
    if (!s_analog_face) return;
    if (hal_is_sleeping() || s_screen != HALODIAL_SCREEN_HOME ||
        !hal_get_home_analog() || s_portal_was_active || s_vol_hud_hide_ms > 0) {
        return;
    }

    int64_t t = now_ms();
    if ((t - s_last_analog_ms) < 16) return; /* Liquid 60 FPS lockstep with LV_DISP_DEF_REFR_PERIOD=16 */
    s_last_analog_ms = t;

    float new_sec_f;
    int hand_bucket;
    if (s_home_time_synced) {
        struct timeval tv;
        gettimeofday(&tv, NULL);
        struct tm ti;
        localtime_r(&tv.tv_sec, &ti);
        new_sec_f = (float)ti.tm_sec + (float)tv.tv_usec / 1000000.0f;
        s_analog_min_f = (float)ti.tm_min + new_sec_f / 60.0f;
        s_analog_hour_f = (float)(ti.tm_hour % 12) + s_analog_min_f / 60.0f;
        /* Minute hand moves 0.5 deg (~1.3 px at tip) every 5 seconds -> zero 1-sec hitch! */
        hand_bucket = (ti.tm_hour * 720) + (ti.tm_min * 12) + (ti.tm_sec / 5);
    } else {
        int64_t us = esp_timer_get_time();
        new_sec_f = (float)(us % 60000000LL) / 1000000.0f;
        s_analog_min_f = 10.0f;
        s_analog_hour_f = 10.0f + (10.0f / 60.0f);
        hand_bucket = 0;
    }

    /* Split 2-box dirty-rect invalidation for old + new comet */
    if (s_analog_prev_sec_f >= 0.0f) {
        invalidate_analog_comet(s_analog_prev_sec_f);
    }
    s_analog_sec_f = new_sec_f;
    invalidate_analog_comet(s_analog_sec_f);
    s_analog_prev_sec_f = new_sec_f;

    /* Refresh central hands area only when minute hand visibly advances (every 5 s) */
    if (hand_bucket != s_analog_last_hand_bucket) {
        s_analog_last_hand_bucket = hand_bucket;
        lv_area_t hand_box = { 68, 68, 412, 412 };
        lv_obj_invalidate_area(s_analog_face, &hand_box);
    }
}

static void update_light_fast(void)
{
    if (s_screen != HALODIAL_SCREEN_LIGHT || hal_is_sleeping()) return;

    int64_t t = now_ms();
    uint32_t seq = halodial_wiz_get_seq();
    if (seq != s_last_wiz_seq) {
        s_last_wiz_seq = seq;
        refresh_light_ui();
    }

    /* Keep live state auto-synced every 3 s while viewing Light screen (when not dragging) */
    if ((t - s_last_wiz_poll_ms) >= 3000 && (t - s_last_touch_ctrl_ms) > 1000) {
        s_last_wiz_poll_ms = t;
        halodial_wiz_request_sync();
    }
}

void halodial_ui_tick(void)
{
    update_media_fast();
    update_light_fast();
    update_focus_tick();
    update_analog_tick();
}
