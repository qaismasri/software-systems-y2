#include <stdio.h>
#include <string.h>
#include "slab.h"

#define MAX_SLOTS (SLAB_PAGE / SLAB_MIN)
#define BITMAP_WORDS ((MAX_SLOTS + 63) / 64)

struct slab_page {
    int cls;
    int used;
    int capacity;
    int prev;
    int next;
    void *free_slots;
    unsigned long long used_bits[BITMAP_WORDS];
};

static char *page_addr(slab_t *s, int i)
{
    return s->pages + (size_t)i * SLAB_PAGE;
}

static size_t round_to_page(size_t n)
{
    return (n + SLAB_PAGE - 1) / SLAB_PAGE * SLAB_PAGE;
}

static int class_of(size_t size)
{
    int c = 0;
    for (size_t slot = SLAB_MIN; slot < size; slot <<= 1)
        c++;
    return c < SLAB_CLASSES ? c : -1;
}

static void push(slab_t *s, int *head, int i)
{
    s->meta[i].prev = -1;
    s->meta[i].next = *head;
    if (*head >= 0)
        s->meta[*head].prev = i;
    *head = i;
}

static void unlink_page(slab_t *s, int *head, int i)
{
    slab_page_t *pg = &s->meta[i];
    if (pg->prev >= 0)
        s->meta[pg->prev].next = pg->next;
    else
        *head = pg->next;
    if (pg->next >= 0)
        s->meta[pg->next].prev = pg->prev;
}

static int bit_is_set(slab_page_t *pg, int k)
{
    return (pg->used_bits[k / 64] >> (k % 64)) & 1;
}

static void setup_page(slab_t *s, int i, int c)
{
    slab_page_t *pg = &s->meta[i];
    size_t slot = (size_t)SLAB_MIN << c;
    char *base = page_addr(s, i);

#ifdef POISON
    memset(base, POISON_BYTE, SLAB_PAGE);
#endif
    pg->cls = c;
    pg->used = 0;
    pg->capacity = (int)(SLAB_PAGE / slot);
    pg->free_slots = NULL;
    memset(pg->used_bits, 0, sizeof(pg->used_bits));
    for (int k = pg->capacity - 1; k >= 0; k--) {
        void **p = (void **)(base + (size_t)k * slot);
        *p = pg->free_slots;
        pg->free_slots = p;
    }
}

void slab_init(slab_t *s, void *mem, size_t size)
{
    size_t n = size / (SLAB_PAGE + sizeof(slab_page_t));

    while (n > 0 && round_to_page(n * sizeof(slab_page_t)) + n * SLAB_PAGE > size)
        n--;

    s->meta = (slab_page_t *)mem;
    s->pages = (char *)mem + round_to_page(n * sizeof(slab_page_t));
    s->n_pages = (int)n;
    s->free_pages = -1;
    for (int c = 0; c < SLAB_CLASSES; c++)
        s->partial[c] = -1;
    for (int i = s->n_pages - 1; i >= 0; i--) {
        s->meta[i].cls = -1;
        push(s, &s->free_pages, i);
    }
}

void *slab_alloc(slab_t *s, size_t size)
{
    int c = class_of(size);
    if (c < 0)
        return NULL;

    int i = s->partial[c];
    if (i < 0) {
        i = s->free_pages;
        if (i < 0)
            return NULL;
        unlink_page(s, &s->free_pages, i);
        setup_page(s, i, c);
        push(s, &s->partial[c], i);
    }

    slab_page_t *pg = &s->meta[i];
    void **slot = pg->free_slots;
    pg->free_slots = *slot;

    int k = (int)(((char *)slot - page_addr(s, i)) / ((size_t)SLAB_MIN << c));
    pg->used_bits[k / 64] |= 1ULL << (k % 64);
    if (++pg->used == pg->capacity)
        unlink_page(s, &s->partial[c], i);

    return slot;
}

int slab_free(slab_t *s, void *ptr, size_t *slot_size)
{
    char *p = ptr;
    if (s->n_pages == 0 || p < s->pages || p >= page_addr(s, s->n_pages))
        return SLAB_INVALID;

    size_t off = (size_t)(p - s->pages);
    int i = (int)(off / SLAB_PAGE);
    slab_page_t *pg = &s->meta[i];
    if (pg->cls < 0)
        return SLAB_INVALID;

    size_t slot = (size_t)SLAB_MIN << pg->cls;
    size_t in_page = off % SLAB_PAGE;
    if (in_page % slot != 0)
        return SLAB_INVALID;

    int k = (int)(in_page / slot);
    if (!bit_is_set(pg, k))
        return SLAB_DOUBLE_FREE;

    pg->used_bits[k / 64] &= ~(1ULL << (k % 64));
    *(void **)p = pg->free_slots;
    pg->free_slots = p;

    if (pg->used == pg->capacity)
        push(s, &s->partial[pg->cls], i);
    if (--pg->used == 0 && (pg->prev >= 0 || pg->next >= 0)) {
        unlink_page(s, &s->partial[pg->cls], i);
        pg->cls = -1;
        push(s, &s->free_pages, i);
    }

    *slot_size = slot;
    return SLAB_OK;
}

