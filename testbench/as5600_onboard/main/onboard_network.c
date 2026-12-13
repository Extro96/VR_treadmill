/* SPDX-License-Identifier: MIT */
/**
 * \file            onboard_network.c
 * \brief           Core-one SDK network transport and optional HTTP diagnostics.
 */

/******************************************************************************/
/*                                  INCLUDES                                  */
/******************************************************************************/

#include "onboard_network.h"

#include <errno.h>
#include <inttypes.h>
#include <limits.h>
#include <stddef.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

#include "sdkconfig.h"

#if !defined(CONFIG_ONBOARD_CAPTURE_UDP_ONLY) /* HTTP-only SDK and application interfaces. */
#include "bench_network_deadline.h"
#include "esp_heap_caps.h"
#include "esp_http_server.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lwip/sockets.h"
#include "onboard_capture.h"
#include "onboard_json.h"
#include "onboard_sdk.h"
#endif /* !defined(CONFIG_ONBOARD_CAPTURE_UDP_ONLY) */

#include "onboard_stream.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "esp_wifi_default.h"
#include "nvs_flash.h"
#if defined(CONFIG_ONBOARD_TCP_TRACE) /* Diagnostic build only. */
#include "onboard_tcp_trace.h"
#endif /* defined(CONFIG_ONBOARD_TCP_TRACE) */

/******************************************************************************/
/*                              PRIVATE DEFINES                               */
/******************************************************************************/

/* ---------------------------- RESOURCE DEFINES ---------------------------- */

#define SDK_ZERO UINT32_C(0)                 /* Empty count, index or socket option result. */
#define SDK_ONE UINT32_C(1)                  /* Single client or one bounded increment. */
#define SDK_SSID_BYTES UINT32_C(32)          /* Maximum station SSID byte length. */
#define SDK_PASSWORD_BYTES UINT32_C(64)      /* Maximum SDK password array capacity. */
#define SDK_ABI_BYTES UINT32_C(4)            /* ESP32 SDK native integer and size width. */
#define SDK_BYTE_BITS UINT32_C(8)            /* Wire and SDK byte width required by this adapter. */
#define SDK_WIFI_RX_STATIC UINT32_C(6)       /* Pinned SDK static receive buffers. */
#define SDK_WIFI_RX_DYNAMIC UINT32_C(8)      /* Pinned SDK dynamic receive buffer ceiling. */
#if defined(CONFIG_ONBOARD_CAPTURE_UDP_ONLY) /* Allow a larger transmit queue for the UDP-only profile. */
#define SDK_WIFI_TX_DYNAMIC UINT32_C(24)     /* UDP-only SDK dynamic transmit buffer ceiling. */
#else                                        /* Preserve the qualified limits for builds with HTTP. */
#define SDK_WIFI_TX_DYNAMIC UINT32_C(16)     /* Mixed-profile SDK dynamic transmit buffer ceiling. */
#endif                                       /* defined(CONFIG_ONBOARD_CAPTURE_UDP_ONLY) */
#define SDK_ATOMIC_ALWAYS UINT32_C(2)        /* C11 atomic operations are always lock-free. */

#if !defined(CONFIG_ONBOARD_CAPTURE_UDP_ONLY) /* HTTP server resource and wire limits. */
/* ------------------------------- HTTP DEFINES ----------------------------- */

#define SDK_INVALID_FD INT32_C(-1)            /* No socket is assigned to the static session slot. */
#define SDK_HTTP_PORT UINT16_C(80)            /* Local diagnostics TCP port. */
#define SDK_HTTP_BACKLOG UINT16_C(4)          /* Pending TCP connections allowed by the HTTP listener. */
#define SDK_HTTP_HANDLERS UINT16_C(4)         /* Page, dashboard script, snapshot and capture handlers. */
#define SDK_HTTP_HEADERS UINT16_C(4)          /* Cache, connection and two encoding response fields. */
#define SDK_HTTP_HEADER_LIMIT UINT32_C(512)   /* SDK parser request-header capacity. */
#define SDK_HTTP_URI_LIMIT UINT32_C(64)       /* SDK parser accepted URI capacity. */
#define SDK_HTTP_STACK_BYTES UINT32_C(4096)   /* SDK-owned HTTP task stack budget in internal RAM. */
#define SDK_HTTP_PRIORITY UINT32_C(1)         /* Same priority as service, isolated from acquisition on core one. */
#define SDK_HTTP_CORE INT32_C(1)              /* Keep network work off the acquisition core. */
#define SDK_HTTP_WAIT_SECONDS UINT16_C(1)     /* Coarse SDK fallback; overrides enforce the session budget. */
#define SDK_HTTP_INTERNAL_SOCKETS UINT32_C(3) /* SDK control and listener socket allowance. */

#define SDK_DASHBOARD_URI "/dashboard.js"                /* Browser dashboard script route. */
#define SDK_HTML_TYPE "text/html; charset=utf-8"         /* Embedded page media type. */
#define SDK_SCRIPT_TYPE "text/javascript; charset=utf-8" /* Embedded script media type. */
#define SDK_JSON_TYPE "application/json"                 /* Snapshot media type. */
#define SDK_ENCODING_HEADER "Accept-Encoding"            /* Client content coding preferences. */
#define SDK_ENCODING_CAPACITY UINT32_C(128)              /* Maximum negotiation field size including terminator. */
#define SDK_GZIP_TOKEN "gzip"                            /* Precompressed script content coding. */
#define SDK_HEADER_SPACE " \t"                           /* HTTP optional whitespace bytes. */

#define SDK_CAPTURE_URI "/api/captures"             /* Retained acquisition transactions endpoint. */
#define SDK_CAPTURE_CURSOR "X-Capture-After"        /* Optional last committed client sequence. */
#define SDK_CAPTURE_TYPE "application/octet-stream" /* Binary capture batch content type. */
#define SDK_CURSOR_CAPACITY UINT32_C(11)            /* Max uint32 decimal width and terminator. */
#define SDK_DECIMAL_BASE UINT32_C(10)               /* Cursor is an unsigned decimal integer. */
#endif                                              /* !defined(CONFIG_ONBOARD_CAPTURE_UDP_ONLY) */

_Static_assert(sizeof(int) == SDK_ABI_BYTES, "The SDK callbacks require 32-bit native integers");
_Static_assert(sizeof(size_t) == SDK_ABI_BYTES, "The SDK socket callback length must fit uint32_t");
_Static_assert(INT_MAX == INT32_MAX, "The SDK callback result must match int32_t");
_Static_assert(CHAR_BIT == SDK_BYTE_BITS, "The adapter requires eight-bit bytes");
_Static_assert((ATOMIC_INT_LOCK_FREE == SDK_ATOMIC_ALWAYS) && (ATOMIC_LONG_LOCK_FREE == SDK_ATOMIC_ALWAYS),
               "Both native 32-bit integer atomic types must be lock-free");
_Static_assert(_Alignof(onboard_atomic_t) >= SDK_ABI_BYTES, "Atomic coordination requires natural word alignment");
_Static_assert(CONFIG_ESP_WIFI_STATIC_RX_BUFFER_NUM == SDK_WIFI_RX_STATIC, "Wi-Fi static receive profile mismatch");
_Static_assert(CONFIG_ESP_WIFI_DYNAMIC_RX_BUFFER_NUM == SDK_WIFI_RX_DYNAMIC, "Wi-Fi dynamic receive profile mismatch");
_Static_assert(CONFIG_ESP_WIFI_DYNAMIC_TX_BUFFER_NUM == SDK_WIFI_TX_DYNAMIC, "Wi-Fi dynamic transmit profile mismatch");
#if !defined(CONFIG_ONBOARD_CAPTURE_UDP_ONLY) /* Check the optional HTTP server's configured limits. */
_Static_assert(CONFIG_LWIP_MAX_SOCKETS >= (SDK_ONE + SDK_HTTP_INTERNAL_SOCKETS + ONBOARD_STREAM_SOCKETS),
               "The HTTP server and capture stream require six sockets");
_Static_assert(CONFIG_HTTPD_MAX_REQ_HDR_LEN == SDK_HTTP_HEADER_LIMIT, "HTTP header profile mismatch");
_Static_assert(CONFIG_HTTPD_MAX_URI_LEN == SDK_HTTP_URI_LIMIT, "HTTP URI profile mismatch");
#else                                               /* UDP-only builds own only the capture stream sockets. */
_Static_assert(CONFIG_LWIP_MAX_SOCKETS >= ONBOARD_STREAM_SOCKETS, "The capture stream socket budget is too small");
#endif                                              /* !defined(CONFIG_ONBOARD_CAPTURE_UDP_ONLY) */
#if !defined(CONFIG_ESP_WIFI_TASK_PINNED_TO_CORE_1) /* Protect acquisition from the Wi-Fi task affinity change. */
#error "Wi-Fi task must be pinned to core one"
#endif                                             /* !defined(CONFIG_ESP_WIFI_TASK_PINNED_TO_CORE_1) */
#if !defined(CONFIG_LWIP_TCPIP_TASK_AFFINITY_CPU1) /* Match HTTP and service network affinity. */
#error "lwIP task must be pinned to core one"
#endif                                   /* !defined(CONFIG_LWIP_TCPIP_TASK_AFFINITY_CPU1) */
#if defined(CONFIG_ESP_WIFI_NVS_ENABLED) /* Credentials must remain RAM-only in the standard driver. */
#error "Wi-Fi NVS persistence must be disabled"
#endif /* defined(CONFIG_ESP_WIFI_NVS_ENABLED) */
_Static_assert(sizeof(CONFIG_ONBOARD_WIFI_SSID) <= (SDK_SSID_BYTES + SDK_ONE), "The configured SSID is too long");
_Static_assert(sizeof(CONFIG_ONBOARD_WIFI_PASSWORD) <= (SDK_PASSWORD_BYTES + SDK_ONE),
               "The configured password is too long");

