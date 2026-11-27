/* lists.c - singly linked list classics, production style. */
#include <assert.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>

struct node {
    int val;
    struct node *next;
};

/* Iterative reverse: O(n) time, O(1) space. Returns new head. */
struct node *list_reverse(struct node *head)
{
    struct node *prev = NULL;

    while (head) {
        struct node *next = head->next; /* save before overwrite */
        head->next = prev;
        prev = head;
        head = next;
    }
    return prev;
}

/* Reverse in groups of k. A trailing group shorter than k is left as is. */
struct node *list_reverse_k(struct node *head, size_t k)
{
    struct node dummy = { .val = 0, .next = head };
    struct node *group_prev = &dummy;

    if (k < 2)
        return head;

    for (;;) {
        struct node *kth = group_prev;
        for (size_t i = 0; i < k && kth; i++)
            kth = kth->next;
        if (!kth)
            break; /* fewer than k nodes remain */

        struct node *group_next = kth->next;
        struct node *prev = group_next; /* new tail links to next group */
        struct node *cur = group_prev->next;
        while (cur != group_next) {
            struct node *nx = cur->next;
            cur->next = prev;
            prev = cur;
            cur = nx;
        }
        struct node *old_first = group_prev->next; /* now the group's tail */
        group_prev->next = kth;
        group_prev = old_first;
    }
    return dummy.next;
}

/* Floyd: returns first node of the cycle, or NULL if acyclic. */
struct node *list_cycle_start(struct node *head)
{
    struct node *slow = head, *fast = head;

    while (fast && fast->next) {
        slow = slow->next;
        fast = fast->next->next;
        if (slow == fast) {
            slow = head;
            while (slow != fast) {
                slow = slow->next;
                fast = fast->next;
            }
            return slow;
        }
    }
    return NULL;
}

/* Remove and free every node equal to val. Pointer-to-pointer means
 * no special case for the head. Returns number removed. */
size_t list_remove_all(struct node **headp, int val)
{
    size_t removed = 0;
    struct node **pp = headp;

    assert(headp);
    while (*pp) {
        if ((*pp)->val == val) {
            struct node *dead = *pp;
            *pp = dead->next;
            free(dead);
            removed++;
        } else {
            pp = &(*pp)->next;
        }
    }
    return removed;
}

void list_free(struct node *head)
{
    while (head) {
        struct node *next = head->next;
        free(head);
        head = next;
    }
}

/* ---------- tests ---------- */
static struct node *from_array(const int *a, size_t n)
{
    struct node *head = NULL, **tail = &head;
    for (size_t i = 0; i < n; i++) {
        struct node *nd = malloc(sizeof *nd);
        if (!nd) {
            list_free(head);
            return NULL;
        }
        nd->val = a[i];
        nd->next = NULL;
        *tail = nd;
        tail = &nd->next;
    }
    return head;
}

static int equals(const struct node *h, const int *a, size_t n)
{
    for (size_t i = 0; i < n; i++, h = h->next)
        if (!h || h->val != a[i])
            return 0;
    return h == NULL;
}

int main(void)
{
    int a[] = { 1, 2, 3, 4, 5 };
    struct node *h = from_array(a, 5);
    h = list_reverse(h);
    assert(equals(h, (int[]){ 5, 4, 3, 2, 1 }, 5));
    list_free(h);

    assert(list_reverse(NULL) == NULL);

    h = from_array(a, 5);
    h = list_reverse_k(h, 2);
    assert(equals(h, (int[]){ 2, 1, 4, 3, 5 }, 5));
    list_free(h);

    h = from_array(a, 5);
    h = list_reverse_k(h, 5);
    assert(equals(h, (int[]){ 5, 4, 3, 2, 1 }, 5));
    list_free(h);

    h = from_array(a, 5);
    h = list_reverse_k(h, 6);
    assert(equals(h, a, 5));
    list_free(h);

    h = from_array(a, 5);
    assert(list_cycle_start(h) == NULL);
    struct node *n3 = h->next->next, *tail = h;
    while (tail->next)
        tail = tail->next;
    tail->next = n3; /* 5 -> 3 */
    assert(list_cycle_start(h) == n3);
    tail->next = NULL;
    list_free(h);

    int b[] = { 7, 7, 1, 7, 2, 7 };
    h = from_array(b, 6);
    assert(list_remove_all(&h, 7) == 4);
    assert(equals(h, (int[]){ 1, 2 }, 2));
    list_free(h);

    puts("lists: OK");
    return 0;
}
