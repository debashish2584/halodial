/*
 * halodial_photos.c — 20-photo 480x480 JPEG slideshow on 4MB SPIFFS partition.
 */
#include "halodial_photos.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_spiffs.h"
#include "esp_timer.h"
#include "jpeg_decoder.h"
#include "nvs.h"

static const char *TAG = "halodial_photos";

#define PHOTOS_MOUNT "/photos"
#define PHOTOS_PART  "photos"
#define NVS_NS       "halodial"

static SemaphoreHandle_t s_mutex = NULL;
static bool s_mounted = false;
static uint8_t *s_rgb_buf = NULL;
static lv_img_dsc_t s_img_dsc;
static bool s_has_img = false;

static uint16_t s_interval_sec = 30; /* 0 = off */
static int s_cur_idx = -1;
static int64_t s_last_change_ms = 0;
static volatile bool s_reload_needed = false;
static volatile uint32_t s_img_gen = 0;

static inline int64_t now_ms(void)
{
    return esp_timer_get_time() / 1000;
}

static bool is_valid_name(const char *name)
{
    if (!name || name[0] == '\0' || strlen(name) >= 16) return false;
    if (strstr(name, "..") || strchr(name, '/') || strchr(name, '\\')) return false;
    const char *ext = strrchr(name, '.');
    return (ext && strcasecmp(ext, ".jpg") == 0);
}

static int cmp_names(const void *a, const void *b)
{
    return strcmp((const char *)a, (const char *)b);
}

static int list_locked(char names[][16], int max_out)
{
    if (!s_mounted) return 0;
    DIR *d = opendir(PHOTOS_MOUNT);
    if (!d) return 0;
    int cnt = 0;
    struct dirent *ent;
    while ((ent = readdir(d)) != NULL && cnt < max_out) {
        if (is_valid_name(ent->d_name)) {
            strncpy(names[cnt], ent->d_name, 15);
            names[cnt][15] = '\0';
            cnt++;
        }
    }
    closedir(d);
    if (cnt > 1) {
        qsort(names, cnt, 16, cmp_names);
    }
    return cnt;
}

/* Precomputed radial vignette LUT indexed by ((dx*dx + dy*dy) >> 9) (clamped 0..255).
 * Gives 170/255 near upper-center and tapers smoothly to 58/255 at outer perimeter (r=240). */
static const uint8_t s_vig_lut[256] = {
    170, 167, 165, 162, 160, 157, 155, 153, 150, 148, 146, 144, 142, 140, 138, 136,
    134, 133, 131, 129, 127, 126, 124, 122, 121, 119, 117, 116, 114, 113, 111, 110,
    109, 107, 106, 105, 103, 102, 101,  99,  98,  97,  96,  95,  94,  92,  91,  90,
     89,  88,  87,  86,  85,  84,  83,  83,  82,  81,  80,  79,  78,  77,  77,  76,
     75,  74,  74,  73,  72,  72,  71,  70,  70,  69,  69,  68,  68,  67,  67,  66,
     66,  65,  65,  64,  64,  63,  63,  63,  62,  62,  62,  61,  61,  61,  60,  60,
     60,  60,  60,  59,  59,  59,  59,  59,  59,  58,  58,  58,  58,  58,  58,  58,
     58,  58,  58,  58,  58,  58,  58,  58,  58,  58,  58,  58,  58,  58,  58,  58,
     58,  58,  58,  58,  58,  58,  58,  58,  58,  58,  58,  58,  58,  58,  58,  58,
     58,  58,  58,  58,  58,  58,  58,  58,  58,  58,  58,  58,  58,  58,  58,  58,
     58,  58,  58,  58,  58,  58,  58,  58,  58,  58,  58,  58,  58,  58,  58,  58,
     58,  58,  58,  58,  58,  58,  58,  58,  58,  58,  58,  58,  58,  58,  58,  58,
     58,  58,  58,  58,  58,  58,  58,  58,  58,  58,  58,  58,  58,  58,  58,  58,
     58,  58,  58,  58,  58,  58,  58,  58,  58,  58,  58,  58,  58,  58,  58,  58,
     58,  58,  58,  58,  58,  58,  58,  58,  58,  58,  58,  58,  58,  58,  58,  58,
     58,  58,  58,  58,  58,  58,  58,  58,  58,  58,  58,  58,  58,  58,  58,  58
};

