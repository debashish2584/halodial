/*
 * halodial_web.c — Router-style LAN web dashboard (http://<ip>/) once on Wi-Fi.
 *
 * Serves:
 *   GET  /                     Single-page status, WiZ rename & installer hub
 *   GET  /api/status           JSON status snapshot (city, weather, bulbs, USB)
 *   POST /wiz/rename           Form mac=...&name=... -> save friendly name in NVS
 *   POST /wiz/scan             Trigger fresh WiZ UDP :38899 discovery
 *   GET  /download/install.cmd Windows consent-based media bridge installer
 *   GET  /download/install.sh  macOS / Linux consent-based media bridge installer
 */
#include "halodial_web.h"
#include "halodial_hid.h"
#include "halodial_net.h"
#include "halodial_wiz.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "esp_http_server.h"
#include "esp_log.h"

static const char *TAG = "halodial_web";

static httpd_handle_t s_httpd = NULL;

/* Embedded lightweight installers (redirect/fetch latest from GitHub) */
static const char INSTALL_CMD_TXT[] =
    "@echo off\r\n"
    "title HaloDial Companion Installer (Windows)\r\n"
    "echo HaloDial clock, weather, WiZ lights, and USB media keys work without this app.\r\n"
    "echo This optional bridge adds live song titles + exact Windows volume sync.\r\n"
    "set /p C=\"Download and install from GitHub? (Y/N): \"\r\n"
    "if /I not \"%C%\"==\"Y\" exit /b 0\r\n"
    "set \"DIR=%LOCALAPPDATA%\\HaloDial\"\r\n"
    "if not exist \"%DIR%\" mkdir \"%DIR%\"\r\n"
    "powershell -NoProfile -Command \"Invoke-WebRequest -Uri 'https://raw.githubusercontent.com/debashish2584/halodial/main/tools/halodial_media_bridge.py' -OutFile '%DIR%\\halodial_media_bridge.py'\"\r\n"
    "python -m pip install --user --quiet pyserial pycaw comtypes\r\n"
    "set \"S=%APPDATA%\\Microsoft\\Windows\\Start Menu\\Programs\\Startup\\HaloDial-Bridge.vbs\"\r\n"
    "(echo Set sh = CreateObject(\"WScript.Shell\"^)& echo sh.Run \"pythonw \"\"%DIR%\\halodial_media_bridge.py\"\"\", 0, False) > \"%S%\"\r\n"
    "start \"\" pythonw \"%DIR%\\halodial_media_bridge.py\"\r\n"
    "echo Installed! HaloDial Media Bridge is running and will start on login.\r\n"
    "pause\r\n";

static const char INSTALL_SH_TXT[] =
    "#!/usr/bin/env bash\n"
    "set -euo pipefail\n"
    "echo \"HaloDial optional media bridge installer (macOS / Linux)\"\n"
    "read -r -p \"Download and install from GitHub? (y/N): \" C\n"
    "[[ \"${C,,}\" == \"y\" ]] || exit 0\n"
    "curl -fsSL \"https://raw.githubusercontent.com/debashish2584/halodial/main/tools/Install-HaloDial-Mac-Linux.sh\" | bash\n";

