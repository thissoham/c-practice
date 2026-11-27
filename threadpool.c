/* threadpool.c - fixed-size thread pool, unbounded FIFO task list,
 * graceful shutdown (drains queued tasks, then joins). */
#include <assert.h>
#include <errno.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>

struct task {
    void (*fn)(void *);
    void *arg;
    struct task *next;
};

typedef struct threadpool {
    pthread_mutex_t lock;
    pthread_cond_t has_work;
    struct task *head, *tail;
    pthread_t *threads;
    size_t nthreads;
    bool shutting_down;
} threadpool_t;

static void *worker_main(void *arg)
{
    threadpool_t *tp = arg;

    for (;;) {
        pthread_mutex_lock(&tp->lock);
        while (!tp->head && !tp->shutting_down)
            pthread_cond_wait(&tp->has_work, &tp->lock);
        if (!tp->head) {                 /* shutting down and drained */
            pthread_mutex_unlock(&tp->lock);
            return NULL;
        }
        struct task *t = tp->head;
        tp->head = t->next;
        if (!tp->head)
            tp->tail = NULL;
        pthread_mutex_unlock(&tp->lock);

        t->fn(t->arg);                   /* run OUTSIDE the lock */
        free(t);
    }
}

threadpool_t *tp_create(size_t nthreads)
{
    threadpool_t *tp;

    if (nthreads == 0)
        return NULL;
    tp = calloc(1, sizeof *tp);
    if (!tp)
        return NULL;
    tp->threads = calloc(nthreads, sizeof *tp->threads);
    if (!tp->threads)
        goto err_tp;
    if (pthread_mutex_init(&tp->lock, NULL))
        goto err_threads;
    if (pthread_cond_init(&tp->has_work, NULL))
        goto err_mutex;

    for (tp->nthreads = 0; tp->nthreads < nthreads; tp->nthreads++) {
        if (pthread_create(&tp->threads[tp->nthreads], NULL, worker_main, tp) != 0) {
            /* stop the ones already started before freeing anything */
            pthread_mutex_lock(&tp->lock);
            tp->shutting_down = true;
            pthread_cond_broadcast(&tp->has_work);
            pthread_mutex_unlock(&tp->lock);
            for (size_t i = 0; i < tp->nthreads; i++)
                pthread_join(tp->threads[i], NULL);
            goto err_cond;
        }
    }
    return tp;

err_cond:
    pthread_cond_destroy(&tp->has_work);
err_mutex:
    pthread_mutex_destroy(&tp->lock);
err_threads:
    free(tp->threads);
err_tp:
    free(tp);
    return NULL;
}

int tp_submit(threadpool_t *tp, void (*fn)(void *), void *arg)
{
    struct task *t = malloc(sizeof *t);     /* allocate before taking the lock */
    if (!t)
        return -ENOMEM;
    t->fn = fn;
    t->arg = arg;
    t->next = NULL;

    pthread_mutex_lock(&tp->lock);
    if (tp->shutting_down) {
        pthread_mutex_unlock(&tp->lock);
        free(t);
        return -ESHUTDOWN;
    }
    if (tp->tail)
        tp->tail->next = t;
    else
        tp->head = t;
    tp->tail = t;
    pthread_cond_signal(&tp->has_work);
    pthread_mutex_unlock(&tp->lock);
    return 0;
}

/* Finishes every queued task, joins workers, frees everything. */
void tp_destroy(threadpool_t *tp)
{
    if (!tp)
        return;
    pthread_mutex_lock(&tp->lock);
    tp->shutting_down = true;
    pthread_cond_broadcast(&tp->has_work);
    pthread_mutex_unlock(&tp->lock);
    for (size_t i = 0; i < tp->nthreads; i++)
        pthread_join(tp->threads[i], NULL);
    pthread_cond_destroy(&tp->has_work);
    pthread_mutex_destroy(&tp->lock);
    free(tp->threads);
    free(tp);
}

/* ---------- test ---------- */
static _Atomic long g_done;
static void job(void *arg) { atomic_fetch_add(&g_done, (long)(size_t)arg); }

int main(void)
{
    threadpool_t *tp = tp_create(4);
    assert(tp);
    for (size_t i = 0; i < 100000; i++)
        assert(tp_submit(tp, job, (void *)(size_t)1) == 0);
    tp_destroy(tp);              /* must drain: no task lost */
    assert(g_done == 100000);
    puts("threadpool: OK");
    return 0;
}
