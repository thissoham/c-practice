/* tokenbucket.c - thread-safe token-bucket rate limiter, integer math,
 * monotonic clock. The core of per-user / per-tenant rate limiting. */
#include <assert.h>
#include <errno.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <time.h>

#define NS_PER_SEC 1000000000ULL

typedef struct token_bucket {
    pthread_mutex_t lock;
    uint64_t capacity_scaled;   /* burst * 1e9: tokens kept in nano-token units */
    uint64_t rate;              /* tokens per second == nano-tokens per ns */
    uint64_t tokens_scaled;
    uint64_t last_ns;
} token_bucket_t;

static uint64_t now_ns(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);   /* never REALTIME: NTP can step it back */
    return (uint64_t)ts.tv_sec * NS_PER_SEC + (uint64_t)ts.tv_nsec;
}

int tb_init(token_bucket_t *tb, uint64_t rate_per_sec, uint64_t burst, uint64_t start_ns)
{
    if (!tb || rate_per_sec == 0 || burst == 0 || burst > UINT64_MAX / NS_PER_SEC)
        return -EINVAL;
    int rc = pthread_mutex_init(&tb->lock, NULL);
    if (rc)
        return -rc;             /* pthread_* return the error; they don't set errno */
    tb->capacity_scaled = burst * NS_PER_SEC;
    tb->rate = rate_per_sec;
    tb->tokens_scaled = tb->capacity_scaled;  /* start full */
    tb->last_ns = start_ns;
    return 0;
}

void tb_destroy(token_bucket_t *tb) { pthread_mutex_destroy(&tb->lock); }

static void refill(token_bucket_t *tb, uint64_t now)
{
    if (now <= tb->last_ns)
        return;
    uint64_t elapsed = now - tb->last_ns;
    uint64_t room = tb->capacity_scaled - tb->tokens_scaled;
    /* compare by division first so elapsed * rate can't overflow */
    if (elapsed >= room / tb->rate + 1)
        tb->tokens_scaled = tb->capacity_scaled;
    else
        tb->tokens_scaled += elapsed * tb->rate;
    tb->last_ns = now;
}

/* Time is a parameter so tests are deterministic; tb_try_acquire wraps it. */
bool tb_try_acquire_at(token_bucket_t *tb, uint64_t n, uint64_t now)
{
    bool ok = false;
    if (n > UINT64_MAX / NS_PER_SEC)
        return false;
    uint64_t need = n * NS_PER_SEC;

    pthread_mutex_lock(&tb->lock);
    refill(tb, now);
    if (tb->tokens_scaled >= need) {
        tb->tokens_scaled -= need;
        ok = true;
    }
    pthread_mutex_unlock(&tb->lock);
    return ok;
}

bool tb_try_acquire(token_bucket_t *tb, uint64_t n) { return tb_try_acquire_at(tb, n, now_ns()); }

/* ---------- tests ---------- */
static token_bucket_t g_tb;
static _Atomic unsigned long g_granted;

static void *hammer(void *arg)
{
    (void)arg;
    for (int i = 0; i < 100000; i++)
        if (tb_try_acquire_at(&g_tb, 1, 0))   /* frozen clock: only burst available */
            g_granted++;
    return NULL;
}

int main(void)
{
    token_bucket_t tb;
    assert(tb_init(&tb, 10, 5, 0) == 0);               /* 10/s, burst 5 */
    for (int i = 0; i < 5; i++)
        assert(tb_try_acquire_at(&tb, 1, 0));
    assert(!tb_try_acquire_at(&tb, 1, 0));               /* burst used up */
    assert(!tb_try_acquire_at(&tb, 1, 99999999));        /* 99.99 ms -> 0.99 token */
    assert(tb_try_acquire_at(&tb, 1, 100000000));        /* 100 ms -> 1 token */
    assert(tb_try_acquire_at(&tb, 5, 100000000ULL * 1000)); /* long idle: capped at 5 */
    assert(!tb_try_acquire_at(&tb, 1, 100000000ULL * 1000));
    assert(!tb_try_acquire_at(&tb, 6, UINT64_MAX));      /* never more than burst */
    assert(tb_try_acquire_at(&tb, 1, 50));               /* clock went "back": no refill, no crash */
    tb_destroy(&tb);

    pthread_t th[8];
    assert(tb_init(&g_tb, 1, 1000, 0) == 0);
    for (int i = 0; i < 8; i++)
        assert(pthread_create(&th[i], NULL, hammer, NULL) == 0);
    for (int i = 0; i < 8; i++)
        pthread_join(th[i], NULL);
    assert(g_granted == 1000);                           /* exactly the burst, no races */
    tb_destroy(&g_tb);
    (void)tb_try_acquire;
    puts("tokenbucket: OK");
    return 0;
}
