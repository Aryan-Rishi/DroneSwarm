// physics.h - the physics task: the simulated drone, updated at 50 Hz.
// The model itself is in phys_model.c.
// From Lab8. CW1 changes: C++ guards, priority/core/stack from config.h, the Lab8
// period statistics replaced by a period_monitor (lateness + misses + exec time),
// and the task feeds the task watchdog.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "period_monitor.h"
#include "phys_model.h"

#ifdef __cplusplus
extern "C" {
#endif

#define PHYS_PERIOD_MS  20

// None of these calls ever makes the physics task wait.
void physics_start(const phys_t *initial);
void physics_command(const phys_cmd_t *cmd);
bool physics_get(phys_state_t *out);       // false before the first step

// The physics task's timing monitor (for the logger) and task handle
period_monitor_t *physics_monitor(void);
TaskHandle_t physics_task_handle(void);

#ifdef __cplusplus
}
#endif
