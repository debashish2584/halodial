/*
 * hal_board.c — CrowPanel 2.1" Rotary Display HAL (ESP-IDF v5.3 + LVGL v8.3).
 */
#include "hal_board.h"
#include "crowpanel_21.h"
#include "st7701_crowpanel_init.h"

#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "driver/ledc.h"
#include "esp_check.h"
#include "esp_heap_caps.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_rgb.h"
#include "esp_log.h"
#include "esp_rom_sys.h"
#include "esp_timer.h"
#include "nvs.h"

static const char *TAG = "hal_board";

/* Idle sleep timeout (DESIGN.md: 25 s backlight timeout) */
#define HAL_IDLE_SLEEP_MS       25000
#define HAL_BTN_DEBOUNCE_MS     45
#define HAL_BTN_LONG_PRESS_MS   900
#define HAL_SPIN_SUPPRESS_MS    150
#define HAL_BL_FADE_MS          250
#define HAL_BL_PULSE_MS         500
#define HAL_SLEEP_GUARD_MS      400

/* LEDC backlight PWM (~19.5 kHz, 10-bit) */
#define BL_LEDC_TIMER           LEDC_TIMER_0
#define BL_LEDC_MODE            LEDC_LOW_SPEED_MODE
#define BL_LEDC_CHANNEL         LEDC_CHANNEL_0
#define BL_LEDC_DUTY_RES        LEDC_TIMER_10_BIT
#define BL_LEDC_FREQ_HZ         19500
#define BL_LEDC_MAX_DUTY        ((1 << 10) - 1)

/* Shared I2C + LVGL synchronization */
static i2c_master_bus_handle_t s_i2c_bus = NULL;
static i2c_master_dev_handle_t s_dev_pcf = NULL;
static i2c_master_dev_handle_t s_dev_touch = NULL;
static SemaphoreHandle_t s_i2c_mutex = NULL;
static SemaphoreHandle_t s_lvgl_mutex = NULL;

/* PCF8574 cached output latch (bits 2 & 5 stay 1 for quasi-bidirectional input) */
static uint8_t s_pcf_out = (1u << PCF_PIN_TOUCH_INT_IN) | (1u << PCF_PIN_KNOB_BTN);

/* Display & LVGL handles */
static esp_lcd_panel_handle_t s_panel_handle = NULL;
static lv_disp_draw_buf_t s_disp_buf;
static lv_disp_drv_t s_disp_drv;
static lv_indev_drv_t s_indev_drv;

/* Gamma-2.2 10-bit LEDC duty LUT (round(1023 * (p/100)^2.2), floor >= 4 for p=1..100) */
static const uint16_t s_gamma_lut[101] = {
       0,    4,    4,    4,    4,    4,    4,    4,    4,    5,
       6,    8,   10,   11,   14,   16,   18,   21,   24,   26,
      30,   33,   37,   40,   44,   48,   53,   57,   62,   67,
      72,   78,   83,   89,   95,  102,  108,  115,  122,  129,
     136,  144,  152,  160,  168,  177,  185,  194,  204,  213,
     223,  233,  243,  253,  264,  275,  286,  297,  309,  320,
     333,  345,  357,  370,  383,  397,  410,  424,  438,  452,
     467,  482,  497,  512,  527,  543,  559,  576,  592,  609,
     626,  643,  661,  679,  697,  715,  734,  753,  772,  792,
     811,  831,  852,  872,  893,  914,  935,  957,  979, 1001,
    1023
};

/* Backlight / sleep / fade / pulse state */
static portMUX_TYPE s_bl_mux = portMUX_INITIALIZER_UNLOCKED;
static uint8_t s_bl_percent = 80;
static volatile bool s_sleeping = false;
static bool s_always_on = false;        /* default OFF (25 s idle timeout) */
static bool s_home_now_playing = true;  /* default ON */
static bool s_home_analog = false;      /* default OFF (Photo Slideshow + Digital Clock) */
static int64_t s_last_activity_ms = 0;
static int64_t s_sleep_guard_until_ms = 0;
static float s_bl_cur = 0.0f;
static float s_bl_start = 0.0f;
static float s_bl_target = 0.0f;
static int64_t s_bl_ramp_start_ms = 0;
static int32_t s_bl_ramp_dur_ms = 0;
static bool s_bl_ease_out = true;
static uint8_t s_pulse_rem = 0;
static int64_t s_pulse_start_ms = 0;
static float s_pulse_hi = 80.0f;
static float s_pulse_lo = 25.0f;
static uint16_t s_bl_last_duty = 0xFFFF;

