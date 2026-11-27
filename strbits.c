/* strbits.c - in-place word reversal, strict IPv4 parse/format, bit tricks. */
#include <assert.h>
#include <ctype.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

/* Reverse s[lo, hi). */
static void rev_range(char *s, size_t lo, size_t hi)
{
    while (lo + 1 < hi) {
        char t = s[lo];
        s[lo] = s[hi - 1];
        s[hi - 1] = t;
        lo++;
        hi--;
    }
}

/* "  the sky   is blue " -> "blue is sky the". In place, O(n), O(1) extra.
 * Returns the new length. */
size_t reverse_words(char *s)
{
    size_t n, w = 0;

    if (!s)
        return 0;
    n = strlen(s);

    /* 1. compact spaces: drop leading, trailing and repeated */
    for (size_t r = 0; r < n; r++) {
        if (s[r] != ' ')
            s[w++] = s[r];
        else if (w > 0 && s[w - 1] != ' ')
            s[w++] = ' ';
    }
    if (w > 0 && s[w - 1] == ' ')
        w--;
    s[w] = '\0';

    /* 2. reverse whole string, 3. reverse each word back */
    rev_range(s, 0, w);
    for (size_t i = 0, start = 0; i <= w; i++) {
        if (i == w || s[i] == ' ') {
            rev_range(s, start, i);
            start = i + 1;
        }
    }
    return w;
}

/* Strict dotted-quad: exactly 4 octets, 0..255, no leading zeros, no
 * signs/spaces/trailing junk. Output is host byte order. */
int parse_ipv4(const char *s, uint32_t *out)
{
    uint32_t addr = 0;

    if (!s || !out)
        return -EINVAL;
    for (int octet = 0; octet < 4; octet++) {
        if (octet > 0) {
            if (*s != '.')
                return -EINVAL;
            s++;
        }
        if (!isdigit((unsigned char)*s))   /* cast: isdigit(negative char) is UB */
            return -EINVAL;

        const char *start = s;
        unsigned v = 0;
        int digits = 0;
        while (isdigit((unsigned char)*s)) {
            v = v * 10 + (unsigned)(*s - '0');
            if (++digits > 3 || v > 255)    /* checked before it can overflow */
                return -EINVAL;
            s++;
        }
        if (digits > 1 && *start == '0')
            return -EINVAL;                  /* "01" is octal in inet_aton */
        addr = (addr << 8) | v;
    }
    if (*s != '\0')
        return -EINVAL;
    *out = addr;
    return 0;
}

/* Returns chars written (excluding NUL) or -ENOSPC. */
int format_ipv4(uint32_t addr, char *buf, size_t len)
{
    int n = snprintf(buf, len, "%u.%u.%u.%u",
                     (unsigned)(addr >> 24) & 0xFF, (unsigned)(addr >> 16) & 0xFF,
                     (unsigned)(addr >> 8) & 0xFF, (unsigned)addr & 0xFF);
    if (n < 0 || (size_t)n >= len)
        return -ENOSPC;    /* snprintf returns would-be length on truncation */
    return n;
}

/* ---------- bits ---------- */
unsigned popcount32(uint32_t x)
{
    unsigned c = 0;
    while (x) {
        x &= x - 1;        /* clear lowest set bit */
        c++;
    }
    return c;
}

bool is_pow2(uint64_t x) { return x && !(x & (x - 1)); }

/* Smallest power of two >= x; 0 if it doesn't fit. */
uint32_t next_pow2(uint32_t x)
{
    if (x <= 1)
        return 1;
    if (x > 0x80000000u)
        return 0;
    x--;
    x |= x >> 1;
    x |= x >> 2;
    x |= x >> 4;
    x |= x >> 8;
    x |= x >> 16;
    return x + 1;
}

uint32_t bswap32(uint32_t x)
{
    return (x >> 24) | ((x >> 8) & 0x0000FF00u) |
           ((x << 8) & 0x00FF0000u) | (x << 24);
}

uint32_t reverse_bits32(uint32_t x)
{
    x = ((x >> 1) & 0x55555555u) | ((x & 0x55555555u) << 1);
    x = ((x >> 2) & 0x33333333u) | ((x & 0x33333333u) << 2);
    x = ((x >> 4) & 0x0F0F0F0Fu) | ((x & 0x0F0F0F0Fu) << 4);
    return bswap32(x);
}

bool is_little_endian(void)
{
    const uint16_t one = 1;
    unsigned char first;
    memcpy(&first, &one, 1);   /* no pointer-punning tricks needed */
    return first == 1;
}

#define BIT(n)            (1u << (n))       /* 1u: 1 << 31 on int is UB */
#define SET_BIT(x, n)     ((x) |= BIT(n))
#define CLR_BIT(x, n)     ((x) &= ~BIT(n))
#define TOGGLE_BIT(x, n)  ((x) ^= BIT(n))
#define TEST_BIT(x, n)    (((x) >> (n)) & 1u)

int main(void)
{
    char s1[] = "  the sky   is blue ";
    assert(reverse_words(s1) == 15 && strcmp(s1, "blue is sky the") == 0);
    char s2[] = "   ";
    assert(reverse_words(s2) == 0 && s2[0] == '\0');
    char s3[] = "one";
    assert(reverse_words(s3) == 3 && strcmp(s3, "one") == 0);

    uint32_t a;
    assert(parse_ipv4("192.168.1.10", &a) == 0 && a == 0xC0A8010Au);
    assert(parse_ipv4("0.0.0.0", &a) == 0 && a == 0);
    assert(parse_ipv4("255.255.255.255", &a) == 0 && a == 0xFFFFFFFFu);
    const char *bad[] = { "256.1.1.1", "1.2.3", "1.2.3.4.5", "01.2.3.4", "1..2.3",
                          " 1.2.3.4", "1.2.3.4 ", "-1.2.3.4", "1.2.3.a", "", "1234.1.1.1",
                          "1.2.3.4." };
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++)
        assert(parse_ipv4(bad[i], &a) == -EINVAL);

    char buf[16];
    assert(format_ipv4(0xC0A8010Au, buf, sizeof buf) == 12 && strcmp(buf, "192.168.1.10") == 0);
    char small[8];
    assert(format_ipv4(0xC0A8010Au, small, sizeof small) == -ENOSPC);

    assert(popcount32(0) == 0 && popcount32(0xFFFFFFFFu) == 32 && popcount32(0xA5) == 4);
    assert(is_pow2(1) && is_pow2(1024) && !is_pow2(0) && !is_pow2(6));
    assert(next_pow2(0) == 1 && next_pow2(5) == 8 && next_pow2(64) == 64 &&
           next_pow2(0x80000001u) == 0);
    assert(bswap32(0x11223344u) == 0x44332211u);
    assert(reverse_bits32(1u) == 0x80000000u && reverse_bits32(0x0000000Fu) == 0xF0000000u);
    uint32_t x = 0;
    SET_BIT(x, 31);
    assert(x == 0x80000000u && TEST_BIT(x, 31));
    TOGGLE_BIT(x, 0);
    CLR_BIT(x, 31);
    assert(x == 1u);
    printf("strbits: OK (little endian: %d)\n", is_little_endian());
    return 0;
}
