/* spinlock.c - test-and-test-and-set spinlock, atomic counter, CAS loop,
 * and a lock-free (Treiber) stack push. C11 <stdatomic.h>. */
#include <assert.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

#if defined(__x86_64__) || defined(__i386__)
#define cpu_relax() __builtin_ia32_pause()   /* PAUSE: saves power, helps SMT sibling */
#else
#define cpu_relax() ((void)0)
#endif

typedef struct { atomic_bool locked; } spinlock_t;

static inline void spin_init(spinlock_t *s) { atomic_init(&s->locked, false); }

static inline void spin_lock(spinlock_t *s)
{
    for (;;) {
        /* try the expensive RMW only when it looks free */
        if (!atomic_exchange_explicit(&s->locked, true, memory_order_acquire))
            return;
        /* spin on a plain load: stays in our cache, no line ping-pong */
        while (atomic_load_explicit(&s->locked, memory_order_relaxed))
            cpu_relax();
    }
}

static inline bool spin_trylock(spinlock_t *s)
{
    return !atomic_load_explicit(&s->locked, memory_order_relaxed) &&
           !atomic_exchange_explicit(&s->locked, true, memory_order_acquire);
}

static inline void spin_unlock(spinlock_t *s)
{
    atomic_store_explicit(&s->locked, false, memory_order_release);
}

/* CAS loop: atomically raise *p to v if v is larger. */
static void atomic_max(_Atomic uint64_t *p, uint64_t v)
{
    uint64_t cur = atomic_load_explicit(p, memory_order_relaxed);
    while (cur < v &&
           !atomic_compare_exchange_weak_explicit(p, &cur, v, memory_order_relaxed,
                                                  memory_order_relaxed))
        ;   /* on failure cur is reloaded for us */
}

/* Treiber stack push. Pop is where ABA bites: see the doc. */
struct snode { struct snode *next; int v; };
static _Atomic(struct snode *) g_top;

static void stack_push(struct snode *n)
{
    struct snode *old = atomic_load_explicit(&g_top, memory_order_relaxed);
    do {
        n->next = old;
    } while (!atomic_compare_exchange_weak_explicit(&g_top, &old, n, memory_order_release,
                                                    memory_order_relaxed));
}

/* ---------- tests ---------- */
#define THREADS 4
#define ITERS 200000

static spinlock_t g_lock;
static long g_plain_counter;              /* protected by g_lock */
static _Atomic long g_atomic_counter;     /* no lock needed */
static _Atomic uint64_t g_max;
static struct snode g_nodes[THREADS][1000];

static void *work(void *arg)
{
    intptr_t id = (intptr_t)arg;
    for (int i = 0; i < ITERS; i++) {
        spin_lock(&g_lock);
        g_plain_counter++;
        spin_unlock(&g_lock);
        atomic_fetch_add_explicit(&g_atomic_counter, 1, memory_order_relaxed);
        atomic_max(&g_max, (uint64_t)(id * ITERS + i));
    }
    for (int i = 0; i < 1000; i++) {
        g_nodes[id][i].v = 1;
        stack_push(&g_nodes[id][i]);
    }
    return NULL;
}

int main(void)
{
    pthread_t th[THREADS];
    spin_init(&g_lock);
    assert(spin_trylock(&g_lock) && !spin_trylock(&g_lock));
    spin_unlock(&g_lock);
    for (intptr_t i = 0; i < THREADS; i++)
        assert(pthread_create(&th[i], NULL, work, (void *)i) == 0);
    for (int i = 0; i < THREADS; i++)
        pthread_join(th[i], NULL);
    assert(g_plain_counter == (long)THREADS * ITERS);
    assert(g_atomic_counter == (long)THREADS * ITERS);
    assert(g_max == (uint64_t)(THREADS * ITERS - 1));
    int n = 0;
    for (struct snode *p = atomic_load(&g_top); p; p = p->next)
        n += p->v;
    assert(n == THREADS * 1000);
    puts("spinlock: OK");
    return 0;
}
