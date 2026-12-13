/* SPDX-License-Identifier: MIT */
/**
 * \file            onboard_stream.c
 * \brief           Nonblocking TCP stream for the retained AS5600 capture ring.
 */

/******************************************************************************/
/*                                  INCLUDES                                  */
/******************************************************************************/

#include "onboard_stream.h"
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <stddef.h>
#include <sys/socket.h>
#include <unistd.h>
#include "esp_timer.h"
#include "onboard_capture.h"
#include "sdkconfig.h"
#if defined(CONFIG_ONBOARD_TCP_TRACE) /* Diagnostic socket termination events. */
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_wifi.h"
#endif /* defined(CONFIG_ONBOARD_TCP_TRACE) */

/******************************************************************************/
/*                              PRIVATE DEFINES                               */
/******************************************************************************/

/* ---------------------------- SOCKET DEFINES ------------------------------ */
#define STREAM_PORT UINT16_C(8081)        /* Dedicated bench capture stream. */
#define STREAM_INVALID_SOCKET INT32_C(-1) /* Closed descriptor. */
#define STREAM_LISTEN_BACKLOG INT32_C(1)  /* Single tool waiting to connect. */

/* ---------------------------- PROTOCOL DEFINES ---------------------------- */
#define STREAM_CURSOR_BYTES UINT32_C(4)   /* Client cursor serialized little endian. */
#define STREAM_CLOCK_BYTES UINT32_C(8)    /* Device send clock preceding each CAP1 batch. */
#define STREAM_OLDEST_OFFSET UINT32_C(12) /* Oldest retained cursor in CAP1. */
#define STREAM_NEWEST_OFFSET UINT32_C(16) /* Newest retained cursor in CAP1. */
#define STREAM_BIT_SHIFT UINT32_C(8)      /* Bits in a wire octet. */
#define STREAM_LIVE_CURSOR UINT32_MAX     /* Request a fresh stream at the current newest cursor. */
#define STREAM_FRAME_BYTES (STREAM_CLOCK_BYTES + ONBOARD_CAPTURE_EXPORT_BYTES) /* Maximum wire frame. */

/* ---------------------------- TIMEOUT DEFINES ----------------------------- */
#define STREAM_RETRY_US UINT64_C(1000000) /* Retry spacing for listener creation errors. */
#define STREAM_IO_US UINT64_C(220000)     /* Maximum wait for the initial cursor or an unsent local frame. */

/* ---------------------------- CLOSE REASON DEFINES ------------------------ */
#define STREAM_CLOSE_NODELAY UINT32_C(1)  /* Socket option setup failed. */
#define STREAM_CLOSE_CURSOR UINT32_C(2)   /* Initial cursor deadline expired. */
#define STREAM_CLOSE_INPUT UINT32_C(3)    /* Unexpected input after the cursor. */
#define STREAM_CLOSE_EOF UINT32_C(4)      /* Peer closed its send direction. */
#define STREAM_CLOSE_RECEIVE UINT32_C(5)  /* Non-recoverable socket receive error. */
#define STREAM_CLOSE_EXPORT UINT32_C(6)   /* Ring export returned an error. */
#define STREAM_CLOSE_DEADLINE UINT32_C(7) /* Local frame submission deadline expired. */
#define STREAM_CLOSE_SEND UINT32_C(8)     /* Non-recoverable socket send error. */
#define STREAM_CLOSE_LINK UINT32_C(9)     /* Station lost its usable address. */

/******************************************************************************/
/*                               PRIVATE TYPES                                */
/******************************************************************************/

/** \brief Stream state exclusively owned by the core-one service. */
typedef struct
{
    uint64_t retry_us;                    /*!< Next listener retry time. */
    uint64_t deadline_us;                 /*!< Absolute cursor or local frame deadline. */
    int32_t listener;                     /*!< Listening socket or closed sentinel. */
    int32_t client;                       /*!< Accepted socket or closed sentinel. */
    uint32_t cursor;                      /*!< Last cursor selected for this connection. */
    uint32_t command_bytes;               /*!< Cursor bytes accumulated from the peer. */
    uint32_t length;                      /*!< Total staged wire frame length. */
    uint32_t offset;                      /*!< Sent prefix of the staged frame. */
    uint8_t command[STREAM_CURSOR_BYTES]; /*!< Fixed cursor input staging. */
    uint8_t frame[STREAM_FRAME_BYTES];    /*!< One immutable batch until completely submitted. */
} stream_state_t;

_Static_assert(sizeof(stream_state_t) <= ONBOARD_STREAM_STATIC_LIMIT,
               "Capture stream exceeds its static RAM allowance.");

