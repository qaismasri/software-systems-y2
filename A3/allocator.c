#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include "allocator.h"
#include "freelist.h"
#include "slab.h"

#ifndef N_ARENAS
#define N_ARENAS 8
#endif

#ifdef NO_SLAB
#define USE_SLAB 0
#else
#define USE_SLAB 1
#endif  

#ifdef SINGLE_HEAP
#define USE_ZONES 0
#else
#define USE_ZONES 1
#endif

#ifdef NO_MERGE
#define USE_MERGE 0
#else
#define USE_MERGE 1
#endif

#ifdef FIRST_FIT
#define fl_find_fit fl_find_first_fit
#else
#define fl_find_fit fl_find_best_fit
#endif

#define HDR sizeof(common_header_t)
#define MAX_LEAKS_SHOWN 10

typedef struct {
    size_t size;
    int is_slab;
    _Atomic(char *) base;
    common_header_t *head;
    slab_t slab;
} zone_t;

typedef struct {
    pthread_mutex_t lock;
    int started;
    zone_t zones[N_ZONES];
    size_t live_blocks;
    size_t live_bytes;
    size_t double_frees;
    size_t invalid_frees;
    size_t poison_hits;
} arena_t;

static const char *zone_names[N_ZONES] = {"TINY", "SMALL", "MEDIUM"};

static arena_t arenas[N_ARENAS];
static pthread_once_t arenas_once = PTHREAD_ONCE_INIT;
static atomic_int next_arena;
static _Thread_local int my_arena = -1;
static atomic_size_t stray_frees;

void *get_mem_block(void *addr, size_t mem_size)
{
    void *h_ptr = mmap(addr, mem_size, PROT_READ | PROT_WRITE,
                       MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);

    if (h_ptr == MAP_FAILED)
        return NULL;
    return h_ptr;
}

static void init_arenas(void)
{
#if USE_ZONES
    size_t sizes[N_ZONES] = {MEM_SIZE / 10, 3 * (MEM_SIZE / 10), MEM_SIZE - 4 * (MEM_SIZE / 10)};
#else
    size_t sizes[N_ZONES] = {0, 0, MEM_SIZE};
#endif

    for (int a = 0; a < N_ARENAS; a++) {
        pthread_mutex_init(&arenas[a].lock, NULL);
        for (int z = 0; z < N_ZONES; z++) {
            arenas[a].zones[z].size = sizes[z];
            arenas[a].zones[z].is_slab = USE_SLAB && z == TINY && sizes[z] >= 2 * SLAB_PAGE;
        }
    }
}

static void ensure_init(void)
{
    pthread_once(&arenas_once, init_arenas);
}

static void poison_fill(void *p, size_t n)
{
#ifdef POISON
    memset(p, POISON_BYTE, n);
#else
    (void)p;
    (void)n;
#endif
}

static void poison_check(arena_t *a, void *p, size_t start, size_t n)
{
#ifdef POISON
    unsigned char *b = p;
    for (size_t i = start; i < n; i++) {
        if (b[i] != POISON_BYTE) {
            a->poison_hits++;
            fprintf(stderr, "smalloc: %p was written to after it was freed\n", p);
            return;
        }
    }
#else
    (void)a;
    (void)p;
    (void)start;
    (void)n;
#endif
}

static int pick_zone(size_t num_bytes)
{
    size_t total = num_bytes + HDR;

    if (!USE_ZONES)
        return MEDIUM;
    if (total <= TINY_MAX)
        return TINY;
    if (total <= SMALL_MAX)
        return SMALL;
    return MEDIUM;
}

static int zone_ready(zone_t *z)
{
    if (atomic_load(&z->base) != NULL)
        return 1;

    char *mem = get_mem_block(NULL, z->size);
    if (mem == NULL)
        return 0;

    if (z->is_slab) {
        slab_init(&z->slab, mem, z->size);
    } else {
        init_free_list(&z->head, mem, z->size);
        poison_fill(mem + HDR, z->size - HDR);
    }
    atomic_store(&z->base, mem);
    return 1;
}

static void *zone_alloc(arena_t *a, zone_t *z, size_t num_bytes)
{
    if (z->is_slab) {
        void *p = slab_alloc(&z->slab, num_bytes);
        if (p != NULL) {
            size_t slot = slab_slot_size(&z->slab, p);
            poison_check(a, p, sizeof(void *), slot);
            a->live_blocks++;
            a->live_bytes += slot;
        }
        return p;
    }

    common_header_t *prev;
    common_header_t *block = fl_find_fit(z->head, num_bytes, &prev);
    if (block == NULL)
        return NULL;

    fl_take(&z->head, block, prev, num_bytes);
    void *p = (char *)block + HDR;
    poison_check(a, p, 0, (size_t)block->size);
    a->live_blocks++;
    a->live_bytes += (size_t)block->size;
    return p;
}

