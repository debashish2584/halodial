/*
 * halodial_wiz.c — Local Philips WiZ smart light discovery & control (UDP :38899).
 */
#include "halodial_wiz.h"
#include "halodial_net.h"

#include <arpa/inet.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#include "cJSON.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "nvs.h"

#define WIZ_NVS_NS "wiz_names"

static const char *TAG = "halodial_wiz";

#define WIZ_UDP_PORT        38899
#define WIZ_RATE_LIMIT_MS   60     /* ~16.6 Hz max while turning knob */
#define WIZ_DISCOVER_MS     3500

/* Temporary hardcoded MAC -> friendly name map (until portal rename UI lands) */
typedef struct {
    const char *mac;
    const char *name;
} wiz_name_map_t;

static const wiz_name_map_t s_known_names[] = {
    { "9877d5d769ec", "Balcony Light" },
    { "9877d5f94a72", "Desk Light" },
};

static SemaphoreHandle_t s_wiz_mutex = NULL;
static TaskHandle_t s_wiz_task_handle = NULL;
static halodial_wiz_bulb_t s_bulbs[WIZ_MAX_BULBS];
static int s_bulb_count = 0;

static volatile bool s_discover_req = true;
static volatile bool s_sync_req = false;
static volatile uint32_t s_wiz_seq = 0;
static volatile bool s_cmd_dirty[WIZ_MAX_BULBS];
static int64_t s_last_cmd_ms[WIZ_MAX_BULBS] = { 0 };
static char s_pending_json[WIZ_MAX_BULBS][160];
/* Keep large UDP RX/scratch buffers static (single wiz_task -> saves >1.8 KB stack!) */
static char s_disc_rx[1024];
static char s_loop_rx[512];
static char s_sync_ips[WIZ_MAX_BULBS][16];
static char s_cmd_payload[160];

static inline int64_t now_ms(void)
{
    return esp_timer_get_time() / 1000;
}

static void resolve_name(const char *mac, bool is_rgb, char *out, size_t out_len)
{
    /* 1. Check NVS custom name keyed by permanent MAC */
    nvs_handle_t h;
    if (nvs_open(WIZ_NVS_NS, NVS_READONLY, &h) == ESP_OK) {
        size_t len = out_len;
        if (nvs_get_str(h, mac, out, &len) == ESP_OK && out[0] != '\0') {
            nvs_close(h);
            return;
        }
        nvs_close(h);
    }

    /* 2. Default known fallback map */
    for (size_t i = 0; i < sizeof(s_known_names) / sizeof(s_known_names[0]); i++) {
        if (strcasecmp(mac, s_known_names[i].mac) == 0) {
            strncpy(out, s_known_names[i].name, out_len - 1);
            out[out_len - 1] = '\0';
            return;
        }
    }
    const char *tail = (strlen(mac) >= 4) ? (mac + strlen(mac) - 4) : mac;
    snprintf(out, out_len, "%s %s", is_rgb ? "RGB" : "TW", tail);
}

esp_err_t halodial_wiz_rename_bulb(const char *mac, const char *name)
{
    if (!mac || mac[0] == '\0' || !name || name[0] == '\0') {
        return ESP_ERR_INVALID_ARG;
    }

    nvs_handle_t h;
    esp_err_t err = nvs_open(WIZ_NVS_NS, NVS_READWRITE, &h);
    if (err != ESP_OK) return err;
    err = nvs_set_str(h, mac, name);
    if (err == ESP_OK) {
        err = nvs_commit(h);
    }
    nvs_close(h);

    if (err == ESP_OK) {
        xSemaphoreTake(s_wiz_mutex, portMAX_DELAY);
        for (int i = 0; i < s_bulb_count; i++) {
            if (strcasecmp(s_bulbs[i].mac, mac) == 0) {
                strncpy(s_bulbs[i].name, name, sizeof(s_bulbs[i].name) - 1);
                s_bulbs[i].name[sizeof(s_bulbs[i].name) - 1] = '\0';
                break;
            }
        }
        xSemaphoreGive(s_wiz_mutex);
        ESP_LOGI(TAG, "Renamed '%s' -> '%s' (saved in NVS)", mac, name);
    }
    return err;
}