/******************************************************************************/
/*                              PRIVATE VARIABLES                             */
/******************************************************************************/

/** \brief Static socket and framing state. */
static stream_state_t stream = {
    .listener = STREAM_INVALID_SOCKET,
    .client = STREAM_INVALID_SOCKET,
};

/******************************************************************************/
/*                       PRIVATE FUNCTION DEFINITIONS                         */
/******************************************************************************/

/**
 * \brief           Read a little-endian wire cursor.
 * \param[in]       bytes: Four readable octets.
 * \return          Decoded cursor.
 */
static uint32_t prv_read_cursor(const uint8_t* bytes)
{
    uint32_t value = ONBOARD_ZERO;
    uint32_t index = ONBOARD_ZERO;

    /* Avoid alignment and native byte-order dependencies. */
    for (index = ONBOARD_ZERO; index < STREAM_CURSOR_BYTES; ++index)
    {
        value |= (uint32_t)bytes[index] << (index * STREAM_BIT_SHIFT);
    }

    return value;
}

/**
 * \brief           Close the service-owned descriptor if it is live.
 * \param[in,out]   descriptor: Socket slot to clear.
 */
static void prv_close(int32_t* descriptor)
{
    /* Close only handles owned by this service and drop any stale reference. */
    if (*descriptor != STREAM_INVALID_SOCKET)
    {
        (void)close(*descriptor);
        *descriptor = STREAM_INVALID_SOCKET;
    }
}

/**
 * \brief           Retire one stream client and optionally record its termination cause.
 * \param[in]       reason: Stream close reason identifier.
 * \param[in]       detail: Socket error or exporter result, if applicable.
 */
static void prv_retire(uint32_t reason, int32_t detail)
{
#if defined(CONFIG_ONBOARD_TCP_TRACE) /* Preserve the board's normal Wi-Fi log level. */
    esp_log_level_t wifi_log_level = ESP_LOG_WARN;
#endif /* defined(CONFIG_ONBOARD_TCP_TRACE) */

    /* Record the state before native close advances the TCP lifecycle. */
    if (stream.client != STREAM_INVALID_SOCKET)
    {
#if defined(CONFIG_ONBOARD_TCP_TRACE) /* Record only client termination, never each send attempt. */
        ESP_LOGW("stream_close",
                 "us=%" PRIu64 " reason=%" PRIu32 " detail=%" PRId32 " seq=%" PRIu32 " staged=%" PRIu32
                 " sent=%" PRIu32,
                 (uint64_t)esp_timer_get_time(), reason, detail, stream.cursor, stream.length, stream.offset);
#else  /* The operational build needs only the close. */
        (void)reason;
        (void)detail;
#endif /* defined(CONFIG_ONBOARD_TCP_TRACE) */
        prv_close(&stream.client);
#if defined(CONFIG_ONBOARD_TCP_TRACE) /* Snapshot driver buffers after a stalled write is retired. */
        if (reason == STREAM_CLOSE_DEADLINE)
        {
            ESP_LOGW("stream_tx_mem", "dma_free=%" PRIu32 " dma_largest=%" PRIu32,
                     (uint32_t)heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA),
                     (uint32_t)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA));
            wifi_log_level = esp_log_level_get("wifi");
            esp_log_level_set("wifi", ESP_LOG_INFO);
            (void)esp_wifi_statis_dump(WIFI_STATIS_BUFFER);
            esp_log_level_set("wifi", wifi_log_level);
        }
#endif /* defined(CONFIG_ONBOARD_TCP_TRACE) */
    }
}

/**
 * \brief           Create the nonblocking listener.
 * \return          Zero or the first native socket error.
 */
static int32_t prv_listen(void)
{
    struct sockaddr_in address = {
        .sin_family = AF_INET,
        .sin_port = htons(STREAM_PORT),
        .sin_addr = {.s_addr = INADDR_ANY},
    };
    const void* socket_address = &address;
    int32_t reuse = (int32_t)ONBOARD_ONE;
    int32_t ret = 0;

    /* Reserve the one listener from the configured socket capacity. */
    stream.listener = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (stream.listener == STREAM_INVALID_SOCKET)
    {
        ret = STREAM_INVALID_SOCKET;
    }

    /* Allow a new listener after the previous station address has gone down. */
    if (ret == 0)
    {
        ret = setsockopt(stream.listener, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));
    }

    /* Poll the listener once per service activation without waiting for a peer. */
    if (ret == 0)
    {
        ret = fcntl(stream.listener, F_SETFL, O_NONBLOCK);
    }

    /* Bind the dedicated local stream port. */
    if (ret == 0)
    {
        ret = bind(stream.listener, (const struct sockaddr*)socket_address, sizeof(address));
    }

    /* Start accepting one waiting client. */
    if (ret == 0)
    {
        ret = listen(stream.listener, STREAM_LISTEN_BACKLOG);
    }

    return ret;
}