static void *arena_alloc(arena_t *a, size_t num_bytes)
{
    a->started = 1;
    for (int z = pick_zone(num_bytes); z < N_ZONES; z++) {
        if (!zone_ready(&a->zones[z]))
            continue;
        void *p = zone_alloc(a, &a->zones[z], num_bytes);
        if (p != NULL)
            return p;
    }
    return NULL;
}

void *smalloc(size_t num_bytes)
{
    if (num_bytes > MEM_SIZE)
        return NULL;

    ensure_init();
    if (my_arena < 0)
        my_arena = atomic_fetch_add(&next_arena, 1) % N_ARENAS;

    for (int i = 0; i < N_ARENAS; i++) {
        arena_t *a = &arenas[(my_arena + i) % N_ARENAS];
        void *p = NULL;

        pthread_mutex_lock(&a->lock);
        if (i == 0 || a->started)
            p = arena_alloc(a, num_bytes);
        pthread_mutex_unlock(&a->lock);

        if (p != NULL)
            return p;
    }
    return NULL;
}

static void merge(common_header_t *node, common_header_t *prev)
{
    if (node->next != NULL && fl_adjacent(node, node->next)) {
        common_header_t *gone = node->next;
        fl_absorb_next(node);
        poison_fill(gone, HDR);
    }
    if (prev != NULL && fl_adjacent(prev, node)) {
        fl_absorb_next(prev);
        poison_fill(node, HDR);
    }
}

static void report_bad_free(arena_t *a, void *mem_ptr, int is_double)
{
    if (is_double) {
        a->double_frees++;
        fprintf(stderr, "sfree: double free of %p, ignored\n", mem_ptr);
    } else {
        a->invalid_frees++;
        fprintf(stderr, "sfree: %p was not returned by smalloc, ignored\n", mem_ptr);
    }
}

static void slab_release(arena_t *a, zone_t *z, void *mem_ptr)
{
    size_t slot;
    int result = slab_free(&z->slab, mem_ptr, &slot);

    if (result != SLAB_OK) {
        report_bad_free(a, mem_ptr, result == SLAB_DOUBLE_FREE);
        return;
    }
    poison_fill((char *)mem_ptr + sizeof(void *), slot - sizeof(void *));
    a->live_blocks--;
    a->live_bytes -= slot;
}

static void list_release(arena_t *a, zone_t *z, void *mem_ptr)
{
    common_header_t *header = (common_header_t *)((char *)mem_ptr - HDR);

    char *base = atomic_load(&z->base);
    common_header_t *prev = NULL;
    int state = (char *)header < base ? FL_NOT_A_BLOCK : fl_block_state(z->head, base, header, &prev);

    if (state != FL_USED) {
        report_bad_free(a, mem_ptr, state == FL_FREE);
        return;
    }

    a->live_blocks--;
    a->live_bytes -= (size_t)header->size;
    poison_fill(mem_ptr, (size_t)header->size);

    if (USE_MERGE) {
        fl_insert_after(&z->head, prev, header);
        merge(header, prev);
    } else {
        fl_insert_after(&z->head, NULL, header);
    }
}

static int find_zone(void *ptr, arena_t **a_out, zone_t **z_out)
{
    char *p = ptr;

    for (int a = 0; a < N_ARENAS; a++) {
        for (int z = 0; z < N_ZONES; z++) {
            char *base = atomic_load(&arenas[a].zones[z].base);
            if (base != NULL && p >= base && p < base + arenas[a].zones[z].size) {
                *a_out = &arenas[a];
                *z_out = &arenas[a].zones[z];
                return 1;
            }
        }
    }
    return 0;
}

void sfree(void *mem_ptr)
{
    if (mem_ptr == NULL)
        return;

    arena_t *a;
    zone_t *z;
    if (!find_zone(mem_ptr, &a, &z)) {
        atomic_fetch_add(&stray_frees, 1);
        fprintf(stderr, "sfree: %p was not returned by smalloc, ignored\n", mem_ptr);
        return;
    }

    pthread_mutex_lock(&a->lock);
    if (z->is_slab)
        slab_release(a, z, mem_ptr);
    else
        list_release(a, z, mem_ptr);
    pthread_mutex_unlock(&a->lock);
}

static void zone_stats_locked(zone_t *z, size_t *N, size_t *F, size_t *L)
{
    *N = 0;
    *F = 0;
    *L = 0;
    if (atomic_load(&z->base) == NULL)
        return;
    if (z->is_slab)
        slab_stats(&z->slab, N, F, L);
    else
        fl_stats(z->head, N, F, L);
}

