/* SPDX-License-Identifier: MIT */
/**
 * \file            onboard_udp.c
 * \brief           Bounded UDP live capture for the AS5600 test bench.
 */

/******************************************************************************/
/*                                  INCLUDES                                  */
/******************************************************************************/

#include "onboard_stream.h"

#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <stddef.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include "esp_log.h"
#include "esp_timer.h"
#include "onboard_capture.h"
#include "sdkconfig.h"

/******************************************************************************/
/*                              PRIVATE DEFINES                               */
/******************************************************************************/

/* ---------------------------- SOCKET DEFINES ------------------------------ */

#define UDP_PORT UINT16_C(8082)        /* Port for subscriptions and live capture datagrams. */
#define UDP_INVALID_SOCKET INT32_C(-1) /* No socket is owned. */
#define UDP_STATE_LIMIT UINT32_C(256)  /* Static storage reserved for the UDP service. */

/* -------------------------- SUBSCRIPTION DEFINES -------------------------- */

#define UDP_SUBSCRIPTION "US01"            /* Exact subscription signature without its terminator. */
#define UDP_SUBSCRIPTION_BYTES UINT32_C(4) /* Length of the valid subscription command. */
#define UDP_COMMAND_BYTES UINT32_C(5)      /* Receive one excess octet to reject longer messages. */

/* ---------------------------- TIMEOUT DEFINES ----------------------------- */

#define UDP_TIME_ZERO UINT64_C(0)       /* Unset clock deadline. */
#define UDP_RETRY_US UINT64_C(1000000)  /* Local socket setup retry interval. */
#define UDP_LEASE_US UINT64_C(3000000)  /* Maximum silence from the active subscriber. */
#define UDP_REPORT_US UINT64_C(1000000) /* Minimum interval between UDP diagnostic reports. */

/* -------------------------- DIAGNOSTIC DEFINES ---------------------------- */

#define UDP_ERRNO_FIRST ONBOARD_ZERO /* First distinct native error in the window. */
#define UDP_ERRNO_SECOND ONBOARD_ONE /* Second distinct native error in the window. */
#define UDP_ERRNO_THIRD UINT32_C(2)  /* Third distinct native error in the window. */
#define UDP_ERRNO_FOURTH UINT32_C(3) /* Fourth distinct native error in the window. */
#define UDP_ERRNO_SLOTS UINT32_C(4)  /* Native error slots in one report window. */

/******************************************************************************/
/*                               PRIVATE TYPES                                */
/******************************************************************************/

#if defined(CONFIG_ONBOARD_WIFI_DIAGNOSTICS) /* Diagnostic storage belongs to the service task. */
/** \brief One exact socket error observed in the report window. */
typedef struct
{
    int32_t code;   /*!< Native errno returned after a negative send result. */
    uint32_t count; /*!< Occurrences of this error code. */
} udp_errno_count_t;

/** \brief Bounded measurements accumulated until the next report. */
typedef struct
{
    udp_errno_count_t errors[UDP_ERRNO_SLOTS]; /*!< Distinct native errors in first-observed order. */
    uint64_t select_age_min_us;                /*!< Shortest I2C completion to selection interval. */
    uint64_t select_age_max_us;                /*!< Longest I2C completion to selection interval. */
    uint64_t send_call_max_us;                 /*!< Longest wall time around one sendto call. */
    uint64_t first_failure_us;                 /*!< First failed call completion in the window. */
    uint64_t last_failure_us;                  /*!< Last failed call completion in the window. */
    uint32_t selected;                         /*!< Attempts selected for submission. */
    uint32_t select_samples;                   /*!< Selected attempts with coherent timing. */
    uint32_t errno_overflow;                   /*!< Native failures outside the four exact buckets. */
    uint32_t short_sends;                      /*!< Unexpected nonnegative short results. */
    int32_t last_errno;                        /*!< Most recent negative result's native error. */
} udp_diagnostics_t;
#endif /* defined(CONFIG_ONBOARD_WIFI_DIAGNOSTICS) */

