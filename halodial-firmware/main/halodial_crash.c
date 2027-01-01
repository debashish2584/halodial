/*
 * halodial_crash.c — Persistent last-2 crash backtrace logger (RTC_NOINIT + NVS).
 */
#include "halodial_crash.h"

#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_attr.h"
#include "esp_cpu.h"
#include "esp_cpu_utils.h"
#include "esp_debug_helpers.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_private/panic_internal.h"
#include "esp_timer.h"
#include "nvs.h"
#include "xtensa_context.h"

static const char *TAG = "halodial_crash";

#define CRASH_NVS_NS      "crashes"
#define CRASH_RTC_MAGIC   0x48444352u /* "HDCR" */
#define CRASH_REC_MAGIC   0x48445232u /* "HDR2" */

typedef struct {
    uint32_t magic;
    uint32_t pending;
    halodial_crash_rec_t rec;
} crash_rtc_stage_t;

static RTC_NOINIT_ATTR crash_rtc_stage_t s_rtc_stage;
static halodial_crash_rec_t s_cached[HALODIAL_CRASH_SLOTS];
static bool s_cached_valid[HALODIAL_CRASH_SLOTS] = { false, false };
static uint32_t s_total_crashes = 0;

/* Panic-safe string copy without libc calls */
static void IRAM_ATTR safe_str_copy(char *dst, size_t dst_sz, const char *src)
{
    if (!dst || dst_sz == 0) return;
    if (!src) {
        dst[0] = '\0';
        return;
    }
    /* Reject obviously wild pointers before reading in panic context */
    uintptr_t a = (uintptr_t)src;
    if (a < 0x3C000000u || a > 0x43FFFFFFu) {
        dst[0] = '\0';
        return;
    }
    size_t i = 0;
    for (; i + 1 < dst_sz && src[i] != '\0'; i++) {
        char c = src[i];
        dst[i] = (c >= 0x20 && c <= 0x7E) ? c : '?';
    }
    dst[i] = '\0';
}

extern void __real_esp_panic_handler(panic_info_t *info);

/* Linker-wrapped panic hook: captures exact crash frame + 10-deep backtrace into RTC_NOINIT */
void IRAM_ATTR __wrap_esp_panic_handler(panic_info_t *info)
{
    halodial_crash_rec_t *r = &s_rtc_stage.rec;
    memset(r, 0, sizeof(*r));
    r->magic = CRASH_REC_MAGIC;
    r->core = info ? info->core : -1;
    r->uptime_s = (uint32_t)(esp_timer_get_time() / 1000000LL);
    r->free_diram = (uint32_t)heap_caps_get_free_size(MALLOC_CAP_INTERNAL);

    if (info && info->reason) {
        safe_str_copy(r->reason, sizeof(r->reason), info->reason);
    } else if (info && info->description) {
        safe_str_copy(r->reason, sizeof(r->reason), info->description);
    } else {
        safe_str_copy(r->reason, sizeof(r->reason), "panic");
    }

    const char *tname = pcTaskGetName(NULL);
    safe_str_copy(r->task, sizeof(r->task), tname ? tname : "unknown");

    if (info && info->frame) {
        const XtExcFrame *f = (const XtExcFrame *)info->frame;
        r->pc = (uint32_t)f->pc;
        r->sp = (uint32_t)f->a1;
        r->exccause = (uint32_t)f->exccause;
        r->excvaddr = (uint32_t)f->excvaddr;

        esp_backtrace_frame_t bt_frame = {
            .pc = (uint32_t)f->pc,
            .sp = (uint32_t)f->a1,
            .next_pc = (uint32_t)f->a0,
            .exc_frame = f,
        };
        uint8_t n = 0;
        r->bt[n++] = esp_cpu_process_stack_pc(bt_frame.pc);
        while (n < HALODIAL_CRASH_MAX_BT && bt_frame.next_pc != 0) {
            if (!esp_backtrace_get_next_frame(&bt_frame)) {
                break;
            }
            if (bt_frame.pc == 0) break;
            r->bt[n++] = esp_cpu_process_stack_pc(bt_frame.pc);
        }
        r->bt_len = n;
    } else if (info && info->addr) {
        r->pc = (uint32_t)(uintptr_t)info->addr;
        r->bt[0] = r->pc;
        r->bt_len = 1;
    }

    s_rtc_stage.magic = CRASH_RTC_MAGIC;
    s_rtc_stage.pending = 1;

    __real_esp_panic_handler(info);
}