#if defined(CONFIG_ONBOARD_WIFI_DIAGNOSTICS) /* Passive bench measurements only. */
/* ---------------------------- DIAGNOSTIC DEFINES -------------------------- */
#define NET_DIAGNOSTIC_PERIOD_US UINT64_C(1000000) /* Minimum station observation spacing. */
#endif                                             /* defined(CONFIG_ONBOARD_WIFI_DIAGNOSTICS) */

#if defined(CONFIG_ONBOARD_WIFI_DIRECT_AP) /* Isolated direct-link diagnostic profile. */
/* ----------------------------- DIRECT AP DEFINES -------------------------- */
#define NET_AP_CHANNEL UINT8_C(11)            /* Match the station's observed 2.4 GHz channel. */
#define NET_AP_CLIENTS UINT8_C(1)             /* Only one authorized bench client connects. */
#define NET_AP_MIN_PASSWORD_BYTES UINT32_C(8) /* WPA2 passphrases need eight bytes or more. */
_Static_assert(sizeof(CONFIG_ONBOARD_WIFI_PASSWORD) > NET_AP_MIN_PASSWORD_BYTES,
               "Direct AP requires a private WPA2 passphrase");
_Static_assert(sizeof(CONFIG_ONBOARD_WIFI_PASSWORD) <= SDK_PASSWORD_BYTES,
               "Direct AP passphrase plus terminator must fit the SDK field");
#endif /* defined(CONFIG_ONBOARD_WIFI_DIRECT_AP) */

/* ------------------------------ EVENT DEFINES ----------------------------- */
#define NET_LINK_DOWN UINT32_C(1)      /* Link or address lost since last service step. */
#define NET_LINK_UP UINT32_C(2)        /* IPv4 acquired since last service step. */
#define NET_RETRY_US UINT64_C(1000000) /* Fixed nonburst reconnect spacing. */

#if defined(CONFIG_ONBOARD_CAPTURE_TEST_OUTAGE) /* Dedicated bench verification build only. */
/* ---------------------------- OUTAGE TEST DEFINES ------------------------- */
#define NET_TEST_DELAY_US UINT64_C(1000000) /* Delay from the first confirmed capture cursor. */
#define NET_TEST_HOLD_US UINT64_C(400000)   /* Minimum hold before a station connection attempt. */
#endif                                      /* defined(CONFIG_ONBOARD_CAPTURE_TEST_OUTAGE) */

/******************************************************************************/
/*                               PRIVATE TYPES                                */
/******************************************************************************/

/** \brief Service lifecycle and optional HTTP-owned session storage. */
typedef struct
{
    esp_netif_t* netif;                         /*!< Service-owned station or diagnostic SDK interface. */
    esp_event_handler_instance_t wifi_event;    /*!< Registered station callback. */
    esp_event_handler_instance_t ip_event;      /*!< Registered address callback. */
    onboard_atomic_t mailbox;                   /*!< Event-loop latest-state atomic mailbox. */
    uint64_t retry_us;                          /*!< Service-only next reconnect admission. */
    int32_t last_error;                         /*!< First unrecovered lifecycle error. */
#if !defined(CONFIG_ONBOARD_CAPTURE_UDP_ONLY)   /* Optional HTTP server lifecycle and static response storage. */
    onboard_close_metrics_t close_metrics;      /*!< HTTP-written atomic successful-close observations. */
    onboard_value_t value;                      /*!< HTTP-only coherent projected copy. */
    onboard_http_metrics_t metrics;             /*!< HTTP-only SDK metrics. */
    httpd_handle_t server;                      /*!< Service-owned SDK HTTP handle. */
    onboard_atomic_t accepting;                 /*!< Service-to-HTTP admission flag. */
    onboard_atomic_t expiry_pending;            /*!< Single queued HTTP expiry job. */
    int64_t session_deadline_us;                /*!< HTTP-only fixed session expiry. */
    int32_t session_fd;                         /*!< HTTP-only session descriptor. */
    uint32_t expiry_queue_failures;             /*!< Service-only bounded observation. */
    uint32_t json_length;                       /*!< HTTP-only completed response width. */
    uint8_t json[ONBOARD_JSON_BYTES];           /*!< HTTP-only response body. */
#endif                                          /* !defined(CONFIG_ONBOARD_CAPTURE_UDP_ONLY) */
#if defined(CONFIG_ONBOARD_WIFI_DIAGNOSTICS)    /* Passive bench measurements only. */
    uint64_t diagnostic_next_us;                /*!< Service-only next station observation. */
    onboard_atomic_t diagnostic_disconnects;    /*!< Disconnect event count from the event loop. */
    onboard_atomic_t diagnostic_reason;         /*!< Most recent SDK disconnect reason. */
#endif                                          /* defined(CONFIG_ONBOARD_WIFI_DIAGNOSTICS) */
#if defined(CONFIG_ONBOARD_CAPTURE_TEST_OUTAGE) /* Dedicated bench verification build only. */
    onboard_atomic_t outage_armed;              /* HTTP has received a confirmed capture cursor. */
    uint64_t outage_due_us;                     /*!< Service-only one-shot disconnect time. */
    bool outage_done;                           /*!< Prevent another disconnect during this boot. */
    bool outage_waiting;                        /*!< A disconnect is waiting for its recovery event. */
#endif                                          /* defined(CONFIG_ONBOARD_CAPTURE_TEST_OUTAGE) */
    bool reserved;                              /*!< Single initialization attempt per boot. */
    bool event_loop_created;                    /*!< Default event-loop ownership. */
    bool wifi_initialized;                      /*!< Driver initialization ownership. */
    bool wifi_started;                          /*!< Started station ownership. */
    bool driver_attached;                       /*!< Interface attachment ownership. */
    bool connecting;                            /*!< Service-only outstanding connection attempt. */
    bool online;                                /*!< Service-only usable IPv4 state. */
    bool failed;                                /*!< Quarantine after unsafe cleanup. */
} network_t;

/******************************************************************************/
/*                        PRIVATE FUNCTION PROTOTYPES                         */
/******************************************************************************/

static void prv_stop(void);
#if !defined(CONFIG_ONBOARD_CAPTURE_UDP_ONLY) /* HTTP server callbacks. */
static int32_t prv_http_stop(void);
static esp_err_t prv_request(httpd_req_t* request);
static esp_err_t prv_error(httpd_req_t* request, httpd_err_code_t error);
#endif /* !defined(CONFIG_ONBOARD_CAPTURE_UDP_ONLY) */
static void prv_event(void* parameter, esp_event_base_t base, int32_t id, void* data);

/******************************************************************************/
/*                             PRIVATE VARIABLES                              */
/******************************************************************************/

#if !defined(CONFIG_ONBOARD_CAPTURE_UDP_ONLY) /* The HTTP session starts without a socket. */
/** \brief Statically retained network context and initial HTTP session state. */
static network_t sdk = {.session_fd = SDK_INVALID_FD};
#else  /* The UDP-only network lifecycle starts with the driver stopped. */
/** \brief Statically retained UDP-only network context. */
static network_t sdk = {.wifi_started = FALSE};
#endif /* !defined(CONFIG_ONBOARD_CAPTURE_UDP_ONLY) */
/** \brief Wi-Fi credentials staged only for the synchronous SDK configuration call. */
static wifi_config_t wifi_settings = {.sta = {.ssid = {SDK_ZERO}, .password = {SDK_ZERO}}};
#if !defined(CONFIG_ONBOARD_CAPTURE_UDP_ONLY) /* Embedded HTTP response assets. */
/** \brief Linker-defined flash page beginning; required SDK embed ABI. */
extern const uint8_t page_start[] __asm__("_binary_index_html_start");
/** \brief Linker-defined flash page end, including SDK text terminator. */
extern const uint8_t page_end[] __asm__("_binary_index_html_end");
/** \brief Linker-defined flash dashboard script beginning. */
extern const uint8_t script_start[] __asm__("_binary_dashboard_js_start");
/** \brief Linker-defined flash dashboard script end, including SDK text terminator. */
extern const uint8_t script_end[] __asm__("_binary_dashboard_js_end");
/** \brief Linker-defined flash gzip script beginning. */
extern const uint8_t gzip_start[] __asm__("_binary_dashboard_js_gz_start");
/** \brief Linker-defined flash gzip script end, excluding any terminator. */
extern const uint8_t gzip_end[] __asm__("_binary_dashboard_js_gz_end");
_Static_assert(ONBOARD_CAPTURE_EXPORT_BYTES <= ONBOARD_JSON_BYTES, "Capture batches must fit the shared HTTP buffer");
#endif /* !defined(CONFIG_ONBOARD_CAPTURE_UDP_ONLY) */