/** \brief Live stream state used exclusively by the service task. */
typedef struct
{
    struct sockaddr_in peer;                  /*!< Active IPv4 subscriber address and port. */
#if defined(CONFIG_ONBOARD_WIFI_DIAGNOSTICS)  /* Omit diagnostic observations from normal builds. */
    udp_diagnostics_t diagnostics;            /*!< Current aggregation window. */
    uint32_t last_selected;                   /*!< Sequence at the end of the last selection. */
#endif                                        /* defined(CONFIG_ONBOARD_WIFI_DIAGNOSTICS) */
    uint64_t lease_until_us;                  /*!< Expiry of the current subscriber. */
    uint64_t retry_at_us;                     /*!< Earliest time to reopen the socket. */
    uint64_t report_at_us;                    /*!< Earliest time to emit the next diagnostic. */
    uint64_t submitted;                       /*!< Capture datagrams accepted by the socket API. */
    uint64_t send_failures;                   /*!< Capture submissions rejected by the socket API. */
    uint64_t coalesced;                       /*!< Attempts superseded before selection during an active lease. */
    int32_t descriptor;                       /*!< Service-owned UDP socket. */
    uint32_t cursor;                          /*!< Most recent selected attempt for the current lease. */
    uint8_t frame[ONBOARD_CAPTURE_UDP_BYTES]; /*!< Serialized datagram staging. */
} udp_state_t;

/******************************************************************************/
/*                        PRIVATE FUNCTION PROTOTYPES                         */
/******************************************************************************/

static int32_t prv_open_socket(void);
static void prv_drop_subscription(void);
static void prv_receive_subscription(uint64_t now_us);
static void prv_send_capture(void);
#if defined(CONFIG_ONBOARD_WIFI_DIAGNOSTICS) /* Diagnostic helpers are local to the service task. */
static void prv_observe_selection(uint64_t sensor_end_us, uint64_t selected_us, uint32_t sequence);
static void prv_observe_send(uint64_t started_us, uint64_t completed_us, int32_t sent, int32_t native_error);
static void prv_record_errno(int32_t native_error);
static void prv_report(uint64_t now_us);
#endif /* defined(CONFIG_ONBOARD_WIFI_DIAGNOSTICS) */

/******************************************************************************/
/*                            PRIVATE VARIABLES                               */
/******************************************************************************/

/** \brief One socket, one subscriber, and one staged capture per service. */
static udp_state_t udp = {
    .descriptor = UDP_INVALID_SOCKET,
};

_Static_assert(sizeof(udp) <= UDP_STATE_LIMIT, "UDP state exceeds the experimental budget");
_Static_assert(UDP_STATE_LIMIT <= ONBOARD_STREAM_STATIC_LIMIT, "UDP state exceeds the capture stream budget");

/******************************************************************************/
/*                       PRIVATE FUNCTION DEFINITIONS                         */
/******************************************************************************/

/**
 * \brief           Open a nonblocking IPv4 datagram socket for subscriptions.
 * \return          `0` on success or the native socket error.
 */
static int32_t prv_open_socket(void)
{
    struct sockaddr_in address = {
        .sin_family = AF_INET,
        .sin_port = htons(UDP_PORT),
        .sin_addr = {.s_addr = INADDR_ANY},
    };
    const void* socket_address = &address;
    int32_t ret = 0;

    /* Allocate the SDK socket while static application storage stays fixed. */
    udp.descriptor = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (udp.descriptor == UDP_INVALID_SOCKET)
    {
        ret = UDP_INVALID_SOCKET;
    }

    /* Avoid waiting for peer traffic or space in the local socket. */
    if (ret == 0)
    {
        ret = fcntl(udp.descriptor, F_SETFL, O_NONBLOCK);
    }

    /* Use the same local port for subscription and capture traffic. */
    if (ret == 0)
    {
        ret = bind(udp.descriptor, (const struct sockaddr*)socket_address, sizeof(address));
    }

    /* Release partially configured SDK state before allowing another attempt. */
    if ((ret != 0) && (udp.descriptor != UDP_INVALID_SOCKET))
    {
        (void)close(udp.descriptor);
        udp.descriptor = UDP_INVALID_SOCKET;
    }

    return ret;
}

/**
 * \brief           Drop the current subscriber and its sequence cursor.
 */
static void prv_drop_subscription(void)
{
    /* An expired lease cannot carry its cursor into another receiver's run. */
    udp.lease_until_us = UDP_TIME_ZERO;
    udp.cursor = ONBOARD_ZERO;
}

/**
 * \brief           Read at most one subscription and refresh the matching peer.
 * \param[in]       now_us: Monotonic service time.
 */
