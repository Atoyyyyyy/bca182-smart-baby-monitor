/*
 * Unity tests for lib/event_logic (host build): pio test -e native
 * (on this laptop: see README "Unit tests" - runs inside a Docker image with gcc).
 */
#include <unity.h>
#include "event_logic.h"

static el_state_t s;
static el_change_t ch[EL_COUNT];

static el_sample_t smp(float t, float rh, float tilt, unsigned prox, unsigned valid, unsigned now)
{
    el_sample_t x = { t, rh, tilt, (uint16_t)prox, (uint8_t)valid, now };
    return x;
}
#define ALL (EL_VALID_AHT | EL_VALID_ALS | EL_VALID_IMU)

void setUp(void)
{
    el_thresholds_t th;
    el_default_thresholds(&th);
    el_init(&s, &th);
}
void tearDown(void) {}

/* ------------------------------------------------------------ environment bands */
void test_normal_room_produces_no_events(void)
{
    el_sample_t x = smp(24.0f, 50.0f, 2.0f, 10, ALL, 0);
    TEST_ASSERT_EQUAL_INT(0, el_update(&s, &x, ch, EL_COUNT));
    TEST_ASSERT_EQUAL_UINT32(0, el_active_mask(&s));
}

void test_temp_high_raises_once_and_clears_only_after_hysteresis(void)
{
    el_sample_t x = smp(28.6f, 50, 0, 0, ALL, 0);
    TEST_ASSERT_EQUAL_INT(1, el_update(&s, &x, ch, EL_COUNT));
    TEST_ASSERT_EQUAL_UINT8(EL_TEMP_HIGH, ch[0].cond);
    TEST_ASSERT_EQUAL_UINT8(1, ch[0].active);
    x.t_c = 29.5f; TEST_ASSERT_EQUAL_INT(0, el_update(&s, &x, ch, EL_COUNT));   /* no duplicate */
    x.t_c = 27.8f; TEST_ASSERT_EQUAL_INT(0, el_update(&s, &x, ch, EL_COUNT));   /* inside hysteresis */
    x.t_c = 28.2f; TEST_ASSERT_EQUAL_INT(0, el_update(&s, &x, ch, EL_COUNT));   /* no flapping */
    x.t_c = 27.4f; TEST_ASSERT_EQUAL_INT(1, el_update(&s, &x, ch, EL_COUNT));
    TEST_ASSERT_EQUAL_UINT8(EL_TEMP_HIGH, ch[0].cond);
    TEST_ASSERT_EQUAL_UINT8(0, ch[0].active);
}

void test_temp_low_and_humidity_bands(void)
{
    el_sample_t x = smp(19.0f, 25.0f, 0, 0, ALL, 0);
    TEST_ASSERT_EQUAL_INT(2, el_update(&s, &x, ch, EL_COUNT));
    TEST_ASSERT_TRUE(el_active_mask(&s) & (1u << EL_TEMP_LOW));
    TEST_ASSERT_TRUE(el_active_mask(&s) & (1u << EL_RH_LOW));
    x = smp(24.0f, 75.0f, 0, 0, ALL, 1000);
    TEST_ASSERT_EQUAL_INT(3, el_update(&s, &x, ch, EL_COUNT));                  /* temp_low clr, rh_low clr, rh_high set */
    TEST_ASSERT_EQUAL_UINT32(1u << EL_RH_HIGH, el_active_mask(&s));
}