_Static_assert(sizeof(sdk) + sizeof(wifi_settings) + ONBOARD_STREAM_STATIC_LIMIT <= ONBOARD_NET_OWN_LIMIT,
               "Added own static memory exceeds 4 KiB");

/******************************************************************************/
/*                        PRIVATE FUNCTION DEFINITIONS                        */
/******************************************************************************/

#if !defined(CONFIG_ONBOARD_CAPTURE_UDP_ONLY) /* Optional HTTP implementation. */
/**
 * \brief           Restrict one native socket operation to the remaining session budget.
 * \param[in]       socket_fd: Active HTTP socket.
 * \param[in]       option: Native send or receive timeout option.
 * \return          `0` while admitted, an SDK socket error otherwise.
 */
static int32_t prv_socket_budget(int32_t socket_fd, int32_t option)
{
    struct timeval timeout = {.tv_sec = SDK_ZERO, .tv_usec = SDK_ZERO};
    int64_t now_us = esp_timer_get_time();
    uint32_t remaining_us = SDK_ZERO;
    uint32_t timeout_ms = SDK_ZERO;
    int32_t ret = 0;

    /* Bind every partial operation to the sole static session slot. */
    if (socket_fd != sdk.session_fd)
    {
        ret = HTTPD_SOCK_ERR_INVALID;
        (void)shutdown(socket_fd, SHUT_RDWR);
    }

    /* Never grant a fresh full timeout after partial progress. */
    if ((ret == 0) &&
        (bench_network_deadline_remaining(sdk.session_deadline_us, now_us, &remaining_us) != (int32_t)SDK_ZERO))
    {
        ret = HTTPD_SOCK_ERR_TIMEOUT;
        (void)shutdown(socket_fd, SHUT_RDWR);
    }

    /* Reject the submillisecond remainder before any socket option or native I/O call. */
    if ((ret == 0) && (onboard_socket_budget(remaining_us, &timeout_ms) != (int32_t)SDK_ZERO))
    {
        ret = HTTPD_SOCK_ERR_TIMEOUT;
        (void)shutdown(socket_fd, SHUT_RDWR);
    }

    /* The admitted positive subsecond duration cannot select an infinite socket timeout. */
    if (ret == 0)
    {
        timeout.tv_usec = timeout_ms * ONBOARD_SOCKET_MS_US;
        if (setsockopt(socket_fd, SOL_SOCKET, option, &timeout, sizeof(timeout)) != (int32_t)SDK_ZERO)
        {
            ret = HTTPD_SOCK_ERR_FAIL;
            (void)shutdown(socket_fd, SHUT_RDWR);
        }
    }

    return ret;
}

/**
 * \brief           Receive one fragment with the immutable session deadline.
 * \param[in]       server: SDK handle, unused by this socket override.
 * \param[in]       socket_fd: Sole admitted socket.
 * \param[out]      bytes: SDK-owned native character buffer required by its ABI.
 * \param[in]       length: Native SDK ABI length, statically asserted 32 bits.
 * \param[in]       flags: Native socket flags.
 * \return          Positive bytes, EOF, or an SDK socket error.
 */
static int prv_receive(httpd_handle_t server, int socket_fd, char* bytes, size_t length, int flags)
{
    int32_t received = (int32_t)SDK_ZERO;

    /* Execute at most one native receive after applying its remaining budget. */
    (void)server;
    received = prv_socket_budget(socket_fd, SO_RCVTIMEO);
    if (received == (int32_t)SDK_ZERO)
    {
        received = (int32_t)recv(socket_fd, bytes, length, flags);
        if (received < (int32_t)SDK_ZERO)
        {
            received = ((errno == EAGAIN) || (errno == EWOULDBLOCK) || (errno == ETIMEDOUT)) ? HTTPD_SOCK_ERR_TIMEOUT
                                                                                             : HTTPD_SOCK_ERR_FAIL;
            (void)shutdown(socket_fd, SHUT_RDWR);
        }
    }

    return received;
}

/**
 * \brief           Send one fragment with the immutable session deadline.
 * \param[in]       server: SDK handle, unused by this socket override.
 * \param[in]       socket_fd: Sole admitted socket.
 * \param[in]       bytes: SDK-owned native character buffer required by its ABI.
 * \param[in]       length: Native SDK ABI length, statically asserted 32 bits.
 * \param[in]       flags: Native socket flags.
 * \return          Positive bytes or an SDK socket error; zero progress fails closed.
 */
static int prv_send(httpd_handle_t server, int socket_fd, const char* bytes, size_t length, int flags)
{
    int32_t sent = (int32_t)SDK_ZERO;

    /* Let the SDK handle partial progress without ever refreshing the full session lifetime. */
    (void)server;
    sent = prv_socket_budget(socket_fd, SO_SNDTIMEO);
    if (sent == (int32_t)SDK_ZERO)
    {
        sent = (int32_t)send(socket_fd, bytes, length, flags);
        if (sent <= (int32_t)SDK_ZERO)
        {
            sent = ((errno == EAGAIN) || (errno == EWOULDBLOCK) || (errno == ETIMEDOUT)) ? HTTPD_SOCK_ERR_TIMEOUT
                                                                                         : HTTPD_SOCK_ERR_FAIL;
            (void)shutdown(socket_fd, SHUT_RDWR);
        }
    }

    return sent;
}

/**
 * \brief           Reserve one static session slot and install both transport overrides.
 * \param[in]       server: SDK server calling from its own task.
 * \param[in]       socket_fd: Newly accepted native socket.
 * \return          `0` on success; SDK closes a rejected session.
 */
static esp_err_t prv_open(httpd_handle_t server, int socket_fd)
{
    int32_t ret = 0;

    /* Refuse additional sessions and service-disabled HTTP without borrowing a shared context. */
    if ((sdk.session_fd != SDK_INVALID_FD) || (atomic_load_explicit(&sdk.accepting, memory_order_acquire) == SDK_ZERO))
    {
        ret = ESP_FAIL;
    }

    /* Establish the deadline before the SDK starts parsing any request bytes. */
    if (ret == 0)
    {
        ret = bench_network_deadline_start(esp_timer_get_time(), &sdk.session_deadline_us);
    }

    /* Install the exact SDK callback ABI; no incompatible function-pointer casts are used. */
    if (ret == 0)
    {
        sdk.session_fd = socket_fd;
        ret = httpd_sess_set_recv_override(server, socket_fd, prv_receive);
    }
    if (ret == 0)
    {
        ret = httpd_sess_set_send_override(server, socket_fd, prv_send);
    }

    /* Apply both positive timeouts immediately as well as before every later fragment. */
    if (ret == 0)
    {
        ret = prv_socket_budget(socket_fd, SO_RCVTIMEO);
    }
    if (ret == 0)
    {
        ret = prv_socket_budget(socket_fd, SO_SNDTIMEO);
    }

    return ret;
}

/**
 * \brief           Release the static slot and close the descriptor without freeing context.
 * \param[in]       server: SDK server calling from its own task.
 * \param[in]       socket_fd: Descriptor being destroyed by the SDK.
 */
static void prv_close(httpd_handle_t server, int socket_fd)
{
    int64_t original_deadline_us = sdk.session_deadline_us;
    int64_t after_close_us = (int64_t)SDK_ZERO;
    int32_t result = (int32_t)SDK_ZERO;
    bool admitted = (sdk.session_fd == socket_fd) ? TRUE : FALSE;

    /* Never attach application static memory to SDK-freed session context fields. */
    (void)server;
    if (admitted == TRUE)
    {
        sdk.session_fd = SDK_INVALID_FD;
        sdk.session_deadline_us = SDK_ZERO;
    }
    /* Only the return of the actual native close qualifies a successful close age. */
    result = close(socket_fd);
    after_close_us = esp_timer_get_time();
    if ((admitted == TRUE) || (result != (int32_t)SDK_ZERO))
    {
        onboard_close_record(&sdk.close_metrics, original_deadline_us, after_close_us, result);
    }
}

/**
 * \brief           Expire a silent session from the sole HTTP owner task.
 * \param[in]       context: Unused; no descriptor or old server handle is captured.
 */