static void prv_receive_subscription(uint64_t now_us)
{
    struct sockaddr_in peer = {.sin_family = AF_INET};
    uint32_t address_bytes = sizeof(peer);
    void* socket_address = &peer;
    int32_t received = UDP_INVALID_SOCKET;
    uint8_t command[UDP_COMMAND_BYTES] = {ONBOARD_ZERO};

    /* Let a new receiver subscribe after the active receiver's lease elapses. */
    if ((udp.lease_until_us != UDP_TIME_ZERO) && (now_us >= udp.lease_until_us))
    {
        prv_drop_subscription();
    }

    /* Consume one bounded request without letting a peer displace an active receiver. */
    received = (int32_t)recvfrom(udp.descriptor, command, sizeof(command), MSG_DONTWAIT,
                                 (struct sockaddr*)socket_address, &address_bytes);
    if ((received == (int32_t)UDP_SUBSCRIPTION_BYTES) && (address_bytes == sizeof(peer)) &&
        (peer.sin_family == AF_INET) &&
        (memcmp(command, UDP_SUBSCRIPTION, UDP_SUBSCRIPTION_BYTES) == (int32_t)ONBOARD_ZERO) &&
        ((udp.lease_until_us == UDP_TIME_ZERO) ||
         ((peer.sin_addr.s_addr == udp.peer.sin_addr.s_addr) && (peer.sin_port == udp.peer.sin_port))))
    {
        udp.peer = peer;
        udp.lease_until_us = now_us + UDP_LEASE_US;
    }
}

/**
 * \brief           Submit the newest capture once and discard failed sends.
 */
static void prv_send_capture(void)
{
    const void* socket_address = &udp.peer;
#if defined(CONFIG_ONBOARD_WIFI_DIAGNOSTICS) /* Keep timing out of normal live capture. */
    uint64_t sensor_end_us = UDP_TIME_ZERO;
    uint64_t send_start_us = UDP_TIME_ZERO;
    uint64_t send_end_us = UDP_TIME_ZERO;
    int32_t native_error = (int32_t)ONBOARD_ZERO;
#endif /* defined(CONFIG_ONBOARD_WIFI_DIAGNOSTICS) */
    int32_t result = 0;
    int32_t sent = UDP_INVALID_SOCKET;
    uint32_t sequence = ONBOARD_ZERO;

    /* The independent capture ring is the only backlog. Copy just its newest committed row. */
#if defined(CONFIG_ONBOARD_WIFI_DIAGNOSTICS) /* Request the coherent I2C completion timestamp. */
    result = onboard_capture_latest_udp(udp.cursor, udp.frame, sizeof(udp.frame), &sequence, &sensor_end_us);
#else  /* Omit the timing output for normal capture. */
    result = onboard_capture_latest_udp(udp.cursor, udp.frame, sizeof(udp.frame), &sequence, NULL);
#endif /* defined(CONFIG_ONBOARD_WIFI_DIAGNOSTICS) */
    if ((result == 0) && (sequence > ONBOARD_ZERO))
    {
#if defined(CONFIG_ONBOARD_WIFI_DIAGNOSTICS) /* Measure age at the end of row selection. */
        prv_observe_selection(sensor_end_us, (uint64_t)esp_timer_get_time(), sequence);
#endif /* defined(CONFIG_ONBOARD_WIFI_DIAGNOSTICS) */

        /* Count rows superseded locally during the active lease, excluding its initial cursor. */
        if (udp.cursor > ONBOARD_ZERO)
        {
            udp.coalesced += (uint64_t)(sequence - udp.cursor - ONBOARD_ONE);
        }

        /* Advance before submission so network congestion cannot trigger a stale resend. */
        udp.cursor = sequence;
#if defined(CONFIG_ONBOARD_WIFI_DIAGNOSTICS) /* Bracket only the native socket submission. */
        send_start_us = (uint64_t)esp_timer_get_time();
#endif /* defined(CONFIG_ONBOARD_WIFI_DIAGNOSTICS) */
        sent = (int32_t)sendto(udp.descriptor, udp.frame, sizeof(udp.frame), MSG_DONTWAIT,
                               (const struct sockaddr*)socket_address, sizeof(udp.peer));
#if defined(CONFIG_ONBOARD_WIFI_DIAGNOSTICS) /* Read errno before the clock or any other SDK call. */
        native_error = (sent < (int32_t)ONBOARD_ZERO) ? (int32_t)errno : (int32_t)ONBOARD_ZERO;
        send_end_us = (uint64_t)esp_timer_get_time();
        prv_observe_send(send_start_us, send_end_us, sent, native_error);
#endif /* defined(CONFIG_ONBOARD_WIFI_DIAGNOSTICS) */

        /* Keep proof of socket submission separate from delivery to the PC. */
        if (sent == (int32_t)sizeof(udp.frame))
        {
            ++udp.submitted;
        }
        else
        {
            ++udp.send_failures;
        }
    }
}

