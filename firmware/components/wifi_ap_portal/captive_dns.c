/* Résolveur DNS captif : toute requête A -> 192.168.4.1, AAAA -> réponse vide.
 * Tâche et tampon statiques (D-09), UDP 53, une requête à la fois. */
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lwip/sockets.h"
#include "esp_log.h"
#include "wifi_ap_portal.h"

#define DNS_PORT 53
#define DNS_BUF 512
#define DNS_TTL_S 10U
#define DNS_STACK 3072

static const char *TAG = "captive_dns";
static StaticTask_t s_tcb;
static StackType_t s_stack[DNS_STACK];
static TaskHandle_t s_task;
static uint8_t s_buf[DNS_BUF];
static volatile bool s_run;
static int s_sock = -1;

static size_t skip_qname(const uint8_t *p, size_t off, size_t len)
{
    while (off < len && p[off] != 0U) {
        off += (size_t)p[off] + 1U;
    }
    return off + 1U;
}

static int build_reply(size_t len)
{
    if (len < 12U || (s_buf[2] & 0x80U) != 0U) {
        return -1; /* trop court ou déjà une réponse */
    }
    uint16_t qd = (uint16_t)((s_buf[4] << 8) | s_buf[5]);
    if (qd != 1U) {
        return -1;
    }
    size_t q_end = skip_qname(s_buf, 12U, len);
    if (q_end + 4U > len) {
        return -1;
    }
    uint16_t qtype = (uint16_t)((s_buf[q_end] << 8) | s_buf[q_end + 1U]);
    size_t out = q_end + 4U;
    s_buf[2] = 0x84U; /* QR=1, AA=1 */
    s_buf[3] = 0x00U;
    s_buf[8] = s_buf[9] = s_buf[10] = s_buf[11] = 0U;
    if (qtype != 1U) {
        s_buf[6] = s_buf[7] = 0U; /* AAAA et autres : aucune réponse */
        return (int)out;
    }
    if (out + 16U > DNS_BUF) {
        return -1;
    }
    s_buf[6] = 0U;
    s_buf[7] = 1U;
    const uint8_t ans[16] = {0xC0, 0x0C, 0, 1, 0, 1, 0, 0, 0, DNS_TTL_S, 0, 4, 192, 168, 4, 1};
    memcpy(&s_buf[out], ans, sizeof(ans));
    return (int)(out + sizeof(ans));
}

static void dns_task(void *arg)
{
    (void)arg;
    while (s_run) {
        struct sockaddr_in from;
        socklen_t fl = sizeof(from);
        int n = recvfrom(s_sock, s_buf, sizeof(s_buf), 0, (struct sockaddr *)&from, &fl);
        if (n <= 0) {
            continue;
        }
        int r = build_reply((size_t)n);
        if (r > 0) {
            (void)sendto(s_sock, s_buf, (size_t)r, 0, (struct sockaddr *)&from, fl);
        }
    }
    close(s_sock);
    s_sock = -1;
    s_task = NULL;
    vTaskDelete(NULL);
}

esp_err_t captive_dns_start(void)
{
    if (s_task != NULL) {
        return ESP_OK;
    }
    s_sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s_sock < 0) {
        return ESP_FAIL;
    }
    struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons(DNS_PORT), .sin_addr.s_addr = htonl(INADDR_ANY)};
    struct timeval tv = {.tv_sec = 1, .tv_usec = 0};
    (void)setsockopt(s_sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    if (bind(s_sock, (struct sockaddr *)&a, sizeof(a)) != 0) {
        close(s_sock);
        s_sock = -1;
        return ESP_FAIL;
    }
    s_run = true;
    s_task = xTaskCreateStaticPinnedToCore(dns_task, "captive_dns", DNS_STACK, NULL, 4, s_stack, &s_tcb, 0); /* off the I2C core */
    ESP_LOGI(TAG, "DNS captif actif");
    return ESP_OK;
}

void captive_dns_stop(void)
{
    s_run = false; /* la tâche sort au prochain délai de réception (1 s) */
}
