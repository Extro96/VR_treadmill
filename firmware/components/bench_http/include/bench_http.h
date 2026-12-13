/**
 * \file            bench_http.h
 * \brief           Fixed JSON snapshot encoding and request classification.
 */

#ifndef BENCH_HTTP_H
#define BENCH_HTTP_H /* Bench HTTP header guard. */

/******************************************************************************/
/*                                  INCLUDES                                  */
/******************************************************************************/

#include "bench_network.h"

/******************************************************************************/
/*                               PUBLIC DEFINES                               */
/******************************************************************************/

/* ----------------------------- BUFFER DEFINES ----------------------------- */

#define BENCH_HTTP_JSON_BYTES UINT32_C(2049)   /* JSON capacity including its local terminator. */
#define BENCH_HTTP_HEADER_BYTES UINT32_C(256)  /* Response header buffer capacity. */
#define BENCH_HTTP_URI_BYTES UINT32_C(65)      /* Longest accepted URI plus its terminator. */
#define BENCH_HTTP_REQUEST_BYTES UINT32_C(640) /* Static request adaptation reserve. */

/* ----------------------------- STATUS DEFINES ----------------------------- */

#define BENCH_HTTP_STATUS_OK UINT32_C(200)               /* Successful fixed resource response. */
#define BENCH_HTTP_STATUS_BAD_REQUEST UINT32_C(400)      /* Prohibited request body or malformed request. */
#define BENCH_HTTP_STATUS_NOT_FOUND UINT32_C(404)        /* Unsupported route. */
#define BENCH_HTTP_STATUS_METHOD UINT32_C(405)           /* Unsupported HTTP method. */
#define BENCH_HTTP_STATUS_URI_TOO_LONG UINT32_C(414)     /* URI exceeds the contract capacity. */
#define BENCH_HTTP_STATUS_HEADERS_TOO_LONG UINT32_C(431) /* Request headers exceed the contract capacity. */
#define BENCH_HTTP_STATUS_INTERNAL UINT32_C(500)         /* Fixed encoding failure. */
#define BENCH_HTTP_STATUS_UNAVAILABLE UINT32_C(503)      /* Snapshot copy or HTTP admission unavailable. */

/* ------------------------------ ROUTE DEFINES ----------------------------- */

#define BENCH_HTTP_ROUTE_NONE UINT32_C(0)     /* Request has no accepted route. */
#define BENCH_HTTP_ROUTE_ASSET UINT32_C(1)    /* The single embedded diagnostics page. */
#define BENCH_HTTP_ROUTE_SNAPSHOT UINT32_C(2) /* The fixed snapshot JSON endpoint. */

/******************************************************************************/
/*                                PUBLIC TYPES                                */
/******************************************************************************/

/**
 * \brief           Normalized request fields supplied by the ESP-IDF adapter.
 */
typedef struct bench_http_request
{
    uint32_t method;                   /*!< Platform-neutral request method code. */
    uint32_t uri_length;               /*!< URI length excluding the terminator. */
    uint32_t header_bytes;             /*!< Cumulative SDK-reported header bytes. */
    uint32_t content_length;           /*!< SDK-reported body length. */
    uint8_t uri[BENCH_HTTP_URI_BYTES]; /*!< NUL-terminated URI copied by the adapter. */
    bool content_length_present;       /*!< `TRUE` when content_length is meaningful. */
    bool transfer_encoding_present;    /*!< `TRUE` when transfer coding was requested. */
    bool complete;                     /*!< `TRUE` when every fixed field was supplied. */
} bench_http_request_t;

/**
 * \brief           HTTP-task-owned counters joined to the response context.
 */
typedef struct bench_http_counters
{
    uint32_t reject;        /*!< Saturating rejected request count. */
    uint32_t json_overflow; /*!< Saturating JSON capacity failure count. */
} bench_http_counters_t;

/**
 * \brief           Immutable input used for one JSON response.
 */
typedef struct bench_response_context
{
    bench_network_view_t network;   /*!< Single copied public network view. */
    bench_http_counters_t counters; /*!< HTTP counters copied before encoding. */
    bool simulated;                 /*!< Source profile identity. */
} bench_response_context_t;

/**
 * \brief           One statically allocated HTTP task context.
 */
typedef struct bench_http
{
    bench_snapshot_t response_snapshot;                /*!< Coherent acquisition copy. */
    bench_response_context_t response_context;         /*!< Copied non-acquisition fields. */
    bench_http_request_t request;                      /*!< Adapter-local request descriptor. */
    bench_http_counters_t counters;                    /*!< HTTP task single-writer counters. */
    bench_atomic_word_t admission;                     /*!< Single request formatter admission word. */
    uint8_t request_bytes[BENCH_HTTP_REQUEST_BYTES];   /*!< SDK adapter reserve only. */
    uint8_t json_bytes[BENCH_HTTP_JSON_BYTES];         /*!< JSON body with local terminator. */
    uint8_t response_headers[BENCH_HTTP_HEADER_BYTES]; /*!< Fixed response header storage. */
    uint32_t json_length;                              /*!< Body byte count excluding terminator. */
    uint32_t status;                                   /*!< Last fixed response status. */
    bool active;                                       /*!< Standard server was started. */
} bench_http_t;

/******************************************************************************/
/*                         PUBLIC FUNCTION PROTOTYPES                         */
/******************************************************************************/

#if defined(__cplusplus) /* Establish C linkage for C++ consumers. */
extern "C"
{
#endif /* defined(__cplusplus) */

int32_t bench_http_init(bench_http_t* http);
int32_t bench_http_validate_request(const bench_http_request_t* request, uint32_t* route, uint32_t* status);
int32_t bench_encode_snapshot(const bench_snapshot_t* snapshot, const bench_response_context_t* response,
                              void* destination, uint32_t capacity, uint32_t* length);
int32_t bench_http_prepare_snapshot(bench_http_t* http, bench_app_t* app, bench_network_t* network, bool simulated,
                                    uint32_t* status);

#if defined(__cplusplus) /* Close C linkage for C++ consumers. */
}
#endif /* defined(__cplusplus) */

#endif /* BENCH_HTTP_H */

