/**
 * \file            bench_network.c
 * \brief           Static network state transitions and callback mailbox.
 *
 * One serialized SDK event task produces events; one service task consumes them.
 * HTTP only copies the aligned public view through one lock-free 32-bit CAS.
 * uint32 indices wrap modulo their width with a bounded difference of four.
 * Service timestamps are monotonic uint64 microseconds; every new deadline is
 * checked before mutation. These pure functions neither block nor access SDK,
 * peripheral, DMA or heap resources. Event copies have native layout only in
 * private RAM; IPv4 is bounded text and no binary endian contract is exposed.
 */

/******************************************************************************/
/*                                  INCLUDES                                  */
/******************************************************************************/

#include "bench_network.h"

#include <limits.h>
#include <string.h>

/******************************************************************************/
/*                              PRIVATE DEFINES                               */
/******************************************************************************/

/* ----------------------------- VALUE DEFINES ------------------------------ */

#define NETWORK_ZERO UINT32_C(0)           /* Initial index, count or timestamp low value. */
#define NETWORK_ONE UINT32_C(1)            /* One increment or ring displacement. */
#define NETWORK_TEXT_TERMINATOR UINT8_C(0) /* Required string terminator value. */

/******************************************************************************/
/*                        PRIVATE FUNCTION PROTOTYPES                         */
/******************************************************************************/

static void prv_saturate(uint32_t* value);
static void prv_clear_ipv4(bench_network_view_t* view);
static int32_t prv_add_time(uint64_t base_us, uint64_t interval_us, uint64_t* result_us);
static int32_t prv_transition_down(bench_network_t* network, uint64_t now_us);
static int32_t prv_apply_event(bench_network_t* network, const bench_network_event_t* event, uint64_t now_us);
static bool prv_try_view_lock(bench_network_t* network);
static void prv_view_unlock(bench_network_t* network);

/******************************************************************************/
/*                       PRIVATE FUNCTION DEFINITIONS                         */
/******************************************************************************/

/**
 * \brief           Increment a count without wrapping.
 * \param[in,out]   value: Counter to increment.
 */
static void prv_saturate(uint32_t* value)
{
    /* Preserve the terminal saturated value. */
    if (*value < UINT32_MAX)
    {
        ++(*value);
    }
}

/**
 * \brief           Remove a public IPv4 address from a copied view.
 * \param[in,out]   view: View to clear.
 */
static void prv_clear_ipv4(bench_network_view_t* view)
{
    /* Ensure that every public no-address view has a stable empty string. */
    (void)memset(view->ipv4, NETWORK_TEXT_TERMINATOR, sizeof(view->ipv4));
    view->ipv4_present = FALSE;
}

/**
 * \brief           Add a finite interval without wrapping a monotonic deadline.
 * \param[in]       base_us: Current monotonic service time.
 * \param[in]       interval_us: Bounded delay to add.
 * \param[out]      result_us: Exactly representable deadline on success.
 * \return          `0` on success, an error code otherwise.
 */
static int32_t prv_add_time(uint64_t base_us, uint64_t interval_us, uint64_t* result_us)
{
    int32_t ret = 0;

    /* Validate the destination before checking the unsigned time domain. */
    if (result_us == NULL)
    {
        ret = BENCH_ERROR_ARGUMENT;
    }

    /* Reject overflow instead of scheduling an immediate wrapped retry. */
    if ((ret == 0) && (base_us > (UINT64_MAX - interval_us)))
    {
        ret = BENCH_ERROR_OVERFLOW;
    }

    /* Store only an exactly representable deadline. */
    if (ret == 0)
    {
        *result_us = base_us + interval_us;
    }

    return ret;
}

/**
 * \brief           Transition the service state to DOWN and schedule a retry.
 * \param[in,out]   network: Service-owned network state.
 * \param[in]       now_us: Current monotonic service time.
 * \return          `0` on success, an error code otherwise.
 */
static int32_t prv_transition_down(bench_network_t* network, uint64_t now_us)
{
    uint64_t retry_due_us = NETWORK_ZERO;
    int32_t ret = 0;

    /* Calculate the next bounded retry before modifying visible state. */
    ret = prv_add_time(now_us, BENCH_NETWORK_RETRY_US, &retry_due_us);

    /* Invalidate public address before a future connection request. */
    if (ret == 0)
    {
        network->state = BENCH_NETWORK_DOWN;
        network->published.state = BENCH_NETWORK_DOWN;
        network->published.changed_us = now_us;
        network->retry_due_us = retry_due_us;
        network->state_deadline_us = NETWORK_ZERO;
        network->connect_requested = FALSE;
        prv_clear_ipv4(&network->published);
    }

    return ret;
}