/* ------------------------------------------------------------ faults */
void test_sensor_fault_after_three_invalid_reads_and_no_stale_ok(void)
{
    el_sample_t x = smp(24, 50, 0, 0, EL_VALID_ALS | EL_VALID_IMU, 0);
    TEST_ASSERT_EQUAL_INT(0, el_update(&s, &x, ch, EL_COUNT));
    TEST_ASSERT_EQUAL_INT(0, el_update(&s, &x, ch, EL_COUNT));
    TEST_ASSERT_EQUAL_INT(1, el_update(&s, &x, ch, EL_COUNT));
    TEST_ASSERT_EQUAL_UINT8(EL_FAULT_AHT, ch[0].cond);
    TEST_ASSERT_EQUAL_INT(3, el_cond_severity(EL_FAULT_AHT));
    /* invalid sample with an out-of-range value must NOT be evaluated */
    x.t_c = 40.0f;
    TEST_ASSERT_EQUAL_INT(0, el_update(&s, &x, ch, EL_COUNT));
    TEST_ASSERT_FALSE(el_active_mask(&s) & (1u << EL_TEMP_HIGH));
    /* recovery clears the fault */
    x.valid = ALL; x.t_c = 24.0f;
    TEST_ASSERT_EQUAL_INT(1, el_update(&s, &x, ch, EL_COUNT));
    TEST_ASSERT_EQUAL_UINT8(EL_FAULT_AHT, ch[0].cond);
    TEST_ASSERT_EQUAL_UINT8(0, ch[0].active);
}

/* ------------------------------------------------------------ safety */
void test_obstruction_needs_persistence_then_clears_with_hysteresis(void)
{
    el_sample_t x = smp(24, 50, 0, 900, ALL, 0);
    TEST_ASSERT_EQUAL_INT(0, el_update(&s, &x, ch, EL_COUNT));
    x.now_ms = 9000;  TEST_ASSERT_EQUAL_INT(0, el_update(&s, &x, ch, EL_COUNT));
    x.now_ms = 10000; TEST_ASSERT_EQUAL_INT(1, el_update(&s, &x, ch, EL_COUNT));
    TEST_ASSERT_EQUAL_UINT8(EL_OBSTRUCTED, ch[0].cond);
    x.prox = 700; x.now_ms = 11000; TEST_ASSERT_EQUAL_INT(0, el_update(&s, &x, ch, EL_COUNT));   /* 700 >= 640 */
    x.prox = 500; x.now_ms = 12000; TEST_ASSERT_EQUAL_INT(1, el_update(&s, &x, ch, EL_COUNT));
    TEST_ASSERT_EQUAL_UINT8(0, ch[0].active);
}

void test_brief_obstruction_is_ignored(void)
{
    el_sample_t x = smp(24, 50, 0, 900, ALL, 0);
    el_update(&s, &x, ch, EL_COUNT);
    x.prox = 100; x.now_ms = 5000; el_update(&s, &x, ch, EL_COUNT);
    x.prox = 900; x.now_ms = 6000; el_update(&s, &x, ch, EL_COUNT);
    x.now_ms = 14000;
    TEST_ASSERT_EQUAL_INT(0, el_update(&s, &x, ch, EL_COUNT));                  /* timer restarted at 6000 */
}

void test_tilt_alert(void)
{
    el_sample_t x = smp(24, 50, 35.0f, 0, ALL, 0);
    TEST_ASSERT_EQUAL_INT(1, el_update(&s, &x, ch, EL_COUNT));
    TEST_ASSERT_EQUAL_UINT8(EL_TILTED, ch[0].cond);
    TEST_ASSERT_EQUAL_INT(AL_SRC_SAFETY, al_source_for_cond(EL_TILTED));
    x.tilt_deg = 27.0f; TEST_ASSERT_EQUAL_INT(0, el_update(&s, &x, ch, EL_COUNT));
    x.tilt_deg = 24.0f; TEST_ASSERT_EQUAL_INT(1, el_update(&s, &x, ch, EL_COUNT));
}

/* ------------------------------------------------------------ local alarm state machine */
void test_alarm_ack_silences_and_new_episode_can_ring(void)
{
    el_alarm_t a;
    al_init(&a, 60000, 300000);
    TEST_ASSERT_TRUE(al_trigger(&a, AL_SRC_CRY, 1000));
    TEST_ASSERT_TRUE(a.ringing);
    al_ack(&a);
    TEST_ASSERT_FALSE(a.ringing);
    TEST_ASSERT_TRUE(al_trigger(&a, AL_SRC_CRY, 5000));                       /* ACK resets cooldown */
}

