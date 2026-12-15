// physics.c - simulated drone, updated at 50 Hz
#include "physics.h"
#include <math.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "esp_err.h"
#include "esp_task_wdt.h"
#include "config.h"

#define RAD_PER_CDEG  (3.14159265f / 18000.0f)

_Static_assert(PHYS_PERIOD_MS % portTICK_PERIOD_MS == 0,
               "the period must be a whole number of ticks");

static float clampf(float v, float lo, float hi)
{
    return v < lo ? lo : v > hi ? hi : v;
}

// ---- Model ----------------------------------------------------------------

void physics_step(phys_t *p, const phys_cmd_t *cmd, float dt)
{
    float speed = clampf(cmd->speed, 0, PHYS_MAX_SPEED);
    float climb = clampf(cmd->climb, -PHYS_MAX_CLIMB, PHYS_MAX_CLIMB);
    float yaw   = clampf(cmd->yaw_rate, -PHYS_MAX_YAW, PHYS_MAX_YAW);

    // Boundary rule: near a side wall, ignore the commanded yaw and steer for
    // the centre. Near the floor or ceiling, stop moving towards it.
    const float lo = PHYS_WALL_MM, hi = PHYS_CUBE_MM - PHYS_WALL_MM;
    if (p->pos[0] < lo || p->pos[0] > hi || p->pos[1] < lo || p->pos[1] > hi) {
        float to_centre = atan2f(PHYS_CUBE_MM / 2 - p->pos[1],
                                 PHYS_CUBE_MM / 2 - p->pos[0]) / RAD_PER_CDEG;
        float error = remainderf(to_centre - p->heading, 36000.0f);  // shortest way
        yaw = clampf(error / dt, -PHYS_MAX_YAW, PHYS_MAX_YAW);
    }
    if (p->pos[2] < PHYS_FLOOR_MM && climb < 0) climb = 0;
    if (p->pos[2] > PHYS_CUBE_MM - PHYS_FLOOR_MM && climb > 0) climb = 0;

    // Turn, wrapping into 0 <= heading < 36000
    p->heading += yaw * dt;
    if (p->heading >= 36000.0f) p->heading -= 36000.0f;
    if (p->heading < 0.0f)      p->heading += 36000.0f;
    if (p->heading >= 36000.0f) p->heading = 0.0f;  // -tiny + 36000 rounds up

    // The velocity we want points along the heading. Move towards it, changing
    // by no more than the acceleration limit allows in one step.
    float want[3] = { speed * cosf(p->heading * RAD_PER_CDEG),
                      speed * sinf(p->heading * RAD_PER_CDEG),
                      climb };
    float dv[3], size = 0;
    for (int i = 0; i < 3; i++) {
        dv[i] = want[i] - p->vel[i];
        size += dv[i] * dv[i];
    }
    size = sqrtf(size);
    float scale = size > PHYS_MAX_ACCEL * dt ? PHYS_MAX_ACCEL * dt / size : 1.0f;

    for (int i = 0; i < 3; i++) {
        p->vel[i] += dv[i] * scale;
        p->pos[i] += p->vel[i] * dt;
        // Last resort: the boundary rule should mean this never happens
        if (p->pos[i] < 0 || p->pos[i] > PHYS_CUBE_MM) {
            p->pos[i] = clampf(p->pos[i], 0, PHYS_CUBE_MM);
            p->vel[i] = 0;
            p->clamps++;
        }
    }
}

phys_state_t physics_round(const phys_t *p)
{
    phys_state_t s;
    for (int i = 0; i < 3; i++) {
        s.pos[i] = lroundf(p->pos[i]);
        s.vel[i] = lroundf(p->vel[i]);
    }
    s.heading = lroundf(p->heading) % 36000;  // 35999.7 rounds to 0, not 36000
    return s;
}

// ---- Task -----------------------------------------------------------------

// Each queue holds one item, the latest. Overwriting or peeking with no timeout
// never blocks, unlike taking a mutex that another task might be holding.
static QueueHandle_t state_q, cmd_q;
static period_monitor_t s_mon;
static TaskHandle_t s_task;

static void physics_task(void *arg)
{
    phys_t p = *(const phys_t *)arg;
    phys_cmd_t cmd = { 0 };

    // Stalling for 5 s panics and reboots the node (SEC-13)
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
