/*
 * event_task.c - EventMgrTask (prio PRIO_EVENT): the single owner of alert state.
 *   in : MSG_SAMPLE (SensorTask, 1 Hz), MSG_CRY / MSG_REMOTE_ACK (backend via NetTask cmd callback),
 *        MSG_KEY (UiTask)
 *   out: condition events + ack/mute/self-test/boot events -> RAM ring buffer (EVQ_LEN, FW-9) -> MQTT
 *        when online (QoS 1); telemetry every TELEMETRY_PERIOD_MS; local alarm state for UiTask.
 * Thresholds/hysteresis live in app_config.h + lib/event_logic (unit-tested).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "app.h"
#include "watchdog.h"
#include "app_config.h"
#include "log.h"
#include "net.h"
#include "task.h"

extern const char *g_reset_cause;

static el_state_t s_el;
static el_alarm_t s_al;

/* ------------------------------------------------------------ formatting (newlib-nano: no %f / %llu) */
static const char *fx(char *b, size_t n, float v, int dec)
{
    const int32_t sc = dec == 1 ? 10 : dec == 2 ? 100 : 1000;
    int32_t iv = (int32_t)lrintf(v * (float)sc);
    const char *sg = iv < 0 ? "-" : "";
    iv = abs(iv);
    char tmp[24];
    snprintf(tmp, sizeof tmp, "%s%ld.%0*ld", sg, (long)(iv / sc), dec, (long)(iv % sc));
    strncpy(b, tmp, n - 1);
    b[n - 1] = 0;
    return b;
}

static const char *u64s(char *b, uint64_t v)
{
    char t[21];
    int i = 0;
    do { t[i++] = (char)('0' + (int)(v % 10U)); v /= 10U; } while (v && i < 20);
    for (int k = 0; k < i; k++) b[k] = t[i - 1 - k];
    b[i] = 0;
    return b;
}

static uint32_t now_ms(void) { return (uint32_t)xTaskGetTickCount() * portTICK_PERIOD_MS; }

/* ------------------------------------------------------------ offline event ring buffer (FW-9) */
typedef struct { uint16_t len; char js[EV_JSON_MAX]; } ev_t;
static ev_t s_evq[EVQ_LEN];
static uint16_t s_head, s_count;
static uint32_t s_seq, s_sent, s_dropped, s_queued;

static void emit(const char *type, const char *sev, const char *detail, const char *extra)
{
    char ts[21];
    ev_t *e;
    if (s_count == EVQ_LEN) {                     /* full: overwrite oldest, count it */
        s_head = (uint16_t)((s_head + 1) % EVQ_LEN);
        s_count--;
        s_dropped++;
    }
    e = &s_evq[(s_head + s_count) % EVQ_LEN];
    int n = snprintf(e->js, sizeof e->js,
                     "{\"ts\":%s,\"up_ms\":%lu,\"seq\":%lu,\"type\":\"%s\",\"severity\":\"%s\",\"detail\":\"%s\"%s%s}",
                     u64s(ts, net_time_ms()), (unsigned long)now_ms(), (unsigned long)++s_seq, type, sev, detail,
                     extra ? "," : "", extra ? extra : "");
    if (n < 0 || n >= (int)sizeof e->js) n = (int)sizeof e->js - 1;
    e->len = (uint16_t)n;
    s_count++;
    s_queued++;
    LOGI("event", "#%lu %s [%s] %s (queued %u)", (unsigned long)s_seq, type, sev, detail, s_count);
}

static void flush(void)
{
    while (s_count && net_get_status()->state == NET_ST_ONLINE) {
        ev_t *e = &s_evq[s_head];
        if (!net_publish("event", e->js, e->len, 1, false)) break;   /* publish pool full: retry later */
        s_head = (uint16_t)((s_head + 1) % EVQ_LEN);
        s_count--;
        s_sent++;
    }
}

/* ------------------------------------------------------------ backend commands (NetTask context) */
static bool js_num(const char *js, const char *key, float *out)
{
    char pat[24];
    snprintf(pat, sizeof pat, "\"%s\":", key);
    const char *p = strstr(js, pat);
    if (!p) return false;
    *out = strtof(p + strlen(pat), NULL);
    return true;
}

