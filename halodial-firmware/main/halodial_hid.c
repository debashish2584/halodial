/*
 * halodial_hid.c — TinyUSB composite HID Consumer Control + CDC ACM serial.
 *
 * Exposes:
 *   - Interface 0/1: CDC virtual COM port (keeps USB serial available)
 *   - Interface 2:   HID Consumer Control (Vol+/-, Mute, Play/Pause, Next, Prev)
 */
#include "halodial_hid.h"

#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

#include "esp_log.h"
#include "tinyusb.h"
#include "class/hid/hid_device.h"

static const char *TAG = "halodial_hid";

#define REPORT_ID_CONSUMER  1
#define HID_QUEUE_LEN       32

enum {
    ITF_NUM_CDC = 0,
    ITF_NUM_CDC_DATA,
    ITF_NUM_HID,
    ITF_NUM_TOTAL
};

#define EPNUM_CDC_NOTIF     0x81
#define EPNUM_CDC_OUT       0x02
#define EPNUM_CDC_IN        0x82
#define EPNUM_HID           0x83

#define TUSB_DESC_TOTAL_LEN (TUD_CONFIG_DESC_LEN + TUD_CDC_DESC_LEN + TUD_HID_DESC_LEN)

static const uint8_t s_hid_report_desc[] = {
    TUD_HID_REPORT_DESC_CONSUMER(HID_REPORT_ID(REPORT_ID_CONSUMER)),
};

static const uint8_t s_cfg_desc[] = {
    TUD_CONFIG_DESCRIPTOR(1, ITF_NUM_TOTAL, 0, TUSB_DESC_TOTAL_LEN,
                          TUSB_DESC_CONFIG_ATT_REMOTE_WAKEUP, 250),
    TUD_CDC_DESCRIPTOR(ITF_NUM_CDC, 4, EPNUM_CDC_NOTIF, 8, EPNUM_CDC_OUT, EPNUM_CDC_IN, 64),
    TUD_HID_DESCRIPTOR(ITF_NUM_HID, 5, false, sizeof(s_hid_report_desc), EPNUM_HID, 16, 10),
};

static const char *s_str_desc[] = {
    (const char[]){ 0x09, 0x04 },   /* 0: English (0x0409) */
    "HaloDial",                      /* 1: Manufacturer */
    "HaloDial Rotary Controller",    /* 2: Product */
    "HD0001",                        /* 3: Serial */
    "HaloDial Serial",               /* 4: CDC Interface */
    "HaloDial Media HID",            /* 5: HID Interface */
};

static QueueHandle_t s_hid_queue = NULL;

/* ---------------- Required TinyUSB HID callbacks ---------------- */
uint8_t const *tud_hid_descriptor_report_cb(uint8_t instance)
{
    (void)instance;
    return s_hid_report_desc;
}

uint16_t tud_hid_get_report_cb(uint8_t instance, uint8_t report_id,
                               hid_report_type_t report_type,
                               uint8_t *buffer, uint16_t reqlen)
{
    (void)instance; (void)report_id; (void)report_type; (void)buffer; (void)reqlen;
    return 0;
}

void tud_hid_set_report_cb(uint8_t instance, uint8_t report_id,
                           hid_report_type_t report_type,
                           uint8_t const *buffer, uint16_t bufsize)
{
    (void)instance; (void)report_id; (void)report_type; (void)buffer; (void)bufsize;
}

/* ---------------- Worker task ---------------- */
static void hid_task(void *arg)
{
    (void)arg;
    uint16_t usage = 0;

    while (1) {
        if (xQueueReceive(s_hid_queue, &usage, portMAX_DELAY) == pdTRUE) {
            if (!tud_mounted() || !tud_hid_ready()) {
                continue;
            }
            /* Press */
            tud_hid_report(REPORT_ID_CONSUMER, &usage, sizeof(usage));
            vTaskDelay(pdMS_TO_TICKS(14));
            /* Release */
            uint16_t zero = 0;
            if (tud_mounted() && tud_hid_ready()) {
                tud_hid_report(REPORT_ID_CONSUMER, &zero, sizeof(zero));
            }
            vTaskDelay(pdMS_TO_TICKS(10));
        }
    }
}

static void enqueue_usage(uint16_t usage)
{
    if (s_hid_queue) {
        xQueueSend(s_hid_queue, &usage, 0);
    }
}

/* ---------------- Public API ---------------- */
esp_err_t halodial_hid_init(void)
{
    s_hid_queue = xQueueCreate(HID_QUEUE_LEN, sizeof(uint16_t));
    if (!s_hid_queue) return ESP_ERR_NO_MEM;

    const tinyusb_config_t tusb_cfg = {
        .device_descriptor = NULL,
        .string_descriptor = s_str_desc,
        .string_descriptor_count = sizeof(s_str_desc) / sizeof(s_str_desc[0]),
        .external_phy = false,
        .configuration_descriptor = s_cfg_desc,
    };

    esp_err_t err = tinyusb_driver_install(&tusb_cfg);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "tinyusb_driver_install failed: %s", esp_err_to_name(err));
        return err;
    }

    xTaskCreatePinnedToCore(hid_task, "hid_task", 3072, NULL, 5, NULL, 1);
    ESP_LOGI(TAG, "TinyUSB composite HID (Consumer Control) + CDC ready");
    return ESP_OK;
}

bool halodial_hid_is_mounted(void)
{
    return tud_mounted();
}

void halodial_hid_volume_step(int32_t steps)
{
    if (steps == 0) return;
    uint16_t usage = (steps > 0) ? HID_USAGE_CONSUMER_VOLUME_INCREMENT
                                 : HID_USAGE_CONSUMER_VOLUME_DECREMENT;
    int count = (steps > 0) ? (int)steps : (int)(-steps);
    if (count > 8) count = 8;
    for (int i = 0; i < count; i++) {
        enqueue_usage(usage);
    }
}

void halodial_hid_play_pause(void)
{
    enqueue_usage(HID_USAGE_CONSUMER_PLAY_PAUSE);
}

void halodial_hid_mute(void)
{
    enqueue_usage(HID_USAGE_CONSUMER_MUTE);
}

void halodial_hid_next(void)
{
    enqueue_usage(HID_USAGE_CONSUMER_SCAN_NEXT_TRACK);
}

void halodial_hid_prev(void)
{
    enqueue_usage(HID_USAGE_CONSUMER_SCAN_PREVIOUS_TRACK);
}
