#ifndef ALLOCATOR_H
#define ALLOCATOR_H

#include <stddef.h>

#ifndef MEM_SIZE
#define MEM_SIZE (10 * 1024 * 1024)
#endif

#define TINY_MAX 256
#define SMALL_MAX (8 * 1024)

enum zone_id { TINY, SMALL, MEDIUM, N_ZONES };

void *smalloc(size_t num_bytes);
void sfree(void *mem_ptr);

void allocator_list_dump(void);
size_t allocator_free_mem_size(void);
size_t allocator_req_mem(size_t num_bytes);
void allocator_stats(size_t *N, size_t *F, size_t *L);

const char *allocator_zone_name(int zone);
void allocator_zone_stats(int zone, size_t *N, size_t *F, size_t *L);

void allocator_debug_report(void);
int allocator_check_heap(void);

#endif
