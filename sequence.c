/* sequence.c - K threads print 1..N in strict round-robin order
 * (K = 2 is the classic odd/even question). One mutex, one condvar, a turn. */
#include <assert.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>

#define K 3
#define N 30000

typedef struct seq {
    pthread_mutex_t lock;
    pthread_cond_t cv;
    int next;           /* next number to print */
    int out[N];         /* record instead of printf so we can verify */
    int who[N];
} seq_t;

struct worker {
    seq_t *s;
    int id;             /* thread id prints numbers where (n-1) % K == id */
};

static void *run(void *arg)
{
    struct worker *w = arg;
    seq_t *s = w->s;

    pthread_mutex_lock(&s->lock);
    for (;;) {
        while (s->next <= N && (s->next - 1) % K != w->id)
            pthread_cond_wait(&s->cv, &s->lock);
        if (s->next > N)
            break;                          /* re-check exit AFTER waking */
        s->out[s->next - 1] = s->next;      /* printf("T%d: %d\n", w->id, s->next); */
        s->who[s->next - 1] = w->id;
        s->next++;
        /* broadcast, not signal: with K > 2 a signal can wake the wrong
         * thread, which re-waits, and the right one sleeps forever. */
        pthread_cond_broadcast(&s->cv);
    }
    pthread_mutex_unlock(&s->lock);
    return NULL;
}

int main(void)
{
    static seq_t s;   /* big: not on the stack */
    pthread_t th[K];
    struct worker w[K];

    assert(pthread_mutex_init(&s.lock, NULL) == 0);
    assert(pthread_cond_init(&s.cv, NULL) == 0);
    s.next = 1;
    for (int i = 0; i < K; i++) {
        w[i] = (struct worker){ .s = &s, .id = i };   /* per-thread arg, not &i */
        assert(pthread_create(&th[i], NULL, run, &w[i]) == 0);
    }
    for (int i = 0; i < K; i++)
        pthread_join(th[i], NULL);
    for (int i = 0; i < N; i++)
        assert(s.out[i] == i + 1 && s.who[i] == i % K);
    pthread_cond_destroy(&s.cv);
    pthread_mutex_destroy(&s.lock);
    puts("sequence: OK");
    return 0;
}
