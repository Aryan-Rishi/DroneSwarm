// tasks.c - swarm_ctrl task stub (see tasks.h)
#include "tasks.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_err.h"
#include "esp_task_wdt.h"
#include "config.h"
#include "logger.h"
#include "period_monitor.h"
#include "physics.h"
#include "radio_task.h"

static period_monitor_t s_ctrl_mon;

// ---- swarm_ctrl ------------------------------------------------------------
// 10 Hz. Reads own state and a copy of the neighbour table, computes a velocity
// and yaw-rate command, and hands it to physics with xQueueOverwrite. Physics
// always uses the newest command it has.
static void swarm_ctrl_task(void *arg)
{
    ESP_ERROR_CHECK(esp_task_wdt_add(NULL));
    TickType_t wake = xTaskGetTickCount();

    while (1) {
        BaseType_t delayed = xTaskDelayUntil(&wake, pdMS_TO_TICKS(CTRL_PERIOD_MS));
        pm_release(&s_ctrl_mon, delayed);

        // The stub does not use the table yet, but takes the copy so that the
        // timing figures include it. If it is busy, the previous copy remains.
        static neighbours_t nbrs;   // static: too big for the stack
        radio_get_neighbours(&nbrs);

        phys_state_t self;
        if (physics_get(&self)) {
            // STUB (Phase F replaces this): a slow circle, so the physics has
            // something to integrate. 2 m/s at 5 deg/s gives a radius of
            // v/omega = 2 / 0.0873 = 22.9 m, which stays inside the cube from
            // the start point at the centre.
            phys_cmd_t cmd = { .speed = 2000.0f, .climb = 0.0f, .yaw_rate = 500.0f };
            physics_command(&cmd);
        }

        esp_task_wdt_reset();
        pm_done(&s_ctrl_mon);
    }
}

// ---- start -----------------------------------------------------------------

void tasks_start(void)
{
    TaskHandle_t h;
    pm_init(&s_ctrl_mon, "ctrl", CTRL_PERIOD_MS, CONFIG_CW1_SUM_PERIOD_MS);
    BaseType_t ok = xTaskCreatePinnedToCore(swarm_ctrl_task, "swarm_ctrl", CTRL_STACK, NULL,
                                            CTRL_PRIO, &h, CTRL_CORE);
    configASSERT(ok == pdPASS);
    logger_watch("ctrl", h, &s_ctrl_mon);
}
