/*
 * halodial_net.c — NVS config, HaloDial-Setup captive portal, SNTP clock,
 *                  and keyless Open-Meteo weather client (15-min cache).
 *
 * No Wi-Fi passwords are ever hardcoded; first boot launches SoftAP
 * "HaloDial-Setup" (open) at http://192.168.4.1/ to enter Wi-Fi, city,
 * coordinates, and POSIX timezone. Hold the knob/face for 3 s anytime
 * to reopen the setup portal.
 */
#include "halodial_net.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#include "cJSON.h"
#include "esp_crt_bundle.h"
#include "esp_event.h"
#include "esp_http_client.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_sntp.h"
#include "esp_wifi.h"
#include "nvs.h"
#include "nvs_flash.h"

static const char *TAG = "halodial_net";

#define NVS_NS              "halodial"
#define PORTAL_SSID         "HaloDial-Setup"
#define WX_INTERVAL_SEC     (15 * 60)
#define GEO_INTERVAL_SEC    (2 * 60 * 60)
#define WX_STALE_AFTER_SEC  (45 * 60)
#define WX_HTTP_BUF_MAX     2048

#define WIFI_CONNECTED_BIT  BIT0
#define WIFI_FAIL_BIT       BIT1
#define GEO_REFRESH_BIT     BIT2

typedef struct {
    char ssid[33];
    char pass[65];
    char city[48];
    char tz[48];
    float lat;
    float lon;
    bool valid;
} net_cfg_t;

static SemaphoreHandle_t s_state_mutex = NULL;
static EventGroupHandle_t s_wifi_ev = NULL;
static esp_netif_t *s_sta_netif = NULL;
static esp_netif_t *s_ap_netif = NULL;
static httpd_handle_t s_httpd = NULL;

static net_cfg_t s_cfg = { 0 };
static halodial_net_status_t s_status = { 0 };
static halodial_weather_t s_wx = { 0 };
static int s_retry_count = 0;
static volatile bool s_ever_connected = false;
static volatile bool s_sta_need_reconnect = false;

/* ---------------- WMO weather code descriptions ---------------- */
static const char *wmo_to_text(int code)
{
    if (code == 0) return "Clear";
    if (code == 1) return "Mostly Clear";
    if (code == 2) return "Partly Cloudy";
    if (code == 3) return "Overcast";
    if (code == 45 || code == 48) return "Fog";
    if (code >= 51 && code <= 57) return "Drizzle";
    if (code >= 61 && code <= 67) return "Rain";
    if (code >= 71 && code <= 77) return "Snow";
    if (code >= 80 && code <= 82) return "Showers";
    if (code >= 85 && code <= 86) return "Snow Showers";
    if (code >= 95) return "Thunderstorm";
    return "Cloudy";
}

/* ---------------- NVS helpers ---------------- */
static void nvs_load_all(void)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) != ESP_OK) {
        return;
    }

    size_t len;
    len = sizeof(s_cfg.ssid);
    if (nvs_get_str(h, "ssid", s_cfg.ssid, &len) == ESP_OK && s_cfg.ssid[0] != '\0') {
        s_cfg.valid = true;
    }
    len = sizeof(s_cfg.pass);
    (void)nvs_get_str(h, "pass", s_cfg.pass, &len);
    len = sizeof(s_cfg.city);
    if (nvs_get_str(h, "city", s_cfg.city, &len) != ESP_OK) {
        strncpy(s_cfg.city, "Local", sizeof(s_cfg.city) - 1);
    }
    len = sizeof(s_cfg.tz);
    if (nvs_get_str(h, "tz", s_cfg.tz, &len) != ESP_OK) {
        strncpy(s_cfg.tz, "UTC0", sizeof(s_cfg.tz) - 1);
    }

    char lat_s[24] = { 0 }, lon_s[24] = { 0 };
    len = sizeof(lat_s);
    if (nvs_get_str(h, "lat", lat_s, &len) == ESP_OK) {
        s_cfg.lat = strtof(lat_s, NULL);
    } else {
        s_cfg.lat = 28.6139f; /* default: New Delhi */
    }
    len = sizeof(lon_s);
    if (nvs_get_str(h, "lon", lon_s, &len) == ESP_OK) {
        s_cfg.lon = strtof(lon_s, NULL);
    } else {
        s_cfg.lon = 77.2090f;
    }

    /* Cached weather fallback */
    int32_t wx_temp_x10 = 0;
    int32_t wx_code = 0;
    int64_t wx_epoch = 0;
    if (nvs_get_i32(h, "wx_t10", &wx_temp_x10) == ESP_OK &&
        nvs_get_i32(h, "wx_code", &wx_code) == ESP_OK &&
        nvs_get_i64(h, "wx_ts", &wx_epoch) == ESP_OK) {
        s_wx.valid = true;
        s_wx.stale = true;
        s_wx.temp_c = (float)wx_temp_x10 / 10.0f;
        s_wx.weather_code = (int)wx_code;
        strncpy(s_wx.condition, wmo_to_text(s_wx.weather_code), sizeof(s_wx.condition) - 1);
        s_wx.updated_epoch = wx_epoch;
    }

    nvs_close(h);
}