/* Encoder state (updated in ISR) */
static portMUX_TYPE s_enc_mux = portMUX_INITIALIZER_UNLOCKED;
static volatile int32_t s_enc_accum = 0;
static volatile uint8_t s_enc_prev = 0;
static volatile int64_t s_last_enc_ms = 0;

/* Button state (polled in input_task under I2C mutex) */
static volatile bool s_btn_short_pending = false;
static volatile bool s_btn_long_pending = false;

static inline int64_t now_ms(void)
{
    return esp_timer_get_time() / 1000;
}

/* ---------------- PCF8574 helpers ---------------- */
static esp_err_t pcf_write_locked(uint8_t val)
{
    val |= (1u << PCF_PIN_TOUCH_INT_IN) | (1u << PCF_PIN_KNOB_BTN);
    s_pcf_out = val;
    return i2c_master_transmit(s_dev_pcf, &val, 1, 50);
}

static esp_err_t pcf_read_locked(uint8_t *out)
{
    return i2c_master_receive(s_dev_pcf, out, 1, 50);
}

static esp_err_t pcf_set_pin(uint8_t pin, bool level)
{
    esp_err_t err = ESP_ERR_TIMEOUT;
    if (xSemaphoreTake(s_i2c_mutex, pdMS_TO_TICKS(100)) == pdTRUE) {
        uint8_t next = s_pcf_out;
        if (level) {
            next |= (1u << pin);
        } else {
            next &= ~(1u << pin);
        }
        err = pcf_write_locked(next);
        xSemaphoreGive(s_i2c_mutex);
    }
    return err;
}

/* ---------------- ST7701S 9-bit 3-wire SPI init ---------------- */
static inline void swspi_delay(void)
{
    esp_rom_delay_us(1);
}

static void st7701_spi_write_9bit(bool is_data, uint8_t byte)
{
    gpio_set_level(HALDOC_LCD_PIN_SCK, 0);
    gpio_set_level(HALDOC_LCD_PIN_MOSI, is_data ? 1 : 0);
    swspi_delay();
    gpio_set_level(HALDOC_LCD_PIN_SCK, 1);
    swspi_delay();

    for (int i = 7; i >= 0; i--) {
        gpio_set_level(HALDOC_LCD_PIN_SCK, 0);
        gpio_set_level(HALDOC_LCD_PIN_MOSI, (byte >> i) & 0x01);
        swspi_delay();
        gpio_set_level(HALDOC_LCD_PIN_SCK, 1);
        swspi_delay();
    }
    gpio_set_level(HALDOC_LCD_PIN_SCK, 0);
}

