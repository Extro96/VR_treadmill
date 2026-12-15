/**
 * \file            hub_app.c
 * \brief           Configuration hub glue for the CONFIG_BENCH_HUB profile.
 */
#include "hub_app.h"

#include <inttypes.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include "config_tcp.h"
#include "config_tcp_server.h"
#include "esp_event.h"
#include "esp_random.h"
#include "esp_netif.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "hub_calib.h"
#include "hub_event.h"
#include "hub_http.h"
#include "hub_profile.h"
#include "hub_state.h"
#include "magnet_test.h"
#include "status_indicator.h"
#include "status_indicator_hub.h"
#include "status_indicator_hw.h"
#include "ud01.h"
#include "wifi_ap_portal.h"
#include "wifi_prov.h"

#define HUB_APP_LED_PERIOD_US    UINT64_C(20000) /* 50 Hz LED refresh (section 8). */
#define HUB_APP_BUTTON_PERIOD_US UINT64_C(10000) /* 10 ms button sampling (section 8). */
#define HUB_APP_UDP_CORE         0   /* Network work stays off the I2C core. */
#define HUB_APP_UDP_PRIORITY     6   /* Above service/console (5), below lwIP and Wi-Fi. */
#define HUB_APP_UDP_STACK        3072
#define HUB_APP_UDP_IDLE_TICKS   pdMS_TO_TICKS(100) /* Still reads US01 when no row arrives. */
#define HUB_APP_LIVE_PERIOD_US   UINT64_C(100000) /* /api/live refresh, 10 Hz. */
#define HUB_APP_ERASE_SHOW_US    UINT64_C(1000000) /* Violet solid 1 s, then restart. */

static hub_settings_t settings;
static si_led_t led;
static si_button_t button;
static uint64_t next_led_us;
static uint64_t next_button_us;
static uint64_t restart_at_us;
static bool started;
static uint64_t session;      /* UD01 session, new at each boot. */
static uint32_t ud01_sequence; /* Acquisition task only. */
static ud01_ring_t ud01_ring;  /* Acquisition -> UDP task, lock-free. */
static TaskHandle_t udp_task;  /* Woken by each published row. */
static uint32_t pushed_revision; /* Hub profile revision handed to TC01 (0 = none yet). */

/* Walking speed calibration (SWR058): fed by the service task at the live cadence,
 * started, cancelled and read by httpd. A short spinlock guards the context. */
static portMUX_TYPE calib_lock = portMUX_INITIALIZER_UNLOCKED;
static hub_calib_t calib;
static uint64_t calib_fed_us; /* published_us of the last fed snapshot */

static int prv_calib_start(void)
{
    uint64_t now_us = (uint64_t)esp_timer_get_time();
    taskENTER_CRITICAL(&calib_lock);
    hub_calib_start(&calib, NULL, now_us);
    taskEXIT_CRITICAL(&calib_lock);
    return 0;
}

static int prv_calib_cancel(void)
{
    taskENTER_CRITICAL(&calib_lock);
    hub_calib_cancel(&calib);
    taskEXIT_CRITICAL(&calib_lock);
    return 0;
}

static int prv_calib_json(char* buf, unsigned len)
{
    hub_calib_status_t st;
    taskENTER_CRITICAL(&calib_lock);
    hub_calib_status(&calib, &st);
    taskEXIT_CRITICAL(&calib_lock);
    return hub_calib_to_json(&st, buf, len);
}

static void prv_driver_info(hub_http_driver_info_t* out)
{
    out->generation = config_tcp_generation();
    out->ack_generation = config_tcp_last_ack_generation();
    out->ack_verdict = config_tcp_last_ack_verdict();
}

/* A new profile revision saved by the hub becomes the next TC01 generation (SWR049). */
static void prv_push_profile(void)
{
    hub_treadmill_profile_t profile;
    uint32_t revision = 0U;
    if (hub_http_profile_snapshot(&profile, &revision) && (revision != pushed_revision))
    {
        config_tcp_profile_changed(&profile);
        pushed_revision = revision;
    }
}

/* UD01 sender: one datagram per produced row, at its slot, newest only. */
static void prv_udp_task(void* arg)
{
    (void)arg;
    for (;;)
    {
        (void)ulTaskNotifyTake(pdTRUE, HUB_APP_UDP_IDLE_TICKS);
        udp_stream_poll((uint64_t)esp_timer_get_time(), &ud01_ring);
    }
}