static esp_err_t nvs_save_cfg(const net_cfg_t *cfg)
{
    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NS, NVS_READWRITE, &h);
    if (err != ESP_OK) return err;

    char lat_s[24], lon_s[24];
    snprintf(lat_s, sizeof(lat_s), "%.4f", cfg->lat);
    snprintf(lon_s, sizeof(lon_s), "%.4f", cfg->lon);

    nvs_set_str(h, "ssid", cfg->ssid);
    nvs_set_str(h, "pass", cfg->pass);
    nvs_set_str(h, "city", cfg->city);
    nvs_set_str(h, "tz", cfg->tz);
    nvs_set_str(h, "lat", lat_s);
    nvs_set_str(h, "lon", lon_s);
    err = nvs_commit(h);
    nvs_close(h);
    return err;
}

static void nvs_save_weather(const halodial_weather_t *wx)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_i32(h, "wx_t10", (int32_t)(wx->temp_c * 10.0f));
    nvs_set_i32(h, "wx_code", (int32_t)wx->weather_code);
    nvs_set_i64(h, "wx_ts", wx->updated_epoch);
    nvs_commit(h);
    nvs_close(h);
}

/* ---------------- Form URL-decoding helper ---------------- */
static int hex_val(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static void url_decode(char *dst, size_t dst_len, const char *src)
{
    size_t di = 0;
    for (size_t si = 0; src[si] != '\0' && di + 1 < dst_len; si++) {
        if (src[si] == '+') {
            dst[di++] = ' ';
        } else if (src[si] == '%' && src[si + 1] && src[si + 2]) {
            int hi = hex_val(src[si + 1]);
            int lo = hex_val(src[si + 2]);
            if (hi >= 0 && lo >= 0) {
                dst[di++] = (char)((hi << 4) | lo);
                si += 2;
            } else {
                dst[di++] = src[si];
            }
        } else {
            dst[di++] = src[si];
        }
    }
    dst[di] = '\0';
}

static bool form_get_field(const char *body, const char *key, char *out, size_t out_len)
{
    size_t klen = strlen(key);
    const char *p = body;
    while (p && *p) {
        if (strncmp(p, key, klen) == 0 && p[klen] == '=') {
            const char *val = p + klen + 1;
            const char *end = strchr(val, '&');
            size_t vlen = end ? (size_t)(end - val) : strlen(val);
            char tmp[160];
            if (vlen >= sizeof(tmp)) vlen = sizeof(tmp) - 1;
            memcpy(tmp, val, vlen);
            tmp[vlen] = '\0';
            url_decode(out, out_len, tmp);
            return true;
        }
        p = strchr(p, '&');
        if (p) p++;
    }
    return false;
}

/* ---------------- Captive portal HTTP server ---------------- */
static const char PORTAL_HTML[] =
    "<!DOCTYPE html><html><head><meta charset='utf-8'>"
    "<meta name='viewport' content='width=device-width,initial-scale=1'>"
    "<title>HaloDial Setup</title>"
    "<style>body{font-family:system-ui,sans-serif;background:#10141c;color:#eef2f7;"
    "max-width:380px;margin:24px auto;padding:16px}h2{margin:0 0 8px}"
    "label{display:block;font-size:13px;color:#9aa4b2;margin:12px 0 4px}"
    "input{width:100%;box-sizing:border-box;padding:10px;border-radius:8px;"
    "border:1px solid #2b3444;background:#1a2230;color:#fff;font-size:15px}"
    "button{width:100%;margin-top:20px;padding:12px;border:0;border-radius:10px;"
    "background:#38bdf8;color:#06131d;font-weight:700;font-size:16px;cursor:pointer}"
    ".row{display:flex;gap:10px}.row>div{flex:1}</style></head><body>"
    "<h2>HaloDial Setup</h2>"
    "<p style='color:#9aa4b2;font-size:13px'>Saved locally in ESP32 NVS. No cloud, no API key.</p>"
    "<form method='POST' action='/save'>"
    "<label>Wi-Fi SSID</label><input name='ssid' required maxlength='32'>"
    "<label>Wi-Fi Password</label><input name='pass' type='password' maxlength='64'>"
    "<label>City Label</label><input name='city' placeholder='Bengaluru' maxlength='47'>"
    "<div class='row'>"
    "<div><label>Latitude</label><input name='lat' placeholder='12.9716'></div>"
    "<div><label>Longitude</label><input name='lon' placeholder='77.5946'></div>"
    "</div>"
    "<label>POSIX Timezone</label><input name='tz' value='IST-5:30' maxlength='47'>"
    "<button type='submit'>Save &amp; Connect</button>"
    "</form></body></html>";

static esp_err_t portal_get_handler(httpd_req_t *req)
{
    httpd_resp_set_type(req, "text/html");
    return httpd_resp_send(req, PORTAL_HTML, HTTPD_RESP_USE_STRLEN);
}

static void reboot_task(void *arg)
{
    (void)arg;
    vTaskDelay(pdMS_TO_TICKS(1200));
    esp_restart();
}

static esp_err_t portal_save_handler(httpd_req_t *req)
{
    char body[512] = { 0 };
    int len = httpd_req_recv(req, body, sizeof(body) - 1);
    if (len <= 0) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Empty body");
        return ESP_FAIL;
    }
    body[len] = '\0';

    net_cfg_t cfg = s_cfg;
    form_get_field(body, "ssid", cfg.ssid, sizeof(cfg.ssid));
    form_get_field(body, "pass", cfg.pass, sizeof(cfg.pass));
    if (!form_get_field(body, "city", cfg.city, sizeof(cfg.city)) || cfg.city[0] == '\0') {
        strncpy(cfg.city, "Local", sizeof(cfg.city) - 1);
    }
    if (!form_get_field(body, "tz", cfg.tz, sizeof(cfg.tz)) || cfg.tz[0] == '\0') {
        strncpy(cfg.tz, "UTC0", sizeof(cfg.tz) - 1);
    }
    char lat_s[24] = { 0 }, lon_s[24] = { 0 };
    if (form_get_field(body, "lat", lat_s, sizeof(lat_s)) && lat_s[0] != '\0') {
        cfg.lat = strtof(lat_s, NULL);
    }
    if (form_get_field(body, "lon", lon_s, sizeof(lon_s)) && lon_s[0] != '\0') {
        cfg.lon = strtof(lon_s, NULL);
    }

    if (cfg.ssid[0] == '\0') {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "SSID required");
        return ESP_FAIL;
    }

    ESP_ERROR_CHECK_WITHOUT_ABORT(nvs_save_cfg(&cfg));
    ESP_LOGI(TAG, "Saved config: ssid='%s' city='%s' tz='%s' (%.4f, %.4f)",
             cfg.ssid, cfg.city, cfg.tz, cfg.lat, cfg.lon);

    httpd_resp_set_type(req, "text/html");
    httpd_resp_sendstr(req,
        "<!DOCTYPE html><html><body style='font-family:system-ui;background:#10141c;"
        "color:#eef2f7;text-align:center;padding:48px'><h2>Saved!</h2>"
        "<p>HaloDial is rebooting and connecting to your Wi-Fi…</p></body></html>");

    xTaskCreate(reboot_task, "reboot_task", 2048, NULL, 5, NULL);
    return ESP_OK;
}

