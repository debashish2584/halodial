/*
 * halodial_main.c — HaloDial firmware entry point (K7 build-verification blinky).
 *
 * v1.0 scope (admin lock, seq 40): WiZ light control, USB HID media transport,
 * desk clock + weather. This skeleton only proves the ESP-IDF v5.3 toolchain
 * end-to-end on esp32s3; real main app lands in K4.
 */
#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"

static const char *TAG = "halodial";

void app_main(void)
{
    ESP_LOGI(TAG, "HaloDial firmware skeleton — ESP-IDF toolchain verification");
    while (1) {
        /* Heartbeat log stands in for the LED until K4 lands real IO init. */
        ESP_LOGI(TAG, "alive");
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}
