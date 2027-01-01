/*
 * halodial_web.c — Router-style LAN web dashboard (http://<ip>/) once on Wi-Fi.
 *
 * Serves:
 *   GET  /                       Dashboard (status, Display Always-On, Photos, WiZ, installers)
 *   GET  /api/status             JSON status snapshot
 *   POST /wiz/rename             Form mac=...&name=... -> save friendly name in NVS
 *   POST /wiz/scan               Trigger fresh WiZ UDP :38899 discovery
 *   POST /display/settings       Form always_on=0|1&slide_sec=N&home_np=0|1 -> save in NVS
 *   POST /photos/upload          Raw 480x480 JPEG body (browser-resized) -> save to /photos
 *   POST /photos/delete?name=... Delete one photo
 *   POST /photos/clear           Delete all photos
 *   GET  /download/install.cmd   Windows consent-based media bridge installer
 *   GET  /download/install.sh    macOS / Linux consent-based media bridge installer
 */
#include "halodial_web.h"
#include "hal_board.h"
#include "halodial_crash.h"
#include "halodial_hid.h"
#include "halodial_net.h"
#include "halodial_photos.h"
#include "halodial_wiz.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "cJSON.h"
#include "esp_heap_caps.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_system.h"

static const char *TAG = "halodial_web";