static void prv_expire(void* context)
{
    uint32_t remaining_us = SDK_ZERO;

    /* Stop activity at the same termination reserve, inspecting only the current HTTP-owned socket generation. */
    (void)context;
    if ((sdk.session_fd != SDK_INVALID_FD) &&
        ((bench_network_deadline_remaining(sdk.session_deadline_us, esp_timer_get_time(), &remaining_us) !=
          (int32_t)SDK_ZERO) ||
         (remaining_us <= ONBOARD_SOCKET_RESERVE_US)))
    {
        (void)shutdown(sdk.session_fd, SHUT_RDWR);
    }

    /* Release the one pending slot only after finishing this generation-independent inspection. */
    atomic_store_explicit(&sdk.expiry_pending, SDK_ZERO, memory_order_release);
}

/** \brief Request at most one HTTP-owned expiry check from each service iteration. */
static void prv_pump_expiry(void)
{
    uint32_t expected = SDK_ZERO;
    int32_t queued = (int32_t)SDK_ZERO;

    /* One service producer posts no captured session data and never waits on the pending word. */
    if ((sdk.server != NULL) && (sdk.failed == FALSE) &&
        (atomic_load_explicit(&sdk.accepting, memory_order_acquire) == SDK_ONE) &&
        (atomic_compare_exchange_strong_explicit(&sdk.expiry_pending, &expected, SDK_ONE, memory_order_acquire,
                                                 memory_order_relaxed) == TRUE))
    {
        queued = httpd_queue_work(sdk.server, prv_expire, NULL);
        if (queued != (int32_t)SDK_ZERO)
        {
            atomic_store_explicit(&sdk.expiry_pending, SDK_ZERO, memory_order_release);
            if (sdk.expiry_queue_failures < UINT32_MAX)
            {
                ++sdk.expiry_queue_failures;
            }
        }
    }
}

/**
 * \brief Select gzip when the client explicitly lists the unweighted coding.
 * \param[in] request: SDK request whose headers are still available.
 * \return \c TRUE for an explicit gzip token, otherwise \c FALSE for identity.
 */
static bool prv_accepts_gzip(httpd_req_t* request)
{
    const uint8_t* cursor = NULL;
    const uint8_t* comma = NULL;
    uint32_t length = SDK_ZERO;
    uint8_t header[SDK_ENCODING_CAPACITY] = {SDK_ZERO};
    bool accepted = FALSE;

    /* Conserve identity when the bounded preference field is absent or unreadable. */
    if (httpd_req_get_hdr_value_str(request, SDK_ENCODING_HEADER, (char*)header, sizeof(header)) == ESP_OK)
    {
        /* An exact item prevents selecting an explicitly disabled or similarly named coding. */
        for (cursor = header; (cursor != NULL) && (accepted == FALSE); cursor = comma)
        {
            cursor += strspn((const char*)cursor, SDK_HEADER_SPACE);
            comma = (const uint8_t*)strchr((const char*)cursor, ',');
            length = (comma == NULL) ? (uint32_t)strlen((const char*)cursor) : (uint32_t)(comma - cursor);
            if (comma != NULL)
            {
                ++comma;
            }
            if ((length >= (sizeof(SDK_GZIP_TOKEN) - SDK_ONE)) &&
                (strncasecmp((const char*)cursor, SDK_GZIP_TOKEN, sizeof(SDK_GZIP_TOKEN) - SDK_ONE) ==
                 (int32_t)SDK_ZERO))
            {
                accepted = (strspn((const char*)(cursor + sizeof(SDK_GZIP_TOKEN) - SDK_ONE), SDK_HEADER_SPACE) ==
                            (length - (sizeof(SDK_GZIP_TOKEN) - SDK_ONE)))
                               ? TRUE
                               : FALSE;
            }
        }
    }

    return accepted;
}

/**
 * \brief Read a bounded cursor and copy one immutable batch to the HTTP body buffer.
 * \param[in] request: SDK request whose headers are still available.
 * \param[out] length: Capture batch length on success.
 * \return \c 0 on success or an explicit argument, contention or export error.
 */
static int32_t prv_capture_body(httpd_req_t* request, uint32_t* length)
{
    uint32_t index = SDK_ZERO;
    uint32_t after = SDK_ZERO;
    uint32_t digit = SDK_ZERO;
    int32_t ret = 0;
    uint8_t cursor[SDK_CURSOR_CAPACITY] = {SDK_ZERO};
    bool initial = FALSE;

    /* Accept an absent cursor only as a request to begin at the oldest retained capture. */
    ret = httpd_req_get_hdr_value_str(request, SDK_CAPTURE_CURSOR, (char*)cursor, sizeof(cursor));
    if (ret == ESP_ERR_NOT_FOUND)
    {
        ret = 0;
        initial = TRUE;
    }

    /* Reject malformed or overflowing decimal values before accessing the capture store. */
    if ((ret == 0) && (initial == FALSE))
    {
        if (cursor[SDK_ZERO] == SDK_ZERO)
        {
            ret = BENCH_ERROR_ARGUMENT;
        }
        for (index = SDK_ZERO; (ret == 0) && (cursor[index] != SDK_ZERO); ++index)
        {
            digit = (uint32_t)cursor[index] - (uint32_t)'0';
            if ((digit >= SDK_DECIMAL_BASE) || (after > ((UINT32_MAX - digit) / SDK_DECIMAL_BASE)))
            {
                ret = BENCH_ERROR_ARGUMENT;
            }
            else
            {
                after = (after * SDK_DECIMAL_BASE) + digit;
            }
        }
    }

    /* Copy into the same server-owned static body used by the dashboard snapshot. */
    if (ret == 0)
    {
        ret = onboard_capture_export(after, initial, sdk.json, ONBOARD_JSON_BYTES, length);
    }

#if defined(CONFIG_ONBOARD_CAPTURE_TEST_OUTAGE) /* Dedicated bench verification build only. */
    /* A nonzero incremental cursor proves the test client received a first batch. */
    if ((ret == 0) && (initial == FALSE) && (after > SDK_ZERO))
    {
        atomic_store_explicit(&sdk.outage_armed, SDK_ONE, memory_order_release);
    }
#endif /* defined(CONFIG_ONBOARD_CAPTURE_TEST_OUTAGE) */

    return ret;
}

/**
 * \brief Send a bounded response and close this session after submission.
 * \param[in,out] request: SDK request.
 * \param[in] status: HTTP status string.
 * \param[in] body: Immutable response bytes.
 * \param[in] length: Response length.
 * \param[in] content_type: SDK media type string for the selected representation.
 * \param[in] gzip: Whether the response body contains the gzip script.
 * \return `0` on success, SDK error otherwise.
 */
static int32_t prv_response(httpd_req_t* request, const void* status, const void* body, uint32_t length,
                            const void* content_type, bool gzip)
{
    int32_t ret = 0;

    /* Every response disables caching and connection reuse. */
    ret = httpd_resp_set_status(request, (const char*)status);
    /* Set the explicit cache policy only after the status succeeds. */
    if (ret == 0)
    {
        ret = httpd_resp_set_hdr(request, "Cache-Control", "no-store");
    }
    /* Bound each accepted socket to a single response. */
    if (ret == 0)
    {
        ret = httpd_resp_set_hdr(request, "Connection", "close");
    }
    /* Select the fixed representation type. */
    if (ret == 0)
    {
        ret = httpd_resp_set_type(request, (const char*)content_type);
    }
    /* Identify the request field selecting the script representation. */
    if ((ret == 0) && (strcmp((const char*)content_type, SDK_SCRIPT_TYPE) == (int32_t)SDK_ZERO))
    {
        ret = httpd_resp_set_hdr(request, "Vary", SDK_ENCODING_HEADER);
    }
    /* Mark only the precompressed representation so the client decodes it before execution. */
    if ((ret == 0) && (gzip == TRUE))
    {
        ret = httpd_resp_set_hdr(request, "Content-Encoding", SDK_GZIP_TOKEN);
    }
    /* The transport override applies the remaining absolute send budget. */
    if (ret == 0)
    {
        ret = httpd_resp_send(request, (const char*)body, length);
    }
    return ret;
}

/**
 * \brief Serve the fixed dashboard resources and JSON1 snapshot over GET.
 * \param[in,out] request: SDK-owned parsed request.
 * \return Native SDK close-control status after successful response, or the actual response error.
 */
