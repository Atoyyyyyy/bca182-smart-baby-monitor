/*
 * event_logic.c - see event_logic.h. No HAL / RTOS dependencies.
 */
#include "event_logic.h"
#include <string.h>

void el_default_thresholds(el_thresholds_t *th)
{
    th->temp_low_c = 20.0f;  th->temp_high_c = 28.0f; th->temp_hyst_c = 0.5f;
    th->rh_low = 30.0f;      th->rh_high = 70.0f;     th->rh_hyst = 2.0f;
    th->tilt_deg = 30.0f;    th->tilt_hyst_deg = 5.0f;
    th->prox_obstruct = 800; th->obstruct_ms = 10000;
    th->fault_after = 3;
}

void el_init(el_state_t *s, const el_thresholds_t *th)
{
    memset(s, 0, sizeof *s);
    s->th = *th;
}

static void set(el_state_t *s, int c, bool on, el_change_t *out, int max_out, int *n)
{
    if ((s->active[c] != 0) == on) return;
    s->active[c] = on ? 1u : 0u;
    if (*n < max_out) {
        out[*n].cond = (uint8_t)c;
        out[*n].active = on ? 1u : 0u;
        (*n)++;
    }
}

/* band with hysteresis: enters when beyond limit, leaves when back inside by hyst */
static void band_high(el_state_t *s, int c, float v, float limit, float hyst, el_change_t *o, int m, int *n)
{
    if (!s->active[c] && v > limit) set(s, c, true, o, m, n);
    else if (s->active[c] && v <= limit - hyst) set(s, c, false, o, m, n);
}

static void band_low(el_state_t *s, int c, float v, float limit, float hyst, el_change_t *o, int m, int *n)
{
    if (!s->active[c] && v < limit) set(s, c, true, o, m, n);
    else if (s->active[c] && v >= limit + hyst) set(s, c, false, o, m, n);
}

static bool sensor_ok(el_state_t *s, int idx, int fault_cond, bool valid, el_change_t *o, int m, int *n)
{
    if (valid) {
        s->fails[idx] = 0;
        set(s, fault_cond, false, o, m, n);
        return true;
    }
    if (s->fails[idx] < 255) s->fails[idx]++;
    if (s->fails[idx] >= s->th.fault_after) set(s, fault_cond, true, o, m, n);
    return false;
}

int el_update(el_state_t *s, const el_sample_t *in, el_change_t *out, int max_out)
{
    int n = 0;
    const el_thresholds_t *t = &s->th;

    if (sensor_ok(s, 0, EL_FAULT_AHT, (in->valid & EL_VALID_AHT) != 0, out, max_out, &n)) {
        band_high(s, EL_TEMP_HIGH, in->t_c, t->temp_high_c, t->temp_hyst_c, out, max_out, &n);
        band_low(s, EL_TEMP_LOW, in->t_c, t->temp_low_c, t->temp_hyst_c, out, max_out, &n);
        band_high(s, EL_RH_HIGH, in->rh, t->rh_high, t->rh_hyst, out, max_out, &n);
        band_low(s, EL_RH_LOW, in->rh, t->rh_low, t->rh_hyst, out, max_out, &n);
    }
    if (sensor_ok(s, 1, EL_FAULT_ALS, (in->valid & EL_VALID_ALS) != 0, out, max_out, &n)) {
        if (in->prox >= t->prox_obstruct) {
            if (!s->prox_high) { s->prox_high = 1; s->prox_since = in->now_ms; }
            if (in->now_ms - s->prox_since >= t->obstruct_ms) set(s, EL_OBSTRUCTED, true, out, max_out, &n);
        } else {
            s->prox_high = 0;
            if (in->prox < (uint16_t)(t->prox_obstruct * 8u / 10u)) set(s, EL_OBSTRUCTED, false, out, max_out, &n);
        }
    }
    if (sensor_ok(s, 2, EL_FAULT_IMU, (in->valid & EL_VALID_IMU) != 0, out, max_out, &n)) {
        band_high(s, EL_TILTED, in->tilt_deg, t->tilt_deg, t->tilt_hyst_deg, out, max_out, &n);
    }
    return n;
}

uint32_t el_active_mask(const el_state_t *s)
{
    uint32_t m = 0;
    for (int i = 0; i < EL_COUNT; i++) if (s->active[i]) m |= 1u << i;
    return m;
}

const char *el_cond_name(int c)
{
    static const char *const names[EL_COUNT] = {
        "temp_high", "temp_low", "rh_high", "rh_low", "device_tilted", "obstructed",
        "fault_temp_sensor", "fault_light_sensor", "fault_imu",
    };
    return (c >= 0 && c < EL_COUNT) ? names[c] : "?";
}

int el_cond_severity(int c)
{
    if (c <= EL_RH_LOW) return 1;
    if (c <= EL_OBSTRUCTED) return 2;
    return 3;
}

int al_source_for_cond(int c)
{
    const int sev = el_cond_severity(c);
    return sev == 1 ? AL_SRC_ENV : sev == 2 ? AL_SRC_SAFETY : AL_SRC_FAULT;
}

/* ------------------------------------------------------------------ local alarm */
void al_init(el_alarm_t *a, uint32_t cooldown_ms, uint32_t mute_ms)
{
    memset(a, 0, sizeof *a);
    a->cooldown_ms = cooldown_ms;
    a->mute_ms = mute_ms;
    a->max_ring_ms[AL_SRC_CRY] = 60000;     /* parent also gets the phone notification */
    a->max_ring_ms[AL_SRC_SAFETY] = 60000;
    a->max_ring_ms[AL_SRC_FAULT] = 1500;    /* one long beep */
    a->max_ring_ms[AL_SRC_ENV] = 1000;      /* two short beeps */
}

bool al_is_muted(const el_alarm_t *a, uint32_t now)
{
    return a->muted && (int32_t)(a->muted_until - now) > 0;
}

uint32_t al_mute_left_ms(const el_alarm_t *a, uint32_t now)
{
    return al_is_muted(a, now) ? a->muted_until - now : 0;
}

bool al_trigger(el_alarm_t *a, int src, uint32_t now)
{
    if (src < 0 || src >= AL_SRC_COUNT) return false;
    if (al_is_muted(a, now)) return false;
    if (a->started[src] && now - a->last_start[src] < a->cooldown_ms) return false;
    if (a->ringing && a->source <= src) {          /* a same/higher-priority alarm is already ringing */
        return false;
    }
    a->ringing = true;
    a->source = (uint8_t)src;
    a->ring_since = now;
    a->started[src] = true;
    a->last_start[src] = now;
    return true;
}

void al_ack(el_alarm_t *a)
{
    if (a->ringing) a->started[a->source] = false;  /* a NEW episode after ACK may ring again */
    a->ringing = false;
}

void al_mute(el_alarm_t *a, uint32_t now)
{
    a->ringing = false;
    a->muted = true;
    a->muted_until = now + a->mute_ms;
}

void al_tick(el_alarm_t *a, uint32_t now)
{
    if (a->muted && !al_is_muted(a, now)) a->muted = false;
    if (a->ringing && now - a->ring_since >= a->max_ring_ms[a->source]) a->ringing = false;
}
