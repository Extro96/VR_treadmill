/**
 * \file            test_sensor_frame_independent.c
 * \brief           Independent SDF1 wire and write-failure checks.
 */

/******************************************************************************/
/*                                  INCLUDES                                  */
/******************************************************************************/

#include <inttypes.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include "bench_sensor_diag_frame.h"
#include "bench_types.h"

/******************************************************************************/
/*                              PRIVATE DEFINES                               */
/******************************************************************************/

/* ----------------------------- FIXTURE DEFINES ----------------------------- */

#define ZERO ((uint32_t)0)              /* First index or empty count. */
#define ONE ((uint32_t)1)               /* One byte or next unit. */
#define TWO ((uint32_t)2)               /* Two-fragment record. */
#define THREE ((uint32_t)3)             /* Three-fragment record. */
#define PAYLOAD ((uint32_t)40)          /* Required full-fragment payload. */
#define WIRE_LIMIT ((uint32_t)64)       /* Maximum frame including line terminator. */
#define RECORD_LIMIT ((uint32_t)767)    /* Largest permitted record. */
#define PREFIX ((uint32_t)23)           /* Payload offset in SDF1. */
#define PARTS ((uint32_t)20)            /* Number of parts at the record limit. */
#define SCOPE_ID ((uint32_t)0xDEADBEEF) /* Sequence with nontrivial hexadecimal digits. */
#define GUARD ((uint8_t)0xA5)           /* Untouched buffer sentinel. */
#define INITIAL_SIZE ((uint32_t)99)     /* Untouched encoded length sentinel. */
#define WRITE_FULL ((int32_t) - 2)      /* Fixture requests an exact-length return. */
#define WRITE_FAILED ((int32_t) - 1)    /* Writer reports failure. */
#define ASC_SPAN ((uint32_t)95)         /* Printable ASCII alphabet size. */
#define TEST_FAILED ((int32_t)1)        /* Nonzero executable exit for a failed check. */
#define CHECK(condition) prv_check((condition), #condition, (uint32_t)__LINE__) /* Keep assertions active. */

/******************************************************************************/
/*                             PRIVATE VARIABLES                              */
/******************************************************************************/

/** \brief Assertion counts emitted after running the independent scenarios. */
static uint32_t checks = ZERO;
/** \brief Failed check count. */
static uint32_t failures = ZERO;
/** \brief Immutable source storage plus a byte for oversized-input scenarios. */
static uint8_t record[RECORD_LIMIT + ONE] = {ZERO};
/** \brief Guarded output storage for the production encoder. */
static uint8_t output[WIRE_LIMIT + ONE] = {ZERO};
/** \brief All bytes present before any rejected encoding. */
static uint8_t pristine[WIRE_LIMIT + ONE] = {ZERO};
/** \brief Blocking write boundary outcome injected by each scenario. */
static int32_t writer_result = WRITE_FULL;
/** \brief Count of entries into the writer. */
static uint32_t writer_calls = ZERO;

/******************************************************************************/
/*                        PRIVATE FUNCTION DEFINITIONS                        */
/******************************************************************************/

/**
 * \brief           Remember an assertion and print a failed expression.
 * \param[in]       condition: Observed result.
 * \param[in]       expression: Quoted expression for reproduction.
 * \param[in]       line: Source line of the check.
 */
static void prv_check(bool condition, const char* expression, uint32_t line)
{
    /* Preserve all independent checks even when one scenario fails. */
    ++checks;
    if (condition == FALSE)
    {
        ++failures;
        (void)fprintf(stderr, "line %" PRIu32 ": %s\n", line, expression);
    }
}

/**
 * \brief           Observe a single complete frame at the fake console.
 * \param[in]       frame: Exact bytes handed to the console in one call.
 * \param[in]       length: Frame size including LF.
 * \return          Number of bytes accepted or an injected error code.
 */
static int32_t prv_writer(const void* frame, uint32_t length)
{
    const uint8_t* bytes = (const uint8_t*)frame;
    int32_t result = writer_result;

    /* Check the complete writer boundary before responding with a synthetic outcome. */
    ++writer_calls;
    CHECK((length > PREFIX) && (length <= WIRE_LIMIT));
    CHECK(bytes[length - ONE] == (uint8_t)'\n');
    CHECK(memcmp(bytes, "SDF1 DEADBEEF ", sizeof("SDF1 DEADBEEF ") - ONE) == ZERO);
    if (writer_result == WRITE_FULL)
    {
        result = (int32_t)length;
    }

    return result;
}

