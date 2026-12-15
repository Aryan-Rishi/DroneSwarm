// logger.h - the node's only path to the serial port for structured log lines.
//
// Every line is  "<unix_ms> <TAG> key=value ..."  (the Lab09 Ex1 format), so
// logs from different boards can be merged and compared on one timeline once
// NTP is running (Phase D). Before NTP sync, unix_ms counts from 1970 + boot.
//
// Callers format into a fixed-size message and hand it to the logger task with
// a ZERO timeout: if the queue is full the line is dropped and counted, never
// waited for. The logger task runs at the lowest application priority, so
// printing (slow: ~10 ms per 100 chars at 115200 baud) never delays real work.
//
// The physics task must NOT call log_line(): even formatting a string costs
// tens of microseconds. Physics is observed through its period monitor instead.
#pragma once

#include <stdint.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "period_monitor.h"

#ifdef __cplusplus
extern "C" {
#endif

#define LOG_TAG_LEN   8
#define LOG_TEXT_LEN  160
#define LOG_QUEUE_LEN 32
#define LOG_MAX_WATCH 8

void logger_start(void);

// Queue one line. Never blocks; returns without logging if the queue is full.
void log_line(const char *tag, const char *fmt, ...) __attribute__((format(printf, 2, 3)));

// Ask the logger to report on a task: stack headroom (SYS line) and, if pm is
// not NULL, its timing summary (SUM line every window, HIST line every 60 s).
void logger_watch(const char *name, TaskHandle_t task, period_monitor_t *pm);

// Lines dropped because the queue was full, since boot.
uint32_t logger_drops(void);

// Wall-clock time used in log lines (NTP-synchronised once Phase D is done).
int64_t log_time_ms(void);

#ifdef __cplusplus
}
#endif
