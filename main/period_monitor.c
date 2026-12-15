// period_monitor.c - see period_monitor.h
#include "period_monitor.h"
#include <string.h>
#include "esp_timer.h"

static void window_reset(period_monitor_t *pm, int64_t now)
{
    pm->window_start_us = now;
    memset(pm->whist, 0, sizeof(pm->whist));
    pm->s.n = 0;
    pm->s.missed = 0;
    pm->s.late_min_us = INT32_MAX;
    pm->s.late_max_us = 0;
    pm->s.late_sum_us = 0;
    pm->s.period_min_us = INT32_MAX;
    pm->s.period_max_us = 0;
    pm->s.exec_max_us = 0;
    pm->s.exec_sum_us = 0;
}

void pm_init(period_monitor_t *pm, const char *name, uint32_t period_ms, uint32_t window_ms)
{
    memset(pm, 0, sizeof(*pm));
    pm->name = name;
    pm->period_us = period_ms * 1000;
    pm->window_us = window_ms * 1000;
    pm->q = xQueueCreate(1, sizeof(pm_summary_t));
    configASSERT(pm->q);
    pm->s.name = name;
    pm->s.period_us = pm->period_us;
    window_reset(pm, 0);
}

static int bin_of(int32_t late_us)
{
    int b = late_us / PM_HIST_US;
    return b < PM_HIST_BINS - 1 ? b : PM_HIST_BINS - 1;
}

// Upper edge of the bin holding the q-th fraction of the window's samples
static uint32_t percentile_us(const uint16_t *h, uint32_t n, float q)
{
    uint32_t want = (uint32_t)(q * n + 0.999f), seen = 0;
    for (int b = 0; b < PM_HIST_BINS; b++) {
        seen += h[b];
        if (seen >= want) return (uint32_t)(b + 1) * PM_HIST_US;
    }
    return PM_HIST_BINS * PM_HIST_US;
}

void pm_release(period_monitor_t *pm, BaseType_t delayed)
{
    int64_t now = esp_timer_get_time();
    pm->start_us = now;

    if (!pm->started) {
        // Release 0 defines the grid. The tick that woke us and esp_timer are
        // not perfectly aligned, so its own (small) lateness is unknown; that
        // constant offset is removed below by subtracting the smallest offset
        // ever seen (true lateness can never be negative).
        pm->started = true;
        pm->anchor_us = now;
        pm->base_us = 0;
        pm->k = 0;
        pm->last_start_us = now;
        window_reset(pm, now);
        return;
    }

    pm->k++;
    int64_t raw = now - (pm->anchor_us + (int64_t)pm->k * pm->period_us);
    if (raw < pm->base_us) pm->base_us = raw;
    int32_t late = (int32_t)(raw - pm->base_us);

    int32_t period = (int32_t)(now - pm->last_start_us);
    pm->last_start_us = now;

    pm_summary_t *s = &pm->s;
    s->n++;
    if (delayed == pdFALSE) s->missed++;
    if (late < s->late_min_us) s->late_min_us = late;
    if (late > s->late_max_us) s->late_max_us = late;
    s->late_sum_us += late;
    if (period < s->period_min_us) s->period_min_us = period;
    if (period > s->period_max_us) s->period_max_us = period;

    int b = bin_of(late);
    pm->whist[b]++;
    s->hist[b]++;
    s->total_n++;
    if (delayed == pdFALSE) s->total_missed++;
    if (late > s->total_late_max_us) s->total_late_max_us = late;
}

void pm_done(period_monitor_t *pm)
{
    if (!pm->started || pm->k == 0) return;   // release 0 is not measured
    int64_t now = esp_timer_get_time();
    pm_summary_t *s = &pm->s;

    int32_t exec = (int32_t)(now - pm->start_us);
    if (exec > s->exec_max_us) s->exec_max_us = exec;
    if (exec > s->total_exec_max_us) s->total_exec_max_us = exec;
    s->exec_sum_us += exec;

    if (now - pm->window_start_us >= (int64_t)pm->window_us && s->n > 0) {
        s->late_p50_us = percentile_us(pm->whist, s->n, 0.50f);
        s->late_p99_us = percentile_us(pm->whist, s->n, 0.99f);
        xQueueOverwrite(pm->q, s);   // never blocks
        window_reset(pm, now);
    }
}

bool pm_take_summary(period_monitor_t *pm, pm_summary_t *out)
{
    return pm->q && xQueueReceive(pm->q, out, 0) == pdTRUE;
}
