#include <assert.h>
#include <pthread.h>

enum { MAX_CLIENTS = 4 };

/* Two distinct source servers each own one client. Both target the same
   stable registry entry, which starts with three of its four slots taken. */
static unsigned short target_count = MAX_CLIENTS - 1;
static unsigned short source_a_count = 1;
static unsigned short source_b_count = 1;

/* All participants use the same lock, initially available. */
static pthread_mutex_t registry_lock = PTHREAD_MUTEX_INITIALIZER;

static void reserve(unsigned short *source_count)
{
    pthread_mutex_lock(&registry_lock);
    if (target_count < MAX_CLIENTS) {
        ++target_count;
        --*source_count;
    }
    assert(target_count <= MAX_CLIENTS);
    pthread_mutex_unlock(&registry_lock);
}

static void *request_a(void *unused)
{
    (void)unused;
    reserve(&source_a_count);
    return 0;
}

int main(void)
{
    pthread_t a;
    pthread_create(&a, 0, request_a, 0);
    reserve(&source_b_count);
    pthread_join(a, 0);

    /* With both requests processed, exactly one source gave up its client. */
    assert(source_a_count + source_b_count == 1);
    assert(target_count == MAX_CLIENTS);
#ifdef CHECK_REACHABILITY
    /* Deliberately false control: can the fourth slot be reserved? */
    assert(target_count < MAX_CLIENTS);
#endif
    return 0;
}
