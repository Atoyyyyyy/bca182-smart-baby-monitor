/*
 * ui_task.c - UiTask (prio PRIO_UI, period UI_PERIOD_MS = 50 ms): keys, status LED, buzzer, LCD.
 *
 * Keys (idle level sampled at boot, 2-sample = 100 ms debounce, one event per press):
 *   KEY_LEFT (PC0) / KEY_UP (PC5) = ACK,  KEY_RIGHT (PC4) = MUTE 5 min,  KEY_DOWN (PC1) = TEST
 * LED (bi-colour R/G):  alert ringing -> red 4 Hz | sensor fault -> red 1 Hz | env warning -> yellow
 *                       not connected -> yellow 1 Hz | normal -> green blip every 2 s
 * Buzzer (BUZZER pin, TIM3_CH3 PWM): cry -> 3 beeps / 2 s, safety -> fast beeps, env -> short beeps,
 *                                     fault -> one long beep; ACK/MUTE/auto-timeout stop it (event_logic).
 * LCD: line-cached redraw every 500 ms.
 */
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "app.h"
#include "watchdog.h"
#include "app_config.h"
#include "board_pins.h"
#include "lcd.h"
#include "log.h"
#include "net.h"
#include "task.h"

/* ------------------------------------------------------------ keys */
typedef struct {
    GPIO_TypeDef *port;
    uint16_t pin;
    uint32_t pull;
    uint8_t key;
    GPIO_PinState idle;
    uint8_t cnt;
    uint8_t latched;
} ui_key_t;

static ui_key_t s_keys[] = {
    { KEY_LEFT_PORT,  KEY_LEFT_PIN,  GPIO_PULLUP, KEY_ACK,  GPIO_PIN_SET, 0, 0 },
    { KEY_UP_PORT,    KEY_UP_PIN,    GPIO_PULLUP, KEY_ACK,  GPIO_PIN_SET, 0, 0 },
    { KEY_RIGHT_PORT, KEY_RIGHT_PIN, GPIO_PULLUP, KEY_MUTE, GPIO_PIN_SET, 0, 0 },
    { KEY_DOWN_PORT,  KEY_DOWN_PIN,  GPIO_PULLUP, KEY_TEST, GPIO_PIN_SET, 0, 0 },
};
#define NKEYS (sizeof s_keys / sizeof s_keys[0])

static void keys_init(void)
{
    GPIO_InitTypeDef g = {0};
    g.Mode = GPIO_MODE_INPUT;
    for (size_t i = 0; i < NKEYS; i++) {
        g.Pin = s_keys[i].pin;
        g.Pull = s_keys[i].pull;
        HAL_GPIO_Init(s_keys[i].port, &g);
    }
    vTaskDelay(pdMS_TO_TICKS(5));
    for (size_t i = 0; i < NKEYS; i++) s_keys[i].idle = HAL_GPIO_ReadPin(s_keys[i].port, s_keys[i].pin);
    LOGI("ui", "key idle levels L=%d U=%d R=%d D=%d", s_keys[0].idle, s_keys[1].idle, s_keys[2].idle, s_keys[3].idle);
}

static void keys_poll(void)
{
    static const char *const kn[] = { "", "ACK", "MUTE", "TEST" };
    for (size_t i = 0; i < NKEYS; i++) {
        ui_key_t *k = &s_keys[i];
        if (HAL_GPIO_ReadPin(k->port, k->pin) != k->idle) {
            if (k->cnt < 255) k->cnt++;
            if (k->cnt == 2 && !k->latched) {
                k->latched = 1;
                app_msg_t m = { .type = MSG_KEY };
                m.u.key = k->key;
                app_post(&m);
                LOGI("ui", "key %u pressed -> %s", (unsigned)i, kn[k->key]);
            }
        } else {
            k->cnt = 0;
            k->latched = 0;
        }
    }
}

/* ------------------------------------------------------------ buzzer (TIM3_CH3 PWM on PB0) */
static bool s_buzz;

