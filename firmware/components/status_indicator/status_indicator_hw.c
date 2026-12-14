#include "status_indicator_hw.h"
#include "sdkconfig.h"
#include "driver/gpio.h"
#include "driver/rmt_tx.h"
#include "driver/rmt_encoder.h"

#if CONFIG_TVR_STATUS_LED_ENABLE
#define SI_RMT_RES_HZ 10000000u /* 10 MHz : 0,1 µs par tick */
static rmt_channel_handle_t s_chan;
static rmt_encoder_handle_t s_enc;
static uint8_t s_frame[3];
#endif

esp_err_t si_hw_init(void)
{
#if CONFIG_TVR_STATUS_BUTTON_ENABLE
    if (CONFIG_TVR_STATUS_BUTTON_GPIO < 0) return ESP_ERR_INVALID_ARG;
    const gpio_config_t io = {
        .pin_bit_mask = 1ULL << CONFIG_TVR_STATUS_BUTTON_GPIO,
        .mode = GPIO_MODE_INPUT, .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE, .intr_type = GPIO_INTR_DISABLE,
    };
    ESP_ERROR_CHECK_WITHOUT_ABORT(gpio_config(&io));
#endif
#if CONFIG_TVR_STATUS_LED_ENABLE
    if (CONFIG_TVR_STATUS_LED_GPIO < 0) return ESP_ERR_INVALID_ARG;
    const rmt_tx_channel_config_t ch = {
        .gpio_num = CONFIG_TVR_STATUS_LED_GPIO, .clk_src = RMT_CLK_SRC_DEFAULT,
        .resolution_hz = SI_RMT_RES_HZ, .mem_block_symbols = 64, .trans_queue_depth = 2,
    };
    esp_err_t err = rmt_new_tx_channel(&ch, &s_chan);
    if (err != ESP_OK) return err;
    /* Timings WS2812B / SK6812 (proches) : T0H 0,3 µs, T1H 0,9 µs, période 1,2 µs. */
    const rmt_bytes_encoder_config_t bc = {
        .bit0 = {.level0 = 1, .duration0 = 3, .level1 = 0, .duration1 = 9},
        .bit1 = {.level0 = 1, .duration0 = 9, .level1 = 0, .duration1 = 3},
        .flags.msb_first = 1,
    };
    err = rmt_new_bytes_encoder(&bc, &s_enc);
    if (err != ESP_OK) return err;
    return rmt_enable(s_chan);
#else
    return ESP_OK;
#endif
}

esp_err_t si_hw_led_write(si_rgb_t c)
{
#if CONFIG_TVR_STATUS_LED_ENABLE
    s_frame[0] = c.g; s_frame[1] = c.r; s_frame[2] = c.b;
    const rmt_transmit_config_t tx = {.loop_count = 0};
    return rmt_transmit(s_chan, s_enc, s_frame, sizeof s_frame, &tx);
#else
    (void)c;
    return ESP_OK;
#endif
}

bool si_hw_button_pressed(void)
{
#if CONFIG_TVR_STATUS_BUTTON_ENABLE
    return gpio_get_level(CONFIG_TVR_STATUS_BUTTON_GPIO) == 0;
#else
    return false;
#endif
}