static int find_or_add_bulb_locked(const char *mac)
{
    for (int i = 0; i < s_bulb_count; i++) {
        if (strcasecmp(s_bulbs[i].mac, mac) == 0) {
            return i;
        }
    }
    if (s_bulb_count >= WIZ_MAX_BULBS) {
        return -1;
    }
    int idx = s_bulb_count++;
    memset(&s_bulbs[idx], 0, sizeof(s_bulbs[idx]));
    s_bulbs[idx].valid = true;
    s_bulbs[idx].dimming = 50;
    s_bulbs[idx].temp_k = 4000;
    s_bulbs[idx].r = 255;
    s_bulbs[idx].g = 255;
    s_bulbs[idx].b = 255;
    strncpy(s_bulbs[idx].mac, mac, sizeof(s_bulbs[idx].mac) - 1);
    return idx;
}

static void send_udp(int sock, const char *ip, const char *payload)
{
    struct sockaddr_in dest = { 0 };
    dest.sin_family = AF_INET;
    dest.sin_port = htons(WIZ_UDP_PORT);
    dest.sin_addr.s_addr = inet_addr(ip);
    sendto(sock, payload, strlen(payload), 0, (struct sockaddr *)&dest, sizeof(dest));
}

static void parse_wiz_reply(const char *ip, const char *json)
{
    cJSON *root = cJSON_Parse(json);
    if (!root) return;

    cJSON *method = cJSON_GetObjectItem(root, "method");
    cJSON *res = cJSON_GetObjectItem(root, "result");
    if (!cJSON_IsString(method) || !res) {
        cJSON_Delete(root);
        return;
    }

    cJSON *mac_j = cJSON_GetObjectItem(res, "mac");
    if (!cJSON_IsString(mac_j) || mac_j->valuestring[0] == '\0') {
        cJSON_Delete(root);
        return;
    }

    xSemaphoreTake(s_wiz_mutex, portMAX_DELAY);
    int idx = find_or_add_bulb_locked(mac_j->valuestring);
    if (idx >= 0) {
        halodial_wiz_bulb_t *b = &s_bulbs[idx];
        b->online = true;
        strncpy(b->ip, ip, sizeof(b->ip) - 1);

        if (strcmp(method->valuestring, "getSystemConfig") == 0) {
            cJSON *mod = cJSON_GetObjectItem(res, "moduleName");
            if (cJSON_IsString(mod)) {
                strncpy(b->module, mod->valuestring, sizeof(b->module) - 1);
                b->is_rgb = (strstr(b->module, "RGB") != NULL);
            }
            resolve_name(b->mac, b->is_rgb, b->name, sizeof(b->name));
            ESP_LOGI(TAG, "Discovered '%s' (%s) at %s [%s, %s]",
                     b->name, b->mac, b->ip, b->module, b->is_rgb ? "RGB+TW" : "TW");
        } else if (strcmp(method->valuestring, "getPilot") == 0) {
            /* Guard against stale getPilot replies rubber-banding active user commands */
            if (!s_cmd_dirty[idx] && (now_ms() - s_last_cmd_ms[idx]) >= 600) {
                cJSON *st = cJSON_GetObjectItem(res, "state");
                cJSON *dim = cJSON_GetObjectItem(res, "dimming");
                cJSON *temp = cJSON_GetObjectItem(res, "temp");
                cJSON *r = cJSON_GetObjectItem(res, "r");
                cJSON *g = cJSON_GetObjectItem(res, "g");
                cJSON *bl = cJSON_GetObjectItem(res, "b");
                if (cJSON_IsBool(st)) b->state = cJSON_IsTrue(st);
                if (cJSON_IsNumber(dim)) b->dimming = (uint8_t)dim->valueint;
                if (cJSON_IsNumber(temp)) b->temp_k = (uint16_t)temp->valueint;
                if (cJSON_IsNumber(r) && cJSON_IsNumber(g) && cJSON_IsNumber(bl)) {
                    b->r = (uint8_t)r->valueint;
                    b->g = (uint8_t)g->valueint;
                    b->b = (uint8_t)bl->valueint;
                    if (b->r || b->g || b->b) {
                        b->is_rgb = true;
                    }
                }
                s_wiz_seq++;
            }
            if (b->name[0] == '\0') {
                resolve_name(b->mac, b->is_rgb, b->name, sizeof(b->name));
            }
        }
    }
    xSemaphoreGive(s_wiz_mutex);
    cJSON_Delete(root);
}

