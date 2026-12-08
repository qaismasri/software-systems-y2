#include <stdio.h>
#include "freelist.h"

static common_header_t *list_head = NULL;

void init_free_list(void *mem, size_t mem_size)
{
    list_head = (common_header_t *)mem;
    list_head->size = (int)(mem_size - sizeof(common_header_t));
    list_head->next = NULL;
}

int fl_is_empty(void)
{
    return list_head == NULL;
}

common_header_t *fl_find_first_fit(size_t size, common_header_t **prev_out)
{
    common_header_t *prev = NULL;
    common_header_t *curr = list_head;

    while (curr != NULL && (size_t)curr->size < size) {
        prev = curr;
        curr = curr->next;
    }

    *prev_out = prev;
    return curr;
}

void fl_take(common_header_t *node, common_header_t *prev, size_t size)
{
    size_t hdr = sizeof(common_header_t);
    common_header_t *replacement = node->next;

    if ((size_t)node->size >= size + hdr + 1) {
        common_header_t *rem = (common_header_t *)((char *)node + hdr + size);
        rem->size = node->size - (int)(size + hdr);
        rem->next = node->next;
        replacement = rem;
        node->size = (int)size;
    }

    if (prev != NULL)
        prev->next = replacement;
    else
        list_head = replacement;

    node->next = NULL;
}

void fl_insert_head(common_header_t *node)
{
    node->next = list_head;
    list_head = node;
}

void fl_dump(void)
{
    for (common_header_t *curr = list_head; curr != NULL; curr = curr->next) {
        printf("[%d]", curr->size);
        if (curr->next != NULL)
            printf(" -> ");
    }
    printf("\n");
}

size_t fl_free_bytes(void)
{
    size_t total = 0;
    for (common_header_t *curr = list_head; curr != NULL; curr = curr->next)
        total += (size_t)curr->size;
    return total;
}
