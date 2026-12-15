// logger.c - see logger.h
#include "logger.h"
#include <stdarg.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include "freertos/queue.h"
#include "esp_heap_caps.h"
#include "config.h"
#include "time_sync.h"

typedef struct {
    int64_t t_ms;
    char tag[LOG_TAG_LEN];
    char text[LOG_TEXT_LEN];
} log_msg_t;

typedef struct {
    const char *name;
    TaskHandle_t task;
    period_monitor_t *pm;
} watch_t;

static QueueHandle_t s_q;
static atomic_uint s_drops;
static watch_t s_watch[LOG_MAX_WATCH];
static atomic_int s_nwatch;

int64_t log_time_ms(void)
{
    return time_now_us() / 1000;
}

uint32_t logger_drops(void)
{
    return atomic_load(&s_drops);
}

void log_line(const char *tag, const char *fmt, ...)
{
    if (!s_q) return;
    log_msg_t m;
    m.t_ms = log_time_ms();   // the time of the event, not of printing
    strlcpy(m.tag, tag, sizeof(m.tag));
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(m.text, sizeof(m.text), fmt, ap);
    va_end(ap);
    if (xQueueSend(s_q, &m, 0) != pdTRUE) {
        atomic_fetch_add(&s_drops, 1);
    }
}

void logger_watch(const char *name, TaskHandle_t task, period_monitor_t *pm)
{
    int i = atomic_load(&s_nwatch);
    if (!task || i >= LOG_MAX_WATCH) return;
    s_watch[i] = (watch_t){ name, task, pm };
    atomic_store(&s_nwatch, i + 1);   // publish only once the entry is filled in
}

// ---- Output (logger task only) --------------------------------------------

static void print_sum(int64_t t_ms, const pm_summary_t *s)
{
    int32_t mean_late = s->n ? (int32_t)(s->late_sum_us / s->n) : 0;
    int32_t mean_exec = s->n ? (int32_t)(s->exec_sum_us / s->n) : 0;
    printf("%lld SUM task=%s period_us=%lu n=%lu miss=%lu "
           "late_us=%ld/%ld/%lu/%lu/%ld "            // min/mean/p50/p99/max
           "period_us_range=%ld..%ld exec_us=%ld/%ld "  // mean/max
           "tot_n=%llu tot_miss=%llu tot_late_max_us=%ld tot_exec_max_us=%ld\n",
           t_ms, s->name, (unsigned long)s->period_us, (unsigned long)s->n,
           (unsigned long)s->missed,
           (long)s->late_min_us, (long)mean_late, (unsigned long)s->late_p50_us,
           (unsigned long)s->late_p99_us, (long)s->late_max_us,
           (long)s->period_min_us, (long)s->period_max_us,
           (long)mean_exec, (long)s->exec_max_us,
           (unsigned long long)s->total_n, (unsigned long long)s->total_missed,
           (long)s->total_late_max_us, (long)s->total_exec_max_us);
}

static void print_hist(int64_t t_ms, const pm_summary_t *s)
{
    int last = PM_HIST_BINS - 1;
    while (last > 0 && s->hist[last] == 0) last--;   // trim trailing zeros
    printf("%lld HIST task=%s bin_us=%d counts=", t_ms, s->name, PM_HIST_US);
    for (int b = 0; b <= last; b++) {
        printf(b ? ",%lu" : "%lu", (unsigned long)s->hist[b]);
    }
    printf("\n");
}

static void print_sys(int64_t t_ms)
{
    printf("%lld SYS free_heap=%lu min_free_heap=%lu log_drops=%lu stack_free=",
           t_ms, (unsigned long)esp_get_free_heap_size(),
           (unsigned long)esp_get_minimum_free_heap_size(), (unsigned long)logger_drops());
    int n = atomic_load(&s_nwatch);
    for (int i = 0; i < n; i++) {
        // High-water mark: the least free stack this task has ever had (bytes)
        printf(i ? ",%s:%u" : "%s:%u", s_watch[i].name,
               (unsigned)uxTaskGetStackHighWaterMark(s_watch[i].task));
    }
    printf("\n");
}

static void logger_task(void *arg)
{
    const TickType_t sum_period = pdMS_TO_TICKS(CONFIG_CW1_SUM_PERIOD_MS);
    TickType_t next_sum = xTaskGetTickCount() + sum_period;
    int sums = 0;
    static pm_summary_t last[LOG_MAX_WATCH];   // static: ~350 B each, too big for the stack
    static bool have[LOG_MAX_WATCH];
    static log_msg_t m;

    while (1) {
        // Sleep until a line arrives or the next summary is due, whichever is first
        TickType_t now = xTaskGetTickCount();
        TickType_t left = next_sum - now;
        TickType_t wait = left <= sum_period ? left : 0;   // "negative" (wrapped) means overdue
        if (xQueueReceive(s_q, &m, wait) == pdTRUE) {
            printf("%lld %s %s\n", m.t_ms, m.tag, m.text);
        }
        now = xTaskGetTickCount();
        if ((TickType_t)(now - next_sum) >= 0x80000000u) continue;   // not due yet

        // Time for the periodic summary lines
        next_sum += sum_period;
        int64_t t_ms = log_time_ms();
        int n = atomic_load(&s_nwatch);
        for (int i = 0; i < n; i++) {
            if (s_watch[i].pm && pm_take_summary(s_watch[i].pm, &last[i])) {
                have[i] = true;
                print_sum(t_ms, &last[i]);
            }
        }
        if (++sums % (60000 / CONFIG_CW1_SUM_PERIOD_MS) == 0) {   // about once a minute
            for (int i = 0; i < n; i++) {
                if (have[i]) print_hist(t_ms, &last[i]);
            }
            print_sys(t_ms);
        }
    }
}

void logger_start(void)
{
    s_q = xQueueCreate(LOG_QUEUE_LEN, sizeof(log_msg_t));
    configASSERT(s_q);
    BaseType_t ok = xTaskCreatePinnedToCore(logger_task, "logger", LOGGER_STACK, NULL,
                                            LOGGER_PRIO, NULL, LOGGER_CORE);
    configASSERT(ok == pdPASS);
}
