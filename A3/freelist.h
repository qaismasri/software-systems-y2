#ifndef FREELIST_H
#define FREELIST_H

#include <stddef.h>

enum fl_block_state { FL_USED, FL_FREE, FL_NOT_A_BLOCK };

typedef struct __common_header_t {
    int size;
    struct __common_header_t *next;
} common_header_t;

void init_free_list(common_header_t **head, void *mem, size_t mem_size);

common_header_t *fl_find_first_fit(common_header_t *head, size_t size, common_header_t **prev_out);
common_header_t *fl_find_best_fit(common_header_t *head, size_t size, common_header_t **prev_out);
void fl_take(common_header_t **head, common_header_t *node, common_header_t *prev, size_t size);
void fl_insert_after(common_header_t **head, common_header_t *prev, common_header_t *node);
int fl_adjacent(common_header_t *a, common_header_t *b);
void fl_absorb_next(common_header_t *a);

void fl_dump(common_header_t *head);
size_t fl_free_bytes(common_header_t *head);
void fl_stats(common_header_t *head, size_t *count, size_t *total, size_t *largest);

int fl_block_state(common_header_t *head, char *start, common_header_t *node, common_header_t **prev_out);
void fl_for_each_used(common_header_t *head, char *start, char *end, void (*fn)(void *ptr, size_t size, void *ctx), void *ctx);
int fl_check(common_header_t *head, char *start, char *end, const char *name);

#endif
