// period_monitor.h - measures how well a periodic task keeps its schedule.
//
// For the brief's evidence (p.6: "latency and jitter of periodic tasks"; p.2:
// evidence that the target rates are met). Each periodic task owns one
// monitor and calls:
//
//     BaseType_t delayed = xTaskDelayUntil(&wake, period);
//     pm_release(&mon, delayed);    // straight after waking
//     ... the task's work ...
//     pm_done(&mon);                // when the work is finished
//
// Three things are measured for every release k:
//   lateness  = actual start - ideal start, where ideal start = anchor + k*period
//               (how late the scheduler ran us; 0 is perfect)
//   period    = this start - previous start  (what Lab08 Ex1 measured)
//   exec      = pm_done time - start         (our own run time)
// plus "missed": xTaskDelayUntil returned pdFALSE, meaning the next deadline
// had already passed when we asked to sleep (we overran a whole period).
//
// Nothing here blocks: the owning task publishes a summary once per window
// with xQueueOverwrite, and the logger task takes it with a zero timeout.
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"

#ifdef __cplusplus
extern "C" {
#endif

#define PM_HIST_BINS    64      // lateness histogram: 63 bins of PM_HIST_US ...
#define PM_HIST_US      25      // ... plus a last bin for everything >= 63*25 = 1575 us

typedef struct {
    const char *name;
    uint32_t period_us;

    // This window (reset every summary)
    uint32_t n;                         // releases
    uint32_t missed;                    // xTaskDelayUntil said we were already late
    int32_t  late_min_us, late_max_us;
    int64_t  late_sum_us;
    uint32_t late_p50_us, late_p99_us;  // upper edge of the histogram bin
    int32_t  period_min_us, period_max_us;
    int32_t  exec_max_us;
    int64_t  exec_sum_us;

    // Since boot
    uint64_t total_n, total_missed;
    int32_t  total_late_max_us;
    int32_t  total_exec_max_us;
    uint32_t hist[PM_HIST_BINS];        // lateness distribution since boot
} pm_summary_t;

typedef struct {
    // Set by pm_init
    const char   *name;
    uint32_t      period_us;
    uint32_t      window_us;
    QueueHandle_t q;                    // length 1, newest summary

    // Owned by the task being measured
    bool     started;
    int64_t  anchor_us;                 // start time of release 0
    int64_t  base_us;                   // smallest raw offset seen (see .c)
    uint64_t k;                         // release index
    int64_t  start_us, last_start_us, window_start_us;
    uint16_t whist[PM_HIST_BINS];       // this window's histogram
    pm_summary_t s;                     // being accumulated
} period_monitor_t;

// Call once, before the task starts. period_ms is the task's period;
// window_ms is how often a summary is published (CONFIG_CW1_SUM_PERIOD_MS).
void pm_init(period_monitor_t *pm, const char *name, uint32_t period_ms, uint32_t window_ms);

// Call immediately after xTaskDelayUntil returns, passing its return value.
void pm_release(period_monitor_t *pm, BaseType_t delayed);

// Call when this period's work is done. Publishes a summary when the window ends.
void pm_done(period_monitor_t *pm);

// For the logger: takes the newest unread summary, never blocks.
bool pm_take_summary(period_monitor_t *pm, pm_summary_t *out);

#ifdef __cplusplus
}
#endif