/**
 * \brief           Admit at most one client and bound its cursor exchange.
 * \param[in]       now_us: Current service clock.
 */
static void prv_accept(uint64_t now_us)
{
    int32_t nodelay = (int32_t)ONBOARD_ONE;

    /* The listener is nonblocking and has a single service owner. */
    stream.client = accept(stream.listener, NULL, NULL);
    if (stream.client != STREAM_INVALID_SOCKET)
    {
        stream.command_bytes = ONBOARD_ZERO;
        stream.length = ONBOARD_ZERO;
        stream.offset = ONBOARD_ZERO;
        stream.deadline_us = now_us + STREAM_IO_US;
        if (setsockopt(stream.client, IPPROTO_TCP, TCP_NODELAY, &nodelay, sizeof(nodelay)) != (int32_t)ONBOARD_ZERO)
        {
            prv_retire(STREAM_CLOSE_NODELAY, errno);
        }
    }
}

/**
 * \brief           Read the initial cursor and detect closure or unexpected input thereafter.
 * \param[in]       now_us: Current service clock.
 */
static void prv_receive(uint64_t now_us)
{
    uint8_t extra = ONBOARD_ZERO;
    int32_t received = (int32_t)ONBOARD_ZERO;

    /* Accept only four cursor bytes, then monitor the read side for EOF. */
    if (stream.command_bytes < STREAM_CURSOR_BYTES)
    {
        received = recv(stream.client, &stream.command[stream.command_bytes],
                        STREAM_CURSOR_BYTES - stream.command_bytes, MSG_DONTWAIT);
        if (received > (int32_t)ONBOARD_ZERO)
        {
            stream.command_bytes += (uint32_t)received;
            if (stream.command_bytes == STREAM_CURSOR_BYTES)
            {
                stream.cursor = prv_read_cursor(stream.command);
            }
        }
        if ((stream.command_bytes < STREAM_CURSOR_BYTES) && (now_us >= stream.deadline_us))
        {
            prv_retire(STREAM_CLOSE_CURSOR, (int32_t)ONBOARD_ZERO);
        }
    }
    else
    {
        received = recv(stream.client, &extra, sizeof(extra), MSG_DONTWAIT);
        if (received > (int32_t)ONBOARD_ZERO)
        {
            prv_retire(STREAM_CLOSE_INPUT, received);
        }
    }

    /* Leave incomplete nonblocking reads pending; retire EOF and real transport errors. */
    if ((received == (int32_t)ONBOARD_ZERO) ||
        ((received < (int32_t)ONBOARD_ZERO) && (errno != EAGAIN) && (errno != EWOULDBLOCK)))
    {
        prv_retire((received == (int32_t)ONBOARD_ZERO) ? STREAM_CLOSE_EOF : STREAM_CLOSE_RECEIVE,
                   (received == (int32_t)ONBOARD_ZERO) ? received : errno);
    }
}