static void start_portal_server(void)
{
    if (s_httpd) return;
    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.stack_size = 6144;
    if (httpd_start(&s_httpd, &cfg) == ESP_OK) {
        static const httpd_uri_t uri_root = {
            .uri = "/", .method = HTTP_GET, .handler = portal_get_handler
        };
        static const httpd_uri_t uri_save = {
            .uri = "/save", .method = HTTP_POST, .handler = portal_save_handler
        };
        httpd_register_uri_handler(s_httpd, &uri_root);
        httpd_register_uri_handler(s_httpd, &uri_save);
        ESP_LOGI(TAG, "Setup portal running at http://192.168.4.1/");
    }
}

void halodial_net_start_portal(void)
{
    s_sta_need_reconnect = false;
    xSemaphoreTake(s_state_mutex, portMAX_DELAY);
    s_status.portal_active = true;
    s_status.wifi_connected = false;
    xSemaphoreGive(s_state_mutex);

    if (!s_ap_netif) {
        s_ap_netif = esp_netif_create_default_wifi_ap();
    }
    wifi_config_t ap_cfg = {
        .ap = {
            .ssid = PORTAL_SSID,
            .ssid_len = (uint8_t)strlen(PORTAL_SSID),
            .channel = 1,
            .password = "",
            .max_connection = 4,
            .authmode = WIFI_AUTH_OPEN,
        },
    };
    esp_wifi_stop();
    esp_wifi_set_mode(WIFI_MODE_AP);
    esp_wifi_set_config(WIFI_IF_AP, &ap_cfg);
    esp_wifi_start();
    start_portal_server();
    ESP_LOGI(TAG, "SoftAP '%s' started — open http://192.168.4.1/", PORTAL_SSID);
}