static httpd_handle_t s_httpd = NULL;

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
    "powershell -NoProfile -Command \"Get-CimInstance Win32_Process | Where-Object { $_.Name -like 'python*' -and $_.CommandLine -like '*halodial_media_bridge.py*' } | ForEach-Object { Stop-Process -Id $_.ProcessId -Force -ErrorAction SilentlyContinue }\" >nul 2>&1\r\n"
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
    "input,select{padding:8px 10px;border-radius:8px;border:1px solid #2b3444;background:#0b0f17;color:#fff;font-size:14px}"
    "button,.btn{display:inline-block;padding:8px 14px;border:0;border-radius:8px;background:#38bdf8;"
    "color:#06131d;font-weight:700;font-size:13px;cursor:pointer;text-decoration:none;margin-right:6px}"
    ".btn2{background:#1e293b;color:#e2e8f0;border:1px solid #334155}"
    ".btnD{background:#451a1a;color:#fca5a5;border:1px solid #7f1d1d}"
    ".row{display:flex;align-items:center;justify-content:space-between;gap:8px;padding:8px 0;"
    "border-top:1px solid #1b2434}.row:first-of-type{border-top:0}"
    "#prev{border-radius:50%;border:2px solid #38bdf8;margin:10px auto;display:none;background:#000}"
    ".chips{display:flex;flex-wrap:wrap;gap:6px;margin-top:10px}"
    ".chip{background:#0b0f17;border:1px solid #2b3444;border-radius:8px;padding:4px 8px;font-size:12px;display:flex;align-items:center;gap:6px}"
    ".chip button{padding:2px 6px;margin:0;font-size:11px}"
    "</style></head><body>"
    "<h1>HaloDial</h1><p class='sub'>Local wireless desk controller &mdash; zero cloud, zero hub</p>"
    "<div class='card'><h3>Live Status</h3><div class='grid'>"
    "<div><div class='k'>Location</div><div class='v' id='city'>...</div></div>"
    "<div><div class='k'>Weather</div><div class='v' id='wx'>...</div></div>"
    "<div><div class='k'>USB Host</div><div class='v' id='usb'>...</div></div>"
    "<div><div class='k'>Now Playing</div><div class='v' id='np'>...</div></div>"
    "</div></div>"
    "<div class='card'><h3>Display &amp; Slideshow</h3>"
    "<div class='row'><div><div class='v'>Home Screen Mode</div>"
    "<div class='k'>Photo Slideshow (digital clock) or Analog Clock</div></div>"
    "<select id='hm' onchange='saveDisp()'>"
    "<option value='0'>Photo Slideshow</option><option value='1'>Analog Clock</option></select></div>"
    "<div class='row'><div><div class='v'>Always-On Screen</div>"
    "<div class='k'>Default OFF (25 s idle sleep)</div></div>"
    "<label><input type='checkbox' id='ao' onchange='saveDisp()'> Enabled</label></div>"
    "<div class='row'><div><div class='v'>Now Playing on Home</div>"
    "<div class='k'>Default ON &mdash; shows track &amp; artist while playing</div></div>"
    "<label><input type='checkbox' id='hnp' onchange='saveDisp()'> Enabled</label></div>"
    "<div class='row'><div><div class='v'>Slideshow Interval</div>"
    "<div class='k'>Rotates Home background photos</div></div>"
    "<select id='iv' onchange='saveDisp()'>"
    "<option value='0'>Off</option><option value='15'>15 sec</option>"
    "<option value='30'>30 sec</option><option value='60'>1 min</option>"
    "<option value='300'>5 min</option></select></div></div>"
    "<div class='card'><h3>Background Photos (<span id='pcnt'>0</span> / 20)</h3>"
    "<p class='k' style='margin:0 0 10px'>Resized &amp; circular-cropped to 480&times;480 right in your browser before upload.</p>"
    "<input type='file' id='pf' accept='image/*' onchange='prepImg(this)'>"
    "<canvas id='prev' width='180' height='180'></canvas>"
    "<div style='margin-top:10px'>"
    "<button id='ubtn' onclick='uploadImg()' disabled>Upload Photo</button>"
    "<button class='btnD' onclick='clearImgs()'>Clear All</button>"
    "<span id='pmsg' class='k'></span></div>"
    "<div class='chips' id='plist'></div></div>"
    "<div class='card'><h3>Philips WiZ Lights</h3><div id='lights'>Loading...</div>"
    "<div style='margin-top:12px'><button class='btn2' onclick='scan()'>Re-scan LAN</button></div></div>"
    "<div class='card'><h3>Companion Bridge (Optional)</h3>"
    "<p style='font-size:13px;color:#8b98ab;margin:0 0 10px'>Adds live song titles and exact volume % sync. Runs locally after consent.</p>"
    "<a class='btn' href='/download/install.cmd'>Windows (.cmd)</a>"
    "<a class='btn btn2' href='/download/install.sh'>macOS / Linux (.sh)</a></div>"
    "<script>"
    "let jpgBlob=null,lastBulbs='';"
    "function esc(s){return String(s||'').replace(/[&<>\"']/g,c=>({'&':'&amp;','<':'&lt;','>':'&gt;','\"':'&quot;',\"'\":'&#39;'}[c]));}"
    "async function load(force){"
    " const r=await fetch('/api/status');const d=await r.json();"
    " document.getElementById('city').textContent=d.city||'--';"
    " document.getElementById('wx').textContent=d.wx_valid?(d.temp.toFixed(1)+' C, '+d.cond):'--';"
    " document.getElementById('usb').textContent=d.usb?'HID + CDC Ready':'No Host';"
    " document.getElementById('np').textContent=d.title?(d.title+(d.artist?' - '+d.artist:'')):'Idle';"
    " document.getElementById('ao').checked=!!d.always_on;"
    " document.getElementById('hnp').checked=(d.home_np!==false);"
    " document.getElementById('hm').value=d.home_analog?'1':'0';"
    " document.getElementById('iv').value=String(d.slide_sec);"
    " document.getElementById('pcnt').textContent=d.photos.length;"
    " document.getElementById('plist').innerHTML=d.photos.map(p=>`<span class=chip>${esc(p)}<button class=btnD onclick='delImg(\"${esc(p)}\")'>x</button></span>`).join('');"
    " const el=document.getElementById('lights');"
    " const bj=JSON.stringify(d.bulbs);"
    " if(!force&&(el.contains(document.activeElement)||bj===lastBulbs))return;"
    " lastBulbs=bj;"
    " if(!d.bulbs.length){el.innerHTML='<span class=k>No lights discovered yet.</span>';return;}"
    " el.innerHTML=d.bulbs.map(b=>`<form class=row onsubmit='return ren(event,\"${esc(b.mac)}\")'>"
    "  <div><div class=v>${esc(b.name)}</div><div class=k>${esc(b.type)} &middot; ${esc(b.ip)} &middot; ${esc(b.mac)}</div></div>"
    "  <div style='display:flex;gap:6px'><input name=name value=\"${esc(b.name)}\" size=12>"
    "  <button type=submit>Save</button></div></form>`).join('');"
    "}"
    "async function saveDisp(){"
    " const ao=document.getElementById('ao').checked?1:0;"
    " const iv=document.getElementById('iv').value;"
    " const hnp=document.getElementById('hnp').checked?1:0;"
    " const hm=document.getElementById('hm').value;"
    " await fetch('/display/settings',{method:'POST',headers:{'Content-Type':'application/x-www-form-urlencoded'},"
    " body:'always_on='+ao+'&slide_sec='+iv+'&home_np='+hnp+'&home_analog='+hm});}"
    "function prepImg(inp){const f=inp.files[0];if(!f)return;"
    " const im=new Image();const u=URL.createObjectURL(f);"
    " im.onload=()=>{URL.revokeObjectURL(u);const s=Math.min(im.width,im.height);"
    "  const sx=(im.width-s)/2,sy=(im.height-s)/2;"
    "  const c=document.createElement('canvas');c.width=480;c.height=480;"
    "  c.getContext('2d').drawImage(im,sx,sy,s,s,0,0,480,480);"
    "  const pv=document.getElementById('prev');pv.style.display='block';"
    "  pv.getContext('2d').drawImage(c,0,0,180,180);"
    "  c.toBlob(b=>{jpgBlob=b;document.getElementById('ubtn').disabled=false;"
    "   document.getElementById('pmsg').textContent=' Ready ('+Math.round(b.size/1024)+' KB)';},'image/jpeg',0.82);};"
    " im.src=u;}"
    "async function uploadImg(){if(!jpgBlob)return;"
    " document.getElementById('pmsg').textContent=' Uploading...';"
    " const r=await fetch('/photos/upload',{method:'POST',body:jpgBlob});"
    " document.getElementById('pmsg').textContent=r.ok?' Saved!':' Error: '+(await r.text());"
    " jpgBlob=null;document.getElementById('ubtn').disabled=true;load();}"
    "async function delImg(n){await fetch('/photos/delete?name='+encodeURIComponent(n),{method:'POST'});load();}"
    "async function clearImgs(){if(!confirm('Delete all photos?'))return;"
    " await fetch('/photos/clear',{method:'POST'});load();}"
    "async function ren(e,mac){e.preventDefault();"
    " const n=e.target.name.value.trim();if(!n)return false;"
    " await fetch('/wiz/rename',{method:'POST',headers:{'Content-Type':'application/x-www-form-urlencoded'},"
    " body:'mac='+encodeURIComponent(mac)+'&name='+encodeURIComponent(n)});load(true);return false;}"
    "async function scan(){await fetch('/wiz/scan',{method:'POST'});setTimeout(()=>load(true),4000);}"
    "load(true);setInterval(()=>load(false),4000);"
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

