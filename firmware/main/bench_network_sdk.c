/**
 * \file            bench_network_sdk.c
 * \brief           ESP-IDF station lifecycle and one-session HTTP diagnostics.
 */

/******************************************************************************/
/*                                  INCLUDES                                  */
/******************************************************************************/

#include "bench_network_sdk.h"

#include <errno.h>
#include <limits.h>
#include <stddef.h>
#include <string.h>
#include <unistd.h>

#include "bench_http.h"
#include "bench_network_deadline.h"
#include "esp_event.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "esp_wifi_default.h"
#include "lwip/sockets.h"
#include "nvs_flash.h"
#include "sdkconfig.h"

/******************************************************************************/
/*                              PRIVATE DEFINES                               */
/******************************************************************************/

/* ---------------------------- RESOURCE DEFINES ---------------------------- */

#define SDK_ZERO UINT32_C(0)                  /* Empty count, index or socket option result. */
#define SDK_ONE UINT32_C(1)                   /* Single client or one bounded increment. */
#define SDK_INVALID_FD INT32_C(-1)            /* No socket is assigned to the static session slot. */
#define SDK_HTTP_PORT UINT16_C(80)            /* Local diagnostics TCP port. */
#define SDK_HTTP_HANDLERS UINT16_C(2)         /* Only page and snapshot routes are registered. */
#define SDK_HTTP_HEADERS UINT16_C(2)          /* Cache-Control and Connection response fields. */
#define SDK_HTTP_HEADER_LIMIT UINT32_C(512)   /* SDK parser request-header capacity. */
#define SDK_HTTP_URI_LIMIT UINT32_C(64)       /* SDK parser accepted URI capacity. */
#define SDK_HTTP_STACK_BYTES UINT32_C(4096)   /* SDK-owned HTTP task stack budget in internal RAM. */
#define SDK_HTTP_PRIORITY UINT32_C(4)         /* Below service and acquisition priorities. */
#define SDK_HTTP_CORE INT32_C(0)              /* Keep network work off the acquisition core. */
#define SDK_HTTP_WAIT_SECONDS UINT16_C(1)     /* Coarse SDK fallback; overrides enforce the session budget. */
#define SDK_HTTP_INTERNAL_SOCKETS UINT32_C(3) /* SDK control and listener socket allowance. */
#define SDK_SSID_BYTES UINT32_C(32)           /* Maximum station SSID byte length. */
#define SDK_PASSWORD_BYTES UINT32_C(64)       /* Maximum SDK password array capacity. */
#define SDK_ABI_BYTES UINT32_C(4)             /* ESP32 SDK native integer and size width. */
#define SDK_BYTE_BITS UINT32_C(8)             /* Wire and SDK byte width required by this adapter. */
#define SDK_ATOMIC_ALWAYS UINT32_C(2)         /* C11 atomic operations are always lock-free. */

_Static_assert(sizeof(int) == SDK_ABI_BYTES, "The SDK callbacks require 32-bit native integers");
_Static_assert(sizeof(size_t) == SDK_ABI_BYTES, "The SDK socket callback length must fit uint32_t");
_Static_assert(INT_MAX == INT32_MAX, "The SDK callback result must match int32_t");
_Static_assert(CHAR_BIT == SDK_BYTE_BITS, "The adapter requires eight-bit bytes");
_Static_assert((ATOMIC_INT_LOCK_FREE == SDK_ATOMIC_ALWAYS) && (ATOMIC_LONG_LOCK_FREE == SDK_ATOMIC_ALWAYS),
               "Both native 32-bit integer atomic types must be lock-free");
_Static_assert(_Alignof(bench_atomic_word_t) >= SDK_ABI_BYTES, "Atomic coordination requires natural word alignment");
_Static_assert(CONFIG_LWIP_MAX_SOCKETS >= (SDK_ONE + SDK_HTTP_INTERNAL_SOCKETS),
               "The SDK server requires one application and three internal sockets");