/**
 * \brief           Check the wire domain, including the largest record and its final fragment.
 */
static void prv_test_wire(void)
{
    uint32_t index = ZERO;
    uint32_t offset = ZERO;
    uint32_t payload = ZERO;
    uint32_t encoded = ZERO;

    /* Fill every printable ASCII code in order, including spaces and tildes. */
    for (index = ZERO; index < RECORD_LIMIT; ++index)
    {
        record[index] = (uint8_t)((uint32_t)' ' + (index % ASC_SPAN));
    }

    /* Compare every payload slice independently and preserve the byte after LF. */
    for (index = ZERO; index < PARTS; ++index)
    {
        offset = index * PAYLOAD;
        payload = ((index + ONE) < PARTS) ? PAYLOAD : RECORD_LIMIT - offset;
        (void)memset(output, GUARD, sizeof(output));
        CHECK(bench_sensor_frame_encode(record, RECORD_LIMIT, UINT32_MAX, index, output, WIRE_LIMIT, &encoded) == ZERO);
        CHECK(encoded == PREFIX + payload + ONE);
        CHECK(memcmp(output + PREFIX, record + offset, payload) == ZERO);
        CHECK(output[encoded - ONE] == (uint8_t)'\n');
        CHECK(output[encoded] == GUARD);

        /* Use fixed wire examples for the first and last part metadata. */
        if (index == ZERO)
        {
            CHECK(memcmp(output, "SDF1 FFFFFFFF 00 14 28 ", PREFIX) == ZERO);
        }
        else if (index == PARTS - ONE)
        {
            CHECK(memcmp(output, "SDF1 FFFFFFFF 13 14 07 ", PREFIX) == ZERO);
        }
    }

    /* Check sequence zero and exact capacities for one and two-part records. */
    CHECK(bench_sensor_frame_encode(record, PAYLOAD, ZERO, ZERO, output, WIRE_LIMIT, &encoded) == ZERO);
    CHECK(memcmp(output, "SDF1 00000000 00 01 28 ", PREFIX) == ZERO);
    CHECK(bench_sensor_frame_encode(record, PAYLOAD + ONE, ZERO, ONE, output, PREFIX + TWO, &encoded) == ZERO);
    CHECK(memcmp(output, "SDF1 00000000 01 02 01 ", PREFIX) == ZERO);
}

/**
 * \brief           Challenge argument and capacity guards before writes are committed.
 */
static void prv_test_rejections(void)
{
    uint32_t encoded = INITIAL_SIZE;
    uint8_t saved = record[ZERO];

    /* A caller can retry with usable storage without repairing output from a refused call. */
    (void)memset(pristine, GUARD, sizeof(pristine));
    (void)memcpy(output, pristine, sizeof(output));
    CHECK(bench_sensor_frame_encode(NULL, ONE, ZERO, ZERO, output, WIRE_LIMIT, &encoded) == BENCH_ERROR_ARGUMENT);
    CHECK(bench_sensor_frame_encode(record, ONE, ZERO, ZERO, NULL, WIRE_LIMIT, &encoded) == BENCH_ERROR_ARGUMENT);
    CHECK(bench_sensor_frame_encode(record, ONE, ZERO, ZERO, output, WIRE_LIMIT, NULL) == BENCH_ERROR_ARGUMENT);
    CHECK(bench_sensor_frame_encode(record, ZERO, ZERO, ZERO, output, WIRE_LIMIT, &encoded) == BENCH_ERROR_ARGUMENT);
    CHECK(bench_sensor_frame_encode(record, RECORD_LIMIT + ONE, ZERO, ZERO, output, WIRE_LIMIT, &encoded) ==
          BENCH_ERROR_ARGUMENT);
    CHECK(bench_sensor_frame_encode(record, RECORD_LIMIT, ZERO, UINT32_MAX, output, WIRE_LIMIT, &encoded) ==
          BENCH_ERROR_ARGUMENT);
    CHECK(bench_sensor_frame_encode(record, PAYLOAD, ZERO, ZERO, output, WIRE_LIMIT - ONE, &encoded) ==
          BENCH_ERROR_RANGE);

    /* An embedded delimiter cannot masquerade as a new diagnostic or SDK line. */
    record[ZERO] = (uint8_t)'\n';
    CHECK(bench_sensor_frame_encode(record, ONE, ZERO, ZERO, output, WIRE_LIMIT, &encoded) == BENCH_ERROR_ARGUMENT);
    record[ZERO] = saved;
    CHECK(encoded == INITIAL_SIZE);
    CHECK(memcmp(output, pristine, sizeof(output)) == ZERO);
}