/**
 * \brief           Attempt one non-blocking public-view ownership claim.
 * \param[in,out]   network: Network storage containing the lock.
 * \return          `TRUE` when this caller owns the public view.
 */
static bool prv_try_view_lock(bench_network_t* network)
{
    uint32_t expected = BENCH_PUBLICATION_FREE;
    bool claimed = FALSE;

    /* Use the same single strong compare-exchange policy as snapshot copies. */
    claimed = atomic_compare_exchange_strong_explicit(&network->view_lock, &expected, BENCH_PUBLICATION_BUSY,
                                                      memory_order_acquire, memory_order_relaxed);

    return claimed;
}

/**
 * \brief           Release public-view ownership after one bounded operation.
 * \param[in,out]   network: Network storage containing the lock.
 */
static void prv_view_unlock(bench_network_t* network)
{
    /* Publish the completed view before allowing a concurrent HTTP reader. */
    atomic_store_explicit(&network->view_lock, BENCH_PUBLICATION_FREE, memory_order_release);
}

/**
 * \brief           Apply one state-appropriate event while the service owns the public view.
 * \param[in,out]   network: Exclusively claimed service state.
 * \param[in]       event: Bounded normalized callback event.
 * \param[in]       now_us: Current monotonic service time.
 * \return          `0` on success, an error code otherwise.
 */
static int32_t prv_apply_event(bench_network_t* network, const bench_network_event_t* event, uint64_t now_us)
{
    uint64_t deadline_us = NETWORK_ZERO;
    int32_t ret = 0;
    bool start = FALSE;
    bool connected = FALSE;

    /* Ignore delayed notifications that cannot belong to the currently admitted attempt. */
    start = ((event->type == BENCH_NETWORK_EVENT_START) && (network->state == BENCH_NETWORK_DOWN) &&
             (now_us >= network->retry_due_us));
    connected = ((event->type == BENCH_NETWORK_EVENT_CONNECTED) && (network->state == BENCH_NETWORK_CONNECTING));

    /* Prove the next deadline is representable before mutating any public value. */
    if ((start == TRUE) || (connected == TRUE))
    {
        ret = prv_add_time(now_us, BENCH_NETWORK_CONNECT_TIMEOUT_US, &deadline_us);
    }

    /* Apply at most one state transition without calling any SDK service. */
    if (ret == 0)
    {
        switch (event->type)
        {
            case BENCH_NETWORK_EVENT_START:
                if (start == TRUE)
                {
                    network->state = BENCH_NETWORK_CONNECTING;
                    network->published.state = BENCH_NETWORK_CONNECTING;
                    network->published.changed_us = now_us;
                    network->state_deadline_us = deadline_us;
                    network->connect_requested = TRUE;
                    prv_clear_ipv4(&network->published);
                }
                break;

            case BENCH_NETWORK_EVENT_CONNECTED:
                if (connected == TRUE)
                {
                    network->state = BENCH_NETWORK_WAIT_IP;
                    network->published.state = BENCH_NETWORK_WAIT_IP;
                    network->published.changed_us = now_us;
                    network->state_deadline_us = deadline_us;
                    network->connect_requested = FALSE;
                }
                break;

            case BENCH_NETWORK_EVENT_GOT_IPV4:
                if ((network->state == BENCH_NETWORK_WAIT_IP) || (network->state == BENCH_NETWORK_READY))
                {
                    network->state = BENCH_NETWORK_READY;
                    network->published.state = BENCH_NETWORK_READY;
                    network->published.changed_us = now_us;
                    network->state_deadline_us = NETWORK_ZERO;
                    network->connect_requested = FALSE;
                    (void)memcpy(network->published.ipv4, event->ipv4, sizeof(network->published.ipv4));
                    network->published.ipv4[BENCH_NETWORK_IPV4_TEXT_BYTES - NETWORK_ONE] = NETWORK_TEXT_TERMINATOR;
                    network->published.ipv4_present = TRUE;
                }
                break;

            case BENCH_NETWORK_EVENT_DISCONNECTED:
            case BENCH_NETWORK_EVENT_LOST_IPV4:
                ret = prv_transition_down(network, now_us);
                if (ret == 0)
                {
                    prv_saturate(&network->published.reconnect_count);
                }
                break;

            default:
                ret = BENCH_ERROR_ARGUMENT;
                break;
        }
    }

    return ret;
}

/******************************************************************************/
/*                       PUBLIC FUNCTION DEFINITIONS                          */
/******************************************************************************/

/**
 * \brief           Initialize one static station state and callback mailbox.
 * \param[out]      network: Caller-owned network storage.
 * \param[in]       now_us: Current monotonic service time.
 * \return          `0` on success, an error code otherwise.
 */