static void apply_vignette_rgb565(uint16_t *pixels, uint16_t w, uint16_t h)
{
    const int32_t cx = (int32_t)(w / 2);
    const int32_t cy = (int32_t)((h * 9) / 20); /* upper-center (y=216 for 480p) */
    const int32_t y_bot = (int32_t)((h * 200) / 480);
    const int32_t bot_span = ((int32_t)h > y_bot) ? ((int32_t)h - y_bot) : 1;

    for (int32_t y = 0; y < (int32_t)h; y++) {
        uint16_t *row = pixels + (size_t)y * (size_t)w;
        int32_t dy = y - cy;
        int32_t dy2 = dy * dy;
        /* Gentle bottom-half vertical darkening (y > 200) for weather & Now Playing pills */
        uint32_t v_scale = (y > y_bot)
            ? (uint32_t)(256 - ((y - y_bot) * 100) / bot_span)
            : 256u;

        for (int32_t x = 0; x < (int32_t)w; x++) {
            int32_t dx = x - cx;
            uint32_t idx = (uint32_t)(dx * dx + dy2) >> 9;
            if (idx > 255u) idx = 255u;
            uint32_t f = ((uint32_t)s_vig_lut[idx] * v_scale) >> 8;

            uint16_t px = row[x];
            uint32_t r = ((uint32_t)(px >> 11) * f) >> 8;
            uint32_t g = ((uint32_t)((px >> 5) & 0x3Fu) * f) >> 8;
            uint32_t b = ((uint32_t)(px & 0x1Fu) * f) >> 8;
            row[x] = (uint16_t)((r << 11) | (g << 5) | b);
        }
    }
}

static bool decode_file_locked(const char *name)
{
    if (!s_mounted || !s_rgb_buf || !name) return false;

    char path[40];
    snprintf(path, sizeof(path), PHOTOS_MOUNT "/%s", name);
    struct stat st;
    if (stat(path, &st) != 0 || st.st_size <= 0 || st.st_size > HALODIAL_PHOTO_MAX_BYTES) {
        ESP_LOGW(TAG, "Skip invalid photo %s (%ld bytes)", path, (long)st.st_size);
        return false;
    }

    uint8_t *jpg = heap_caps_malloc((size_t)st.st_size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!jpg) return false;

    FILE *f = fopen(path, "rb");
    if (!f) {
        free(jpg);
        return false;
    }
    size_t rd = fread(jpg, 1, (size_t)st.st_size, f);
    fclose(f);
    if (rd != (size_t)st.st_size) {
        free(jpg);
        return false;
    }

    esp_jpeg_image_output_t out_info = { 0 };
    esp_jpeg_image_cfg_t cfg = {
        .indata = jpg,
        .indata_size = (uint32_t)rd,
        .outbuf = s_rgb_buf,
        .outbuf_size = HALODIAL_PHOTO_W * HALODIAL_PHOTO_H * 2,
        .out_format = JPEG_IMAGE_FORMAT_RGB565,
        .out_scale = JPEG_IMAGE_SCALE_0,
        .flags = { .swap_color_bytes = 0 },
    };

    esp_err_t err = esp_jpeg_decode(&cfg, &out_info);
    free(jpg);
    if (err != ESP_OK || out_info.width == 0 || out_info.height == 0) {
        ESP_LOGW(TAG, "JPEG decode failed for %s: %s", name, esp_err_to_name(err));
        return false;
    }

    apply_vignette_rgb565((uint16_t *)(void *)s_rgb_buf, out_info.width, out_info.height);

    s_img_dsc.header.always_zero = 0;
    s_img_dsc.header.cf = LV_IMG_CF_TRUE_COLOR;
    s_img_dsc.header.w = out_info.width;
    s_img_dsc.header.h = out_info.height;
    s_img_dsc.data_size = (uint32_t)(out_info.width * out_info.height * 2);
    s_img_dsc.data = s_rgb_buf;
    s_has_img = true;

    ESP_LOGI(TAG, "Decoded %s (%ux%u)", name, (unsigned)out_info.width, (unsigned)out_info.height);
    return true;
}