static cJSON *build_crashes_json(void)
{
    cJSON *arr = cJSON_CreateArray();
    if (!arr) return NULL;
    for (int i = 0; i < HALODIAL_CRASH_SLOTS; i++) {
        halodial_crash_rec_t rec;
        if (!halodial_crash_get(i, &rec)) continue;
        cJSON *o = cJSON_CreateObject();
        if (!o) continue;
        char hex[20];
        cJSON_AddNumberToObject(o, "seq", (double)rec.seq);
        cJSON_AddNumberToObject(o, "core", (int)rec.core);
        cJSON_AddStringToObject(o, "task", rec.task);
        cJSON_AddStringToObject(o, "reason", rec.reason);
        snprintf(hex, sizeof(hex), "0x%08lx", (unsigned long)rec.pc);
        cJSON_AddStringToObject(o, "pc", hex);
        snprintf(hex, sizeof(hex), "0x%08lx", (unsigned long)rec.sp);
        cJSON_AddStringToObject(o, "sp", hex);
        snprintf(hex, sizeof(hex), "0x%08lx", (unsigned long)rec.exccause);
        cJSON_AddStringToObject(o, "exccause", hex);
        snprintf(hex, sizeof(hex), "0x%08lx", (unsigned long)rec.excvaddr);
        cJSON_AddStringToObject(o, "excvaddr", hex);
        cJSON_AddNumberToObject(o, "uptime_s", (double)rec.uptime_s);
        cJSON_AddNumberToObject(o, "free_diram", (double)rec.free_diram);

        char bt_str[HALODIAL_CRASH_MAX_BT * 12];
        size_t pos = 0;
        bt_str[0] = '\0';
        for (uint8_t k = 0; k < rec.bt_len && k < HALODIAL_CRASH_MAX_BT; k++) {
            int n = snprintf(bt_str + pos, sizeof(bt_str) - pos, "%s0x%08lx",
                             (k > 0) ? " " : "", (unsigned long)rec.bt[k]);
            if (n > 0 && pos + (size_t)n < sizeof(bt_str)) {
                pos += (size_t)n;
            }
        }
        cJSON_AddStringToObject(o, "bt", bt_str);
        cJSON_AddItemToArray(arr, o);
    }
    return arr;
}