static const char DASHBOARD_HTML[] =
    "<!DOCTYPE html><html lang='en'><head><meta charset='utf-8'>"
    "<meta name='viewport' content='width=device-width,initial-scale=1'>"
    "<title>HaloDial</title>"
    "<style>"
    "body{font-family:system-ui,-apple-system,sans-serif;background:#0b0f17;color:#f1f5f9;"
    "max-width:620px;margin:20px auto;padding:16px;line-height:1.45}"
    "h1{margin:0 0 4px;color:#38bdf8;font-size:26px}"
    ".sub{color:#8b98ab;font-size:13px;margin:0 0 18px}"
    ".card{background:#151d2b;border:1px solid #1b2434;border-radius:14px;padding:16px;margin:14px 0}"
    ".card h3{margin:0 0 10px;font-size:15px;color:#e2e8f0}"
    ".grid{display:grid;grid-template-columns:1fr 1fr;gap:10px;font-size:14px}"
    ".k{color:#8b98ab;font-size:12px}.v{font-weight:600}"
    "input{padding:8px 10px;border-radius:8px;border:1px solid #2b3444;background:#0b0f17;color:#fff;font-size:14px}"
    "button,.btn{display:inline-block;padding:8px 14px;border:0;border-radius:8px;background:#38bdf8;"
    "color:#06131d;font-weight:700;font-size:13px;cursor:pointer;text-decoration:none;margin-right:6px}"
    ".btn2{background:#1e293b;color:#e2e8f0;border:1px solid #334155}"
    ".row{display:flex;align-items:center;justify-content:space-between;gap:8px;padding:8px 0;"
    "border-top:1px solid #1b2434}.row:first-of-type{border-top:0}"
    "</style></head><body>"
    "<h1>HaloDial</h1><p class='sub'>Local wireless desk controller &mdash; zero cloud, zero hub</p>"
    "<div class='card'><h3>Live Status</h3><div class='grid' id='st'>"
    "<div><div class='k'>Location</div><div class='v' id='city'>...</div></div>"
    "<div><div class='k'>Weather</div><div class='v' id='wx'>...</div></div>"
    "<div><div class='k'>USB Host</div><div class='v' id='usb'>...</div></div>"
    "<div><div class='k'>Now Playing</div><div class='v' id='np'>...</div></div>"
    "</div></div>"
    "<div class='card'><h3>Philips WiZ Lights</h3><div id='lights'>Loading...</div>"
    "<div style='margin-top:12px'><button class='btn2' onclick='scan()'>Re-scan LAN</button></div></div>"
    "<div class='card'><h3>Companion Bridge (Optional)</h3>"
    "<p style='font-size:13px;color:#8b98ab;margin:0 0 10px'>Adds live song titles and exact volume % sync. Runs locally after consent.</p>"
    "<a class='btn' href='/download/install.cmd'>Windows (.cmd)</a>"
    "<a class='btn btn2' href='/download/install.sh'>macOS / Linux (.sh)</a></div>"
    "<script>"
    "async function load(){"
    " const r=await fetch('/api/status');const d=await r.json();"
    " document.getElementById('city').textContent=d.city||'--';"
    " document.getElementById('wx').textContent=d.wx_valid?(d.temp.toFixed(1)+' C, '+d.cond):'--';"
    " document.getElementById('usb').textContent=d.usb?'HID + CDC Ready':'No Host';"
    " document.getElementById('np').textContent=d.title?(d.title+(d.artist?' - '+d.artist:'')):'Idle';"
    " const el=document.getElementById('lights');"
    " if(!d.bulbs.length){el.innerHTML='<span class=k>No lights discovered yet.</span>';return;}"
    " el.innerHTML=d.bulbs.map(b=>`<form class=row onsubmit='return ren(event,\"${b.mac}\")'>"
    "  <div><div class=v>${b.name}</div><div class=k>${b.type} &middot; ${b.ip} &middot; ${b.mac}</div></div>"
    "  <div style='display:flex;gap:6px'><input name=name value='${b.name}' size=14>"
    "  <button type=submit>Save</button></div></form>`).join('');"
    "}"
    "async function ren(e,mac){e.preventDefault();"
    " const n=e.target.name.value.trim();if(!n)return false;"
    " await fetch('/wiz/rename',{method:'POST',headers:{'Content-Type':'application/x-www-form-urlencoded'},"
    " body:'mac='+encodeURIComponent(mac)+'&name='+encodeURIComponent(n)});"
    " load();return false;}"
    "async function scan(){await fetch('/wiz/scan',{method:'POST'});setTimeout(load,4000);}"
    "load();setInterval(load,4000);"
    "</script></body></html>";