/* Live rotation for /api/live: written by the service task, read by httpd. */
typedef struct
{
    uint64_t published_us;
    int64_t turns_milli; /* Turns since boot, integrated from the speed. */
    uint32_t sequence;
    uint32_t sample_age_us;
    uint32_t angle_mdeg;
    int32_t speed_mdeg_per_second;
    uint32_t bus_error;
    uint32_t missed_deadline;
    uint32_t publish_drop;
    uint16_t raw_angle;
    uint16_t magnitude;
    uint8_t status;
    uint8_t agc;
    bool present;
    bool angle_valid;
    bool speed_valid;
    bool sample_age_present;
} hub_live_t;

static portMUX_TYPE live_lock = portMUX_INITIALIZER_UNLOCKED;
static hub_live_t live;
static bench_snapshot_t live_copy; /* Service task scratch, too large for its stack. */
static uint64_t next_live_us;
static int64_t turns_micro;

static void prv_update_live(bench_app_t* app)
{
    hub_live_t next;
    uint64_t dt_us;

    if ((app == NULL) || (bench_snapshot_copy(app, &live_copy) != 0))
    {
        return; /* Busy or stopped: keep the previous view, its age tells the page. */
    }
    taskENTER_CRITICAL(&live_lock);
    next = live;
    taskEXIT_CRITICAL(&live_lock);

    /* Integrate the speed between publications: robust to fast rollers, unlike angle deltas at 10 Hz. */
    if (next.present && live_copy.rotation.speed_valid && (live_copy.published_us > next.published_us))
    {
        dt_us = live_copy.published_us - next.published_us;
        turns_micro += ((int64_t)live_copy.rotation.speed_mdeg_per_second * (int64_t)dt_us) / INT64_C(360000);
    }
    next.present = true;
    next.published_us = live_copy.published_us;
    next.turns_milli = turns_micro / 1000;
    next.sequence = live_copy.sequence;
    next.sample_age_present = live_copy.sample_age_present;
    next.sample_age_us = live_copy.sample_age_us;
    next.angle_valid = live_copy.rotation.angle_valid;
    next.angle_mdeg = live_copy.rotation.angle_mdeg;
    next.speed_valid = live_copy.rotation.speed_valid;
    next.speed_mdeg_per_second = live_copy.rotation.speed_mdeg_per_second;
    next.raw_angle = live_copy.sample.raw_angle;
    /* STATUS, AGC and MAGNITUDE are not read in every cycle: keep the last valid values. */
    if (live_copy.diagnostic.status_present)
    {
        next.status = live_copy.diagnostic.status;
    }
    if (live_copy.diagnostic.quality_present)
    {
        next.agc = live_copy.diagnostic.automatic_gain;
        next.magnitude = live_copy.diagnostic.magnitude;
    }
    next.bus_error = live_copy.counters.bus_error;
    next.missed_deadline = live_copy.counters.missed_deadline;
    next.publish_drop = live_copy.counters.publish_drop;
    taskENTER_CRITICAL(&live_lock);
    live = next;
    taskEXIT_CRITICAL(&live_lock);

    /* One calibration sample per new publication, at the 10 Hz live cadence. */
    if (live_copy.published_us != calib_fed_us)
    {
        calib_fed_us = live_copy.published_us;
        taskENTER_CRITICAL(&calib_lock);
        hub_calib_feed(&calib, live_copy.published_us, live_copy.rotation.speed_valid,
                       live_copy.rotation.speed_mdeg_per_second);
        taskEXIT_CRITICAL(&calib_lock);
    }
}

/* GET /api/live (httpd task): integers only, the page formats them. */
static int prv_live_json(char* buf, unsigned len)
{
    hub_live_t v;
    udp_stream_stats_t u;
    int n;
    taskENTER_CRITICAL(&live_lock);
    v = live;
    taskEXIT_CRITICAL(&live_lock);
    if (!v.present)
    {
        return -1;
    }
    udp_stream_stats(&u);
    n = snprintf(buf, len,
                 "{\"schema\":\"live/1\",\"state\":\"%s\",\"seq\":%" PRIu32 ",\"age_ms\":%s%" PRIu32 ","
                 "\"angle_mdeg\":%" PRIu32 ",\"angle_valid\":%s,\"speed_mdeg_s\":%" PRId32 ",\"speed_valid\":%s,"
                 "\"turns_milli\":%" PRId64 ",\"raw\":%u,\"status\":%u,\"agc\":%u,\"magnitude\":%u,"
                 "\"bus_error\":%" PRIu32 ",\"missed\":%" PRIu32 ",\"publish_drop\":%" PRIu32 ","
                 "\"ud01_sent\":%" PRIu32 ",\"ud01_skipped\":%" PRIu32 ",\"ud01_send_fail\":%" PRIu32 "}",
                 hub_state_name(hub_state_get()), v.sequence, v.sample_age_present ? "" : "-",
                 v.sample_age_present ? (v.sample_age_us / 1000U) : 1U, v.angle_mdeg, v.angle_valid ? "true" : "false",
                 v.speed_mdeg_per_second, v.speed_valid ? "true" : "false", v.turns_milli, (unsigned)v.raw_angle,
                 (unsigned)v.status, (unsigned)v.agc, (unsigned)v.magnitude, v.bus_error, v.missed_deadline,
                 v.publish_drop, u.sent, u.skipped, u.send_failures);
    return ((n < 0) || ((unsigned)n >= len)) ? -1 : n;
}

