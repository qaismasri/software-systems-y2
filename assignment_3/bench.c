#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include "allocator.h"

#define LIVE 256
#define OPS 2000000
#define FILL 4000

static double now(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec / 1e9;
}

static double churn(size_t max_size)
{
    static void *pool[LIVE];
    double t0 = now();

    for (long i = 0; i < OPS; i++) {
        int k = rand() % LIVE;
        sfree(pool[k]);
        pool[k] = smalloc((size_t)(rand() % (int)max_size) + 1);
    }
    double ns = (now() - t0) * 1e9 / OPS;

    for (int k = 0; k < LIVE; k++) {
        sfree(pool[k]);
        pool[k] = NULL;
    }
    return ns;
}

int main(void)
{
    srand(1);

    printf("Small requests (1-240 B):  %6.1f ns per sfree+smalloc\n", churn(240));
    printf("Mixed requests (1-32 KB):  %6.1f ns per sfree+smalloc\n", churn(32 * 1024));

    static void *blocks[FILL];
    size_t n, before, after, l, requested = 0;

    allocator_zone_stats(TINY, &n, &before, &l);
    for (int i = 0; i < FILL; i++) {
        size_t sz = (size_t)(rand() % 240) + 1;
        requested += sz;
        blocks[i] = smalloc(sz);
    }
    allocator_zone_stats(TINY, &n, &after, &l);

    printf("TINY memory used for %d small blocks: %zu bytes for %zu requested (%.2f bytes per byte)\n",
           FILL, before - after, requested, (double)(before - after) / (double)requested);

    for (int i = 0; i < FILL; i++)
        sfree(blocks[i]);
    printf("Heap check problems: %d\n", allocator_check_heap());
    return 0;
}
