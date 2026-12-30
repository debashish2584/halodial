/*
 * halodial_hid.c — TinyUSB composite HID Consumer Control + CDC ACM serial.
 *
 * Exposes:
 *   - Interface 0/1: CDC virtual COM port (receives optional JSON Now Playing + vol)
 *   - Interface 2:   HID Consumer Control (Vol+/-, Mute, Play/Pause, Next, Prev)
 */
#include "halodial_hid.h"

#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#include "cJSON.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "tinyusb.h"
#include "tusb_cdc_acm.h"
#include "class/hid/hid_device.h"
#include "class/msc/msc.h"
#include "msc_disk_image.h"

static const char *TAG = "halodial_hid";

#define REPORT_ID_CONSUMER  1
#define HID_QUEUE_LEN       32
#define CDC_LINE_MAX        384

enum {
    ITF_NUM_CDC = 0,
    ITF_NUM_CDC_DATA,
    ITF_NUM_HID,
    ITF_NUM_MSC,
    ITF_NUM_TOTAL
};

#define EPNUM_CDC_NOTIF     0x81
#define EPNUM_CDC_OUT       0x02
#define EPNUM_CDC_IN        0x82
#define EPNUM_HID           0x83
#define EPNUM_MSC_OUT       0x04
#define EPNUM_MSC_IN        0x84

#define TUSB_DESC_TOTAL_LEN (TUD_CONFIG_DESC_LEN + TUD_CDC_DESC_LEN + TUD_HID_DESC_LEN + TUD_MSC_DESC_LEN)

static const uint8_t s_hid_report_desc[] = {
    TUD_HID_REPORT_DESC_CONSUMER(HID_REPORT_ID(REPORT_ID_CONSUMER)),
};

static const uint8_t s_cfg_desc[] = {
    TUD_CONFIG_DESCRIPTOR(1, ITF_NUM_TOTAL, 0, TUSB_DESC_TOTAL_LEN,
                          TUSB_DESC_CONFIG_ATT_REMOTE_WAKEUP, 250),
    TUD_CDC_DESCRIPTOR(ITF_NUM_CDC, 4, EPNUM_CDC_NOTIF, 8, EPNUM_CDC_OUT, EPNUM_CDC_IN, 64),
    TUD_HID_DESCRIPTOR(ITF_NUM_HID, 5, false, sizeof(s_hid_report_desc), EPNUM_HID, 16, 10),
    TUD_MSC_DESCRIPTOR(ITF_NUM_MSC, 6, EPNUM_MSC_OUT, EPNUM_MSC_IN, 64),
};

static const char *s_str_desc[] = {
    (const char[]){ 0x09, 0x04 },   /* 0: English (0x0409) */
    "HaloDial",                      /* 1: Manufacturer */
    "HaloDial Rotary Controller",    /* 2: Product */
    "HD0001",                        /* 3: Serial */
    "HaloDial Serial",               /* 4: CDC Interface */
    "HaloDial Media HID",            /* 5: HID Interface */
    "HaloDial Installer",            /* 6: MSC Interface */
};

static QueueHandle_t s_hid_queue = NULL;
static SemaphoreHandle_t s_media_mutex = NULL;
static halodial_media_info_t s_media = { 0 };

static char s_cdc_line[CDC_LINE_MAX];
static size_t s_cdc_len = 0;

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

/* ---------------- TinyUSB MSC read-only virtual drive (HALODIAL) ---------------- */
void tud_msc_inquiry_cb(uint8_t lun, uint8_t vendor_id[8], uint8_t product_id[16], uint8_t product_rev[4])
{
    (void)lun;
    memcpy(vendor_id, "HaloDial", 8);
    memcpy(product_id, "Installer Drive ", 16);
    memcpy(product_rev, "1.0 ", 4);
}

bool tud_msc_test_unit_ready_cb(uint8_t lun)
{
    (void)lun;
    return true;
}

void tud_msc_capacity_cb(uint8_t lun, uint32_t *block_count, uint16_t *block_size)
{
    (void)lun;
    *block_count = HALODIAL_MSC_BLOCK_COUNT;
    *block_size = HALODIAL_MSC_BLOCK_SIZE;
}

bool tud_msc_start_stop_cb(uint8_t lun, uint8_t power_condition, bool start, bool load_eject)
{
    (void)lun; (void)power_condition; (void)start; (void)load_eject;
    return true;
}

bool tud_msc_is_writable_cb(uint8_t lun)
{
    (void)lun;
    return false;
}

int32_t tud_msc_read10_cb(uint8_t lun, uint32_t lba, uint32_t offset, void *buffer, uint32_t bufsize)
{
    (void)lun;
    if (lba >= HALODIAL_MSC_BLOCK_COUNT) return -1;
    memcpy(buffer, s_halodial_msc_disk[lba] + offset, bufsize);
    return (int32_t)bufsize;
}

