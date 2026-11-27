/* lpm.c - IPv4 longest-prefix match with a binary (1 bit per level) trie.
 * Typical use: route table, IP-based policy / ACL lookup. */
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

struct lpm_node {
    struct lpm_node *child[2];
    bool has_value;
    uint32_t value;
};

typedef struct lpm {
    struct lpm_node root;     /* root = the /0 (default) prefix */
} lpm_t;

static inline uint32_t prefix_mask(unsigned len)
{
    /* ~0u << 32 is UB: special-case len 0 */
    return len == 0 ? 0 : ~0u << (32 - len);
}

void lpm_init(lpm_t *t) { *t = (lpm_t){ 0 }; }

/* Insert or overwrite prefix/len -> value. Host bits in prefix are masked. */
int lpm_insert(lpm_t *t, uint32_t prefix, unsigned len, uint32_t value)
{
    struct lpm_node *n = &t->root;

    if (len > 32)
        return -EINVAL;
    prefix &= prefix_mask(len);   /* 10.1.2.3/8 means 10.0.0.0/8 */

    for (unsigned i = 0; i < len; i++) {
        unsigned bit = (prefix >> (31 - i)) & 1u;
        if (!n->child[bit]) {
            n->child[bit] = calloc(1, sizeof *n->child[bit]);
            if (!n->child[bit])
                return -ENOMEM;   /* partial path is harmless: no value set */
        }
        n = n->child[bit];
    }
    n->has_value = true;
    n->value = value;
    return 0;
}

bool lpm_lookup(const lpm_t *t, uint32_t addr, uint32_t *out)
{
    const struct lpm_node *n = &t->root;
    const struct lpm_node *best = n->has_value ? n : NULL;

    for (unsigned i = 0; i < 32 && n; i++) {
        n = n->child[(addr >> (31 - i)) & 1u];
        if (n && n->has_value)
            best = n;          /* remember deepest match, keep walking */
    }
    if (!best)
        return false;
    *out = best->value;
    return true;
}

static void free_subtree(struct lpm_node *n)  /* depth <= 32: recursion is safe */
{
    if (!n)
        return;
    free_subtree(n->child[0]);
    free_subtree(n->child[1]);
    free(n);
}

void lpm_destroy(lpm_t *t)
{
    free_subtree(t->root.child[0]);
    free_subtree(t->root.child[1]);
    lpm_init(t);
}

#define IP(a, b, c, d) (((uint32_t)(a) << 24) | ((uint32_t)(b) << 16) | ((uint32_t)(c) << 8) | (uint32_t)(d))

int main(void)
{
    lpm_t t;
    uint32_t v;
    lpm_init(&t);
    assert(!lpm_lookup(&t, IP(1, 2, 3, 4), &v));
    assert(lpm_insert(&t, IP(10, 0, 0, 0), 8, 1) == 0);
    assert(lpm_insert(&t, IP(10, 1, 9, 9), 16, 2) == 0);      /* host bits masked */
    assert(lpm_insert(&t, IP(10, 1, 2, 0), 24, 3) == 0);
    assert(lpm_insert(&t, IP(10, 1, 2, 3), 32, 4) == 0);
    assert(lpm_insert(&t, 0, 33, 0) == -EINVAL);

    assert(lpm_lookup(&t, IP(10, 1, 2, 3), &v) && v == 4);
    assert(lpm_lookup(&t, IP(10, 1, 2, 4), &v) && v == 3);
    assert(lpm_lookup(&t, IP(10, 1, 3, 4), &v) && v == 2);
    assert(lpm_lookup(&t, IP(10, 2, 0, 1), &v) && v == 1);
    assert(!lpm_lookup(&t, IP(11, 0, 0, 1), &v));
    assert(lpm_insert(&t, IP(0, 0, 0, 0), 0, 99) == 0);       /* default route */
    assert(lpm_lookup(&t, IP(11, 0, 0, 1), &v) && v == 99);
    assert(lpm_insert(&t, IP(10, 1, 0, 0), 16, 20) == 0);     /* overwrite */
    assert(lpm_lookup(&t, IP(10, 1, 3, 4), &v) && v == 20);
    lpm_destroy(&t);
    puts("lpm: OK");
    return 0;
}