static esp_err_t prv_request(httpd_req_t* request)
{
    const void* status = "200 OK";
    const void* body = NULL;
    const void* content_type = SDK_HTML_TYPE;
    uint32_t length = SDK_ZERO;
    int32_t ret = 0;
    uint8_t transfer[SDK_ONE] = {SDK_ZERO};
    bool gzip = FALSE;

    /* Refuse admission closed by the lifecycle owner before touching the snapshot store. */
    if (atomic_load_explicit(&sdk.accepting, memory_order_acquire) == SDK_ZERO)
    {
        status = "503 Service Unavailable";
    }
    /* Reject even empty transfer-encoding headers without consuming payloads. */
    else if ((request->content_len > SDK_ZERO) ||
             (httpd_req_get_hdr_value_str(request, "Transfer-Encoding", (char*)transfer, sizeof(transfer)) !=
              ESP_ERR_NOT_FOUND) ||
             (strchr(request->uri, '?') != NULL))
    {
        status = "400 Bad Request";
    }
    else if (strcmp(request->uri, "/api/onboard") == (int32_t)SDK_ZERO)
    {
        /* A busy store produces no cached replacement and no stale JSON. */
        content_type = SDK_JSON_TYPE;
        ret = onboard_sdk_snapshot(&sdk.value);
        if (ret == 0)
        {
            sdk.metrics.heap_free_bytes = (uint32_t)heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
            sdk.metrics.heap_minimum_bytes =
                (uint32_t)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
            sdk.metrics.heap_largest_bytes =
                (uint32_t)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
            sdk.metrics.http_stack_free_bytes = (uint32_t)uxTaskGetStackHighWaterMark(NULL);
            ret = onboard_json_encode(&sdk.value, &sdk.metrics, sdk.json, ONBOARD_JSON_BYTES, &sdk.json_length);
        }
        if (ret == 0)
        {
            body = sdk.json;
            length = sdk.json_length;
        }
        else
        {
            status = (ret == BENCH_ERROR_BUSY) ? "503 Service Unavailable" : "500 Internal Server Error";
        }
    }
    else if (strcmp(request->uri, SDK_CAPTURE_URI) == (int32_t)SDK_ZERO)
    {
        /* Bound capture export to one batch and return a retryable status on concurrent overwrite. */
        ret = prv_capture_body(request, &length);
        if (ret == 0)
        {
            body = sdk.json;
            content_type = SDK_CAPTURE_TYPE;
        }
        else
        {
            length = SDK_ZERO;
            status = (ret == BENCH_ERROR_BUSY) ? "503 Service Unavailable" : "400 Bad Request";
        }
    }
    else if (strcmp(request->uri, "/") == (int32_t)SDK_ZERO)
    {
        /* Send the small page directly from its embedded text. */
        body = page_start;
        length = (uint32_t)(page_end - page_start) - SDK_ONE;
    }
    else if (strcmp(request->uri, SDK_DASHBOARD_URI) == (int32_t)SDK_ZERO)
    {
        /* Serve the small gzip asset to browsers and keep identity for other clients. */
        gzip = prv_accepts_gzip(request);
        body = (gzip == TRUE) ? gzip_start : script_start;
        length = (gzip == TRUE) ? (uint32_t)(gzip_end - gzip_start) : (uint32_t)(script_end - script_start) - SDK_ONE;
        content_type = SDK_SCRIPT_TYPE;
    }
    else
    {
        status = "404 Not Found";
    }
    /* Complete exactly one response even when the snapshot could not be copied. */
    ret = prv_response(request, status, body, length, content_type, gzip);
    /* The native callback uses nonzero control status to close even a successful response. */
    if (ret == 0)
    {
        ret = ESP_FAIL;
    }
    return ret;
}

/**
 * \brief Close parser errors with the same cache and connection policy.
 * \param[in,out] request: SDK-owned request.
 * \param[in] error: SDK parser or routing failure.
 * \return Native SDK close-control status after successful response, or the actual response error.
 */
static esp_err_t prv_error(httpd_req_t* request, httpd_err_code_t error)
{
    const void* status = "400 Bad Request";
    int32_t ret = 0;

    /* Preserve meaningful protocol failures without exposing internal details. */
    switch (error)
    {
        case HTTPD_404_NOT_FOUND:
            status = "404 Not Found";
            break;
        case HTTPD_405_METHOD_NOT_ALLOWED:
            status = "405 Method Not Allowed";
            break;
        case HTTPD_414_URI_TOO_LONG:
            status = "414 URI Too Long";
            break;
        case HTTPD_431_REQ_HDR_FIELDS_TOO_LARGE:
            status = "431 Request Header Fields Too Large";
            break;
        default:
            break;
    }
    /* One bounded error response is followed by SDK session destruction. */
    ret = prv_response(request, status, NULL, SDK_ZERO, SDK_HTML_TYPE, FALSE);
    /* The native callback uses nonzero control status to close even a successful response. */
    if (ret == 0)
    {
        ret = ESP_FAIL;
    }
    return ret;
}

/**
 * \brief           Stop HTTP from service context while retaining failed-stop resources.
 * \return          `0` when no SDK server remains; an SDK error otherwise.
 */
static int32_t prv_http_stop(void)
{
    int32_t ret = 0;

    /* Refuse new handlers before entering a potentially blocking SDK shutdown. */
    atomic_store_explicit(&sdk.accepting, SDK_ZERO, memory_order_release);
    if (sdk.server != NULL)
    {
        ret = httpd_stop(sdk.server);
    }

    /* Never reuse a possibly live task or context after an uncertain SDK stop. */
    if (ret == 0)
    {
        sdk.server = NULL;
        atomic_store_explicit(&sdk.expiry_pending, SDK_ZERO, memory_order_release);
    }
    else
    {
        sdk.failed = TRUE;
        sdk.last_error = ret;
        ESP_LOGW("bench_network", "HTTP stop failed; resources retained (%ld)", ret);
    }

    return ret;
}

/**
 * \brief           Create a bounded standard SDK server after a usable IPv4 address exists.
 * \return          `0` on success, the first SDK creation or registration error otherwise.
 */
static int32_t prv_http_start(void)
{
    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    httpd_uri_t page = {.uri = "/", .method = HTTP_GET, .handler = prv_request, .user_ctx = NULL};
    httpd_uri_t script = {.uri = SDK_DASHBOARD_URI, .method = HTTP_GET, .handler = prv_request, .user_ctx = NULL};
    httpd_uri_t snapshot = {.uri = "/api/onboard", .method = HTTP_GET, .handler = prv_request, .user_ctx = NULL};
    httpd_uri_t captures = {.uri = SDK_CAPTURE_URI, .method = HTTP_GET, .handler = prv_request, .user_ctx = NULL};
    uint32_t error = SDK_ZERO;
    int32_t ret = 0;

    /* Reuse the standard SDK server, with no application-owned task or heap context. */
    config.task_priority = SDK_HTTP_PRIORITY;
    config.core_id = SDK_HTTP_CORE;
    config.stack_size = SDK_HTTP_STACK_BYTES;
    config.server_port = SDK_HTTP_PORT;
    config.max_open_sockets = SDK_ONE;
    config.max_uri_handlers = SDK_HTTP_HANDLERS;
    config.max_resp_headers = SDK_HTTP_HEADERS;
    config.backlog_conn = SDK_HTTP_BACKLOG;
    config.max_req_hdr_len = SDK_HTTP_HEADER_LIMIT;
    config.max_uri_len = SDK_HTTP_URI_LIMIT;
    config.lru_purge_enable = FALSE;
    config.keep_alive_enable = FALSE;
    config.enable_so_linger = FALSE;
    config.recv_wait_timeout = SDK_HTTP_WAIT_SECONDS;
    config.send_wait_timeout = SDK_HTTP_WAIT_SECONDS;
    config.open_fn = prv_open;
    config.close_fn = prv_close;
    atomic_store_explicit(&sdk.accepting, SDK_ZERO, memory_order_release);
    /* Create the server and unwind this exact failed acquisition once. */
    if (ret == 0)
    {
        ret = httpd_start(&sdk.server, &config);
        if (ret != (int32_t)SDK_ZERO)
        {
            (void)prv_http_stop();
        }
    }

    /* Register the immutable page and unwind a failed registration. */
    if (ret == 0)
    {
        ret = httpd_register_uri_handler(sdk.server, &page);
        if (ret != (int32_t)SDK_ZERO)
        {
            (void)prv_http_stop();
        }
    }

    /* Register the embedded dashboard script with the same session owner. */
    if (ret == 0)
    {
        ret = httpd_register_uri_handler(sdk.server, &script);
        /* Unwind this registration failure without replacing its original error. */
        if (ret != (int32_t)SDK_ZERO)
        {
            (void)prv_http_stop();
        }
    }
    /* Register the existing JSON snapshot route. */
    if (ret == 0)
    {
        ret = httpd_register_uri_handler(sdk.server, &snapshot);
        /* Unwind this registration failure without replacing its original error. */
        if (ret != (int32_t)SDK_ZERO)
        {
            (void)prv_http_stop();
        }
    }

    /* Register the bounded capture route under the same server session limit. */
    if (ret == 0)
    {
        ret = httpd_register_uri_handler(sdk.server, &captures);
        if (ret != (int32_t)SDK_ZERO)
        {
            (void)prv_http_stop();
        }
    }

    /* Install a bounded hook for every actual SDK parser/routing error. */
    if (ret == 0)
    {
        for (error = SDK_ZERO; (ret == 0) && (error < (uint32_t)HTTPD_ERR_CODE_MAX); ++error)
        {
            ret = httpd_register_err_handler(sdk.server, (httpd_err_code_t)error, prv_error);
            /* Unwind this registration failure without replacing its original error. */
            if (ret != (int32_t)SDK_ZERO)
            {
                (void)prv_http_stop();
            }
        }
    }

    /* Admit requests only after every registration succeeded. */
    if (ret == 0)
    {
        atomic_store_explicit(&sdk.accepting, SDK_ONE, memory_order_release);
    }

    return ret;
}