void test_alarm_cooldown_prevents_repeat_ringing(void)
{
    el_alarm_t a;
    al_init(&a, 60000, 300000);
    TEST_ASSERT_TRUE(al_trigger(&a, AL_SRC_ENV, 0));
    al_tick(&a, 1500);                                                        /* env auto-silences after 1 s */
    TEST_ASSERT_FALSE(a.ringing);
    TEST_ASSERT_FALSE(al_trigger(&a, AL_SRC_ENV, 30000));                     /* within cooldown */
    TEST_ASSERT_TRUE(al_trigger(&a, AL_SRC_ENV, 61000));
}

void test_mute_blocks_then_expires(void)
{
    el_alarm_t a;
    al_init(&a, 60000, 300000);
    al_mute(&a, 0);
    TEST_ASSERT_TRUE(al_is_muted(&a, 1000));
    TEST_ASSERT_FALSE(al_trigger(&a, AL_SRC_CRY, 1000));
    TEST_ASSERT_EQUAL_UINT32(299000, al_mute_left_ms(&a, 1000));
    al_tick(&a, 300001);
    TEST_ASSERT_FALSE(al_is_muted(&a, 300001));
    TEST_ASSERT_TRUE(al_trigger(&a, AL_SRC_CRY, 300001));
}

void test_mute_stops_current_ringing(void)
{
    el_alarm_t a;
    al_init(&a, 60000, 300000);
    al_trigger(&a, AL_SRC_SAFETY, 0);
    al_mute(&a, 10);
    TEST_ASSERT_FALSE(a.ringing);
}

void test_cry_auto_silences_after_max_ring(void)
{
    el_alarm_t a;
    al_init(&a, 60000, 300000);
    al_trigger(&a, AL_SRC_CRY, 0);
    al_tick(&a, 59999);
    TEST_ASSERT_TRUE(a.ringing);
    al_tick(&a, 60000);
    TEST_ASSERT_FALSE(a.ringing);
}

void test_higher_priority_source_preempts_lower(void)
{
    el_alarm_t a;
    al_init(&a, 60000, 300000);
    TEST_ASSERT_TRUE(al_trigger(&a, AL_SRC_ENV, 0));
    TEST_ASSERT_TRUE(al_trigger(&a, AL_SRC_CRY, 100));
    TEST_ASSERT_EQUAL_UINT8(AL_SRC_CRY, a.source);
    TEST_ASSERT_FALSE(al_trigger(&a, AL_SRC_SAFETY, 200));                    /* lower than CRY: keep CRY */
    TEST_ASSERT_EQUAL_UINT8(AL_SRC_CRY, a.source);
}

void test_names_and_severity(void)
{
    TEST_ASSERT_EQUAL_STRING("temp_high", el_cond_name(EL_TEMP_HIGH));
    TEST_ASSERT_EQUAL_STRING("device_tilted", el_cond_name(EL_TILTED));
    TEST_ASSERT_EQUAL_INT(1, el_cond_severity(EL_RH_LOW));
    TEST_ASSERT_EQUAL_INT(2, el_cond_severity(EL_OBSTRUCTED));
    TEST_ASSERT_EQUAL_STRING("?", el_cond_name(99));
}

int main(int argc, char **argv)
{
    (void)argc; (void)argv;
    UNITY_BEGIN();
    RUN_TEST(test_normal_room_produces_no_events);
    RUN_TEST(test_temp_high_raises_once_and_clears_only_after_hysteresis);
    RUN_TEST(test_temp_low_and_humidity_bands);
    RUN_TEST(test_sensor_fault_after_three_invalid_reads_and_no_stale_ok);
    RUN_TEST(test_obstruction_needs_persistence_then_clears_with_hysteresis);
    RUN_TEST(test_brief_obstruction_is_ignored);
    RUN_TEST(test_tilt_alert);
    RUN_TEST(test_alarm_ack_silences_and_new_episode_can_ring);
    RUN_TEST(test_alarm_cooldown_prevents_repeat_ringing);
    RUN_TEST(test_mute_blocks_then_expires);
    RUN_TEST(test_mute_stops_current_ringing);
    RUN_TEST(test_cry_auto_silences_after_max_ring);
    RUN_TEST(test_higher_priority_source_preempts_lower);
    RUN_TEST(test_names_and_severity);
    return UNITY_END();
}