/* ---------------- Open-Meteo HTTPS weather client ---------------- */
typedef struct {
    char *buf;
    size_t len;
    size_t cap;
} http_buf_t;

static esp_err_t wx_http_ev(esp_http_client_event_t *evt)
{
    http_buf_t *hb = (http_buf_t *)evt->user_data;
    if (evt->event_id == HTTP_EVENT_ON_DATA && hb && evt->data && evt->data_len > 0) {
        size_t copy = (size_t)evt->data_len;
        if (hb->len + copy >= hb->cap) {
            copy = hb->cap - hb->len - 1;
        }
        if (copy > 0) {
            memcpy(hb->buf + hb->len, evt->data, copy);
            hb->len += copy;
            hb->buf[hb->len] = '\0';
        }
    }
    return ESP_OK;
}

static bool fetch_open_meteo(void)
{
    char url[256];
    snprintf(url, sizeof(url),
             "https://api.open-meteo.com/v1/forecast?"
             "latitude=%.4f&longitude=%.4f&current=temperature_2m,weather_code",
             s_cfg.lat, s_cfg.lon);

    char *resp = calloc(1, WX_HTTP_BUF_MAX);
    if (!resp) return false;
    http_buf_t hb = { .buf = resp, .len = 0, .cap = WX_HTTP_BUF_MAX };

    esp_http_client_config_t cfg = {
        .url = url,
        .event_handler = wx_http_ev,
        .user_data = &hb,
        .timeout_ms = 8000,
        .crt_bundle_attach = esp_crt_bundle_attach,
    };
    esp_http_client_handle_t client = esp_http_client_init(&cfg);
    if (!client) {
        free(resp);
        return false;
    }

    esp_err_t err = esp_http_client_perform(client);
    int status = esp_http_client_get_status_code(client);
    esp_http_client_cleanup(client);

    bool ok = false;
    if (err == ESP_OK && status == 200 && hb.len > 0) {
        cJSON *root = cJSON_Parse(resp);
        if (root) {
            cJSON *curr = cJSON_GetObjectItem(root, "current");
            cJSON *temp = curr ? cJSON_GetObjectItem(curr, "temperature_2m") : NULL;
            cJSON *code = curr ? cJSON_GetObjectItem(curr, "weather_code") : NULL;
            if (cJSON_IsNumber(temp) && cJSON_IsNumber(code)) {
                halodial_weather_t wx = {
                    .valid = true,
                    .stale = false,
                    .temp_c = (float)temp->valuedouble,
                    .weather_code = code->valueint,
                    .updated_epoch = (int64_t)time(NULL),
                };
                strncpy(wx.condition, wmo_to_text(wx.weather_code), sizeof(wx.condition) - 1);

                xSemaphoreTake(s_state_mutex, portMAX_DELAY);
                s_wx = wx;
                xSemaphoreGive(s_state_mutex);

                nvs_save_weather(&wx);
                ESP_LOGI(TAG, "Weather updated: %.1f C, %s (code %d)",
                         wx.temp_c, wx.condition, wx.weather_code);
                ok = true;
            }
            cJSON_Delete(root);
        }
    } else {
        ESP_LOGW(TAG, "Open-Meteo fetch failed (err=%s status=%d)", esp_err_to_name(err), status);
    }

    free(resp);
    return ok;
}