#endif /* !defined(CONFIG_ONBOARD_CAPTURE_UDP_ONLY) */

/**
 * \brief Post only atomic normalized events from the SDK event-loop task.
 * \param[in] parameter: Unused callback argument.
 * \param[in] base: SDK event base.
 * \param[in] id: SDK event identifier.
 * \param[in] data: Borrowed SDK payload, never retained.
 */
static void prv_event(void* parameter, esp_event_base_t base, int32_t id, void* data)
{
#if defined(CONFIG_ONBOARD_WIFI_DIAGNOSTICS) /* Passive bench measurements only. */
    const wifi_event_sta_disconnected_t* disconnect = (const wifi_event_sta_disconnected_t*)data;
#endif /* defined(CONFIG_ONBOARD_WIFI_DIAGNOSTICS) */
    uint32_t event = SDK_ZERO;

    /* No callback controls Wi-Fi, HTTP, acquisition, or borrowed payload storage. */
    (void)parameter;
    (void)data;
#if defined(CONFIG_ONBOARD_WIFI_DIAGNOSTICS) /* Passive bench measurements only. */
    /* Preserve brief disassociations that could be hidden by coalesced link events. */
    if ((base == WIFI_EVENT) && (id == WIFI_EVENT_STA_DISCONNECTED) && (disconnect != NULL))
    {
        atomic_store_explicit(&sdk.diagnostic_reason, (uint32_t)disconnect->reason, memory_order_relaxed);
        (void)atomic_fetch_add_explicit(&sdk.diagnostic_disconnects, SDK_ONE, memory_order_release);
    }
#endif                                     /* defined(CONFIG_ONBOARD_WIFI_DIAGNOSTICS) */
#if defined(CONFIG_ONBOARD_WIFI_DIRECT_AP) /* A diagnostic AP owns a local interface, not a station lease. */
    if ((base == WIFI_EVENT) && (id == WIFI_EVENT_AP_START))
    {
        event = NET_LINK_UP;
    }
    else if ((base == WIFI_EVENT) && (id == WIFI_EVENT_AP_STOP))
    {
        event = NET_LINK_DOWN;
    }
#else  /* Production station obtains its address from the router. */
    if ((base == WIFI_EVENT) && ((id == WIFI_EVENT_STA_DISCONNECTED) || (id == WIFI_EVENT_STA_START)))
    {
        event = NET_LINK_DOWN;
    }
    else if ((base == IP_EVENT) && (id == IP_EVENT_STA_LOST_IP))
    {
        event = NET_LINK_DOWN;
    }
    else if ((base == IP_EVENT) && (id == IP_EVENT_STA_GOT_IP))
    {
        event = NET_LINK_UP;
    }
#endif /* defined(CONFIG_ONBOARD_WIFI_DIRECT_AP) */
    if (event != SDK_ZERO)
    {
        atomic_store_explicit(&sdk.mailbox, event, memory_order_release);
    }
}

/** \brief Stop admission and release recoverable SDK resources from the service task. */
static void prv_stop(void)
{
    int32_t result = (int32_t)SDK_ZERO;
    bool stopped = TRUE;

#if !defined(CONFIG_ONBOARD_CAPTURE_UDP_ONLY) /* Stop HTTP before releasing its borrowed SDK resources. */
    /* A failed or wedged HTTP stop preserves all borrowed storage and prevents unsafe teardown. */
    result = prv_http_stop();
    stopped = (result == (int32_t)SDK_ZERO);
#endif /* !defined(CONFIG_ONBOARD_CAPTURE_UDP_ONLY) */

    if (stopped == TRUE)
    {
        /* Unregister callbacks before stopping the driver or destroying its immutable mailbox binding. */
        if (sdk.ip_event != NULL)
        {
            result = esp_event_handler_instance_unregister(IP_EVENT, ESP_EVENT_ANY_ID, sdk.ip_event);
            if (result == (int32_t)SDK_ZERO)
            {
                sdk.ip_event = NULL;
            }
            else
            {
                stopped = FALSE;
            }
        }
        if (sdk.wifi_event != NULL)
        {
            result = esp_event_handler_instance_unregister(WIFI_EVENT, ESP_EVENT_ANY_ID, sdk.wifi_event);
            if (result == (int32_t)SDK_ZERO)
            {
                sdk.wifi_event = NULL;
            }
            else
            {
                stopped = FALSE;
            }
        }
    }

    /* Stop before deinitializing Wi-Fi; a failed teardown retains handles until reboot. */
    if ((stopped == TRUE) && (sdk.wifi_started == TRUE))
    {
        result = esp_wifi_stop();
        stopped = (result == (int32_t)SDK_ZERO);
        sdk.wifi_started = (stopped == FALSE);
    }
    if ((stopped == TRUE) && (sdk.wifi_initialized == TRUE))
    {
        result = esp_wifi_deinit();
        stopped = (result == (int32_t)SDK_ZERO);
        sdk.wifi_initialized = (stopped == FALSE);
    }

    /* Clear default netif driver handlers before freeing the SDK interface object. */
    if ((stopped == TRUE) && (sdk.driver_attached == TRUE))
    {
        result = esp_wifi_clear_default_wifi_driver_and_handlers(sdk.netif);
        stopped = (result == (int32_t)SDK_ZERO);
        sdk.driver_attached = (stopped == FALSE);
    }
    if ((stopped == TRUE) && (sdk.netif != NULL))
    {
        esp_netif_destroy(sdk.netif);
        sdk.netif = NULL;
    }
    if ((stopped == TRUE) && (sdk.event_loop_created == TRUE))
    {
        result = esp_event_loop_delete_default();
        stopped = (result == (int32_t)SDK_ZERO);
        sdk.event_loop_created = (stopped == FALSE);
    }

    /* Global NVS/lwIP initialization remains SDK-owned until reboot; never erase or recreate it here. */
    if (stopped == FALSE)
    {
        sdk.last_error = result;
        sdk.failed = TRUE;
    }
}

#if defined(CONFIG_ONBOARD_CAPTURE_TEST_OUTAGE) /* Dedicated bench verification build only. */
/**
 * \brief Disconnect the station once and defer recovery briefly without touching acquisition.
 * \param[in] now_us: Service monotonic time.
 * \param[in] events: Most recent normalized Wi-Fi event from the mailbox.
 */
static void prv_test_outage(uint64_t now_us, uint32_t events)
{
    int32_t result = (int32_t)SDK_ZERO;

    /* Record actual recovery when the station receives its address again. */
    if ((events == NET_LINK_UP) && (sdk.outage_waiting == TRUE))
    {
        sdk.outage_waiting = FALSE;
        ESP_LOGW("capture_test", "%s", "station has IPv4 again");
    }

    /* Schedule the interruption only after the PC confirms it holds a real capture cursor. */
    if ((sdk.online == TRUE) && (sdk.outage_done == FALSE) && (sdk.outage_due_us == SDK_ZERO) &&
        (atomic_load_explicit(&sdk.outage_armed, memory_order_acquire) == SDK_ONE))
    {
        sdk.outage_due_us = now_us + NET_TEST_DELAY_US;
    }

    /* Keep all link control inside the service owner and use its ordinary recovery path. */
    if ((sdk.online == TRUE) && (sdk.outage_due_us != SDK_ZERO) && (now_us >= sdk.outage_due_us) &&
        (sdk.outage_done == FALSE))
    {
        sdk.outage_done = TRUE;
        sdk.retry_us = now_us + NET_TEST_HOLD_US;
        result = esp_wifi_disconnect();
        if (result == (int32_t)SDK_ZERO)
        {
            sdk.outage_waiting = TRUE;
            ESP_LOGW("capture_test", "%s", "station disconnect requested");
        }
        else
        {
            ESP_LOGW("capture_test", "station disconnect failed: %" PRId32, result);
        }
    }
}
#endif /* defined(CONFIG_ONBOARD_CAPTURE_TEST_OUTAGE) */

#if defined(CONFIG_ONBOARD_WIFI_DIAGNOSTICS) /* Passive bench measurements only. */
/**
 * \brief Observe station association, receive strength, and modem sleep outside acquisition.
 * \param[in] now_us: Service monotonic time.
 */
