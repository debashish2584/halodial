/*
 * halodial_crash.h — Persistent last-2 crash backtrace logger (RTC_NOINIT + NVS).
 *
 * Captures panic core, reason, PC, EXCCAUSE, EXCVADDR, task name, uptime, and
 * up to 10 Xtensa stack backtrace PCs inside __wrap_esp_panic_handler() with
 * zero heap/flash activity, then commits them into a 2-slot NVS ring buffer on
 * next boot so crash logs survive both reboots and power cycles.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define HALODIAL_CRASH_SLOTS     2
#define HALODIAL_CRASH_MAX_BT    10

typedef struct {
    uint32_t magic;
    uint32_t seq;
    int32_t  core;
    uint32_t pc;
    uint32_t sp;
    uint32_t exccause;
    uint32_t excvaddr;
    uint32_t uptime_s;
    uint32_t free_diram;
    uint8_t  bt_len;
    uint32_t bt[HALODIAL_CRASH_MAX_BT];
    char     task[16];
    char     reason[36];
} halodial_crash_rec_t;

/** Call once right after nvs_flash_init() in app_main().
 *  Persists any newly captured RTC panic record into the 2-slot NVS ring buffer. */
void halodial_crash_init(void);

/** Read stored crash record (slot 0 = most recent, slot 1 = previous).
 *  Returns true if that slot holds a valid crash record. */
bool halodial_crash_get(int slot, halodial_crash_rec_t *out);

/** Total crash count recorded across boots (0 if none). */
uint32_t halodial_crash_get_total(void);

/** Erase stored crash records in NVS. */
void halodial_crash_clear(void);

#ifdef __cplusplus
}
#endif
