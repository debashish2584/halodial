/*
 * halodial_boot.c — Signature 2.4 s Neon Boot-Up Animation ("Halodial.").
 *
 * Visual choreography (clean minimalist dial — NO watch ticks, NO seconds line):
 *   0.00 - 0.55 s : Smooth gamma backlight fade-in + clean neon-cyan perimeter halo sweeps 360°
 *   0.30 - 1.35 s : "Halodial" writes left-to-right in luminous neon blue with leading cyan spark
 *   0.20 - 1.45 s : Small glowing neon-orange dot orbits 360° around perimeter with 2 ghost trail dots
 *   1.45 - 1.95 s : Orange dot peels gracefully inward and lands cleanly after 'l' ("Halodial.")
 *   1.95 - 2.45 s : Calm single-beat warm glow pulse, then load main UI and free 100% of boot RAM
 */
#include "halodial_boot.h"
#include "hal_board.h"
#include "assets/halodial_assets.h"

#include <math.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_timer.h"
#include "lvgl.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define BOOT_BG_COL      lv_color_hex(0x06090F)
#define BOOT_CYAN_BLOOM  lv_color_hex(0x0284C7)
#define BOOT_CYAN_CORE   lv_color_hex(0x7DD3FC)
#define BOOT_TXT_GLOW    lv_color_hex(0x0EA5E9)
#define BOOT_TXT_CORE    lv_color_hex(0xD8F5FF)
#define BOOT_SPARK_COL   lv_color_hex(0xE0F9FF)
#define BOOT_ORG_BLOOM   lv_color_hex(0xF97316)
#define BOOT_ORG_MID     lv_color_hex(0xFF8A2B)
#define BOOT_ORG_HOT     lv_color_hex(0xFFE0B2)

static inline float clamp01(float v)
{
    if (v < 0.0f) return 0.0f;
    if (v > 1.0f) return 1.0f;
    return v;
}

static inline float ease_out_cubic(float t)
{
    float u = 1.0f - clamp01(t);
    return 1.0f - u * u * u;
}

static inline float ease_in_out_cubic(float t)
{
    t = clamp01(t);
    return (t < 0.5f) ? (4.0f * t * t * t) : (1.0f - powf(-2.0f * t + 2.0f, 3.0f) / 2.0f);
}

