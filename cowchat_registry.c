/*
 * Registry consistency: counts agree with the logical allocation of clients,
 * subject to the protocol's intermediate states.
 *
 * Servers A and C each try to move one client to B, which starts with three or
 * four of its four slots taken. Meanwhile B accepts a new client, loses one, or
 * moves one out to D, an otherwise idle server. Any transfer may fail.
 *
 *   count(B) == clients held by B + clients queued to B + slots reserved at B
 *
 *   default              the corrected handler (branch moov-bug)
 *   -DORIGINAL_CODE      sendmsg() failure ignored; expected to FAIL (slot leak)
 *   -DCHECK_REACHABILITY, -DCHECK_SLOT_REUSE
 *                        false-on-purpose controls; expected to FAIL
 *
 * B does not shut down here; cowchat_conservation.c covers that.
 */
#include <assert.h>
#include <pthread.h>

enum { MAX_CLIENTS = 4, B_START = 3 };

extern int nondet_int(void);

static pthread_mutex_t registry_lock = PTHREAD_MUTEX_INITIALIZER;
static int a_count = 1;
static int b_count = B_START;
static int c_count = 1;
static int d_count = 0;

static pthread_mutex_t kernel_lock = PTHREAD_MUTEX_INITIALIZER;
static int b_queue = 0;
static int b_reserved = 0;      /* ghost: reserved, but not yet sent */
static int d_queue = 0;

/* Each is written only by its own server; main is server B. */
static int a_holds = 1;
static int c_holds = 1;
static int b_holds = B_START;

static void ghost_reserve(void)
{
    pthread_mutex_lock(&kernel_lock);
    ++b_reserved;
    pthread_mutex_unlock(&kernel_lock);
}

/* Resolve a reservation: the client is queued, or the send fails. */
static int send_client(void)
{
    int fails = nondet_int() != 0;
    pthread_mutex_lock(&kernel_lock);
    --b_reserved;
    if (!fails)
        ++b_queue;
    pthread_mutex_unlock(&kernel_lock);
    return fails ? -1 : 0;
}

static void moov_to_b(int *source_count, int *source_holds)
{
    int accepted = 0;

    pthread_mutex_lock(&registry_lock);
    if (b_count < MAX_CLIENTS) {
        ++b_count;
        ghost_reserve();
#ifdef ORIGINAL_CODE
        --*source_count;
        accepted = 1;
#else
        if (send_client() == 0) {
            --*source_count;
            accepted = 1;
        } else {
            --b_count;                  /* undo the reservation */
        }
#endif
    }
    pthread_mutex_unlock(&registry_lock);

    if (accepted) {
#ifdef ORIGINAL_CODE
        (void)send_client();            /* only perror() on failure */
#endif
        *source_holds = 0;
    }
}

static void *server_a(void *unused)
{
    (void)unused;
    moov_to_b(&a_count, &a_holds);
    return 0;
}

static void *server_c(void *unused)
{
    (void)unused;
    moov_to_b(&c_count, &c_holds);
    return 0;
}

static void b_accept(void)
{
    int can_accept = 0;
    pthread_mutex_lock(&registry_lock);
    if (b_count < MAX_CLIENTS) {
        ++b_count;
        can_accept = 1;
    }
    pthread_mutex_unlock(&registry_lock);
    if (can_accept) {
        assert(b_holds < MAX_CLIENTS);  /* cowchat: assert(free_slot != -1) */
        ++b_holds;
    }
}

static void b_client_disconnects(void)
{
    --b_holds;
    pthread_mutex_lock(&registry_lock);
    --b_count;
    pthread_mutex_unlock(&registry_lock);
}

/* Returns 0 if the client was queued to D, -1 if the send failed. */
static int send_client_to_d(void)
{
    if (nondet_int())
        return -1;
    pthread_mutex_lock(&kernel_lock);
    ++d_queue;
    pthread_mutex_unlock(&kernel_lock);
    return 0;
}

/* Unlike a disconnect, a move out lowers b_count before B drops the client, so
   another server can claim the slot while B still holds it. */
static void b_moov_out(void)
{
    int accepted = 0;

    pthread_mutex_lock(&registry_lock);
    if (d_count < MAX_CLIENTS) {
        ++d_count;
#ifdef ORIGINAL_CODE
        --b_count;
        accepted = 1;
#else
        if (send_client_to_d() == 0) {
            --b_count;
            accepted = 1;
        } else {
            --d_count;                  /* undo the reservation */
        }
#endif
    }
    pthread_mutex_unlock(&registry_lock);

    if (accepted) {
#ifdef ORIGINAL_CODE
        (void)send_client_to_d();       /* only perror() on failure */
#endif
#ifdef CHECK_SLOT_REUSE
        /* Can a client be on its way to the slot B has yet to clear? (Yes.) */
        pthread_mutex_lock(&kernel_lock);
        assert(b_holds + b_queue <= MAX_CLIENTS);
        pthread_mutex_unlock(&kernel_lock);
#endif
        --b_holds;
    }
}

static void b_receive(void)
{
    int received = 0;
    pthread_mutex_lock(&kernel_lock);
    if (b_queue > 0) {
        --b_queue;
        received = 1;
    }
    pthread_mutex_unlock(&kernel_lock);
    if (received) {
        assert(b_holds < MAX_CLIENTS);  /* cowchat: assert(free_slot != -1) */
        ++b_holds;
    }
}

/* Called by B between events, when it is not itself in an intermediate state. */
static void check_registry(void)
{
    pthread_mutex_lock(&registry_lock);
    pthread_mutex_lock(&kernel_lock);
    assert(b_count == b_holds + b_queue + b_reserved);
    assert(b_count <= MAX_CLIENTS);
#ifndef ORIGINAL_CODE
    /* Reserve-and-send is one critical section, so no reservation is ever
       visible to another server. */
    assert(b_reserved == 0);
#endif
    pthread_mutex_unlock(&kernel_lock);
    pthread_mutex_unlock(&registry_lock);
}

int main(void)
{
    pthread_t a, c;

    if (nondet_int()) {                 /* B may start full */
        b_count = MAX_CLIENTS;
        b_holds = MAX_CLIENTS;
    }

    pthread_create(&a, 0, server_a, 0);
    pthread_create(&c, 0, server_c, 0);

    if (nondet_int())
        b_accept();
    else if (nondet_int())
        b_client_disconnects();
    else
        b_moov_out();
    check_registry();
    b_receive();
    check_registry();

    pthread_join(a, 0);
    pthread_join(c, 0);
    b_receive();
    b_receive();

    /* Once nothing is in flight, every count is exact. */
    check_registry();
    assert(b_queue == 0);
    assert(b_count == b_holds);
    assert(a_count == a_holds);
    assert(c_count == c_holds);
    assert(d_count == d_queue);         /* D has not received its client yet */

#ifdef CHECK_REACHABILITY
    /* Can both moves succeed? (Yes, if B frees a slot first.) */
    assert(a_holds + c_holds > 0);
#endif
    return 0;
}