#if defined(CONFIG_ONBOARD_WIFI_DIAGNOSTICS) /* Diagnostic code only in explicitly instrumented profiles. */
/**
 * \brief           Observe the proxy age from I2C completion to successful row selection.
 * \param[in]       sensor_end_us: Reconstructed completion, or `0` when unavailable.
 * \param[in]       selected_us: Service time after serializing the selected row.
 * \param[in]       sequence: Committed sequence selected for submission.
 */
static void prv_observe_selection(uint64_t sensor_end_us, uint64_t selected_us, uint32_t sequence)
{
    uint64_t age_us = UDP_TIME_ZERO;

    /* Associate the window with the last sequence even if the subscriber disappears. */
    udp.last_selected = sequence;
    ++udp.diagnostics.selected;

    /* Include estimator, ring publication, service scheduling and row encoding in the proxy. */
    if ((sensor_end_us > UDP_TIME_ZERO) && (selected_us >= sensor_end_us))
    {
        age_us = selected_us - sensor_end_us;
        if ((udp.diagnostics.select_samples == ONBOARD_ZERO) || (age_us < udp.diagnostics.select_age_min_us))
        {
            udp.diagnostics.select_age_min_us = age_us;
        }

        if (age_us > udp.diagnostics.select_age_max_us)
        {
            udp.diagnostics.select_age_max_us = age_us;
        }

        ++udp.diagnostics.select_samples;
    }
}

/**
 * \brief           Aggregate the exact return error without allocating or logging per datagram.
 * \param[in]       native_error: Immediate errno after a negative send result.
 */
static void prv_record_errno(int32_t native_error)
{
    uint32_t index = ONBOARD_ZERO;

    /* Assign the first empty bucket or reuse the bucket with the same error. */
    for (index = ONBOARD_ZERO; index < UDP_ERRNO_SLOTS; ++index)
    {
        if ((udp.diagnostics.errors[index].count == ONBOARD_ZERO) ||
            (udp.diagnostics.errors[index].code == native_error))
        {
            udp.diagnostics.errors[index].code = native_error;
            ++udp.diagnostics.errors[index].count;
            break;
        }
    }

    /* Preserve failures above the distinct-code capacity as an explicit total. */
    if (index == UDP_ERRNO_SLOTS)
    {
        ++udp.diagnostics.errno_overflow;
    }
}

/**
 * \brief           Observe socket call wall time and capture the failure interval.
 * \param[in]       started_us: Service time before invoking sendto.
 * \param[in]       completed_us: Service time after retaining errno.
 * \param[in]       sent: Native socket return value.
 * \param[in]       native_error: Immediate errno available only for negative results.
 */
static void prv_observe_send(uint64_t started_us, uint64_t completed_us, int32_t sent, int32_t native_error)
{
    uint64_t duration_us = UDP_TIME_ZERO;

    /* Record application wall time around one send call, including any SDK wait. */
    if (completed_us >= started_us)
    {
        duration_us = completed_us - started_us;
        if (duration_us > udp.diagnostics.send_call_max_us)
        {
            udp.diagnostics.send_call_max_us = duration_us;
        }
    }

    /* The failure timestamps are completion observations on the ESP clock. */
    if (sent != (int32_t)sizeof(udp.frame))
    {
        if (udp.diagnostics.first_failure_us == UDP_TIME_ZERO)
        {
            udp.diagnostics.first_failure_us = completed_us;
        }

        udp.diagnostics.last_failure_us = completed_us;

        /* Native errors exist only for a negative return. Record other results separately. */
        if (sent < (int32_t)ONBOARD_ZERO)
        {
            udp.diagnostics.last_errno = native_error;
            prv_record_errno(native_error);
        }
        else
        {
            ++udp.diagnostics.short_sends;
        }
    }
}

/**
 * \brief           Report application-side UDP observations using the existing diagnostic profile.
 * \param[in]       now_us: Monotonic service time.
 */