static void run_discovery(int sock)
{
    ESP_LOGI(TAG, "Broadcasting WiZ UDP discovery on :%d...", WIZ_UDP_PORT);
    static const char *cfg_msg = "{\"method\":\"getSystemConfig\",\"params\":{}}";
    static const char *pilot_msg = "{\"method\":\"getPilot\",\"params\":{}}";

    for (int pass = 0; pass < 2; pass++) {
        send_udp(sock, "255.255.255.255", cfg_msg);
        vTaskDelay(pdMS_TO_TICKS(100));
        send_udp(sock, "255.255.255.255", pilot_msg);

        int64_t end = now_ms() + (WIZ_DISCOVER_MS / 2);
        while (now_ms() < end) {
            struct sockaddr_in src = { 0 };
            socklen_t slen = sizeof(src);
            int n = recvfrom(sock, s_disc_rx, sizeof(s_disc_rx) - 1, 0, (struct sockaddr *)&src, &slen);
            if (n > 0) {
                s_disc_rx[n] = '\0';
                char ip[16];
                inet_ntop(AF_INET, &src.sin_addr, ip, sizeof(ip));
                parse_wiz_reply(ip, s_disc_rx);
            }
        }
    }
    ESP_LOGI(TAG, "Discovery done — %d WiZ light(s) found", halodial_wiz_get_count());
}

