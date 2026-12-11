#ifndef SLAB_H
#define SLAB_H

#include <stddef.h>

#define SLAB_PAGE 4096
#define SLAB_MIN 16
#define SLAB_CLASSES 5
#define SLAB_MAX (SLAB_MIN << (SLAB_CLASSES - 1))

#define POISON_BYTE 0xDD

enum slab_result { SLAB_OK, SLAB_DOUBLE_FREE, SLAB_INVALID };

typedef struct slab_page slab_page_t;

typedef struct {
    char *pages;
    slab_page_t *meta;
    int n_pages;
    int free_pages;
    int partial[SLAB_CLASSES];
} slab_t;

void slab_init(slab_t *s, void *mem, size_t size);
void *slab_alloc(slab_t *s, size_t size);
int slab_free(slab_t *s, void *ptr, size_t *slot_size);
size_t slab_slot_size(slab_t *s, void *ptr);

void slab_stats(slab_t *s, size_t *N, size_t *F, size_t *L);
void slab_dump(slab_t *s);
void slab_for_each_used(slab_t *s, void (*fn)(void *ptr, size_t size, void *ctx), void *ctx);
int slab_check(slab_t *s);

#endif