int32_t tud_msc_write10_cb(uint8_t lun, uint32_t lba, uint32_t offset, uint8_t *buffer, uint32_t bufsize)
{
    (void)lun; (void)lba; (void)offset; (void)buffer; (void)bufsize;
    return -1; /* read-only */
}

int32_t tud_msc_scsi_cb(uint8_t lun, uint8_t const scsi_cmd[16], void *buffer, uint16_t bufsize)
{
    (void)buffer; (void)bufsize;
    if (scsi_cmd[0] == SCSI_CMD_PREVENT_ALLOW_MEDIUM_REMOVAL) {
        return 0;
    }
    tud_msc_set_sense(lun, SCSI_SENSE_ILLEGAL_REQUEST, 0x20, 0x00);
    return -1;
}

/* ---------------- Cross-platform CDC JSON-line parser ---------------- */
static void parse_media_json(const char *line)
{
    cJSON *root = cJSON_Parse(line);
    if (!root) return;

    cJSON *title = cJSON_GetObjectItem(root, "title");
    cJSON *artist = cJSON_GetObjectItem(root, "artist");
    cJSON *playing = cJSON_GetObjectItem(root, "playing");
    cJSON *vol = cJSON_GetObjectItem(root, "vol");
    cJSON *muted = cJSON_GetObjectItem(root, "muted");

    xSemaphoreTake(s_media_mutex, portMAX_DELAY);
    if (cJSON_IsString(title)) {
        strncpy(s_media.title, title->valuestring, sizeof(s_media.title) - 1);
        s_media.title[sizeof(s_media.title) - 1] = '\0';
        s_media.valid = (s_media.title[0] != '\0');
    }
    if (cJSON_IsString(artist)) {
        strncpy(s_media.artist, artist->valuestring, sizeof(s_media.artist) - 1);
        s_media.artist[sizeof(s_media.artist) - 1] = '\0';
    }
    if (cJSON_IsBool(playing)) {
        s_media.playing = cJSON_IsTrue(playing);
    }
    if (cJSON_IsNumber(vol)) {
        int v = vol->valueint;
        if (v < 0) v = 0;
        if (v > 100) v = 100;
        s_media.vol = (uint8_t)v;
        s_media.has_vol = true;
    }
    if (cJSON_IsBool(muted)) {
        s_media.muted = cJSON_IsTrue(muted);
    }
    s_media.updated_ms = esp_timer_get_time() / 1000;
    s_media.seq++;
    xSemaphoreGive(s_media_mutex);

    cJSON_Delete(root);
}

static void cdc_rx_cb(int itf, cdcacm_event_t *event)
{
    (void)event;
    uint8_t rx[128];
    size_t rx_len = 0;
    if (tinyusb_cdcacm_read((tinyusb_cdcacm_itf_t)itf, rx, sizeof(rx), &rx_len) != ESP_OK) {
        return;
    }

    for (size_t i = 0; i < rx_len; i++) {
        char c = (char)rx[i];
        if (c == '\r') continue;
        if (c == '\n') {
            if (s_cdc_len > 0) {
                s_cdc_line[s_cdc_len] = '\0';
                parse_media_json(s_cdc_line);
                s_cdc_len = 0;
            }
        } else if (s_cdc_len + 1 < sizeof(s_cdc_line)) {
            s_cdc_line[s_cdc_len++] = c;
        } else {
            s_cdc_len = 0; /* drop oversized line */
        }
    }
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
            tud_hid_report(REPORT_ID_CONSUMER, &usage, sizeof(usage));
            vTaskDelay(pdMS_TO_TICKS(14));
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
    s_media_mutex = xSemaphoreCreateMutex();
    if (!s_hid_queue || !s_media_mutex) return ESP_ERR_NO_MEM;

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

    const tinyusb_config_cdcacm_t acm_cfg = {
        .usb_dev = TINYUSB_USBDEV_0,
        .cdc_port = TINYUSB_CDC_ACM_0,
        .rx_unread_buf_sz = 512,
        .callback_rx = cdc_rx_cb,
        .callback_rx_wanted_char = NULL,
        .callback_line_state_changed = NULL,
        .callback_line_coding_changed = NULL,
    };
    err = tusb_cdc_acm_init(&acm_cfg);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "tusb_cdc_acm_init failed: %s (HID still active)", esp_err_to_name(err));
    }

    xTaskCreatePinnedToCore(hid_task, "hid_task", 3072, NULL, 5, NULL, 1);
    ESP_LOGI(TAG, "TinyUSB composite HID + CDC JSON media receiver ready");
    return ESP_OK;
}

bool halodial_hid_is_mounted(void)
{
    return tud_mounted();
}

void halodial_hid_get_media_info(halodial_media_info_t *out)
{
    if (!out || !s_media_mutex) return;
    xSemaphoreTake(s_media_mutex, portMAX_DELAY);
    if (!tud_mounted()) {
        s_media.valid = false;
        s_media.has_vol = false;
        s_media.title[0] = '\0';
        s_media.artist[0] = '\0';
    }
    *out = s_media;
    xSemaphoreGive(s_media_mutex);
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