esp_err_t halodial_photos_init(void)
{
    s_mutex = xSemaphoreCreateMutex();
    if (!s_mutex) return ESP_ERR_NO_MEM;

    s_rgb_buf = heap_caps_malloc(HALODIAL_PHOTO_W * HALODIAL_PHOTO_H * 2,
                                 MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!s_rgb_buf) {
        ESP_LOGE(TAG, "Failed to allocate PSRAM photo buffer");
        return ESP_ERR_NO_MEM;
    }

    esp_vfs_spiffs_conf_t conf = {
        .base_path = PHOTOS_MOUNT,
        .partition_label = PHOTOS_PART,
        .max_files = HALODIAL_MAX_PHOTOS + 4,
        .format_if_mount_failed = true,
    };
    esp_err_t err = esp_vfs_spiffs_register(&conf);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "SPIFFS mount failed: %s", esp_err_to_name(err));
        return err;
    }
    s_mounted = true;

    size_t total = 0, used = 0;
    esp_spiffs_info(PHOTOS_PART, &total, &used);
    ESP_LOGI(TAG, "Mounted /photos SPIFFS (%u / %u KB used)", (unsigned)(used / 1024), (unsigned)(total / 1024));

    /* Load saved slideshow interval */
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) == ESP_OK) {
        uint16_t iv = 30;
        if (nvs_get_u16(h, "slide_sec", &iv) == ESP_OK) {
            s_interval_sec = iv;
        }
        nvs_close(h);
    }

    /* Decode first photo right away if present (runs before LVGL starts) */
    char names[HALODIAL_MAX_PHOTOS][16];
    int cnt = list_locked(names, HALODIAL_MAX_PHOTOS);
    if (cnt > 0 && s_interval_sec > 0) {
        if (decode_file_locked(names[0])) {
            s_cur_idx = 0;
            s_last_change_ms = now_ms();
            s_img_gen++;
        }
    }
    ESP_LOGI(TAG, "Photos ready: %d stored, interval=%us", cnt, (unsigned)s_interval_sec);
    return ESP_OK;
}

int halodial_photos_get_count(void)
{
    char names[HALODIAL_MAX_PHOTOS][16];
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    int c = list_locked(names, HALODIAL_MAX_PHOTOS);
    xSemaphoreGive(s_mutex);
    return c;
}

int halodial_photos_list(char names[][16], int max_out)
{
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    int c = list_locked(names, max_out);
    xSemaphoreGive(s_mutex);
    return c;
}

esp_err_t halodial_photos_save(const uint8_t *jpeg_data, size_t len, char *out_name, size_t out_len)
{
    if (!s_mounted || !jpeg_data || len == 0 || len > HALODIAL_PHOTO_MAX_BYTES) {
        return ESP_ERR_INVALID_ARG;
    }

    xSemaphoreTake(s_mutex, portMAX_DELAY);
    char names[HALODIAL_MAX_PHOTOS][16];
    int cnt = list_locked(names, HALODIAL_MAX_PHOTOS);
    if (cnt >= HALODIAL_MAX_PHOTOS) {
        xSemaphoreGive(s_mutex);
        return ESP_ERR_NO_MEM;
    }

    /* Pick first unused slot p01.jpg .. p20.jpg */
    char fname[16] = { 0 };
    for (int slot = 1; slot <= HALODIAL_MAX_PHOTOS; slot++) {
        snprintf(fname, sizeof(fname), "p%02d.jpg", slot);
        bool exists = false;
        for (int i = 0; i < cnt; i++) {
            if (strcmp(names[i], fname) == 0) {
                exists = true;
                break;
            }
        }
        if (!exists) break;
    }

    char path[40];
    snprintf(path, sizeof(path), PHOTOS_MOUNT "/%s", fname);
    FILE *f = fopen(path, "wb");
    if (!f) {
        xSemaphoreGive(s_mutex);
        return ESP_FAIL;
    }
    size_t wr = fwrite(jpeg_data, 1, len, f);
    fclose(f);
    if (wr != len) {
        unlink(path);
        xSemaphoreGive(s_mutex);
        return ESP_FAIL;
    }

    if (out_name && out_len > 0) {
        strncpy(out_name, fname, out_len - 1);
        out_name[out_len - 1] = '\0';
    }

    /* Defer JPEG decode to main/LVGL thread to avoid racing with rendering */
    if (!s_has_img && s_interval_sec > 0) {
        s_reload_needed = true;
    }
    xSemaphoreGive(s_mutex);
    ESP_LOGI(TAG, "Saved photo %s (%u bytes)", fname, (unsigned)len);
    return ESP_OK;
}

