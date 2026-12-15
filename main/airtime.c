// airtime.c - see airtime.h
#include "airtime.h"

void airtime_init(airtime_t *a, int64_t now_us)
{
    a->credit_us = 0;
    a->updated_us = now_us;
}

double airtime_credit_us(airtime_t *a, int64_t now_us)
{
    if (now_us > a->updated_us) {
        a->credit_us += (double)(now_us - a->updated_us) * AIRTIME_RATE;
        if (a->credit_us > AIRTIME_CAP_US) a->credit_us = AIRTIME_CAP_US;
        a->updated_us = now_us;
    }
    return a->credit_us;
}

bool airtime_try_spend(airtime_t *a, int64_t now_us, uint32_t cost_us)
{
    if (airtime_credit_us(a, now_us) < cost_us) return false;
    a->credit_us -= cost_us;
    return true;
}