static void prv_report(uint64_t now_us)
{
    uint64_t emitted_us = UDP_TIME_ZERO;

    /* Bound serial output and preserve pending observations across link or lease loss. */
    if ((now_us >= udp.report_at_us) && ((udp.cursor > ONBOARD_ZERO) || (udp.diagnostics.selected > ONBOARD_ZERO)))
    {
        emitted_us = (uint64_t)esp_timer_get_time();
        udp.report_at_us = emitted_us + UDP_REPORT_US;
        ESP_LOGI(
            "udp_capture",
            "seq=%" PRIu32 " submitted=%" PRIu64 " rejected=%" PRIu64 " coalesced=%" PRIu64 " time_us=%" PRIu64
            " selected=%" PRIu32 " select_samples=%" PRIu32 " select_age_min_us=%" PRIu64 " select_age_max_us=%" PRIu64
            " send_call_max_us=%" PRIu64 " first_failure_us=%" PRIu64 " last_failure_us=%" PRIu64 " errno_a=%" PRId32
            ":%" PRIu32 " errno_b=%" PRId32 ":%" PRIu32 " errno_c=%" PRId32 ":%" PRIu32 " errno_d=%" PRId32 ":%" PRIu32
            " errno_overflow=%" PRIu32 " last_errno=%" PRId32 " short_sends=%" PRIu32,
            udp.last_selected, udp.submitted, udp.send_failures, udp.coalesced, emitted_us, udp.diagnostics.selected,
            udp.diagnostics.select_samples, udp.diagnostics.select_age_min_us, udp.diagnostics.select_age_max_us,
            udp.diagnostics.send_call_max_us, udp.diagnostics.first_failure_us, udp.diagnostics.last_failure_us,
            udp.diagnostics.errors[UDP_ERRNO_FIRST].code, udp.diagnostics.errors[UDP_ERRNO_FIRST].count,
            udp.diagnostics.errors[UDP_ERRNO_SECOND].code, udp.diagnostics.errors[UDP_ERRNO_SECOND].count,
            udp.diagnostics.errors[UDP_ERRNO_THIRD].code, udp.diagnostics.errors[UDP_ERRNO_THIRD].count,
            udp.diagnostics.errors[UDP_ERRNO_FOURTH].code, udp.diagnostics.errors[UDP_ERRNO_FOURTH].count,
            udp.diagnostics.errno_overflow, udp.diagnostics.last_errno, udp.diagnostics.short_sends);
        memset(&udp.diagnostics, (uint8_t)ONBOARD_ZERO, sizeof(udp.diagnostics));
    }
}
#endif /* defined(CONFIG_ONBOARD_WIFI_DIAGNOSTICS) */

/******************************************************************************/
/*                       PUBLIC FUNCTION DEFINITIONS                          */
/******************************************************************************/

/**
 * \brief           Advance bounded live capture service while the link has an address.
 * \param[in]       enabled: Whether the address is usable.
 */
void onboard_stream_tick(bool enabled)
{
    uint64_t now_us = (uint64_t)esp_timer_get_time();
    int32_t result = 0;

    /* Retire all subscription state across a link loss. */
    if ((enabled == FALSE) && (udp.descriptor != UDP_INVALID_SOCKET))
    {
        (void)close(udp.descriptor);
        udp.descriptor = UDP_INVALID_SOCKET;
        udp.retry_at_us = UDP_TIME_ZERO;
        prv_drop_subscription();
    }

    /* Space socket setup retries without blocking the acquisition task. */
    if ((enabled == TRUE) && (udp.descriptor == UDP_INVALID_SOCKET) && (now_us >= udp.retry_at_us))
    {
        result = prv_open_socket();
        if (result != 0)
        {
            udp.retry_at_us = now_us + UDP_RETRY_US;
        }
    }

    /* Process one request and at most one datagram per service activation. */
    if ((enabled == TRUE) && (udp.descriptor != UDP_INVALID_SOCKET))
    {
        prv_receive_subscription(now_us);
        if (udp.lease_until_us != UDP_TIME_ZERO)
        {
            prv_send_capture();
        }
    }

#if defined(CONFIG_ONBOARD_WIFI_DIAGNOSTICS) /* Flush pending observations when the link closes. */
    prv_report(now_us);
#endif /* defined(CONFIG_ONBOARD_WIFI_DIAGNOSTICS) */
}