static void prv_station_diagnostics(uint64_t now_us)
{
    wifi_ap_record_t record = {.rssi = (int8_t)SDK_ZERO};
    wifi_ps_type_t power_save = WIFI_PS_NONE;
    uint32_t disconnects = SDK_ZERO;
    uint32_t reason = SDK_ZERO;
    int32_t result = (int32_t)SDK_ZERO;
    int32_t power_save_result = (int32_t)SDK_ZERO;

    /* Take one bounded observation per second, including when association is absent. */
    if (now_us >= sdk.diagnostic_next_us)
    {
        sdk.diagnostic_next_us = now_us + NET_DIAGNOSTIC_PERIOD_US;
        result = esp_wifi_sta_get_ap_info(&record);
        power_save_result = esp_wifi_get_ps(&power_save);
        disconnects = atomic_load_explicit(&sdk.diagnostic_disconnects, memory_order_acquire);
        reason = atomic_load_explicit(&sdk.diagnostic_reason, memory_order_relaxed);
        ESP_LOGW("station_diag",
                 "time_us=%" PRIu64 " result=%" PRId32 " rssi=%" PRId32 " channel=%" PRIu32 " disconnects=%" PRIu32
                 " reason=%" PRIu32 " ipv4=%" PRIu32 " ps_result=%" PRId32 " ps_mode=%" PRIu32,
                 now_us, result, (int32_t)record.rssi, (uint32_t)record.primary, disconnects, reason,
                 (sdk.online == TRUE) ? SDK_ONE : SDK_ZERO, power_save_result, (uint32_t)power_save);
#if defined(CONFIG_ONBOARD_TCP_TRACE) /* Report trace coverage independently of HTTP. */
        onboard_tcp_trace_health();
#endif /* defined(CONFIG_ONBOARD_TCP_TRACE) */
    }
}
#endif /* defined(CONFIG_ONBOARD_WIFI_DIAGNOSTICS) */

/******************************************************************************/
/*                        PUBLIC FUNCTION DEFINITIONS                         */
/******************************************************************************/

/**
 * \brief Initialize the inventoried SDK network resources once on the service.
 * \return `0` on success, original SDK error otherwise; acquisition remains independent.
 */
int32_t onboard_network_start(void)
{
    wifi_init_config_t wifi_init = WIFI_INIT_CONFIG_DEFAULT();
#if defined(CONFIG_ONBOARD_WIFI_DIRECT_AP) /* Use a separate subnet with standard AP DHCP. */
    esp_netif_config_t interface_config = ESP_NETIF_DEFAULT_WIFI_AP();
#else  /* Use the production station netif. */
    esp_netif_config_t interface_config = ESP_NETIF_DEFAULT_WIFI_STA();
#endif /* defined(CONFIG_ONBOARD_WIFI_DIRECT_AP) */
    int32_t ret = 0;
#if defined(CONFIG_ONBOARD_WIFI_DIRECT_AP) /* Do not advertise a client default route. */
    uint8_t offer_router = SDK_ZERO;
#endif /* defined(CONFIG_ONBOARD_WIFI_DIRECT_AP) */

    /* Reserve the adapter once; it is never rebuilt after partial failure in this boot. */
    if (sdk.reserved == TRUE)
    {
        ret = BENCH_ERROR_STATE;
        /* Preserve the detected error while releasing owned startup resources once. */
        sdk.last_error = ret;
        prv_stop();
    }

    /* Prepare pure static storage before any callback registration or SDK task creation. */
    if (ret == 0)
    {
        sdk.reserved = TRUE;
#if !defined(CONFIG_ONBOARD_CAPTURE_UDP_ONLY) /* Prepare state shared only with the HTTP task. */
        atomic_init(&sdk.accepting, SDK_ZERO);
        atomic_init(&sdk.expiry_pending, SDK_ZERO);
#endif                                       /* !defined(CONFIG_ONBOARD_CAPTURE_UDP_ONLY) */
#if defined(CONFIG_ONBOARD_WIFI_DIAGNOSTICS) /* Passive bench measurements only. */
        atomic_init(&sdk.diagnostic_disconnects, SDK_ZERO);
        atomic_init(&sdk.diagnostic_reason, SDK_ZERO);
#endif                                          /* defined(CONFIG_ONBOARD_WIFI_DIAGNOSTICS) */
#if defined(CONFIG_ONBOARD_CAPTURE_TEST_OUTAGE) /* Dedicated bench verification build only. */
        atomic_init(&sdk.outage_armed, SDK_ZERO);
#endif /* defined(CONFIG_ONBOARD_CAPTURE_TEST_OUTAGE) */
        atomic_init(&sdk.mailbox, SDK_ZERO);
    }

    /* An intentionally blank local configuration leaves diagnostics unavailable without printing credentials. */
    if ((ret == 0) && (sizeof(CONFIG_ONBOARD_WIFI_SSID) == SDK_ONE))
    {
        ret = BENCH_ERROR_ARGUMENT;
        /* Preserve the detected error while releasing owned startup resources once. */
        sdk.last_error = ret;
        prv_stop();
    }

    /* Never erase persisted NVS automatically if SDK initialization reports an incompatibility or full storage. */
    if (ret == 0)
    {
        ret = nvs_flash_init();
        /* Unwind this failed SDK step without replacing its original return code. */
        if (ret != (int32_t)SDK_ZERO)
        {
            sdk.last_error = ret;
            prv_stop();
        }
    }
    if (ret == 0)
    {
        ret = esp_netif_init();
        /* Unwind this failed SDK step without replacing its original return code. */
        if (ret != (int32_t)SDK_ZERO)
        {
            sdk.last_error = ret;
            prv_stop();
        }
    }
    if (ret == 0)
    {
        ret = esp_event_loop_create_default();
        sdk.event_loop_created = (ret == (int32_t)SDK_ZERO);
        /* Unwind this failed SDK step without replacing its original return code. */
        if (ret != (int32_t)SDK_ZERO)
        {
            sdk.last_error = ret;
            prv_stop();
        }
    }

    /* Build the selected SDK interface with recoverable creation and cleanup. */
    if (ret == 0)
    {
        sdk.netif = esp_netif_new(&interface_config);
        if (sdk.netif == NULL)
        {
            ret = ESP_ERR_NO_MEM;
        }
        /* Unwind this failed SDK step without replacing its original return code. */
        if (ret != (int32_t)SDK_ZERO)
        {
            sdk.last_error = ret;
            prv_stop();
        }
    }
    if (ret == 0)
    {
#if defined(CONFIG_ONBOARD_WIFI_DIRECT_AP) /* Diagnostic access point driver. */
        ret = esp_netif_attach_wifi_ap(sdk.netif);
#else  /* Production station driver. */
        ret = esp_netif_attach_wifi_station(sdk.netif);
#endif /* defined(CONFIG_ONBOARD_WIFI_DIRECT_AP) */
        sdk.driver_attached = (ret == (int32_t)SDK_ZERO);
        /* Unwind this failed SDK step without replacing its original return code. */
        if (ret != (int32_t)SDK_ZERO)
        {
            sdk.last_error = ret;
            prv_stop();
        }
    }
    if (ret == 0)
    {
#if defined(CONFIG_ONBOARD_WIFI_DIRECT_AP) /* Diagnostic access point lifecycle. */
        ret = esp_wifi_set_default_wifi_ap_handlers();
#else  /* Production station lifecycle. */
        ret = esp_wifi_set_default_wifi_sta_handlers();
#endif /* defined(CONFIG_ONBOARD_WIFI_DIRECT_AP) */
        /* Unwind this failed SDK step without replacing its original return code. */
        if (ret != (int32_t)SDK_ZERO)
        {
            sdk.last_error = ret;
            prv_stop();
        }
    }

#if defined(CONFIG_ONBOARD_WIFI_DIRECT_AP) /* Retain Ethernet as the client Internet path. */
    /* Set the pinned SDK DHCP router-off flag before starting the AP interface. */
    if (ret == 0)
    {
        ret = esp_netif_dhcps_option(sdk.netif, ESP_NETIF_OP_SET, ESP_NETIF_ROUTER_SOLICITATION_ADDRESS, &offer_router,
                                     sizeof(offer_router));
        if (ret != (int32_t)SDK_ZERO)
        {
            sdk.last_error = ret;
            prv_stop();
        }
    }
#endif /* defined(CONFIG_ONBOARD_WIFI_DIRECT_AP) */

    /* SDK internal allocations are covered by D-09; Wi-Fi credentials are held only in RAM by the driver. */
    if (ret == 0)
    {
        /* SDK Wi-Fi INFO messages may include station identity; keep them below the credential log boundary. */
        esp_log_level_set("wifi", ESP_LOG_WARN);
        ret = esp_wifi_init(&wifi_init);
        sdk.wifi_initialized = (ret == (int32_t)SDK_ZERO);
        /* Unwind this failed SDK step without replacing its original return code. */
        if (ret != (int32_t)SDK_ZERO)
        {
            sdk.last_error = ret;
            prv_stop();
        }
    }
#if !defined(CONFIG_ONBOARD_WIFI_DIRECT_AP) /* Modem power saving is a station setting. */
    /* Keep station reception awake for the accepted powered-bench latency experiment. */
    if (ret == 0)
    {
        ret = esp_wifi_set_ps(WIFI_PS_NONE);
        /* Unwind this failed SDK step without replacing its original return code. */
        if (ret != (int32_t)SDK_ZERO)
        {
            sdk.last_error = ret;
            prv_stop();
        }
    }
#endif /* !defined(CONFIG_ONBOARD_WIFI_DIRECT_AP) */
    if (ret == 0)
    {
        ret = esp_wifi_set_storage(WIFI_STORAGE_RAM);
        /* Unwind this failed SDK step without replacing its original return code. */
        if (ret != (int32_t)SDK_ZERO)
        {
            sdk.last_error = ret;
            prv_stop();
        }
    }
    if (ret == 0)
    {
#if defined(CONFIG_ONBOARD_WIFI_DIRECT_AP) /* Do not associate with the home router. */
        ret = esp_wifi_set_mode(WIFI_MODE_AP);
#else  /* Retain the normal station mode. */
        ret = esp_wifi_set_mode(WIFI_MODE_STA);
#endif /* defined(CONFIG_ONBOARD_WIFI_DIRECT_AP) */
        /* Unwind this failed SDK step without replacing its original return code. */
        if (ret != (int32_t)SDK_ZERO)
        {
            sdk.last_error = ret;
            prv_stop();
        }
    }
    if (ret == 0)
    {
#if defined(CONFIG_ONBOARD_WIFI_DIRECT_AP) /* Use a private WPA2 password and one client. */
        (void)memcpy(wifi_settings.ap.ssid, CONFIG_ONBOARD_WIFI_SSID, sizeof(CONFIG_ONBOARD_WIFI_SSID) - SDK_ONE);
        (void)memcpy(wifi_settings.ap.password, CONFIG_ONBOARD_WIFI_PASSWORD,
                     sizeof(CONFIG_ONBOARD_WIFI_PASSWORD) - SDK_ONE);
        wifi_settings.ap.ssid_len = (uint8_t)(sizeof(CONFIG_ONBOARD_WIFI_SSID) - SDK_ONE);
        wifi_settings.ap.channel = NET_AP_CHANNEL;
        wifi_settings.ap.authmode = WIFI_AUTH_WPA2_PSK;
        wifi_settings.ap.pairwise_cipher = WIFI_CIPHER_TYPE_CCMP;
        wifi_settings.ap.max_connection = NET_AP_CLIENTS;
        ret = esp_wifi_set_config(WIFI_IF_AP, &wifi_settings);
#else  /* Keep the normal station configuration. */
        (void)memcpy(wifi_settings.sta.ssid, CONFIG_ONBOARD_WIFI_SSID, sizeof(CONFIG_ONBOARD_WIFI_SSID) - SDK_ONE);
        (void)memcpy(wifi_settings.sta.password, CONFIG_ONBOARD_WIFI_PASSWORD,
                     sizeof(CONFIG_ONBOARD_WIFI_PASSWORD) - SDK_ONE);
        ret = esp_wifi_set_config(WIFI_IF_STA, &wifi_settings);
#endif /* defined(CONFIG_ONBOARD_WIFI_DIRECT_AP) */
        (void)memset(&wifi_settings, SDK_ZERO, sizeof(wifi_settings));
        /* Unwind this failed SDK step without replacing its original return code. */
        if (ret != (int32_t)SDK_ZERO)
        {
            sdk.last_error = ret;
            prv_stop();
        }
    }

    /* Both registrations share the same default event loop, giving the mailbox exactly one producer task. */
    if (ret == 0)
    {
        ret = esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID, prv_event, NULL, &sdk.wifi_event);
        /* Unwind this failed SDK step without replacing its original return code. */
        if (ret != (int32_t)SDK_ZERO)
        {
            sdk.last_error = ret;
            prv_stop();
        }
    }
    if (ret == 0)
    {
        ret = esp_event_handler_instance_register(IP_EVENT, ESP_EVENT_ANY_ID, prv_event, NULL, &sdk.ip_event);
        /* Unwind this failed SDK step without replacing its original return code. */
        if (ret != (int32_t)SDK_ZERO)
        {
            sdk.last_error = ret;
            prv_stop();
        }
    }
    if (ret == 0)
    {
        ret = esp_wifi_start();
        sdk.wifi_started = (ret == (int32_t)SDK_ZERO);
        /* Unwind this failed SDK step without replacing its original return code. */
        if (ret != (int32_t)SDK_ZERO)
        {
            sdk.last_error = ret;
            prv_stop();
        }
    }

    return ret;
}