static void wiz_task(void *arg)
{
    (void)arg;
    int sock = -1;
    bool was_connected = false;
    int64_t last_send_ms[WIZ_MAX_BULBS] = { 0 };

    while (1) {
        halodial_net_status_t net;
        halodial_net_get_status(&net);

        if (!net.wifi_connected) {
            was_connected = false;
            if (sock >= 0) {
                close(sock);
                sock = -1;
            }
            vTaskDelay(pdMS_TO_TICKS(500));
            continue;
        }

        if (!was_connected) {
            was_connected = true;
            s_discover_req = true;
        }

        if (sock < 0) {
            sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_IP);
            if (sock >= 0) {
                int bcast = 1;
                setsockopt(sock, SOL_SOCKET, SO_BROADCAST, &bcast, sizeof(bcast));
                /* Short 30 ms recv timeout so instant getPilot sync & knob commands stay ultra-responsive */
                struct timeval tv = { .tv_sec = 0, .tv_usec = 30000 };
                setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
            } else {
                vTaskDelay(pdMS_TO_TICKS(1000));
                continue;
            }
        }

        if (s_discover_req) {
            s_discover_req = false;
            s_sync_req = false;
            run_discovery(sock);
            s_wiz_seq++;
        }

        /* Fast unicast live status poll (triggered when entering Light screen or every 3 s while viewing) */
        if (s_sync_req) {
            s_sync_req = false;
            int64_t ts = now_ms();
            int cnt_now = 0;
            memset(s_sync_ips, 0, sizeof(s_sync_ips));
            xSemaphoreTake(s_wiz_mutex, portMAX_DELAY);
            cnt_now = s_bulb_count;
            for (int i = 0; i < cnt_now; i++) {
                if (s_bulbs[i].online && s_bulbs[i].ip[0] &&
                    !s_cmd_dirty[i] && (ts - s_last_cmd_ms[i]) >= 700) {
                    strncpy(s_sync_ips[i], s_bulbs[i].ip, sizeof(s_sync_ips[i]) - 1);
                }
            }
            xSemaphoreGive(s_wiz_mutex);

            if (cnt_now == 0) {
                run_discovery(sock);
                s_wiz_seq++;
            } else {
                static const char *pilot_msg = "{\"method\":\"getPilot\",\"params\":{}}";
                for (int i = 0; i < cnt_now; i++) {
                    if (s_sync_ips[i][0]) {
                        send_udp(sock, s_sync_ips[i], pilot_msg);
                    }
                }
            }
        }

        /* Flush any pending rate-limited setPilot commands */
        int64_t t = now_ms();
        for (int i = 0; i < WIZ_MAX_BULBS; i++) {
            if (s_cmd_dirty[i] && (t - last_send_ms[i]) >= WIZ_RATE_LIMIT_MS) {
                char ip[16] = { 0 };
                s_cmd_payload[0] = '\0';
                xSemaphoreTake(s_wiz_mutex, portMAX_DELAY);
                if (i < s_bulb_count && s_bulbs[i].online) {
                    strncpy(ip, s_bulbs[i].ip, sizeof(ip) - 1);
                    strncpy(s_cmd_payload, s_pending_json[i], sizeof(s_cmd_payload) - 1);
                    s_cmd_payload[sizeof(s_cmd_payload) - 1] = '\0';
                }
                s_cmd_dirty[i] = false;
                xSemaphoreGive(s_wiz_mutex);

                if (ip[0] && s_cmd_payload[0]) {
                    send_udp(sock, ip, s_cmd_payload);
                    last_send_ms[i] = t;
                }
            }
        }

        /* Drain all available UDP replies (getPilot responses arrive in ~3-10 ms on LAN) */
        for (int rcnt = 0; rcnt < 8; rcnt++) {
            struct sockaddr_in src = { 0 };
            socklen_t slen = sizeof(src);
            int flags = (rcnt == 0) ? 0 : MSG_DONTWAIT;
            int n = recvfrom(sock, s_loop_rx, sizeof(s_loop_rx) - 1, flags, (struct sockaddr *)&src, &slen);
            if (n <= 0) break;
            s_loop_rx[n] = '\0';
            char ip[16];
            inet_ntop(AF_INET, &src.sin_addr, ip, sizeof(ip));
            parse_wiz_reply(ip, s_loop_rx);
        }

        vTaskDelay(pdMS_TO_TICKS(10));
    }
}

/* ---------------- Public API ---------------- */
esp_err_t halodial_wiz_init(void)
{
    s_wiz_mutex = xSemaphoreCreateMutex();
    if (!s_wiz_mutex) return ESP_ERR_NO_MEM;
    xTaskCreatePinnedToCore(wiz_task, "wiz_task", 8192, NULL, 4, &s_wiz_task_handle, 0);
    return ESP_OK;
}

uint32_t halodial_wiz_get_stack_hwm(void)
{
    if (!s_wiz_task_handle) return 0;
    return (uint32_t)uxTaskGetStackHighWaterMark(s_wiz_task_handle);
}

void halodial_wiz_trigger_discovery(void)
{
    s_discover_req = true;
}

void halodial_wiz_request_sync(void)
{
    s_sync_req = true;
}

uint32_t halodial_wiz_get_seq(void)
{
    return s_wiz_seq;
}

int halodial_wiz_get_count(void)
{
    int c;
    xSemaphoreTake(s_wiz_mutex, portMAX_DELAY);
    c = s_bulb_count;
    xSemaphoreGive(s_wiz_mutex);
    return c;
}

bool halodial_wiz_get_bulb(int index, halodial_wiz_bulb_t *out)
{
    if (!out || index < 0) return false;
    bool ok = false;
    xSemaphoreTake(s_wiz_mutex, portMAX_DELAY);
    if (index < s_bulb_count && s_bulbs[index].valid) {
        *out = s_bulbs[index];
        ok = true;
    }
    xSemaphoreGive(s_wiz_mutex);
    return ok;
}

