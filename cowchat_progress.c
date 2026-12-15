/*
 * Progress: an accepted transfer eventually completes.
 *
 * Deagle checks bounded executions, so "eventually" is stated as a bound: once
 * both handlers have finished, one further event-loop iteration per server is
 * enough to deliver every accepted transfer. Servers A and B move a client to
 * each other at the same time, the case most likely to block.
 *
 *   default              the corrected handler (branch moov-bug)
 *   -DDIE_UNDER_LOCK     a failed transfer calls die() while holding the
 *                        semaphore; expected to FAIL
 *   -DCHECK_REACHABILITY false-on-purpose control; expected to FAIL
 *
 * Also run the default version with --deadlock: in assertion mode, an execution
 * that blocks forever is dropped silently rather than reported.
 *
 * Assumes: fair scheduling, no failures, and neither server shuts down.
 */
#include <assert.h>
#include <pthread.h>

enum { MAX_CLIENTS = 4 };

struct server {
    int count;                  /* guarded by registry_lock */
    int queue;                  /* guarded by kernel_lock */
    int holds;                  /* used only by its server, then by main */
    int accepted;               /* likewise: its outgoing move was accepted */
};

static struct server server_a = { 1, 0, 1, 0 };
static struct server server_b = { 1, 0, 1, 0 };

static pthread_mutex_t registry_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t kernel_lock = PTHREAD_MUTEX_INITIALIZER;

#ifdef DIE_UNDER_LOCK
extern int nondet_int(void);
static int died_holding_lock = 0;       /* ghost, guarded by kernel_lock */
#endif

static void acquire_registry(void)
{
#ifdef DIE_UNDER_LOCK
    /* Waiting for a lock whose owner has exited would block forever. */
    pthread_mutex_lock(&kernel_lock);
    assert(!died_holding_lock);
    pthread_mutex_unlock(&kernel_lock);
#endif
    pthread_mutex_lock(&registry_lock);
}

static void send_client(struct server *to)
{
    pthread_mutex_lock(&kernel_lock);
    /* sendmsg() runs while holding the semaphore, so it must never wait for
       space. At most MAX_CLIENTS clients can be queued to one server. */
    assert(to->queue < MAX_CLIENTS);
    ++to->queue;
    pthread_mutex_unlock(&kernel_lock);
}

static void handle_moovme(struct server *self, struct server *target)
{
    int accepted = 0;

    acquire_registry();
    if (target->count < MAX_CLIENTS) {
        ++target->count;
#ifdef DIE_UNDER_LOCK
        if (nondet_int()) {
            pthread_mutex_lock(&kernel_lock);
            died_holding_lock = 1;
            pthread_mutex_unlock(&kernel_lock);
            return;                     /* exits without releasing the lock */
        }
#endif
        send_client(target);
        --self->count;
        accepted = 1;
    }
    pthread_mutex_unlock(&registry_lock);

    if (accepted) {
        --self->holds;
        self->accepted = 1;
    }
}

/* One pass of the event loop: receives at most one client, as cowchat does. */
static void event_loop_iteration(struct server *self)
{
    int received = 0;
    pthread_mutex_lock(&kernel_lock);
    if (self->queue > 0) {
        --self->queue;
        received = 1;
    }
    pthread_mutex_unlock(&kernel_lock);
    if (received)
        ++self->holds;
}

static void *run_a(void *unused)
{
    (void)unused;
    handle_moovme(&server_a, &server_b);
    event_loop_iteration(&server_a);
    return 0;
}

static void *run_b(void *unused)
{
    (void)unused;
    handle_moovme(&server_b, &server_a);
    event_loop_iteration(&server_b);
    return 0;
}

int main(void)
{
    pthread_t a, b;
    pthread_create(&a, 0, run_a, 0);
    pthread_create(&b, 0, run_b, 0);
    pthread_join(a, 0);
    pthread_join(b, 0);

#ifndef DIE_UNDER_LOCK
#ifdef CHECK_REACHABILITY
    /* Can a transfer still be in flight here? (Yes.) */
    assert(server_a.queue == 0 && server_b.queue == 0);
#endif
    event_loop_iteration(&server_a);
    event_loop_iteration(&server_b);

    /* Both targets had room, so both moves were accepted... */
    assert(server_a.accepted && server_b.accepted);
    /* ...and both completed: nothing is in flight, and the clients swapped. */
    assert(server_a.queue == 0 && server_b.queue == 0);
    assert(server_a.holds == 1 && server_b.holds == 1);
    assert(server_a.count == 1 && server_b.count == 1);
#endif
    return 0;
}