/* Credentials saved from the hub's Wi-Fi tab: try them like the portal does. */
static void prv_on_credentials(const hub_event_t* event, void* ctx)
{
    hub_settings_t stored;
    (void)ctx;
    if ((event->arg == 1) && (hub_profile_store_load(&stored) != HUB_PROFILE_ERR_IO) &&
        hub_wifi_credentials_present(&stored.wifi))
    {
        (void)wifi_prov_apply_credentials(&stored.wifi);
    }
    memset(&stored, 0, sizeof(stored));
}

static void prv_on_long_hold(uint64_t now_us)
{
    hub_state_set_flag(HUB_FLAG_RESET_COUNTDOWN, false);
    hub_state_set_flag(HUB_FLAG_RESET_ERASING, true);
    hub_event_publish(HUB_EVT_BUTTON_LONG, 0, 0);
    /* Wi-Fi credentials only; treadmill and game profiles stay (section 8). */
    if (hub_profile_store_erase_wifi() != HUB_PROFILE_OK)
    {
        hub_state_set_flag(HUB_FLAG_FATAL, true);
    }
    restart_at_us = now_us + HUB_APP_ERASE_SHOW_US;
}

static void prv_step_button(uint64_t now_us)
{
    uint32_t now_ms = (uint32_t)(now_us / UINT64_C(1000));
    switch (si_button_sample(&button, si_hw_button_pressed(), now_ms))
    {
        case SI_BTN_SHORT_PRESS:
            hub_event_publish(HUB_EVT_BUTTON_SHORT, 0, 0); /* WPS, bound by wifi_ap_portal_hub_bind(). */
            break;
        case SI_BTN_COUNTDOWN_START:
            hub_state_set_flag(HUB_FLAG_RESET_COUNTDOWN, true);
            break;
        case SI_BTN_COUNTDOWN_CANCEL:
            hub_state_set_flag(HUB_FLAG_RESET_COUNTDOWN, false);
            break;
        case SI_BTN_LONG_HOLD:
            prv_on_long_hold(now_us);
            break;
        case SI_BTN_NONE:
        default:
            break;
    }
    led.countdown_elapsed_ms = si_button_held_ms(&button, now_ms);
}

int32_t hub_app_start(void)
{
    int32_t ret = 0;
    hub_profile_status_t st;

    if (started)
    {
        return 0;
    }
    si_led_init(&led);
    si_button_init(&button);
    (void)si_hw_init(); /* LED and button are optional on the bench (GPIO -1). */

    st = hub_profile_store_init();
    if (st == HUB_PROFILE_OK)
    {
        st = hub_profile_store_load(&settings); /* NOT_FOUND yields defaults. */
    }
    if ((st != HUB_PROFILE_OK) && (st != HUB_PROFILE_ERR_NOT_FOUND))
    {
        hub_settings_defaults(&settings);
        hub_state_set_flag(HUB_FLAG_FATAL, true);
        ret = -1;
    }

    /* lwIP and the default event loop must exist before any socket: the hub HTTP
     * server opens its listener below, before the portal starts Wi-Fi. */
    if (esp_netif_init() != ESP_OK)
    {
        ret = -1;
    }
    esp_err_t loop = esp_event_loop_create_default();
    if ((loop != ESP_OK) && (loop != ESP_ERR_INVALID_STATE))
    {
        ret = -1;
    }

    /* Hub HTTP owns port 80; the captive portal adds its routes to it. */
    hub_http_set_live_provider(prv_live_json);
    {
        static const hub_http_calib_ops_t calib_ops = {prv_calib_json, prv_calib_start, prv_calib_cancel};
        hub_calib_init(&calib);
        hub_http_set_calib_ops(&calib_ops);
    }
    hub_http_set_driver_provider(prv_driver_info);
    if (hub_http_start() != 0)
    {
        ret = -1;
    }
    else if (portal_http_register((httpd_handle_t)hub_http_server()) != ESP_OK)
    {
        ret = -1;
    }
    wifi_ap_portal_hub_bind();
    (void)hub_event_subscribe(HUB_EVT_WIFI_CREDENTIALS_SET, prv_on_credentials, NULL);
    if (wifi_prov_start(&settings.wifi) != WIFI_PROV_OK)
    {
        ret = -1;
    }
    memset(&settings.wifi, 0, sizeof(settings.wifi)); /* The portal keeps its own copy. */
    do
    {
        session = ((uint64_t)esp_random() << 32) | (uint64_t)esp_random();
    } while (session == 0U);
    (void)udp_stream_start(session);
    if (xTaskCreatePinnedToCore(prv_udp_task, "hub_udp", HUB_APP_UDP_STACK, NULL, HUB_APP_UDP_PRIORITY, &udp_task,
                                HUB_APP_UDP_CORE) != pdPASS)
    {
        udp_task = NULL;
        ret = -1;
    }
    if (config_tcp_start() != 0)
    {
        ret = -1;
    }
    hub_state_set_flag(HUB_FLAG_BOOTED, true);
    started = true;
    return ret;
}