static void buzzer_pin(bool pwm)
{
    GPIO_InitTypeDef g = {0};
    g.Pin = BUZZER_PIN;
    g.Speed = GPIO_SPEED_FREQ_LOW;
    if (pwm) {
        g.Mode = GPIO_MODE_AF_PP;
        g.Alternate = BUZZER_AF;
    } else {
        g.Mode = GPIO_MODE_OUTPUT_PP;
        HAL_GPIO_WritePin(BUZZER_PORT, BUZZER_PIN, BUZZER_IDLE);
    }
    HAL_GPIO_Init(BUZZER_PORT, &g);
}

static void buzzer_init(void)
{
    __HAL_RCC_TIM3_CLK_ENABLE();
    BUZZER_TIM->PSC = (uint16_t)(2U * HAL_RCC_GetPCLK1Freq() / 1000000U - 1U);   /* 1 MHz tick */
    BUZZER_TIM->ARR = 1000000U / BUZZER_HZ - 1U;
    BUZZER_TIM->CCR3 = (BUZZER_TIM->ARR + 1U) / 2U;
    BUZZER_TIM->CCMR2 = (6U << TIM_CCMR2_OC3M_Pos) | TIM_CCMR2_OC3PE;
    BUZZER_TIM->CCER |= TIM_CCER_CC3E;
    BUZZER_TIM->EGR = TIM_EGR_UG;
    BUZZER_TIM->CR1 = TIM_CR1_ARPE | TIM_CR1_CEN;
    buzzer_pin(false);
}

static void buzzer(bool on)
{
    if (on == s_buzz) return;
    s_buzz = on;
    buzzer_pin(on);
}

static void led(bool r, bool g)
{
    HAL_GPIO_WritePin(LED_R_PORT, LED_R_PIN, r ? LED_ON : LED_OFF);
    HAL_GPIO_WritePin(LED_G_PORT, LED_G_PIN, g ? LED_ON : LED_OFF);
}

#define ENV_MASK   ((1u << EL_TEMP_HIGH) | (1u << EL_TEMP_LOW) | (1u << EL_RH_HIGH) | (1u << EL_RH_LOW))
#define SAFE_MASK  ((1u << EL_TILTED) | (1u << EL_OBSTRUCTED))
#define FAULT_MASK ((1u << EL_FAULT_AHT) | (1u << EL_FAULT_ALS) | (1u << EL_FAULT_IMU))

static void patterns(const app_state_t *st, uint32_t t, uint32_t self_t)
{
    const bool online = net_get_status()->state == NET_ST_ONLINE;
    if (st->self_test) {                                     /* R, G, Y sweep + 3 beeps */
        const uint32_t ph = (self_t / 300U) % 3U;
        led(ph != 1, ph != 0);
        buzzer(self_t < 600 && (self_t % 200U) < 100U);
        return;
    }
    if (st->ringing) {
        led((t % 250U) < 125U, false);
        switch (st->alarm_src) {
        case AL_SRC_CRY:    buzzer((t % 2000U) < 1000U && (t % 400U) < 200U); break;
        case AL_SRC_SAFETY: buzzer((t % 200U) < 100U); break;
        case AL_SRC_FAULT:  buzzer(true); break;
        default:            buzzer((t % 300U) < 150U); break;
        }
        return;
    }
    buzzer(false);
    if (st->active_mask & (SAFE_MASK | FAULT_MASK)) led((t % 1000U) < 500U, false);
    else if (st->active_mask & ENV_MASK)            led(true, true);
    else if (!online)                               led((t % 1000U) < 500U, (t % 1000U) < 500U);
    else                                            led(false, (t % 2000U) < 100U);
}

/* ------------------------------------------------------------ LCD */
#define NLINES 10
typedef struct { char txt[24]; uint16_t fg, bg; } line_t;
static line_t s_lines[NLINES];

static void line(int i, uint16_t y, uint8_t scale, uint16_t fg, uint16_t bg, const char *fmt, ...)
{
    char buf[24];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    const size_t width = (size_t)(LCD_W / (6 * scale));
    size_t n = strlen(buf);
    while (n < width && n < sizeof buf - 1) buf[n++] = ' ';
    buf[n < width ? n : width] = 0;
    line_t *l = &s_lines[i];
    if (l->fg == fg && l->bg == bg && strcmp(l->txt, buf) == 0) return;
    strcpy(l->txt, buf);
    l->fg = fg;
    l->bg = bg;
    lcd_text(0, y, buf, scale, fg, bg);
}