static void on_cmd(const char *payload, uint16_t len)
{
    char js[256];
    float v = 0;
    if (len >= sizeof js) len = sizeof js - 1;
    memcpy(js, payload, len);
    js[len] = 0;
    app_msg_t m = {0};
    if (strstr(js, "\"type\":\"cry\"")) {
        m.type = MSG_CRY;
        m.u.cry.state = (uint8_t)(js_num(js, "state", &v) ? (int)v : 1);
        m.u.cry.prob = js_num(js, "prob", &v) ? v : 0.0f;
        m.u.cry.event_id = js_num(js, "event_id", &v) ? (uint32_t)v : 0;
        app_post(&m);
    } else if (strstr(js, "\"type\":\"wd_test\"")) {     /* test hook: prove the watchdog (FW-12) */
        m.type = MSG_WD_TEST;
        app_post(&m);
    } else if (strstr(js, "\"type\":\"ack\"")) {
        m.type = MSG_REMOTE_ACK;
        m.u.ack.event_id = js_num(js, "event_id", &v) ? (uint32_t)v : 0;
        app_post(&m);
    }
}

/* ------------------------------------------------------------ handlers */
static void cond_event(const el_change_t *c, const sensor_data_t *s)
{
    char name[24], detail[96], a[12], extra[48];
    const char *n = el_cond_name(c->cond);
    size_t i = 0;
    for (; i < sizeof name - 1 && n[i]; i++) name[i] = (char)((n[i] >= 'a' && n[i] <= 'z') ? n[i] - 32 : n[i]);
    name[i] = 0;
    const el_thresholds_t *t = &s_el.th;
    switch (c->cond) {
    case EL_TEMP_HIGH: snprintf(detail, sizeof detail, "Room temperature %s C (limit %d C)", fx(a, sizeof a, s->t_c, 1), (int)t->temp_high_c); break;
    case EL_TEMP_LOW:  snprintf(detail, sizeof detail, "Room temperature %s C (limit %d C)", fx(a, sizeof a, s->t_c, 1), (int)t->temp_low_c); break;
    case EL_RH_HIGH:   snprintf(detail, sizeof detail, "Humidity %s %% (limit %d %%)", fx(a, sizeof a, s->rh, 1), (int)t->rh_high); break;
    case EL_RH_LOW:    snprintf(detail, sizeof detail, "Humidity %s %% (limit %d %%)", fx(a, sizeof a, s->rh, 1), (int)t->rh_low); break;
    case EL_TILTED:    snprintf(detail, sizeof detail, "Monitor tilted %s deg (limit %d)", fx(a, sizeof a, s->tilt_deg, 1), (int)t->tilt_deg); break;
    case EL_OBSTRUCTED: snprintf(detail, sizeof detail, "Sensor covered/obstructed (prox %u)", s->prox); break;
    default:           snprintf(detail, sizeof detail, "%s sensor read failures", n); break;
    }
    if (!c->active) {
        char d2[110];
        snprintf(d2, sizeof d2, "cleared: %s", detail);
        snprintf(extra, sizeof extra, "\"cond\":\"%s\",\"active\":0", n);
        emit(name, "info", d2, extra);
        return;
    }
    const int sev = el_cond_severity(c->cond);
    snprintf(extra, sizeof extra, "\"cond\":\"%s\",\"active\":1", n);
    emit(name, sev == 1 ? "warning" : "alert", detail, extra);
    al_trigger(&s_al, al_source_for_cond(c->cond), now_ms());
}

