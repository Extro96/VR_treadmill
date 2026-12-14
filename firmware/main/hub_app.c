/**
 * \file            hub_app.c
 * \brief           Configuration hub glue for the CONFIG_BENCH_HUB profile.
 */
#include "hub_app.h"

#include <stdbool.h>
#include <string.h>

#include "config_tcp.h"
#include "config_tcp_server.h"
#include "esp_event.h"
#include "esp_random.h"
#include "esp_netif.h"
#include "esp_system.h"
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
static ud01_slot_t ud01_slot;  /* Acquisition -> service, lock-free. */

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
    if (config_tcp_start() != 0)
    {
        ret = -1;
    }
    hub_state_set_flag(HUB_FLAG_BOOTED, true);
    started = true;
    return ret;
}

void hub_app_step(uint64_t now_us)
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

    /* UD01 to the US01 subscriber, then TC01 restricted to that subscriber. */
    udp_stream_poll(now_us, &ud01_slot);
    inputs.station_up = (hub_state_flags() & HUB_FLAG_STA_CONNECTED) != 0U;
    inputs.subscribed = udp_stream_subscriber(&inputs.subscriber_ipv4);
    inputs.session = session;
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
    ud01_slot_publish(&ud01_slot, &row);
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
