/* lru.c - O(1) LRU cache: intrusive hash chain + doubly linked list with a
 * sentinel. Capacity is fixed, so buckets are sized once and never grow. */
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

struct lru_node {
    int key;
    int val;
    struct lru_node *prev, *next;   /* recency list */
    struct lru_node *hnext;         /* hash chain */
};

typedef struct lru {
    size_t cap, size;
    size_t mask;                    /* nbuckets - 1 */
    struct lru_node **buckets;
    struct lru_node head;           /* sentinel: head.next = MRU, head.prev = LRU */
} lru_t;

static uint32_t mix32(uint32_t h)  /* murmur3 finalizer: keys like 0,1,2 spread */
{
    h ^= h >> 16;
    h *= 0x85ebca6bu;
    h ^= h >> 13;
    h *= 0xc2b2ae35u;
    h ^= h >> 16;
    return h;
}

static size_t bucket_of(const lru_t *c, int key)
{
    return mix32((uint32_t)key) & c->mask;
}

static void list_unlink(struct lru_node *n)
{
    n->prev->next = n->next;
    n->next->prev = n->prev;
}

static void list_push_front(lru_t *c, struct lru_node *n)
{
    n->next = c->head.next;
    n->prev = &c->head;
    c->head.next->prev = n;
    c->head.next = n;
}

static struct lru_node **hash_slot(lru_t *c, int key)
{
    struct lru_node **pp = &c->buckets[bucket_of(c, key)];
    while (*pp && (*pp)->key != key)
        pp = &(*pp)->hnext;
    return pp;
}

lru_t *lru_create(size_t cap)
{
    size_t nb = 1;
    lru_t *c;

    if (cap == 0 || cap > SIZE_MAX / 4)
        return NULL;
    while (nb < cap * 2)            /* load factor <= 0.5 */
        nb <<= 1;
    c = calloc(1, sizeof *c);
    if (!c)
        return NULL;
    c->buckets = calloc(nb, sizeof *c->buckets);
    if (!c->buckets) {
        free(c);
        return NULL;
    }
    c->cap = cap;
    c->mask = nb - 1;
    c->head.next = c->head.prev = &c->head;
    return c;
}

void lru_destroy(lru_t *c)
{
    if (!c)
        return;
    struct lru_node *n = c->head.next;
    while (n != &c->head) {
        struct lru_node *next = n->next;
        free(n);
        n = next;
    }
    free(c->buckets);
    free(c);
}

/* get MUTATES (moves to front) - so it is not a "read" for locking. */
bool lru_get(lru_t *c, int key, int *out)
{
    struct lru_node *n = *hash_slot(c, key);
    if (!n)
        return false;
    list_unlink(n);
    list_push_front(c, n);
    *out = n->val;
    return true;
}

int lru_put(lru_t *c, int key, int val)
{
    struct lru_node **pp = hash_slot(c, key);
    struct lru_node *n = *pp;

    if (n) {                        /* update + promote */
        n->val = val;
        list_unlink(n);
        list_push_front(c, n);
        return 0;
    }

    if (c->size == c->cap) {        /* evict LRU and reuse its node: no malloc */
        n = c->head.prev;
        list_unlink(n);
        struct lru_node **vp = hash_slot(c, n->key);
        *vp = n->hnext;
        c->size--;
        pp = hash_slot(c, key);     /* eviction may have changed our chain */
    } else {
        n = malloc(sizeof *n);
        if (!n)
            return -ENOMEM;
    }
    n->key = key;
    n->val = val;
    n->hnext = NULL;
    *pp = n;
    list_push_front(c, n);
    c->size++;
    return 0;
}

int main(void)
{
    lru_t *c = lru_create(2);
    int v;
    assert(c);
    assert(lru_put(c, 1, 1) == 0);
    assert(lru_put(c, 2, 2) == 0);
    assert(lru_get(c, 1, &v) && v == 1);     /* order: 1, 2 */
    assert(lru_put(c, 3, 3) == 0);           /* evicts 2 */
    assert(!lru_get(c, 2, &v));
    assert(lru_put(c, 4, 4) == 0);           /* evicts 1 */
    assert(!lru_get(c, 1, &v));
    assert(lru_get(c, 3, &v) && v == 3);
    assert(lru_get(c, 4, &v) && v == 4);
    assert(lru_put(c, 3, 30) == 0 && lru_get(c, 3, &v) && v == 30 && c->size == 2);
    lru_destroy(c);

    /* stress against a brute-force model */
    c = lru_create(64);
    int model_key[64], model_val[64], msize = 0;
    unsigned seed = 12345;
    for (int it = 0; it < 200000; it++) {
        seed = seed * 1103515245u + 12345u;
        int key = (int)((seed >> 16) % 200);
        int pos = -1;
        for (int i = 0; i < msize; i++)
            if (model_key[i] == key)
                pos = i;
        if (seed & 1) {
            bool got = lru_get(c, key, &v);
            assert(got == (pos >= 0));
            if (pos >= 0) {
                assert(v == model_val[pos]);
                int k = model_key[pos], mv = model_val[pos];
                for (int i = pos; i > 0; i--) {
                    model_key[i] = model_key[i - 1];
                    model_val[i] = model_val[i - 1];
                }
                model_key[0] = k;
                model_val[0] = mv;
            }
        } else {
            assert(lru_put(c, key, it) == 0);
            if (pos < 0)
                pos = msize < 64 ? msize++ : 63;
            for (int i = pos; i > 0; i--) {
                model_key[i] = model_key[i - 1];
                model_val[i] = model_val[i - 1];
            }
            model_key[0] = key;
            model_val[0] = it;
        }
    }
    lru_destroy(c);
    puts("lru: OK");
    return 0;
}
