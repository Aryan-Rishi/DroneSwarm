// physics.c - the physics task (see physics.h)
#include "physics.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "esp_err.h"
#include "esp_task_wdt.h"
#include "config.h"

_Static_assert(PHYS_PERIOD_MS % portTICK_PERIOD_MS == 0,
               "the period must be a whole number of ticks");

// Each queue holds one item, the latest. Overwriting or peeking with no timeout
// never blocks, unlike taking a mutex that another task might be holding.
static QueueHandle_t state_q, cmd_q;
static period_monitor_t s_mon;
static TaskHandle_t s_task;

static void physics_task(void *arg)
{
    phys_t p = *(const phys_t *)arg;
    phys_cmd_t cmd = { 0 };

    // Stalling for 5 s panics and reboots the node (Lab06 Ex4)
    ESP_ERROR_CHECK(esp_task_wdt_add(NULL));

    TickType_t wake = xTaskGetTickCount();
    while (1) {
        // Wakes at fixed times, so our own run time does not add to the period.
        // Returns pdFALSE if the deadline had already passed (an overrun).
        BaseType_t delayed = xTaskDelayUntil(&wake, pdMS_TO_TICKS(PHYS_PERIOD_MS));
        pm_release(&s_mon, delayed);

        xQueuePeek(cmd_q, &cmd, 0);  // keeps the old command if there is none
        physics_step(&p, &cmd, PHYS_PERIOD_MS / 1000.0f);

        phys_state_t s = physics_round(&p);
        xQueueOverwrite(state_q, &s);

        esp_task_wdt_reset();
        pm_done(&s_mon);             // never blocks either: xQueueOverwrite inside
    }
}

void physics_start(const phys_t *initial)
{
    static phys_t start;  // static: the task reads it after we return
    start = *initial;
    state_q = xQueueCreate(1, sizeof(phys_state_t));
    cmd_q   = xQueueCreate(1, sizeof(phys_cmd_t));
    configASSERT(state_q && cmd_q);
    pm_init(&s_mon, "physics", PHYS_PERIOD_MS, CONFIG_CW1_SUM_PERIOD_MS);

    // Highest priority, on core 1, away from the Wi-Fi and timer tasks on core 0
    BaseType_t ok = xTaskCreatePinnedToCore(physics_task, "physics", PHYS_STACK, &start,
                                            PHYS_PRIO, &s_task, PHYS_CORE);
    configASSERT(ok == pdPASS);
}

void physics_command(const phys_cmd_t *cmd) { xQueueOverwrite(cmd_q, cmd); }
bool physics_get(phys_state_t *out)         { return xQueuePeek(state_q, out, 0) == pdTRUE; }
period_monitor_t *physics_monitor(void)     { return &s_mon; }
TaskHandle_t physics_task_handle(void)      { return s_task; }