static void load_from_nvs(void)
{
    memset(s_cached, 0, sizeof(s_cached));
    s_cached_valid[0] = false;
    s_cached_valid[1] = false;
    s_total_crashes = 0;

    nvs_handle_t h;
    if (nvs_open(CRASH_NVS_NS, NVS_READONLY, &h) != ESP_OK) return;

    (void)nvs_get_u32(h, "total", &s_total_crashes);
    const char *keys[HALODIAL_CRASH_SLOTS] = { "c0", "c1" };
    for (int i = 0; i < HALODIAL_CRASH_SLOTS; i++) {
        size_t sz = sizeof(halodial_crash_rec_t);
        if (nvs_get_blob(h, keys[i], &s_cached[i], &sz) == ESP_OK &&
            sz == sizeof(halodial_crash_rec_t) &&
            s_cached[i].magic == CRASH_REC_MAGIC) {
            s_cached_valid[i] = true;
        }
    }
    nvs_close(h);
}

void halodial_crash_init(void)
{
    load_from_nvs();

    if (s_rtc_stage.magic == CRASH_RTC_MAGIC &&
        s_rtc_stage.pending == 1 &&
        s_rtc_stage.rec.magic == CRASH_REC_MAGIC) {
        /* Shift slot 0 -> slot 1, write new crash into slot 0 */
        s_total_crashes++;
        halodial_crash_rec_t fresh = s_rtc_stage.rec;
        fresh.seq = s_total_crashes;

        if (s_cached_valid[0]) {
            s_cached[1] = s_cached[0];
            s_cached_valid[1] = true;
        }
        s_cached[0] = fresh;
        s_cached_valid[0] = true;

        nvs_handle_t h;
        if (nvs_open(CRASH_NVS_NS, NVS_READWRITE, &h) == ESP_OK) {
            nvs_set_u32(h, "total", s_total_crashes);
            nvs_set_blob(h, "c0", &s_cached[0], sizeof(s_cached[0]));
            if (s_cached_valid[1]) {
                nvs_set_blob(h, "c1", &s_cached[1], sizeof(s_cached[1]));
            }
            nvs_commit(h);
            nvs_close(h);
        }

        ESP_LOGW(TAG, "Saved crash #%lu: core=%ld task=%s reason=%s pc=0x%08lx bt_len=%u",
                 (unsigned long)fresh.seq, (long)fresh.core, fresh.task, fresh.reason,
                 (unsigned long)fresh.pc, (unsigned)fresh.bt_len);
    }

    /* Clear pending flag so normal resets don't re-record the old crash */
    s_rtc_stage.magic = CRASH_RTC_MAGIC;
    s_rtc_stage.pending = 0;
}

bool halodial_crash_get(int slot, halodial_crash_rec_t *out)
{
    if (!out || slot < 0 || slot >= HALODIAL_CRASH_SLOTS) return false;
    if (!s_cached_valid[slot]) return false;
    *out = s_cached[slot];
    return true;
}

uint32_t halodial_crash_get_total(void)
{
    return s_total_crashes;
}

void halodial_crash_clear(void)
{
    memset(s_cached, 0, sizeof(s_cached));
    s_cached_valid[0] = false;
    s_cached_valid[1] = false;
    s_total_crashes = 0;
    nvs_handle_t h;
    if (nvs_open(CRASH_NVS_NS, NVS_READWRITE, &h) == ESP_OK) {
        nvs_erase_all(h);
        nvs_commit(h);
        nvs_close(h);
    }
}
