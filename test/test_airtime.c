// Host test for the airtime budget. Build and run from the project root:
//   gcc -Wall -Wextra -Imain test/test_airtime.c main/airtime.c -o /tmp/test_airtime && /tmp/test_airtime
#include <stdio.h>
#include <stdlib.h>
#include "airtime.h"

#define TOA_US   47000            // getTimeOnAir(47) at SF7/250 kHz/CR4-5
#define HOUR_US  3600000000LL
#define MAX_TX   200000

static int failures;
#define CHECK(cond, ...) do { \
    printf("%s  ", (cond) ? "PASS" : "FAIL"); printf(__VA_ARGS__); printf("\n"); \
    if (!(cond)) failures++; } while (0)

static int64_t sent[MAX_TX];

// Most airtime sent in any one-hour window (windows starting at each packet)
static double worst_hour_us(int n)
{
    double worst = 0;
    for (int i = 0, j = 0; i < n; i++) {
        while (j < n && sent[j] < sent[i] + HOUR_US) j++;
        double used = (double)(j - i) * TOA_US;
        if (used > worst) worst = used;
    }
    return worst;
}

int main(void)
{
    airtime_t a;

    airtime_init(&a, 1000);
    CHECK(!airtime_try_spend(&a, 1000, TOA_US), "starts empty: no packet straight after boot");
    CHECK(airtime_credit_us(&a, 500) == 0, "time going backwards earns nothing");

    airtime_init(&a, 0);
    CHECK(airtime_credit_us(&a, 10 * HOUR_US) == AIRTIME_CAP_US, "credit stops at the cap");

    double before = airtime_credit_us(&a, 10 * HOUR_US);
    CHECK(!airtime_try_spend(&a, 10 * HOUR_US, (uint32_t)AIRTIME_CAP_US + 1) &&
          airtime_credit_us(&a, 10 * HOUR_US) == before, "a refused packet costs nothing");

    // Worst case: idle for 2 h to fill the bucket, then try to send every 50 ms for 6 h
    airtime_init(&a, 0);
    int n = 0;
    for (int64_t t = 2 * HOUR_US; t < 8 * HOUR_US && n < MAX_TX; t += 50000) {
        if (airtime_try_spend(&a, t, TOA_US)) sent[n++] = t;
    }
    double worst = worst_hour_us(n) / 1e6;
    CHECK(worst <= 36.0 && worst > 30.0, "greedy sender: worst hour %.2f s of 36 s allowed", worst);

    // Normal schedule: 8 s + 0..1 s, 24 h. The budget must never get in the way.
    airtime_init(&a, 0);
    srand(1);
    n = 0;
    int skipped = 0;
    for (int64_t t = 8000000; t < 24 * HOUR_US && n < MAX_TX; t += 8000000 + rand() % 1000001) {
        if (airtime_try_spend(&a, t, TOA_US)) sent[n++] = t;
        else skipped++;
    }
    worst = worst_hour_us(n) / 1e6;
    CHECK(skipped == 0, "default schedule: %d sent, %d skipped in 24 h", n, skipped);
    CHECK(worst / 3600 < 0.0065, "default schedule: worst hour %.3f %%", 100 * worst / 3600);

    printf("%s\n", failures ? "FAILED" : "all passed");
    return failures != 0;
}
