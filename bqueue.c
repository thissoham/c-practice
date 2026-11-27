/* bqueue.c - bounded blocking MPMC queue (mutex + 2 condvars) with clean
 * shutdown. The producer-consumer question, done properly. */
#include <assert.h>
#include <errno.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

typedef struct bqueue {
    pthread_mutex_t lock;
    pthread_cond_t not_empty;
    pthread_cond_t not_full;
    void **buf;
    size_t cap, head, count;
    bool closed;
} bqueue_t;

int bq_init(bqueue_t *q, size_t cap)
{
    int rc;

    if (!q || cap == 0)
        return -EINVAL;
    q->buf = calloc(cap, sizeof *q->buf);
    if (!q->buf)
        return -ENOMEM;
    if ((rc = pthread_mutex_init(&q->lock, NULL)) != 0)
        goto err_buf;
    if ((rc = pthread_cond_init(&q->not_empty, NULL)) != 0)
        goto err_mutex;
    if ((rc = pthread_cond_init(&q->not_full, NULL)) != 0)
        goto err_cond;
    q->cap = cap;
    q->head = q->count = 0;
    q->closed = false;
    return 0;

err_cond:                 /* unwind in reverse order of acquisition */
    pthread_cond_destroy(&q->not_empty);
err_mutex:
    pthread_mutex_destroy(&q->lock);
err_buf:
    free(q->buf);
    return -rc;
}

/* Only after all threads using q have been joined. */
void bq_destroy(bqueue_t *q)
{
    pthread_cond_destroy(&q->not_full);
    pthread_cond_destroy(&q->not_empty);
    pthread_mutex_destroy(&q->lock);
    free(q->buf);
}

/* Blocks while full. Returns 0, or -EPIPE if the queue was closed. */
int bq_push(bqueue_t *q, void *item)
{
    pthread_mutex_lock(&q->lock);
    while (q->count == q->cap && !q->closed)   /* WHILE: spurious wakeups + stolen slots */
        pthread_cond_wait(&q->not_full, &q->lock);
    if (q->closed) {
        pthread_mutex_unlock(&q->lock);
        return -EPIPE;
    }
    q->buf[(q->head + q->count) % q->cap] = item;
    q->count++;
    pthread_cond_signal(&q->not_empty);         /* one item -> wake one consumer */
    pthread_mutex_unlock(&q->lock);
    return 0;
}

/* Blocks while empty. Returns 0, or -EPIPE once closed AND drained. */
int bq_pop(bqueue_t *q, void **item)
{
    pthread_mutex_lock(&q->lock);
    while (q->count == 0 && !q->closed)
        pthread_cond_wait(&q->not_empty, &q->lock);
    if (q->count == 0) {                        /* closed and drained */
        pthread_mutex_unlock(&q->lock);
        return -EPIPE;
    }
    *item = q->buf[q->head];
    q->head = (q->head + 1) % q->cap;
    q->count--;
    pthread_cond_signal(&q->not_full);
    pthread_mutex_unlock(&q->lock);
    return 0;
}

/* Wakes everyone; pending items can still be popped. */
void bq_close(bqueue_t *q)
{
    pthread_mutex_lock(&q->lock);
    q->closed = true;
    pthread_cond_broadcast(&q->not_empty);      /* broadcast: ALL waiters must re-check */
    pthread_cond_broadcast(&q->not_full);
    pthread_mutex_unlock(&q->lock);
}

/* ---------- test: 4 producers x 4 consumers, checksum must match ---------- */
#define PRODUCERS 4
#define CONSUMERS 4
#define PER_PRODUCER 100000UL

static bqueue_t g_q;

static void *prod(void *arg)
{
    uintptr_t base = (uintptr_t)arg * PER_PRODUCER;
    for (uintptr_t i = 1; i <= PER_PRODUCER; i++)
        if (bq_push(&g_q, (void *)(base + i)) != 0)
            abort();
    return NULL;
}

static void *cons(void *arg)
{
    unsigned long long *sum = arg;
    void *v;
    while (bq_pop(&g_q, &v) == 0)
        *sum += (uintptr_t)v;
    return NULL;
}

int main(void)
{
    pthread_t p[PRODUCERS], c[CONSUMERS];
    unsigned long long sums[CONSUMERS] = { 0 }, total = 0, expect = 0;

    assert(bq_init(&g_q, 64) == 0);
    for (uintptr_t i = 0; i < CONSUMERS; i++)
        assert(pthread_create(&c[i], NULL, cons, &sums[i]) == 0);
    for (uintptr_t i = 0; i < PRODUCERS; i++)
        assert(pthread_create(&p[i], NULL, prod, (void *)i) == 0);
    for (int i = 0; i < PRODUCERS; i++)
        pthread_join(p[i], NULL);
    bq_close(&g_q);                    /* producers done -> let consumers drain and exit */
    for (int i = 0; i < CONSUMERS; i++) {
        pthread_join(c[i], NULL);
        total += sums[i];
    }
    for (unsigned long long i = 1; i <= PRODUCERS * PER_PRODUCER; i++)
        expect += i;
    assert(total == expect);
    assert(bq_push(&g_q, NULL) == -EPIPE);
    bq_destroy(&g_q);
    puts("bqueue: OK");
    return 0;
}