static lv_obj_t *make_dot(lv_obj_t *parent, lv_coord_t d, lv_color_t col, lv_opa_t opa)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_set_size(o, d, d);
    lv_obj_set_style_radius(o, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(o, col, 0);
    lv_obj_set_style_bg_opa(o, opa, 0);
    lv_obj_set_style_border_width(o, 0, 0);
    lv_obj_set_style_pad_all(o, 0, 0);
    lv_obj_clear_flag(o, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    return o;
}

static void place_centered(lv_obj_t *obj, float cx, float cy)
{
    lv_coord_t w = lv_obj_get_width(obj);
    lv_coord_t h = lv_obj_get_height(obj);
    lv_obj_set_pos(obj, (lv_coord_t)lroundf(cx - w * 0.5f), (lv_coord_t)lroundf(cy - h * 0.5f));
}

void halodial_boot_play(void (*ui_init_cb)(void))
{
    if (!hal_lvgl_lock(1000)) {
        if (ui_init_cb) ui_init_cb();
        return;
    }

    lv_obj_t *main_scr = lv_scr_act();
    lv_obj_t *boot_scr = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(boot_scr, BOOT_BG_COL, 0);
    lv_obj_set_style_bg_opa(boot_scr, LV_OPA_COVER, 0);
    lv_obj_clear_flag(boot_scr, LV_OBJ_FLAG_SCROLLABLE);

    /* 1. Clean neon-cyan outer halo ring (2 layers: soft bloom + bright core, zero ticks) */
    lv_obj_t *ring_bloom = lv_arc_create(boot_scr);
    lv_obj_set_size(ring_bloom, 456, 456);
    lv_obj_center(ring_bloom);
    lv_arc_set_rotation(ring_bloom, 270);
    lv_arc_set_bg_angles(ring_bloom, 0, 360);
    lv_arc_set_range(ring_bloom, 0, 360);
    lv_arc_set_value(ring_bloom, 0);
    lv_obj_set_style_arc_opa(ring_bloom, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_arc_color(ring_bloom, BOOT_CYAN_BLOOM, LV_PART_INDICATOR);
    lv_obj_set_style_arc_opa(ring_bloom, LV_OPA_40, LV_PART_INDICATOR);
    lv_obj_set_style_arc_width(ring_bloom, 9, LV_PART_INDICATOR);
    lv_obj_remove_style(ring_bloom, NULL, LV_PART_KNOB);
    lv_obj_clear_flag(ring_bloom, LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t *ring_core = lv_arc_create(boot_scr);
    lv_obj_set_size(ring_core, 450, 450);
    lv_obj_center(ring_core);
    lv_arc_set_rotation(ring_core, 270);
    lv_arc_set_bg_angles(ring_core, 0, 360);
    lv_arc_set_range(ring_core, 0, 360);
    lv_arc_set_value(ring_core, 0);
    lv_obj_set_style_arc_opa(ring_core, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_arc_color(ring_core, BOOT_CYAN_CORE, LV_PART_INDICATOR);
    lv_obj_set_style_arc_opa(ring_core, LV_OPA_COVER, LV_PART_INDICATOR);
    lv_obj_set_style_arc_width(ring_core, 3, LV_PART_INDICATOR);
    lv_obj_remove_style(ring_core, NULL, LV_PART_KNOB);
    lv_obj_clear_flag(ring_core, LV_OBJ_FLAG_CLICKABLE);

    /* 2. Clip container for neon-blue left-to-right "Halodial" write-on */
    lv_obj_t *clip = lv_obj_create(boot_scr);
    lv_obj_set_style_bg_opa(clip, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(clip, 0, 0);
    lv_obj_set_style_pad_all(clip, 0, 0);
    lv_obj_clear_flag(clip, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);

    /* Stacked neon glow back-layers + bright ice-cyan core */
    lv_obj_t *lbl_glow1 = lv_label_create(clip);
    lv_label_set_text(lbl_glow1, "Halodial");
    lv_obj_set_style_text_font(lbl_glow1, &halodial_font_logo_54, 0);
    lv_obj_set_style_text_color(lbl_glow1, BOOT_TXT_GLOW, 0);
    lv_obj_set_style_text_opa(lbl_glow1, LV_OPA_50, 0);
    lv_obj_set_pos(lbl_glow1, 3, 5);

    lv_obj_t *lbl_glow2 = lv_label_create(clip);
    lv_label_set_text(lbl_glow2, "Halodial");
    lv_obj_set_style_text_font(lbl_glow2, &halodial_font_logo_54, 0);
    lv_obj_set_style_text_color(lbl_glow2, BOOT_TXT_GLOW, 0);
    lv_obj_set_style_text_opa(lbl_glow2, LV_OPA_40, 0);
    lv_obj_set_pos(lbl_glow2, 1, 3);

    lv_obj_t *lbl_core = lv_label_create(clip);
    lv_label_set_text(lbl_core, "Halodial");
    lv_obj_set_style_text_font(lbl_core, &halodial_font_logo_54, 0);
    lv_obj_set_style_text_color(lbl_core, BOOT_TXT_CORE, 0);
    lv_obj_set_pos(lbl_core, 2, 4);

    lv_obj_update_layout(lbl_core);
    lv_coord_t word_w = lv_obj_get_width(lbl_core);
    lv_coord_t word_h = lv_obj_get_height(lbl_core);

    /* Optically center "Halodial." (word + 14 px space/dot on right) */
    lv_coord_t clip_x = (480 - word_w) / 2 - 8;
    lv_coord_t clip_y = (480 - word_h) / 2 - 4;
    lv_obj_set_pos(clip, clip_x, clip_y);
    lv_obj_set_size(clip, 0, word_h + 10);

    /* Leading cyan laser write-on cursor spark */
    lv_obj_t *spark_halo = lv_obj_create(boot_scr);
    lv_obj_set_size(spark_halo, 14, word_h + 8);
    lv_obj_set_style_radius(spark_halo, 7, 0);
    lv_obj_set_style_bg_color(spark_halo, BOOT_TXT_GLOW, 0);
    lv_obj_set_style_bg_opa(spark_halo, LV_OPA_30, 0);
    lv_obj_set_style_border_width(spark_halo, 0, 0);
    lv_obj_add_flag(spark_halo, LV_OBJ_FLAG_HIDDEN);

    lv_obj_t *spark_core = lv_obj_create(boot_scr);
    lv_obj_set_size(spark_core, 3, word_h + 2);
    lv_obj_set_style_radius(spark_core, 2, 0);
    lv_obj_set_style_bg_color(spark_core, BOOT_SPARK_COL, 0);
    lv_obj_set_style_bg_opa(spark_core, LV_OPA_90, 0);
    lv_obj_set_style_border_width(spark_core, 0, 0);
    lv_obj_add_flag(spark_core, LV_OBJ_FLAG_HIDDEN);

    /* 3. Neon-orange orbiting dot (2-layer concentric glow + 2 tiny ghost trail dots, 0 shadows) */
    lv_obj_t *trail2 = make_dot(boot_scr, 10, BOOT_ORG_BLOOM, LV_OPA_20);
    lv_obj_t *trail1 = make_dot(boot_scr, 14, BOOT_ORG_BLOOM, LV_OPA_30);
    lv_obj_t *dot_bloom = make_dot(boot_scr, 26, BOOT_ORG_BLOOM, LV_OPA_40);
    lv_obj_t *dot_mid   = make_dot(boot_scr, 14, BOOT_ORG_MID,   LV_OPA_COVER);
    lv_obj_t *dot_hot   = make_dot(boot_scr, 8,  BOOT_ORG_HOT,   LV_OPA_COVER);

    lv_obj_add_flag(trail2, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(trail1, LV_OBJ_FLAG_HIDDEN);

    /* Exact landing coordinate right after the 'l' on the baseline -> "Halodial." */
    const float target_x = (float)(clip_x + word_w + 13);
    const float target_y = (float)(clip_y + word_h - 3);
    const float cx = 240.0f, cy = 240.0f, r_orbit = 223.5f;

    place_centered(dot_bloom, cx, cy - r_orbit);
    place_centered(dot_mid,   cx, cy - r_orbit);
    place_centered(dot_hot,   cx, cy - r_orbit);

    lv_scr_load(boot_scr);
    lv_timer_handler();
    hal_lvgl_unlock();

    /* Drive animation loop (~33 FPS, total 2.45 s) */
    int64_t t0_ms = esp_timer_get_time() / 1000;
    float hist_x[2] = { cx, cx };
    float hist_y[2] = { cy - r_orbit, cy - r_orbit };

    while (1) {
        int64_t elapsed = (esp_timer_get_time() / 1000) - t0_ms;
        if (elapsed >= 2450) break;

        float s = (float)elapsed / 1000.0f;

        if (hal_lvgl_lock(50)) {
            /* Beat 1: Clean neon-cyan perimeter halo sweeps 0 -> 360 deg (0.0 -> 0.55 s) */
            float ring_p = ease_out_cubic(s / 0.55f);
            int32_t ring_deg = (int32_t)lroundf(ring_p * 360.0f);
            lv_arc_set_value(ring_bloom, ring_deg);
            lv_arc_set_value(ring_core,  ring_deg);

            /* Beat 2: Neon-blue "Halodial" left-to-right write-on (0.28 -> 1.32 s) */
            if (s >= 0.28f) {
                float wp = ease_out_cubic((s - 0.28f) / 1.04f);
                lv_coord_t cur_w = (lv_coord_t)lroundf(wp * (float)(word_w + 6));
                lv_obj_set_width(clip, cur_w);

                if (wp < 0.99f) {
                    lv_obj_clear_flag(spark_halo, LV_OBJ_FLAG_HIDDEN);
                    lv_obj_clear_flag(spark_core, LV_OBJ_FLAG_HIDDEN);
                    float sx = (float)(clip_x + cur_w);
                    float sy = (float)(clip_y + word_h / 2 + 3);
                    place_centered(spark_halo, sx, sy);
                    place_centered(spark_core, sx, sy);
                } else {
                    lv_obj_add_flag(spark_halo, LV_OBJ_FLAG_HIDDEN);
                    lv_obj_add_flag(spark_core, LV_OBJ_FLAG_HIDDEN);
                }
            }

            /* Beat 3: Orange dot 360° orbit (0.15 -> 1.45 s) then inward Bezier glide (1.45 -> 1.95 s) */
            float ox = cx, oy = cy - r_orbit;
            bool moving = false;

            if (s < 0.15f) {
                ox = cx;
                oy = cy - r_orbit;
            } else if (s < 1.45f) {
                /* Full 360° clockwise orbit + gentle continuation to ~2:40 o'clock (-12 deg) for seamless peel-in */
                float op = ease_in_out_cubic((s - 0.15f) / 1.30f);
                float deg = -90.0f + op * 438.0f; /* -90 -> +348 deg (>360° full revolution!) */
                float rad = deg * (float)(M_PI / 180.0);
                ox = cx + r_orbit * cosf(rad);
                oy = cy + r_orbit * sinf(rad);
                moving = true;
            } else if (s < 1.95f) {
                /* Smooth quadratic Bezier glide from outer ring (348 deg) directly onto period position */
                float gp = ease_out_cubic((s - 1.45f) / 0.50f);
                float p0x = cx + r_orbit * cosf(348.0f * (float)(M_PI / 180.0));
                float p0y = cy + r_orbit * sinf(348.0f * (float)(M_PI / 180.0));
                float ctrlx = 390.0f;
                float ctrly = target_y + 18.0f;
                float u = 1.0f - gp;
                ox = u * u * p0x + 2.0f * u * gp * ctrlx + gp * gp * target_x;
                oy = u * u * p0y + 2.0f * u * gp * ctrly + gp * gp * target_y;
                moving = (gp < 0.92f);
            } else {
                /* Beat 4: Settled as "Halodial." with one subtle warm neon pulse */
                ox = target_x;
                oy = target_y;
                float pp = clamp01((s - 1.95f) / 0.45f);
                float pulse = sinf(pp * (float)M_PI);
                lv_opa_t b_opa = (lv_opa_t)(LV_OPA_30 + (int)(pulse * 95.0f));
                lv_obj_set_style_bg_opa(dot_bloom, b_opa, 0);
            }

            if (moving) {
                lv_obj_clear_flag(trail1, LV_OBJ_FLAG_HIDDEN);
                lv_obj_clear_flag(trail2, LV_OBJ_FLAG_HIDDEN);
                place_centered(trail2, hist_x[1], hist_y[1]);
                place_centered(trail1, hist_x[0], hist_y[0]);
                hist_x[1] = hist_x[0];
                hist_y[1] = hist_y[0];
                hist_x[0] = ox;
                hist_y[0] = oy;
            } else {
                lv_obj_add_flag(trail1, LV_OBJ_FLAG_HIDDEN);
                lv_obj_add_flag(trail2, LV_OBJ_FLAG_HIDDEN);
            }

            place_centered(dot_bloom, ox, oy);
            place_centered(dot_mid,   ox, oy);
            place_centered(dot_hot,   ox, oy);

            lv_timer_handler();
            hal_lvgl_unlock();
        }

        hal_sleep_tick();
        vTaskDelay(pdMS_TO_TICKS(28));
    }

    /* Build main UI on default screen, switch cleanly, and free 100% of boot screen RAM */
    if (hal_lvgl_lock(1000)) {
        lv_scr_load(main_scr);
        if (ui_init_cb) {
            ui_init_cb();
        }
        lv_obj_del(boot_scr);
        lv_timer_handler();
        hal_lvgl_unlock();
    }
}