esp_err_t halodial_photos_delete(const char *name)
{
    if (!is_valid_name(name)) return ESP_ERR_INVALID_ARG;
    char path[40];
    snprintf(path, sizeof(path), PHOTOS_MOUNT "/%s", name);
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    int rc = unlink(path);
    if (rc == 0) {
        s_reload_needed = true;
    }
    xSemaphoreGive(s_mutex);
    return (rc == 0) ? ESP_OK : ESP_ERR_NOT_FOUND;
}

esp_err_t halodial_photos_clear(void)
{
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    char names[HALODIAL_MAX_PHOTOS][16];
    int cnt = list_locked(names, HALODIAL_MAX_PHOTOS);
    for (int i = 0; i < cnt; i++) {
        char path[40];
        snprintf(path, sizeof(path), PHOTOS_MOUNT "/%s", names[i]);
        unlink(path);
    }
    s_reload_needed = true;
    xSemaphoreGive(s_mutex);
    return ESP_OK;
}

void halodial_photos_set_interval(uint16_t seconds)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_u16(h, "slide_sec", seconds);
        nvs_commit(h);
        nvs_close(h);
    }
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    s_interval_sec = seconds;
    s_reload_needed = true;
    xSemaphoreGive(s_mutex);
}

uint16_t halodial_photos_get_interval(void)
{
    return s_interval_sec;
}

const lv_img_dsc_t *halodial_photos_get_current_img(void)
{
    return s_has_img ? &s_img_dsc : NULL;
}

uint32_t halodial_photos_get_generation(void)
{
    return s_img_gen;
}

bool halodial_photos_show_index(int index)
{
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    char names[HALODIAL_MAX_PHOTOS][16];
    int cnt = list_locked(names, HALODIAL_MAX_PHOTOS);
    bool ok = false;
    if (cnt > 0) {
        int idx = ((index % cnt) + cnt) % cnt;
        ok = decode_file_locked(names[idx]);
        if (ok) {
            s_cur_idx = idx;
            s_last_change_ms = now_ms();
            s_img_gen++;
        }
    }
    xSemaphoreGive(s_mutex);
    return ok;
}

bool halodial_photos_tick(void)
{
    int64_t t = now_ms();
    bool reload = s_reload_needed;
    uint16_t iv = s_interval_sec;

    if (!reload) {
        if (iv == 0) return false;
        if (s_has_img && (t - s_last_change_ms) < (int64_t)iv * 1000LL) {
            return false;
        }
    }

    xSemaphoreTake(s_mutex, portMAX_DELAY);
    reload = s_reload_needed;
    s_reload_needed = false;
    iv = s_interval_sec;
    bool changed = false;

    if (iv == 0) {
        if (s_has_img) {
            s_has_img = false;
            s_cur_idx = -1;
            s_img_gen++;
            changed = true;
        }
        xSemaphoreGive(s_mutex);
        return changed;
    }

    char names[HALODIAL_MAX_PHOTOS][16];
    int cnt = list_locked(names, HALODIAL_MAX_PHOTOS);
    if (cnt == 0) {
        if (s_has_img) {
            s_has_img = false;
            s_cur_idx = -1;
            s_img_gen++;
            changed = true;
        }
        xSemaphoreGive(s_mutex);
        return changed;
    }

    int target = reload ? ((s_cur_idx >= 0 && s_cur_idx < cnt) ? s_cur_idx : 0)
                        : ((s_cur_idx + 1) % cnt);
    if (reload || !s_has_img || target != s_cur_idx) {
        if (decode_file_locked(names[target])) {
            s_cur_idx = target;
            s_last_change_ms = t;
            s_img_gen++;
            changed = true;
        }
    }
    xSemaphoreGive(s_mutex);
    return changed;
}