static void hms(char *b, size_t n, uint64_t epoch_ms)
{
    if (!epoch_ms) { snprintf(b, n, "--:--:--"); return; }
    const uint32_t s = (uint32_t)((epoch_ms / 1000ULL + TZ_OFFSET_S) % 86400ULL);
    snprintf(b, n, "%02lu:%02lu:%02lu", (unsigned long)(s / 3600U), (unsigned long)(s / 60U % 60U), (unsigned long)(s % 60U));
}

static const char *cond_label(uint32_t mask)
{
    static const char *const lab[EL_COUNT] = { "TEMP HIGH", "TEMP LOW", "HUMID HIGH", "HUMID LOW", "MONITOR TILTED",
                                               "SENSOR COVERED", "TEMP SENSOR FAULT", "LIGHT SENSOR FAULT", "IMU FAULT" };
    static const int order[EL_COUNT] = { EL_TILTED, EL_OBSTRUCTED, EL_FAULT_AHT, EL_FAULT_ALS, EL_FAULT_IMU,
                                         EL_TEMP_HIGH, EL_TEMP_LOW, EL_RH_HIGH, EL_RH_LOW };
    for (int i = 0; i < EL_COUNT; i++) if (mask & (1u << order[i])) return lab[order[i]];
    return NULL;
}

static void draw(const app_state_t *st)
{
    const net_status_t *ns = net_get_status();
    const uint64_t now = net_time_ms();
    const bool online = ns->state == NET_ST_ONLINE;
    const sensor_data_t *s = &st->s;
    const bool aht = st->have_sample && (s->valid & EL_VALID_AHT);
    const bool als = st->have_sample && (s->valid & EL_VALID_ALS);
    const bool imu = st->have_sample && (s->valid & EL_VALID_IMU);
    char t[12];
    const char *lab = cond_label(st->active_mask);

    uint16_t hdr = C_DKGREEN;
    if (st->cry_state == 1 || st->ringing || (st->active_mask & (SAFE_MASK | FAULT_MASK))) hdr = C_RED;
    else if (lab || !online) hdr = C_AMBER;
    hms(t, sizeof t, now);
    line(0, 4, 2, C_WHITE, hdr, "BABY MONITOR%8s", t);

    if (aht) {
        const int tt = (int)(s->t_c * 10.0f + (s->t_c >= 0 ? 0.5f : -0.5f));
        line(1, 32, 3, C_WHITE, C_BLACK, "%d.%d\x7f" "C  %d%%", tt / 10, (tt < 0 ? -tt : tt) % 10, (int)(s->rh + 0.5f));
    } else {
        line(1, 32, 3, C_AMBER, C_BLACK, "--.-\x7f" "C  --%%");
    }
    if (als) line(2, 62, 2, C_CYAN, C_BLACK, "Light %5d lx", (int)(s->lux + 0.5f));
    else     line(2, 62, 2, C_AMBER, C_BLACK, "Light   -- (fault)");
    line(3, 82, 2, C_CYAN, C_BLACK, "Prox %4s Tilt %s", als ? (snprintf(t, sizeof t, "%u", s->prox), t) : "--",
         imu ? (snprintf(t + 6, 6, "%d\x7f", (int)(s->tilt_deg + 0.5f)), t + 6) : "--");

    if (st->cry_state == 1)      line(4, 106, 2, C_WHITE, C_RED, "CRYING!  p=%d.%02d", (int)st->cry_prob, (int)(st->cry_prob * 100) % 100);
    else if (st->cry_state == 2) line(4, 106, 2, C_BLACK, C_AMBER, "Cry acknowledged");
    else if (st->loud_tick && (xTaskGetTickCount() - st->loud_tick) < pdMS_TO_TICKS(LOUD_DISPLAY_MS))
                                 line(4, 106, 2, C_BLACK, C_AMBER, "LOUD SOUND (offline)");
    else                         line(4, 106, 2, C_GREEN, C_BLACK, online ? "Cry: quiet" : "Cry: unknown (offline)");

    if (online) line(5, 130, 2, C_GREEN, C_BLACK, "WiFi+MQTT OK %lddBm", (long)ns->rssi);
    else        line(5, 130, 2, C_AMBER, C_BLACK, "Net: %s", net_state_name(ns->state));
    line(6, 150, 2, C_GREY, C_BLACK, "IP %lu.%lu.%lu.%lu", (unsigned long)(ns->ip & 0xFF), (unsigned long)((ns->ip >> 8) & 0xFF),
         (unsigned long)((ns->ip >> 16) & 0xFF), (unsigned long)(ns->ip >> 24));
    if (ns->last_ok_ms && now) {
        const uint32_t ago = (xTaskGetTickCount() * portTICK_PERIOD_MS - ns->last_ok_ms) / 1000U;
        hms(t, sizeof t, now - (uint64_t)ago * 1000ULL);
        line(7, 170, 2, ago > 30 ? C_AMBER : C_GREY, C_BLACK, "Sync %s %lus", t, (unsigned long)ago);
    } else {
        line(7, 170, 2, C_AMBER, C_BLACK, "Sync: never%s", st->ev_pending ? " (queued)" : "");
    }

    if (st->self_test)        line(8, 196, 2, C_BLACK, C_CYAN, "SELF TEST");
    else if (st->muted)       line(8, 196, 2, C_BLACK, C_AMBER, "MUTED %lu:%02lu %s", (unsigned long)(st->mute_left_ms / 60000U),
                                   (unsigned long)(st->mute_left_ms / 1000U % 60U), lab ? lab : "");
    else if (lab)             line(8, 196, 2, C_WHITE, (st->active_mask & ENV_MASK) && !(st->active_mask & (SAFE_MASK | FAULT_MASK)) ? C_AMBER : C_RED, "! %s", lab);
    else if (st->cry_state == 1) line(8, 196, 2, C_WHITE, C_RED, "! CHECK BABY");
    else                      line(8, 196, 2, C_GREEN, C_BLACK, "All normal");
    line(9, 220, 2, C_DKGREY | C_GREY, C_BLACK, "L:ACK R:MUTE D:TEST");
}