static void handle(const app_msg_t *m, app_state_t *st)
{
    char extra[64];
    switch (m->type) {
    case MSG_SAMPLE: {
        el_sample_t in = { .t_c = m->u.s.t_c, .rh = m->u.s.rh, .tilt_deg = m->u.s.tilt_deg, .prox = m->u.s.prox,
                           .valid = m->u.s.valid, .now_ms = now_ms() };
        el_change_t ch[EL_COUNT];
        const int n = el_update(&s_el, &in, ch, EL_COUNT);
        for (int i = 0; i < n; i++) cond_event(&ch[i], &m->u.s);
        app_lock();
        st = app_state_unsafe();
        st->s = m->u.s;
        st->have_sample = true;
        st->sample_tick = xTaskGetTickCount();
        st->active_mask = el_active_mask(&s_el);
        app_unlock();
        break;
    }
    case MSG_CRY:
        if (m->u.cry.state) {
            char p[12];
            LOGI("event", "backend: CRY event_id=%lu p=%s", (unsigned long)m->u.cry.event_id, fx(p, sizeof p, m->u.cry.prob, 2));
            al_trigger(&s_al, AL_SRC_CRY, now_ms());
        }
        app_lock();
        st = app_state_unsafe();
        st->cry_state = m->u.cry.state ? 1 : 0;
        st->cry_prob = m->u.cry.prob;
        st->cry_event_id = m->u.cry.event_id;
        st->cry_tick = xTaskGetTickCount();
        app_unlock();
        break;
    case MSG_REMOTE_ACK:
        LOGI("event", "backend: ACK event_id=%lu (acknowledged in app)", (unsigned long)m->u.ack.event_id);
        al_ack(&s_al);
        app_lock();
        st = app_state_unsafe();
        if (st->cry_state == 1) st->cry_state = 2;
        app_unlock();
        break;
    case MSG_LOUD: {
        char d[80];
        snprintf(d, sizeof d, "Loud sound (unclassified, server offline), %d dBFS", (int)m->u.loud.dbfs);
        LOGI("event", "%s", d);
        emit("LOUD_SOUND", "warning", d, NULL);         /* queued in the offline ring, delivered later */
        app_lock();
        st = app_state_unsafe();
        st->loud_tick = xTaskGetTickCount();
        if (st->loud_tick == 0) st->loud_tick = 1;
        st->loud_dbfs = m->u.loud.dbfs;
        app_unlock();
        break;
    }
    case MSG_WD_TEST:
        LOGI("wdog", "wd_test: EventMgr stops checking in on purpose; expect an IWDG reset within ~10 s");
        for (;;) vTaskDelay(pdMS_TO_TICKS(1000));
    case MSG_KEY:
        if (m->u.key == KEY_ACK) {
            uint32_t id;
            app_lock();
            st = app_state_unsafe();
            id = st->cry_event_id;
            if (st->cry_state == 1) st->cry_state = 2;
            app_unlock();
            al_ack(&s_al);
            if (s_el.active[EL_TILTED]) sensor_request_rezero();       /* parent re-positioned the monitor */
            snprintf(extra, sizeof extra, "\"event_id\":%lu", (unsigned long)id);
            emit("ack", "info", "Alarm acknowledged on device", id ? extra : NULL);
        } else if (m->u.key == KEY_MUTE) {
            al_mute(&s_al, now_ms());
            emit("mute", "info", "Local buzzer muted for 5 min", NULL);
        } else if (m->u.key == KEY_TEST) {
            app_lock();
            app_state_unsafe()->self_test = 1;
            app_unlock();
            emit("self_test", "info", "Self-test: LEDs, buzzer, LCD", NULL);
        }
        break;
    default:
        break;
    }
}

