/*
 * Conservation: a successful move does not lose or duplicate the client.
 *
 * Server A (worker thread) handles "/moovme B" for its one client while server
 * B (main thread) may shut down gracefully at any point.
 *
 *   default            the corrected handler (branch moov-bug)
 *   -DORIGINAL_CODE    the original handler; expected to FAIL
 *   -DCHECK_MOVE_THEN_EXIT, -DCHECK_REFUSED
 *                      false-on-purpose controls; expected to FAIL, showing
 *                      that both outcomes of the race are really explored
 *
 * Assumes: no crashes, and sem_wait() only returns once the lock is held.
 */
#include <assert.h>
#include <pthread.h>

enum { MAX_CLIENTS = 4, B_PORT = 2 };

extern int nondet_int(void);

/* Stands in for the named semaphore; guards the registry. */
static pthread_mutex_t registry_lock = PTHREAD_MUTEX_INITIALIZER;
static int b_port = B_PORT;
static int b_count = 0;
static int a_count = 1;

/* Makes each system call on B's domain socket atomic, as the kernel does. */
static pthread_mutex_t kernel_lock = PTHREAD_MUTEX_INITIALIZER;
static int b_sock_open = 1;
static int b_queue = 0;         /* clients sent to B but not yet received */

/* Written only by A; read by main after the join. */
static int a_alive = 1;
static int a_holds = 1;
static int moved = 0;

/* Written only by B (main). */
static int b_holds = 0;
static int b_disconnected = 0;  /* clients B closed while shutting down */

/* connect() + sendmsg(): fails if B has already closed its socket. */
static int send_client(void)
{
    int ok;
    pthread_mutex_lock(&kernel_lock);
    ok = b_sock_open;
    if (ok)
        ++b_queue;
    pthread_mutex_unlock(&kernel_lock);
    return ok ? 0 : -1;
}

static void *server_a(void *unused)
{
    int accepted = 0;
    (void)unused;

#ifdef ORIGINAL_CODE
    if (b_port == B_PORT) {             /* lookup without the lock */
        pthread_mutex_lock(&registry_lock);
        if (b_count < MAX_CLIENTS) {
            ++b_count;
            --a_count;
            accepted = 1;
        }
        pthread_mutex_unlock(&registry_lock);
    }
    if (accepted) {                     /* transfer without the lock */
        if (send_client() == 0)
            moved = 1;
        else
            a_alive = 0;                /* die("connect") */
        a_holds = 0;
    }
#else
    pthread_mutex_lock(&registry_lock);
    if (b_port == B_PORT && b_count < MAX_CLIENTS) {
        ++b_count;
        if (send_client() == 0) {
            --a_count;
            accepted = 1;
        } else {
            --b_count;
            /* A server found under the lock must still be reachable. */
            assert(0);
        }
    }
    pthread_mutex_unlock(&registry_lock);
    if (accepted) {
        moved = 1;
        a_holds = 0;                    /* close our copy */
    }
#endif
    return 0;
}

static void b_receive(void)
{
    pthread_mutex_lock(&kernel_lock);
    if (b_queue > 0) {
        --b_queue;
        ++b_holds;
    }
    pthread_mutex_unlock(&kernel_lock);
}

static void b_shutdown(void)
{
    pthread_mutex_lock(&registry_lock);
    b_port = 0;
    b_count = 0;
    pthread_mutex_unlock(&registry_lock);

    b_disconnected += b_holds;
    b_holds = 0;

    /* Closing the socket also discards, and so disconnects, queued clients. */
    pthread_mutex_lock(&kernel_lock);
    b_sock_open = 0;
    b_disconnected += b_queue;
    b_queue = 0;
    pthread_mutex_unlock(&kernel_lock);
}

int main(void)
{
    pthread_t a;
    int shuts_down = nondet_int() != 0;

    pthread_create(&a, 0, server_a, 0);
    b_receive();
    if (shuts_down)
        b_shutdown();
    pthread_join(a, 0);
    if (!shuts_down)
        b_receive();

    /* The source server survives whatever the target does. */
    assert(a_alive);

    /* Not lost, not duplicated: exactly one server is responsible for the
       client, or B received it and then disconnected it by shutting down. */
    assert(a_holds + b_holds + b_disconnected == 1);

    /* The client leaves A if and only if the move succeeded. */
    assert(a_holds == !moved);

    /* If B keeps running, the move succeeds and B ends up with the client. */
    assert(shuts_down || b_holds == 1);

    /* The registry agrees, and B's freed entry was left untouched. */
    assert(a_count == a_holds);
    assert(b_count == b_holds);

#ifdef CHECK_MOVE_THEN_EXIT
    assert(!(moved && b_disconnected));
#endif
#ifdef CHECK_REFUSED
    assert(moved);
#endif
    return 0;
}