static int hex_v(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static void url_dec(char *dst, size_t dst_len, const char *src)
{
    size_t di = 0;
    for (size_t i = 0; src[i] && di + 1 < dst_len; i++) {
        if (src[i] == '+') {
            dst[di++] = ' ';
        } else if (src[i] == '%' && src[i + 1] && src[i + 2]) {
            int hi = hex_v(src[i + 1]), lo = hex_v(src[i + 2]);
            if (hi >= 0 && lo >= 0) {
                dst[di++] = (char)((hi << 4) | lo);
                i += 2;
            } else {
                dst[di++] = src[i];
            }
        } else {
            dst[di++] = src[i];
        }
    }
    dst[di] = '\0';
}

static bool get_form(const char *body, const char *key, char *out, size_t out_len)
{
    size_t klen = strlen(key);
    const char *p = body;
    while (p && *p) {
        if (strncmp(p, key, klen) == 0 && p[klen] == '=') {
            const char *v = p + klen + 1;
            const char *e = strchr(v, '&');
            size_t vl = e ? (size_t)(e - v) : strlen(v);
            char tmp[128];
            if (vl >= sizeof(tmp)) vl = sizeof(tmp) - 1;
            memcpy(tmp, v, vl);
            tmp[vl] = '\0';
            url_dec(out, out_len, tmp);
            return true;
        }
        p = strchr(p, '&');
        if (p) p++;
    }
    return false;
}

static esp_err_t h_root(httpd_req_t *req)
{
    httpd_resp_set_type(req, "text/html");
    return httpd_resp_send(req, DASHBOARD_HTML, HTTPD_RESP_USE_STRLEN);
}

static esp_err_t h_status(httpd_req_t *req)
{
    halodial_net_status_t net;
    halodial_weather_t wx;
    halodial_media_info_t mi;
    halodial_net_get_status(&net);
    halodial_net_get_weather(&wx);
    halodial_hid_get_media_info(&mi);

    char *buf = calloc(1, 2048);
    if (!buf) return httpd_resp_send_500(req);

    int pos = snprintf(buf, 2048,
        "{\"city\":\"%s\",\"wx_valid\":%s,\"temp\":%.1f,\"cond\":\"%s\","
        "\"usb\":%s,\"title\":\"%s\",\"artist\":\"%s\",\"bulbs\":[",
        net.city, wx.valid ? "true" : "false", wx.temp_c, wx.condition,
        halodial_hid_is_mounted() ? "true" : "false",
        mi.title, mi.artist);

    int cnt = halodial_wiz_get_count();
    for (int i = 0; i < cnt && pos < 1850; i++) {
        halodial_wiz_bulb_t b;
        if (!halodial_wiz_get_bulb(i, &b)) continue;
        pos += snprintf(buf + pos, 2048 - pos,
            "%s{\"mac\":\"%s\",\"name\":\"%s\",\"ip\":\"%s\",\"type\":\"%s\",\"on\":%s,\"dim\":%u}",
            (i > 0) ? "," : "",
            b.mac, b.name, b.ip, b.is_rgb ? "RGB+TW" : "TW",
            b.state ? "true" : "false", (unsigned)b.dimming);
    }
    snprintf(buf + pos, 2048 - pos, "]}");

    httpd_resp_set_type(req, "application/json");
    esp_err_t ret = httpd_resp_send(req, buf, HTTPD_RESP_USE_STRLEN);
    free(buf);
    return ret;
}

static esp_err_t h_rename(httpd_req_t *req)
{
    char body[256] = { 0 };
    int len = httpd_req_recv(req, body, sizeof(body) - 1);
    if (len <= 0) return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Empty");
    body[len] = '\0';

    char mac[24] = { 0 }, name[32] = { 0 };
    get_form(body, "mac", mac, sizeof(mac));
    get_form(body, "name", name, sizeof(name));
    if (halodial_wiz_rename_bulb(mac, name) != ESP_OK) {
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid");
    }
    return httpd_resp_sendstr(req, "OK");
}

static esp_err_t h_scan(httpd_req_t *req)
{
    halodial_wiz_trigger_discovery();
    return httpd_resp_sendstr(req, "OK");
}

static esp_err_t h_dl_cmd(httpd_req_t *req)
{
    httpd_resp_set_type(req, "text/plain");
    httpd_resp_set_hdr(req, "Content-Disposition", "attachment; filename=\"Install-HaloDial-Windows.cmd\"");
    return httpd_resp_send(req, INSTALL_CMD_TXT, HTTPD_RESP_USE_STRLEN);
}

static esp_err_t h_dl_sh(httpd_req_t *req)
{
    httpd_resp_set_type(req, "text/x-shellscript");
    httpd_resp_set_hdr(req, "Content-Disposition", "attachment; filename=\"Install-HaloDial-Mac-Linux.sh\"");
    return httpd_resp_send(req, INSTALL_SH_TXT, HTTPD_RESP_USE_STRLEN);
}

static void start_dashboard(void)
{
    if (s_httpd) return;
    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.stack_size = 6144;
    if (httpd_start(&s_httpd, &cfg) != ESP_OK) {
        ESP_LOGW(TAG, "Dashboard httpd_start failed (portal may own port 80)");
        return;
    }
    static const httpd_uri_t uris[] = {
        { .uri = "/",                     .method = HTTP_GET,  .handler = h_root },
        { .uri = "/api/status",           .method = HTTP_GET,  .handler = h_status },
        { .uri = "/wiz/rename",           .method = HTTP_POST, .handler = h_rename },
        { .uri = "/wiz/scan",             .method = HTTP_POST, .handler = h_scan },
        { .uri = "/download/install.cmd", .method = HTTP_GET,  .handler = h_dl_cmd },
        { .uri = "/download/install.sh",  .method = HTTP_GET,  .handler = h_dl_sh },
    };
    for (size_t i = 0; i < sizeof(uris) / sizeof(uris[0]); i++) {
        httpd_register_uri_handler(s_httpd, &uris[i]);
    }
    ESP_LOGI(TAG, "HaloDial router dashboard live on http://<device-ip>/");
}

static void web_task(void *arg)
{
    (void)arg;
    while (1) {
        halodial_net_status_t net;
        halodial_net_get_status(&net);
        if (net.wifi_connected && !net.portal_active) {
            start_dashboard();
            vTaskDelete(NULL);
        }
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}

esp_err_t halodial_web_init(void)
{
    xTaskCreatePinnedToCore(web_task, "web_task", 3072, NULL, 3, NULL, 0);
    return ESP_OK;
}