/* ---------------- Runtime Geo-IP lookup (keyless HTTPS) ---------------- */
static bool fetch_geo_ip(void)
{
    char *resp = calloc(1, WX_HTTP_BUF_MAX);
    if (!resp) return false;
    http_buf_t hb = { .buf = resp, .len = 0, .cap = WX_HTTP_BUF_MAX };

    esp_http_client_config_t cfg = {
        .url = "https://get.geojs.io/v1/ip/geo.json",
        .event_handler = wx_http_ev,
        .user_data = &hb,
        .timeout_ms = 8000,
        .crt_bundle_attach = esp_crt_bundle_attach,
    };
    esp_http_client_handle_t client = esp_http_client_init(&cfg);
    if (!client) {
        free(resp);
        return false;
    }

    esp_err_t err = esp_http_client_perform(client);
    int status = esp_http_client_get_status_code(client);
    esp_http_client_cleanup(client);

    bool ok = false;
    if (err == ESP_OK && status == 200 && hb.len > 0) {
        cJSON *root = cJSON_Parse(resp);
        if (root) {
            cJSON *city = cJSON_GetObjectItem(root, "city");
            cJSON *lat  = cJSON_GetObjectItem(root, "latitude");
            cJSON *lon  = cJSON_GetObjectItem(root, "longitude");
            if (cJSON_IsString(city) && city->valuestring[0] != '\0' &&
                cJSON_IsString(lat) && cJSON_IsString(lon)) {
                float new_lat = strtof(lat->valuestring, NULL);
                float new_lon = strtof(lon->valuestring, NULL);

                xSemaphoreTake(s_state_mutex, portMAX_DELAY);
                strncpy(s_cfg.city, city->valuestring, sizeof(s_cfg.city) - 1);
                s_cfg.city[sizeof(s_cfg.city) - 1] = '\0';
                s_cfg.lat = new_lat;
                s_cfg.lon = new_lon;

                strncpy(s_status.city, s_cfg.city, sizeof(s_status.city) - 1);
                s_status.city[sizeof(s_status.city) - 1] = '\0';
                s_status.lat = new_lat;
                s_status.lon = new_lon;
                xSemaphoreGive(s_state_mutex);

                (void)nvs_save_cfg(&s_cfg);
                ESP_LOGI(TAG, "Auto-detected location: %s (%.4f, %.4f)",
                         s_cfg.city, s_cfg.lat, s_cfg.lon);
                ok = true;
            }
            cJSON_Delete(root);
        }
    } else {
        ESP_LOGW(TAG, "Geo-IP lookup failed (err=%s status=%d)", esp_err_to_name(err), status);
    }

    free(resp);
    return ok;
}