static void telemetry(const app_state_t *st)
{
    char js[720], ts[21], b[10][12];
    const net_status_t *ns = net_get_status();
    const sensor_data_t *s = &st->s;
    const bool aht = s->valid & EL_VALID_AHT, als = s->valid & EL_VALID_ALS, imu = s->valid & EL_VALID_IMU;
    const int n = snprintf(js, sizeof js,
        "{\"ts\":%s,\"rules\":1,\"t_c\":%s,\"rh\":%s,\"lux\":%s,\"prox\":%s,\"ax\":%s,\"ay\":%s,\"az\":%s,"
        "\"tilt_deg\":%s,\"moved\":%u,\"gyro_max\":%s,\"valid\":%u,\"active\":%lu,\"cry\":%u,\"ringing\":%u,"
        "\"muted\":%u,\"rssi\":%ld,\"heap_free\":%u,\"heap_min\":%u,\"uptime_s\":%lu,\"jit_us\":%lu,"
        "\"ev_pending\":%u,\"ev_dropped\":%lu,\"q_drops\":%lu,\"sens_err\":%lu,"
        "\"snd_dbfs\":%ld,\"aud_sent\":%lu,\"aud_drop\":%lu,\"aud_lat_us\":%lu,\"aud_fault\":%u}",
        u64s(ts, net_time_ms()),
        aht ? fx(b[0], 12, s->t_c, 2) : "null", aht ? fx(b[1], 12, s->rh, 1) : "null",
        als ? fx(b[2], 12, s->lux, 1) : "null", als ? (snprintf(b[3], 12, "%u", s->prox), b[3]) : "null",
        imu ? fx(b[4], 12, s->ax, 3) : "null", imu ? fx(b[5], 12, s->ay, 3) : "null", imu ? fx(b[6], 12, s->az, 3) : "null",
        imu ? fx(b[7], 12, s->tilt_deg, 1) : "null", s->moved, fx(b[8], 12, s->gyro_max_dps, 1),
        s->valid, (unsigned long)st->active_mask, st->cry_state, st->ringing, st->muted, (long)ns->rssi,
        (unsigned)xPortGetFreeHeapSize(), (unsigned)xPortGetMinimumEverFreeHeapSize(),
        (unsigned long)(now_ms() / 1000U), (unsigned long)st->sensor_jitter_us_max,
        s_count, (unsigned long)s_dropped, (unsigned long)st->q_drops, (unsigned long)st->sensor_err,
        (long)g_audio.level_dbfs, (unsigned long)g_audio.windows_sent, (unsigned long)g_audio.windows_dropped,
        (unsigned long)g_audio.isr_latency_us_max, g_audio.fault);
    if (n > 0 && n < (int)sizeof js) net_publish("telemetry", js, (uint16_t)n, 0, false);
}

static void EventTask(void *arg)
{
    (void)arg;
    el_thresholds_t th;
    el_default_thresholds(&th);
    th.temp_low_c = TEMP_LOW_C;  th.temp_high_c = TEMP_HIGH_C; th.temp_hyst_c = TEMP_HYST_C;
    th.rh_low = RH_LOW;          th.rh_high = RH_HIGH;         th.rh_hyst = RH_HYST;
    th.tilt_deg = TILT_LIMIT_DEG; th.prox_obstruct = PROX_OBSTRUCT; th.obstruct_ms = OBSTRUCT_MS;
    th.fault_after = SENSOR_FAULT_AFTER;
    el_init(&s_el, &th);
    al_init(&s_al, ALARM_COOLDOWN_MS, MUTE_MS);
    net_set_cmd_callback(on_cmd);
    {
        char d[64];
        snprintf(d, sizeof d, "Device boot %s, reset cause: %s", FW_VERSION, g_reset_cause);
        emit("boot", "info", d, NULL);
    }
    uint32_t last_tel = 0;
    app_state_t snap;
    for (;;) {
        app_msg_t m;
        if (xQueueReceive(g_app_q, &m, pdMS_TO_TICKS(100)) == pdPASS) handle(&m, NULL);
        wd_checkin(WD_EVENT);
        const uint32_t now = now_ms();
        al_tick(&s_al, now);
        app_lock();
        app_state_t *st = app_state_unsafe();
        if (st->cry_state && now - st->cry_tick * portTICK_PERIOD_MS > CRY_DISPLAY_HOLD_MS) st->cry_state = 0;
        st->ringing = s_al.ringing;
        st->alarm_src = s_al.source;
        st->muted = al_is_muted(&s_al, now);
        st->mute_left_ms = al_mute_left_ms(&s_al, now);
        st->ev_queued = s_queued; st->ev_sent = s_sent; st->ev_dropped = s_dropped; st->ev_pending = s_count;
        app_unlock();
        if (now - last_tel >= TELEMETRY_PERIOD_MS) {
            last_tel = now;
            app_get(&snap);
            if (snap.have_sample && net_get_status()->state == NET_ST_ONLINE) telemetry(&snap);
        }
        flush();
    }
}

void event_task_start(void)
{
    if (xTaskCreate(EventTask, "eventmgr", STACK_EVENT, NULL, PRIO_EVENT, NULL) != pdPASS) configASSERT(0);
}