size_t slab_slot_size(slab_t *s, void *ptr)
{
    int i = (int)(((char *)ptr - s->pages) / SLAB_PAGE);
    return (size_t)SLAB_MIN << s->meta[i].cls;
}

void slab_stats(slab_t *s, size_t *N, size_t *F, size_t *L)
{
    *N = 0;
    *F = 0;
    *L = 0;
    for (int i = 0; i < s->n_pages; i++) {
        slab_page_t *pg = &s->meta[i];
        size_t slot = pg->cls < 0 ? SLAB_PAGE : (size_t)SLAB_MIN << pg->cls;
        size_t free_slots = pg->cls < 0 ? 1 : (size_t)(pg->capacity - pg->used);
        if (free_slots == 0)
            continue;
        *N += 1;
        *F += free_slots * slot;
        if (slot > *L)
            *L = slot;
    }
}

void slab_dump(slab_t *s)
{
    int pages[SLAB_CLASSES] = {0};
    int used[SLAB_CLASSES] = {0};
    int capacity[SLAB_CLASSES] = {0};
    int empty = 0;

    for (int i = 0; i < s->n_pages; i++) {
        slab_page_t *pg = &s->meta[i];
        if (pg->cls < 0) {
            empty++;
            continue;
        }
        pages[pg->cls]++;
        used[pg->cls] += pg->used;
        capacity[pg->cls] += pg->capacity;
    }

    printf("%d empty pages", empty);
    for (int c = 0; c < SLAB_CLASSES; c++)
        if (pages[c] > 0)
            printf(" | %dB: %d page(s), %d/%d slots used", SLAB_MIN << c, pages[c], used[c], capacity[c]);
    printf("\n");
}

void slab_for_each_used(slab_t *s, void (*fn)(void *ptr, size_t size, void *ctx), void *ctx)
{
    for (int i = 0; i < s->n_pages; i++) {
        slab_page_t *pg = &s->meta[i];
        if (pg->cls < 0)
            continue;
        size_t slot = (size_t)SLAB_MIN << pg->cls;
        for (int k = 0; k < pg->capacity; k++)
            if (bit_is_set(pg, k))
                fn(page_addr(s, i) + (size_t)k * slot, slot, ctx);
    }
}

static int problem(const char *msg, int page)
{
    fprintf(stderr, "heap check (TINY slab): %s in page %d\n", msg, page);
    return 1;
}

int slab_check(slab_t *s)
{
    int problems = 0;
    int listed = 0;
    int expected = 0;

    for (int i = 0; i < s->n_pages; i++) {
        slab_page_t *pg = &s->meta[i];
        if (pg->cls < 0 || pg->used < pg->capacity)
            expected++;
        if (pg->cls < 0)
            continue;

        int bits = 0;
        for (int k = 0; k < pg->capacity; k++)
            bits += bit_is_set(pg, k);
        if (bits != pg->used)
            problems += problem("used count does not match the bitmap", i);

        size_t slot = (size_t)SLAB_MIN << pg->cls;
        int free_count = 0;
        for (char *p = pg->free_slots; p != NULL; p = *(char **)p) {
            size_t in_page = (size_t)(p - page_addr(s, i));
            if (p < page_addr(s, i) || in_page >= SLAB_PAGE || in_page % slot != 0) {
                problems += problem("free slot list points outside its page", i);
                break;
            }
            if (bit_is_set(pg, (int)(in_page / slot)))
                problems += problem("a slot is on the free list but marked used", i);
            if (++free_count > pg->capacity) {
                problems += problem("free slot list loops", i);
                break;
            }
        }
        if (free_count != pg->capacity - pg->used)
            problems += problem("free slot list has the wrong length", i);
    }

    for (int i = s->free_pages; i >= 0 && listed <= s->n_pages; i = s->meta[i].next)
        listed++;
    for (int c = 0; c < SLAB_CLASSES; c++)
        for (int i = s->partial[c]; i >= 0 && listed <= s->n_pages; i = s->meta[i].next)
            listed++;
    if (listed != expected)
        problems += problem("page lists do not match page states", -1);

    return problems;
}