void halodial_wiz_set_power(int index, bool on)
{
    if (index < 0) return;
    xSemaphoreTake(s_wiz_mutex, portMAX_DELAY);
    if (index < s_bulb_count) {
        s_bulbs[index].state = on;
        snprintf(s_pending_json[index], sizeof(s_pending_json[index]),
                 "{\"method\":\"setPilot\",\"params\":{\"state\":%s}}",
                 on ? "true" : "false");
        s_last_cmd_ms[index] = now_ms();
        s_cmd_dirty[index] = true;
    }
    xSemaphoreGive(s_wiz_mutex);
}

void halodial_wiz_set_dimming(int index, uint8_t dimming)
{
    if (index < 0) return;
    if (dimming < 10) dimming = 10;
    if (dimming > 100) dimming = 100;
    xSemaphoreTake(s_wiz_mutex, portMAX_DELAY);
    if (index < s_bulb_count) {
        s_bulbs[index].state = true;
        s_bulbs[index].dimming = dimming;
        /* Preserve active RGB or temp — only send state + dimming */
        snprintf(s_pending_json[index], sizeof(s_pending_json[index]),
                 "{\"method\":\"setPilot\",\"params\":{\"state\":true,\"dimming\":%u}}",
                 (unsigned)dimming);
        s_last_cmd_ms[index] = now_ms();
        s_cmd_dirty[index] = true;
    }
    xSemaphoreGive(s_wiz_mutex);
}

void halodial_wiz_set_temp(int index, uint16_t temp_k)
{
    if (index < 0) return;
    if (temp_k < 2200) temp_k = 2200;
    if (temp_k > 6500) temp_k = 6500;
    xSemaphoreTake(s_wiz_mutex, portMAX_DELAY);
    if (index < s_bulb_count) {
        s_bulbs[index].state = true;
        s_bulbs[index].temp_k = temp_k;
        snprintf(s_pending_json[index], sizeof(s_pending_json[index]),
                 "{\"method\":\"setPilot\",\"params\":{\"state\":true,\"temp\":%u,\"dimming\":%u}}",
                 (unsigned)temp_k, (unsigned)s_bulbs[index].dimming);
        s_last_cmd_ms[index] = now_ms();
        s_cmd_dirty[index] = true;
    }
    xSemaphoreGive(s_wiz_mutex);
}

void halodial_wiz_set_rgb(int index, uint8_t r, uint8_t g, uint8_t b)
{
    if (index < 0) return;
    xSemaphoreTake(s_wiz_mutex, portMAX_DELAY);
    if (index < s_bulb_count) {
        s_bulbs[index].state = true;
        s_bulbs[index].r = r;
        s_bulbs[index].g = g;
        s_bulbs[index].b = b;
        snprintf(s_pending_json[index], sizeof(s_pending_json[index]),
                 "{\"method\":\"setPilot\",\"params\":{\"state\":true,\"r\":%u,\"g\":%u,\"b\":%u,\"dimming\":%u}}",
                 (unsigned)r, (unsigned)g, (unsigned)b, (unsigned)s_bulbs[index].dimming);
        s_last_cmd_ms[index] = now_ms();
        s_cmd_dirty[index] = true;
    }
    xSemaphoreGive(s_wiz_mutex);
}

void halodial_wiz_set_scene(int index, uint8_t scene_id, uint8_t dimming)
{
    if (index < 0) return;
    if (dimming < 10) dimming = 10;
    if (dimming > 100) dimming = 100;
    xSemaphoreTake(s_wiz_mutex, portMAX_DELAY);
    if (index < s_bulb_count) {
        s_bulbs[index].state = true;
        s_bulbs[index].dimming = dimming;
        snprintf(s_pending_json[index], sizeof(s_pending_json[index]),
                 "{\"method\":\"setPilot\",\"params\":{\"state\":true,\"sceneId\":%u,\"dimming\":%u}}",
                 (unsigned)scene_id, (unsigned)dimming);
        s_last_cmd_ms[index] = now_ms();
        s_cmd_dirty[index] = true;
    }
    xSemaphoreGive(s_wiz_mutex);
}