/** \brief Advance network lifecycle, capture transport and any HTTP deadline check. */
void onboard_network_tick(void)
{
#if !defined(CONFIG_ONBOARD_WIFI_DIRECT_AP) /* Only station operations use a reconnect clock. */
    uint64_t now_us = (uint64_t)esp_timer_get_time();
#endif /* !defined(CONFIG_ONBOARD_WIFI_DIRECT_AP) */
    uint32_t events = atomic_exchange_explicit(&sdk.mailbox, SDK_ZERO, memory_order_acquire);
#if !defined(CONFIG_ONBOARD_WIFI_DIRECT_AP) ||                                                                         \
    !defined(CONFIG_ONBOARD_CAPTURE_UDP_ONLY) /* Station or HTTP SDK status. */
    int32_t result = (int32_t)SDK_ZERO;
#endif /* !defined(CONFIG_ONBOARD_WIFI_DIRECT_AP) || !defined(CONFIG_ONBOARD_CAPTURE_UDP_ONLY) */

    /* Consume the latest ordered SDK link state; coalesced older events cannot hide a new IPv4 address. */
    if ((sdk.wifi_started == TRUE) && (sdk.failed == FALSE))
    {
        if (events == NET_LINK_DOWN)
        {
            sdk.online = FALSE;
            sdk.connecting = FALSE;
#if !defined(CONFIG_ONBOARD_CAPTURE_UDP_ONLY) /* Close the optional listener after link loss. */
            result = prv_http_stop();
            if (result != (int32_t)SDK_ZERO)
            {
                sdk.failed = TRUE;
                sdk.last_error = result;
            }
#endif /* !defined(CONFIG_ONBOARD_CAPTURE_UDP_ONLY) */
        }
        else if (events == NET_LINK_UP)
        {
            sdk.online = TRUE;
            sdk.connecting = FALSE;
        }
#if defined(CONFIG_ONBOARD_CAPTURE_TEST_OUTAGE) /* Dedicated bench verification build only. */
        prv_test_outage(now_us, events);
#endif                                      /* defined(CONFIG_ONBOARD_CAPTURE_TEST_OUTAGE) */
#if !defined(CONFIG_ONBOARD_WIFI_DIRECT_AP) /* Direct AP does not associate with another AP. */
        /* Reconnection has a fixed one-second admission spacing with no catch-up. */
        if ((sdk.online == FALSE) && (sdk.connecting == FALSE) && (sdk.failed == FALSE) && (now_us >= sdk.retry_us))
        {
            sdk.retry_us = now_us + NET_RETRY_US;
            result = esp_wifi_connect();
            sdk.connecting = (result == (int32_t)SDK_ZERO) ? TRUE : FALSE;
        }
#endif                                        /* !defined(CONFIG_ONBOARD_WIFI_DIRECT_AP) */
#if !defined(CONFIG_ONBOARD_CAPTURE_UDP_ONLY) /* Maintain the optional HTTP server. */
        /* Server creation failures fail closed rather than recreate SDK objects in a loop. */
        if ((sdk.online == TRUE) && (sdk.server == NULL) && (sdk.failed == FALSE))
        {
            result = prv_http_start();
            if (result != (int32_t)SDK_ZERO)
            {
                sdk.last_error = result;
                sdk.failed = TRUE;
            }
        }
        prv_pump_expiry();
#endif                                /* !defined(CONFIG_ONBOARD_CAPTURE_UDP_ONLY) */
#if defined(CONFIG_ONBOARD_TCP_TRACE) /* Drain trace records outside the driver and lwIP. */
        onboard_tcp_trace_drain();
#endif                                       /* defined(CONFIG_ONBOARD_TCP_TRACE) */
#if defined(CONFIG_ONBOARD_WIFI_DIAGNOSTICS) /* Passive bench measurements only. */
        prv_station_diagnostics(now_us);
#endif /* defined(CONFIG_ONBOARD_WIFI_DIAGNOSTICS) */
    }
    /* Advance a bounded independent export on the service core. */
    onboard_stream_tick((sdk.wifi_started == TRUE) && (sdk.online == TRUE) && (sdk.failed == FALSE));
}

/**
 * \brief Report HTTP close observations or zero when HTTP is disabled.
 * \param[out] metrics: Service-owned metrics; only the appended close fields are changed.
 */
void onboard_network_metrics(onboard_metrics_t* metrics)
{
#if !defined(CONFIG_ONBOARD_CAPTURE_UDP_ONLY) /* Read optional HTTP observations. */
    /* The service receives independent atomic integers, never socket or HTTP context access. */
    onboard_close_read(&sdk.close_metrics, metrics);
#else  /* Keep the established UART resource record schema. */
    /* A profile without the HTTP task has no close observations. */
    if (metrics != NULL)
    {
        metrics->close_last_us = SDK_ZERO;
        metrics->close_maximum_us = SDK_ZERO;
        metrics->close_errors = SDK_ZERO;
    }
#endif /* !defined(CONFIG_ONBOARD_CAPTURE_UDP_ONLY) */
}