/* ---------------- SNTP & weather background task ---------------- */
static void sntp_sync_cb(struct timeval *tv)
{
    (void)tv;
    xSemaphoreTake(s_state_mutex, portMAX_DELAY);
    s_status.time_synced = true;
    xSemaphoreGive(s_state_mutex);
    ESP_LOGI(TAG, "SNTP time synchronized");
}

static void net_worker_task(void *arg)
{
    (void)arg;
    bool sntp_started = false;
    int64_t last_wx_try = 0;
    int64_t last_geo_try = 0;

    while (1) {
        EventBits_t bits = xEventGroupGetBits(s_wifi_ev);
        if (bits & WIFI_CONNECTED_BIT) {
            if (!sntp_started) {
                setenv("TZ", s_cfg.tz, 1);
                tzset();
                esp_sntp_setoperatingmode(SNTP_OPMODE_POLL);
                esp_sntp_setservername(0, "time.google.com");
                esp_sntp_setservername(1, "time.cloudflare.com");
                esp_sntp_setservername(2, "pool.ntp.org");
                esp_sntp_set_time_sync_notification_cb(sntp_sync_cb);
                esp_sntp_init();
                sntp_started = true;
            }

            /* Defensive check / fast retry if initial SNTP packet dropped during boot */
            if (time(NULL) > 1700000000) {
                xSemaphoreTake(s_state_mutex, portMAX_DELAY);
                s_status.time_synced = true;
                xSemaphoreGive(s_state_mutex);
            } else {
                static int sntp_wait_loops = 0;
                if (++sntp_wait_loops >= 3) {
                    sntp_wait_loops = 0;
                    ESP_LOGW(TAG, "SNTP still unsynced — retrying");
                    esp_sntp_restart();
                }
            }

            int64_t now_s = (int64_t)time(NULL);
            bool force_geo = (bits & GEO_REFRESH_BIT) != 0;
            if (force_geo || last_geo_try == 0 || (now_s - last_geo_try) >= GEO_INTERVAL_SEC) {
                xEventGroupClearBits(s_wifi_ev, GEO_REFRESH_BIT);
                last_geo_try = now_s;
                if (fetch_geo_ip()) {
                    last_wx_try = 0; /* refresh weather immediately for new city */
                }
            }

            now_s = (int64_t)time(NULL);
            if (last_wx_try == 0 || (now_s - last_wx_try) >= WX_INTERVAL_SEC) {
                last_wx_try = now_s;
                (void)fetch_open_meteo();
            }
        } else if (s_sta_need_reconnect && s_cfg.valid) {
            xSemaphoreTake(s_state_mutex, portMAX_DELAY);
            bool in_portal = s_status.portal_active;
            xSemaphoreGive(s_state_mutex);
            if (!in_portal) {
                s_retry_count++;
                if (!s_ever_connected && s_retry_count > 15) {
                    /* Cold boot failed for >60 s — fall back to setup portal */
                    s_sta_need_reconnect = false;
                    xEventGroupSetBits(s_wifi_ev, WIFI_FAIL_BIT);
                    ESP_LOGW(TAG, "Initial Wi-Fi connect failed — launching %s portal", PORTAL_SSID);
                    halodial_net_start_portal();
                } else {
                    s_sta_need_reconnect = false;
                    ESP_LOGI(TAG, "Retrying Wi-Fi '%s' (attempt %d)...", s_cfg.ssid, s_retry_count);
                    esp_wifi_connect();
                }
            }
        }

        /* Mark cached weather stale if too old */
        xSemaphoreTake(s_state_mutex, portMAX_DELAY);
        if (s_wx.valid && s_status.time_synced && s_wx.updated_epoch > 1700000000) {
            int64_t age = (int64_t)time(NULL) - s_wx.updated_epoch;
            s_wx.stale = (age > WX_STALE_AFTER_SEC);
        }
        xSemaphoreGive(s_state_mutex);

        vTaskDelay(pdMS_TO_TICKS(5000));
    }
}