static esp_err_t h_status(httpd_req_t *req)
{
    halodial_net_status_t net;
    halodial_weather_t wx;
    halodial_media_info_t mi;
    halodial_net_get_status(&net);
    halodial_net_get_weather(&wx);
    halodial_hid_get_media_info(&mi);

    cJSON *root = cJSON_CreateObject();
    if (!root) return httpd_resp_send_500(req);

    cJSON_AddStringToObject(root, "city", net.city);
    cJSON_AddBoolToObject(root, "wx_valid", wx.valid);
    cJSON_AddNumberToObject(root, "temp", (double)((int)(wx.temp_c * 10.0f + (wx.temp_c >= 0 ? 0.5f : -0.5f))) / 10.0);
    cJSON_AddStringToObject(root, "cond", wx.condition);
    cJSON_AddBoolToObject(root, "usb", halodial_hid_is_mounted());
    cJSON_AddBoolToObject(root, "always_on", hal_get_always_on());
    cJSON_AddBoolToObject(root, "home_np", hal_get_home_now_playing());
    cJSON_AddBoolToObject(root, "home_analog", hal_get_home_analog());
    cJSON_AddNumberToObject(root, "slide_sec", halodial_photos_get_interval());
    cJSON_AddStringToObject(root, "title", mi.raw_title[0] ? mi.raw_title : mi.title);
    cJSON_AddStringToObject(root, "artist", mi.raw_artist[0] ? mi.raw_artist : mi.artist);
    cJSON_AddBoolToObject(root, "playing", mi.playing);
    cJSON_AddNumberToObject(root, "img_mask", (int)halodial_hid_get_img_mask());
    cJSON_AddNumberToObject(root, "vol", mi.has_vol ? (int)mi.vol : -1);
    cJSON_AddBoolToObject(root, "muted", mi.muted);
    cJSON_AddNumberToObject(root, "free_diram", (double)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
    cJSON_AddNumberToObject(root, "free_psram", (double)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
    cJSON_AddNumberToObject(root, "wiz_stack_hwm", (double)halodial_wiz_get_stack_hwm());
    cJSON_AddNumberToObject(root, "reset_reason", (int)esp_reset_reason());
    cJSON_AddNumberToObject(root, "crash_total", (double)halodial_crash_get_total());
    cJSON *crashes = build_crashes_json();
    if (crashes) {
        cJSON_AddItemToObject(root, "crashes", crashes);
    }

    cJSON *bulbs = cJSON_AddArrayToObject(root, "bulbs");
    int cnt = halodial_wiz_get_count();
    for (int i = 0; i < cnt; i++) {
        halodial_wiz_bulb_t b;
        if (!halodial_wiz_get_bulb(i, &b)) continue;
        cJSON *obj = cJSON_CreateObject();
        if (!obj) continue;
        cJSON_AddStringToObject(obj, "mac", b.mac);
        cJSON_AddStringToObject(obj, "name", b.name);
        cJSON_AddStringToObject(obj, "ip", b.ip);
        cJSON_AddStringToObject(obj, "type", b.is_rgb ? "RGB+TW" : "TW");
        cJSON_AddBoolToObject(obj, "on", b.state);
        cJSON_AddNumberToObject(obj, "dim", b.dimming);
        cJSON_AddItemToArray(bulbs, obj);
    }

    cJSON *photos = cJSON_AddArrayToObject(root, "photos");
    char names[HALODIAL_MAX_PHOTOS][16];
    int pcnt = halodial_photos_list(names, HALODIAL_MAX_PHOTOS);
    for (int i = 0; i < pcnt; i++) {
        cJSON_AddItemToArray(photos, cJSON_CreateString(names[i]));
    }

    char *out = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (!out) return httpd_resp_send_500(req);

    httpd_resp_set_type(req, "application/json");
    esp_err_t ret = httpd_resp_send(req, out, HTTPD_RESP_USE_STRLEN);
    cJSON_free(out);
    return ret;
}

static esp_err_t h_disp_settings(httpd_req_t *req)
{
    char body[128] = { 0 };
    int len = httpd_req_recv(req, body, sizeof(body) - 1);
    if (len <= 0) return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Empty");
    body[len] = '\0';

    char ao[8] = { 0 }, iv[16] = { 0 }, hnp[8] = { 0 }, han[8] = { 0 };
    if (get_form(body, "always_on", ao, sizeof(ao))) {
        hal_set_always_on(ao[0] == '1');
    }
    if (get_form(body, "slide_sec", iv, sizeof(iv))) {
        int sec = atoi(iv);
        if (sec < 0) sec = 0;
        if (sec > 3600) sec = 3600;
        halodial_photos_set_interval((uint16_t)sec);
    }
    if (get_form(body, "home_np", hnp, sizeof(hnp))) {
        hal_set_home_now_playing(hnp[0] == '1');
    }
    if (get_form(body, "home_analog", han, sizeof(han))) {
        hal_set_home_analog(han[0] == '1');
    }
    return httpd_resp_sendstr(req, "OK");
}

static esp_err_t h_photo_upload(httpd_req_t *req)
{
    size_t total = req->content_len;
    if (total == 0 || total > HALODIAL_PHOTO_MAX_BYTES) {
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Size invalid (max 256 KB)");
    }

    uint8_t *jpg = heap_caps_malloc(total, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!jpg) return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "OOM");

    size_t received = 0;
    while (received < total) {
        int r = httpd_req_recv(req, (char *)(jpg + received), total - received);
        if (r <= 0) {
            if (r == HTTPD_SOCK_ERR_TIMEOUT) continue;
            free(jpg);
            return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Recv failed");
        }
        received += (size_t)r;
    }

    char saved_name[16] = { 0 };
    esp_err_t err = halodial_photos_save(jpg, received, saved_name, sizeof(saved_name));
    free(jpg);

    if (err == ESP_ERR_NO_MEM) {
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Limit reached (20 photos max)");
    }
    if (err != ESP_OK) {
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Save failed");
    }
    return httpd_resp_sendstr(req, saved_name);
}

static esp_err_t h_photo_delete(httpd_req_t *req)
{
    char q[64] = { 0 }, name[16] = { 0 };
    if (httpd_req_get_url_query_str(req, q, sizeof(q)) != ESP_OK ||
        httpd_query_key_value(q, "name", name, sizeof(name)) != ESP_OK) {
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Missing name");
    }
    esp_err_t err = halodial_photos_delete(name);
    return (err == ESP_OK) ? httpd_resp_sendstr(req, "OK")
                           : httpd_resp_send_err(req, HTTPD_404_NOT_FOUND, "Not found");
}

static esp_err_t h_photo_clear(httpd_req_t *req)
{
    halodial_photos_clear();
    return httpd_resp_sendstr(req, "OK");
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

static esp_err_t h_crashes(httpd_req_t *req)
{
    cJSON *root = cJSON_CreateObject();
    if (!root) return httpd_resp_send_500(req);
    cJSON_AddNumberToObject(root, "crash_total", (double)halodial_crash_get_total());
    cJSON_AddNumberToObject(root, "reset_reason", (int)esp_reset_reason());
    cJSON *arr = build_crashes_json();
    if (arr) cJSON_AddItemToObject(root, "crashes", arr);
    char *out = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (!out) return httpd_resp_send_500(req);
    httpd_resp_set_type(req, "application/json");
    esp_err_t ret = httpd_resp_send(req, out, HTTPD_RESP_USE_STRLEN);
    cJSON_free(out);
    return ret;
}

static esp_err_t h_crashes_clear(httpd_req_t *req)
{
    halodial_crash_clear();
    return httpd_resp_sendstr(req, "OK");
}

static void start_dashboard(void)
{
    if (s_httpd) return;
    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.stack_size = 8192;
    cfg.max_uri_handlers = 14;
    if (httpd_start(&s_httpd, &cfg) != ESP_OK) {
        ESP_LOGW(TAG, "Dashboard httpd_start failed (portal may own port 80)");
        return;
    }
    static const httpd_uri_t uris[] = {
        { .uri = "/",                     .method = HTTP_GET,  .handler = h_root },
        { .uri = "/api/status",           .method = HTTP_GET,  .handler = h_status },
        { .uri = "/api/crashes",          .method = HTTP_GET,  .handler = h_crashes },
        { .uri = "/api/crashes/clear",    .method = HTTP_POST, .handler = h_crashes_clear },
        { .uri = "/display/settings",     .method = HTTP_POST, .handler = h_disp_settings },
        { .uri = "/photos/upload",        .method = HTTP_POST, .handler = h_photo_upload },
        { .uri = "/photos/delete",        .method = HTTP_POST, .handler = h_photo_delete },
        { .uri = "/photos/clear",         .method = HTTP_POST, .handler = h_photo_clear },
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