int32_t bench_network_init(bench_network_t* network, uint64_t now_us)
{
    int32_t ret = 0;

    /* Validate caller-owned storage. */
    if (network == NULL)
    {
        ret = BENCH_ERROR_ARGUMENT;
    }

    /* Initialize all static values and release both mailbox indices. */
    if (ret == 0)
    {
        (void)memset(network, NETWORK_ZERO, sizeof(*network));
        atomic_init(&network->mailbox.producer, NETWORK_ZERO);
        atomic_init(&network->mailbox.consumer, NETWORK_ZERO);
        atomic_init(&network->mailbox.overflow, NETWORK_ZERO);
        atomic_init(&network->view_lock, BENCH_PUBLICATION_FREE);
        network->state = BENCH_NETWORK_DOWN;
        network->published.state = BENCH_NETWORK_DOWN;
        network->published.changed_us = now_us;
        network->retry_due_us = now_us;
        prv_clear_ipv4(&network->published);
    }

    return ret;
}

/**
 * \brief           Publish one SDK callback event without waiting or allocation.
 * \param[in,out]   mailbox: Static single-producer/single-consumer mailbox.
 * \param[in]       event: Fully copied callback event.
 * \return          `0` on success, `BENCH_ERROR_BUSY` when the mailbox is full.
 */
int32_t bench_network_post_event(bench_network_mailbox_t* mailbox, const bench_network_event_t* event)
{
    uint32_t producer = NETWORK_ZERO;
    uint32_t consumer = NETWORK_ZERO;
    uint32_t next = NETWORK_ZERO;
    int32_t ret = 0;

    /* Validate the callback input before accessing its mailbox. */
    if ((mailbox == NULL) || (event == NULL) || (event->type > BENCH_NETWORK_EVENT_LOST_IPV4))
    {
        ret = BENCH_ERROR_ARGUMENT;
    }

    /* Publish one copied slot only when the consumer leaves capacity. */
    if (ret == 0)
    {
        producer = atomic_load_explicit(&mailbox->producer, memory_order_relaxed);
        consumer = atomic_load_explicit(&mailbox->consumer, memory_order_acquire);
        next = producer + NETWORK_ONE;
        if ((uint32_t)(producer - consumer) >= BENCH_NETWORK_MAILBOX_CAPACITY)
        {
            atomic_store_explicit(&mailbox->overflow, NETWORK_ONE, memory_order_release);
            ret = BENCH_ERROR_BUSY;
        }
    }

    /* Copy and release the event to the single service consumer. */
    if (ret == 0)
    {
        mailbox->events[producer % BENCH_NETWORK_MAILBOX_CAPACITY] = *event;
        mailbox->events[producer % BENCH_NETWORK_MAILBOX_CAPACITY].ipv4[BENCH_NETWORK_IPV4_TEXT_BYTES - NETWORK_ONE] =
            NETWORK_TEXT_TERMINATOR;
        atomic_store_explicit(&mailbox->producer, next, memory_order_release);
    }

    return ret;
}

/**
 * \brief           Apply one normalized callback event in service context.
 * \param[in,out]   network: Service-owned network state.
 * \param[in]       event: Event removed from the mailbox.
 * \param[in]       now_us: Current monotonic service time.
 * \return          `0` on success, an error code otherwise.
 */
int32_t bench_network_on_event(bench_network_t* network, const bench_network_event_t* event, uint64_t now_us)
{
    int32_t ret = 0;
    bool view_claimed = FALSE;

    /* Validate storage and the finite event domain before claiming shared data. */
    if ((network == NULL) || (event == NULL) || (event->type > BENCH_NETWORK_EVENT_LOST_IPV4))
    {
        ret = BENCH_ERROR_ARGUMENT;
    }

    /* Refuse contention with one CAS and leave all service state unchanged. */
    if (ret == 0)
    {
        view_claimed = prv_try_view_lock(network);
        if (view_claimed == FALSE)
        {
            ret = BENCH_ERROR_BUSY;
        }
    }

    /* Update the public and owner-only state under the same short claim. */
    if (ret == 0)
    {
        ret = prv_apply_event(network, event, now_us);
    }

    /* Release only ownership acquired by this invocation, including error paths. */
    if (view_claimed == TRUE)
    {
        prv_view_unlock(network);
    }

    return ret;
}

/**
 * \brief           Consume bounded callback work and request a future reconnect.
 * \param[in,out]   network: Service-owned network state.
 * \param[in]       now_us: Current monotonic service time.
 * \return          `0` on success, an error code otherwise.
 */
