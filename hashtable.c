/* hashtable.c - string-keyed hash map, separate chaining, power-of-two
 * buckets, grows at load factor 0.75. Table owns its key copies. */
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct ht_entry {
    char *key;
    void *val;
    uint64_t hash;            /* cached: cheap compare + no rehash on grow */
    struct ht_entry *next;
};

typedef struct ht {
    struct ht_entry **buckets;
    size_t nbuckets;          /* always a power of two */
    size_t count;
} ht_t;

static uint64_t fnv1a(const char *s)
{
    uint64_t h = 14695981039346656037ULL;
    for (; *s; s++) {
        h ^= (unsigned char)*s;
        h *= 1099511628211ULL;
    }
    return h;
}

static char *xstrdup(const char *s)   /* strdup isn't ISO C11 */
{
    size_t n = strlen(s) + 1;
    char *d = malloc(n);
    if (d)
        memcpy(d, s, n);
    return d;
}

ht_t *ht_create(size_t initial)
{
    size_t n = 16;
    ht_t *t;

    while (n < initial && n <= SIZE_MAX / 2)
        n <<= 1;
    t = malloc(sizeof *t);
    if (!t)
        return NULL;
    t->buckets = calloc(n, sizeof *t->buckets);   /* calloc checks n*size overflow */
    if (!t->buckets) {
        free(t);
        return NULL;
    }
    t->nbuckets = n;
    t->count = 0;
    return t;
}

void ht_destroy(ht_t *t, void (*free_val)(void *))
{
    if (!t)
        return;
    for (size_t i = 0; i < t->nbuckets; i++) {
        struct ht_entry *e = t->buckets[i];
        while (e) {
            struct ht_entry *next = e->next;
            if (free_val)
                free_val(e->val);
            free(e->key);
            free(e);
            e = next;
        }
    }
    free(t->buckets);
    free(t);
}

static int ht_grow(ht_t *t)
{
    if (t->nbuckets > SIZE_MAX / 2 / sizeof(struct ht_entry *))
        return -ENOMEM;
    size_t newn = t->nbuckets * 2;
    struct ht_entry **nb = calloc(newn, sizeof *nb);
    if (!nb)
        return -ENOMEM;   /* old table untouched: still valid */

    for (size_t i = 0; i < t->nbuckets; i++) {
        struct ht_entry *e = t->buckets[i];
        while (e) {
            struct ht_entry *next = e->next;
            size_t idx = (size_t)(e->hash & (newn - 1));
            e->next = nb[idx];
            nb[idx] = e;
            e = next;
        }
    }
    free(t->buckets);
    t->buckets = nb;
    t->nbuckets = newn;
    return 0;
}

static struct ht_entry **ht_find_slot(const ht_t *t, const char *key, uint64_t h)
{
    struct ht_entry **pp = &t->buckets[h & (t->nbuckets - 1)];
    for (; *pp; pp = &(*pp)->next)
        if ((*pp)->hash == h && strcmp((*pp)->key, key) == 0)
            return pp;
    return pp;   /* points at the NULL terminator of the chain */
}

/* Returns 0 inserted, 1 replaced (*old gets previous value), <0 errno. */
int ht_put(ht_t *t, const char *key, void *val, void **old)
{
    if (!t || !key)
        return -EINVAL;

    uint64_t h = fnv1a(key);
    struct ht_entry **pp = ht_find_slot(t, key, h);
    if (*pp) {
        if (old)
            *old = (*pp)->val;
        (*pp)->val = val;
        return 1;
    }

    /* grow first so a failed grow leaves state unchanged */
    if ((t->count + 1) * 4 > t->nbuckets * 3) {
        int rc = ht_grow(t);
        if (rc)
            return rc;
        pp = ht_find_slot(t, key, h);   /* bucket array moved: slot is stale */
    }

    struct ht_entry *e = malloc(sizeof *e);
    if (!e)
        return -ENOMEM;
    e->key = xstrdup(key);
    if (!e->key) {
        free(e);
        return -ENOMEM;
    }
    e->val = val;
    e->hash = h;
    e->next = NULL;
    *pp = e;
    t->count++;
    return 0;
}

/* bool + out-param: lets callers store NULL as a legitimate value. */
bool ht_get(const ht_t *t, const char *key, void **out)
{
    if (!t || !key)
        return false;
    struct ht_entry **pp = ht_find_slot(t, key, fnv1a(key));
    if (!*pp)
        return false;
    if (out)
        *out = (*pp)->val;
    return true;
}

bool ht_remove(ht_t *t, const char *key, void **old)
{
    if (!t || !key)
        return false;
    struct ht_entry **pp = ht_find_slot(t, key, fnv1a(key));
    struct ht_entry *e = *pp;
    if (!e)
        return false;
    *pp = e->next;
    if (old)
        *old = e->val;
    free(e->key);
    free(e);
    t->count--;
    return true;
}

int main(void)
{
    ht_t *t = ht_create(0);
    assert(t);
    char key[48];
    for (intptr_t i = 0; i < 10000; i++) {
        snprintf(key, sizeof key, "host-%ld.example.com", (long)i);
        assert(ht_put(t, key, (void *)i, NULL) == 0);
    }
    assert(t->count == 10000 && t->nbuckets >= 10000 * 4 / 3);
    void *v;
    assert(ht_get(t, "host-4242.example.com", &v) && (intptr_t)v == 4242);
    assert(!ht_get(t, "nope", &v));
    assert(ht_put(t, "host-1.example.com", (void *)99, &v) == 1 && (intptr_t)v == 1);
    assert(ht_put(t, "null-val", NULL, NULL) == 0 && ht_get(t, "null-val", &v) && v == NULL);
    assert(ht_remove(t, "host-7.example.com", &v) && (intptr_t)v == 7);
    assert(!ht_get(t, "host-7.example.com", NULL));
    assert(!ht_remove(t, "host-7.example.com", NULL));
    ht_destroy(t, NULL);
    puts("hashtable: OK");
    return 0;
}
