/*
 * event_logic.h - pure, hardware-independent alert rules (unit-tested on the host:
 * `pio test -e native`, see firmware/test/test_event_logic).
 *
 *  1. Condition engine with hysteresis: temperature / humidity bands, tilt, proximity
 *     obstruction (must persist), and per-sensor fault after N consecutive failed reads.
 *     A condition is reported once when it becomes active and once when it clears, so
 *     there is no flapping and no "room OK" claim while a sensor is faulty.
 *  2. Local alarm (buzzer) state machine: ACK silences, MUTE suppresses for a fixed time,
 *     per-source cooldown and auto-silence, so there are no uncontrolled repeating alarms.
 */
#ifndef EVENT_LOGIC_H
#define EVENT_LOGIC_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    float temp_low_c, temp_high_c, temp_hyst_c;
    float rh_low, rh_high, rh_hyst;
    float tilt_deg, tilt_hyst_deg;
    uint16_t prox_obstruct;          /* AP3216C PS raw count (0..1023) */
    uint32_t obstruct_ms;            /* must stay above for this long */
    uint8_t fault_after;             /* consecutive failed reads -> sensor fault */
} el_thresholds_t;

enum {
    EL_TEMP_HIGH = 0, EL_TEMP_LOW, EL_RH_HIGH, EL_RH_LOW,
    EL_TILTED, EL_OBSTRUCTED,
    EL_FAULT_AHT, EL_FAULT_ALS, EL_FAULT_IMU,
    EL_COUNT
};

#define EL_VALID_AHT 0x01u
#define EL_VALID_ALS 0x02u
#define EL_VALID_IMU 0x04u

typedef struct {
    float t_c, rh, tilt_deg;
    uint16_t prox;
    uint8_t valid;                   /* EL_VALID_* bits for this sample */
    uint32_t now_ms;
} el_sample_t;

typedef struct { uint8_t cond; uint8_t active; } el_change_t;

typedef struct {
    el_thresholds_t th;
    uint8_t active[EL_COUNT];
    uint8_t fails[3];
    uint8_t prox_high;
    uint32_t prox_since;
} el_state_t;

void el_default_thresholds(el_thresholds_t *th);
void el_init(el_state_t *s, const el_thresholds_t *th);
/* Feed one sample; writes up to max_out condition changes; returns how many. */
int el_update(el_state_t *s, const el_sample_t *in, el_change_t *out, int max_out);
uint32_t el_active_mask(const el_state_t *s);
const char *el_cond_name(int cond);
/* 1 = warning (environment), 2 = alert (safety), 3 = fault */
int el_cond_severity(int cond);

/* ------------------------------------------------------------------ local alarm */
enum { AL_SRC_CRY = 0, AL_SRC_SAFETY, AL_SRC_FAULT, AL_SRC_ENV, AL_SRC_COUNT };   /* priority order */

typedef struct {
    uint32_t cooldown_ms;            /* same source cannot re-ring within this time (unless ACKed) */
    uint32_t mute_ms;                /* MUTE key duration */
    uint32_t max_ring_ms[AL_SRC_COUNT];
    bool ringing;
    uint8_t source;
    uint32_t ring_since;
    bool muted;
    uint32_t muted_until;
    bool started[AL_SRC_COUNT];
    uint32_t last_start[AL_SRC_COUNT];
} el_alarm_t;

void al_init(el_alarm_t *a, uint32_t cooldown_ms, uint32_t mute_ms);
/* Returns true if the buzzer starts (or switches to this higher-priority source). */
bool al_trigger(el_alarm_t *a, int src, uint32_t now_ms);
void al_ack(el_alarm_t *a);
void al_mute(el_alarm_t *a, uint32_t now_ms);
void al_tick(el_alarm_t *a, uint32_t now_ms);
bool al_is_muted(const el_alarm_t *a, uint32_t now_ms);
uint32_t al_mute_left_ms(const el_alarm_t *a, uint32_t now_ms);
int al_source_for_cond(int cond);

#ifdef __cplusplus
}
#endif
#endif /* EVENT_LOGIC_H */
