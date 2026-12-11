#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "allocator.h"

#define LOCAL_SLOTS 128
#define SHARED_SLOTS 256
#define MAX_THREADS 64

static _Atomic(unsigned char *) shared[SHARED_SLOTS];
static atomic_size_t corrupted;
static atomic_size_t failed_allocs;
static long ops_per_thread = 200000;

static size_t random_size(unsigned *seed)
{
    int r = rand_r(seed) % 100;
    if (r < 70)
        return 8 + (size_t)rand_r(seed) % 233;
    if (r < 95)
        return 241 + (size_t)rand_r(seed) % (8 * 1024 - 256);
    return 8 * 1024 + (size_t)rand_r(seed) % (24 * 1024);
}

static unsigned char tag_of(unsigned char *p)
{
    return (unsigned char)((uintptr_t)p >> 4);
}

static unsigned char *make_block(unsigned *seed)
{
    size_t n = random_size(seed);
    unsigned char *p = smalloc(n);
    if (p == NULL) {
        atomic_fetch_add(&failed_allocs, 1);
        return NULL;
    }
    memcpy(p, &n, sizeof(n));
    memset(p + sizeof(n), tag_of(p), n - sizeof(n));
    return p;
}

static void drop_block(unsigned char *p)
{
    if (p == NULL)
        return;
    size_t n;
    memcpy(&n, p, sizeof(n));
    for (size_t i = sizeof(n); i < n; i++) {
        if (p[i] != tag_of(p)) {
            atomic_fetch_add(&corrupted, 1);
            break;
        }
    }
    sfree(p);
}

static void *worker(void *arg)
{
    unsigned seed = (unsigned)(uintptr_t)arg * 7919u + 1;
    unsigned char *local[LOCAL_SLOTS] = {0};

    for (long i = 0; i < ops_per_thread; i++) {
        int k = rand_r(&seed) % LOCAL_SLOTS;
        drop_block(local[k]);
        local[k] = make_block(&seed);

        if (rand_r(&seed) % 8 == 0 && local[k] != NULL) {
            int s = rand_r(&seed) % SHARED_SLOTS;
            drop_block(atomic_exchange(&shared[s], local[k]));
            local[k] = NULL;
        }
    }

    for (int k = 0; k < LOCAL_SLOTS; k++)
        drop_block(local[k]);
    return NULL;
}

int main(int argc, char **argv)
{
    int n_threads = argc > 1 ? atoi(argv[1]) : 4;
    if (argc > 2)
        ops_per_thread = atol(argv[2]);
    if (n_threads < 1 || n_threads > MAX_THREADS) {
        fprintf(stderr, "usage: %s [threads 1-%d] [ops per thread]\n", argv[0], MAX_THREADS);
        return 2;
    }

    pthread_t threads[MAX_THREADS];
    struct timespec t0, t1;

    clock_gettime(CLOCK_MONOTONIC, &t0);
    for (int t = 0; t < n_threads; t++)
        pthread_create(&threads[t], NULL, worker, (void *)(uintptr_t)t);
    for (int t = 0; t < n_threads; t++)
        pthread_join(threads[t], NULL);
    clock_gettime(CLOCK_MONOTONIC, &t1);

    for (int s = 0; s < SHARED_SLOTS; s++)
        drop_block(atomic_exchange(&shared[s], NULL));

    double secs = (double)(t1.tv_sec - t0.tv_sec) + (double)(t1.tv_nsec - t0.tv_nsec) / 1e9;
    double total_ops = (double)n_threads * (double)ops_per_thread;

    printf("Threads: %d, operations: %.0f, time: %.3f s, %.2f M ops/s\n",
           n_threads, total_ops, secs, total_ops / secs / 1e6);
    printf("Failed allocations: %zu\n", atomic_load(&failed_allocs));
    printf("Corrupted blocks: %zu\n", atomic_load(&corrupted));

    int problems = allocator_check_heap();
    printf("Heap check problems: %d\n", problems);
    allocator_debug_report();

    return (atomic_load(&corrupted) == 0 && problems == 0) ? 0 : 1;
}
