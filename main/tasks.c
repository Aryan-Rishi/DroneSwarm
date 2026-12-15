// tasks.c - swarm_ctrl and telemetry task stubs (see tasks.h)
#include "tasks.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_err.h"
#include "esp_task_wdt.h"
#include "config.h"
#include "logger.h"
#include "period_monitor.h"
#include "physics.h"

static period_monitor_t s_ctrl_mon, s_telem_mon;

// ---- swarm_ctrl ------------------------------------------------------------
// 10 Hz. Reads own state (and, from Phase E, a snapshot of the neighbour
// table), computes a velocity / yaw-rate command, hands it to physics with
// xQueueOverwrite. Physics always uses the newest command it has.
static void swarm_ctrl_task(void *arg)
{
    ESP_ERROR_CHECK(esp_task_wdt_add(NULL));
    TickType_t wake = xTaskGetTickCount();

    while (1) {
        BaseType_t delayed = xTaskDelayUntil(&wake, pdMS_TO_TICKS(CTRL_PERIOD_MS));
        pm_release(&s_ctrl_mon, delayed);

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

// ---- telemetry -------------------------------------------------------------
// 2 Hz. Phase D: JSON to MQTT with esp_mqtt_client_enqueue (never blocks on
// the network). For now the state goes to the serial log.
static void telemetry_task(void *arg)
{
    TickType_t wake = xTaskGetTickCount();

    while (1) {
        BaseType_t delayed = xTaskDelayUntil(&wake, pdMS_TO_TICKS(TELEM_PERIOD_MS));
        pm_release(&s_telem_mon, delayed);

        phys_state_t s;
        if (physics_get(&s)) {
            log_line("STATE", "x=%ld y=%ld z=%ld vx=%ld vy=%ld vz=%ld hdg=%u",
                     (long)s.pos[0], (long)s.pos[1], (long)s.pos[2],
                     (long)s.vel[0], (long)s.vel[1], (long)s.vel[2], s.heading);
        }

        pm_done(&s_telem_mon);
    }
}

// ---- start -----------------------------------------------------------------

void tasks_start(void)
{
    TaskHandle_t h;
    BaseType_t ok;

    pm_init(&s_ctrl_mon, "ctrl", CTRL_PERIOD_MS, CONFIG_CW1_SUM_PERIOD_MS);
    pm_init(&s_telem_mon, "telem", TELEM_PERIOD_MS, CONFIG_CW1_SUM_PERIOD_MS);

    ok = xTaskCreatePinnedToCore(swarm_ctrl_task, "swarm_ctrl", CTRL_STACK, NULL,
                                 CTRL_PRIO, &h, CTRL_CORE);
    configASSERT(ok == pdPASS);
    logger_watch("ctrl", h, &s_ctrl_mon);

    ok = xTaskCreatePinnedToCore(telemetry_task, "telemetry", TELEM_STACK, NULL,
                                 TELEM_PRIO, &h, TELEM_CORE);
    configASSERT(ok == pdPASS);
    logger_watch("telem", h, &s_telem_mon);
}