void allocator_zone_stats(int zone, size_t *N, size_t *F, size_t *L)
{
    ensure_init();
    *N = 0;
    *F = 0;
    *L = 0;
    for (int a = 0; a < N_ARENAS; a++) {
        size_t n, f, l;
        pthread_mutex_lock(&arenas[a].lock);
        zone_stats_locked(&arenas[a].zones[zone], &n, &f, &l);
        pthread_mutex_unlock(&arenas[a].lock);
        *N += n;
        *F += f;
        if (l > *L)
            *L = l;
    }
}

void allocator_stats(size_t *N, size_t *F, size_t *L)
{
    *N = 0;
    *F = 0;
    *L = 0;
    for (int z = 0; z < N_ZONES; z++) {
        size_t n, f, l;
        allocator_zone_stats(z, &n, &f, &l);
        *N += n;
        *F += f;
        if (l > *L)
            *L = l;
    }
}

size_t allocator_free_mem_size(void)
{
    size_t n, f, l;
    allocator_stats(&n, &f, &l);
    return f;
}

size_t allocator_req_mem(size_t num_bytes)
{
    return num_bytes + HDR;
}

const char *allocator_zone_name(int zone)
{
    return zone_names[zone];
}

void allocator_list_dump(void)
{
    ensure_init();
    int started = 0;
    for (int a = 0; a < N_ARENAS; a++)
        started += arenas[a].started;

    for (int a = 0; a < N_ARENAS; a++) {
        if (!arenas[a].started)
            continue;
        pthread_mutex_lock(&arenas[a].lock);
        if (started > 1)
            printf("\n Arena %d:", a);
        for (int z = 0; z < N_ZONES; z++) {
            zone_t *zn = &arenas[a].zones[z];
            if (zn->size == 0)
                continue;
            if (USE_ZONES)
                printf("\n  %-6s: ", zone_names[z]);
            if (atomic_load(&zn->base) == NULL)
                printf("(not used yet)\n");
            else if (zn->is_slab)
                slab_dump(&zn->slab);
            else
                fl_dump(zn->head);
        }
        pthread_mutex_unlock(&arenas[a].lock);
    }
}

static void print_leak(void *ptr, size_t size, void *ctx)
{
    size_t *shown = ctx;
    if ((*shown)++ < MAX_LEAKS_SHOWN)
        printf("\t\t%p (%zu bytes)\n", ptr, size);
}

void allocator_debug_report(void)
{
    ensure_init();
    size_t blocks = 0, bytes = 0, doubles = 0, invalid = atomic_load(&stray_frees), poisoned = 0;

    for (int a = 0; a < N_ARENAS; a++) {
        pthread_mutex_lock(&arenas[a].lock);
        blocks += arenas[a].live_blocks;
        bytes += arenas[a].live_bytes;
        doubles += arenas[a].double_frees;
        invalid += arenas[a].invalid_frees;
        poisoned += arenas[a].poison_hits;
        pthread_mutex_unlock(&arenas[a].lock);
    }

    printf("\nDebug report:\n");
    printf("\tBlocks still allocated: %zu (%zu bytes)\n", blocks, bytes);

    size_t shown = 0;
    for (int a = 0; a < N_ARENAS; a++) {
        pthread_mutex_lock(&arenas[a].lock);
        for (int z = 0; z < N_ZONES; z++) {
            zone_t *zn = &arenas[a].zones[z];
            char *base = atomic_load(&zn->base);
            if (base == NULL)
                continue;
            if (zn->is_slab)
                slab_for_each_used(&zn->slab, print_leak, &shown);
            else
                fl_for_each_used(zn->head, base, base + zn->size, print_leak, &shown);
        }
        pthread_mutex_unlock(&arenas[a].lock);
    }
    if (shown > MAX_LEAKS_SHOWN)
        printf("\t\t... and %zu more\n", shown - MAX_LEAKS_SHOWN);

    printf("\tDouble frees caught: %zu\n", doubles);
    printf("\tInvalid frees caught: %zu\n", invalid);
#ifdef POISON
    printf("\tWrites after free caught: %zu\n", poisoned);
#endif
}

int allocator_check_heap(void)
{
    ensure_init();
    int problems = 0;

    for (int a = 0; a < N_ARENAS; a++) {
        pthread_mutex_lock(&arenas[a].lock);
        for (int z = 0; z < N_ZONES; z++) {
            zone_t *zn = &arenas[a].zones[z];
            char *base = atomic_load(&zn->base);
            if (base == NULL)
                continue;
            if (zn->is_slab)
                problems += slab_check(&zn->slab);
            else
                problems += fl_check(zn->head, base, base + zn->size, zone_names[z]);
        }
        pthread_mutex_unlock(&arenas[a].lock);
    }
    return problems;
}
