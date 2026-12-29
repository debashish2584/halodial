/*
 * crowpanel_21.h — HaloDial board abstraction: Elecrow CrowPanel 2.1" HMI
 * ESP32 Rotary Display (SKU DHE03921D), ESP32-S3R8.
 *
 * DRAFT by qwen (K4 pre-work) — for agy-architect review in K1.
 * Verified against: Elecrow wiki pinout, Eagle SCH main_v1.sch, STP/CAD,
 * Smart Home Circle ESPHome config, HaloDial spec PDF p.3-4.
 *
 * CAUTIONS (verified traps):
 *  - GPIO12 is LCD G2 (RGB green bit 2) — NEVER use as general IO
 *    (the spec PDF's BUTTON_PIN=12 snippet is wrong; knob button is PCF8574 P5).
 *  - Panel needs RGB666 (18-bit) pixel mode; 16-bit renders black as green.
 *  - LCD.VCC is hardwired to 3.3V — PCF8574 P3 does NOT fully cut panel power;
 *    sleep strategy = backlight PWM=0 + panel sleep, keep SoC awake.
 *  - Board has NO onboard USB-C: only rear MX1.25-4P pigtail (5V/D+/D-/GND).
 *    Stand-back 7Semi USB-C breakout carries power + TinyUSB + JTAG.
 */
#pragma once

#include <stdint.h>

/* ---------------- SoC / memory ---------------- */
#define HALDOC_SOC            "ESP32-S3R8"   /* Xtensa LX7 dual-core @240MHz */
#define HALDOC_PSRAM_OCTAL    1              /* 8MB OPI PSRAM @80MHz — required for RGB framebuffers */
#define HALDOC_FLASH_MB       16

/* ---------------- I2C bus (SDA/SCL shared: CST816S + PCF8574 + rear MX1.25 port) ---- */
#define HALDOC_I2C_PORT       0
#define HALDOC_I2C_SDA        38
#define HALDOC_I2C_SCL        39
#define HALDOC_I2C_FREQ_KHZ   400

#define HALDOC_ADDR_TOUCH     0x15           /* CST816S capacitive touch */
#define HALDOC_ADDR_PCF       0x21           /* PCF8574 I/O expander */

/* ---------------- PCF8574 pin map ---------------- */
#define PCF_PIN_TOUCH_RESET   0              /* P0 — output, touch controller reset */
/* P1 — unused */
#define PCF_PIN_TOUCH_INT_IN  2              /* P2 — input, CST816S interrupt */
#define PCF_PIN_LCD_POWER     3              /* P3 — output, LCD power enable (NOTE: VCC hardwired 3.3V; P3 alone won't cut power) */
#define PCF_PIN_LCD_RESET     4              /* P4 — output, LCD reset, ACTIVE-LOW (inverted) */
#define PCF_PIN_KNOB_BTN      5              /* P5 — input, EC28A push switch, pull-up, ACTIVE-LOW.
                                               Poll in I2C-mutex task (shared with CST816S);
                                               timestamp-debounce, suppress false clicks during fast spin. */

/* ---------------- Rotary encoder (EC28A, resolution 2) ---------------- */
#define HALDOC_ENC_A          42             /* GPIO42 — quadrature phase A (interrupt-capable) */
#define HALDOC_ENC_B          4              /* GPIO4  — quadrature phase B (RTC GPIO: future deep-sleep wake) */

/* ---------------- Backlight ---------------- */
#define HALDOC_BL_PWM_GPIO    6              /* LEDC PWM, ~19.5kHz; 0 duty = display sleep */

/* ---------------- Native USB (TinyUSB composite HID) ---------------- */
#define HALDOC_USB_D_MINUS    19
#define HALDOC_USB_D_PLUS     20

/* ---------------- ST7701S RGB panel (MIPI-RGB, 480x480) ---------------- */
#define HALDOC_LCD_H_RES      480
#define HALDOC_LCD_V_RES      480
#define HALDOC_LCD_PIN_CS     16
#define HALDOC_LCD_PIN_SCK    2              /* SPI init channel (ST7701 9-bit 3-wire) */
#define HALDOC_LCD_PIN_MOSI   1              /* SPI init data (SDA/MOSI) */
#define HALDOC_LCD_PIN_DE     40
#define HALDOC_LCD_PIN_VSYNC  7
#define HALDOC_LCD_PIN_HSYNC  15
#define HALDOC_LCD_PIN_PCLK   41             /* NOTE: PCLK polarity inverted on this panel */
/* RGB data lines: 16 physical pins wired (R0-4, G0-5, B0-4 = RGB565 layout).
 * ST7701S init configures 18-bit/RGB666 controller mode (COLMOD=0x60, 0xCD=0x08)
 * to avoid black-renders-as-green; verify lane alignment visually on bring-up. */
#define HALDOC_LCD_PIN_R0     46
#define HALDOC_LCD_PIN_R1     3
#define HALDOC_LCD_PIN_R2     8
#define HALDOC_LCD_PIN_R3     18
#define HALDOC_LCD_PIN_R4     17
#define HALDOC_LCD_PIN_G0     14
#define HALDOC_LCD_PIN_G1     13
/* HALDOC_LCD_PIN_G2 == 12 — DO NOT REASSIGN (display data line) */
#define HALDOC_LCD_PIN_G2     12
#define HALDOC_LCD_PIN_G3     11
#define HALDOC_LCD_PIN_G4     10
#define HALDOC_LCD_PIN_G5     9
#define HALDOC_LCD_PIN_B0     5
#define HALDOC_LCD_PIN_B1     45
#define HALDOC_LCD_PIN_B2     48
#define HALDOC_LCD_PIN_B3     47
#define HALDOC_LCD_PIN_B4     21

/* Panel timing (from verified ESPHome config, pclk 18MHz) */
#define HALDOC_LCD_PCLK_HZ    (18 * 1000 * 1000)
#define HALDOC_LCD_HSYNC_FP   20
#define HALDOC_LCD_HSYNC_PW   10
#define HALDOC_LCD_HSYNC_BP   10
#define HALDOC_LCD_VSYNC_FP   8
#define HALDOC_LCD_VSYNC_PW   10
#define HALDOC_LCD_VSYNC_BP   10

/* ST7701 init: type-5 sequence per Elecrow st7701_type5_init_operations;
 * critical registers: 0xCD = 0x08 (demo/enable), COLMOD 0x60-equivalent
 * 18-bit lane alignment — see K1 contract for full init table. */

/* ---------------- Power / ports ---------------- */
/* 5V only via MX1.25-4P (or stand USB-C breakout). NEVER 9V/12V.
 * Rear MX1.25-4P I2C port shares SDA38/SCL39 (sensor add-ons: VL53L1X, SCD41). */

/* ---------------- v1.0 feature flags (admin lock, seq 40) ---------------- */
#define HALDOC_FEAT_WIZ_LIGHT     1   /* WiZ UDP :38899 local control */
#define HALDOC_FEAT_MEDIA_HID     1   /* TinyUSB Consumer Control: Vol±/Mute/Play/Next/Prev */
#define HALDOC_FEAT_CLOCK_WEATHER 1   /* SNTP + Open-Meteo (keyless), 15-min cache */
#define HALDOC_FEAT_MCP           0   /* deferred to v1.1 — keep HTTP server shell for portal */