_Static_assert(sizeof(CONFIG_BENCH_WIFI_SSID) <= (SDK_SSID_BYTES + SDK_ONE), "The configured SSID is too long");
_Static_assert(sizeof(CONFIG_BENCH_WIFI_PASSWORD) <= (SDK_PASSWORD_BYTES + SDK_ONE),
               "The configured password is too long");

/******************************************************************************/
/*                               PRIVATE TYPES                                */
/******************************************************************************/

/**
 * \brief           Static service resources; socket fields belong exclusively to HTTP callbacks.
 */
typedef struct bench_network_sdk
{
    bench_network_t network;                 /*!< Service-owned station state and atomic event mailbox. */
    bench_http_t http;                       /*!< HTTP-task-owned buffers and counters. */
    bench_app_t* app;                        /*!< Immutable acquisition binding after startup. */
    esp_netif_t* station;                    /*!< SDK-owned station interface, service lifecycle only. */
    httpd_handle_t server;                   /*!< SDK server handle owned by the service. */
    esp_event_handler_instance_t wifi_event; /*!< Application station handler registration. */
    esp_event_handler_instance_t ip_event;   /*!< Application IPv4 handler registration. */
    bench_atomic_word_t accepting;           /*!< Service closes request admission before server shutdown. */
    bench_atomic_word_t expiry_pending;      /*!< At most one service-requested HTTP expiry callback. */
    int64_t session_deadline_us;             /*!< HTTP-only absolute session deadline, never extended. */
    int32_t session_fd;                      /*!< HTTP-only single static socket slot. */
    int32_t last_error;                      /*!< First unrecovered service lifecycle error. */
    uint32_t expiry_queue_failures;          /*!< Saturating service-owned control enqueue failures. */
    uint8_t announced_ipv4[BENCH_NETWORK_IPV4_TEXT_BYTES]; /*!< Last service-announced IP address. */
    uint8_t previous_ipv4[BENCH_NETWORK_IPV4_TEXT_BYTES];  /*!< Service-owned address scratch before a state step. */
    bool simulated;                                        /*!< Immutable source identity. */
    bool reserved;                                         /*!< One-shot adapter storage has been reserved. */
    bool event_loop_created;                               /*!< This adapter created the default event loop. */
    bool wifi_initialized;                                 /*!< Wi-Fi SDK state requires deinitialization. */
    bool wifi_started;                                     /*!< Station driver requires stop before deinitialization. */
    bool driver_attached;                                  /*!< Station driver attachment requires clearing. */
    bool connecting;                                       /*!< At most one outstanding SDK connection request. */
    bool failed; /*!< Stop failure prevents further object creation or reuse. */
} bench_network_sdk_t;

/******************************************************************************/
/*                        PRIVATE FUNCTION PROTOTYPES                         */
/******************************************************************************/

static int32_t prv_socket_budget(int32_t socket_fd, int32_t option);
static int prv_receive(httpd_handle_t server, int socket_fd, char* bytes, size_t length, int flags);
static int prv_send(httpd_handle_t server, int socket_fd, const char* bytes, size_t length, int flags);
static esp_err_t prv_open(httpd_handle_t server, int socket_fd);
static void prv_close(httpd_handle_t server, int socket_fd);
static void prv_expire(void* context);
static void prv_pump_expiry(void);
static void prv_reject(void);
static int32_t prv_response(httpd_req_t* request, uint32_t status, const void* body, uint32_t length, bool json);
static esp_err_t prv_error(httpd_req_t* request, httpd_err_code_t error);
static esp_err_t prv_request(httpd_req_t* request);
static int32_t prv_http_stop(void);
static int32_t prv_http_start(void);
static void prv_event(void* context, esp_event_base_t base, int32_t id, void* data);
static void prv_unavailable(uint64_t now_us);

/******************************************************************************/
/*                             PRIVATE VARIABLES                              */
/******************************************************************************/

