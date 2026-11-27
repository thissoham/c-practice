/* memory.c - memmove, fixed-size pool allocator, aligned malloc/free. */
#include <assert.h>
#include <errno.h>
#include <stdalign.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---------- memmove: overlap-safe ---------- */
void *my_memmove(void *dst, const void *src, size_t n)
{
    unsigned char *d = dst;
    const unsigned char *s = src;

    if (d == s || n == 0)
        return dst;

    /* Compare as integers: relational ops on pointers into different
     * objects are undefined in ISO C. */
    if ((uintptr_t)d < (uintptr_t)s || (uintptr_t)d >= (uintptr_t)s + n) {
        while (n--)            /* no harmful overlap: copy forward */
            *d++ = *s++;
    } else {
        d += n;                /* dst overlaps the tail of src: copy backward */
        s += n;
        while (n--)
            *--d = *--s;
    }
    return dst;
}

/* ---------- fixed-size pool allocator ---------- */
typedef struct pool {
    unsigned char *mem;
    void *free_list;   /* singly linked through the free blocks themselves */
    size_t block_size;
    size_t nblocks;
    size_t nfree;
} pool_t;

int pool_init(pool_t *p, size_t block_size, size_t nblocks)
{
    const size_t align = alignof(max_align_t);

    if (!p || block_size == 0 || nblocks == 0)
        return -EINVAL;
    if (block_size < sizeof(void *))
        block_size = sizeof(void *);
    if (block_size > SIZE_MAX - (align - 1))
        return -EOVERFLOW;
    block_size = (block_size + align - 1) & ~(align - 1);
    if (nblocks > SIZE_MAX / block_size)
        return -EOVERFLOW;

    p->mem = malloc(block_size * nblocks);
    if (!p->mem)
        return -ENOMEM;

    p->free_list = NULL;
    for (size_t i = nblocks; i-- > 0;) {    /* reverse so block 0 is first out */
        void *blk = p->mem + i * block_size;
        memcpy(blk, &p->free_list, sizeof(void *));
        p->free_list = blk;
    }
    p->block_size = block_size;
    p->nblocks = nblocks;
    p->nfree = nblocks;
    return 0;
}

void *pool_alloc(pool_t *p)
{
    void *blk = p->free_list;

    if (!blk)
        return NULL;   /* exhausted: caller decides (drop packet, back-pressure) */
    memcpy(&p->free_list, blk, sizeof(void *));
    p->nfree--;
    return blk;
}

void pool_free(pool_t *p, void *blk)
{
    if (!blk)
        return;
    /* Catch foreign or misaligned pointers in debug builds. */
    assert((unsigned char *)blk >= p->mem &&
           (unsigned char *)blk < p->mem + p->block_size * p->nblocks);
    assert(((size_t)((unsigned char *)blk - p->mem)) % p->block_size == 0);
    assert(p->nfree < p->nblocks); /* double free makes the count overflow */
    memcpy(blk, &p->free_list, sizeof(void *));
    p->free_list = blk;
    p->nfree++;
}

void pool_destroy(pool_t *p)
{
    if (!p)
        return;
    free(p->mem);
    memset(p, 0, sizeof *p);
}

/* ---------- aligned malloc/free ---------- */
void *aligned_malloc(size_t size, size_t align)
{
    if (align == 0 || (align & (align - 1)) != 0) {
        errno = EINVAL;
        return NULL;
    }
    if (align < sizeof(void *))
        align = sizeof(void *);
    if (size > SIZE_MAX - (align - 1) - sizeof(void *)) {
        errno = ENOMEM;
        return NULL;
    }

    void *raw = malloc(size + (align - 1) + sizeof(void *));
    if (!raw)
        return NULL;

    uintptr_t start = (uintptr_t)raw + sizeof(void *);
    uintptr_t aligned = (start + (align - 1)) & ~(uintptr_t)(align - 1);
    ((void **)aligned)[-1] = raw;   /* stash original pointer just before */
    return (void *)aligned;
}

void aligned_free(void *p)
{
    if (p)
        free(((void **)p)[-1]);
}

/* ---------- tests ---------- */
int main(void)
{
    char buf[32] = "abcdefghij";
    my_memmove(buf + 2, buf, 5);           /* overlapping, dst after src */
    assert(memcmp(buf, "ababcdehij", 10) == 0);
    strcpy(buf, "abcdefghij");
    my_memmove(buf, buf + 2, 5);           /* overlapping, dst before src */
    assert(memcmp(buf, "cdefgfghij", 10) == 0);

    pool_t p;
    assert(pool_init(&p, 24, 4) == 0);
    void *blk[4];
    for (int i = 0; i < 4; i++) {
        blk[i] = pool_alloc(&p);
        assert(blk[i]);
        assert((uintptr_t)blk[i] % alignof(max_align_t) == 0);
        memset(blk[i], 0xAB, 24);
    }
    assert(pool_alloc(&p) == NULL);
    pool_free(&p, blk[2]);
    assert(pool_alloc(&p) == blk[2]);      /* LIFO reuse: cache-hot */
    for (int i = 0; i < 4; i++)
        pool_free(&p, blk[i]);
    assert(p.nfree == 4);
    pool_destroy(&p);
    assert(pool_init(&p, SIZE_MAX / 2, 4) == -EOVERFLOW);

    for (size_t al = 1; al <= 4096; al <<= 1) {
        unsigned char *q = aligned_malloc(100, al);
        assert(q && (uintptr_t)q % al == 0);
        memset(q, 1, 100);
        aligned_free(q);
    }
    assert(aligned_malloc(10, 3) == NULL && errno == EINVAL);
    assert(aligned_malloc(SIZE_MAX, 64) == NULL);

    puts("memory: OK");
    return 0;
}