int32_t bench_network_step(bench_network_t* network, uint64_t now_us)
{
    bench_network_event_t event = {.type = BENCH_NETWORK_EVENT_LOST_IPV4};
    uint64_t deadline_us = NETWORK_ZERO;
    uint32_t producer = NETWORK_ZERO;
    uint32_t consumer = NETWORK_ZERO;
    uint32_t count = NETWORK_ZERO;
    int32_t ret = 0;
    bool view_claimed = FALSE;
    bool overflow = FALSE;

    /* Validate the caller-owned service state. */
    if (network == NULL)
    {
        ret = BENCH_ERROR_ARGUMENT;
    }

    /* Claim before consuming any event so contention never silently loses a callback. */
    if (ret == 0)
    {
        view_claimed = prv_try_view_lock(network);
        if (view_claimed == FALSE)
        {
            ret = BENCH_ERROR_BUSY;
        }
    }

    /* Convert mailbox loss to DOWN and discard every potentially stale queued address. */
    if (ret == 0)
    {
        overflow = (atomic_load_explicit(&network->mailbox.overflow, memory_order_acquire) != NETWORK_ZERO);
        if (overflow == TRUE)
        {
            ret = prv_apply_event(network, &event, now_us);
            if (ret == 0)
            {
                /* Clear loss first: a new producer overflow must remain visible for the next step. */
                (void)atomic_exchange_explicit(&network->mailbox.overflow, NETWORK_ZERO, memory_order_acq_rel);
                consumer = atomic_load_explicit(&network->mailbox.producer, memory_order_acquire);
                atomic_store_explicit(&network->mailbox.consumer, consumer, memory_order_release);
                network->state_uncertain = FALSE;
            }
        }
    }

    /* Consume a fixed producer snapshot, committing a slot only after successful application. */
    if ((ret == 0) && (overflow == FALSE))
    {
        consumer = atomic_load_explicit(&network->mailbox.consumer, memory_order_relaxed);
        producer = atomic_load_explicit(&network->mailbox.producer, memory_order_acquire);
        for (count = NETWORK_ZERO; (ret == 0) && (consumer != producer) && (count < BENCH_NETWORK_MAILBOX_CAPACITY);
             ++count)
        {
            event = network->mailbox.events[consumer % BENCH_NETWORK_MAILBOX_CAPACITY];
            ret = prv_apply_event(network, &event, now_us);
            if (ret == 0)
            {
                ++consumer;
                atomic_store_explicit(&network->mailbox.consumer, consumer, memory_order_release);
            }
        }
    }

    /* Compute a representable association deadline before scheduling one platform request. */
    if ((ret == 0) && (network->state == BENCH_NETWORK_DOWN) && (now_us >= network->retry_due_us))
    {
        ret = prv_add_time(now_us, BENCH_NETWORK_CONNECT_TIMEOUT_US, &deadline_us);
        if (ret == 0)
        {
            network->state = BENCH_NETWORK_CONNECTING;
            network->published.state = BENCH_NETWORK_CONNECTING;
            network->published.changed_us = now_us;
            network->state_deadline_us = deadline_us;
            network->connect_requested = TRUE;
            prv_clear_ipv4(&network->published);
        }
    }

    /* Return expired association or DHCP waits to a checked finite retry deadline. */
    if ((ret == 0) && ((network->state == BENCH_NETWORK_CONNECTING) || (network->state == BENCH_NETWORK_WAIT_IP)) &&
        (now_us >= network->state_deadline_us))
    {
        ret = prv_transition_down(network, now_us);
        if (ret == 0)
        {
            prv_saturate(&network->published.reconnect_count);
        }
    }

    /* Publish all state mutations together and release admission on every claimed path. */
    if (view_claimed == TRUE)
    {
        prv_view_unlock(network);
    }

    return ret;
}

/**
 * \brief           Copy one public network view through its mailbox ownership boundary.
 * \param[in,out]   network: Service-owned state with stable public view.
 * \param[out]      destination: Caller-owned copied view.
 * \return          `0` on success, an error code otherwise.
 */
int32_t bench_network_copy_view(bench_network_t* network, bench_network_view_t* destination)
{
    int32_t ret = 0;

    /* Validate caller-owned output and the service binding. */
    if ((network == NULL) || (destination == NULL))
    {
        ret = BENCH_ERROR_ARGUMENT;
    }

    /* Take a single non-blocking copy admission before reading the shared view. */
    if ((ret == 0) && (prv_try_view_lock(network) == FALSE))
    {
        ret = BENCH_ERROR_BUSY;
    }

    /* Copy then release the public view before any HTTP formatting. */
    if (ret == 0)
    {
        *destination = network->published;
        prv_view_unlock(network);
    }

    return ret;
}