/** \brief All application-owned network state remains reserved for this boot. */
static bench_network_sdk_t sdk = {.session_fd = SDK_INVALID_FD};
/** \brief Static credential staging buffer, wiped immediately after the synchronous SDK configuration call. */
static wifi_config_t station_config = {.sta = {.ssid = {SDK_ZERO}, .password = {SDK_ZERO}}};
/** \brief Callback-only normalized event scratch, owned by the single default event loop task. */
static bench_network_event_t callback_event = {.type = BENCH_NETWORK_EVENT_LOST_IPV4};
/** \brief Immutable service-local failure notification with no borrowed SDK pointers. */
static const bench_network_event_t unavailable_event = {.type = BENCH_NETWORK_EVENT_LOST_IPV4};
/** \brief Linker-provided flash asset; symbol spelling is the mandatory ESP-IDF embed ABI. */
extern const uint8_t page_start[] __asm__("_binary_index_html_start");
/** \brief End includes the SDK-added text terminator; no RAM copy is made. */
extern const uint8_t page_end[] __asm__("_binary_index_html_end");

/******************************************************************************/
/*                       PRIVATE FUNCTION DEFINITIONS                         */
/******************************************************************************/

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
    int32_t ret = 0;

    /* Bind every partial operation to the sole static session slot. */
    if (socket_fd != sdk.session_fd)
    {
        ret = HTTPD_SOCK_ERR_INVALID;
    }

    /* Never grant a fresh full timeout after partial progress. */
    if ((ret == 0) &&
        (bench_network_deadline_remaining(sdk.session_deadline_us, now_us, &remaining_us) != (int32_t)SDK_ZERO))
    {
        ret = HTTPD_SOCK_ERR_TIMEOUT;
    }

    /* The admitted positive subsecond duration cannot select an infinite socket timeout. */
    if (ret == 0)
    {
        timeout.tv_usec = remaining_us;
        if (setsockopt(socket_fd, SOL_SOCKET, option, &timeout, sizeof(timeout)) != (int32_t)SDK_ZERO)
        {
            ret = HTTPD_SOCK_ERR_FAIL;
        }
    }

    /* Wake any blocked peer operation; the SDK remains responsible for the final close. */
    if (ret != 0)
    {
        (void)shutdown(socket_fd, SHUT_RDWR);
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
    /* Never attach application static memory to SDK-freed session context fields. */
    (void)server;
    if (sdk.session_fd == socket_fd)
    {
        sdk.session_fd = SDK_INVALID_FD;
        sdk.session_deadline_us = SDK_ZERO;
    }
    (void)close(socket_fd);
}

/**
 * \brief           Expire a silent session from the sole HTTP owner task.
 * \param[in]       context: Unused; no descriptor or old server handle is captured.
 */
