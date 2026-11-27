/* rwlock.c - writer-preferring reader-writer lock from a mutex + 2 condvars.
 * Many readers OR one writer; waiting writers block new readers so writers
 * can't starve. */
#include <assert.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>

typedef struct rwlock {
    pthread_mutex_t m;
    pthread_cond_t readers_ok;
    pthread_cond_t writer_ok;
    unsigned active_readers;
    unsigned waiting_writers;
    bool writer_active;
} rwlock_t;

int rw_init(rwlock_t *l)
{
    int rc;
    if ((rc = pthread_mutex_init(&l->m, NULL)))
        return rc;
    if ((rc = pthread_cond_init(&l->readers_ok, NULL)))
        goto e1;
    if ((rc = pthread_cond_init(&l->writer_ok, NULL)))
        goto e2;
    l->active_readers = l->waiting_writers = 0;
    l->writer_active = false;
    return 0;
e2:
    pthread_cond_destroy(&l->readers_ok);
e1:
    pthread_mutex_destroy(&l->m);
    return rc;
}

void rw_destroy(rwlock_t *l)
{
    pthread_cond_destroy(&l->writer_ok);
    pthread_cond_destroy(&l->readers_ok);
    pthread_mutex_destroy(&l->m);
}

void rw_rdlock(rwlock_t *l)
{
    pthread_mutex_lock(&l->m);
    while (l->writer_active || l->waiting_writers > 0)   /* writer preference */
        pthread_cond_wait(&l->readers_ok, &l->m);
    l->active_readers++;
    pthread_mutex_unlock(&l->m);
}

void rw_rdunlock(rwlock_t *l)
{
    pthread_mutex_lock(&l->m);
    assert(l->active_readers > 0);
    if (--l->active_readers == 0 && l->waiting_writers > 0)
        pthread_cond_signal(&l->writer_ok);              /* last reader out hands over */
    pthread_mutex_unlock(&l->m);
}

void rw_wrlock(rwlock_t *l)
{
    pthread_mutex_lock(&l->m);
    l->waiting_writers++;
    while (l->writer_active || l->active_readers > 0)
        pthread_cond_wait(&l->writer_ok, &l->m);
    l->waiting_writers--;
    l->writer_active = true;
    pthread_mutex_unlock(&l->m);
}

void rw_wrunlock(rwlock_t *l)
{
    pthread_mutex_lock(&l->m);
    assert(l->writer_active);
    l->writer_active = false;
    if (l->waiting_writers > 0)
        pthread_cond_signal(&l->writer_ok);              /* next writer */
    else
        pthread_cond_broadcast(&l->readers_ok);          /* release ALL readers */
    pthread_mutex_unlock(&l->m);
}

/* ---------- test: writers keep a == b; readers must never see a != b ---------- */
static rwlock_t g_l;
static long g_a, g_b;

static void *reader(void *arg)
{
    (void)arg;
    for (int i = 0; i < 50000; i++) {
        rw_rdlock(&g_l);
        if (g_a != g_b)
            abort();
        rw_rdunlock(&g_l);
    }
    return NULL;
}

static void *writer(void *arg)
{
    (void)arg;
    for (int i = 0; i < 20000; i++) {
        rw_wrlock(&g_l);
        g_a++;
        g_b++;
        rw_wrunlock(&g_l);
    }
    return NULL;
}

int main(void)
{
    pthread_t r[6], w[2];
    assert(rw_init(&g_l) == 0);
    for (int i = 0; i < 6; i++)
        assert(pthread_create(&r[i], NULL, reader, NULL) == 0);
    for (int i = 0; i < 2; i++)
        assert(pthread_create(&w[i], NULL, writer, NULL) == 0);
    for (int i = 0; i < 6; i++)
        pthread_join(r[i], NULL);
    for (int i = 0; i < 2; i++)
        pthread_join(w[i], NULL);
    assert(g_a == 40000 && g_b == 40000);
    rw_destroy(&g_l);
    puts("rwlock: OK");
    return 0;
}
