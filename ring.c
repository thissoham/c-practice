/* ring.c - single-producer / single-consumer lock-free ring buffer (C11
 * atomics). The pattern behind NIC rx/tx rings, DPDK rte_ring (SP/SC mode),
 * and log shippers. */
#include <assert.h>
#include <errno.h>
#include <pthread.h>
#include <stdalign.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#define CACHE_LINE 64

typedef struct spsc_ring {
    alignas(CACHE_LINE) _Atomic size_t head;  /* next slot to read  (consumer writes) */
    alignas(CACHE_LINE) _Atomic size_t tail;  /* next slot to write (producer writes) */
    alignas(CACHE_LINE) size_t mask;          /* capacity - 1, read-only after init */
    void **slots;
} spsc_ring_t;

int ring_init(spsc_ring_t *r, size_t capacity)
{
    if (!r || capacity < 2 || (capacity & (capacity - 1)))
        return -EINVAL;                       /* power of two: index = i & mask */
    r->slots = calloc(capacity, sizeof *r->slots);
    if (!r->slots)
        return -ENOMEM;
    r->mask = capacity - 1;
    atomic_init(&r->head, 0);
    atomic_init(&r->tail, 0);
    return 0;
}

void ring_destroy(spsc_ring_t *r)
{
    free(r->slots);
    r->slots = NULL;
}

/* Producer only. head/tail grow forever; unsigned wraparound keeps
 * (tail - head) correct, so all `capacity` slots are usable. */
bool ring_push(spsc_ring_t *r, void *item)
{
    size_t tail = atomic_load_explicit(&r->tail, memory_order_relaxed); /* own index */
    size_t head = atomic_load_explicit(&r->head, memory_order_acquire); /* sees consumer's frees */

    if (tail - head > r->mask)
        return false;                                  /* full */
    r->slots[tail & r->mask] = item;
    atomic_store_explicit(&r->tail, tail + 1, memory_order_release);    /* publish slot */
    return true;
}

/* Consumer only. */
bool ring_pop(spsc_ring_t *r, void **item)
{
    size_t head = atomic_load_explicit(&r->head, memory_order_relaxed);
    size_t tail = atomic_load_explicit(&r->tail, memory_order_acquire); /* sees slot write */

    if (head == tail)
        return false;                                  /* empty */
    *item = r->slots[head & r->mask];
    atomic_store_explicit(&r->head, head + 1, memory_order_release);    /* give slot back */
    return true;
}

/* ---------- test: producer pushes 1..N, consumer must see them in order ---------- */
#define N 2000000UL
static spsc_ring_t g_ring;

static void *producer(void *arg)
{
    (void)arg;
    for (uintptr_t i = 1; i <= N; i++)
        while (!ring_push(&g_ring, (void *)i))
            ;   /* real code: back off / sched_yield / drop + count */
    return NULL;
}

static void *consumer(void *arg)
{
    uintptr_t expect = 1;
    void *v;
    (void)arg;
    while (expect <= N) {
        if (ring_pop(&g_ring, &v)) {
            if ((uintptr_t)v != expect) {
                fprintf(stderr, "out of order: got %lu want %lu\n",
                        (unsigned long)(uintptr_t)v, (unsigned long)expect);
                abort();
            }
            expect++;
        }
    }
    return NULL;
}

int main(void)
{
    pthread_t p, c;
    assert(ring_init(&g_ring, 3) == -EINVAL);
    assert(ring_init(&g_ring, 1024) == 0);
    assert(pthread_create(&c, NULL, consumer, NULL) == 0);
    assert(pthread_create(&p, NULL, producer, NULL) == 0);
    pthread_join(p, NULL);
    pthread_join(c, NULL);
    ring_destroy(&g_ring);

    spsc_ring_t r;
    void *v;
    assert(ring_init(&r, 4) == 0);
    for (uintptr_t i = 0; i < 4; i++)
        assert(ring_push(&r, (void *)i));
    assert(!ring_push(&r, (void *)9));     /* all 4 slots usable, then full */
    assert(ring_pop(&r, &v) && v == (void *)0);
    ring_destroy(&r);
    puts("ring: OK");
    return 0;
}