static void prv_expire(void* context)
{
    uint32_t remaining_us = SDK_ZERO;

    /* Inspect the current socket generation only on its owner; shutdown cannot target a captured reused fd. */
    (void)context;
    if ((sdk.session_fd != SDK_INVALID_FD) &&
        (bench_network_deadline_remaining(sdk.session_deadline_us, esp_timer_get_time(), &remaining_us) !=
         (int32_t)SDK_ZERO))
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

/** \brief Increment the HTTP-only rejection counter without overflow. */
static void prv_reject(void)
{
    /* Only the SDK HTTP task calls request and parser error handlers. */
    if (sdk.http.counters.reject < UINT32_MAX)
    {
        ++sdk.http.counters.reject;
    }
}

/**
 * \brief           Send exactly one bounded body and require connection closure.
 * \param[in,out]   request: SDK request valid in its HTTP task.
 * \param[in]       status: Contract response status.
 * \param[in]       body: Flash or static body; `NULL` selects a fixed short error body.
 * \param[in]       length: Exact body size without terminator.
 * \param[in]       json: Whether the successful body is JSON.
 * \return          SDK failure to close this connection after the complete response.
 */
static int32_t prv_response(httpd_req_t* request, uint32_t status, const void* body, uint32_t length, bool json)
{
    const uint8_t* bytes = (const uint8_t*)body;
    int32_t ret = 0;

    /* Set a constant status string; SDK APIs synchronously consume all headers and body. */
    switch (status)
    {
        case BENCH_HTTP_STATUS_OK:
            ret = httpd_resp_set_status(request, "200 OK");
            break;
        case BENCH_HTTP_STATUS_NOT_FOUND:
            ret = httpd_resp_set_status(request, "404 Not Found");
            break;
        case BENCH_HTTP_STATUS_METHOD:
            ret = httpd_resp_set_status(request, "405 Method Not Allowed");
            break;
        case BENCH_HTTP_STATUS_URI_TOO_LONG:
            ret = httpd_resp_set_status(request, "414 URI Too Long");
            break;
        case BENCH_HTTP_STATUS_HEADERS_TOO_LONG:
            ret = httpd_resp_set_status(request, "431 Request Header Fields Too Large");
            break;
        case BENCH_HTTP_STATUS_INTERNAL:
            ret = httpd_resp_set_status(request, "500 Internal Server Error");
            break;
        case BENCH_HTTP_STATUS_UNAVAILABLE:
            ret = httpd_resp_set_status(request, "503 Service Unavailable");
            break;
        default:
            ret = httpd_resp_set_status(request, "400 Bad Request");
            break;
    }

    /* Prohibit caches and persistent connections on every status. */
    if (ret == 0)
    {
        ret = httpd_resp_set_hdr(request, "Cache-Control", "no-store");
    }
    if (ret == 0)
    {
        ret = httpd_resp_set_hdr(request, "Connection", "close");
    }

    /* All errors use the same immutable short body without formatting request data. */
    if ((ret == 0) && (bytes == NULL))
    {
        bytes = (const uint8_t*)"Request rejected\n";
        length = (uint32_t)(sizeof("Request rejected\n") - SDK_ONE);
        ret = httpd_resp_set_type(request, "text/plain; charset=utf-8");
    }
    else if (ret == 0)
    {
        ret = httpd_resp_set_type(request, (json == TRUE) ? "application/json" : "text/html; charset=utf-8");
    }

    /* The non-chunked SDK send emits the exact Content-Length from the explicit byte count. */
    if (ret == 0)
    {
        ret = httpd_resp_send(request, (const char*)bytes, length);
    }

    /* SDK convention: a handler failure forces close, including after a successful response. */
    if (ret == 0)
    {
        ret = ESP_FAIL;
    }

    return ret;
}

/**
 * \brief           Convert actual SDK parser failures into bounded contract errors.
 * \param[in,out]   request: Partially parsed SDK request; URI fields must not be inspected.
 * \param[in]       error: Actual parser or routing failure.
 * \return          Failure instructing the SDK to close this connection.
 */
static esp_err_t prv_error(httpd_req_t* request, httpd_err_code_t error)
{
    uint32_t status = BENCH_HTTP_STATUS_BAD_REQUEST;
    int32_t ret = 0;

    /* Use the parser's real overflow classification, never a fabricated header byte count. */
    switch (error)
    {
        case HTTPD_404_NOT_FOUND:
            status = BENCH_HTTP_STATUS_NOT_FOUND;
            break;
        case HTTPD_405_METHOD_NOT_ALLOWED:
            status = BENCH_HTTP_STATUS_METHOD;
            break;
        case HTTPD_414_URI_TOO_LONG:
            status = BENCH_HTTP_STATUS_URI_TOO_LONG;
            break;
        case HTTPD_431_REQ_HDR_FIELDS_TOO_LARGE:
            status = BENCH_HTTP_STATUS_HEADERS_TOO_LONG;
            break;
        case HTTPD_500_INTERNAL_SERVER_ERROR:
            status = BENCH_HTTP_STATUS_INTERNAL;
            break;
        default:
            status = BENCH_HTTP_STATUS_BAD_REQUEST;
            break;
    }

    /* Keep HTTP counters in their single owner task, including failures before route dispatch. */
    prv_reject();
    ret = prv_response(request, status, NULL, SDK_ZERO, FALSE);

    return ret;
}

/**
 * \brief           Serve the flash page or a single coherent snapshot from the HTTP task.
 * \param[in,out]   request: SDK-parsed request for one of the two GET routes.
 * \return          Failure instructing the SDK to close the connection after its response.
 */
static esp_err_t prv_request(httpd_req_t* request)
{
    uint32_t status = BENCH_HTTP_STATUS_OK;
    uint32_t length = SDK_ZERO;
    int32_t header_result = ESP_ERR_NOT_FOUND;
    int32_t ret = 0;

    /* Admission can close while the service waits for the SDK server to stop. */
    if (atomic_load_explicit(&sdk.accepting, memory_order_acquire) == SDK_ZERO)
    {
        status = BENCH_HTTP_STATUS_UNAVAILABLE;
    }

    /* Read header presence rather than confusing an empty value with absence. */
    if ((ret == 0) && (status == BENCH_HTTP_STATUS_OK))
    {
        header_result =
            httpd_req_get_hdr_value_str(request, "Transfer-Encoding", (char*)sdk.http.request_bytes, SDK_ONE);
        if ((request->content_len > SDK_ZERO) || (header_result != ESP_ERR_NOT_FOUND))
        {
            status = BENCH_HTTP_STATUS_BAD_REQUEST;
        }
    }

    /* SDK matching strips query text; the application contract accepts only the literal two URIs. */
    if ((ret == 0) && (status == BENCH_HTTP_STATUS_OK) && (strcmp(request->uri, "/") != (int32_t)SDK_ZERO) &&
        (strcmp(request->uri, "/api/snapshot") != (int32_t)SDK_ZERO))
    {
        status = BENCH_HTTP_STATUS_NOT_FOUND;
    }

    /* Render JSON only from one acquisition copy and one network-view copy. */
    if ((ret == 0) && (status == BENCH_HTTP_STATUS_OK) && (strcmp(request->uri, "/api/snapshot") == (int32_t)SDK_ZERO))
    {
        (void)bench_http_prepare_snapshot(&sdk.http, sdk.app, &sdk.network, sdk.simulated, &status);
        if (status == BENCH_HTTP_STATUS_OK)
        {
            ret = prv_response(request, status, sdk.http.json_bytes, sdk.http.json_length, TRUE);
        }
    }

    /* The linker text resource includes one trailing NUL which is never sent. */
    if ((ret == 0) && (status == BENCH_HTTP_STATUS_OK))
    {
        length = (uint32_t)(page_end - page_start) - SDK_ONE;
        ret = prv_response(request, status, page_start, length, FALSE);
    }

    /* A copy contention or malformed request uses a fixed short response and closes immediately. */
    if ((ret == 0) && (status != BENCH_HTTP_STATUS_OK))
    {
        prv_reject();
        ret = prv_response(request, status, NULL, SDK_ZERO, FALSE);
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
    httpd_uri_t page = {.uri = "/", .method = HTTP_GET, .handler = prv_request, .user_ctx = &sdk.http};
    httpd_uri_t snapshot = {.uri = "/api/snapshot", .method = HTTP_GET, .handler = prv_request, .user_ctx = &sdk.http};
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
    config.backlog_conn = SDK_ONE;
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
    ret = httpd_start(&sdk.server, &config);

    /* Register only the immutable page and fixed snapshot GET resources. */
    if (ret == 0)
    {
        ret = httpd_register_uri_handler(sdk.server, &page);
    }
    if (ret == 0)
    {
        ret = httpd_register_uri_handler(sdk.server, &snapshot);
    }

    /* Install a bounded hook for every actual SDK parser/routing error. */
    if (ret == 0)
    {
        for (error = SDK_ZERO; (ret == 0) && (error < (uint32_t)HTTPD_ERR_CODE_MAX); ++error)
        {
            ret = httpd_register_err_handler(sdk.server, (httpd_err_code_t)error, prv_error);
        }
    }

    /* Roll back partial registration on the same service owner. */
    if (ret != 0)
    {
        (void)prv_http_stop();
    }
    else
    {
        atomic_store_explicit(&sdk.accepting, SDK_ONE, memory_order_release);
    }

    return ret;
}

/**
 * \brief           Copy a normalized event from the one default SDK event-loop producer.
 * \param[in]       context: Static mailbox binding supplied during registration.
 * \param[in]       base: SDK Wi-Fi or IP event base.
 * \param[in]       id: Event identifier from the SDK ABI.
 * \param[in]       data: SDK-borrowed event payload, valid only during the callback.
 */
static void prv_event(void* context, esp_event_base_t base, int32_t id, void* data)
{
    bench_network_mailbox_t* mailbox = (bench_network_mailbox_t*)context;
    const ip_event_got_ip_t* got_ip = (const ip_event_got_ip_t*)data;
    bool recognized = FALSE;

    /* This callback never performs Wi-Fi control, HTTP work or acquisition calls. */
    if (base == WIFI_EVENT)
    {
        switch (id)
        {
            case WIFI_EVENT_STA_START:
                callback_event.type = BENCH_NETWORK_EVENT_START;
                recognized = TRUE;
                break;
            case WIFI_EVENT_STA_CONNECTED:
                callback_event.type = BENCH_NETWORK_EVENT_CONNECTED;
                recognized = TRUE;
                break;
            case WIFI_EVENT_STA_DISCONNECTED:
                callback_event.type = BENCH_NETWORK_EVENT_DISCONNECTED;
                recognized = TRUE;
                break;
            default:
                break;
        }
    }
    else if (base == IP_EVENT)
    {
        if ((id == IP_EVENT_STA_GOT_IP) && (got_ip != NULL))
        {
            callback_event.type = BENCH_NETWORK_EVENT_GOT_IPV4;
            recognized = (esp_ip4addr_ntoa(&got_ip->ip_info.ip, (char*)callback_event.ipv4,
                                           sizeof(callback_event.ipv4)) != NULL);
        }
        else if (id == IP_EVENT_STA_LOST_IP)
        {
            callback_event.type = BENCH_NETWORK_EVENT_LOST_IPV4;
            recognized = TRUE;
        }
    }

    /* One bounded SPSC slot carries only copied values; overflow is handled by the service. */
    if ((recognized == TRUE) && (mailbox != NULL))
    {
        (void)bench_network_post_event(mailbox, &callback_event);
    }
}

/**
 * \brief           Request a controlled DOWN state after an SDK control failure.
 * \param[in]       now_us: Current service monotonic time.
 */
static void prv_unavailable(uint64_t now_us)
{
    /* State transitions remain service-owned, even when the SDK fails synchronously. */
    (void)prv_http_stop();
    (void)bench_network_on_event(&sdk.network, &unavailable_event, now_us);
    (void)esp_wifi_disconnect();
    sdk.connecting = FALSE;
}

/******************************************************************************/
/*                       PUBLIC FUNCTION DEFINITIONS                          */
/******************************************************************************/

/**
 * \brief           Initialize SDK resources once from the existing service task.
 * \param[in,out]   app: Statically owned acquisition application; only copied by HTTP.
 * \param[in]       now_us: Monotonic service time at initialization.
 * \param[in]       simulated: Immutable source identity of the selected profile.
 * \return          `0` on success; network unavailability does not fail acquisition.
 */
int32_t bench_network_sdk_start(bench_app_t* app, uint64_t now_us, bool simulated)
{
    wifi_init_config_t wifi_init = WIFI_INIT_CONFIG_DEFAULT();
    esp_netif_config_t interface_config = ESP_NETIF_DEFAULT_WIFI_STA();
    int32_t ret = 0;

    /* Reserve the adapter once; it is never rebuilt after partial failure in this boot. */
    if ((app == NULL) || (sdk.reserved == TRUE))
    {
        ret = BENCH_ERROR_STATE;
    }

    /* Prepare pure static storage before any callback registration or SDK task creation. */
    if (ret == 0)
    {
        sdk.reserved = TRUE;
        sdk.app = app;
        sdk.simulated = simulated;
        atomic_init(&sdk.accepting, SDK_ZERO);
        atomic_init(&sdk.expiry_pending, SDK_ZERO);
        ret = bench_network_init(&sdk.network, now_us);
    }
    if (ret == 0)
    {
        ret = bench_http_init(&sdk.http);
    }

    /* An intentionally blank local configuration leaves diagnostics unavailable without printing credentials. */
    if ((ret == 0) && (sizeof(CONFIG_BENCH_WIFI_SSID) == SDK_ONE))
    {
        ret = BENCH_ERROR_ARGUMENT;
    }

    /* Never erase persisted NVS automatically if SDK initialization reports an incompatibility or full storage. */
    if (ret == 0)
    {
        ret = nvs_flash_init();
    }
    if (ret == 0)
    {
        ret = esp_netif_init();
    }
    if (ret == 0)
    {
        ret = esp_event_loop_create_default();
        sdk.event_loop_created = (ret == (int32_t)SDK_ZERO);
    }

    /* Use the recoverable pieces of default STA creation rather than its assert/abort convenience wrapper. */
    if (ret == 0)
    {
        sdk.station = esp_netif_new(&interface_config);
        if (sdk.station == NULL)
        {
            ret = ESP_ERR_NO_MEM;
        }
    }
    if (ret == 0)
    {
        ret = esp_netif_attach_wifi_station(sdk.station);
        sdk.driver_attached = (ret == (int32_t)SDK_ZERO);
    }
    if (ret == 0)
    {
        ret = esp_wifi_set_default_wifi_sta_handlers();
    }

    /* SDK internal allocations are covered by D-09; station credentials are held only in RAM by the driver. */
    if (ret == 0)
    {
        /* SDK Wi-Fi INFO messages may include station identity; keep them below the credential log boundary. */
        esp_log_level_set("wifi", ESP_LOG_WARN);
        ret = esp_wifi_init(&wifi_init);
        sdk.wifi_initialized = (ret == (int32_t)SDK_ZERO);
    }
    if (ret == 0)
    {
        ret = esp_wifi_set_storage(WIFI_STORAGE_RAM);
    }
    if (ret == 0)
    {
        ret = esp_wifi_set_mode(WIFI_MODE_STA);
    }
    if (ret == 0)
    {
        (void)memcpy(station_config.sta.ssid, CONFIG_BENCH_WIFI_SSID, sizeof(CONFIG_BENCH_WIFI_SSID) - SDK_ONE);
        (void)memcpy(station_config.sta.password, CONFIG_BENCH_WIFI_PASSWORD,
                     sizeof(CONFIG_BENCH_WIFI_PASSWORD) - SDK_ONE);
        ret = esp_wifi_set_config(WIFI_IF_STA, &station_config);
        (void)memset(&station_config, SDK_ZERO, sizeof(station_config));
    }

    /* Both registrations share the same default event loop, giving the mailbox exactly one producer task. */
    if (ret == 0)
    {
        ret = esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID, prv_event, &sdk.network.mailbox,
                                                  &sdk.wifi_event);
    }
    if (ret == 0)
    {
        ret = esp_event_handler_instance_register(IP_EVENT, ESP_EVENT_ANY_ID, prv_event, &sdk.network.mailbox,
                                                  &sdk.ip_event);
    }
    if (ret == 0)
    {
        ret = esp_wifi_start();
        sdk.wifi_started = (ret == (int32_t)SDK_ZERO);
    }

    /* Fail unavailable and unwind partial creation on this owner, without stopping acquisition. */
    if (ret != 0)
    {
        sdk.last_error = ret;
        bench_network_sdk_stop();
        ESP_LOGW("bench_network", "Network unavailable (%ld)", (int32_t)ret);
    }

    return ret;
}

/**
 * \brief           Consume bounded events and control SDK resources from the service task.
 * \param[in]       now_us: Current common monotonic clock.
 */
void bench_network_sdk_step(uint64_t now_us)
{
    uint32_t previous_state = sdk.network.state;
    int32_t result = (int32_t)SDK_ZERO;
    bool uncertain = FALSE;

    /* An absent configuration or failed cleanup never enters reconnect or HTTP creation loops. */
    if ((sdk.wifi_started == TRUE) && (sdk.failed == FALSE))
    {
        /* Close new handler admission before applying any queued loss or address transition. */
        atomic_store_explicit(&sdk.accepting, SDK_ZERO, memory_order_release);
        (void)memcpy(sdk.previous_ipv4, sdk.network.published.ipv4, sizeof(sdk.previous_ipv4));
        uncertain = (atomic_load_explicit(&sdk.network.mailbox.overflow, memory_order_acquire) != SDK_ZERO);
        if (uncertain == TRUE)
        {
            (void)prv_http_stop();
        }
        result = bench_network_step(&sdk.network, now_us);

        /* Stop the old server after loss or address publication, before admitting any new request. */
        if ((sdk.network.state != BENCH_NETWORK_READY) ||
            (memcmp(sdk.previous_ipv4, sdk.network.published.ipv4, sizeof(sdk.previous_ipv4)) != (int32_t)SDK_ZERO))
        {
            (void)prv_http_stop();
        }

        /* Flush uncertain association and timed-out waits without destroying the driver or acquisition. */
        if ((uncertain == TRUE) ||
            ((previous_state != BENCH_NETWORK_DOWN) && (sdk.network.state == BENCH_NETWORK_DOWN)))
        {
            (void)esp_wifi_disconnect();
            sdk.connecting = FALSE;
        }

        /* One outstanding platform connect consumes the pure component's due request. */
        if ((result == (int32_t)SDK_ZERO) && (sdk.failed == FALSE) && (sdk.network.connect_requested == TRUE))
        {
            sdk.network.connect_requested = FALSE;
            if (sdk.connecting == FALSE)
            {
                result = esp_wifi_connect();
                sdk.connecting = (result == (int32_t)SDK_ZERO);
                if (result != (int32_t)SDK_ZERO)
                {
                    prv_unavailable(now_us);
                }
            }
        }

        /* HTTP is available only after a coherent GOT_IP transition and successful SDK creation. */
        if ((result == (int32_t)SDK_ZERO) && (sdk.failed == FALSE) && (sdk.network.state == BENCH_NETWORK_READY) &&
            (sdk.server == NULL))
        {
            result = prv_http_start();
            if (result != (int32_t)SDK_ZERO)
            {
                prv_unavailable(now_us);
            }
        }

        /* A stable READY view or fully started replacement server may admit the next request. */
        if ((result == (int32_t)SDK_ZERO) && (sdk.failed == FALSE) && (sdk.network.state == BENCH_NETWORK_READY) &&
            (sdk.server != NULL))
        {
            atomic_store_explicit(&sdk.accepting, SDK_ONE, memory_order_release);
        }

        /* Announce an address once per actual transition, never an SSID or credential. */
        if ((sdk.server != NULL) && (sdk.failed == FALSE) &&
            (memcmp(sdk.announced_ipv4, sdk.network.published.ipv4, sizeof(sdk.announced_ipv4)) != (int32_t)SDK_ZERO))
        {
            (void)memcpy(sdk.announced_ipv4, sdk.network.published.ipv4, sizeof(sdk.announced_ipv4));
            ESP_LOGI("bench_network", "HTTP ready at http://%s/", (const char*)sdk.announced_ipv4);
        }

        /* Wake the SDK's indefinite select for silent clients; target scheduling remains to be qualified. */
        prv_pump_expiry();
    }
}

/** \brief Stop admission and release recoverable SDK resources from the service task. */
void bench_network_sdk_stop(void)
{
    int32_t result = (int32_t)SDK_ZERO;
    bool stopped = FALSE;

    /* A failed or wedged HTTP stop preserves all borrowed storage and prevents unsafe teardown. */
    result = prv_http_stop();
    stopped = (result == (int32_t)SDK_ZERO);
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
        result = esp_wifi_clear_default_wifi_driver_and_handlers(sdk.station);
        stopped = (result == (int32_t)SDK_ZERO);
        sdk.driver_attached = (stopped == FALSE);
    }
    if ((stopped == TRUE) && (sdk.station != NULL))
    {
        esp_netif_destroy(sdk.station);
        sdk.station = NULL;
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

