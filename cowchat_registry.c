/*
 * Registry consistency: counts agree with the logical allocation of clients,
 * subject to the protocol's intermediate states.
 *
 * Servers A and C each try to move one client to B, which starts with three of
 * its four slots taken. Meanwhile B accepts a new client or loses one. Any
 * transfer may fail.
 *
 *   count(B) == clients held by B + clients queued to B + slots reserved at B
 *
 *   default              the corrected handler (branch moov-bug)
 *   -DORIGINAL_CODE      sendmsg() failure ignored; expected to FAIL (slot leak)
 *   -DCHECK_REACHABILITY false-on-purpose control; expected to FAIL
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

static pthread_mutex_t kernel_lock = PTHREAD_MUTEX_INITIALIZER;
static int b_queue = 0;
static int b_reserved = 0;      /* ghost: reserved, but not yet sent */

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

    pthread_create(&a, 0, server_a, 0);
    pthread_create(&c, 0, server_c, 0);

    if (nondet_int())
        b_accept();
    else
        b_client_disconnects();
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

#ifdef CHECK_REACHABILITY
    /* Can both moves succeed? (Yes, if B's client disconnects first.) */
    assert(a_holds + c_holds > 0);
#endif
    return 0;
}
