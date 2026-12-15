// tasks.c - radio_io, swarm_ctrl and telemetry task stubs (see tasks.h)
#include "tasks.h"
#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_err.h"
#include "esp_random.h"
#include "esp_rom_sys.h"
#include "esp_task_wdt.h"
#include "esp_timer.h"
#include "config.h"
#include "logger.h"
#include "period_monitor.h"
#include "physics.h"

static period_monitor_t s_ctrl_mon, s_telem_mon;

// ---- radio_io --------------------------------------------------------------
// Not periodic: it sleeps until either a packet arrives (Phase B: the DIO0
// interrupt will call vTaskNotifyGiveFromISR) or RADIO_WAIT_MS passes, then
// checks whether a broadcast is due. Its longest block is RADIO_WAIT_MS, so it
// can always feed the watchdog and expire neighbours on time.
static void radio_io_task(void *arg)
{
    ESP_ERROR_CHECK(esp_task_wdt_add(NULL));
    uint32_t n_tx = 0;
    int64_t last_tx_us = 0;
    int64_t next_tx_us = esp_timer_get_time() + (int64_t)BCAST_INTERVAL_MS * 1000;

    while (1) {
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(RADIO_WAIT_MS));
        esp_task_wdt_reset();

        // Phase B/C/E: if notified, read the packet, verify, update the table.

        int64_t now = esp_timer_get_time();
        if (now >= next_tx_us) {
            // Phase B/C: pack own state, check the airtime budget, transmit.
            phys_state_t s;
            if (physics_get(&s)) {
                log_line("TX", "stub=1 n=%lu gap_ms=%lld x=%ld y=%ld z=%ld",
                         (unsigned long)n_tx, last_tx_us ? (now - last_tx_us) / 1000 : 0,
                         (long)s.pos[0], (long)s.pos[1], (long)s.pos[2]);
                n_tx++;
                last_tx_us = now;
            }
            // Interval plus uniform random jitter, so nodes do not stay in step
            uint32_t jitter_ms = BCAST_JITTER_MS ? esp_random() % (BCAST_JITTER_MS + 1) : 0;
            next_tx_us = now + ((int64_t)BCAST_INTERVAL_MS + jitter_ms) * 1000;
        }
    }
}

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

// ---- stress test (CONFIG_CW1_STRESS_TEST) ----------------------------------
// One task per core at the lowest application priority. Each busy-waits 5 ms
// then prints a long line straight to the UART (bypassing the logger, to load
// the console), then sleeps 1 tick so the idle task can still run and feed the
// watchdog. If physics is truly isolated, its SUM lines do not change.
#if CONFIG_CW1_STRESS_TEST
static void stress_task(void *arg)
{
    int core = (int)(intptr_t)arg;
    uint32_t n = 0;
    while (1) {
        esp_rom_delay_us(5000);   // CPU load
        printf("stress core=%d n=%lu ................................................................\n",
               core, (unsigned long)n++);
        vTaskDelay(1);
    }
}
#endif

// ---- start -----------------------------------------------------------------

void tasks_start(void)
{
    TaskHandle_t h;
    BaseType_t ok;

    pm_init(&s_ctrl_mon, "ctrl", CTRL_PERIOD_MS, CONFIG_CW1_SUM_PERIOD_MS);
    pm_init(&s_telem_mon, "telem", TELEM_PERIOD_MS, CONFIG_CW1_SUM_PERIOD_MS);

    ok = xTaskCreatePinnedToCore(radio_io_task, "radio_io", RADIO_STACK, NULL,
                                 RADIO_PRIO, &h, RADIO_CORE);
    configASSERT(ok == pdPASS);
    logger_watch("radio_io", h, NULL);

    ok = xTaskCreatePinnedToCore(swarm_ctrl_task, "swarm_ctrl", CTRL_STACK, NULL,
                                 CTRL_PRIO, &h, CTRL_CORE);
    configASSERT(ok == pdPASS);
    logger_watch("ctrl", h, &s_ctrl_mon);

    ok = xTaskCreatePinnedToCore(telemetry_task, "telemetry", TELEM_STACK, NULL,
                                 TELEM_PRIO, &h, TELEM_CORE);
    configASSERT(ok == pdPASS);
    logger_watch("telem", h, &s_telem_mon);

#if CONFIG_CW1_STRESS_TEST
    for (int core = 0; core < 2; core++) {
        ok = xTaskCreatePinnedToCore(stress_task, "stress", 3072, (void *)(intptr_t)core,
                                     STRESS_PRIO, NULL, core);
        configASSERT(ok == pdPASS);
    }
    log_line("BOOT", "stress_test=1");
#endif
}