/* ---------------- Wi-Fi event handler ---------------- */
static void wifi_event_handler(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    (void)data;
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        esp_wifi_connect();
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        xEventGroupClearBits(s_wifi_ev, WIFI_CONNECTED_BIT);
        xSemaphoreTake(s_state_mutex, portMAX_DELAY);
        s_status.wifi_connected = false;
        bool in_portal = s_status.portal_active;
        xSemaphoreGive(s_state_mutex);

        if (!in_portal) {
            if (s_retry_count < 3) {
                s_retry_count++;
                esp_wifi_connect();
            } else {
                /* Defer further retries to net_worker_task (5 s backoff) so router reboots recover */
                s_sta_need_reconnect = true;
            }
        }
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *event = (ip_event_got_ip_t *)data;
        s_retry_count = 0;
        s_ever_connected = true;
        s_sta_need_reconnect = false;
        xEventGroupSetBits(s_wifi_ev, WIFI_CONNECTED_BIT | GEO_REFRESH_BIT);
        xSemaphoreTake(s_state_mutex, portMAX_DELAY);
        s_status.wifi_connected = true;
        s_status.portal_active = false;
        if (event) {
            snprintf(s_status.ip, sizeof(s_status.ip), IPSTR, IP2STR(&event->ip_info.ip));
        }
        xSemaphoreGive(s_state_mutex);
        ESP_LOGI(TAG, "Wi-Fi connected! IP: %s", s_status.ip);
    }
}

/* ---------------- Public API ---------------- */
esp_err_t halodial_net_init(void)
{
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);

    s_state_mutex = xSemaphoreCreateMutex();
    s_wifi_ev = xEventGroupCreate();

    nvs_load_all();

    xSemaphoreTake(s_state_mutex, portMAX_DELAY);
    s_status.configured = s_cfg.valid;
    strncpy(s_status.ssid, s_cfg.ssid, sizeof(s_status.ssid) - 1);
    strncpy(s_status.city, s_cfg.city, sizeof(s_status.city) - 1);
    strncpy(s_status.tz, s_cfg.tz, sizeof(s_status.tz) - 1);
    s_status.lat = s_cfg.lat;
    s_status.lon = s_cfg.lon;
    xSemaphoreGive(s_state_mutex);

    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    s_sta_netif = esp_netif_create_default_wifi_sta();

    wifi_init_config_t wifi_cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&wifi_cfg));
    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, wifi_event_handler, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, wifi_event_handler, NULL));

    if (s_cfg.valid) {
        wifi_config_t sta_cfg = { 0 };
        strncpy((char *)sta_cfg.sta.ssid, s_cfg.ssid, sizeof(sta_cfg.sta.ssid) - 1);
        strncpy((char *)sta_cfg.sta.password, s_cfg.pass, sizeof(sta_cfg.sta.password) - 1);
        sta_cfg.sta.threshold.authmode = s_cfg.pass[0] ? WIFI_AUTH_WPA2_PSK : WIFI_AUTH_OPEN;
        ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
        ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &sta_cfg));
        ESP_ERROR_CHECK(esp_wifi_start());
        ESP_LOGI(TAG, "Connecting to Wi-Fi '%s'...", s_cfg.ssid);
    } else {
        ESP_LOGI(TAG, "No Wi-Fi configured — starting '%s' portal", PORTAL_SSID);
        halodial_net_start_portal();
    }

    xTaskCreatePinnedToCore(net_worker_task, "net_worker", 8192, NULL, 4, NULL, 0);
    return ESP_OK;
}

void halodial_net_get_status(halodial_net_status_t *out)
{
    if (!out) return;
    xSemaphoreTake(s_state_mutex, portMAX_DELAY);
    *out = s_status;
    xSemaphoreGive(s_state_mutex);
}

void halodial_net_get_weather(halodial_weather_t *out)
{
    if (!out) return;
    xSemaphoreTake(s_state_mutex, portMAX_DELAY);
    *out = s_wx;
    xSemaphoreGive(s_state_mutex);
}
