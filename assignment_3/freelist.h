#ifndef FREELIST_H
#define FREELIST_H

#include <stddef.h>

typedef struct __common_header_t {
    int size;
    struct __common_header_t *next;
} common_header_t;

void init_free_list(void *mem, size_t mem_size);
int fl_is_empty(void);

common_header_t *fl_find_first_fit(size_t size, common_header_t **prev_out);
void fl_take(common_header_t *node, common_header_t *prev, size_t size);
void fl_insert_head(common_header_t *node);

void fl_dump(void);
size_t fl_free_bytes(void);

#endif