/** \brief Snapshot the next bounded batch only when its staging buffer is free. */
static void prv_prepare(void)
{
    uint8_t* body = stream.frame + STREAM_CLOCK_BYTES;
    uint64_t stamp_us = ONBOARD_ZERO;
    uint32_t length = ONBOARD_ZERO;
    uint32_t newest = ONBOARD_ZERO;
    uint32_t oldest = ONBOARD_ZERO;
    uint32_t index = ONBOARD_ZERO;
    int32_t result = (int32_t)ONBOARD_ZERO;

    /* The ring exporter validates one bounded immutable copy. */
    result = onboard_capture_export(stream.cursor, FALSE, body, ONBOARD_CAPTURE_EXPORT_BYTES, &length);
    if ((result == (int32_t)ONBOARD_ZERO) && (length == ONBOARD_CAPTURE_HEADER_BYTES) &&
        (stream.cursor != STREAM_LIVE_CURSOR) && (prv_read_cursor(body + STREAM_NEWEST_OFFSET) != stream.cursor))
    {
        /* Select the oldest retained batch now, before the next capture moves the retention window. */
        result = onboard_capture_export(stream.cursor, TRUE, body, ONBOARD_CAPTURE_EXPORT_BYTES, &length);
    }

    /* A retained batch carries its own first sequence, including after a retention gap. */
    if (result == (int32_t)ONBOARD_ZERO)
    {
        newest = prv_read_cursor(body + STREAM_NEWEST_OFFSET);
        if ((length > ONBOARD_CAPTURE_HEADER_BYTES) || (newest != stream.cursor) ||
            (stream.cursor == STREAM_LIVE_CURSOR))
        {
            /* An empty frame carries the initial live cursor or an empty ring after a reset. */
            if (stream.cursor == STREAM_LIVE_CURSOR)
            {
                stream.cursor = newest;
            }
            else if (length == ONBOARD_CAPTURE_HEADER_BYTES)
            {
                oldest = prv_read_cursor(body + STREAM_OLDEST_OFFSET);
                stream.cursor = (oldest > ONBOARD_ZERO) ? (oldest - ONBOARD_ONE) : ONBOARD_ZERO;
            }
            else
            {
                stream.cursor = prv_read_cursor(body + ONBOARD_CAPTURE_HEADER_BYTES) +
                                ((length - ONBOARD_CAPTURE_HEADER_BYTES) / ONBOARD_CAPTURE_ROW_BYTES) - ONBOARD_ONE;
            }

            /* Sample the device clock after the copy and before submitting any bytes to TCP. */
            stamp_us = (uint64_t)esp_timer_get_time();
            for (index = ONBOARD_ZERO; index < STREAM_CLOCK_BYTES; ++index)
            {
                stream.frame[index] = (uint8_t)(stamp_us >> (index * STREAM_BIT_SHIFT));
            }
            stream.length = STREAM_CLOCK_BYTES + length;
            stream.offset = ONBOARD_ZERO;
            stream.deadline_us = stamp_us + STREAM_IO_US;
        }
    }
    else if (result != BENCH_ERROR_BUSY)
    {
        prv_retire(STREAM_CLOSE_EXPORT, result);
    }
}

/**
 * \brief           Submit a staged batch without stalling the network service.
 * \param[in]       now_us: Current service clock.
 */
static void prv_send(uint64_t now_us)
{
    int32_t sent = (int32_t)ONBOARD_ZERO;

    /* Enforce one budget for the complete batch, including any partial sends. */
    if (now_us >= stream.deadline_us)
    {
        prv_retire(STREAM_CLOSE_DEADLINE, (int32_t)ONBOARD_ZERO);
    }
    else
    {
        sent = send(stream.client, stream.frame + stream.offset, stream.length - stream.offset, MSG_DONTWAIT);
        if (sent > (int32_t)ONBOARD_ZERO)
        {
            stream.offset += (uint32_t)sent;
        }
        else if ((sent == (int32_t)ONBOARD_ZERO) || ((errno != EAGAIN) && (errno != EWOULDBLOCK) && (errno != ENOBUFS)))
        {
            prv_retire(STREAM_CLOSE_SEND, (sent == (int32_t)ONBOARD_ZERO) ? sent : errno);
        }
    }
}

/******************************************************************************/
/*                       PUBLIC FUNCTION DEFINITIONS                          */
/******************************************************************************/

/**
 * \brief           Advance the capture stream with one receive and one send at most per tick.
 * \param[in]       enabled: Station has a usable address and the network service owns its resources.
 */
void onboard_stream_tick(bool enabled)
{
    uint64_t now_us = (uint64_t)esp_timer_get_time();

    /* The station lifecycle owns socket teardown on link loss. */
    if (enabled == FALSE)
    {
        prv_retire(STREAM_CLOSE_LINK, (int32_t)ONBOARD_ZERO);
        prv_close(&stream.listener);
        stream.retry_us = ONBOARD_ZERO;
    }
    else if (stream.listener == STREAM_INVALID_SOCKET)
    {
        /* Bound SDK creation retries after a resource failure. */
        if (now_us >= stream.retry_us)
        {
            stream.retry_us = now_us + STREAM_RETRY_US;
            if (prv_listen() != (int32_t)ONBOARD_ZERO)
            {
                prv_close(&stream.listener);
            }
        }
    }
    else if (stream.client == STREAM_INVALID_SOCKET)
    {
        prv_accept(now_us);
    }
    else
    {
        /* Keep staging ownership until the last byte of a batch has been sent. */
        prv_receive(now_us);
        if ((stream.client != STREAM_INVALID_SOCKET) && (stream.command_bytes == STREAM_CURSOR_BYTES))
        {
            if (stream.offset == stream.length)
            {
                prv_prepare();
            }
            if ((stream.client != STREAM_INVALID_SOCKET) && (stream.offset < stream.length))
            {
                prv_send(now_us);
            }
        }
    }
}

