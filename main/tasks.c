// tasks.c - swarm_ctrl task (see tasks.h)
#include "tasks.h"
#include <math.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_err.h"
#include "esp_task_wdt.h"
#include "esp_timer.h"
#include "config.h"
#include "logger.h"
#include "node.h"
#include "period_monitor.h"
#include "physics.h"
#include "radio_task.h"
#include "swarm.h"

static period_monitor_t s_ctrl_mon;

// Distances are to where the neighbours should be now, as this node predicts it.
// tools/check_swarm.py works out the real ones from all the boards' logs.
static void log_summary(const swarm_t *s, const neighbours_t *t, float nearest_mm, float accel)
{
    const uint8_t *l = t->leader;
    log_line("SUM", "task=swarm lead=%d leader=%02x%02x%02x%02x%02x%02x dist_mm=%.0f sep_min_mm=%.0f "
             "acc_max=%.0f speed=%.0f climb=%.0f yaw=%.0f",
             s->leading, l[0], l[1], l[2], l[3], l[4], l[5], (double)s->leader_mm, (double)nearest_mm,
             (double)accel, (double)s->cmd.speed, (double)s->cmd.climb, (double)s->cmd.yaw_rate);
}

// 10 Hz. Reads our own state and a copy of the neighbour table, works out a
// velocity and turn rate, and hands it to physics with xQueueOverwrite. Physics
// always uses the newest command it has.
static void swarm_ctrl_task(void *arg)
{
    static neighbours_t nbrs;   // static: too big for the stack
    swarm_t swarm;
    neighbours_init(&nbrs, node_id());   // alone, until the radio says otherwise
    swarm_init(&swarm);

    ESP_ERROR_CHECK(esp_task_wdt_add(NULL));
    int64_t next_sum_us = esp_timer_get_time() + CONFIG_CW1_SUM_PERIOD_MS * 1000LL;
    float nearest_mm = -1, accel = 0;   // the closest and the hardest since the last SUM line
    TickType_t wake = xTaskGetTickCount();

    while (1) {
        BaseType_t delayed = xTaskDelayUntil(&wake, pdMS_TO_TICKS(CTRL_PERIOD_MS));
        pm_release(&s_ctrl_mon, delayed);

        radio_get_neighbours(&nbrs);   // if it is busy, the previous copy remains

        phys_state_t self;
        if (physics_get(&self)) {
            swarm_step(&swarm, &self, &nbrs, esp_timer_get_time(), CTRL_PERIOD_MS / 1000.0f);
            physics_command(&swarm.cmd);
            if (swarm.nearest_mm >= 0 && (nearest_mm < 0 || swarm.nearest_mm < nearest_mm)) nearest_mm = swarm.nearest_mm;
            accel = fmaxf(accel, swarm.accel);
        }
        if (esp_timer_get_time() >= next_sum_us) {
            next_sum_us += CONFIG_CW1_SUM_PERIOD_MS * 1000LL;
            log_summary(&swarm, &nbrs, nearest_mm, accel);
            nearest_mm = -1;
            accel = 0;
        }

        esp_task_wdt_reset();
        pm_done(&s_ctrl_mon);
    }
}

void tasks_start(void)
{
    TaskHandle_t h;
    pm_init(&s_ctrl_mon, "ctrl", CTRL_PERIOD_MS, CONFIG_CW1_SUM_PERIOD_MS);
    BaseType_t ok = xTaskCreatePinnedToCore(swarm_ctrl_task, "swarm_ctrl", CTRL_STACK, NULL,
                                            CTRL_PRIO, &h, CTRL_CORE);
    configASSERT(ok == pdPASS);
    logger_watch("ctrl", h, &s_ctrl_mon);
}
