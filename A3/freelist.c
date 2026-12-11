#include <stdio.h>
#include "freelist.h"

void init_free_list(common_header_t **head, void *mem, size_t mem_size)
{
    *head = (common_header_t *)mem;
    (*head)->size = (int)(mem_size - sizeof(common_header_t));
    (*head)->next = NULL;
}

common_header_t *fl_find_best_fit(common_header_t *head, size_t size, common_header_t **prev_out)
{
    common_header_t *best = NULL;
    common_header_t *best_prev = NULL;
    common_header_t *prev = NULL;

    for (common_header_t *curr = head; curr != NULL; prev = curr, curr = curr->next) {
        if ((size_t)curr->size < size)
            continue;
        if (best == NULL || curr->size < best->size) {
            best = curr;
            best_prev = prev;
            if ((size_t)curr->size == size)
                break;
        }
    }

    *prev_out = best_prev;
    return best;
}

common_header_t *fl_find_first_fit(common_header_t *head, size_t size, common_header_t **prev_out)
{
    common_header_t *prev = NULL;
    common_header_t *curr = head;

    while (curr != NULL && (size_t)curr->size < size) {
        prev = curr;
        curr = curr->next;
    }

    *prev_out = prev;
    return curr;
}

void fl_take(common_header_t **head, common_header_t *node, common_header_t *prev, size_t size)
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
        *head = replacement;

    node->next = NULL;
}

void fl_insert_after(common_header_t **head, common_header_t *prev, common_header_t *node)
{
    if (prev != NULL) {
        node->next = prev->next;
        prev->next = node;
    } else {
        node->next = *head;
        *head = node;
    }
}

int fl_adjacent(common_header_t *a, common_header_t *b)
{
    return (char *)a + sizeof(common_header_t) + a->size == (char *)b;
}

void fl_absorb_next(common_header_t *a)
{
    a->size += (int)sizeof(common_header_t) + a->next->size;
    a->next = a->next->next;
}

void fl_dump(common_header_t *head)
{
    for (common_header_t *curr = head; curr != NULL; curr = curr->next) {
        printf("[%d]", curr->size);
        if (curr->next != NULL)
            printf(" -> ");
    }
    printf("\n");
}

size_t fl_free_bytes(common_header_t *head)
{
    size_t total = 0;
    for (common_header_t *curr = head; curr != NULL; curr = curr->next)
        total += (size_t)curr->size;
    return total;
}

void fl_stats(common_header_t *head, size_t *count, size_t *total, size_t *largest)
{
    *count = 0;
    *total = 0;
    *largest = 0;
    for (common_header_t *curr = head; curr != NULL; curr = curr->next) {
        (*count)++;
        *total += (size_t)curr->size;
        if ((size_t)curr->size > *largest)
            *largest = (size_t)curr->size;
    }
}

int fl_block_state(common_header_t *head, char *start, common_header_t *node, common_header_t **prev_out)
{
    size_t hdr = sizeof(common_header_t);
    common_header_t *prev = NULL;
    char *p = start;

    for (common_header_t *c = head; c != NULL && c <= node; c = c->next) {
        char *c_end = (char *)c + hdr + c->size;
        if ((char *)node < c_end)
            return FL_FREE;
        prev = c;
        p = c_end;
    }
    while (p < (char *)node)
        p += hdr + ((common_header_t *)p)->size;

    *prev_out = prev;
    return p == (char *)node ? FL_USED : FL_NOT_A_BLOCK;
}

void fl_for_each_used(common_header_t *head, char *start, char *end, void (*fn)(void *ptr, size_t size, void *ctx), void *ctx)
{
    size_t hdr = sizeof(common_header_t);
    common_header_t *next_free = head;

    for (char *p = start; p + hdr <= end; p += hdr + ((common_header_t *)p)->size) {
        common_header_t *h = (common_header_t *)p;
        if (h == next_free)
            next_free = next_free->next;
        else
            fn(p + hdr, (size_t)h->size, ctx);
    }
}

static int problem(const char *name, const char *msg, void *where)
{
    fprintf(stderr, "heap check (%s): %s at %p\n", name, msg, where);
    return 1;
}

int fl_check(common_header_t *head, char *start, char *end, const char *name)
{
    size_t hdr = sizeof(common_header_t);
    common_header_t *next_free = head;
    int problems = 0;
    int prev_free = 0;
    char *p = start;

    while (p + hdr <= end) {
        common_header_t *h = (common_header_t *)p;
        if (h->size < 0 || p + hdr + h->size > end)
            return problems + problem(name, "block runs past the end of the zone", h);
        if (next_free != NULL && (char *)next_free < p)
            return problems + problem(name, "free list entry is out of order or not at a block start", next_free);

        int is_free = h == next_free;
        if (is_free && prev_free)
            problems += problem(name, "two neighbouring free blocks were not merged", h);
        if (is_free)
            next_free = next_free->next;
        prev_free = is_free;
        p += hdr + h->size;
    }
    if (p != end)
        problems += problem(name, "blocks do not exactly fill the zone", p);
    if (next_free != NULL)
        problems += problem(name, "free list points outside the zone", next_free);

    return problems;
}
