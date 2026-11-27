#include <stdio.h>
#include <stdlib.h>

struct Node
{
    int value;
    struct Node *next;
};

static inline struct Node *createNode(int value_)
{
    struct Node *node = malloc(sizeof(struct Node));
    if (node == NULL)
    {
        return NULL;
    }
    node->value = value_;
    node->next = NULL;
    return node;
}

static inline struct Node *reverseLL(struct Node *head)
{
    struct Node *prev = NULL;
    while (head != NULL)
    {
        struct Node *next = head->next;
        head->next = prev;
        prev = head;
        head = next;
    }
    return prev;
}

static inline void print(struct Node *head)
{
    while (head)
    {
        if (head->next == NULL)
        {
            printf("%d \n", head->value);
        }
        else
        {
            printf("%d->", head->value);
        }
        head = head->next;
    }
}

int main()
{
    struct Node *head = createNode(10);
    head->next = createNode(20);
    head->next->next = createNode(30);
    head->next->next->next = createNode(40);
    print(head);
    head = reverseLL(head);
    print(head);
    return 0;
}