static void st7701_send_init_sequence(void)
{
    gpio_config_t io_cfg = {
        .pin_bit_mask = (1ULL << HALDOC_LCD_PIN_CS) |
                        (1ULL << HALDOC_LCD_PIN_SCK) |
                        (1ULL << HALDOC_LCD_PIN_MOSI),
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    gpio_config(&io_cfg);
    gpio_set_level(HALDOC_LCD_PIN_CS, 1);
    gpio_set_level(HALDOC_LCD_PIN_SCK, 0);
    gpio_set_level(HALDOC_LCD_PIN_MOSI, 0);

    for (size_t i = 0; i < ST7701_TYPE5_INIT_CMD_COUNT; i++) {
        const st7701_init_cmd_t *c = &s_st7701_type5_init_cmds[i];
        gpio_set_level(HALDOC_LCD_PIN_CS, 0);
        swspi_delay();
        st7701_spi_write_9bit(false, c->cmd);
        for (uint8_t j = 0; j < c->data_len; j++) {
            st7701_spi_write_9bit(true, c->data[j]);
        }
        swspi_delay();
        gpio_set_level(HALDOC_LCD_PIN_CS, 1);
        if (c->delay_ms > 0) {
            vTaskDelay(pdMS_TO_TICKS(c->delay_ms));
        }
    }
}

/* ---------------- Backlight PWM ---------------- */
static uint16_t gamma_duty_interp(float pct)
{
    if (pct <= 0.0f) return 0;
    if (pct >= 100.0f) return s_gamma_lut[100];
    int idx = (int)pct;
    float frac = pct - (float)idx;
    float d = (float)s_gamma_lut[idx] + frac * (float)(s_gamma_lut[idx + 1] - s_gamma_lut[idx]);
    uint16_t duty = (uint16_t)(d + 0.5f);
    if (duty > BL_LEDC_MAX_DUTY) duty = BL_LEDC_MAX_DUTY;
    return duty;
}

static void backlight_apply_duty(uint16_t duty)
{
    if (duty > BL_LEDC_MAX_DUTY) duty = BL_LEDC_MAX_DUTY;
    if (duty == s_bl_last_duty) return;
    s_bl_last_duty = duty;
    ledc_set_duty(BL_LEDC_MODE, BL_LEDC_CHANNEL, duty);
    ledc_update_duty(BL_LEDC_MODE, BL_LEDC_CHANNEL);
}

static esp_err_t backlight_init(void)
{
    ledc_timer_config_t timer_cfg = {
        .speed_mode = BL_LEDC_MODE,
        .duty_resolution = BL_LEDC_DUTY_RES,
        .timer_num = BL_LEDC_TIMER,
        .freq_hz = BL_LEDC_FREQ_HZ,
        .clk_cfg = LEDC_AUTO_CLK,
    };
    ESP_RETURN_ON_ERROR(ledc_timer_config(&timer_cfg), TAG, "ledc timer");

    ledc_channel_config_t ch_cfg = {
        .gpio_num = HALDOC_BL_PWM_GPIO,
        .speed_mode = BL_LEDC_MODE,
        .channel = BL_LEDC_CHANNEL,
        .intr_type = LEDC_INTR_DISABLE,
        .timer_sel = BL_LEDC_TIMER,
        .duty = 0,
        .hpoint = 0,
    };
    ESP_RETURN_ON_ERROR(ledc_channel_config(&ch_cfg), TAG, "ledc channel");
    s_bl_last_duty = 0;
    return ESP_OK;
}

void hal_backlight_set(uint8_t percent)
{
    if (percent > 100) percent = 100;
    bool apply_now = false;
    uint16_t duty = 0;

    portENTER_CRITICAL(&s_bl_mux);
    s_bl_percent = percent;
    s_bl_ramp_dur_ms = 0;
    s_pulse_rem = 0;
    if (!s_sleeping) {
        s_bl_cur = (float)percent;
        s_bl_target = (float)percent;
        duty = s_gamma_lut[percent];
        apply_now = true;
    }
    portEXIT_CRITICAL(&s_bl_mux);

    if (apply_now) {
        backlight_apply_duty(duty);
    }
}

uint8_t hal_backlight_get(void)
{
    return s_bl_percent;
}

void hal_activity_ping(void)
{
    int64_t now = now_ms();
    portENTER_CRITICAL(&s_bl_mux);
    if (now < s_sleep_guard_until_ms) {
        portEXIT_CRITICAL(&s_bl_mux);
        return;
    }
    s_last_activity_ms = now;
    if (s_sleeping || (s_bl_ramp_dur_ms > 0 && s_bl_target <= 0.0f)) {
        float wake_pct = (s_bl_percent > 0) ? (float)s_bl_percent : 80.0f;
        s_sleeping = false;
        s_bl_start = s_bl_cur;
        s_bl_target = wake_pct;
        s_bl_ramp_start_ms = now;
        s_bl_ramp_dur_ms = HAL_BL_FADE_MS;
        s_bl_ease_out = true;
    }
    portEXIT_CRITICAL(&s_bl_mux);
}

void hal_sleep_now(void)
{
    int64_t now = now_ms();
    portENTER_CRITICAL(&s_bl_mux);
    s_sleeping = true;
    s_sleep_guard_until_ms = now + HAL_SLEEP_GUARD_MS;
    s_pulse_rem = 0;
    s_bl_start = s_bl_cur;
    s_bl_target = 0.0f;
    s_bl_ramp_start_ms = now;
    s_bl_ramp_dur_ms = HAL_BL_FADE_MS;
    s_bl_ease_out = false;
    portEXIT_CRITICAL(&s_bl_mux);
}

void hal_pulse_backlight(uint8_t count)
{
    if (count == 0) return;
    int64_t now = now_ms();
    portENTER_CRITICAL(&s_bl_mux);
    s_last_activity_ms = now;
    s_sleep_guard_until_ms = 0;
    float hi = (s_bl_percent > 0) ? (float)s_bl_percent : 80.0f;
    float lo = (hi > 30.0f) ? 25.0f : ((hi > 10.0f) ? 5.0f : 60.0f);
    s_pulse_hi = hi;
    s_pulse_lo = lo;
    s_pulse_rem = count;
    if (s_sleeping || s_bl_cur < hi - 1.0f) {
        s_sleeping = false;
        s_bl_start = s_bl_cur;
        s_bl_target = hi;
        s_bl_ramp_start_ms = now;
        s_bl_ramp_dur_ms = HAL_BL_FADE_MS;
        s_bl_ease_out = true;
    } else {
        s_bl_ramp_dur_ms = 0;
        s_pulse_start_ms = now;
    }
    portEXIT_CRITICAL(&s_bl_mux);
}

bool hal_is_sleeping(void)
{
    return s_sleeping;
}

void hal_sleep_tick(void)
{
    int64_t now = now_ms();
    bool need_apply = false;
    float apply_pct = 0.0f;

    portENTER_CRITICAL(&s_bl_mux);

    /* 1. Check idle sleep timeout (disabled when Always-On is enabled) */
    if (!s_always_on && !s_sleeping && s_pulse_rem == 0 &&
        (now - s_last_activity_ms) >= HAL_IDLE_SLEEP_MS) {
        s_sleeping = true;
        s_bl_start = s_bl_cur;
        s_bl_target = 0.0f;
        s_bl_ramp_start_ms = now;
        s_bl_ramp_dur_ms = HAL_BL_FADE_MS;
        s_bl_ease_out = false;
    }

    /* 2. Step active 250 ms gamma-2.2 fade ramp */
    if (s_bl_ramp_dur_ms > 0) {
        int64_t elapsed = now - s_bl_ramp_start_ms;
        if (elapsed >= s_bl_ramp_dur_ms) {
            s_bl_cur = s_bl_target;
            s_bl_ramp_dur_ms = 0;
            if (s_pulse_rem > 0) {
                s_pulse_start_ms = now;
            }
        } else if (elapsed > 0) {
            float t = (float)elapsed / (float)s_bl_ramp_dur_ms;
            float e;
            if (s_bl_ease_out) {
                float inv = 1.0f - t;
                e = 1.0f - inv * inv * inv; /* cubic ease-out on wake */
            } else {
                e = t * t * (3.0f - 2.0f * t); /* smoothstep ease-in-out on sleep */
            }
            s_bl_cur = s_bl_start + (s_bl_target - s_bl_start) * e;
        }
        apply_pct = s_bl_cur;
        need_apply = true;
    } else if (s_pulse_rem > 0) {
        /* 3. Step gentle non-blocking focus timer completion pulses */
        int64_t elapsed = now - s_pulse_start_ms;
        while (elapsed >= HAL_BL_PULSE_MS && s_pulse_rem > 0) {
            s_pulse_rem--;
            s_pulse_start_ms += HAL_BL_PULSE_MS;
            elapsed -= HAL_BL_PULSE_MS;
        }
        if (s_pulse_rem == 0) {
            s_bl_cur = s_pulse_hi;
        } else {
            float t = (elapsed > 0) ? ((float)elapsed / (float)HAL_BL_PULSE_MS) : 0.0f;
            float u = (t < 0.5f) ? (t * 2.0f) : ((1.0f - t) * 2.0f);
            float dip = u * u * (3.0f - 2.0f * u);
            s_bl_cur = s_pulse_hi + (s_pulse_lo - s_pulse_hi) * dip;
        }
        apply_pct = s_bl_cur;
        need_apply = true;
    }

    portEXIT_CRITICAL(&s_bl_mux);

    if (need_apply) {
        backlight_apply_duty(gamma_duty_interp(apply_pct));
    }
}

void hal_set_always_on(bool enabled)
{
    s_always_on = enabled;
    if (enabled) {
        portENTER_CRITICAL(&s_bl_mux);
        s_sleep_guard_until_ms = 0;
        portEXIT_CRITICAL(&s_bl_mux);
        hal_activity_ping();
    }
    nvs_handle_t h;
    if (nvs_open("halodial", NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_u8(h, "always_on", enabled ? 1 : 0);
        nvs_commit(h);
        nvs_close(h);
    }
    ESP_LOGI(TAG, "Always-On screen: %s", enabled ? "ON" : "OFF");
}

bool hal_get_always_on(void)
{
    return s_always_on;
}

void hal_set_home_now_playing(bool enabled)
{
    s_home_now_playing = enabled;
    nvs_handle_t h;
    if (nvs_open("halodial", NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_u8(h, "home_np", enabled ? 1 : 0);
        nvs_commit(h);
        nvs_close(h);
    }
    ESP_LOGI(TAG, "Home Now Playing: %s", enabled ? "ON" : "OFF");
}

bool hal_get_home_now_playing(void)
{
    return s_home_now_playing;
}

void hal_set_home_analog(bool enabled)
{
    s_home_analog = enabled;
    nvs_handle_t h;
    if (nvs_open("halodial", NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_u8(h, "home_analog", enabled ? 1 : 0);
        nvs_commit(h);
        nvs_close(h);
    }
    ESP_LOGI(TAG, "Home Display Mode: %s", enabled ? "Analog Clock" : "Photo Slideshow");
}

bool hal_get_home_analog(void)
{
    return s_home_analog;
}

/* ---------------- Quadrature encoder ISR ---------------- */
static const int8_t s_qem_table[16] = {
    0, -1,  1,  0,
    1,  0,  0, -1,
   -1,  0,  0,  1,
    0,  1, -1,  0
};

static void IRAM_ATTR encoder_isr(void *arg)
{
    (void)arg;
    uint8_t a = (uint8_t)gpio_get_level(HALDOC_ENC_A);
    uint8_t b = (uint8_t)gpio_get_level(HALDOC_ENC_B);
    uint8_t curr = (uint8_t)((a << 1) | b);

    portENTER_CRITICAL_ISR(&s_enc_mux);
    uint8_t idx = (uint8_t)((s_enc_prev << 2) | curr);
    int8_t step = s_qem_table[idx];
    if (step != 0) {
        s_enc_accum += step;
        s_last_enc_ms = esp_timer_get_time() / 1000;
    }
    s_enc_prev = curr;
    portEXIT_CRITICAL_ISR(&s_enc_mux);
}

static esp_err_t encoder_init(void)
{
    gpio_config_t io_cfg = {
        .pin_bit_mask = (1ULL << HALDOC_ENC_A) | (1ULL << HALDOC_ENC_B),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_ANYEDGE,
    };
    ESP_RETURN_ON_ERROR(gpio_config(&io_cfg), TAG, "encoder gpio");

    s_enc_prev = (uint8_t)((gpio_get_level(HALDOC_ENC_A) << 1) | gpio_get_level(HALDOC_ENC_B));
    esp_err_t err = gpio_install_isr_service(0);
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        return err;
    }
    ESP_RETURN_ON_ERROR(gpio_isr_handler_add(HALDOC_ENC_A, encoder_isr, NULL), TAG, "enc A isr");
    ESP_RETURN_ON_ERROR(gpio_isr_handler_add(HALDOC_ENC_B, encoder_isr, NULL), TAG, "enc B isr");
    return ESP_OK;
}

int32_t hal_encoder_take_delta(void)
{
    int32_t raw;
    portENTER_CRITICAL(&s_enc_mux);
    raw = s_enc_accum;
    s_enc_accum = raw % 2; /* EC28A resolution = 2 transitions per detent */
    portEXIT_CRITICAL(&s_enc_mux);
    int32_t detents = -(raw / 2); /* match EC28A CW = +increase */
    if (detents != 0) {
        hal_activity_ping();
    }
    return detents;
}

/* ---------------- CST816S touch read (under I2C mutex) ---------------- */
static void lvgl_touch_read(lv_indev_drv_t *drv, lv_indev_data_t *data)
{
    (void)drv;
    data->state = LV_INDEV_STATE_RELEASED;

    if (xSemaphoreTake(s_i2c_mutex, pdMS_TO_TICKS(10)) != pdTRUE) {
        return;
    }
    uint8_t reg = 0x02;
    uint8_t buf[5] = { 0 };
    esp_err_t err = i2c_master_transmit_receive(s_dev_touch, &reg, 1, buf, sizeof(buf), 15);
    xSemaphoreGive(s_i2c_mutex);

    if (err == ESP_OK && (buf[0] & 0x0F) > 0) {
        uint16_t x = (uint16_t)(((buf[1] & 0x0F) << 8) | buf[2]);
        uint16_t y = (uint16_t)(((buf[3] & 0x0F) << 8) | buf[4]);
        if (x < HALDOC_LCD_H_RES && y < HALDOC_LCD_V_RES) {
            data->point.x = (lv_coord_t)x;
            data->point.y = (lv_coord_t)y;
            data->state = LV_INDEV_STATE_PRESSED;
            hal_activity_ping();
        }
    }
}

/* ---------------- Input polling task (PCF8574 P5 knob button) ---------------- */
static void input_task(void *arg)
{
    (void)arg;
    bool stable_pressed = false;
    bool raw_last = false;
    int64_t raw_change_ms = 0;
    int64_t press_start_ms = 0;
    bool long_fired = false;

    while (1) {
        uint8_t pcf_val = 0xFF;
        if (xSemaphoreTake(s_i2c_mutex, pdMS_TO_TICKS(20)) == pdTRUE) {
            (void)pcf_read_locked(&pcf_val);
            xSemaphoreGive(s_i2c_mutex);
        }

        bool raw_pressed = ((pcf_val & (1u << PCF_PIN_KNOB_BTN)) == 0);
        int64_t t = now_ms();

        if (raw_pressed != raw_last) {
            raw_last = raw_pressed;
            raw_change_ms = t;
        }

        if ((t - raw_change_ms) >= HAL_BTN_DEBOUNCE_MS) {
            if (raw_pressed != stable_pressed) {
                stable_pressed = raw_pressed;
                if (stable_pressed) {
                    /* Suppress false P5 clicks during fast EC28A spin */
                    int64_t last_enc;
                    portENTER_CRITICAL(&s_enc_mux);
                    last_enc = s_last_enc_ms;
                    portEXIT_CRITICAL(&s_enc_mux);
                    if ((t - last_enc) >= HAL_SPIN_SUPPRESS_MS) {
                        press_start_ms = t;
                        long_fired = false;
                        hal_activity_ping();
                    } else {
                        stable_pressed = false;
                    }
                } else {
                    if (!long_fired && press_start_ms > 0) {
                        s_btn_short_pending = true;
                    }
                    press_start_ms = 0;
                }
            } else if (stable_pressed && !long_fired &&
                       press_start_ms > 0 &&
                       (t - press_start_ms) >= HAL_BTN_LONG_PRESS_MS) {
                long_fired = true;
                s_btn_long_pending = true;
            }
        }

        vTaskDelay(pdMS_TO_TICKS(15));
    }
}

bool hal_button_take_press(void)
{
    if (s_btn_short_pending) {
        s_btn_short_pending = false;
        hal_activity_ping();
        return true;
    }
    return false;
}

bool hal_button_take_long_press(void)
{
    if (s_btn_long_pending) {
        s_btn_long_pending = false;
        hal_activity_ping();
        return true;
    }
    return false;
}

/* ---------------- LVGL flush & tick ---------------- */
static void lvgl_flush_cb(lv_disp_drv_t *drv, const lv_area_t *area, lv_color_t *color_map)
{
    esp_lcd_panel_handle_t panel = (esp_lcd_panel_handle_t)drv->user_data;
    esp_lcd_panel_draw_bitmap(panel, area->x1, area->y1, area->x2 + 1, area->y2 + 1, color_map);
    lv_disp_flush_ready(drv);
}

static void lvgl_tick_cb(void *arg)
{
    (void)arg;
    lv_tick_inc(2);
}

bool hal_lvgl_lock(int timeout_ms)
{
    if (!s_lvgl_mutex) return false;
    return xSemaphoreTake(s_lvgl_mutex,
                          timeout_ms < 0 ? portMAX_DELAY : pdMS_TO_TICKS(timeout_ms)) == pdTRUE;
}

void hal_lvgl_unlock(void)
{
    if (s_lvgl_mutex) {
        xSemaphoreGive(s_lvgl_mutex);
    }
}

/* ---------------- Board initialization ---------------- */
esp_err_t hal_board_init(void)
{
    s_i2c_mutex = xSemaphoreCreateMutex();
    s_lvgl_mutex = xSemaphoreCreateMutex();
    ESP_RETURN_ON_FALSE(s_i2c_mutex && s_lvgl_mutex, ESP_ERR_NO_MEM, TAG, "mutex alloc");

    /* 1. Shared I2C0 bus */
    i2c_master_bus_config_t bus_cfg = {
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .i2c_port = HALDOC_I2C_PORT,
        .scl_io_num = HALDOC_I2C_SCL,
        .sda_io_num = HALDOC_I2C_SDA,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };
    ESP_RETURN_ON_ERROR(i2c_new_master_bus(&bus_cfg, &s_i2c_bus), TAG, "i2c bus");

    i2c_device_config_t pcf_cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = HALDOC_ADDR_PCF,
        .scl_speed_hz = HALDOC_I2C_FREQ_KHZ * 1000,
    };
    ESP_RETURN_ON_ERROR(i2c_master_bus_add_device(s_i2c_bus, &pcf_cfg, &s_dev_pcf), TAG, "pcf8574 add");

    i2c_device_config_t touch_cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = HALDOC_ADDR_TOUCH,
        .scl_speed_hz = HALDOC_I2C_FREQ_KHZ * 1000,
    };
    ESP_RETURN_ON_ERROR(i2c_master_bus_add_device(s_i2c_bus, &touch_cfg, &s_dev_touch), TAG, "cst816s add");

    /* 2. Backlight off during panel init */
    ESP_RETURN_ON_ERROR(backlight_init(), TAG, "backlight init");

    /* 3. Power & hardware reset via PCF8574 */
    ESP_RETURN_ON_ERROR(pcf_set_pin(PCF_PIN_LCD_POWER, true), TAG, "lcd power on");
    vTaskDelay(pdMS_TO_TICKS(10));
    ESP_RETURN_ON_ERROR(pcf_set_pin(PCF_PIN_LCD_RESET, false), TAG, "lcd reset low");
    ESP_RETURN_ON_ERROR(pcf_set_pin(PCF_PIN_TOUCH_RESET, false), TAG, "touch reset low");
    vTaskDelay(pdMS_TO_TICKS(20));
    ESP_RETURN_ON_ERROR(pcf_set_pin(PCF_PIN_LCD_RESET, true), TAG, "lcd reset high");
    ESP_RETURN_ON_ERROR(pcf_set_pin(PCF_PIN_TOUCH_RESET, true), TAG, "touch reset high");
    vTaskDelay(pdMS_TO_TICKS(50));

    /* 4. ST7701S 9-bit 3-wire SPI init */
    ESP_LOGI(TAG, "Sending ST7701S type-5 init sequence (%u cmds)", (unsigned)ST7701_TYPE5_INIT_CMD_COUNT);
    st7701_send_init_sequence();

    /* 5. ESP32-S3 RGB parallel panel (PSRAM framebuffer + internal SRAM bounce buffer) */
    esp_lcd_rgb_panel_config_t rgb_cfg = {
        .clk_src = LCD_CLK_SRC_DEFAULT,
        .timings = {
            .pclk_hz = 12 * 1000 * 1000, /* 12 MHz avoids PSRAM/Wi-Fi DMA underrun */
            .h_res = HALDOC_LCD_H_RES,
            .v_res = HALDOC_LCD_V_RES,
            .hsync_front_porch = HALDOC_LCD_HSYNC_FP,
            .hsync_pulse_width = HALDOC_LCD_HSYNC_PW,
            .hsync_back_porch = HALDOC_LCD_HSYNC_BP,
            .vsync_front_porch = HALDOC_LCD_VSYNC_FP,
            .vsync_pulse_width = HALDOC_LCD_VSYNC_PW,
            .vsync_back_porch = HALDOC_LCD_VSYNC_BP,
            .flags.pclk_active_neg = 1,
        },
        .data_width = 16,
        .bits_per_pixel = 16,
        .num_fbs = 1,
        .bounce_buffer_size_px = HALDOC_LCD_H_RES * 10,
        .psram_trans_align = 64,
        .hsync_gpio_num = HALDOC_LCD_PIN_HSYNC,
        .vsync_gpio_num = HALDOC_LCD_PIN_VSYNC,
        .de_gpio_num = HALDOC_LCD_PIN_DE,
        .pclk_gpio_num = HALDOC_LCD_PIN_PCLK,
        .disp_gpio_num = -1,
        .data_gpio_nums = {
            HALDOC_LCD_PIN_B0, HALDOC_LCD_PIN_B1, HALDOC_LCD_PIN_B2, HALDOC_LCD_PIN_B3, HALDOC_LCD_PIN_B4,
            HALDOC_LCD_PIN_G0, HALDOC_LCD_PIN_G1, HALDOC_LCD_PIN_G2, HALDOC_LCD_PIN_G3, HALDOC_LCD_PIN_G4, HALDOC_LCD_PIN_G5,
            HALDOC_LCD_PIN_R0, HALDOC_LCD_PIN_R1, HALDOC_LCD_PIN_R2, HALDOC_LCD_PIN_R3, HALDOC_LCD_PIN_R4,
        },
        .flags.fb_in_psram = 1,
    };
    ESP_RETURN_ON_ERROR(esp_lcd_new_rgb_panel(&rgb_cfg, &s_panel_handle), TAG, "new rgb panel");
    ESP_RETURN_ON_ERROR(esp_lcd_panel_init(s_panel_handle), TAG, "rgb panel init");

    /* 6. LVGL v8.3 init with PSRAM double draw buffers */
    lv_init();
    size_t buf_pixels = HALDOC_LCD_H_RES * 80;
    lv_color_t *buf1 = heap_caps_malloc(buf_pixels * sizeof(lv_color_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    lv_color_t *buf2 = heap_caps_malloc(buf_pixels * sizeof(lv_color_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    ESP_RETURN_ON_FALSE(buf1 && buf2, ESP_ERR_NO_MEM, TAG, "lvgl draw buf alloc");
    lv_disp_draw_buf_init(&s_disp_buf, buf1, buf2, buf_pixels);

    lv_disp_drv_init(&s_disp_drv);
    s_disp_drv.hor_res = HALDOC_LCD_H_RES;
    s_disp_drv.ver_res = HALDOC_LCD_V_RES;
    s_disp_drv.flush_cb = lvgl_flush_cb;
    s_disp_drv.draw_buf = &s_disp_buf;
    s_disp_drv.user_data = s_panel_handle;
    lv_disp_drv_register(&s_disp_drv);

    lv_indev_drv_init(&s_indev_drv);
    s_indev_drv.type = LV_INDEV_TYPE_POINTER;
    s_indev_drv.read_cb = lvgl_touch_read;
    s_indev_drv.gesture_limit = 60;
    lv_indev_drv_register(&s_indev_drv);

    const esp_timer_create_args_t tick_args = {
        .callback = lvgl_tick_cb,
        .name = "lv_tick",
    };
    esp_timer_handle_t tick_timer;
    ESP_RETURN_ON_ERROR(esp_timer_create(&tick_args, &tick_timer), TAG, "lvgl tick create");
    ESP_RETURN_ON_ERROR(esp_timer_start_periodic(tick_timer, 2000), TAG, "lvgl tick start");

    /* 7. Rotary encoder + PCF8574 button task */
    ESP_RETURN_ON_ERROR(encoder_init(), TAG, "encoder init");
    xTaskCreatePinnedToCore(input_task, "input_task", 3072, NULL, 5, NULL, 0);

    /* 8. Load display settings from NVS & turn backlight on */
    {
        nvs_handle_t h;
        uint8_t ao = 0;
        uint8_t hnp = 1;
        uint8_t han = 0;
        if (nvs_open("halodial", NVS_READONLY, &h) == ESP_OK) {
            if (nvs_get_u8(h, "always_on", &ao) == ESP_OK) {
                s_always_on = (ao != 0);
            }
            if (nvs_get_u8(h, "home_np", &hnp) == ESP_OK) {
                s_home_now_playing = (hnp != 0);
            }
            if (nvs_get_u8(h, "home_analog", &han) == ESP_OK) {
                s_home_analog = (han != 0);
            }
            nvs_close(h);
        }
    }
    portENTER_CRITICAL(&s_bl_mux);
    s_last_activity_ms = now_ms();
    s_sleep_guard_until_ms = 0;
    s_sleeping = false;
    s_bl_cur = (float)s_bl_percent;
    s_bl_target = (float)s_bl_percent;
    s_bl_ramp_dur_ms = 0;
    s_pulse_rem = 0;
    portEXIT_CRITICAL(&s_bl_mux);
    backlight_apply_duty(s_gamma_lut[s_bl_percent]);

    ESP_LOGI(TAG, "Board HAL ready (480x480 ST7701S + CST816S + PCF8574 + EC28A)");
    return ESP_OK;
}