static void UiTask(void *arg)
{
    (void)arg;
    keys_init();
    buzzer_init();
    buzzer(true);                                   /* boot chirp: also verifies the buzzer pin */
    vTaskDelay(pdMS_TO_TICKS(120));
    buzzer(false);
    const int id = lcd_init();
    LOGI("ui", "LCD id=0x%04x (ST7789V3 = 0x81b3)", (unsigned)id & 0xFFFFU);
    app_lock();
    app_state_unsafe()->lcd_id = id;
    app_unlock();
    lcd_text(12, 100, "Smart Baby Monitor", 2, C_WHITE, C_BLACK);
    lcd_text(48, 124, "BCA182  " FW_VERSION, 1, C_GREY, C_BLACK);
    vTaskDelay(pdMS_TO_TICKS(800));
    lcd_fill(0, 0, LCD_W, LCD_H, C_BLACK);

    app_state_t st;
    uint32_t n = 0, self_start = 0;
    TickType_t wake = xTaskGetTickCount();
    for (;;) {
        vTaskDelayUntil(&wake, pdMS_TO_TICKS(UI_PERIOD_MS));
        wd_checkin(WD_UI);
        const uint32_t t = (uint32_t)xTaskGetTickCount() * portTICK_PERIOD_MS;
        keys_poll();
        app_get(&st);
        if (st.self_test == 1) {                       /* start of a self-test */
            self_start = t;
            app_lock();
            app_state_unsafe()->self_test = 2;
            app_unlock();
        } else if (st.self_test == 2 && t - self_start > 1800U) {
            app_lock();
            app_state_unsafe()->self_test = 0;
            app_unlock();
        }
        patterns(&st, t, t - self_start);
        if (++n % (500U / UI_PERIOD_MS) == 0U) draw(&st);
    }
}

void ui_task_start(void)
{
    if (xTaskCreate(UiTask, "ui", STACK_UI, NULL, PRIO_UI, NULL) != pdPASS) configASSERT(0);
}