/**
 * \brief           Require one write per emit, exact acceptance and bounded abort accounting.
 */
static void prv_test_writer(void)
{
    bench_sensor_frame_state_t state = {
        .sequence = SCOPE_ID,
        .length = PAYLOAD * TWO + ONE,
    };
    const int32_t bad_writes[] = {
        WRITE_FAILED,
        (int32_t)ZERO,
        (int32_t)(WIRE_LIMIT - ONE),
        (int32_t)(WIRE_LIMIT + ONE),
    };
    uint32_t trial = ZERO;
    uint32_t before = ZERO;

    /* One full callback advances one fragment and retains the immutable record. */
    writer_result = WRITE_FULL;
    before = writer_calls;
    CHECK(bench_sensor_frame_emit(&state, record, output, prv_writer) == ZERO);
    CHECK(writer_calls == before + ONE);
    CHECK(state.index == ONE);
    CHECK(state.length == PAYLOAD * TWO + ONE);
    CHECK(state.dropped == ZERO);
    CHECK(memcmp(output, "SDF1 DEADBEEF 00 03 28 ", PREFIX) == ZERO);

    /* Try each failure class at a noninitial fragment where replay would duplicate bytes. */
    for (trial = ZERO; trial < (uint32_t)(sizeof(bad_writes) / sizeof(bad_writes[ZERO])); ++trial)
    {
        state.length = PAYLOAD * TWO + ONE;
        state.index = ONE;
        writer_result = bad_writes[trial];
        before = writer_calls;
        CHECK(bench_sensor_frame_emit(&state, record, output, prv_writer) == BENCH_ERROR_IO);
        CHECK(writer_calls == before + ONE);
        CHECK(state.sequence == SCOPE_ID);
        CHECK(state.index == ZERO);
        CHECK(state.length == ZERO);
        CHECK(state.dropped == trial + ONE);
        CHECK(bench_sensor_frame_emit(&state, record, output, prv_writer) == BENCH_ERROR_ARGUMENT);
        CHECK(writer_calls == before + ONE);
        bench_sensor_frame_abandon(&state);
        CHECK(state.dropped == trial + ONE);
    }

    /* A final exact write completes a record and an invalid active state counts once. */
    state.length = PAYLOAD + ONE;
    state.index = ONE;
    state.dropped = ZERO;
    writer_result = WRITE_FULL;
    CHECK(bench_sensor_frame_emit(&state, record, output, prv_writer) == ZERO);
    CHECK(state.length == ZERO);
    CHECK(state.index == ZERO);
    CHECK(state.dropped == ZERO);
    CHECK(memcmp(output, "SDF1 DEADBEEF 01 02 01 ", PREFIX) == ZERO);
    before = writer_calls;
    state.length = ONE;
    state.index = THREE;
    CHECK(bench_sensor_frame_emit(&state, record, output, prv_writer) == BENCH_ERROR_ARGUMENT);
    CHECK(writer_calls == before);
    CHECK(state.dropped == ONE);

    /* Saturate the abandon counter even on a new active record at its maximum. */
    state.dropped = UINT32_MAX;
    state.length = ONE;
    bench_sensor_frame_abandon(&state);
    bench_sensor_frame_abandon(NULL);
    CHECK(state.dropped == UINT32_MAX);
    CHECK(state.length == ZERO);
}

/******************************************************************************/
/*                        PUBLIC FUNCTION DEFINITIONS                         */
/******************************************************************************/

/**
 * \brief           Check independently specified frame boundaries and writer invariants.
 * \return          \c 0 if all checks succeed, a test failure code otherwise.
 */
int32_t main(void)
{
    int32_t ret = 0;

    /* Execute all scenarios to record any unrelated failures together. */
    prv_test_wire();
    prv_test_rejections();
    prv_test_writer();
    (void)printf("sensor-frame-independent: %" PRIu32 " checks, %" PRIu32 " failures\n", checks, failures);
    ret = (failures == ZERO) ? (int32_t)ZERO : TEST_FAILED;

    return ret;
}

