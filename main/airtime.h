// airtime.h - the 1 % duty-cycle budget, enforced in code (HW-08, HW-09).
//
// A token bucket, from Lab4 ex4.cpp. Credit is measured in microseconds of
// airtime. It builds up at a steady rate, up to a cap, and every packet spends
// its time on air. In any interval T the node can send at most
//
//     AIRTIME_CAP_US + rate * T
//
// so with rate = (36 s - cap) / 3600 s, EVERY one-hour window holds at most
// 36 s = 1 % of airtime, not just the average hour.
//
// The bucket starts EMPTY, so a reset (or a crash loop) never earns airtime.
//
// No RTOS or hardware calls: the caller passes the time in, so the same code is
// tested on the laptop (test/test_airtime.c). Only radio_io uses it, so it
// needs no lock.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define AIRTIME_WINDOW_US  3600e6   // IR2030/1/16 measures duty cycle over one hour
#define AIRTIME_LIMIT      0.01     // 1 %
#define AIRTIME_CAP_US     3e6      // most credit that can be saved up
#define AIRTIME_RATE       ((AIRTIME_LIMIT * AIRTIME_WINDOW_US - AIRTIME_CAP_US) / AIRTIME_WINDOW_US)

typedef struct {
    double  credit_us;
    int64_t updated_us;   // when credit_us was last brought up to date
} airtime_t;

void airtime_init(airtime_t *a, int64_t now_us);

// Credit available now, in microseconds of airtime.
double airtime_credit_us(airtime_t *a, int64_t now_us);

// Call before EVERY transmission. Returns true and takes the credit if the
// packet fits in the budget; returns false and changes nothing if it does not.
bool airtime_try_spend(airtime_t *a, int64_t now_us, uint32_t cost_us);

#ifdef __cplusplus
}
#endif