void hub_app_step(bench_app_t* app, uint64_t now_us)
{
    config_tcp_inputs_t inputs = {0};

    if (!started)
    {
        return;
    }
    if (now_us >= next_button_us)
    {
        next_button_us = now_us + HUB_APP_BUTTON_PERIOD_US;
        prv_step_button(now_us);
    }

    if (now_us >= next_live_us)
    {
        next_live_us = now_us + HUB_APP_LIVE_PERIOD_US;
        prv_update_live(app);
    }

    /* TC01 restricted to the current US01 subscriber (UD01 runs in its own task). */
    inputs.station_up = (hub_state_flags() & HUB_FLAG_STA_CONNECTED) != 0U;
    inputs.subscribed = udp_stream_subscriber(&inputs.subscriber_ipv4);
    inputs.session = session;
    prv_push_profile();
    config_tcp_poll(&inputs);

    if (now_us >= next_led_us)
    {
        next_led_us = now_us + HUB_APP_LED_PERIOD_US;
        si_apply_hub_flags(&led, hub_state_flags(), (uint32_t)(now_us / UINT64_C(1000)));
        (void)si_hw_led_write(si_led_render(&led, (uint32_t)(now_us / UINT64_C(1000))));
    }

    if ((restart_at_us != 0U) && (now_us >= restart_at_us))
    {
        esp_restart();
    }
}

void hub_app_on_slot(const sensor_sample_t* sample, const sensor_port_attempt_t* attempt, int32_t raw_error,
                     uint8_t status, uint64_t scheduled_us, uint32_t skipped)
{
    ud01_row_t row = {0};
    uint64_t start_us;

    if ((sample == NULL) || (attempt == NULL))
    {
        return;
    }
    ud01_sequence = (ud01_sequence == UINT32_MAX) ? 1U : (ud01_sequence + 1U);
    row.sequence = ud01_sequence;
    row.scheduled_us = scheduled_us;
    row.duration_us = attempt->duration_present ? attempt->duration_us : 0U;
    if (attempt->end_present && (attempt->end_us >= ((uint64_t)row.duration_us + scheduled_us)))
    {
        start_us = attempt->end_us - row.duration_us;
        row.start_delay_us = ((start_us - scheduled_us) <= UINT32_MAX) ? (uint32_t)(start_us - scheduled_us) : UINT32_MAX;
    }
    row.raw_status = (uint32_t)(sample->valid ? sample->raw_angle : 0U) | ((uint32_t)status << 16);
    row.native_error = attempt->transfer.native_error;
    row.admission_error = raw_error;
    row.skipped = skipped;
    ud01_ring_publish(&ud01_ring, &row);
    if (udp_task != NULL)
    {
        xTaskNotifyGive(udp_task); /* Send now, at this slot, from the network core. */
    }
}

void hub_app_on_diagnostic(const sensor_sample_t* sample, const sensor_diagnostic_t* diagnostic)
{
    magnet_check_sample_t m;

    /* Only cycles where AGC and MAGNITUDE were read in the same STATUS cycle. */
    if ((sample == NULL) || (diagnostic == NULL) || !sample->valid || !diagnostic->quality_present)
    {
        return;
    }
    m.raw_angle = sample->raw_angle;
    m.agc = diagnostic->automatic_gain;
    m.magnitude = diagnostic->magnitude;
    m.magnet_detected = (diagnostic->status & UINT8_C(0x20)) != 0U; /* STATUS.MD */
    magnet_test_on_sample(&m);
}
